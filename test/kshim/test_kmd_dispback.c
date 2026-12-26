// test_kmd_dispback.c：提交失败、按快照写回之后第一个口回到提交前的模式时，桌面窗口记录从 ESMART2 搬回 CLUSTER2
//   （dispout_vidpn.c 的 RkgDispCommitPort0Back 调 RkgDispCommitPort0DeskReclaim，经 dispout_vop2.c 的
//   RkgDispPort0DeskToClusterClosed 关两个窗口、写 CLUSTER2 桌面的层序并改记录）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 为什么要这一程序：主机单测（test/disp）只能调纯函数 RkgDispCalcPort0DeskClosedPlan，漏调搬回的那一行时照样通过；
// 能抓住漏调的只有真走 RkgDispCommitPort0Back 的用例。它是 dispout_vidpn.c 的 static 函数，本程序直接包含
// dispout_vidpn.c，run-kshim.ps1 的程序表对本程序在整份驱动链接里去掉 driver\dispout_vidpn.c（Omit），其余源文件照常链接。
//
// 主机上没有 VOP2：同 test_kmd_disp.c 登记一段虚拟 MMIO 当 VOP2 的寄存器窗口，写入照存，CFG_DONE 当场锁存（写入不存值，
// 等配置生效的轮询一读就过）；层序、归属与电源状态三个寄存器预置开发板读数（test/fixtures/ddi/disp_board.h）。显示上下文
// 经 RkgDispCreate 建（GpuDisplay 0、Vop2Irq 1：只建上下文、映射 VOP2），之后把第一个口摆成"按快照写回之后"的样子。
//
// 输入（开发板实测，DispTestCommitFail = 5，第一个口的显示器由固件点成 4K60、桌面 1920x1080 放大到 4K）：
//   * 失败的提交：port 0 commit: 1280x720 clk 74250 khz failed at step 4（phy lane failed (DispTestCommitFail bit0)），
//     writing the snapshot back；Commit 回 0xc01e0306。
//   * 提交前的模式 3840x2160 clk 594000 khz，就是写回恢复的固件时序（port 0 back: ... recorded as the applied mode
//     again, no second mode change）。固件时序取同一台显示器的接管快照：VP2 时序 0x11300058 / 0x01801080 / 0x08ca000a /
//     0x005208c2、DSP_CTRL 0xf，快照时钟 594000 kHz，固件扫描地址 0xe5f20000（test/disp/test_hdmi.c 的 TestPort04k60
//     同一组读数）。
//   * 黑屏时的 gpudiag disp：DeskCluster 3；port0 desktop ESMART2 (mst 0x1c14)，port1 desktop CLUSTER1 (mst 0x1210)；
//     ->cluster2 tries 1 ok 1（接管时那一次）。
//   * 写不进去的窗口描述：1920x1080 pitch 7680，属于提交 #4（源 1 接目标 0）。
// 期望：RkgDispCommitPort0Back 回 RKG_DISP_MODESET_BACK（Commit 照样判失败、回 0xc01e0306），生效模式记回 4K，桌面记录
// 是 CLUSTER2（重启之后的开发板实测：port0 desktop CLUSTER2 (mst 0x1410)），->cluster2 的次数与成功次数各加 1
// （1 → 2），两个窗口都关着、层 0 几何作废，窗口描述 1920x1080 pitch 7680 记成待写（下一笔翻页按 CLUSTER2 整张表
// 打开窗口）。
//
// 各缩放取值：开发板日志里没有提交前那条路径的缩放取值，按 SDK 的 D3DKMDT_VIDPN_PRESENT_PATH_SCALING 把拉伸与
// "未定"（UNPINNED、NOTSPECIFIED）各输入一遍，三者对 16:9 放大到 16:9 都要搬回。
//
// 用例：
//   1. disp-back-fw-record：提交前的模式就是固件时序（只记回生效模式那一支），按上面的开发板读数。
//   2. disp-back-no-applied：提交前没有生效模式（写回之后就是提交前的样子那一支），同一组寄存器与记录。
//   3. disp-link-caps-log：dispout_vidpn.c 的 RkgDispLinkCapsLog（经 UpdateMonitorLinkInfo）：能力位与三行去重 / 带原因行。
//   4. disp-vidpn-log-reset：RkgDispVidpnLogOnceReset 与 RkgDispVidPnTdrHeldReset 清掉各自的文件级记录。
//   5. disp-pwr-cluster-down：dispout_pwr.c 的 RkgDispPwrClusterDown：域开 / 父域关 / 本域关 / 非 Cluster 窗口与一次原因行。
//   6. disp-audio-port0-status：dispout_audio.c 的 Port0Ensure（配置 / 已开着 / 跳过 / 关包）与状态快照 / Start / Shutdown。
//   7. disp-flip-tdr-desk-reset：dispout_flip.c 的 RkgDispFlipTdrDeskReset：翻页的复位关窗行序号从 #1 重新计。
#include "kmd_test.h"
#include "dispout_vidpn.c"                    // 取 static 的 RkgDispCommitPort0Back（见开头）
#include "dispout_regs.h"
#include "dispout_audio.h"
#include "vopmmu.h"
#include "../fixtures/ddi/disp_board.h"
#include <stdio.h>
#include <string.h>

#define VOP2_REG(off)   (RKG_DISP_VOP2_PHYS + (off))

// 开发板实测（见开头）
#define BACK_TEST_SWITCH       5u              // DispTestCommitFail
#define BACK_FAIL_W            1280u           // 失败的请求：1280x720 clk 74250 khz
#define BACK_FAIL_H            720u
#define BACK_FAIL_KHZ          74250u
#define BACK_COMMIT_STATUS     0xC01E0306u     // Commit 的返回值
#define BACK_FW_W              3840u           // 提交前的模式 = 固件时序：3840x2160 clk 594000 khz，总尺寸 4400x2250
#define BACK_FW_H              2160u
#define BACK_FW_HTOTAL         4400u
#define BACK_FW_VTOTAL         2250u
#define BACK_FW_KHZ            594000u
#define BACK_FW_HT             0x11300058u     // 接管快照的 VP2 时序与 DSP_CTRL
#define BACK_FW_HACT           0x01801080u
#define BACK_FW_VT             0x08CA000Au
#define BACK_FW_VACT           0x005208C2u
#define BACK_FW_DSP_CTRL       0x0000000Fu
#define BACK_FW_SCAN_PA        0xE5F20000ull   // 固件扫描地址
#define BACK_DESK_CLUSTER      3u              // DeskCluster
#define BACK_SW_TRIES          1               // 黑屏时 ->cluster2 tries 1 ok 1
#define BACK_DESK_W            1920u           // 窗口描述 1920x1080 pitch 7680
#define BACK_DESK_H            1080u
#define BACK_DESK_PITCH        7680u
#define BACK_FEED_SOURCE       1u              // 源 1 接目标 0，窗口描述属于提交 #4
#define BACK_COMMIT_SEQ        4
#define BACK_MST_ESMART2       0x1C14u         // 黑屏时 port0 desktop ESMART2 (mst 0x1c14)
#define BACK_MST_CLUSTER2      0x1410u         // 重启之后 port0 desktop CLUSTER2 (mst 0x1410)
#define BACK_MST_PORT1         0x1210u         // port1 desktop CLUSTER1 (mst 0x1210)

// 写回读比对的"说谎"注入：非 0 时该地址的写被吞掉（回调回 TRUE、kshim 不落值），读回仍是旧值。
// 换窗的读回比对据此走不一致支（打红 RkgDispVop2GroupCheck 的删除）。
static ULONG64 g_Vop2LiePa;
static volatile LONG g_Vop2LieHits;

static BOOLEAN Vop2Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (g_Vop2LiePa != 0 && Pa == g_Vop2LiePa) {
    (VOID)InterlockedIncrement(&g_Vop2LieHits);
    return FALSE;   // 吞掉：不回 TRUE，kshim 不落值，读回保持旧值
  }
  return Pa != VOP2_REG(RKG_DISP_VOP2_CFG_DONE);   // CFG_DONE 当场锁存：读回各口的位都是 0
}

// 从 From 起的寄存器写笔数（读不算：音频跳过路径仍会读一笔 CMU_STATUS）
static ULONG WritesFrom(ULONG From)
{
  ULONG n = 0;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write) n++;
  }
  return n;
}

// 建上下文并把第一个口摆成"提交失败、按快照写回之后"：时序回到固件的 4K（PHY0 回到快照的样子、没有生效模式、几何记录
// 作废），桌面记录被整组写回带回 ESMART2，开关要它在 CLUSTER2。回 NULL 时已记 FAIL。
static PRKG_DISP BackRigUp(PGPU_DEVICE *OutDev)
{
  PGPU_DEVICE Dev = KmdDevAdd();
  *OutDev = Dev;
  KmdIfaceInstall(Dev);
  (VOID)kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, Vop2Write, NULL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  RkgDispSetParams(0, 1);
  NTSTATUS st = RkgDispCreate(Dev);
  PRKG_DISP Disp = Dev->Disp;
  KCHECK(NT_SUCCESS(st) && Disp != NULL && Disp->Vop2 != NULL, "RkgDispCreate: status 0x%08lx, context %p, vop2 mapped %p", st,
    Disp, Disp ? (PVOID)Disp->Vop2 : NULL);
  if (!Disp || !Disp->Vop2) return NULL;

  // 接管之后：固件帧缓冲可用、第一个口在出帧，桌面开关 DeskCluster 3
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  Disp->FirstPortModeset = 1;
  Disp->Post.FwScanPa = BACK_FW_SCAN_PA;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  Disp->Desk.DeskCluster = BACK_DESK_CLUSTER;
  Disp->Desk.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_CLUSTER1;
  // 接管时搬过一次：->cluster2 tries 1 ok 1
  InterlockedExchange(&Disp->Desk.DeskSwTries[0], BACK_SW_TRIES);
  InterlockedExchange(&Disp->Desk.DeskSwOk[0], BACK_SW_TRIES);
  // 接管快照：有效，Cluster 与混合器各项取到；ESMART2 的 REGION0_CTRL（窗口块槽 3）按项表的偏移取到。它的值不参与
  // 搬窗口的判定，只看这一项在不在。
  RKG_DISP_SNAP_ITEM It;
  RtlZeroMemory(&It, sizeof It);
  uint32_t found = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, &It);
  Disp->Post.Port0Snap.Valid = 1;
  Disp->Post.Port0Snap.ClusterValid = 1;
  Disp->Post.Port0Snap.Win[3].Off = It.Off;
  Disp->Post.Port0Snap.Win[3].Val = 0;
  if (Disp->Post.Port0Snap.WinCount < 4u) Disp->Post.Port0Snap.WinCount = 4u;
  // 固件时序（接管时读的 VP2 时序与快照时钟）；PHY0 已回到快照的样子
  Disp->Post.Timing.Valid = 1;
  Disp->Post.Timing.HTotalHsEnd = BACK_FW_HT;
  Disp->Post.Timing.HactStEnd = BACK_FW_HACT;
  Disp->Post.Timing.VTotalVsEnd = BACK_FW_VT;
  Disp->Post.Timing.VactStEnd = BACK_FW_VACT;
  Disp->Post.Timing.DspCtrl = BACK_FW_DSP_CTRL;
  Disp->Port0.Port0SnapClockKhz = BACK_FW_KHZ;
  Disp->Port0.Port0PhyTouched = 0;
  // 按快照写回之后：没有生效模式、几何记录作废、窗口描述不知道，桌面记录被带回 ESMART2
  Disp->Port0.Port0AppliedValid = 0;
  Disp->Port0.Port0GeomValid = 0;
  InterlockedExchange64(&Disp->Port0.Port0Win, 0);
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  // 源 1 接目标 0，它的提交序号是窗口描述所属的提交
  Disp->Tgt[RKG_DISP_PORT0].Feed = BACK_FEED_SOURCE;
  InterlockedExchange(&Disp->Src[BACK_FEED_SOURCE].CommitSeq, BACK_COMMIT_SEQ);
  KCHECK(found != 0u && It.Off != 0u, "snapshot item of the esmart2 REGION0_CTRL (window block slot 3) found at 0x%04x", (UINT)It.Off);
  return Disp;
}

static VOID BackRigDown(PGPU_DEVICE Dev)
{
  RkgVopMmuSetReady(0);
  if (Dev->Disp) RkgDispDestroy(Dev);
  KmdDevRemove(Dev);
}

// 提交前的模式：固件时序那一条（与 RkgDispCalcPort0FwMode 由时序寄存器与快照时钟算出的同一条）
static RKG_DISP_EDID_MODE FwMode(VOID)
{
  RKG_DISP_EDID_MODE m;
  RtlZeroMemory(&m, sizeof m);
  m.ClockKhz = BACK_FW_KHZ;
  m.HDisplay = (uint16_t)BACK_FW_W;
  m.HTotal = (uint16_t)BACK_FW_HTOTAL;
  m.VDisplay = (uint16_t)BACK_FW_H;
  m.VTotal = (uint16_t)BACK_FW_VTOTAL;
  return m;
}

// 调用之前的三个前提读数（开发板黑屏时的 gpudiag desk 行）与调用之后的核对共用
static VOID CheckBefore(PRKG_DISP Disp)
{
  ULONG w0 = Disp->Desk.DeskWin[RKG_DISP_PORT0];
  ULONG w1 = Disp->Desk.DeskWin[RKG_DISP_PORT1];
  KCHECK(w0 == RKG_DISP_WIN_ESMART2 && RkgDispCalcDeskMstOff(RKG_DISP_PORT0, w0) == BACK_MST_ESMART2 &&
    RkgDispCalcDeskMstOff(RKG_DISP_PORT1, w1) == BACK_MST_PORT1 && Disp->Desk.DeskCluster == BACK_DESK_CLUSTER &&
    Disp->Desk.DeskSwTries[0] == BACK_SW_TRIES && Disp->Desk.DeskSwOk[0] == BACK_SW_TRIES,
    "before: port0 desktop %lu (mst 0x%04x, want ESMART2 mst 0x%04x), port1 desktop %lu (mst 0x%04x, want 0x%04x), "
    "DeskCluster %lu (want %u), ->cluster2 tries %ld ok %ld (want %d and %d)", w0,
    (UINT)RkgDispCalcDeskMstOff(RKG_DISP_PORT0, w0), BACK_MST_ESMART2, w1, (UINT)RkgDispCalcDeskMstOff(RKG_DISP_PORT1, w1),
    BACK_MST_PORT1, Disp->Desk.DeskCluster, BACK_DESK_CLUSTER, Disp->Desk.DeskSwTries[0], Disp->Desk.DeskSwOk[0], BACK_SW_TRIES,
    BACK_SW_TRIES);
}

// 调用之后桌面记录与计数：搬回 CLUSTER2，->cluster2 的次数与成功次数各加 1，层 0 几何作废
static VOID CheckReclaimed(PRKG_DISP Disp, LONG Tries0, LONG Ok0, ULONG Mark, const char *Label)
{
  ULONG w0 = Disp->Desk.DeskWin[RKG_DISP_PORT0];
  KCHECK(w0 == RKG_DISP_WIN_CLUSTER2 && RkgDispCalcDeskMstOff(RKG_DISP_PORT0, w0) == BACK_MST_CLUSTER2,
    "%s: port0 desktop %lu mst 0x%04x (want CLUSTER2 %u mst 0x%04x, the board reading after the reboot)", Label, w0,
    (UINT)RkgDispCalcDeskMstOff(RKG_DISP_PORT0, w0), RKG_DISP_WIN_CLUSTER2, BACK_MST_CLUSTER2);
  KCHECK(Disp->Desk.DeskSwTries[0] == Tries0 + 1 && Disp->Desk.DeskSwOk[0] == Ok0 + 1 && Disp->Desk.DeskSwLastDir == 0 &&
    Disp->Desk.DeskSwLastResult == (LONG)RKG_DISP_DESK_R_OK,
    "%s: ->cluster2 tries %ld ok %ld (want %ld and %ld), last dir %ld result %ld (want 0 and ok %u)", Label,
    Disp->Desk.DeskSwTries[0], Disp->Desk.DeskSwOk[0], Tries0 + 1, Ok0 + 1, Disp->Desk.DeskSwLastDir, Disp->Desk.DeskSwLastResult,
    RKG_DISP_DESK_R_OK);
  KCHECK(Disp->Desk.DeskL0[RKG_DISP_PORT0].Valid == 0u && KmdLogFind(Mark, "moved back to cluster2") != NULL &&
    KmdLogFind(Mark, "port 0 desktop stays on esmart2") == NULL,
    "%s: layer 0 geometry record %u (want 0: the next flip writes the whole cluster2 table), 'moved back to cluster2' "
    "logged, no 'stays on esmart2' line", Label, (UINT)Disp->Desk.DeskL0[RKG_DISP_PORT0].Valid);
}

// ---- 1. 提交前的模式就是固件时序 --------------------------------------------------------------------------------------
static VOID TestBackFwRecord(ULONG Scaling, const char *ScalingName)
{
  char name[64];
  (VOID)snprintf(name, sizeof name, "disp-back-fw-record-%s", ScalingName);
  KmdCaseBegin(name);
  PGPU_DEVICE Dev = NULL;
  PRKG_DISP Disp = BackRigUp(&Dev);
  if (!Disp) {
    BackRigDown(Dev);
    KmdCaseEnd();
    return;
  }
  // 测试开关 5 的 bit0 让第一个口那一次请求失败，换回提交前的模式时不起作用
  RKG_DISP_EDID_MODE Prev = FwMode();
  KCHECK(RkgDispCalcTestCommitFail(BACK_TEST_SWITCH, RKG_DISP_PORT0, 0u) == 1u &&
    RkgDispCalcTestCommitFail(BACK_TEST_SWITCH, RKG_DISP_PORT0, 1u) == 0u,
    "DispTestCommitFail %u: fails the port 0 request %ux%u clk %u khz (%u, want 1), not the change back (%u, want 0)",
    BACK_TEST_SWITCH, BACK_FAIL_W, BACK_FAIL_H, BACK_FAIL_KHZ,
    RkgDispCalcTestCommitFail(BACK_TEST_SWITCH, RKG_DISP_PORT0, 0u), RkgDispCalcTestCommitFail(BACK_TEST_SWITCH, RKG_DISP_PORT0, 1u));
  // 提交前的窗口：桌面 1920x1080 行距 7680 放大到 4K，按 CLUSTER2 的缩放范围算（提交前桌面就在 CLUSTER2）
  RKG_DISP_WIN_GEOM PrevGeom;
  RtlZeroMemory(&PrevGeom, sizeof PrevGeom);
  uint32_t geomOk = RkgDispCalcPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), Scaling, BACK_DESK_W, BACK_DESK_H,
    BACK_DESK_PITCH, BACK_FW_W, BACK_FW_H, &PrevGeom);
  LONG64 PrevWin = (LONG64)RkgDispCalcPort0WinPack(BACK_DESK_W, BACK_DESK_H, BACK_DESK_PITCH);
  KCHECK(geomOk == 1u && PrevGeom.Plan.DstW == BACK_FW_W && PrevGeom.Plan.DstH == BACK_FW_H && PrevGeom.Plan.FactorX != 0u &&
    PrevWin != 0,
    "pre-commit window %ux%u pitch %u -> %ux%u, scaling %lu (%s): geometry %u, target rect %ux%u, factor x 0x%x (want != 0)",
    BACK_DESK_W, BACK_DESK_H, BACK_DESK_PITCH, BACK_FW_W, BACK_FW_H, Scaling, ScalingName, geomOk,
    (UINT)PrevGeom.Plan.DstW, (UINT)PrevGeom.Plan.DstH, (UINT)PrevGeom.Plan.FactorX);
  CheckBefore(Disp);
  LONG tries0 = Disp->Desk.DeskSwTries[0];
  LONG ok0 = Disp->Desk.DeskSwOk[0];
  ULONG mark = KmdLogMark();

  uint32_t res = RkgDispCommitPort0Back(Disp, &Prev, 1, 0, BACK_DESK_PITCH, PrevWin, &PrevGeom, 1u);

  // 结果：回到提交前的模式（只记录），Commit 照样判失败，返回值同开发板
  uint32_t results[RKG_DISP_PORT_COUNT] = { 0 };
  uint32_t backMask = 0xFFFFFFFFu;
  results[RKG_DISP_PORT0] = res;
  results[RKG_DISP_PORT1] = RKG_DISP_MODESET_SAME;
  uint32_t fail = RkgDispCalcCommitResult(results, RKG_DISP_PORT_COUNT, &backMask);
  KCHECK(res == RKG_DISP_MODESET_BACK && fail == 1u && backMask == 0u &&
    (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED == BACK_COMMIT_STATUS,
    "RkgDispCommitPort0Back: %u (want BACK %u); commit fails %u (want 1), back mask 0x%x (want 0), status 0x%08lx (want 0x%08x)",
    res, RKG_DISP_MODESET_BACK, fail, backMask, (ULONG)STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED, BACK_COMMIT_STATUS);
  KCHECK(Disp->Port0.Port0AppliedValid == 1 && Disp->Port0.Port0Applied.HDisplay == BACK_FW_W && Disp->Port0.Port0Applied.VDisplay == BACK_FW_H &&
    Disp->Port0.Port0Applied.ClockKhz == BACK_FW_KHZ && Disp->Port0.Port0AppliedPitch == BACK_DESK_PITCH &&
    KmdLogFind(mark, "is the firmware timing the snapshot write back restored") != NULL,
    "applied mode recorded again: valid %lu, %ux%u clk %u khz pitch %lu (want %ux%u clk %u khz pitch %u), "
    "'firmware timing the snapshot write back restored' logged", Disp->Port0.Port0AppliedValid, (UINT)Disp->Port0.Port0Applied.HDisplay,
    (UINT)Disp->Port0.Port0Applied.VDisplay, (UINT)Disp->Port0.Port0Applied.ClockKhz, Disp->Port0.Port0AppliedPitch, BACK_FW_W, BACK_FW_H,
    BACK_FW_KHZ, BACK_DESK_PITCH);
  CheckReclaimed(Disp, tries0, ok0, mark, "after the change back");
  // 窗口描述记成待写：下一笔翻页按 CLUSTER2 写 1920x1080 行距 7680，属于源 1 的提交 #4
  LONG64 win = InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0);
  KCHECK(win == PrevWin && Disp->Port0.Port0GeomValid == 1 && InterlockedCompareExchange(&Disp->Port0.Port0WantDone, 0, 0) == 0 &&
    InterlockedCompareExchange(&Disp->Port0.Port0WantSeq, 0, 0) == BACK_COMMIT_SEQ,
    "window description 0x%016llx (want %ux%u pitch %u = 0x%016llx), geometry valid %lu, written %ld (want 0: the next flip "
    "writes it), commit #%ld (want #%d)", (ULONGLONG)win, BACK_DESK_W, BACK_DESK_H, BACK_DESK_PITCH, (ULONGLONG)PrevWin,
    Disp->Port0.Port0GeomValid, InterlockedCompareExchange(&Disp->Port0.Port0WantDone, 0, 0),
    InterlockedCompareExchange(&Disp->Port0.Port0WantSeq, 0, 0), BACK_COMMIT_SEQ);
  BackRigDown(Dev);
  KmdCaseEnd();
}

// ---- 2. 提交前没有生效模式 ----------------------------------------------------------------------------------------------
// 写回之后就是提交前的样子，不再换模式，也没有提交前的几何：只搬记录，窗口由之后的翻页按主表面打开。
static VOID TestBackNoApplied(VOID)
{
  KmdCaseBegin("disp-back-no-applied");
  PGPU_DEVICE Dev = NULL;
  PRKG_DISP Disp = BackRigUp(&Dev);
  if (!Disp) {
    BackRigDown(Dev);
    KmdCaseEnd();
    return;
  }
  RKG_DISP_EDID_MODE Prev = FwMode();
  CheckBefore(Disp);
  LONG tries0 = Disp->Desk.DeskSwTries[0];
  LONG ok0 = Disp->Desk.DeskSwOk[0];
  ULONG mark = KmdLogMark();

  uint32_t res = RkgDispCommitPort0Back(Disp, &Prev, 0, 0, 0, 0, NULL, 0u);

  KCHECK(res == RKG_DISP_MODESET_BACK && Disp->Port0.Port0AppliedValid == 0 &&
    KmdLogFind(mark, "no applied mode before this commit") != NULL,
    "RkgDispCommitPort0Back without a pre-commit mode: %u (want BACK %u), applied valid %lu (want 0), "
    "'no applied mode before this commit' logged", res, RKG_DISP_MODESET_BACK, Disp->Port0.Port0AppliedValid);
  CheckReclaimed(Disp, tries0, ok0, mark, "no pre-commit mode");
  BackRigDown(Dev);
  KmdCaseEnd();
}

// ---- 3. dispout_vidpn.c：链路能力日志（RkgDispLinkCapsLog，经 UpdateMonitorLinkInfo）与两处文件级清零 ---------------------
// 同一目标同一结果只写全一行、之后只计数，结果变化（第一个口归固件时带原因）再写一行；目标 1 无 EDID 报 0。
static VOID TestLinkCapsLog(VOID)
{
  KmdCaseBegin("disp-link-caps-log");
  PGPU_DEVICE Dev = NULL;
  PRKG_DISP Disp = BackRigUp(&Dev);
  if (!Disp) {
    BackRigDown(Dev);
    KmdCaseEnd();
    return;
  }
  DXGKARG_UPDATEMONITORLINKINFO Arg;
  RKG_DISP_EDID_INFO Info;
  ULONG wantCaps;
  NTSTATUS st;

  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) | RKG_DISP_PORT_BIT(RKG_DISP_TGT_DP);
  Disp->FirstPortModeset = 1;
  Disp->Output.HdrCaps = 1;
  Disp->Tgt[RKG_DISP_PORT0].EdidValid = 0;
  Disp->Tgt[RKG_DISP_PORT0].EdidLen = 0;
  Disp->Tgt[RKG_DISP_PORT0].EdidInfoValid = 1;
  RtlZeroMemory(&Info, sizeof(Info));
  Info.Stereo3d = 1;
  Info.HasCtaColorimetry = 1;
  Info.CtaBt2020 = 1;
  Info.CtaXvYcc = 1;
  Info.HasCtaHdrStatic = 1;
  Info.CtaHdrSt2084 = 1;
  Info.CtaHdrGamma = 1;
  Disp->Tgt[RKG_DISP_PORT0].EdidInfo = Info;
  wantCaps = RkgDispCalcMonitorLinkCaps(&Info, 0u);

  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_PORT0;
  ULONG mark = KmdLogMark();
  st = RkgDispUpdateMonitorLinkInfo(Dev, &Arg);
  KCHECK(NT_SUCCESS(st) && wantCaps == (RKG_DISP_MLINK_CAP_STEREO | RKG_DISP_MLINK_CAP_WIDE_COLOR | RKG_DISP_MLINK_CAP_HIGH_COLOR) &&
           Arg.MonitorLinkInfo.Capabilities.Value == wantCaps &&
           Arg.MonitorLinkInfo.DitheringSupport.Rgb == D3DKMDT_BITS_PER_COMPONENT_08 &&
           mgDispLinkCapsSeen[RKG_DISP_PORT0] == 1 && mgDispLinkCapsLast[RKG_DISP_PORT0] == wantCaps &&
           mgDispLinkCapsCount[RKG_DISP_PORT0] == 1 &&
           KmdLogFind(mark, "link info: target 0 caps 0x7") != NULL &&
           KmdLogFind(mark, "stereo yes (stereo3d 1)") != NULL &&
           KmdLogFind(mark, "wide color yes (colorimetry block 1: bt2020 1 xvycc 1)") != NULL &&
           KmdLogFind(mark, "hdr yes (hdr static metadata block 1: st2084 1 hdr gamma 1)") != NULL &&
           KmdLogFind(mark, "dithering rgb 8bpc supported") != NULL,
         "UpdateMonitorLinkInfo target 0 stereo+wide+hdr: status 0x%08lx, caps 0x%lx (want 0x%lx), dithering %lu, "
         "link caps seen %lu last 0x%lx count %lu (want 1, 0x%lx, 1), full link line %lu",
         (ULONG)st, (ULONG)Arg.MonitorLinkInfo.Capabilities.Value, wantCaps,
         (ULONG)Arg.MonitorLinkInfo.DitheringSupport.Rgb, mgDispLinkCapsSeen[0], mgDispLinkCapsLast[0],
         mgDispLinkCapsCount[0], wantCaps, KmdLogCount(mark, "link info: target 0 caps"));

  // 同一结果再调一次：计数加 1，日志仍只有一行
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_PORT0;
  st = RkgDispUpdateMonitorLinkInfo(Dev, &Arg);
  KCHECK(NT_SUCCESS(st) && Arg.MonitorLinkInfo.Capabilities.Value == wantCaps &&
           mgDispLinkCapsCount[RKG_DISP_PORT0] == 2 && KmdLogCount(mark, "link info: target 0 caps") == 1 && KmdLogFind(mark, "1 so far") != NULL,
         "UpdateMonitorLinkInfo target 0 same result again: status 0x%08lx, caps 0x%lx, count %lu (want 2), "
         "detail lines %lu (want 1), occurrence %lu in the line", (ULONG)st, (ULONG)Arg.MonitorLinkInfo.Capabilities.Value,
         mgDispLinkCapsCount[0], KmdLogCount(mark, "link info: target 0 caps"), mgDispLinkCapsCount[0]);

  // 第一个口归固件：结果变 0 且带原因（Key 的 bit8）：重写一行
  Disp->FirstPortModeset = 0;
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_PORT0;
  st = RkgDispUpdateMonitorLinkInfo(Dev, &Arg);
  KCHECK(NT_SUCCESS(st) && Arg.MonitorLinkInfo.Capabilities.Value == 0 &&
           mgDispLinkCapsSeen[RKG_DISP_PORT0] == 1 && mgDispLinkCapsLast[RKG_DISP_PORT0] == 0x100u &&
           mgDispLinkCapsCount[RKG_DISP_PORT0] == 3 && KmdLogCount(mark, "link info: target 0 caps") == 2 &&
           KmdLogFind(mark, "the first port is owned by firmware (FirstPortModeset 0)") != NULL,
         "UpdateMonitorLinkInfo target 0 owned by firmware: status 0x%08lx, caps 0x%lx (want 0), last key 0x%lx (want 0x100), "
         "count %lu (want 3), detail lines %lu (want 2), reason line %lu", (ULONG)st,
         (ULONG)Arg.MonitorLinkInfo.Capabilities.Value, mgDispLinkCapsLast[0], mgDispLinkCapsCount[0],
         KmdLogCount(mark, "link info: target 0 caps"), KmdLogCount(mark, "the first port is owned by firmware"));

  // 目标 1 没有 EDID：报 0，仍写一行全行（另一个目标的去重各自独立）
  Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid = 0;
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_PORT1;
  st = RkgDispUpdateMonitorLinkInfo(Dev, &Arg);
  KCHECK(NT_SUCCESS(st) && Arg.MonitorLinkInfo.Capabilities.Value == 0 &&
           mgDispLinkCapsSeen[RKG_DISP_PORT1] == 1 && mgDispLinkCapsLast[RKG_DISP_PORT1] == 0 &&
           mgDispLinkCapsCount[RKG_DISP_PORT1] == 1 && KmdLogCount(mark, "link info: target 1 caps 0x0") == 1,
         "UpdateMonitorLinkInfo target 1 without EDID: status 0x%08lx, caps 0x%lx (want 0), seen %lu last 0x%lx count %lu "
         "(want 1, 0, 1), target 1 lines %lu (want 1)", (ULONG)st, (ULONG)Arg.MonitorLinkInfo.Capabilities.Value,
         mgDispLinkCapsSeen[1], mgDispLinkCapsLast[1], mgDispLinkCapsCount[1], KmdLogCount(mark, "link info: target 1 caps 0x0"));

  BackRigDown(Dev);
  KmdCaseEnd();
}

// 两个文件级清零函数（dispout_vidpn.c 与 dispout_flip.c 的同组）：dispout_vidpn.c 被本程序直接包含，静态记录可直接摆非 0 再核对。
static VOID TestVidpnLogAndTdrReset(VOID)
{
  KmdCaseBegin("disp-vidpn-log-reset");
  (VOID)InterlockedExchange(&RkgDispSignalLogSeq, 11);
  (VOID)InterlockedExchange(&RkgDispCloneSrcEmptyLogSeq, 12);
  (VOID)InterlockedExchange(&RkgDispEnumSrcSideNoFitLogSeq, 13);
  (VOID)InterlockedExchange(&RkgDispEnumTgtSideNoFitLogSeq, 14);
  for (ULONG i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    mgDispHdrSrcExclSeen[i] = 0x10u + i;
    mgDispHdrSrcExclCount[i] = 0x20u + i;
    (VOID)InterlockedExchange(&RkgDispPinnedModeMissCount[i], 1 + (LONG)i);
    mgDispLinkCapsSeen[i] = 1u;
    mgDispLinkCapsLast[i] = 0x107u;
    mgDispLinkCapsCount[i] = 3u + i;
    mgDispStimWire0Count[i] = 5u + i;
  }
  (VOID)InterlockedExchange(&mgDispDpTgtWhySeen, 0x15);
  (VOID)InterlockedExchange(&mgDispDpIlaceSeen, 0x16);
  (VOID)InterlockedExchange(&RkgDispCloneSrcLogSig, 0x12345);
  for (ULONG i = 0; i < RKG_DISP_REJECT_MAX; i++) {
    (VOID)InterlockedExchange(&RkgDispRejectSeen[i], 1 + (LONG)i);
    (VOID)InterlockedExchange(&RkgDispRejectCount[i], 2 + (LONG)i);
  }
  mgDispBehaviorSeen = 1;
  mgDispBehaviorLastReq = 2;
  mgDispBehaviorLastSat = 3;
  mgDispBehaviorLastNot = 4;
  mgDispBehaviorCount = 5;
  mgDispBehaviorNullSeen = 6;
  mgDispBehaviorNullCount[0] = 7;
  mgDispBehaviorNullCount[1] = 8;
  mgDispStimWire0Seen = 0x9;
  mgDispContentSeen = 0xA;
  mgDispContentCount[0] = 0xB;
  mgDispContentCount[1] = 0xC;

  RkgDispVidpnLogOnceReset();

  ULONG64 Left = 0;
  Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispSignalLogSeq, 0, 0);
  Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispCloneSrcEmptyLogSeq, 0, 0);
  Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispEnumSrcSideNoFitLogSeq, 0, 0);
  Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispEnumTgtSideNoFitLogSeq, 0, 0);
  for (ULONG i = 0; i < RKG_DISP_TGT_COUNT; i++) {
    Left += mgDispHdrSrcExclSeen[i] + mgDispHdrSrcExclCount[i];
    Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispPinnedModeMissCount[i], 0, 0);
    Left += mgDispLinkCapsSeen[i] + mgDispLinkCapsLast[i] + mgDispLinkCapsCount[i];
    Left += mgDispStimWire0Count[i];
  }
  Left += (ULONG64)(ULONG)InterlockedCompareExchange(&mgDispDpTgtWhySeen, 0, 0);
  Left += (ULONG64)(ULONG)InterlockedCompareExchange(&mgDispDpIlaceSeen, 0, 0);
  Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispCloneSrcLogSig, 0, 0);
  for (ULONG i = 0; i < RKG_DISP_REJECT_MAX; i++) {
    Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispRejectSeen[i], 0, 0);
    Left += (ULONG64)(ULONG)InterlockedCompareExchange(&RkgDispRejectCount[i], 0, 0);
  }
  Left += mgDispBehaviorSeen + mgDispBehaviorLastReq + mgDispBehaviorLastSat + mgDispBehaviorLastNot;
  Left += mgDispBehaviorCount + mgDispBehaviorNullSeen + mgDispBehaviorNullCount[0] + mgDispBehaviorNullCount[1];
  Left += mgDispStimWire0Seen + mgDispContentSeen + mgDispContentCount[0] + mgDispContentCount[1];
  KCHECK(Left == 0, "RkgDispVidpnLogOnceReset leaves every once-only record at 0 (sum of all fields %llu)", Left);

  // 整卡复位关窗计数的三个文件级静态量：set 后清 0，且可重复调
  (VOID)InterlockedExchange(&RkgDispTdrHeldDp, 21);
  (VOID)InterlockedExchange(&RkgDispTdrHeldBind, 22);
  (VOID)InterlockedExchange(&RkgDispTdrHeldLit, 23);
  RkgDispVidPnTdrHeldReset();
  LONG held0 = InterlockedCompareExchange(&RkgDispTdrHeldDp, 0, 0) + InterlockedCompareExchange(&RkgDispTdrHeldBind, 0, 0) +
               InterlockedCompareExchange(&RkgDispTdrHeldLit, 0, 0);
  RkgDispVidPnTdrHeldReset();
  LONG held1 = InterlockedCompareExchange(&RkgDispTdrHeldDp, 0, 0) + InterlockedCompareExchange(&RkgDispTdrHeldBind, 0, 0) +
               InterlockedCompareExchange(&RkgDispTdrHeldLit, 0, 0);
  KCHECK(held0 == 0 && held1 == 0, "RkgDispVidPnTdrHeldReset clears dp/bind/lit held counts: sum %ld then %ld (want 0)", held0, held1);
  KmdCaseEnd();
}

// ---- 4. dispout_pwr.c：RkgDispPwrClusterDown（停机路径访问 Cluster 窗口块前的电源域判定） -------------------------------
static VOID TestPwrClusterDown(VOID)
{
  KmdCaseBegin("disp-pwr-cluster-down");
  PGPU_DEVICE Dev = NULL;
  PRKG_DISP Disp = BackRigUp(&Dev);
  if (!Disp) {
    BackRigDown(Dev);
    KmdCaseEnd();
    return;
  }
  // 1. PwrPdOff 0：直接放行，不读寄存器、不计数
  ULONG t0 = kshim_mmio_trace_count();
  BOOLEAN b = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_CLUSTER2, "selftest");
  KCHECK(!b && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 0 && kshim_mmio_trace_count() == t0,
         "ClusterDown with PwrPdOff 0: ret %u, skips %ld (want 0), %lu access(es) (want 0)", (UINT)b,
         InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0), kshim_mmio_trace_count() - t0);

  // 2. PwrPdOff 1，SYS_STATUS0 为开发板读数（Cluster 域都开着）：放行，不计数
  (VOID)InterlockedExchange(&Disp->Pwr.PwrPdOff, 1);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  b = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_CLUSTER2, "selftest");
  KCHECK(!b && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 0 &&
           InterlockedCompareExchange64(&Disp->Pwr.PwrWinSkipSeen, 0, 0) == 0,
         "ClusterDown with PwrPdOff 1, SYS_STATUS0 0x%08x (cluster domains on): ret %u, skips %ld, seen 0x%llx (want 0, 0, 0)",
         BOARD_SYS_STATUS0, (UINT)b, InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0),
         (ULONGLONG)InterlockedCompareExchange64(&Disp->Pwr.PwrWinSkipSeen, 0, 0));

  // 3. 父域 CLUSTER0 关着（bit8）：CLUSTER2 被挡、计数，原因只写一次（第 5 位 = RKG_DISP_PWR_SKIP_STOP）
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0 | (1u << 8));
  ULONG mark = KmdLogMark();
  BOOLEAN b1 = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_CLUSTER2, "selftest");
  BOOLEAN b2 = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_CLUSTER2, "selftest");
  KCHECK(b1 && b2 && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 2 &&
           (InterlockedCompareExchange64(&Disp->Pwr.PwrWinSkipSeen, 0, 0) & (1ll << 5)) != 0 &&
           KmdLogCount(mark, "window block access skipped (stop and write back, selftest)") == 1 &&
           KmdLogFind(mark, "CLUSTER2") != NULL && KmdLogFind(mark, "is in a power domain that is off") != NULL &&
           KmdLogFind(mark, "PwrPdOff 1") != NULL,
         "ClusterDown parent off: ret %u %u, skips %ld (want 2), seen 0x%llx (want bit5), reason lines %lu (want 1)",
         (UINT)b1, (UINT)b2, InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0),
         (ULONGLONG)InterlockedCompareExchange64(&Disp->Pwr.PwrWinSkipSeen, 0, 0),
         KmdLogCount(mark, "window block access skipped (stop and write back, selftest)"));

  // 4. 不是 Cluster 的窗口：始终放行、不计数
  b = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_ESMART2, "selftest");
  KCHECK(!b && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 2,
         "ClusterDown on ESMART2 (not a cluster window): ret %u (want 0), skips %ld (want 2)", (UINT)b,
         InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0));

  // 5. CLUSTER0 自己关着（bit8）：被挡、继续计数，原因已写过不再写
  b = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_CLUSTER0, "selftest");
  KCHECK(b && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 3 &&
           KmdLogCount(mark, "window block access skipped (stop and write back") == 1,
         "ClusterDown CLUSTER0 self off: ret %u (want 1), skips %ld (want 3), reason lines %lu (want 1)", (UINT)b,
         InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0), KmdLogCount(mark, "window block access skipped (stop and write back"));

  // 6. 父域开着、CLUSTER2 自己关着（bit10）：被挡、计数
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0 | (1u << 10));
  b = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_CLUSTER2, "selftest");
  KCHECK(b && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 4 &&
           KmdLogCount(mark, "window block access skipped (stop and write back") == 1,
         "ClusterDown CLUSTER2 self off: ret %u (want 1), skips %ld (want 4), reason lines %lu (want 1)", (UINT)b,
         InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0), KmdLogCount(mark, "window block access skipped (stop and write back"));

  // 7. 空上下文与不是窗口的编号：放行
  KCHECK(!RkgDispPwrClusterDown(NULL, RKG_DISP_WIN_CLUSTER2, "selftest") &&
           !RkgDispPwrClusterDown(Disp, 200u, "selftest") &&
           InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 4,
         "ClusterDown NULL context / window 200: ret 0, skips %ld (want 4)", InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0));

  (VOID)InterlockedExchange(&Disp->Pwr.PwrPdOff, 0);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  BackRigDown(Dev);
  KmdCaseEnd();
}

// ---- 5. dispout_audio.c：Port0Ensure（配置 / 已开着 / 跳过 / 关包）与状态快照 / 启动停止 --------------------------------
#define AUDIO_HDMI(off) (RKG_DISP_HDMI0_PHYS + (off))
static VOID AudioEdidFill(UCHAR Edid[256])
{
  RtlZeroMemory(Edid, 256);
  Edid[0] = 0x00; Edid[1] = 0xFF; Edid[2] = 0xFF; Edid[3] = 0xFF;
  Edid[4] = 0xFF; Edid[5] = 0xFF; Edid[6] = 0xFF; Edid[7] = 0x00;
  Edid[126] = 1;                       // 一个扩展块
  Edid[128] = 0x02;                    // CTA-861
  Edid[129] = 3;                       // revision 3
  Edid[130] = 0;                       // 没有数据块、没有 DTD
  Edid[131] = 0x40;                    // CTA 扩展块头 byte3 bit6：声明基本音频
}

static VOID TestAudioPort0AndStatus(VOID)
{
  KmdCaseBegin("disp-audio-port0-status");
  PGPU_DEVICE Dev = NULL;
  PRKG_DISP Disp = BackRigUp(&Dev);
  if (!Disp) {
    BackRigDown(Dev);
    KmdCaseEnd();
    return;
  }
  (VOID)kshim_mmio_add("hdmi0", RKG_DISP_HDMI0_PHYS, RKG_DISP_HDMIQP_HDMI_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("cru", RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  UCHAR Edid[256];
  AudioEdidFill(Edid);

  Disp->FirstPortModeset = 1;
  Disp->Port0.Port0AppliedValid = 1;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  Disp->Tgt[RKG_DISP_PORT0].Connected = 1;
  Disp->Tgt[RKG_DISP_PORT0].EdidValid = 1;
  Disp->Tgt[RKG_DISP_PORT0].EdidLen = 256;
  RtlCopyMemory(Disp->Tgt[RKG_DISP_PORT0].Edid, Edid, sizeof Edid);
  kshim_mmio_poke32(AUDIO_HDMI(RKG_DISP_HDMIQP_CMU_STATUS), 0u);
  kshim_mmio_poke32(AUDIO_HDMI(RKG_DISP_AUDIO_REG_SWDISABLE), 0x00000405u);

  // 1. 未打开：Port0Ensure 选配置，回调 Port1Apply 写 14 笔音频寄存器，返回 TRUE；SWDISABLE 只清音频位
  ULONG mark = KmdLogMark();
  BOOLEAN ok = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_KEEP_FW, 48000u);
  ULONG pkt = kshim_mmio_peek32(AUDIO_HDMI(RKG_DISP_AUDIO_REG_PKT_EN));
  ULONG sw = kshim_mmio_peek32(AUDIO_HDMI(RKG_DISP_AUDIO_REG_SWDISABLE));
  const ULONG allPkt = RKG_DISP_AUDIO_PKTEN_ACR | RKG_DISP_AUDIO_PKTEN_AUDS | RKG_DISP_AUDIO_PKTEN_AMD | RKG_DISP_AUDIO_PKTEN_AUDI;
  KCHECK(ok && pkt == allPkt && sw == 0x00000005u &&
           KmdLogFind(mark, "port 0 config: writing 14 audio registers") != NULL &&
           KmdLogFind(mark, "port 0 config: audio packets on at 48000 khz") != NULL &&
           KmdLogFind(mark, "port 0 config: readback audpkt_acr_control0") != NULL,
         "Port0Ensure first config: ret %u (want 1), pkt_en 0x%lx (want 0x%lx), swdisable 0x%lx (want 0x5), intro %lu, "
         "done %lu, readback %lu", (UINT)ok, pkt, allPkt, sw, KmdLogCount(mark, "port 0 config: writing 14 audio registers"),
         KmdLogCount(mark, "port 0 config: audio packets on at 48000 khz"), KmdLogCount(mark, "port 0 config: readback audpkt_acro"));

  // 2. 已按同一字符率打开：选 KEEP，不写寄存器，返回 TRUE；一行只写第一次，第二次只计数
  mark = KmdLogMark();
  ULONG t0 = kshim_mmio_trace_count();
  BOOLEAN keep1 = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_SAME, 48000u);
  BOOLEAN keep2 = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_LAYER, 48000u);
  KCHECK(keep1 && keep2 && kshim_mmio_trace_count() == t0 &&
           KmdLogCount(mark, "port 0 config after no register written: audio packets are already on at 48000 khz") == 1 &&
           KmdLogCount(mark, "port 0 config after layer only: audio packets are already on") == 0,
         "Port0Ensure keep: ret %u %u (want 1, 1), %lu audio register access(es) (want 0), keep lines %lu (want 1 for 'no "
         "register written', 0 for 'layer only')", (UINT)keep1, (UINT)keep2, kshim_mmio_trace_count() - t0,
         KmdLogCount(mark, "audio packets are already on"));

  // 3. 停止设备调用点：不配置、不写寄存器，返回 FALSE（原因行在之前的停止设备用例里已经写过一次，这里只核对不写硬件）
  mark = KmdLogMark();
  t0 = kshim_mmio_trace_count();
  BOOLEAN stop1 = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_STOP, 48000u);
  BOOLEAN stop2 = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_STOP, 48000u);
  KCHECK(!stop1 && !stop2 && kshim_mmio_trace_count() == t0 && KmdLogCount(mark, "port 0 config: ") == 0,
         "Port0Ensure stop: ret %u %u (want 0, 0), %lu register access(es) (want 0), config lines %lu (want 0)",
         (UINT)stop1, (UINT)stop2, kshim_mmio_trace_count() - t0, KmdLogCount(mark, "port 0 config: "));

  // 3b. 其余跳过原因：第一个口归固件（SWITCH_OFF）与非法调用点（PARAM）各写一行，不写寄存器、回 FALSE
  Disp->FirstPortModeset = 0;
  mark = KmdLogMark();
  t0 = kshim_mmio_trace_count();
  BOOLEAN swOff = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_SAME, 48000u);
  KCHECK(!swOff && kshim_mmio_trace_count() == t0 &&
           KmdLogFind(mark, "port 0 config after no register written: not configured: FirstPortModeset is 0 (hdmi0 stays with the "
                            "firmware)") != NULL &&
           KmdLogFind(mark, "FirstPortModeset 0, lit 1, connected 1, char_rate_khz 48000, pkt_open 1 at 48000 khz") != NULL,
         "Port0Ensure FirstPortModeset 0: ret %u (want 0), %lu access(es) (want 0), skip line %lu",
         (UINT)swOff, kshim_mmio_trace_count() - t0, KmdLogCount(mark, "FirstPortModeset is 0"));
  Disp->FirstPortModeset = 1;
  mark = KmdLogMark();
  BOOLEAN badPoint = RkgDispAudioPort0Ensure(Disp, 99u, 48000u);
  KCHECK(!badPoint && KmdLogFind(mark, "port 0 config after unknown: not configured: unknown call point or no input") != NULL,
         "Port0Ensure bad call point: ret %u (want 0), param line %lu (want 1)", (UINT)badPoint,
         KmdLogCount(mark, "unknown call point or no input"));

  // 4. 显示器不再声明 EDID：跳过原因 NO_EDID，并按关闭计划清 PKT_EN 三个音频包使能位（AMD 保留），返回 FALSE
  Disp->Tgt[RKG_DISP_PORT0].EdidValid = 0;
  Disp->Tgt[RKG_DISP_PORT0].EdidLen = 0;
  mark = KmdLogMark();
  BOOLEAN wb1 = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_WRITE_BACK, 48000u);
  pkt = kshim_mmio_peek32(AUDIO_HDMI(RKG_DISP_AUDIO_REG_PKT_EN));
  KCHECK(!wb1 && pkt == RKG_DISP_AUDIO_PKTEN_AMD &&
           KmdLogFind(mark, "skip audio register write: no valid edid in the cache yet") != NULL &&
           KmdLogFind(mark, "port 0 close: acr, audio sample and audio infoframe packets disabled") != NULL,
         "Port0Ensure with EDID cleared: ret %u (want 0), pkt_en 0x%lx (want 0x%lx: ACR/AUDS/AUDI cleared, AMD kept), skip line %lu, "
         "close line %lu", (UINT)wb1, pkt, RKG_DISP_AUDIO_PKTEN_AMD,
         KmdLogCount(mark, "skip audio register write"), KmdLogCount(mark, "port 0 close:"));
  // 已确知关着：同一状态再调一次不再写、不再写满日志
  mark = KmdLogMark();
  t0 = kshim_mmio_trace_count();
  wb1 = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_WRITE_BACK, 48000u);
  KCHECK(!wb1 && WritesFrom(t0) == 0 && KmdLogCount(mark, "port 0 close:") == 0 &&
           KmdLogCount(mark, "skip audio register write") == 0,
         "Port0Ensure second call with EDID cleared: ret %u (want 0), %lu write(s) (want 0), close/skip lines %lu/%lu (want 0/0)",
         (UINT)wb1, WritesFrom(t0), KmdLogCount(mark, "port 0 close:"), KmdLogCount(mark, "skip audio register write"));

  // 5. EDID 回来：再次配置成功，音频包使能位重新置起
  RtlCopyMemory(Disp->Tgt[RKG_DISP_PORT0].Edid, Edid, sizeof Edid);
  Disp->Tgt[RKG_DISP_PORT0].EdidLen = 256;
  Disp->Tgt[RKG_DISP_PORT0].EdidValid = 1;
  mark = KmdLogMark();
  ok = RkgDispAudioPort0Ensure(Disp, RKG_DISP_AUDIO_AT_LAYER, 48000u);
  pkt = kshim_mmio_peek32(AUDIO_HDMI(RKG_DISP_AUDIO_REG_PKT_EN));
  KCHECK(ok && pkt == allPkt && KmdLogFind(mark, "port 0 config: audio packets on at 48000 khz") != NULL &&
           KmdLogCount(mark, "port 0 close:") == 0,
         "Port0Ensure reconfigure after EDID returns: ret %u (want 1), pkt_en 0x%lx (want 0x%lx), done line %lu (want 1), close lines "
         "%lu (want 0)", (UINT)ok, pkt, allPkt, KmdLogCount(mark, "port 0 config: audio packets on at 48000 khz"),
         KmdLogCount(mark, "port 0 close:"));

  // 6. 状态快照 / 工作项：Start 分配工作项并强制给三个口排一份状态；BuildStatus 的结论决定同步时状态没变不排、变了排
  static DRIVER_OBJECT FakeDrv;
  RtlZeroMemory(&FakeDrv, sizeof FakeDrv);
  Disp->Tgt[RKG_DISP_PORT1].Connected = 1;
  Disp->Tgt[RKG_DISP_PORT1].EdidValid = 1;
  Disp->Tgt[RKG_DISP_PORT1].EdidLen = 256;
  RtlCopyMemory(Disp->Tgt[RKG_DISP_PORT1].Edid, Edid, sizeof Edid);
  RkgDispAudioDriverEntry(&FakeDrv);
  mark = KmdLogMark();
  RkgDispAudioStart(Disp);
  BOOLEAN started = (kshim_work_pending() == 1);
  BOOLEAN cbLog = (KmdLogFind(mark, "callback object \\Callback\\RkHdmiAudio cannot be created (status 0x") != NULL);
  kshim_work_run_all();
  KCHECK(started && cbLog && kshim_work_pending() == 0,
         "AudioStart: one status work item queued %u (want 1), callback create refusal logged %u, pending after run %lu (want 0)",
         (UINT)started, (UINT)cbLog, kshim_work_pending());

  // 同一状态同步：BuildStatus 与旧快照相同，不排工作项
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
  BOOLEAN sameQuiet = (kshim_work_pending() == 0);
  // 连接态改变：状态变化，经 Capture/Store 排一份
  Disp->Tgt[RKG_DISP_PORT1].Connected = 0;
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
  BOOLEAN changedQueued = (kshim_work_pending() == 1);
  kshim_work_run_all();
  Disp->Tgt[RKG_DISP_PORT1].Connected = 1;
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
  BOOLEAN changedBackQueued = (kshim_work_pending() == 1);
  kshim_work_run_all();
  KCHECK(sameQuiet && changedQueued && changedBackQueued && kshim_work_pending() == 0,
         "StatusSync: unchanged no work %u (want 1), disconnected queued %u (want 1), reconnected queued %u (want 1), pending %lu (want 0)",
         (UINT)sameQuiet, (UINT)changedQueued, (UINT)changedBackQueued, kshim_work_pending());

  // Capture 直接入口（调用方持 Disp->Lock）：容器 ID 出现也算状态变化
  RkgLockAcquire(&Disp->Lock);
  Disp->ContainerIdValid[RKG_DISP_PORT1] = 1;
  RtlZeroMemory(&Disp->ContainerId[RKG_DISP_PORT1], sizeof(GUID));
  Disp->ContainerId[RKG_DISP_PORT1].Data1 = 0x11223344u;
  RkgDispAudioStatusCapture(Disp, RKG_DISP_PORT1);
  RkgLockRelease(&Disp->Lock);
  BOOLEAN captureQueued = (kshim_work_pending() == 1);
  kshim_work_run_all();
  KCHECK(captureQueued && kshim_work_pending() == 0,
         "StatusCapture (lock held) with a container id: work queued %u (want 1), pending after run %lu (want 0)",
         (UINT)captureQueued, kshim_work_pending());

  // 7. 设备停止：工作项释放、停止标志挡住之后的状态同步（不再排工作项）
  RkgDispAudioShutdown();
  BOOLEAN shutQuiet = (kshim_work_pending() == 0);
  Disp->Tgt[RKG_DISP_PORT1].Connected = 0;
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
  BOOLEAN afterShutQuiet = (kshim_work_pending() == 0);
  KCHECK(shutQuiet && afterShutQuiet,
         "AudioShutdown: pending %lu, StatusSync after shutdown queues %lu (want 0 and 0): stop flag blocks new notifications",
         kshim_work_pending(), kshim_work_pending());

  // 8. 停止之后再启动：重新分配工作项、解除停止标志，强制排一份；随后再停止释放干净
  RkgDispAudioStart(Disp);
  BOOLEAN restarted = (kshim_work_pending() == 1);
  kshim_work_run_all();
  RkgDispAudioShutdown();
  KCHECK(restarted && kshim_work_pending() == 0,
         "AudioStart after shutdown: work queued %u (want 1), pending after second shutdown %lu (want 0)",
         (UINT)restarted, kshim_work_pending());

  kshim_work_run_all();
  RkgDispAudioDriverEntry(NULL);
  BackRigDown(Dev);
  KmdCaseEnd();
}

// ---- 6. dispout_flip.c：RkgDispFlipTdrDeskReset（整卡复位关窗日志的文件级计数与待写项） -------------------------------
// 翻页在整卡复位关窗标记 OLD 时写第一笔地址会记一行 "#N"；停止设备把计数清 0，下一次启动之后的第一笔又从 #1 写起。
static PMDL FlipSurface(PGPU_DEVICE Dev, ULONG64 ApAddr)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 32) - 1);
  skip.QuadPart = 0;
  PMDL m = MmAllocatePagesForMdlEx(lo, hi, skip, (SIZE_T)BOARD_FW_SCAN_LEN, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  DXGKARG_BUILDPAGINGBUFFER a;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_MAP_APERTURE_SEGMENT;
  a.MapApertureSegment.SegmentId = RKG_VOPMMU_SEG_APERTURE;
  a.MapApertureSegment.OffsetInPages = (SIZE_T)((ApAddr - RKG_VOPMMU_APERTURE_BASE_MIN) >> PAGE_SHIFT);
  a.MapApertureSegment.NumberOfPages = (SIZE_T)(BOARD_FW_SCAN_LEN >> PAGE_SHIFT);
  a.MapApertureSegment.pMdl = m;
  (VOID)RkgDxgkBuildPagingBuffer(Dev, &a);
  return m;
}

static NTSTATUS FlipSource0(PGPU_DEVICE Dev, ULONG64 Addr)
{
  DXGKARG_SETVIDPNSOURCEADDRESS A;
  RtlZeroMemory(&A, sizeof A);
  A.VidPnSourceId = 0;
  A.PrimarySegment = RKG_VOPMMU_SEG_APERTURE;
  A.PrimaryAddress.QuadPart = (LONGLONG)Addr;
  return RkgDispSetVidPnSourceAddress(Dev, &A);
}

static VOID TestFlipTdrDeskReset(VOID)
{
  KmdCaseBegin("disp-flip-tdr-desk-reset");
  PGPU_DEVICE Dev = NULL;
  PRKG_DISP Disp = BackRigUp(&Dev);
  if (!Disp) {
    BackRigDown(Dev);
    KmdCaseEnd();
    return;
  }
  // 普通翻页（源 0 接目标 0，1080p）的上下文与光圈：窗口不归本驱动描述（FirstPortModeset 0、没有窗口描述），翻页只写地址
  Disp->FirstPortModeset = 0;
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  Disp->Desk.DeskCluster = 0;
  Disp->Plane.Mpo = BOARD_MPO;
  Disp->HwCursor = RKG_DISP_DEF_HW_CURSOR;
  InterlockedExchange(&Disp->Plane.MpoCapsOn, 1);
  RKG_DISP_SOURCE *S = &Disp->Src[0];
  S->TargetMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  S->Mode.Width = BOARD_FLIP_WIDTH;
  S->Mode.Height = BOARD_FLIP_HEIGHT;
  S->Mode.Pitch = BOARD_FLIP_PITCH;
  S->Mode.Format = BOARD_FLIP_FORMAT;
  S->Mode.Rotation = D3DDDI_ROTATION_IDENTITY;
  InterlockedExchange(&S->CommitSeq, 1);
  Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
  InterlockedExchange(&Disp->SrcHidden[0], 0);
  NTSTATUS ctl = RkgDispControlInterrupt(Dev, DXGK_INTERRUPT_CRTC_VSYNC, TRUE);
  uint32_t build = RkgVopMmuTableBuild(RkgEng(Dev), BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  RkgVopMmuSetReady(1);
  PMDL Surf[2];
  Surf[0] = FlipSurface(Dev, BOARD_FLIP_AP_ADDR);
  Surf[1] = FlipSurface(Dev, BOARD_FLIP_AP_ADDR_PREV);
  KCHECK(NT_SUCCESS(ctl) && build == RKG_VOPMMU_BUILD_OK && RkgVopMmuReady(),
         "flip rig: ControlInterrupt 0x%08lx, vop_mmu table build %u, ready %u", (ULONG)ctl, build, RkgVopMmuReady());

  // 第一段复位：标记 OLD，翻页写新地址并开窗，写一行 #1
  (VOID)InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_OLD);
  ULONG mark = KmdLogMark();
  NTSTATUS st = FlipSource0(Dev, BOARD_FLIP_AP_ADDR);
  const char *line = KmdLogFind(mark, "port 0 desktop window 8 after the tdr reset: opened");
  KCHECK(NT_SUCCESS(st) && line != NULL && strstr(line, "#1)") != NULL && strstr(line, "flip, address only") != NULL &&
           strstr(line, "pa 0000000040000000") != NULL &&
           InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0) == (LONG)RKG_DISP_TDRDESK_NONE,
         "first flip after a tdr reset: status 0x%08lx, line %s, TdrDeskHold %ld (want 0)", (ULONG)st,
         line ? line : "(none)", InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0));

  // 停止设备的清零之后（RkgDispFlipTdrDeskReset）：下一段复位的第一次翻页又从 #1 数起
  RkgDispFlipTdrDeskReset();
  (VOID)InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_OLD);
  mark = KmdLogMark();
  st = FlipSource0(Dev, BOARD_FLIP_AP_ADDR_PREV);
  line = KmdLogFind(mark, "port 0 desktop window 8 after the tdr reset: opened");
  KCHECK(NT_SUCCESS(st) && line != NULL && strstr(line, "#1)") != NULL &&
           InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0) == (LONG)RKG_DISP_TDRDESK_NONE,
         "flip after RkgDispFlipTdrDeskReset: status 0x%08lx, line %s (want #1 again), TdrDeskHold %ld (want 0)", (ULONG)st,
         line ? line : "(none)", InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0));

  RkgVopMmuSetReady(0);
  if (Dev->Disp) RkgDispDestroy(Dev);
  RkgVopMmuTableTearDown(RkgEng(Dev));
  for (ULONG i = 0; i < 2; i++) {
    if (Surf[i]) {
      MmFreePagesFromMdl(Surf[i]);
      ExFreePool(Surf[i]);
    }
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ==== dispout_mode.c 的接管快照/整组写回与 dispout_vop2.c 的换窗结果 =====================================================
// 主机上没有 VOP2/PHY0/HDMI0/GRF：下面按生产代码登记的物理地址摆出这些假窗口，先按项表摆一组"固件值"，走真实入口
// RkgDispSnapshotPort0 取快照，再把每一项的掩码位翻掉，走真实入口 RkgDispRestorePort0 写回。写回之后逐项比对寄存器、
// 提交位、扫描地址、桌面窗口记录与线路/立体记账：按项表删掉或改错任何一步，这些值都对不上。

#define MODE_PHY(off)    (RKG_DISP_PHY0_PHYS + (off))
#define MODE_HDMI(off)   (RKG_DISP_HDMI0_PHYS + (off))
#define MODE_GRF(off)    (RKG_DISP_VO1_GRF_PHYS + (off))
#define MODE_VOPGRF(off) (RKG_DISP_VOP_GRF_PHYS + (off))
#define MODE_CRU(off)    (RKG_DISP_CRU_PHYS + (off))
#define MODE_SYSGRF(off) (RKG_DISP_SYS_GRF_PHYS + (off))
#define MODE_GPIO4(off)  (RKG_DISP_GPIO4_PHYS + (off))

#define MODE_ESMART2_BASE  (RKG_DISP_MST_OFF_PORT0 - RKG_DISP_WIN_YRGB_MST_OFF)
#define MODE_CLUSTER2_BASE RKG_DISP_SNAP_CLUSTER2
#define MODE_DESK_W        1920u
#define MODE_DESK_H        1080u
#define MODE_DESK_PITCH    7680u
#define MODE_DESK_ACT      ((MODE_DESK_W - 1u) | ((MODE_DESK_H - 1u) << 16))
#define MODE_DESK_VIR      (MODE_DESK_PITCH / 4u)
#define MODE_SCAN_PA       0x40000000u
#define MODE_CL_SCAN_PA    0x40001000u
#define MODE_FW_SCAN_PA    0xE5F20000u
#define MODE_VP_DSP_CTRL   RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2)
#define MODE_MST_REG       (RKG_DISP_VOP2_PHYS + RkgDispPortHw[RKG_DISP_PORT0].MstOff)

typedef struct _MODE_RIG {
  PGPU_DEVICE Dev;
  PRKG_DISP   Disp;
} MODE_RIG;

static LONG LastWriteTo(ULONG From, ULONG64 Pa)
{
  LONG Idx = -1;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write && e->Pa == Pa) Idx = (LONG)i;
  }
  return Idx;
}

static ULONG CountWritesTo(ULONG From, ULONG64 Pa)
{
  ULONG n = 0;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write && e->Pa == Pa) n++;
  }
  return n;
}

// 第一个口控制器一次性准备（VsiShutdown 的只读核对）要的几位：VO1_GRF CON3 的复用位、CON9 的 HDMI0_GRANT_SEL、
// SYS_GRF SOC_CON7 的 hdmi0 HPD 通路、GPIO4 的 TX_ON 高电平。
#define MODE_VO1_MUX_BITS   0x2E00u
#define MODE_CON9_GRANT_BIT 0x0400u
#define MODE_SOC_CON7_HPD   0x1000u

static VOID ModeRigPrepPokes(VOID)
{
  kshim_mmio_poke32(MODE_SYSGRF(RKG_DISP_SYS_GRF_SOC_STATUS1_OFF),
                    (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) | (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));
  kshim_mmio_poke32(MODE_SYSGRF(RKG_DISP_HDMIQP_SYS_CON7_OFF), MODE_SOC_CON7_HPD);
  kshim_mmio_poke32(MODE_GRF(RKG_DISP_VO_GRF_CON3_OFF), MODE_VO1_MUX_BITS);
  kshim_mmio_poke32(MODE_GRF(0x24u), MODE_CON9_GRANT_BIT);
  kshim_mmio_poke32(MODE_GPIO4(0x70u), (1u << RKG_DISP_PORT0_TX_ON_BIT));
  kshim_mmio_poke32(MODE_CRU(RKG_DISP_CRU_CLKSEL112_OFF), 0u);
  kshim_mmio_poke32(MODE_HDMI(RKG_DISP_HDMIQP_CMU_STATUS), 0u);
}

static BOOLEAN ModeRigBase(MODE_RIG *R)
{
  RtlZeroMemory(R, sizeof(*R));
  R->Dev = KmdDevAdd();
  KmdIfaceInstall(R->Dev);
  (VOID)kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, Vop2Write, NULL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  RkgDispSetParams(0, 1);
  NTSTATUS st = RkgDispCreate(R->Dev);
  R->Disp = R->Dev->Disp;
  KCHECK(NT_SUCCESS(st) && R->Disp != NULL && R->Disp->Vop2 != NULL,
         "mode rig RkgDispCreate: status 0x%08lx, context %p, vop2 %p", st, R->Disp,
         R->Disp ? (PVOID)R->Disp->Vop2 : NULL);
  if (!R->Disp || !R->Disp->Vop2) return FALSE;
  PRKG_DISP D = R->Disp;
  D->GpuDisplay = 1;
  D->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  D->FirstPortModeset = 1;
  D->Port0.FirstPortModesetRead = 1;
  D->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  (VOID)InterlockedExchange(&D->Port0.Port0LeftOff, 0);
  (VOID)InterlockedExchange(&D->Port0.Port0VpStandby, 0);
  D->Post.FwScanPa = MODE_FW_SCAN_PA;
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  D->Desk.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_CLUSTER1;
  D->HwCursor = RKG_DISP_DEF_HW_CURSOR;
  // VP2 的现行时序（1080p60 一组）：快照按它与 PHY0 读数判时钟；这里只要求快照时钟不为 0 之外的副作用稳定
  D->Post.Timing.Valid = 1;
  D->Post.Timing.HTotalHsEnd = (2200u << 16) | 32u;
  D->Post.Timing.HactStEnd = (32u << 16) | 1952u;
  D->Post.Timing.VTotalVsEnd = (1125u << 16) | 5u;
  D->Post.Timing.VactStEnd = (41u << 16) | 1080u;
  D->Post.Timing.DspCtrl = 0u;
  D->Port0.Port0AppliedValid = 1;
  RtlZeroMemory(&D->Port0.Port0Applied, sizeof(D->Port0.Port0Applied));
  D->Port0.Port0Applied.HDisplay = (uint16_t)MODE_DESK_W;
  D->Port0.Port0Applied.VDisplay = (uint16_t)MODE_DESK_H;
  D->Port0.Port0Applied.ClockKhz = 148500u;
  (VOID)InterlockedExchange64(&D->Port0.Port0Win, 0);
  (VOID)InterlockedExchange(&D->Port0.Port0WantDone, 1);
  return TRUE;
}

static VOID ModeRigRestoreWindows(MODE_RIG *R)
{
  PRKG_DISP D = R->Disp;
  (VOID)kshim_mmio_add("phy0", RKG_DISP_PHY0_PHYS, RKG_DISP_PHY_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("hdmi0", RKG_DISP_HDMI0_PHYS, 0x4000u, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("vo1grf", RKG_DISP_VO1_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("vopgrf", RKG_DISP_VOP_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("cru", RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("sysgrf", RKG_DISP_SYS_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("gpio4", RKG_DISP_GPIO4_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  ModeRigPrepPokes();
  // ESMART2 正在扫一块 1080p 的缓冲（快照不与扫描地址，换窗/交回按它判）
  kshim_mmio_poke32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_YRGB_MST_OFF), MODE_SCAN_PA);
  kshim_mmio_poke32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_VIR_OFF), MODE_DESK_VIR);
  kshim_mmio_poke32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_ACT_INFO_OFF), MODE_DESK_ACT);
  D->Post.Port0Snap.Valid = 0;
}

static VOID ModeRigDown(MODE_RIG *R)
{
  g_Vop2LiePa = 0;
  if (R->Dev != NULL) {
    if (R->Dev->Disp) RkgDispDestroy(R->Dev);
    KmdDevRemove(R->Dev);
  }
}

static ULONG64 ItemPa(const RKG_DISP_SNAP_ITEM *It)
{
  switch (It->Block) {
  case RKG_DISP_SNAP_BLK_PHY:
    return MODE_PHY(It->Off);
  case RKG_DISP_SNAP_BLK_HDMI:
    return MODE_HDMI(It->Off);
  case RKG_DISP_SNAP_BLK_GRF:
    return MODE_GRF(It->Off);
  default:
    return VOP2_REG(It->Off);
  }
}

// 摆给快照看的"固件值"：掩码位取一个可辨认的图案；窗口几何两项按 1920x1080 行距 7680 摆（写回之后据此断言 Port0Win）；
// VP2 的 DSP_CTRL 不带待机位；HDMI 的 PKT_EN 带上四个音频包使能（写回之后按它核对音频没有额外改写）。
static ULONG ItemOrigValue(const RKG_DISP_SNAP_ITEM *It)
{
  ULONG Pat = 0x5A5A0000u | (It->Block << 8) | It->Slot;
  ULONG Low = Pat & It->Mask;

  if (It->Block == RKG_DISP_SNAP_BLK_WIN && It->Slot == 4u) Low = MODE_DESK_VIR;
  if (It->Block == RKG_DISP_SNAP_BLK_WIN && It->Slot == 5u) Low = MODE_DESK_ACT;
  if (It->Block == RKG_DISP_SNAP_BLK_VP2 && It->Slot == 0u) Low &= 0x7FFFFFFFu;
  if (It->Block == RKG_DISP_SNAP_BLK_HDMI && It->Slot == 4u) {
    Low |= (RKG_DISP_AUDIO_PKTEN_ACR | RKG_DISP_AUDIO_PKTEN_AUDS | RKG_DISP_AUDIO_PKTEN_AMD | RKG_DISP_AUDIO_PKTEN_AUDI) &
           It->Mask;
  }
  if (It->Block == RKG_DISP_SNAP_BLK_GRF) {
    ULONG Raw = (It->Mask << 16) | (Low & It->Mask);
    if (It->Off == RKG_DISP_VO_GRF_CON3_OFF) Raw |= MODE_VO1_MUX_BITS;   // 一次性准备核对需要的复用位
    return Raw;
  }
  return Low;
}

static ULONG ItemSnapBits(const RKG_DISP_SNAP_ITEM *It)
{
  return ItemOrigValue(It) & It->Mask;
}

static VOID PokeItems(BOOLEAN Perturb)
{
  for (ULONG i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    RKG_DISP_SNAP_ITEM It;
    if (RkgDispCalcSnapItem(i, &It) == 0u) break;
    ULONG Val = ItemOrigValue(&It);
    if (Perturb) {
      Val = (It.Block == RKG_DISP_SNAP_BLK_GRF) ? (It.Mask << 16) : (Val ^ It.Mask);
      if (It.Block == RKG_DISP_SNAP_BLK_GRF && It.Off == RKG_DISP_VO_GRF_CON3_OFF) Val |= MODE_VO1_MUX_BITS;
    }
    kshim_mmio_poke32(ItemPa(&It), Val);
  }
}

static ULONG ItemBitsOfBlock(uint32_t Block, uint32_t Slot)
{
  RKG_DISP_SNAP_ITEM It;
  if (RkgDispCalcSnapFind(Block, Slot, &It) == 0u) return 0;
  return ItemSnapBits(&It);
}

// 快照项表里 VP2 块的项数，与生产同口径（RkgDispCalcSnapItemCount + RkgDispCalcSnapItem 正向逐项数）：
// 不能用 RKG_DISP_SNAP_VP2_COUNT 写死（ColorTransform = 1 时表里多一项）。
static uint32_t Vp2ItemCount(VOID)
{
  uint32_t N = 0u;
  for (uint32_t i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    RKG_DISP_SNAP_ITEM It;
    if (RkgDispCalcSnapItem(i, &It) == 0u) break;
    if (It.Block == RKG_DISP_SNAP_BLK_VP2) N++;
  }
  return N;
}

// 整组写回之后按项表的倒序核对：PHY0 不逐项写（重走初始化代替，这里 PHY0 自快照以来没被写过，跳过）；GRF 是 hiword 写，
// 整字等于 (掩码 << 16) | 快照值；其余块按掩码位等于快照值（掩码外的位含义归别的口与别的功能，不参与断言）。
static ULONG CheckRestoredItems(VOID)
{
  ULONG Bad = 0;
  for (ULONG i = 0; i < RkgDispCalcSnapItemCount(); i++) {
    RKG_DISP_SNAP_ITEM It;
    if (RkgDispCalcSnapItem(i, &It) == 0u) break;
    if (It.Block == RKG_DISP_SNAP_BLK_PHY) continue;
    ULONG Got = kshim_mmio_peek32(ItemPa(&It));
    if (It.Block == RKG_DISP_SNAP_BLK_GRF) {
      if (Got != ((It.Mask << 16) | ItemSnapBits(&It))) Bad++;
    } else if ((Got & It.Mask) != ItemSnapBits(&It)) {
      Bad++;
    }
  }
  return Bad;
}

static BOOLEAN RestoreRigUp(MODE_RIG *R)
{
  if (!ModeRigBase(R)) return FALSE;
  ModeRigRestoreWindows(R);
  return TRUE;
}

static VOID SnapshotPokeFirmwareValues(MODE_RIG *R)
{
  PRKG_DISP D = R->Disp;
  PokeItems(FALSE);
  // 第一个口一次快照：走真实入口填 Port0Snap（逐项读 PHY0/接口位/VP2/HDMI0/窗口/GRF）
  D->InfoFrame.VsiState[RKG_DISP_PORT0] = RKG_DISP_VSI_STATE_UNKNOWN;
  RkgDispSnapshotPort0(D);
}

// 1. 整组写回：快照项逐项回写、两笔 CFG_DONE、扫描地址已是固件帧缓冲（MST 不再写）、桌面记录与线路/立体记账、
//    光标图层记录、VP 记录、快照几何描述。
static VOID TestModeRestoreSnapshot(VOID)
{
  KmdCaseBegin("disp-mode-restore-snapshot");
  MODE_RIG R;
  if (!RestoreRigUp(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  PRKG_DISP D = R.Disp;
  SnapshotPokeFirmwareValues(&R);

  RKG_DISP_SNAP_ITEM Vp2 = {0};
  RKG_DISP_SNAP_ITEM Hdmi = {0};
  RKG_DISP_SNAP_ITEM WinVir = {0};
  RKG_DISP_SNAP_ITEM Grf = {0};
  uint32_t fVp2 = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_VP2, 8u, &Vp2);
  uint32_t fHdmi = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_HDMI, 6u, &Hdmi);
  uint32_t fVir = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 4u, &WinVir);
  uint32_t fGrf = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_GRF, 1u, &Grf);
  uint32_t vp2Want = Vp2ItemCount();
  // 独立口径的界：Vp2Count 与 Vp2ItemCount 都出自同一张项表，表里把某一项的块归属写错时两侧一起错。这里按编译期
  // 常量 + ColorTransform 开关算 VP2 块应有的项数（RkgDispCalcSnapItemCount 比 RKG_DISP_SNAP_ITEM_COUNT 多的
  // 0/1 项就是 3D 表控制项，见 dispout_calc.c 的 RkgDispCalcSnapCtmSet），再按存值数组容量 RKG_DISP_SNAP_VP2_MAX
  // 加一道上限。
  uint32_t ctmExtra = RkgDispCalcSnapItemCount() - RKG_DISP_SNAP_ITEM_COUNT;
  KCHECK(D->Post.Port0Snap.Valid == 1 && D->Post.Port0Snap.PhyCount == RKG_DISP_SNAP_PHY_COUNT &&
           D->Post.Port0Snap.Vp2Count == vp2Want && (ULONG)vp2Want == RKG_DISP_SNAP_VP2_COUNT + (ULONG)ctmExtra &&
           (ULONG)vp2Want <= RKG_DISP_SNAP_VP2_MAX &&
           D->Post.Port0Snap.HdmiCount == RKG_DISP_SNAP_HDMI_COUNT &&
           D->Post.Port0Snap.WinCount == RKG_DISP_SNAP_WIN_COUNT && D->Post.Port0Snap.IfValid == 0xFu &&
           D->Post.Port0Snap.ClusterValid == 1u,
         "snapshot counts: valid %lu (want 1), phy %lu (want %u), vp2 %lu (want %lu = %u + ctm %lu, max %u), hdmi %lu "
         "(want %u), win %lu (want %u), if valid 0x%lx (want 0xf), cluster valid %lu (want 1)", D->Post.Port0Snap.Valid,
         D->Post.Port0Snap.PhyCount, RKG_DISP_SNAP_PHY_COUNT, D->Post.Port0Snap.Vp2Count, (ULONG)vp2Want,
         RKG_DISP_SNAP_VP2_COUNT, (ULONG)ctmExtra, RKG_DISP_SNAP_VP2_MAX, D->Post.Port0Snap.HdmiCount,
         RKG_DISP_SNAP_HDMI_COUNT, D->Post.Port0Snap.WinCount, RKG_DISP_SNAP_WIN_COUNT, D->Post.Port0Snap.IfValid,
         D->Post.Port0Snap.ClusterValid);
  KCHECK(fVp2 && fHdmi && fVir && fGrf && D->Post.Port0Snap.Vp2[8].Val == ItemSnapBits(&Vp2) &&
           D->Post.Port0Snap.Hdmi[6].Val == ItemSnapBits(&Hdmi) && D->Post.Port0Snap.Win[4].Val == MODE_DESK_VIR &&
           D->Post.Port0Snap.Win[5].Val == MODE_DESK_ACT && (D->Post.Port0Snap.IfValid & 0xFu) == 0xFu &&
           D->Post.Port0Snap.DspIfEn != 0u && D->Post.Port0Snap.DspIfCtrl != 0u,
         "snapshot values: vp2 htotal 0x%08lx (want 0x%08lx), hdmi avi0 0x%08lx (want 0x%08lx), vir 0x%08lx act 0x%08lx "
         "(want 0x%08lx/0x%08lx), if valid 0x%lx (want 0xf), if en 0x%08lx ctrl 0x%08lx",
         D->Post.Port0Snap.Vp2[8].Val, ItemSnapBits(&Vp2), D->Post.Port0Snap.Hdmi[6].Val, ItemSnapBits(&Hdmi),
         D->Post.Port0Snap.Win[4].Val, D->Post.Port0Snap.Win[5].Val, MODE_DESK_VIR, MODE_DESK_ACT, D->Post.Port0Snap.IfValid,
         D->Post.Port0Snap.DspIfEn, D->Post.Port0Snap.DspIfCtrl);

  // 逐项翻掉掩码位；扫描地址改成固件帧缓冲（写回判定回"已经在扫它"，不再写 MST）；桌面记录留在 ESMART2。
  PokeItems(TRUE);
  kshim_mmio_poke32(MODE_MST_REG, MODE_FW_SCAN_PA);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_CTRL), 0x40000000u | RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP2));
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound = 1u;
  D->Pointer.CursorPort[RKG_DISP_PORT0].WinOn = 1u;
  D->Desk.VpEntry[RKG_DISP_PORT0].Stage = RKG_DISP_VP_ST_VP | RKG_DISP_VP_ST_IF;
  D->Desk.VpEntry[RKG_DISP_PORT0].DspIfEn = 0xDEADBEEFu;
  D->InfoFrame.VsiState[RKG_DISP_PORT0] = RKG_DISP_VSI_STATE_UNKNOWN;
  // 写回之前把这些记录摆成非缺省值：写回条目把线路/立体/输出时钟与待机、左关记账归零，待写描述与几何记录
  // 按快照重发。不摆前值时"归零"与"从来没写过"分不开。
  D->Output.Wire.Port[RKG_DISP_PORT0].Valid = 1u;
  D->Output.Wire.Port[RKG_DISP_PORT0].Encoding = RKG_DISP_WIRE_YUV422;
  D->Output.Wire.Port[RKG_DISP_PORT0].Bits = 12u;
  D->Output.PortAppliedStereo[RKG_DISP_PORT0] = 1u;
  D->Output.PortOutClockKhz[RKG_DISP_PORT0] = 594000u;
  (VOID)InterlockedExchange(&D->Port0.Port0LeftOff, 1);
  (VOID)InterlockedExchange(&D->Port0.Port0VpStandby, 1);
  (VOID)InterlockedExchange(&D->Port0.Port0WantDone, 0);
  D->Port0.Port0GeomValid = 1u;
  D->Desk.DeskGeomValid[RKG_DISP_PORT0] = 1u;

  ULONG mark = kshim_mmio_trace_count();
  BOOLEAN ok = RkgDispRestorePort0(D, "selftest-restore");

  ULONG cfg = CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE));
  ULONG firstCfgIdx = 0xFFFFFFFFu;
  ULONG firstHdmiIdx = 0xFFFFFFFFu;
  for (ULONG i = mark; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (!e || !e->Write) continue;
    if (e->Pa == VOP2_REG(RKG_DISP_VOP2_CFG_DONE) && firstCfgIdx == 0xFFFFFFFFu) firstCfgIdx = i;
    if (e->Pa == MODE_HDMI(0xBE0u) && firstHdmiIdx == 0xFFFFFFFFu) firstHdmiIdx = i;
  }
  KCHECK(ok && cfg == 2u && firstCfgIdx + 1u < firstHdmiIdx && firstHdmiIdx < kshim_mmio_trace_count() &&
           LastWriteTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)) > (LONG)firstHdmiIdx,
         "restore: ret %u (want 1), %lu cfg_done write(s) (want 2: vp2/interface then window+scan), first cfg_done at "
         "#%lu before the first hdmi write #%lu (want the second commit after it)", (UINT)ok, cfg, firstCfgIdx, firstHdmiIdx);

  ULONG badItems = CheckRestoredItems();
  KCHECK(badItems == 0u, "restore item values: %lu of %u non-phy item(s) do not hold the snapshot value at their block "
         "offsets", badItems, RkgDispCalcSnapItemCount() - RKG_DISP_SNAP_PHY_COUNT);
  ULONG ovlWant = RkgDispCalcOvlCtrlLayerSel(0x40000000u & ~RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP2), RKG_DISP_VP2);
  KCHECK(kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_OVL_CTRL)) == ovlWant,
         "restore ovl_ctrl: 0x%08lx (want 0x%08lx: vp2 selected in [31:30], the vp2 yuv bit cleared)",
         kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_OVL_CTRL)), ovlWant);
  KCHECK(CountWritesTo(mark, MODE_MST_REG) == 0u && kshim_mmio_peek32(MODE_MST_REG) == MODE_FW_SCAN_PA,
         "restore scan address: %lu write(s) to the mst register (want 0: already the firmware framebuffer 0x%08x), value "
         "0x%08x", CountWritesTo(mark, MODE_MST_REG), MODE_FW_SCAN_PA, kshim_mmio_peek32(MODE_MST_REG));
  KCHECK(D->Desk.DeskWin[RKG_DISP_PORT0] == RKG_DISP_WIN_ESMART2 && D->Desk.DeskState[RKG_DISP_PORT0] ==
           RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888) &&
           InterlockedCompareExchange64(&D->Port0.Port0Win, 0, 0) == (LONG64)RkgDispCalcPort0WinPack(MODE_DESK_W, MODE_DESK_H,
           MODE_DESK_PITCH) && InterlockedCompareExchange(&D->Port0.Port0WantDone, 0, 0) == 1 && D->Port0.Port0GeomValid == 0u &&
           D->Desk.DeskGeomValid[RKG_DISP_PORT0] == 0u,
         "restore desktop record: win %lu (want esmart2 %u), layout state 0x%lx (want 0x%lx), window description "
         "0x%016llx (want %ux%u pitch %u), want done %ld (want 1: was 0), geometry valid %lu/%lu (want 0/0: were 1/1)",
         D->Desk.DeskWin[RKG_DISP_PORT0], RKG_DISP_WIN_ESMART2, D->Desk.DeskState[RKG_DISP_PORT0],
         RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888),
         (ULONGLONG)InterlockedCompareExchange64(&D->Port0.Port0Win, 0, 0), MODE_DESK_W, MODE_DESK_H, MODE_DESK_PITCH,
         InterlockedCompareExchange(&D->Port0.Port0WantDone, 0, 0), D->Port0.Port0GeomValid, D->Desk.DeskGeomValid[RKG_DISP_PORT0]);
  KCHECK(D->Output.Wire.Port[RKG_DISP_PORT0].Valid == 0u && D->Output.Wire.Port[RKG_DISP_PORT0].Encoding == RKG_DISP_WIRE_RGB &&
           D->Output.Wire.Port[RKG_DISP_PORT0].Bits == 0u && D->Output.PortAppliedStereo[RKG_DISP_PORT0] == 0u &&
           D->Output.PortOutClockKhz[RKG_DISP_PORT0] == 0u &&
           InterlockedCompareExchange(&D->Port0.Port0LeftOff, 0, 0) == 0 && InterlockedCompareExchange(&D->Port0.Port0VpStandby, 0, 0) == 0,
         "restore bookkeeping: wire valid %lu encoding %lu bits %lu (want 0/rgb 0/0 bits: were 1/yuv422/12), stereo %lu "
         "(want 0: was 1), out clock %lu (want 0: was 594000), left off %ld, vp standby %ld (want 0/0: both were 1)",
         D->Output.Wire.Port[RKG_DISP_PORT0].Valid, D->Output.Wire.Port[RKG_DISP_PORT0].Encoding,
         D->Output.Wire.Port[RKG_DISP_PORT0].Bits, D->Output.PortAppliedStereo[RKG_DISP_PORT0], D->Output.PortOutClockKhz[RKG_DISP_PORT0],
         InterlockedCompareExchange(&D->Port0.Port0LeftOff, 0, 0), InterlockedCompareExchange(&D->Port0.Port0VpStandby, 0, 0));
  KCHECK(D->InfoFrame.VsiState[RKG_DISP_PORT0] == RKG_DISP_VSI_STATE_OFF && D->InfoFrame.VsiRepeat[RKG_DISP_PORT0] == 0u &&
           (kshim_mmio_peek32(MODE_HDMI(RKG_DISP_HDMIQP_PKT_EN)) & RKG_DISP_HDMIQP_VSI_TX_EN) == 0u,
         "restore vsi shutdown: state %lu (want off %u), repeats %lu (want 0), pkt_en 0x%08lx (vsi_tx_en must be off)",
         D->InfoFrame.VsiState[RKG_DISP_PORT0], RKG_DISP_VSI_STATE_OFF, D->InfoFrame.VsiRepeat[RKG_DISP_PORT0],
         kshim_mmio_peek32(MODE_HDMI(RKG_DISP_HDMIQP_PKT_EN)));
  KCHECK(D->Desk.VpEntry[RKG_DISP_PORT0].Stage == 0u && D->Desk.VpEntry[RKG_DISP_PORT0].DspIfEn == 0u &&
           D->Desk.VpEntry[RKG_DISP_PORT0].DspIfCtrl == 0u,
         "restore vp record: stage 0x%lx (want 0), saved if en/ctrl 0x%lx/0x%lx (want 0/0)", D->Desk.VpEntry[RKG_DISP_PORT0].Stage,
         D->Desk.VpEntry[RKG_DISP_PORT0].DspIfEn, D->Desk.VpEntry[RKG_DISP_PORT0].DspIfCtrl);
  KCHECK(D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 0u && D->Pointer.CursorLayer[RKG_DISP_PORT0].Failed == 0u &&
           D->Pointer.CursorPort[RKG_DISP_PORT0].WinOn == 0u && D->Pointer.CursorPort[RKG_DISP_PORT0].Slot == 0u,
         "restore cursor step: bound %lu failed %lu (want 0/0), port window on %lu slot %lu (want 0/0)",
         D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound, D->Pointer.CursorLayer[RKG_DISP_PORT0].Failed, D->Pointer.CursorPort[RKG_DISP_PORT0].WinOn,
         D->Pointer.CursorPort[RKG_DISP_PORT0].Slot);
  KCHECK(RkgDispPort0NotScanning(D) == FALSE, "restore left port 0 scanning: Port0NotScanning %u (want 0)",
         (UINT)RkgDispPort0NotScanning(D));
  ModeRigDown(&R);
  KmdCaseEnd();
}

// 2. 写回时桌面记录指着 CLUSTER2：扫描地址不写（ESMART2 关着、不是桌面窗口），记录搬回 ESMART2，布局记录回线性 ARGB。
static VOID TestModeRestoreClusterDesk(VOID)
{
  KmdCaseBegin("disp-mode-restore-cluster-desk");
  MODE_RIG R;
  if (!RestoreRigUp(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  PRKG_DISP D = R.Disp;
  SnapshotPokeFirmwareValues(&R);
  PokeItems(TRUE);
  kshim_mmio_poke32(MODE_MST_REG, 0xE0000000u);
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  D->Desk.DeskCluster = RKG_DISP_DESK_CL_VP0;
  D->InfoFrame.VsiState[RKG_DISP_PORT0] = RKG_DISP_VSI_STATE_OFF;   // 停止设备路径的"没进过立体"那一支：VsiShutdown 直接回
  ULONG mark = kshim_mmio_trace_count();
  BOOLEAN ok = RkgDispRestorePort0(D, "selftest-cluster");
  ULONG cfg = CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE));
  ULONG badItems = CheckRestoredItems();
  KCHECK(ok && cfg == 2u && badItems == 0u && CountWritesTo(mark, MODE_MST_REG) == 1u &&
           kshim_mmio_peek32(MODE_MST_REG) == MODE_FW_SCAN_PA,
         "restore with the cluster2 desktop: ret %u, cfg_done %lu (want 2), item mismatches %lu (want 0), mst writes %lu "
         "(want 1: the snapshot item table opens esmart2 and the address goes with it), mst 0x%08x (want the firmware "
         "framebuffer 0x%08x)", (UINT)ok, cfg, badItems, CountWritesTo(mark, MODE_MST_REG),
         kshim_mmio_peek32(MODE_MST_REG), MODE_FW_SCAN_PA);
  KCHECK(D->Desk.DeskWin[RKG_DISP_PORT0] == RKG_DISP_WIN_ESMART2 &&
           D->Desk.DeskState[RKG_DISP_PORT0] == RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888) &&
           D->InfoFrame.VsiState[RKG_DISP_PORT0] == RKG_DISP_VSI_STATE_OFF,
         "restore cluster2 record moves back: win %lu (want esmart2 %u), layout state 0x%lx (want 0x%lx), vsi state %lu "
         "(want off %u left as it was)", D->Desk.DeskWin[RKG_DISP_PORT0], RKG_DISP_WIN_ESMART2, D->Desk.DeskState[RKG_DISP_PORT0],
         RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888), D->InfoFrame.VsiState[RKG_DISP_PORT0],
         RKG_DISP_VSI_STATE_OFF);
  ModeRigDown(&R);
  KmdCaseEnd();
}

// 3. HDMI0 时钟关着：窗口整块跳过（MapHdmi 回 NULL、VsiShutdown 守卫跳过），VP2/GRF 项照写，写回判"不完整"返回 FALSE。
static VOID TestModeRestoreHdmiOff(VOID)
{
  KmdCaseBegin("disp-mode-restore-hdmi-clock-off");
  MODE_RIG R;
  if (!RestoreRigUp(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  PRKG_DISP D = R.Disp;
  SnapshotPokeFirmwareValues(&R);
  PokeItems(TRUE);
  // CMU_STATUS 的 off 位（与开发板待机读数 0x25a 同一组低位）：高于 0xB0 的偏移一个都不访问
  kshim_mmio_poke32(MODE_HDMI(RKG_DISP_HDMIQP_CMU_STATUS), 0x2Au);
  D->InfoFrame.VsiState[RKG_DISP_PORT0] = RKG_DISP_VSI_STATE_UNKNOWN;
  ULONG hdmiBefore = kshim_mmio_peek32(MODE_HDMI(0xBE0u));
  ULONG mark = kshim_mmio_trace_count();
  BOOLEAN ok = RkgDispRestorePort0(D, "selftest-hdmi-off");
  ULONG cfg = CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE));
  RKG_DISP_SNAP_ITEM Vp2 = {0};
  RKG_DISP_SNAP_ITEM Grf = {0};
  uint32_t fVp2 = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_VP2, 8u, &Vp2);
  uint32_t fGrf = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_GRF, 1u, &Grf);
  KCHECK(cfg == 2u && kshim_mmio_peek32(MODE_HDMI(0xBE0u)) == hdmiBefore &&
           D->InfoFrame.VsiState[RKG_DISP_PORT0] == RKG_DISP_VSI_STATE_UNKNOWN,
         "restore with the hdmi clocks off: cfg_done %lu (want 2), avi0 0x%08lx (want the perturbed 0x%08lx untouched), "
         "vsi state %lu (want unknown: the guard skipped)", cfg, kshim_mmio_peek32(MODE_HDMI(0xBE0u)), hdmiBefore,
         D->InfoFrame.VsiState[RKG_DISP_PORT0]);
  KCHECK(!ok, "restore with the hdmi clocks off: ret %u (want 0: the clock-off branch skips the hdmi0 block, so the "
         "write back is incomplete)", (UINT)ok);
  KCHECK(fVp2 && fGrf && kshim_mmio_peek32(VOP2_REG(Vp2.Off)) == ItemSnapBits(&Vp2) &&
           kshim_mmio_peek32(MODE_GRF(Grf.Off)) == ((Grf.Mask << 16) | ItemSnapBits(&Grf)),
         "restore with the hdmi clocks off still writes vp2/grf: vp2 htotal 0x%08lx (want 0x%08lx), grf 0x%08lx (want "
         "0x%08lx)", kshim_mmio_peek32(VOP2_REG(Vp2.Off)), ItemSnapBits(&Vp2), kshim_mmio_peek32(MODE_GRF(Grf.Off)),
         (Grf.Mask << 16) | ItemSnapBits(&Grf));
  kshim_mmio_poke32(MODE_HDMI(RKG_DISP_HDMIQP_CMU_STATUS), 0u);
  ModeRigDown(&R);
  KmdCaseEnd();
}

// 4. 快照只取到一小部分（VOP2 映射长度临时缩小）：没取到的项写回按"快照没有这一项"跳过、一笔不写；已取到的接口位、
//    HDMI0 与 GRF 照写；窗口几何取不到时窗口描述不换。跳过与读越界各写一次原因（RkgDispModeSnapWhyLog）。
static VOID TestModeRestorePartialSnap(VOID)
{
  KmdCaseBegin("disp-mode-restore-partial-snapshot");
  MODE_RIG R;
  if (!RestoreRigUp(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  PRKG_DISP D = R.Disp;
  PokeItems(FALSE);
  ULONG oldLen = D->Vop2Len;
  D->Vop2Len = 0x800u;                    // VP2（0xC00 起）与窗口块都读不到；接口位 0x28/0x2C 读得到
  D->InfoFrame.VsiState[RKG_DISP_PORT0] = RKG_DISP_VSI_STATE_UNKNOWN;
  RkgDispSnapshotPort0(D);
  D->Vop2Len = oldLen;
  uint32_t vp2Want = Vp2ItemCount();
  KCHECK(D->Post.Port0Snap.Valid == 1 && D->Post.Port0Snap.Vp2Count > 0u &&
           D->Post.Port0Snap.Vp2Count != (ULONG)vp2Want &&
           D->Post.Port0Snap.WinCount > 0u && D->Post.Port0Snap.WinCount < RKG_DISP_SNAP_WIN_COUNT &&
           D->Post.Port0Snap.PhyCount == RKG_DISP_SNAP_PHY_COUNT && D->Post.Port0Snap.HdmiCount == RKG_DISP_SNAP_HDMI_COUNT &&
           D->Post.Port0Snap.IfValid == 0xFu && D->Post.Port0Snap.ClusterValid == 0u,
         "partial snapshot: valid %lu, vp2 %lu of %lu win %lu of %u (want fewer than the full table), phy %lu hdmi %lu (want "
         "%u/%u), if valid 0x%lx (want 0xf), cluster valid %lu (want 0)", D->Post.Port0Snap.Valid, D->Post.Port0Snap.Vp2Count,
         (ULONG)vp2Want, D->Post.Port0Snap.WinCount, RKG_DISP_SNAP_WIN_COUNT,
         D->Post.Port0Snap.PhyCount, D->Post.Port0Snap.HdmiCount, RKG_DISP_SNAP_PHY_COUNT, RKG_DISP_SNAP_HDMI_COUNT,
         D->Post.Port0Snap.IfValid, D->Post.Port0Snap.ClusterValid);
  PokeItems(TRUE);
  kshim_mmio_poke32(MODE_MST_REG, 0xE0000000u);
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  // 上一个有效窗口描述（1280x720 行距 5120）与布局（0x150000 = 线性 ARGB8888：0x15 是 A8R8G8B8）：
  // 快照没取到窗口几何时写回不换它们；有前值才分得开"没换"与"本来就是 0"。
  LONG64 priorWin = (LONG64)RkgDispCalcPort0WinPack(1280u, 720u, 5120u);
  (VOID)InterlockedExchange64(&D->Port0.Port0Win, priorWin);
  (VOID)InterlockedExchange(&D->Desk.DeskState[RKG_DISP_PORT0], 0x150000);
  (VOID)InterlockedExchange(&D->Port0.Port0WantDone, 0);
  RKG_DISP_SNAP_ITEM Vp2 = {0};
  RKG_DISP_SNAP_ITEM Grf = {0};
  RKG_DISP_SNAP_ITEM IfEn = {0};
  uint32_t fVp2 = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_VP2, 8u, &Vp2);
  uint32_t fGrf = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_GRF, 1u, &Grf);
  uint32_t fIf = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_IF, 1u, &IfEn);
  ULONG vp2Perturbed = (ItemOrigValue(&Vp2) ^ Vp2.Mask);
  ULONG mark = kshim_mmio_trace_count();
  BOOLEAN ok = RkgDispRestorePort0(D, "selftest-partial");
  ULONG cfg = CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE));
  KCHECK(ok && cfg == 2u && fVp2 && fGrf && fIf &&
           kshim_mmio_peek32(VOP2_REG(Vp2.Off)) == vp2Perturbed &&
           kshim_mmio_peek32(MODE_GRF(Grf.Off)) == ((Grf.Mask << 16) | ItemSnapBits(&Grf)) &&
           (kshim_mmio_peek32(VOP2_REG(IfEn.Off)) & IfEn.Mask) == ItemSnapBits(&IfEn) &&
           CountWritesTo(mark, MODE_MST_REG) == 1u && kshim_mmio_peek32(MODE_MST_REG) == MODE_FW_SCAN_PA,
         "partial restore: ret %u (want 1: skipped items are not failures), cfg_done %lu (want 2), uncaptured vp2 stays "
         "0x%08lx (want 0x%08lx), captured grf 0x%08lx (want 0x%08lx), captured if_en masked 0x%08lx (want 0x%08lx), mst "
         "writes %lu value 0x%08x (want 1/0x%08x)", (UINT)ok, cfg, kshim_mmio_peek32(VOP2_REG(Vp2.Off)), vp2Perturbed,
         kshim_mmio_peek32(MODE_GRF(Grf.Off)), (Grf.Mask << 16) | ItemSnapBits(&Grf),
         kshim_mmio_peek32(VOP2_REG(IfEn.Off)) & IfEn.Mask, ItemSnapBits(&IfEn), CountWritesTo(mark, MODE_MST_REG),
         kshim_mmio_peek32(MODE_MST_REG), MODE_FW_SCAN_PA);
  KCHECK(InterlockedCompareExchange64(&D->Port0.Port0Win, 0, 0) == priorWin &&
           InterlockedCompareExchange(&D->Port0.Port0WantDone, 0, 0) == 1 &&
           D->Desk.DeskWin[RKG_DISP_PORT0] == RKG_DISP_WIN_ESMART2 && D->Desk.DeskState[RKG_DISP_PORT0] == 0x150000,
         "partial restore window description: win 0x%016llx (want 0x%016llx unchanged: the snapshot has no geometry), want "
         "done %ld (want 1: already in the window, was 0), desktop win %lu (want esmart2 %u), layout 0x%lx (want 0x150000 "
         "unchanged)", (ULONGLONG)InterlockedCompareExchange64(&D->Port0.Port0Win, 0, 0), (ULONGLONG)priorWin,
         InterlockedCompareExchange(&D->Port0.Port0WantDone, 0, 0), D->Desk.DeskWin[RKG_DISP_PORT0], RKG_DISP_WIN_ESMART2,
         (ULONG)(D->Desk.DeskState[RKG_DISP_PORT0]));
  ModeRigDown(&R);
  KmdCaseEnd();
}

// ---- EDID 读取（RkgDispPort0EdidRead 的 DIRECT / NO_SINK / REFUSE 三支与指纹）/ 主机 HDMI I2CM 模型 ----------------
typedef struct _EDID_SIM {
  UCHAR Edid[512];
  ULONG EdidLen;
  ULONG Ictrl1;
  ULONG LastWr;
  ULONG Ops;
  ULONG Resets;
  ULONG FailAll;
} EDID_SIM;

static BOOLEAN EdidHdmiWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  EDID_SIM *S = (EDID_SIM *)Ctx;
  ULONG Off = (ULONG)(Pa - RKG_DISP_HDMI0_PHYS);
  ULONG Val = (ULONG)Value;

  UNREFERENCED_PARAMETER(Width);
  if (Off == 0x0F8u) {
    S->Ictrl1 = Val;
  } else if (Off == 0x0ECu) {
    S->Resets++;
  } else if (Off == 0x0FCu) {
    S->LastWr = Val;
  } else if (Off == 0x3028u) {
    kshim_mmio_poke32(MODE_HDMI(0x3020u), 0u);      // 写一清零
  } else if (Off == 0x0F4u) {
    ULONG Op = Val & 0x1Eu;
    if (Op != 0u) {
      ULONG Slave = (Val >> 5) & 0x7Fu;
      ULONG Reg = (Val >> 12) & 0xFFu;

      S->Ops++;
      if (S->FailAll != 0u) {
        kshim_mmio_poke32(MODE_HDMI(0x3020u), 4u);    // NACK
      } else if (Op == 0x4u || Op == 0x10u) {
        UCHAR B = 0xFFu;
        ULONG Seg = (Op == 0x10u) ? ((S->Ictrl1 >> 7) & 0x7Fu) : 0u;

        if (Slave == 0x50u) {
          ULONG Idx = Seg * 256u + Reg;
          if (Idx < S->EdidLen) B = S->Edid[Idx];
        }
        kshim_mmio_poke32(MODE_HDMI(0x10Cu), B);
        kshim_mmio_poke32(MODE_HDMI(0x3020u), 1u);
      } else {
        kshim_mmio_poke32(MODE_HDMI(0x3020u), 1u);
      }
    }
  }
  return TRUE;                                        // 模型自己落状态位，不让 kshim 存命令字
}

// 一份 1080p 显示器的块 0（Linkr 同款厂商/型号字节）；扩展块数清 0、校验和现场算。
static const UCHAR g_ModeEdid0[128] = {
  0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x48, 0x98, 0x04, 0x04, 0x01, 0x00, 0x00, 0x00,
  0x20, 0x23, 0x01, 0x03, 0x80, 0x3C, 0x22, 0x78, 0x0A, 0x0D, 0xC9, 0xA0, 0x57, 0x47, 0x98, 0x27,
  0x12, 0x48, 0x4C, 0x21, 0x08, 0x00, 0x81, 0x00, 0x95, 0x00, 0xA9, 0xC0, 0xA9, 0x40, 0x01, 0x01,
  0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C,
  0x45, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20,
  0x6E, 0x28, 0x55, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x4C,
  0x69, 0x6E, 0x6B, 0x72, 0x20, 0x31, 0x30, 0x38, 0x30, 0x50, 0x36, 0x30, 0x00, 0x00, 0x00, 0xFD,
  0x00, 0x1E, 0x4B, 0x16, 0x55, 0x11, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xC7,
};

static VOID EdidSimFill(EDID_SIM *S)
{
  ULONG Sum = 0u;

  RtlZeroMemory(S, sizeof(*S));
  RtlCopyMemory(S->Edid, g_ModeEdid0, sizeof(g_ModeEdid0));
  S->Edid[126] = 0u;
  S->Edid[127] = 0u;
  for (ULONG i = 0; i < 127u; i++) Sum += S->Edid[i];
  S->Edid[127] = (UCHAR)((256u - (Sum & 0xFFu)) & 0xFFu);
  S->EdidLen = 128u;
}

// 5. 第一个口读 EDID：参数拒绝、快照无效拒绝（一笔不访问）、热插拔低（NO_SINK、只计数）、直接读成功（缓存/指纹/
//    链路能力）、直接读失败（缓存不动）。
static VOID TestPort0EdidRead(VOID)
{
  KmdCaseBegin("disp-mode-port0-edid-read");
  MODE_RIG R;
  EDID_SIM Sim;

  EdidSimFill(&Sim);
  if (!ModeRigBase(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  PRKG_DISP D = R.Disp;
  (VOID)kshim_mmio_add("hdmi0", RKG_DISP_HDMI0_PHYS, 0x4000u, NULL, EdidHdmiWrite, &Sim);
  (VOID)kshim_mmio_add("sysgrf", RKG_DISP_SYS_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  kshim_mmio_poke32(MODE_SYSGRF(RKG_DISP_SYS_GRF_SOC_STATUS1_OFF),
                    (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) | (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));
  kshim_mmio_poke32(MODE_HDMI(RKG_DISP_HDMIQP_CMU_STATUS), 0u);

  uint32_t plan = 0xDEADBEEFu;
  PCSTR why = NULL;
  ULONG mark;
  NTSTATUS st;

  mark = kshim_mmio_trace_count();
  st = RkgDispPort0EdidRead(D, &plan, NULL);
  // plan 的出参次序不是契约（生产先写出参再判 Why 为空）：这里只锁"非法参数且 0 次寄存器访问"，plan 只打印。
  KCHECK(st == STATUS_INVALID_PARAMETER && kshim_mmio_trace_count() == mark,
         "edid read without a why out: status 0x%08lx (want invalid parameter 0x%08lx), %lu access(es) (want 0); plan %u is an "
         "out parameter left as the current implementation set it, not asserted (want refuse %u under today's write order)",
         (ULONG)st, (ULONG)STATUS_INVALID_PARAMETER, kshim_mmio_trace_count() - mark, plan, RKG_DISP_P0EDID_REFUSE);

  // 快照无效、VP2 没点亮：REFUSE，一笔寄存器访问都没有
  D->Post.Port0Snap.Valid = 0;
  D->Desk.VpEntry[RKG_DISP_PORT0].Stage = 0u;
  plan = 0xDEADBEEFu;
  why = (PCSTR)0x1;
  mark = kshim_mmio_trace_count();
  st = RkgDispPort0EdidRead(D, &plan, &why);
  KCHECK(st == STATUS_DEVICE_NOT_READY && plan == RKG_DISP_P0EDID_REFUSE && why != NULL &&
           kshim_mmio_trace_count() == mark,
         "edid read with no snapshot: status 0x%08lx (want 0x%08lx), plan %u (want refuse %u), reason %s, %lu access(es) "
         "(want 0)", (ULONG)st, (ULONG)STATUS_DEVICE_NOT_READY, plan, RKG_DISP_P0EDID_REFUSE,
         why ? why : "(null)", kshim_mmio_trace_count() - mark);

  // VP2 点亮着（DIRECT），热插拔低：NO_SINK，读数只计数
  D->Desk.VpEntry[RKG_DISP_PORT0].Stage = RKG_DISP_VP_ST_VP;
  kshim_mmio_poke32(MODE_SYSGRF(RKG_DISP_SYS_GRF_SOC_STATUS1_OFF), 0u);
  plan = 0xDEADBEEFu;
  why = NULL;
  mark = kshim_mmio_trace_count();
  st = RkgDispPort0EdidRead(D, &plan, &why);
  LONG sink1 = InterlockedCompareExchange(&D->Hpd.Port0EdidNoSinkCount, 0, 0);
  st = RkgDispPort0EdidRead(D, &plan, &why);
  LONG sink2 = InterlockedCompareExchange(&D->Hpd.Port0EdidNoSinkCount, 0, 0);
  KCHECK(st == STATUS_DEVICE_NOT_CONNECTED && plan == RKG_DISP_P0EDID_NO_SINK && why != NULL && sink1 == 1 && sink2 == 2 &&
           CountWritesTo(mark, MODE_HDMI(0x0F4u)) == 0u && CountWritesTo(mark, MODE_HDMI(0x10Cu)) == 0u,
         "edid read with hpd low: status 0x%08lx (want not connected 0x%08lx), plan %u (want no sink %u), no-sink count "
         "%ld then %ld (want 1 then 2), %lu i2cm op(s) (want 0)", (ULONG)st, (ULONG)STATUS_DEVICE_NOT_CONNECTED, plan,
         RKG_DISP_P0EDID_NO_SINK, sink1, sink2, CountWritesTo(mark, MODE_HDMI(0x0F4u)));

  // 热插拔高、I2CM 模型给出一份有效的 128 字节 EDID：DIRECT 读成功，缓存三格一起写，指纹冻结成"取快照时那台"
  kshim_mmio_poke32(MODE_SYSGRF(RKG_DISP_SYS_GRF_SOC_STATUS1_OFF),
                    (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) | (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));
  D->Tgt[RKG_DISP_PORT0].EdidValid = 0;
  D->Tgt[RKG_DISP_PORT0].EdidLen = 0;
  D->Tgt[RKG_DISP_PORT0].EdidInfoValid = 0;
  (VOID)InterlockedExchange64(&D->Port0.Port0SnapEdid, 0);
  (VOID)InterlockedExchange(&D->Ddc.DdcI2cmReady[RKG_DISP_PORT0], 0);
  Sim.Resets = 0u;
  Sim.Ops = 0u;
  plan = 0xDEADBEEFu;
  why = NULL;
  st = RkgDispPort0EdidRead(D, &plan, &why);
  KCHECK(NT_SUCCESS(st) && plan == RKG_DISP_P0EDID_DIRECT && D->Tgt[RKG_DISP_PORT0].EdidValid == 1 &&
           D->Tgt[RKG_DISP_PORT0].EdidLen == 128u && D->Tgt[RKG_DISP_PORT0].EdidInfoValid == 1 &&
           D->Tgt[RKG_DISP_PORT0].EdidModeCount != 0u && D->Ddc.DdcI2cmReady[RKG_DISP_PORT0] == 1 &&
           Sim.Resets >= 1u && memcmp(D->Tgt[RKG_DISP_PORT0].Edid, Sim.Edid, 128u) == 0,
         "edid read direct: status 0x%08lx (want success), plan %u (want direct %u), cache valid/len/info %lu/%lu/%lu "
         "(want 1/128/1), mode count %lu (want != 0), i2cm ready %ld, resets %lu, bytes match the sink %u", (ULONG)st, plan,
         RKG_DISP_P0EDID_DIRECT, D->Tgt[RKG_DISP_PORT0].EdidValid, D->Tgt[RKG_DISP_PORT0].EdidLen,
         D->Tgt[RKG_DISP_PORT0].EdidInfoValid, D->Tgt[RKG_DISP_PORT0].EdidModeCount, D->Ddc.DdcI2cmReady[RKG_DISP_PORT0],
         Sim.Resets, (UINT)(memcmp(D->Tgt[RKG_DISP_PORT0].Edid, Sim.Edid, 128u) == 0));

  uint32_t has = 0u, maxKhz = 0u, scdc = 0u;
  RkgDispModeLinkInfo(D, RKG_DISP_PORT0, &has, &maxKhz, &scdc);
  uint64_t frozen = (uint64_t)InterlockedCompareExchange64(&D->Port0.Port0SnapEdid, 0, 0);
  uint32_t fpLen;
  uint32_t fpHash;
  fpLen = RKG_DISP_EDID_PACK_LEN(frozen);
  fpHash = RKG_DISP_EDID_PACK_HASH(frozen);
  uint32_t wantHash = RkgDispCalcEdidFingerprint(D->Tgt[RKG_DISP_PORT0].Edid, D->Tgt[RKG_DISP_PORT0].EdidLen);
  KCHECK(has == 1u && maxKhz == D->Tgt[RKG_DISP_PORT0].EdidInfo.LinkMaxKhz &&
           scdc == D->Tgt[RKG_DISP_PORT0].EdidInfo.HfScdcPresent && fpLen == D->Tgt[RKG_DISP_PORT0].EdidLen &&
           fpHash == wantHash && wantHash != 0u,
         "edid link info and fingerprint: has %u max %u khz (want 1/%lu), scdc %u (want %lu), frozen length %u (want %lu) "
         "hash 0x%08lx (want 0x%08lx)", has, maxKhz, D->Tgt[RKG_DISP_PORT0].EdidInfo.LinkMaxKhz, scdc,
         D->Tgt[RKG_DISP_PORT0].EdidInfo.HfScdcPresent, fpLen, D->Tgt[RKG_DISP_PORT0].EdidLen, fpHash, wantHash);

  // 目标 1 没有 EDID：链路能力按缺省上限 340000 报 0
  RkgDispModeLinkInfo(D, RKG_DISP_PORT1, &has, &maxKhz, &scdc);
  KCHECK(has == 0u && maxKhz == RKG_DISP_EDID_LINK_DEFAULT_KHZ && scdc == 0u,
         "link info without edid: has %u (want 0), max %u khz (want %u), scdc %u (want 0)", has, maxKhz,
         RKG_DISP_EDID_LINK_DEFAULT_KHZ, scdc);

  // 读失败（每个字节都 NACK）：缓存不动
  D->Tgt[RKG_DISP_PORT0].EdidValid = 1;                // 读失败不清已缓存的好数据
  ULONG keepLen = D->Tgt[RKG_DISP_PORT0].EdidLen;
  Sim.FailAll = 1u;
  plan = 0xDEADBEEFu;
  why = NULL;
  st = RkgDispPort0EdidRead(D, &plan, &why);
  KCHECK(st == STATUS_IO_DEVICE_ERROR && plan == RKG_DISP_P0EDID_DIRECT && why != NULL && D->Tgt[RKG_DISP_PORT0].EdidLen == keepLen &&
           D->Tgt[RKG_DISP_PORT0].EdidValid == 1,
         "edid read failure: status 0x%08lx (want io device error 0x%08lx), plan %u (want direct %u), reason %s, cache "
         "len %lu (want %lu untouched), valid %lu (want 1)", (ULONG)st, (ULONG)STATUS_IO_DEVICE_ERROR, plan,
         RKG_DISP_P0EDID_DIRECT, why ? why : "(null)", D->Tgt[RKG_DISP_PORT0].EdidLen, keepLen,
         D->Tgt[RKG_DISP_PORT0].EdidValid);
  Sim.FailAll = 0u;
  ModeRigDown(&R);
  KmdCaseEnd();
}

// ---- 桌面窗口换窗 / 关窗使能 / 几何记录 / 只写扫描地址 ---------------------------------------------------------------
static VOID SwitchRigSetup(MODE_RIG *R)
{
  PRKG_DISP D = R->Disp;
  RKG_DISP_SNAP_ITEM It = {0};

  D->Post.Port0Snap.Valid = 1u;
  D->Post.Port0Snap.ClusterValid = 1u;
  if (RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, &It) != 0u) {
    D->Post.Port0Snap.Win[3].Off = It.Off;
    D->Post.Port0Snap.Win[3].Val = It.Mask;                 // 格式位与 WIN_EN 都置 1（回 ESMART2 时按它写）
  }
  D->Desk.DeskCluster = RKG_DISP_DESK_CL_VP0;
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  D->Desk.DeskState[RKG_DISP_PORT0] = 0;
  D->Vop2Io.OvlValid = 0u;
  kshim_mmio_poke32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_YRGB_MST_OFF), MODE_SCAN_PA);
  kshim_mmio_poke32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_VIR_OFF), MODE_DESK_VIR);
  kshim_mmio_poke32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_ACT_INFO_OFF), MODE_DESK_ACT);
  kshim_mmio_poke32(VOP2_REG(MODE_CLUSTER2_BASE + RKG_DISP_MPO_CL_YRGB_MST_OFF), MODE_CL_SCAN_PA);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
}

// 6. 第一个口换窗：ESMART2→CLUSTER2 成功（窗口表、层序、记录、计数）、CLUSTER2→ESMART2（不出帧时只进影子、出帧时读回
//    确认）、读回不一致（GroupCheck 报不一致 → 当场按快照回滚、记录留 ESMART2）、非目标窗口拒绝。
static VOID TestPort0DeskSwitch(VOID)
{
  KmdCaseBegin("disp-mode-port0-desk-switch");
  MODE_RIG R;
  if (!ModeRigBase(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  PRKG_DISP D = R.Disp;
  SwitchRigSetup(&R);

  RKG_DISP_MPO_ORDER_IN Oi;
  RKG_DISP_MPO_ORDER Ord;
  RtlZeroMemory(&Oi, sizeof(Oi));
  Oi.LayerSel = kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL));
  Oi.PortSel = kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL));
  Oi.Port = RKG_DISP_PORT0;
  Oi.DeskWin = RKG_DISP_WIN_CLUSTER2;
  uint32_t orderOk = RkgDispCalcMpoLayerOrder(&Oi, &Ord);

  ULONG mark = kshim_mmio_trace_count();
  BOOLEAN ok = RkgDispPort0DeskSwitchTo(D, RKG_DISP_WIN_CLUSTER2, "selftest-fwd");
  ULONG cfg = CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE));
  KCHECK(ok && orderOk == RKG_DISP_MPO_ORD_OK && Ord.Changed != 0u && cfg == 1u,
         "switch to cluster2: ret %u (want 1), layer order %u (want ok %u) changed %u (want != 0: RkgDispVop2OvlApply ran), "
         "cfg_done %lu (want 1)", (UINT)ok, orderOk, RKG_DISP_MPO_ORD_OK, Ord.Changed, cfg);
  ULONG clCtrl0 = kshim_mmio_peek32(VOP2_REG(MODE_CLUSTER2_BASE + RKG_DISP_MPO_CL_CTRL0_OFF));
  ULONG clMst = kshim_mmio_peek32(VOP2_REG(MODE_CLUSTER2_BASE + RKG_DISP_MPO_CL_YRGB_MST_OFF));
  ULONG clVir = kshim_mmio_peek32(VOP2_REG(MODE_CLUSTER2_BASE + RKG_DISP_MPO_CL_VIR_OFF));
  ULONG clAct = kshim_mmio_peek32(VOP2_REG(MODE_CLUSTER2_BASE + RKG_DISP_MPO_CL_ACT_INFO_OFF));
  KCHECK((clCtrl0 & RKG_DISP_MPO_CL_ENABLE) != 0u && clMst == MODE_SCAN_PA && clVir == MODE_DESK_VIR &&
           clAct == MODE_DESK_ACT && kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL)) == Ord.NewLayerSel,
         "switch to cluster2 registers: ctrl0 0x%08lx (win_en bit must be set), mst 0x%08x vir 0x%08x act 0x%08x (want "
         "0x%08x/0x%08x/0x%08x), ovl_layer_sel 0x%08lx (want the order's 0x%08lx)", clCtrl0, clMst, clVir, clAct, MODE_SCAN_PA,
         MODE_DESK_VIR, MODE_DESK_ACT, kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL)), Ord.NewLayerSel);
  KCHECK(D->Desk.DeskWin[RKG_DISP_PORT0] == RKG_DISP_WIN_CLUSTER2 &&
           D->Desk.DeskState[RKG_DISP_PORT0] == RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888) &&
           InterlockedCompareExchange(&D->Desk.DeskSwTries[0], 0, 0) == 1 && InterlockedCompareExchange(&D->Desk.DeskSwOk[0], 0, 0) == 1 &&
           InterlockedCompareExchange(&D->Desk.DeskSwLastDir, 0, 0) == 0 &&
           InterlockedCompareExchange(&D->Desk.DeskSwLastResult, 0, 0) == RKG_DISP_DESK_R_OK,
         "switch to cluster2 record: win %lu (want cluster2 %u), layout 0x%lx (want 0x%lx), tries %ld ok %ld last dir %ld "
         "result %ld (want 1/1/0/%u)", D->Desk.DeskWin[RKG_DISP_PORT0], RKG_DISP_WIN_CLUSTER2, D->Desk.DeskState[RKG_DISP_PORT0],
         RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888),
         InterlockedCompareExchange(&D->Desk.DeskSwTries[0], 0, 0), InterlockedCompareExchange(&D->Desk.DeskSwOk[0], 0, 0),
         InterlockedCompareExchange(&D->Desk.DeskSwLastDir, 0, 0), InterlockedCompareExchange(&D->Desk.DeskSwLastResult, 0, 0),
         RKG_DISP_DESK_R_OK);
  // ESMART2 的 WIN_EN 已被这一笔关掉
  RKG_DISP_SNAP_ITEM E2Ctrl = {0};
  uint32_t fE2 = RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, &E2Ctrl);
  KCHECK(fE2 && (kshim_mmio_peek32(VOP2_REG(E2Ctrl.Off)) & RKG_DISP_LAYER_WIN_EN) == 0u,
         "switch to cluster2 closes esmart2: region0_ctrl 0x%08lx (win_en bit must be 0)", kshim_mmio_peek32(VOP2_REG(E2Ctrl.Off)));

  // 关窗入口：桌面记在 CLUSTER2 时按 EN 两笔写 1
  RKG_DISP_WIN_WRITE EnW[2];
  uint32_t enN = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 1u, EnW, 2u);
  PCSTR why = NULL;
  kshim_mmio_poke32(VOP2_REG(MODE_CLUSTER2_BASE + RKG_DISP_MPO_CL_CTRL0_OFF), 0u);
  mark = kshim_mmio_trace_count();
  BOOLEAN opened = RkgDispDeskOpen(D, RKG_DISP_PORT0, &why);
  ULONG enBad = 0u;
  for (uint32_t i = 0; i < enN && i < 2u; i++) {
    if ((kshim_mmio_peek32(VOP2_REG(EnW[i].Off)) & EnW[i].Mask) != (EnW[i].Val & EnW[i].Mask)) enBad++;
  }
  KCHECK(opened && enN == 2u && enBad == 0u && CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)) == 1u,
         "desk open: ret %u (want 1), enable writes %lu (want 2), mismatched enable bits %lu (want 0), cfg_done %lu (want 1)",
         (UINT)opened, enN, enBad, CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)));
  D->Desk.DeskWin[RKG_DISP_PORT0] = 99u;
  mark = kshim_mmio_trace_count();
  opened = RkgDispDeskOpen(D, RKG_DISP_PORT0, &why);
  KCHECK(!opened && why != NULL && WritesFrom(mark) == 0u,
         "desk open without a layer window: ret %u (want 0), reason %s, %lu write(s) (want 0)", (UINT)opened,
         why ? why : "(null)", WritesFrom(mark));

  // 反向、端口 0 不出帧：地址取固件帧缓冲、不等提交位，记录搬回 ESMART2
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  D->Vop2Io.OvlValid = 0u;
  (VOID)InterlockedExchange(&D->Port0.Port0VpStandby, 1);
  RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, &E2Ctrl);
  RKG_DISP_WIN_WRITE BackW[8];
  uint32_t backN = RkgDispCalcPort0DeskBackWrites(MODE_FW_SCAN_PA, E2Ctrl.Mask, E2Ctrl.Mask, BackW, 8u);
  mark = kshim_mmio_trace_count();
  BOOLEAN backOk = RkgDispPort0DeskSwitchTo(D, RKG_DISP_WIN_ESMART2, "selftest-back-noscan");
  ULONG backBad = 0u;
  for (uint32_t i = 0; i < backN; i++) {
    if ((kshim_mmio_peek32(VOP2_REG(BackW[i].Off)) & BackW[i].Mask) != (BackW[i].Val & BackW[i].Mask)) backBad++;
  }
  KCHECK(backOk && backBad == 0u && D->Desk.DeskWin[RKG_DISP_PORT0] == RKG_DISP_WIN_ESMART2 &&
           InterlockedCompareExchange(&D->Desk.DeskSwTries[1], 0, 0) == 1 && InterlockedCompareExchange(&D->Desk.DeskSwOk[1], 0, 0) == 1 &&
           InterlockedCompareExchange(&D->Desk.DeskSwLastDir, 0, 0) == 1 &&
           CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)) == 1u,
         "switch back, port 0 not scanning: ret %u, mismatched back write(s) %lu (want 0), win %lu (want esmart2 %u), tries "
         "%ld ok %ld last dir %ld (want 1/1/1), cfg_done %lu (want 1)", (UINT)backOk, backBad, D->Desk.DeskWin[RKG_DISP_PORT0],
         RKG_DISP_WIN_ESMART2, InterlockedCompareExchange(&D->Desk.DeskSwTries[1], 0, 0),
         InterlockedCompareExchange(&D->Desk.DeskSwOk[1], 0, 0), InterlockedCompareExchange(&D->Desk.DeskSwLastDir, 0, 0),
         CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)));

  // 反向、端口 0 在出帧（CLUSTER2 的 MST 可读）：地址取读回的 CLUSTER2 MST，读回确认之后改记录
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  D->Vop2Io.OvlValid = 0u;
  (VOID)InterlockedExchange(&D->Port0.Port0VpStandby, 0);
  D->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  (VOID)InterlockedExchange(&D->Port0.Port0LeftOff, 0);
  kshim_mmio_poke32(VOP2_REG(MODE_CLUSTER2_BASE + RKG_DISP_MPO_CL_YRGB_MST_OFF), MODE_CL_SCAN_PA);
  mark = kshim_mmio_trace_count();
  BOOLEAN backScan = RkgDispPort0DeskSwitchTo(D, RKG_DISP_WIN_ESMART2, "selftest-back-live");
  KCHECK(backScan && D->Desk.DeskWin[RKG_DISP_PORT0] == RKG_DISP_WIN_ESMART2 &&
           InterlockedCompareExchange(&D->Desk.DeskSwTries[1], 0, 0) == 2 && InterlockedCompareExchange(&D->Desk.DeskSwOk[1], 0, 0) == 2 &&
           (kshim_mmio_peek32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_YRGB_MST_OFF)) == MODE_CL_SCAN_PA),
         "switch back, port 0 scanning: ret %u (want 1), win %lu (want esmart2 %u), tries %ld ok %ld (want 2/2), esmart2 "
         "mst 0x%08x (want the live cluster2 mst 0x%08x)", (UINT)backScan, D->Desk.DeskWin[RKG_DISP_PORT0], RKG_DISP_WIN_ESMART2,
         InterlockedCompareExchange(&D->Desk.DeskSwTries[1], 0, 0), InterlockedCompareExchange(&D->Desk.DeskSwOk[1], 0, 0),
         kshim_mmio_peek32(VOP2_REG(MODE_ESMART2_BASE + RKG_DISP_WIN_YRGB_MST_OFF)), MODE_CL_SCAN_PA);

  // 读回不一致：CLUSTER2 的 CTRL2 写被吞掉，GroupCheck 报不一致 → 当场按快照回滚、记录留 ESMART2
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  D->Vop2Io.OvlValid = 0u;
  kshim_mmio_poke32(VOP2_REG(E2Ctrl.Off), 0x0000033Fu);
  g_Vop2LiePa = VOP2_REG(E2Ctrl.Off);
  (VOID)InterlockedExchange(&g_Vop2LieHits, 0);
  LONG tries0 = InterlockedCompareExchange(&D->Desk.DeskSwTries[0], 0, 0);
  LONG ok0 = InterlockedCompareExchange(&D->Desk.DeskSwOk[0], 0, 0);
  mark = kshim_mmio_trace_count();
  BOOLEAN lied = RkgDispPort0DeskSwitchTo(D, RKG_DISP_WIN_CLUSTER2, "selftest-lie");
  LONG lieHits = InterlockedCompareExchange(&g_Vop2LieHits, 0, 0);
  ULONG lieWrites = CountWritesTo(mark, VOP2_REG(E2Ctrl.Off));
  g_Vop2LiePa = 0;
  KCHECK(!lied && lieHits >= 1 && lieWrites >= 1 && D->Desk.DeskWin[RKG_DISP_PORT0] == RKG_DISP_WIN_ESMART2 &&
           InterlockedCompareExchange(&D->Desk.DeskSwTries[0], 0, 0) == tries0 + 1 &&
           InterlockedCompareExchange(&D->Desk.DeskSwOk[0], 0, 0) == ok0 &&
           InterlockedCompareExchange(&D->Desk.DeskSwLastResult, 0, 0) == RKG_DISP_DESK_R_MISMATCH &&
           (kshim_mmio_peek32(VOP2_REG(E2Ctrl.Off)) & RKG_DISP_LAYER_WIN_EN) != 0u,
         "switch with a readback mismatch: ret %u (want 0), swallowed %ld write(s) of %lu (want >= 1 each), win %lu (want "
         "esmart2 %u), tries %ld (want %ld), ok %ld (want %ld unchanged), last result %ld (want mismatch %u), esmart2 "
         "region0_ctrl 0x%08lx (win_en must be back)", (UINT)lied, lieHits, lieWrites, D->Desk.DeskWin[RKG_DISP_PORT0],
         RKG_DISP_WIN_ESMART2, InterlockedCompareExchange(&D->Desk.DeskSwTries[0], 0, 0), tries0 + 1,
         InterlockedCompareExchange(&D->Desk.DeskSwOk[0], 0, 0), ok0,
         InterlockedCompareExchange(&D->Desk.DeskSwLastResult, 0, 0), RKG_DISP_DESK_R_MISMATCH,
         kshim_mmio_peek32(VOP2_REG(E2Ctrl.Off)));

  // 目标不是 CLUSTER2/ESMART2：拒绝，一笔不写
  mark = kshim_mmio_trace_count();
  BOOLEAN rejected = RkgDispPort0DeskSwitchTo(D, 200u, "selftest-bad");
  KCHECK(!rejected && kshim_mmio_trace_count() == mark,
         "switch to window 200: ret %u (want 0), %lu access(es) (want 0)", (UINT)rejected, kshim_mmio_trace_count() - mark);
  ModeRigDown(&R);
  KmdCaseEnd();
}

// 7. 桌面几何记录发布/读取 与 只写扫描地址（RkgDispSwitchScanBase）：成功、非法地址拒绝。
static VOID TestDeskGeomAndScanBase(VOID)
{
  KmdCaseBegin("disp-mode-desk-geom-scan-base");
  MODE_RIG R;
  if (!ModeRigBase(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  PRKG_DISP D = R.Disp;
  RKG_DISP_WIN_GEOM G;
  RKG_DISP_WIN_GEOM Out;
  LONG seq0 = InterlockedCompareExchange(&D->Desk.DeskGeomSeq[RKG_DISP_PORT0], 0, 0);

  RkgDispCalcGeomIdentity(MODE_DESK_W, MODE_DESK_H, MODE_DESK_PITCH, &G);
  RkgDispDeskGeomPublish(D, RKG_DISP_PORT0, &G);
  uint32_t got = RkgDispDeskGeomReadOk(D, RKG_DISP_PORT0, &Out);
  KCHECK(InterlockedCompareExchange(&D->Desk.DeskGeomSeq[RKG_DISP_PORT0], 0, 0) == seq0 + 2 &&
           D->Desk.DeskGeomValid[RKG_DISP_PORT0] == 1u && got == 1u && Out.SrcW == G.SrcW && Out.SrcH == G.SrcH &&
           Out.Pitch == G.Pitch && Out.Plan.DstW == G.Plan.DstW,
         "desk geom publish/read: seq %ld (want %ld), valid %lu, read ok %u, src %ux%u pitch %lu (want %ux%u/%lu)",
         InterlockedCompareExchange(&D->Desk.DeskGeomSeq[RKG_DISP_PORT0], 0, 0), seq0 + 2, D->Desk.DeskGeomValid[RKG_DISP_PORT0], got,
         Out.SrcW, Out.SrcH, Out.Pitch, G.SrcW, G.SrcH, G.Pitch);
  RkgDispDeskGeomPublish(D, RKG_DISP_PORT0, NULL);
  got = RkgDispDeskGeomReadOk(D, RKG_DISP_PORT0, &Out);
  KCHECK(D->Desk.DeskGeomValid[RKG_DISP_PORT0] == 0u && got == 0u &&
           InterlockedCompareExchange(&D->Desk.DeskGeomSeq[RKG_DISP_PORT0], 0, 0) == seq0 + 4,
         "desk geom withdraw: valid %lu (want 0), read ok %u (want 0), seq %ld (want %ld)", D->Desk.DeskGeomValid[RKG_DISP_PORT0],
         got, InterlockedCompareExchange(&D->Desk.DeskGeomSeq[RKG_DISP_PORT0], 0, 0), seq0 + 4);

  // 只写扫描地址：桌面记在 ESMART2，MST 落在 ESMART2 的偏移上并读回确认
  D->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  kshim_mmio_poke32(MODE_MST_REG, MODE_SCAN_PA);
  BOOLEAN rb = TRUE;
  ULONG mark = kshim_mmio_trace_count();
  NTSTATUS st = RkgDispSwitchScanBase(D, RKG_DISP_PORT0, MODE_CL_SCAN_PA, &rb);
  KCHECK(NT_SUCCESS(st) && rb == FALSE && CountWritesTo(mark, MODE_MST_REG) == 1u &&
           kshim_mmio_peek32(MODE_MST_REG) == MODE_CL_SCAN_PA,
         "switch scan base: status 0x%08lx (want success), rollback %u (want 0), mst writes %lu (want 1), mst 0x%08x (want "
         "0x%08x)", (ULONG)st, (UINT)rb, CountWritesTo(mark, MODE_MST_REG), kshim_mmio_peek32(MODE_MST_REG), MODE_CL_SCAN_PA);
  mark = kshim_mmio_trace_count();
  rb = TRUE;
  st = RkgDispSwitchScanBase(D, RKG_DISP_PORT0, MODE_CL_SCAN_PA + 2u, &rb);
  KCHECK(st == STATUS_INVALID_PARAMETER && rb == FALSE && kshim_mmio_trace_count() == mark &&
           kshim_mmio_peek32(MODE_MST_REG) == MODE_CL_SCAN_PA,
         "switch scan base with an unaligned address: status 0x%08lx (want invalid parameter 0x%08lx), rollback %u, %lu "
         "access(es) (want 0), mst 0x%08x (want unchanged)", (ULONG)st, (ULONG)STATUS_INVALID_PARAMETER, (UINT)rb,
         kshim_mmio_trace_count() - mark, kshim_mmio_peek32(MODE_MST_REG));
  ModeRigDown(&R);
  KmdCaseEnd();
}

// 8. 视频端口待机与撤回：RkgDispVpStandby 只写 DSP_CTRL 的待机位与 CFG_DONE；RkgDispVpRestore 按 Stage 撤回接口位与
//    GRF（hiword 写），清空记录；重复调是空操作。
static VOID TestVpStandbyRestore(VOID)
{
  KmdCaseBegin("disp-mode-vp-standby-restore");
  MODE_RIG R;
  if (!ModeRigBase(&R)) {
    ModeRigDown(&R);
    KmdCaseEnd();
    return;
  }
  ModeRigRestoreWindows(&R);
  PRKG_DISP D = R.Disp;
  RKG_DISP_VP_PORT_PARAM Prm;

  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_DSP_IF_CTRL), 0u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_DSP_IF_EN), 0u);
  RkgDispVop2WriteReg(D, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2), 0x0006000Fu);
  RkgDispVop2WriteReg(D, RKG_DISP_VOP2_DSP_IF_CTRL, 0x00300000u);
  RkgDispVop2WriteReg(D, RKG_DISP_VOP2_DSP_IF_EN, 0x000C0038u);
  kshim_mmio_poke32(MODE_VOPGRF(RKG_DISP_VOP_GRF_VOP_CON2_OFF), 0u);
  kshim_mmio_poke32(MODE_GRF(RKG_DISP_VO_GRF_CON0_OFF), 0u);

  ULONG mark = kshim_mmio_trace_count();
  BOOLEAN held = RkgDispVpStandby(D, RKG_DISP_PORT0, FALSE);
  ULONG ctrl = kshim_mmio_peek32(VOP2_REG(MODE_VP_DSP_CTRL));
  KCHECK(!held && ctrl == (0x0006000Fu | RKG_DISP_VOP2_VP_STANDBY) &&
           CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)) == 1u,
         "vp standby: ret %u (want 0 without wait hold), dsp_ctrl 0x%08lx (want 0x%08lx), cfg_done writes %lu (want 1)",
         (UINT)held, ctrl, 0x0006000Fu | RKG_DISP_VOP2_VP_STANDBY,
         CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)));
  mark = kshim_mmio_trace_count();
  held = RkgDispVpStandby(D, RKG_DISP_PORT0, FALSE);
  KCHECK(!held && WritesFrom(mark) == 0u && CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)) == 0u,
         "vp standby again: ret %u (want 0), %lu write(s) (want 0: already in standby), cfg_done %lu (want 0)", (UINT)held,
         WritesFrom(mark), CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_CFG_DONE)));

  RKG_DISP_VP_ENTRY *E = &D->Desk.VpEntry[RKG_DISP_PORT0];
  uint32_t prmOk = RkgDispCalcVpPortParam(RKG_DISP_PORT0, &Prm);
  E->Stage = RKG_DISP_VP_ST_VP | RKG_DISP_VP_ST_IF;
  E->VopCon2 = 0x00000004u;
  E->Vo1Con0 = 0x00000040u;
  E->DspIfCtrl = 0x000A0000u;
  E->DspIfEn = 0x00020008u;
  mark = kshim_mmio_trace_count();
  RkgDispVpRestore(D, RKG_DISP_PORT0, FALSE);
  ULONG wantCtrl = (0x00300000u & ~Prm.IfCtrlMask) | (E->DspIfCtrl & Prm.IfCtrlMask);
  ULONG wantEn = (0x000C0038u & ~Prm.IfEnMask) | (E->DspIfEn & Prm.IfEnMask);
  KCHECK(prmOk && E->Stage == 0u &&
           CountWritesTo(mark, VOP2_REG(RKG_DISP_VOP2_DSP_IF_CTRL)) == 1u &&
           kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_DSP_IF_CTRL)) == wantCtrl &&
           kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_DSP_IF_EN)) == wantEn &&
           kshim_mmio_peek32(MODE_VOPGRF(RKG_DISP_VOP_GRF_VOP_CON2_OFF)) ==
             ((Prm.VopCon2En << 16) | (0x00000004u & Prm.VopCon2En)) &&
           kshim_mmio_peek32(MODE_GRF(RKG_DISP_VO_GRF_CON0_OFF)) ==
             ((Prm.PolMask << 16) | (0x00000040u & Prm.PolMask)),
         "vp restore: param %u, stage 0x%lx (want 0), if_ctrl 0x%08lx (want 0x%08lx), if_en 0x%08lx (want 0x%08lx), "
         "vop_con2 0x%08lx, vo1_con0 0x%08lx (want the hiword writes)", prmOk, E->Stage,
         kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_DSP_IF_CTRL)), wantCtrl, kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_DSP_IF_EN)),
         wantEn, kshim_mmio_peek32(MODE_VOPGRF(RKG_DISP_VOP_GRF_VOP_CON2_OFF)),
         kshim_mmio_peek32(MODE_GRF(RKG_DISP_VO_GRF_CON0_OFF)));
  mark = kshim_mmio_trace_count();
  RkgDispVpRestore(D, RKG_DISP_PORT0, FALSE);
  KCHECK(E->Stage == 0u && kshim_mmio_trace_count() == mark,
         "vp restore again: stage 0x%lx (want 0), %lu access(es) (want 0)", E->Stage, kshim_mmio_trace_count() - mark);

  // 光标图层记录撤回：Bound 清 0、本口窗口记录整组清 0
  D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound = 1u;
  D->Pointer.CursorLayer[RKG_DISP_PORT0].Failed = 1u;
  D->Pointer.CursorPort[RKG_DISP_PORT0].WinOn = 1u;
  D->Pointer.CursorPort[RKG_DISP_PORT0].Slot = 3u;
  RkgDispCursorLayerForget(D, RKG_DISP_PORT0);
  KCHECK(D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 0u &&
           D->Pointer.CursorPort[RKG_DISP_PORT0].WinOn == 0u && D->Pointer.CursorPort[RKG_DISP_PORT0].Slot == 0u,
         "cursor layer forget: bound %lu (want 0), window on %lu slot %lu (want 0/0)",
         D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound, D->Pointer.CursorPort[RKG_DISP_PORT0].WinOn,
         D->Pointer.CursorPort[RKG_DISP_PORT0].Slot);
  D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound = 1u;
  RkgDispCursorLayerForget(D, RKG_DISP_PORT_COUNT);
  KCHECK(D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 1u, "cursor layer forget with a bad port leaves the record alone: bound %lu "
         "(want 1)", D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound);
  D->Pointer.CursorLayer[RKG_DISP_PORT0].Bound = 0u;
  ModeRigDown(&R);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) return 2;
  // 缩放取值：D3DKMDT_VPPS_STRETCHED、D3DKMDT_VPPS_UNPINNED、D3DKMDT_VPPS_NOTSPECIFIED
  TestBackFwRecord(D3DKMDT_VPPS_STRETCHED, "stretched");
  TestBackFwRecord(D3DKMDT_VPPS_UNPINNED, "unpinned");
  TestBackFwRecord(D3DKMDT_VPPS_NOTSPECIFIED, "notspecified");
  TestBackNoApplied();
  TestLinkCapsLog();
  TestVidpnLogAndTdrReset();
  TestPwrClusterDown();
  TestModeRestoreSnapshot();
  TestModeRestoreClusterDesk();
  TestModeRestoreHdmiOff();
  TestModeRestorePartialSnap();
  TestPort0EdidRead();
  TestPort0DeskSwitch();
  TestDeskGeomAndScanBase();
  TestVpStandbyRestore();
  TestAudioPort0AndStatus();
  TestFlipTdrDeskReset();
  return KmdFinish("test_kmd_dispback");
}
