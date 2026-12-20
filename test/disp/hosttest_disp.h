// hosttest_disp.h：主机自测 hosttest_disp 各源文件共用的声明。
//   test/hosttest_disp.c 是主文件：检查骨架（Check、Section 与分节小计）与 main，main 按固定顺序调用各节入口，
//   输出的节序与逐条 ok/FAIL 由它决定。各节的用例按子系统分在 test/disp/test_*.c，每份单独编译，只改一份时
//   test/run-disp.ps1 只重编这一份再链接。
//   本头文件只放跨源文件用到的东西：SDK 与驱动头的包含、两个以上源文件共用的常量与类型、共用辅助函数与数据的
//   声明（定义在注明的源文件里）、各节入口的原型。只在一个源文件里用到的保持 static，留在那个文件里。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#ifndef HOSTTEST_DISP_H
#define HOSTTEST_DISP_H

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>          // D53：SDK 的 Gamma 斜坡结构要先有 Windows 基本类型
#include <d3dkmthk.h>         // D53：D3DDDI_GAMMA_RAMP_RGB256x3x16 与 D3DDDI_GAMMA_RAMP_DXGI_1 按 SDK 原文

#define RKG_DISP_CALC_PROTOTYPES     // 展开 dispout_calc.h 的原型段（dispout_calc.c 的原型只有那一份）
#include "dispout_regs.h"
#include "dispout_calc.h"   // 与驱动共用的常量、结构与纯函数原型（只有这一份）
#include "dispout_vrr.h"    // D155：中断镜像的周期帧通知位（RKG_DISP_IRQ_LINE1*）与 LINE_FLAG 的 NUM1 掩码
#include "dispout_ctm.h"    // 3D 表控制寄存器的偏移与两位使能
#include "vopmmu.h"         // D153：光圈段号与光标缓冲、3D 表缓冲在自管区的固定 IOVA（纯头，不依赖 ntddk.h）
#include "dispout_hdptx.h"   // D11：第二个口 PHY 的写入计划（纯函数，不依赖 ntddk.h）
#include "dispout_edid.h"    // D15：时序输入用 RKG_DISP_EDID_MODE（只取类型，不调 dispout_edid.c）
#include "dispout_hpd.h"     // D23：热插拔的去抖状态机（纯头，不依赖 ntddk.h）
#include "dispout_hdmiqp.h"  // D33：HDMI 控制器的端口参数表与一次性准备核对（纯函数段，不进 _NTDDK_ 段）
#include "dispout_mpo.h"    // D74：CLUSTER2 关窗两笔的掩码取 RKG_DISP_MPO_CL_ENABLE（纯头）
#include "dispout_wb.h"     // 画面回读的几何、因子、写值、校准结论与原因码（纯头，不依赖 ntddk.h）
#include "dispout_s3d.h"    // 立体翻页两个窗口的纯函数输入与结论（实现随 hosttest_disp 链接）
#include "dispout_audio.h"   // D93：音频包的 N 与 CTS、通道状态、信息帧、打开条件与只读记录的表（纯头）
#include "dispout_eld.h"     // D94：由 EDID 造 ELD 与基本音频判定（纯头）
#include "dispdiag.h"        // KMD-DIAG-DDIAG：显示诊断的快照与两个镜像输出（纯头，不含 dispmprt.h）

// 第一个口的几组板上值：固件 1080p 的帧缓冲 1920x1080 行距 7680、地址 0xE76E0000；Pixio 的 4K60 窗口 3840x2160
// 行距 15360（开发板实测）；两块缓冲的地址是设想值。
#define D67_FW_PA    0xe76e0000ull
#define D67_B1080    0xea000000ull
#define D67_B4K      0xe9000000ull
#define D67_LEN_1080 (7680ull * 1080u)
#define D67_LEN_4K   (15360ull * 2160u)
#define HOST_DDC_OP_FM_READ     0x4u   // bit2：块内读（EDID 与 SCDC 都用它）
#define HOST_DDC_OP_EXT_READ    0x10u  // bit4：带段指针的扩展读
#define HOST_DDC_OP_FM_WRITE    0x2u   // bit1：写
#define HOST_DDC_ICTRL0_FIELDS  0x000FFFFEu   // [19:1]：三段合起来的掩码
#define HOST_DDC_ICTRL0_OTHER   0xFFF00001u   // [19:1] 之外：FM_EN bit0 与 [31:20]
#define HOST_DDC_ICTRL0_BOARD   0x0007FA00u   // 板上读到的原值
#define RKG_DISP_WIRE_GROUP(V, Sh) (((V) >> (Sh)) & 0x3Fu)
// 已向系统报告的目标位图（RkgDispTargetValid 按 PortMask 给）：开关 DpPort = 0 时只有两个 HDMI 口（0x3），
// DpPort = 1（缺省）时另有目标 2（0x7）。只涉及两个 HDMI 口的用例取 0x3，结论与没有第三个目标时逐项相同。
#define HOST_TGT_HDMI  0x3u
#define HOST_TGT_ALL   0x7u
#define VOP2_FAKE_MAX 8

typedef struct {
  uint32_t Off;
  uint32_t Val;
} VOP2_FAKE_WRITE;

typedef struct {
  uint64_t Pa;
  uint32_t Val;
} PHY_GOLDEN;

#define PHY_GOLDEN_MAX 200
// 把计划按驱动的语义执行到假寄存器上：PHY 本体整字写或读改写；GRF、PMU1CRU 与 CRU 主块是 hiword 写；
// 延时项记成 PHY_GOLDEN_DELAY。
// 写记录 = 每笔写的（绝对地址，实际写进寄存器的值），与旧模拟器的 g_writes 同口径。
typedef struct {
  PHY_GOLDEN D[PHY_GOLDEN_MAX];
  int        N;
  uint32_t   Reg[0x300];        // PHY 本体的假寄存器（读改写要读回；CMN 与 lane 的偏移都在 0x300 以下）
} PHY_FAKE;

#define LD_PORTSEL  0xa5a47738u
#define LD_LAYERSEL 0x76543210u

#define D38_WIN_BASE   0x1C00u
#define D38_WIN_WORDS  16u          // 0x1C00..0x1C3C

#define D70_SOC_BOTH        0x1dff2240u   // 两口都接（端口 1 点亮那一拍）
#define D70_SOC_P0_OUT      0x1de24240u   // 端口 0 先掉（0xE03 那一行）
#define D70_SOC_NONE        0x00024240u   // 两口都掉（线程报端口 1 掉那一拍）
#define D70_SOC_NONE_B      0x00024250u   // 两口都掉，低字节另一种读数
#define D70_SOC_P0_ONLY     0x001f2240u   // 线拔着开机后插上 Linkr：只有端口 0


// ---- 共用的辅助函数与数据，定义在 hosttest_disp.c -------------------------------------------------------------------
RKG_DISP_EDID_STATUS
EdidParseDefault (const uint8_t *Edid, uint32_t Len, RKG_DISP_EDID_INFO *Info, RKG_DISP_EDID_MODE *Modes,
                  uint32_t MaxModes, uint32_t *OutCount);
uint32_t PathFeeds (const RKG_DISP_PATH_PAIR *Paths, uint32_t Count, uint32_t *Feed, uint32_t Max);
uint32_t
HostSignal (const RKG_DISP_EDID_MODE *Mode, uint32_t *Ht, uint32_t *Vt, uint32_t *Vs, uint32_t *Hs, uint32_t *Pr);
uint32_t
HostPick (const RKG_DISP_EDID_MODE *Modes, uint32_t Count, uint32_t Width, uint32_t Height, uint32_t WantHz,
          uint32_t *OutIndex, uint32_t *OutChosenHz, uint32_t *OutExact);
void Check (int Ok, const char *Fmt, ...);
void Section (const char *Name);

// ---- 共用的辅助函数与数据，定义在 test_vop.c ------------------------------------------------------------------------
extern VOP2_FAKE_WRITE gVop2Writes[VOP2_FAKE_MAX];
extern int gVop2WriteCount;
extern const RKG_DISP_MMIO gVop2Fake;
void Vop2Reset (void);
uint32_t BaseEmit (const RKG_DISP_MMIO *Mmio, void *Ctx, uint32_t Port, uint32_t DeskWin, uint64_t Pa);
RKG_DISP_EDID_MODE
VpMode (uint32_t ClockKhz, uint16_t Hd, uint16_t Hss, uint16_t Hse, uint16_t Ht, uint16_t Vd, uint16_t Vss,
        uint16_t Vse, uint16_t Vt, uint8_t Hpos, uint8_t Vpos, uint32_t Vic);

// ---- 共用的辅助函数与数据，定义在 test_path.c -----------------------------------------------------------------------
uint32_t HostModeHz (const RKG_DISP_EDID_MODE *M);
uint32_t StopWalk (uint32_t Fpm, uint32_t Joined, uint32_t *Out, uint32_t Max);

// ---- 共用的辅助函数与数据，定义在 test_hdmi.c -----------------------------------------------------------------------
uint32_t PhyFakeRead (PHY_FAKE *F, uint32_t Off);
int PhyRunPlan (const RKG_DISP_PORT_HW *Hw, const RKG_DISP_PHY_WRITE *Plan, uint32_t Count, PHY_FAKE *F);
void PhyFakeReset (PHY_FAKE *F);
extern const uint8_t kEdidLinkr[256];
extern const uint8_t kEdidSamzhe[256];
extern const uint8_t kEdidPixio[384];

// ---- 各节入口（hosttest_disp.c 的 main 调用；按所在源文件分组，组内按 main 的调用顺序） -----------------------------
// test_vop.c
void TestIrq (void);
void TestChildTable (void);
void TestTopology (void);
void TestModeTable (void);
void TestVop2Base (void);
void TestScanAddrUsable (void);
void TestFlipSpan (void);
void TestScanLine (void);
void TestDirectFlip (void);
void TestTiming (void);
void TestBlueScreen (void);
void TestBsPick (void);
void TestBsBuffer (void);
void TestPll (void);
void TestVpTiming (void);
void TestRotation (void);
void TestLayer (void);
void TestPathFields (void);
void TestLayerGeom (void);
void TestScaleFactor (void);
void TestScalePlan (void);
void TestScaleSupport (void);
void TestScaleWrites (void);
void TestPostRegion (void);
void TestSnap (void);
void TestWindowPitch (void);
void TestPllSdiv (void);
void TestPort01080p30 (void);
void TestInterlacedModes (void);
void TestInterlacedTiming (void);
void TestInterlacedVidpn (void);
void TestInterlacedScanLine (void);
// test_irq.c
void TestVsyncTargets (void);
void TestIrqInit (void);
void TestIrqRearm (void);
void TestPfnMirror (void);
void TestIrqMirror (void);
void TestIrqSetup (void);
void TestHpd (void);
void TestHpdPulse (const uint8_t *BoardEdid, uint32_t BoardEdidLen);
void TestHpdTestSwitches (void);
void TestPort1ConnectReadiness (void);
void TestConnState (void);
void TestPort0Hotplug (void);
void TestWinResources (void);
void TestWinResourcesVideoIrqs (void);
void TestDpWindowResource (void);
void TestGammaWindowResource (void);
void TestDispDiag (void);
void TestConnChange (void);
void TestSetTimingConnId (void);
// test_ready.c：D72 每口的就绪结论行（RkgDispCalcReadyLine）
void TestPortReady (void);
// test_flip.c
void TestApCheck (void);
void TestMpoCheck (void);
void TestMpo3Check (void);
void TestMpoSource1 (void);
void TestMpoFlipDone (void);
void TestFlipPerPort (void);
void TestFlipTargets (void);
void TestDeskCluster (void);
void TestSourceVisibility (void);
void TestS3dFlipWrites (void);
void TestFlipAfbc (void);
void TestDeskAfbcScale (void);
void TestDeskLinearScale (void);
void TestResumeLayout (void);
void TestDeskOpenPlan (void);
void TestFlipRefuse (void);
void TestFlipRebind (void);
void TestPort1DeskWant (void);
void TestPort0FlipPlan (void);
void TestPort1FlipPlan (void);
void TestAfbcScanout (void);
void TestAfbcOverlayScanout (void);
void TestDeskClCtrl1 (void);
void TestClAfbcRef (void);
void TestDeskResize (void);
// test_path.c
void TestPathScale (void);
void TestPathPair (void);
void TestRefreshRational (void);
void TestWireRate (void);
void TestPort1BindScale (void);
void TestPort0Scale (void);
void TestCloneCofunc (void);
void TestCloneSrcBound (void);
void TestPort1Modes (void);
void TestCloneVidPn (void);
void TestPathFeeds (void);
void TestCommitSourceOff (void);
void TestPort1ModeSwitch (void);
void TestPort1Pick (void);
void TestStopOrder (void);
void TestCommitFailBack (void);
void TestCommitFailSwitch (void);
void TestCommitFailRecover (void);
void TestPort1QueuedDisc (void);
void TestSetTimingPaths (void);
void TestSetTimingsDefault (void);
void TestSetTimingOutput (void);
void TestSetTimingTarget2 (void);
void TestSetTimingKept (void);
void TestTargetOrderForSource (void);
// test_hdmi.c
void TestPhy (void);
void TestPort0 (void);
void TestDdcIctrl0 (void);
void TestDdcI2cmLayers (void);
void TestHdcpDecode (void);
void TestPort0Modes (void);
void TestPort04k60 (void);
void TestPort0WaitTiming (void);
void TestPort0WaitHidden (void);
void TestPort0Ctrl (void);
void TestPort0EdidTable (void);
void TestAudioPackets (void);
void TestEld (void);
void TestAudioAcrSpec (void);
void TestAudioCallback (void);
void TestAudioPort0Points (void);
void TestHdmiQpCmuGuard (void);
void TestHdmiQpAviLinux (void);
// test_link.c
void TestLinkPlan (void);
void TestLinkSteps (void);
void TestWiringTables (void);
void TestScdcWatch (void);
void TestScdcWatchGrace (void);
void TestScdcFailLevel (void);
void TestScdcRelink (void);
void TestScdcRelinkTdrGate (void);
void TestDeskEnAfterTdr (void);
void TestDeskEnAfterTdrDp (void);
void TestDpDeskClose (void);
void TestDeskEnAfterTdrBugcheck (void);
void TestPort0ScdcWatch (void);
void TestScdcWatchEdidGate (void);
void TestHdmi20Rework (void);
void TestDpMode (void);
void TestDpWire (void);
void TestDpVp0Wire (void);
void TestDpEvent (void);
void TestDpWatch (void);
void TestDpRetry (void);
void TestDpSetClock (void);
void TestDpSetMode (void);
void TestDpPort1Check (void);   // D156：第二个口的关键状态快照的前后比较与一行正文
void TestFwDpIfClear (void);
void TestDpAfbc (void);
void TestDpPortZeroRange (void);
void TestTarget2Topology (void);   // DSP-MPO-POOL：目标 2 在不在已提交拓扑与进出的两笔端口归属
// test_color.c
void TestDeepColor (void);
void TestSwitchKinds (void);
void TestDeepColorDefault (void);
void TestGammaLut (void);
void TestGammaDspReadback (void);
void TestGammaTiming (void);
void TestGammaRamp (void);
void TestColorTransformDefault (void);
void TestCtmPreset (void);
void TestTargetGamma (void);
void TestQuantRange (void);
void TestHdrCapsDefault (void);
void TestWireFormat (void);
void TestYuvOutput (void);
void TestYuv420Output (void);
void TestAviContent (void);
void TestHdr10Infoframe (void);
void TestDrmInfoframe (void);
void TestDpHdr10 (void);
void TestHdrMetaHandoff (void);
void TestHdrCaps (void);
void TestMonitorLinkCaps (void);
void TestS3dPairing (void);
void TestColorimetryOverrides (void);
void TestColorimetryOverridesOrder (void);
void TestHdrSourceMode (void);
void TestHdrSourceModeSize (void);
// test_port0.c
void TestPort0FwScan (void);
void TestPort0Relock (void);
void TestPort0LayerSnap (void);
void TestPort0ScanPick (void);
void TestPort0FwFit (void);
void TestPort0WriteBack (void);
void TestPort0ClusterSnap (void);
void TestPort0RestoreDiff (void);
void TestPort0DeskSwitch (void);
void TestPort0HandbackFail (void);   // D159：停机交回的失败注入（Parameters\\HandbackFailAt）的四个判定函数
void TestPort0DeskLayer (void);
void TestPort0CloseWait (void);
void TestPort0VpHalt (void);
void TestPort0EdidReadPlan (void);
void TestPort0EdidPlanHpd (void);
void TestPort0RestartEdidAndCloneVsync (void);
// test_cursor.c
void TestCursorLayer (void);
void TestCursorShape (void);
void TestCursorPlace (void);
void TestCursorIova (void);
void TestCursorAfterRestore (void);
void TestCursorGate (void);
void TestCursorTwoPorts (void);
void TestDisplaySwitchAndCursorReadId (void);
// test_power.c
void TestPowerSteps (void);
void TestPowerEvents (void);
void TestPort0PowerOffDefault (void);
void TestResumeTakeover (void);
void TestResumeSimulation (void);
void TestResumeScanState (void);
void TestPostKeep (void);
void TestPostClean (void);
void TestPort1StandbySettle (void);
void TestChildPowerAction (void);
void TestSetTimingPower (void);
void TestPort0RetryVerdict (void);
void TestPowerColor (void);
void TestPort0LinkOff (void);
void TestPort0WbLinkOrder (void);
void TestPort0WakeGeom (void);
void TestPort0PowerOnFail (void);
void TestPort0RestoreCmu (void);
void TestPort0PowerOnFailDisconnect (void);
void TestVisCloseAndFaultTest (void);
void TestTdrScanClose (void);
void TestMpoAllOffVpStandby (void);   // D157：平面全关时等不等本口 CFG_DONE（第一个口取停扫描同一判据的反值）
void TestRatApprox (void);   // D158：分子、分母有上限时的最佳分数逼近（driver/ratapprox.h），对照穷举
void TestEngineResetPlan (void);
void TestEngineResetWords (void);
void TestEngineResetRestore (void);
void TestDispPwr (void);
void TestDispPwrRefs (void);
void TestDispPwrEnsure (void);
// test_wb.c
void TestWbPlan (void);

#endif  // HOSTTEST_DISP_H
