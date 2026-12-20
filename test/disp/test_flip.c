// test_flip.c：hosttest_disp 的用例之一，覆盖翻页与叠加——光圈翻页核对、多平面叠加、按口翻页、翻页目标、桌面簇、
//   源可见性、立体翻页写表、AFBC 与缩放、恢复布局、桌面打开计划、翻页拒绝、按口的翻页计划、簇的桌面控制与调整大小。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// =====================================================================================================================
// D154 flip aperture：vop_mmu 就绪时翻页、叠加层与 DP 目标的地址核对
// =====================================================================================================================
// 就绪之后扫描缓冲在光圈的 IOVA 空间：段号是 1，段地址就是 IOVA，核对只看段号、光圈范围与口径。期望值是
// B = 0x4000_0000、1 GiB。开发板读数：Windows 下 FwScanPa 0xE76E0000（1080p，行距 7680）、第一个口 4K 开机
// 0xE5D10000（行距 15360、高 2160，一帧 0x1FA4000 字节）；两个都高于光圈尾 0x8000_0000，按"恒等窗口不是 VidMm
// 的地址"拒绝。
void
TestApCheck (void)
{
  RKG_DISP_AP_CHK    A;
  uint32_t           Form;

  Section("D154 flip aperture");

  // ---- 五个期望值：B = 0x4000_0000、1 GiB ----
  memset(&A, 0, sizeof(A));
  A.Segment = 1u;
  A.Base = 0x40000000ull;
  A.Size = 0x40000000u;
  A.Addr = 0x40000000ull;
  A.Len = 0x7E9000ull;
  Form = 0xAAAAAAAAu;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_OK && Form == RKG_SEG_FORM_BASE,
        "[report 6.2 T10] 0x40000000 of 0x7e9000 bytes: accepted, the base-inclusive form (1)");
  A.Addr = 0x7FFFF000ull;
  A.Len = 0x2000ull;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE && Form == RKG_SEG_FORM_BASE,
        "[report 6.2 T10] 0x7ffff000 of 0x2000 bytes crosses the aperture end (0x80000000): rejected");
  A.Addr = 0x00100000ull;
  A.Len = 0x7E9000ull;
  Form = 0xAAAAAAAAu;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_FORM && Form == RKG_SEG_FORM_OFFSET,
        "[report 6.2 T10] 0x00100000 below the aperture base: rejected as the segment-offset form (2)");
  // 开发板实测的固件帧缓冲：Windows 下 FwScanPa 0xE76E0000（1080p 行距 7680）与第一个口 4K 开机的 0xE5D10000
  // （行距 15360、高 2160 → 0x1FA4000 字节）。恒等窗口的地址不是 VidMm 给的段地址，写进 MST 只会扫到恒等映射。
  A.Addr = 0xE76E0000ull;
  A.Len = 0x7E9000ull;
  Form = 0xAAAAAAAAu;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE && Form == RKG_SEG_FORM_BASE,
        "[board] FwScanPa 0xe76e0000 with the 1080p frame (0x7e9000): rejected, above the aperture end 0x80000000");
  A.Addr = 0xE5D10000ull;
  A.Len = 0x1FA4000ull;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE,
        "[board] the first port's 4K firmware frame 0xe5d10000 of 0x1fa4000 bytes: rejected (the identity window is "
        "not a VidMm address)");
  A.Addr = 0x40000000ull;
  A.Len = 0x7E9000ull;
  A.Segment = 2u;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_SEG && Form == RKG_SEG_FORM_NONE,
        "[report 6.2 T10] segment 2 while ready: rejected (the aperture is segment 1)");
  A.Segment = 1u;

  // ---- 光圈尾的两侧：整面正好到光圈尾放行，多 1 字节、起点正好在尾上、长度 0 都拒绝 ----
  A.Addr = 0x7FFFF000ull;
  A.Len = 0x1000ull;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_OK, "the last page (0x7ffff000 of 0x1000): accepted");
  A.Len = 0x1001ull;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE, "one byte past the last page: rejected");
  A.Len = 0u;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE, "length 0: rejected");
  A.Addr = 0x80000000ull;
  A.Len = 0x1000ull;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE, "a start at the aperture end: rejected");
  A.Addr = 0x40000800ull;
  A.Len = 0x1000ull;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE, "a start not page aligned: rejected");
  A.Addr = 0x40000000ull;
  A.Len = 0x7E9000ull;
  A.Size = 0u;
  Check(RkgDispCalcApCheck(&A, &Form) == RKG_DISP_AP_RANGE, "an empty aperture (size 0): rejected");
  A.Size = 0x40000000u;
  Check(RkgDispCalcApCheck(NULL, &Form) == RKG_DISP_AP_RANGE && Form == RKG_SEG_FORM_NONE,
        "a NULL description: rejected, the form is cleared");
  Check(RkgDispCalcApCheck(&A, NULL) == RKG_DISP_AP_OK, "a NULL form output: still accepted");

  // 翻页段号：退役连续块之后只报光圈段（段号 1），就绪与否都一样
  Check(RkgDispCalcFlipSeg(0u) == RKG_SEG_APERTURE && RkgDispCalcFlipSeg(1u) == RKG_SEG_APERTURE,
        "ready 0 or 1: segment is the aperture (1)");
}

// =====================================================================================================================
// DSP-MPO-FLIP mpo：多平面叠加这一次翻页的平面参数——源、平面数、图层号、平面是否开着四项
// =====================================================================================================================
void
TestMpoCheck (void)
{
  Section("DSP-MPO-FLIP mpo");

  // 平面开着、源 0、一个平面、图层 0：交给翻页本体去核对段与地址
  Check(RkgDispCalcMpoCheck(0, 1, 0, 1) == RKG_DISP_MPO_OK, "source 0, 1 plane, layer 0, enabled: ok");
  // 平面关掉、平面数为 0：不写寄存器，继续扫上一帧
  Check(RkgDispCalcMpoCheck(0, 1, 0, 0) == RKG_DISP_MPO_OFF, "the only plane disabled: off");
  Check(RkgDispCalcMpoCheck(0, 0, 0, 0) == RKG_DISP_MPO_OFF, "plane count 0: off");
  // 平面数为 0 时图层号与 Enabled 都不参与判断（系统不给 pPlanes）
  Check(RkgDispCalcMpoCheck(0, 0, 7, 1) == RKG_DISP_MPO_OFF, "plane count 0 with a stray layer: off");
  // 多于一个平面：拒绝（VOP2 的混合槽与逐平面核对现在不做）
  Check(RkgDispCalcMpoCheck(0, 2, 0, 1) == RKG_DISP_MPO_PLANES, "2 planes: rejected");
  Check(RkgDispCalcMpoCheck(0, 8, 0, 1) == RKG_DISP_MPO_PLANES, "8 planes: rejected");
  // 图层号不是 0：拒绝（每个口只绑一个窗口）
  Check(RkgDispCalcMpoCheck(0, 1, 1, 1) == RKG_DISP_MPO_LAYER, "layer 1: rejected");
  Check(RkgDispCalcMpoCheck(0, 1, 0xFFFFFFFFu, 1) == RKG_DISP_MPO_LAYER, "layer UINT_MAX: rejected");
  // 源 0 与源 1 都接：扩展时两个源各喂一个口
  Check(RkgDispCalcMpoCheck(1, 1, 0, 1) == RKG_DISP_MPO_OK, "source 1, 1 plane, layer 0, enabled: ok");
  Check(RkgDispCalcMpoCheck(1, 0, 0, 0) == RKG_DISP_MPO_OFF, "source 1 with no planes: off");
  // 源 2（目标 2，DP）只有桌面一个平面：单平面的层 0 照常放行，别的组合按没有叠加平面拒绝
  Check(RkgDispCalcMpoCheck(RKG_DISP_TGT_DP, 1, 0, 1) == RKG_DISP_MPO_OK,
        "source 2, 1 plane, layer 0, enabled: ok (the dp target scans one plane)");
  Check(RkgDispCalcMpoCheck(RKG_DISP_TGT_DP, 0, 0, 0) == RKG_DISP_MPO_OFF, "source 2 with no planes: off");
  Check(RkgDispCalcMpoCheck(RKG_DISP_TGT_DP, 2, 0, 1) == RKG_DISP_MPO_PLANES,
        "source 2, 2 planes: rejected (no overlay plane on the dp target)");
  Check(RkgDispCalcMpoCheck(RKG_DISP_TGT_DP, 1, 1, 1) == RKG_DISP_MPO_LAYER,
        "source 2, layer 1: rejected (only the primary plane)");
  // 源号越界才拒
  Check(RkgDispCalcMpoCheck(3, 1, 0, 1) == RKG_DISP_MPO_SOURCE, "source 3: rejected");
  Check(RkgDispCalcMpoCheck(0xFFFFFFFFu, 1, 0, 1) == RKG_DISP_MPO_SOURCE, "source UINT_MAX: rejected");
  // 源先于平面数判断：源越界时不管平面数怎么填都按源拒
  Check(RkgDispCalcMpoCheck(3, 3, 5, 1) == RKG_DISP_MPO_SOURCE, "source 3 wins over plane count and layer");
}

// =====================================================================================================================
// DSP-MPO-FLIP mpo3：第 3 版多平面叠加的平面参数——源、平面数、平面指针、开着、图层、上下文六项
// =====================================================================================================================
// 开发板上第 3 版还没有被调到过，所以没有板上原值可喂。
// 按 SDK 的取值把每条判据的两侧都喂一遍：平面数 0（关平面）与 1/2/8、平面表空与非空、InputFlags.Enabled 两位、
// 图层 0 与非 0、上下文数量 0 与非 0、上下文表空与非空，另加几条判序（先判什么）的用例。
void
TestMpo3Check (void)
{
  Section("DSP-MPO-FLIP mpo3");

  // 平面开着、源 0、一个平面、图层 0、有上下文：交给翻页本体去核对段与地址
  Check(RkgDispCalcMpo3Check(0, 1, 0, 0, 1, 1, 0) == RKG_DISP_MPO_OK, "source 0, 1 plane, layer 0, enabled, 1 context: ok");
  // 平面数为 0 = 关平面（系统销毁分配时就是这一种）：不写寄存器，继续扫上一帧
  Check(RkgDispCalcMpo3Check(0, 0, 0, 0, 0, 0, 1) == RKG_DISP_MPO_OFF, "plane count 0: off");
  // 平面数为 0 时系统不给平面表与上下文：先判平面数，空指针不能把正常的关平面判成拒绝
  Check(RkgDispCalcMpo3Check(0, 0, 1, 7, 1, 0, 1) == RKG_DISP_MPO_OFF, "plane count 0 with a stray layer and a null plane: off");
  // 平面数非 0 却给不出第 0 个平面：没有图层号可看，也没有分配可扫
  Check(RkgDispCalcMpo3Check(0, 1, 1, 0, 1, 1, 0) == RKG_DISP_MPO_PLANE, "1 plane but the plane pointer is null: rejected");
  Check(RkgDispCalcMpo3Check(0, 4, 1, 0, 1, 1, 0) == RKG_DISP_MPO_PLANE, "4 planes with a null plane table: rejected as a plane");
  // 多于一个平面：拒绝（VOP2 的混合槽与逐平面核对现在不做）
  Check(RkgDispCalcMpo3Check(0, 2, 0, 0, 1, 1, 0) == RKG_DISP_MPO_PLANES, "2 planes: rejected");
  Check(RkgDispCalcMpo3Check(0, 8, 0, 0, 1, 1, 0) == RKG_DISP_MPO_PLANES, "8 planes: rejected");
  // 平面没开（InputFlags.Enabled = 0）：与 v1 的 Enabled = FALSE 同一处置
  Check(RkgDispCalcMpo3Check(0, 1, 0, 0, 0, 1, 0) == RKG_DISP_MPO_OFF, "the only plane disabled: off");
  // 开着先于图层判：关着的平面不管图层号是多少都是"关平面"
  Check(RkgDispCalcMpo3Check(0, 1, 0, 3, 0, 1, 0) == RKG_DISP_MPO_OFF, "disabled plane wins over the layer index");
  // 图层号不是 0：拒绝（每个口只绑一个窗口）
  Check(RkgDispCalcMpo3Check(0, 1, 0, 1, 1, 1, 0) == RKG_DISP_MPO_LAYER, "layer 1: rejected");
  Check(RkgDispCalcMpo3Check(0, 1, 0, 0xFFFFFFFFu, 1, 1, 0) == RKG_DISP_MPO_LAYER, "layer UINT_MAX: rejected");
  // 图层先于上下文判
  Check(RkgDispCalcMpo3Check(0, 1, 0, 1, 1, 0, 1) == RKG_DISP_MPO_LAYER, "layer 1 wins over the missing context");
  // 平面开着但没有上下文数据：不知道扫哪儿（第 3 版没有 v1 的 AllocationSegment/AllocationAddress）
  Check(RkgDispCalcMpo3Check(0, 1, 0, 0, 1, 0, 1) == RKG_DISP_MPO_CONTEXT, "no context data: rejected");
  Check(RkgDispCalcMpo3Check(0, 1, 0, 0, 1, 1, 1) == RKG_DISP_MPO_CONTEXT, "a null context entry: rejected");
  Check(RkgDispCalcMpo3Check(0, 1, 0, 0, 1, 2, 1) == RKG_DISP_MPO_CONTEXT, "2 contexts with a null table: rejected");
  // 源 0 与源 1 都接：扩展时系统经这一版把源 1 的每帧翻页也交过来
  Check(RkgDispCalcMpo3Check(1, 1, 0, 0, 1, 1, 0) == RKG_DISP_MPO_OK,
        "source 1, 1 plane, layer 0, enabled, 1 context: ok");
  Check(RkgDispCalcMpo3Check(1, 0, 0, 0, 0, 0, 1) == RKG_DISP_MPO_OFF, "source 1 with no planes: off");
  // 源 2（目标 2，DP）：单平面的层 0 放行，多于一个平面与别的图层号按没有叠加平面拒绝
  Check(RkgDispCalcMpo3Check(RKG_DISP_TGT_DP, 1, 0, 0, 1, 1, 0) == RKG_DISP_MPO_OK,
        "source 2, 1 plane, layer 0, enabled, 1 context: ok");
  Check(RkgDispCalcMpo3Check(RKG_DISP_TGT_DP, 1, 0, 0, 0, 1, 0) == RKG_DISP_MPO_OFF, "source 2, plane disabled: off");
  Check(RkgDispCalcMpo3Check(RKG_DISP_TGT_DP, 2, 0, 0, 1, 1, 0) == RKG_DISP_MPO_PLANES,
        "source 2, 2 planes: rejected");
  Check(RkgDispCalcMpo3Check(RKG_DISP_TGT_DP, 1, 0, 1, 1, 1, 0) == RKG_DISP_MPO_LAYER, "source 2, layer 1: rejected");
  // 源号越界才拒，且先于其余各项
  Check(RkgDispCalcMpo3Check(3, 1, 1, 5, 0, 0, 1) == RKG_DISP_MPO_SOURCE, "source 3 wins over every other rejection");
  Check(RkgDispCalcMpo3Check(0xFFFFFFFFu, 1, 0, 0, 1, 1, 0) == RKG_DISP_MPO_SOURCE, "source UINT_MAX: rejected");
}

// =====================================================================================================================
// DSP-MPO-FLIP mpo source 1：两台扩展时源 1 的每帧翻页——喂转储与 .2221 冷开机两次的板上原值
// =====================================================================================================================
// 两次的共同点：目标位图 {0x2, 0x1}（源 0 → 目标 1、源 1 → 目标 0），系统把源 1 的每帧翻页交给第 3 版。
// 转储那次：第 3 版参数是平面数 1、图层 0、开着、上下文 1，段 2 地址 0xdf409000。
// .2221 冷开机那次：源 1 先 0xdf409000、后 0xdec20000。
// 退役前块：基址 0xdec20000、128 MiB；源 1 的模式是 1920×1080、行距 7680。
void
TestMpoSource1 (void)
{
  static const uint32_t kMask[2]  = { 0x2u, 0x1u };     // 源 0 → 目标 1、源 1 → 目标 0
  uint32_t              Got;

  Section("DSP-MPO-FLIP mpo source 1");

  // 源 1 的每帧翻页：两版的核对都通过（拒在这里就是源 1 的翻页队列卡住）
  Check(RkgDispCalcMpoCheck(1u, 1u, 0u, 1u) == RKG_DISP_MPO_OK &&
        RkgDispCalcMpo3Check(1u, 1u, 0u, 0u, 1u, 1u, 0u) == RKG_DISP_MPO_OK,
        "source 1 with the board's plane parameters: both versions accept (no rejection, no stuck queue)");

  // 写哪个口：源 1 的位图只有目标 0
  Got = RkgDispCalcFlipTargets(kMask[1]);
  Check(Got == RKG_DISP_PORT_BIT(RKG_DISP_PORT0), "target mask 0x1 for source 1 writes port 0 (got 0x%x)", Got);
  Got = RkgDispCalcFlipTargets(kMask[0]);
  Check(Got == RKG_DISP_PORT_BIT(RKG_DISP_PORT1), "target mask 0x2 for source 0 still writes port 1 (got 0x%x)", Got);

  // 源 1 关平面：不判成源错，也不写寄存器
  Check(RkgDispCalcMpo3Check(1u, 0u, 0u, 0u, 0u, 0u, 1u) == RKG_DISP_MPO_OFF,
        "source 1 plane count 0: off, not a source error");
}

// =====================================================================================================================
// DSP-MPO-VSYNC mpo flip done：多平面探查档的翻页完成上报与探查档的自退出——喂探查档两次开机的日志与完整转储里的原值
// =====================================================================================================================
// 开发板实测（Mpo = 2）：dwm 的呈现 flags 0x100c（Flip | FlipWithNoWait | FlipWithMultiPlaneOverlay），
//   Mpo = 0 的开机是 0xc；第一次开机 31.1 s 第一次呈现，33.4 s 第一次超时恢复。
//   模式切换的扫描地址 0xd6c20000。
// 转储（第二次开机 2:19，0x116）：源 0 的翻页队列头一项处于等完成，带多平面标志，图层 0 的 PresentId 10、段 2 地址
//   0xd7409000；驱动的 Src[0] 是 ScanPa 0xd7409000、PendingPa 0，第 3 版计数 10、拒绝 0；适配器报了多平面叠加。
// 系统的比对：翻页项带多平面标志时只认 CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 里图层 0 的 PresentId；见到 CRTC_VSYNC
//   直接判不匹配 [反汇编: dxgmms2 VidSchiIsExpectedVSyncCookie]。
void
TestMpoFlipDone (void)
{
  static const uint64_t kMpoPa    = 0xd7409000ull;   // 转储：第 3 版交来的图层 0 地址
  static const uint64_t kModePa   = 0xd6c20000ull;   // 板上：模式切换写的地址
  static const uint64_t kMpoId    = 10ull;           // 转储：翻页项要的 PresentId
  uint64_t              PendPa;
  uint64_t              PendId;
  uint64_t              ScanId;
  uint32_t              Kind;

  Section("DSP-MPO-VSYNC mpo flip done");

  // 呈现分类：探查档的 0x100c 与缺省的 0xc 都是翻页类，驱动对两者回同一个结果（不写 DMA）
  Check(RkgDispCalcPresentClass(0x100cu) == RKG_DISP_PRESENT_FLIP && RkgDispCalcPresentClass(0xcu) == RKG_DISP_PRESENT_FLIP,
        "present flags 0x100c (probe) and 0xc (Mpo 0) are both flips");

  // 转储那一刻：适配器报了多平面叠加，现在扫的是第 3 版的图层 0（编号 10），没有等确认的翻页 → 按编号报
  Kind = RkgDispCalcVsyncKind(1u, kMpoId, 0u, 0u);
  Check(Kind == RKG_DISP_VSYNC_MPO2, "dump state (caps on, scan id 10, nothing pending): CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 "
        "(got %u; CRTC_VSYNC here is what kept the flip pending)", Kind);

  // 开关 0：适配器不报多平面叠加，系统不发带多平面标志的翻页。第 3 版照样会被调（两台扩展的每帧翻页），编号非 0
  // 也按地址报，与改动前逐位相同
  Check(RkgDispCalcVsyncKind(0u, 0u, 0u, 0u) == RKG_DISP_VSYNC_CRTC, "Mpo 0, no id: CRTC_VSYNC");
  Check(RkgDispCalcVsyncKind(0u, kMpoId, 0u, 0u) == RKG_DISP_VSYNC_CRTC, "Mpo 0, a version-3 flip with id 10: still CRTC_VSYNC");
  Check(RkgDispCalcVsyncKind(0u, kMpoId, kMpoPa, kMpoId + 1u) == RKG_DISP_VSYNC_CRTC,
        "Mpo 0 with a version-3 flip pending: still CRTC_VSYNC");

  // 探查档里的普通翻页与模式切换：编号是 0，按地址报
  Check(RkgDispCalcVsyncKind(1u, 0u, 0u, 0u) == RKG_DISP_VSYNC_CRTC, "caps on, scan from a mode switch (id 0): CRTC_VSYNC");
  // 现在扫第 3 版的一帧，但等确认的是一次普通翻页：只有地址能完成它，按地址报
  Check(RkgDispCalcVsyncKind(1u, kMpoId, kModePa, 0u) == RKG_DISP_VSYNC_CRTC,
        "caps on, scan id 10 but a normal flip is pending: CRTC_VSYNC");
  // 下一张第 3 版翻页在等确认：仍报现在扫的这一帧的编号（新编号要等 ISR 确认了地址才报）
  Check(RkgDispCalcVsyncKind(1u, kMpoId, kMpoPa, kMpoId + 1u) == RKG_DISP_VSYNC_MPO2,
        "caps on, scan id 10, id 11 pending: CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 with the scanned id");
  // 现在扫模式切换的一帧，第 3 版翻页在等确认：按地址报（编号 0 的帧不能按编号报）
  Check(RkgDispCalcVsyncKind(1u, 0u, kMpoPa, kMpoId) == RKG_DISP_VSYNC_CRTC,
        "caps on, scan from a mode switch, id 10 pending: CRTC_VSYNC until the ISR confirms");
  // 编号的两端与能力位的非 1 取值
  Check(RkgDispCalcVsyncKind(1u, 1u, 0u, 0u) == RKG_DISP_VSYNC_MPO2, "id 1: by id");
  Check(RkgDispCalcVsyncKind(1u, 0xFFFFFFFFFFFFFFFFull, 0u, 0u) == RKG_DISP_VSYNC_MPO2, "id UINT64_MAX: by id");
  Check(RkgDispCalcVsyncKind(0xFFFFFFFFu, kMpoId, 0u, 0u) == RKG_DISP_VSYNC_MPO2, "caps flag 0xFFFFFFFF counts as on");

  // 照驱动的顺序走一遍转储那次开机的第一帧：模式切换 → 第 3 版翻页交来 → ISR 确认地址 → DPC 报。
  // 驱动的三处写法（dispout_flip.c 写 Pending、dispout_irq.c 搬到 Scan）在这里按同样的顺序模拟。
  ScanId = 0u;                                       // 模式切换写 ScanPa = 0xd6c20000、编号 0
  PendPa = 0u;
  PendId = 0u;
  Check(RkgDispCalcVsyncKind(1u, ScanId, PendPa, PendId) == RKG_DISP_VSYNC_CRTC, "walk 1: after the mode switch, by address");
  PendId = kMpoId;                                   // 第 3 版翻页：编号先写，地址后写
  PendPa = kMpoPa;
  Check(RkgDispCalcVsyncKind(1u, ScanId, PendPa, PendId) == RKG_DISP_VSYNC_CRTC,
        "walk 2: flip id 10 issued, not latched yet: no report completes it");
  ScanId = PendId;                                   // ISR 读回 MST = 0xd7409000：编号跟地址一起生效
  PendPa = 0u;
  Kind = RkgDispCalcVsyncKind(1u, ScanId, PendPa, PendId);
  Check(Kind == RKG_DISP_VSYNC_MPO2 && ScanId == kMpoId,
        "walk 3: latched: report by id %llu, the id the dump's flip entry waits for", (unsigned long long)ScanId);

  // 硬件翻转队列：声明之后、本源至少一层有日志缓冲、现在扫的这一帧带编号时报类型 18（完成改按各层的日志下标
  // 比对）。编号 53 与 1、2、3 是开发板实测的 PresentId；两个新输入取 0 时结果与 RkgDispCalcVsyncKind
  // 逐格相同，对照用例因此不改期望、也不用改调用。
  Check(RkgDispCalcVsyncKindEx(1u, 53u, 0u, 0u, 1u, 1u) == RKG_DISP_VSYNC_MPO3,
        "hardware flip queue declared, a log buffer on the source, scanned id 53: "
        "CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3");
  Check(RkgDispCalcVsyncKindEx(1u, 53u, 0u, 0u, 1u, 0u) == RKG_DISP_VSYNC_MPO2,
        "hardware flip queue declared but no log buffer yet: CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 (no log to point at)");
  Check(RkgDispCalcVsyncKindEx(1u, 0u, 0u, 0u, 1u, 1u) == RKG_DISP_VSYNC_CRTC,
        "declared with a log buffer but layer 0 id 0 (a mode switch): CRTC_VSYNC by address");
  Check(RkgDispCalcVsyncKindEx(1u, 53u, kMpoPa, 54u, 1u, 1u) == RKG_DISP_VSYNC_MPO3,
        "declared, the next plane flip waits for its own confirmation: still type 18");
  Check(RkgDispCalcVsyncKindEx(1u, 53u, 0u, 0u, 0u, 1u) == RKG_DISP_VSYNC_MPO2 &&
            RkgDispCalcVsyncKindEx(1u, 53u, 0u, 0u, 1u, 0u) == RKG_DISP_VSYNC_MPO2,
        "type 18 needs both inputs: no declaration or no log buffer falls back to type 10");

  // 探查档的自退出：开关 2、本次加载有过超时恢复、还没退过 → 退
  Check(RkgDispCalcMpoProbeExit(2u, 0u, 0u) == 0u, "Mpo 2 before the first timeout recovery (31.1 s): stay");
  Check(RkgDispCalcMpoProbeExit(2u, 1u, 0u) == 1u, "Mpo 2 after the first timeout recovery (33.4 s): exit");
  Check(RkgDispCalcMpoProbeExit(2u, 10u, 0u) == 1u, "Mpo 2 with 10 recoveries (the dump) and not exited yet: exit");
  Check(RkgDispCalcMpoProbeExit(2u, 10u, 1u) == 0u, "already exited in this load: do not write again");
  Check(RkgDispCalcMpoProbeExit(0u, 1u, 0u) == 0u, "Mpo 0: nothing to exit");
  Check(RkgDispCalcMpoProbeExit(1u, 1u, 0u) == 0u, "Mpo 1 (the regular mode): left as the maintainer set it");
  Check(RkgDispCalcMpoProbeExit(3u, 1u, 0u) == 0u, "Mpo 3 (treated as 1): left as set");
  Check(RkgDispCalcMpoProbeExit(0xFFFFFFFFu, 1u, 0u) == 0u, "Mpo 0xFFFFFFFF: left as set");
  Check(RkgDispCalcMpoProbeExit(2u, 0xFFFFFFFFu, 0u) == 1u, "Mpo 2 with a wrapped recovery count: exit");
}

// =====================================================================================================================
// DSP-SCAN-FLIP flip per port：翻页就绪选口、逐口确认与关着的目标
// =====================================================================================================================
// 复制时一个源接两个目标，两个口各写自己的扫描地址：需要确认的口都在这一笔之后 CFG_DONE 自清（锁存到它的写组
// 序号），翻页才算整笔生效。
void
TestFlipPerPort (void)
{
  uint32_t Mask;
  uint32_t Ready;
  uint32_t Bad;

  Section("DSP-SCAN-FLIP flip per port");

  // ---- 要写的口：位图 0～3 × 就绪位图 0～3 全组合 ----
  // 就绪位图全 1 时结果就是位图本身（源接几个目标就写几个口，复制也写目标 1）。
  Bad = 0;
  for (Mask = 0; Mask <= 3u; Mask++) {
    if (RkgDispCalcFlipWriteTargets(Mask, 3u) != RkgDispCalcFlipTargets(Mask)) {
      Bad++;
    }
  }
  Check(Bad == 0, "ready 0x3: every bitmap is written as it is (bad %u)", Bad);
  // 其余就绪位图：结果是位图与就绪位图的交集（就绪的口才写）。
  Bad = 0;
  for (Mask = 0; Mask <= 3u; Mask++) {
    for (Ready = 0; Ready <= 3u; Ready++) {
      if (RkgDispCalcFlipWriteTargets(Mask, Ready) != (RkgDispCalcFlipTargets(Mask) & Ready)) {
        Bad++;
      }
    }
  }
  Check(Bad == 0, "every ready bitmap: the result is the bitmap AND ready (bad %u)", Bad);

  // 拒绝的边界由调用方判：位图非 0 而要写的口为 0 才拒，至少一个就绪就只写就绪的口。
  Check(RkgDispCalcFlipWriteTargets(0x2u, 0x0u) == 0x0u,
        "port 1 not lit: nothing to write (the caller rejects with the same reason string)");
  Check(RkgDispCalcFlipWriteTargets(0x3u, 0x1u) == 0x1u,
        "clone bitmap, only port 0 ready: write port 0 only (the unplugged-target window)");
  Check(RkgDispCalcFlipWriteTargets(0x3u, 0x2u) == 0x2u,
        "port 0 not taken over, port 1 lit: write port 1 only (old code rejected the whole flip)");
  Check(RkgDispCalcFlipWriteTargets(0x1u, 0x2u) == 0x0u,
        "mask 0x1 and port 0 not ready: nothing to write");
  Check(RkgDispCalcFlipTargets(0x3u) == 0x3u && RkgDispCalcFlipTargets(0xFFFFFFFFu) == 0x7u &&
        RkgDispCalcFlipTargets(0u) == 0u,
        "the bitmap keeps both targets for a clone source, bit2 for target 2, and drops other bits");
  // 源 2（DP）：目标位图只有 bit2，写成之后由 VP0 的帧起点确认；就绪位图里没有它时不写
  Check(RkgDispCalcFlipTargets(RKG_DISP_TGT_BIT_DP) == RKG_DISP_TGT_BIT_DP &&
        RkgDispCalcFlipWriteTargets(RKG_DISP_TGT_BIT_DP, 0x7u) == RKG_DISP_TGT_BIT_DP &&
        RkgDispCalcFlipWriteTargets(RKG_DISP_TGT_BIT_DP, 0x3u) == 0u,
        "source 2: target 2 alone is written, and not written while target 2 is not ready");
  Check((RkgDispCalcFlipWriteTargets(0x3u, 0x3u) & ~RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) ==
          RKG_DISP_PORT_BIT(RKG_DISP_PORT1),
        "clone with port 0 powered off: the flip writes port 1 only (the caller drops the off port)");

  // ---- 逐口确认：需要确认的口都锁存到了这一笔的写组序号才算整笔生效 ----
  // 序号：上一笔已发布为 41，这一笔打标 42。锁存序号是口在帧起点 CFG_DONE 本口位已自清时读到的发布序号。
  Check(RkgDispCalcFlipConfirmed(0x3u, 42, 42, 42, 42) == 1u,
        "clone, both ports latched the commit: confirmed");
  Check(RkgDispCalcFlipConfirmed(0x3u, 42, 42, 42, 41) == 0u,
        "clone, port 1 still at the previous commit (its CFG_DONE not cleared after this one): not confirmed");
  Check(RkgDispCalcFlipConfirmed(0x3u, 42, 42, 0, 42) == 0u,
        "clone, port 0 never latched (it still scans the firmware framebuffer): not confirmed");
  Check(RkgDispCalcFlipConfirmed(0x1u, 42, 42, 42, 0) == 1u,
        "extension (only port 0 needed): its own latch confirms");
  Check(RkgDispCalcFlipConfirmed(0x1u, 42, 42, 43, 7) == 1u,
        "extension: a later publish latched counts too, the other port's stale latch does not matter");
  Check(RkgDispCalcFlipConfirmed(0x2u, 42, 42, 0, 42) == 1u,
        "source 1 on target 1 only (port 1 needed): its own latch confirms, port 0's does not matter");
  Check(RkgDispCalcFlipConfirmed(0x2u, 42, 42, 42, 41) == 0u,
        "target 1 not latched yet: not confirmed");
  // 同一缓冲连续两次呈现：按地址比时读回地址已等于新一笔，会提前确认；按序号比，锁存序号还是上一笔，不确认。
  Check(RkgDispCalcFlipConfirmed(0x1u, 42, 42, 41, 0) == 0u,
        "the same buffer presented again before its commit latches: not confirmed early");
  // 需要确认的口都关着（显示器关停、口没有就绪）：没有帧起点可确认，写组已发布就整笔生效，还没发布时不生效。
  Check(RkgDispCalcFlipConfirmed(0x0u, 42, 42, 0, 0) == 1u,
        "no confirming port (the port is powered off), the commit is published: confirmed at the next interrupt");
  Check(RkgDispCalcFlipConfirmed(0x0u, 42, 41, 42, 42) == 0u,
        "no confirming port, the commit is written but not published yet: not confirmed");
  Check(RkgDispCalcFlipConfirmed(0x3u, 0, 42, 42, 42) == 0u, "no pending commit (tag 0): nothing to confirm");
  Check(RkgDispCalcFlipConfirmed(0x4u, 42, 41, 42, 42) == 0u,
        "no known port in the needed mask and not published: not confirmed");
  // 序号回绕：打标 0x7FFFFFFF + 1 之后发布序号回到负数，有符号差仍对
  Check(RkgDispCalcFlipConfirmed(0x1u, (int32_t)0x80000000u, (int32_t)0x80000000u, (int32_t)0x80000000u, 0) == 1u &&
            RkgDispCalcFlipConfirmed(0x1u, (int32_t)0x80000000u, (int32_t)0x80000000u, 0x7FFFFFFF, 0) == 0u,
        "sequence wrap: latched 0x80000000 confirms tag 0x80000000, 0x7fffffff does not");

  // ---- 关着的目标：关停（PortPowerOff）与口没有就绪（拔线到系统重新提交之间、点亮失败）两种 ----
  // 开发板的扩展拓扑：源 0 → 目标 1、源 1 → 目标 0，两个口都点亮。
  Check(RkgDispCalcVsyncOffTargets(0u, 0x2u, 0x1u, 0x3u) == 0u,
        "board extend (0->1, 1->0), both lit: nothing off");
  // 复制（两个口各自点亮）：两个口都就绪时没有关着的目标。
  Check(RkgDispCalcVsyncOffTargets(0u, 0x3u, 0u, 0x3u) == 0u,
        "clone with both ports lit: nothing off");
  // 复制时端口 1 未就绪：目标 1 关着，由另一个口代报。
  Check(RkgDispCalcVsyncOffTargets(0u, 0x3u, 0u, 0x1u) == 0x2u,
        "clone bitmap, port 1 not lit: target 1 is off");
  // 复制时端口 0 未就绪：目标 0 关着，由第二个口代报。
  Check(RkgDispCalcVsyncOffTargets(0u, 0x3u, 0u, 0x2u) == 0x1u,
        "clone bitmap, port 0 not taken over: target 0 is off");
  // 显示器关停：无论点亮与否都算关着。
  Check(RkgDispCalcVsyncOffTargets(0x2u, 0x1u, 0x2u, 0x3u) == 0x2u,
        "port 1 powered off: target 1 is off even while lit");
  Check(RkgDispCalcVsyncOffTargets(0x1u, 0x3u, 0u, 0x3u) == 0x1u,
        "port 0 powered off: target 0 is off");
  Check(RkgDispCalcVsyncOffTargets(0u, 0x3u, 0u, 0x0u) == 0x3u,
        "clone bitmap, neither port ready: both targets off (each reported by the other port)");
  Check(RkgDispCalcVsyncOffTargets(0u, 0u, 0u, 0x0u) == 0u, "empty topology: nothing off");
  Check(RkgDispCalcVsyncOffTargets(0x3u, 0u, 0u, 0x0u) == 0x3u, "both ports powered off: both off");
  // 目标 2 没有 HDMI 口那种关停位：它在拓扑里而就绪位图没有 bit2（DpAppliedValid 0，子设备 D3 或点亮失败）时
  // 进代报集合；VP0 出帧（bit2 就绪）或目标 2 不在拓扑里时不进。
  Check(RkgDispCalcVsyncOffTargets(0u, RKG_DISP_TGT_BIT_DP, 0u, 0x7u) == 0u,
        "target 2 in topology and vp0 lit: nothing off");
  Check(RkgDispCalcVsyncOffTargets(0u, RKG_DISP_TGT_BIT_DP, 0u, 0x3u) == RKG_DISP_TGT_BIT_DP,
        "target 2 in topology but dp applied valid is 0: target 2 is off");
  Check(RkgDispCalcVsyncOffTargets(0u, 0x7u, 0u, 0x3u) == RKG_DISP_TGT_BIT_DP,
        "clone plus target 2, only the hdmi ports ready: target 2 is off");
  Check(RkgDispCalcVsyncOffTargets(0u, 0u, 0u, 0x0u) == 0u,
        "target 2 not in topology: not reported off merely because bit2 is not ready");
}

// =====================================================================================================================
// DSP-SCAN-FLIP flip targets：翻页写哪几个口——喂板上重启设备与冷开机两种顺序
// =====================================================================================================================
// 上下文的变化照驱动抄成下面的小函数：提交（dispout_vidpn.c 的 Apply）、关输出（RkgDispPort1Off）、翻页
//（dispout_flip.c 按 RkgDispCalcFlipTargets 定口，第二个口没点亮时拒）。提交的 ptrans 标志不进任何判断。
// 重启设备：新建上下文 →
// 第二个口点亮 → 提交 0->1（#1，ptrans 0，target mask 0x2）→ 翻页（旧代码按复制源判，忽略了这一次）；
// 超时恢复后 #2 同样。冷开机：
// #1 之后同样；关输出、重新点亮后提交 #2（ptrans 1），翻页才走到第二个口。
typedef struct _D28_DISP {
  uint32_t Mask[2];       // Src[].TargetMask
  uint32_t Feed[2];       // Tgt[].Feed
  uint32_t Port1Lit;
} D28_DISP;

// 返回 1 = 提交成功。记录写完两个目标的喂源；翻页写几个口只看源的位图。
static uint32_t
D28Commit (D28_DISP *S, const RKG_DISP_PATH_PAIR *Paths, uint32_t Count)
{
  uint32_t Feed[2];
  uint32_t i;

  if (PathFeeds(Paths, Count, Feed, 2u) == 0u) {
    return 0u;
  }
  S->Mask[0] = S->Mask[1] = 0u;
  for (i = 0; i < Count; i++) {
    S->Mask[Paths[i].Source] |= RKG_DISP_PORT_BIT(Paths[i].Target);
  }
  S->Feed[0] = Feed[0];
  S->Feed[1] = Feed[1];
  return 1u;
}

static void
D28Port1Off (D28_DISP *S)
{
  S->Port1Lit = 0u;
}

// 返回实际写的目标位图；0 = 位图为空（源不在拓扑里），0xFF = 第二个口没点亮被拒。
static uint32_t
D28Flip (const D28_DISP *S, uint32_t Source)
{
  uint32_t Mask = RkgDispCalcFlipTargets(S->Mask[Source]);

  if ((Mask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u && S->Port1Lit == 0u) {
    return 0xFFu;
  }
  return Mask;
}

void
TestFlipTargets (void)
{
  // 清零：ExAllocatePool2 给的原样（开发板实测）；新建：RkgDispCreate 把喂源记成 NONE。
  static const D28_DISP kZeroed  = { { 0u, 0u }, { 0u, 0u }, 0u };
  static const D28_DISP kCreated = { { 0u, 0u }, { RKG_DISP_FEED_NONE, RKG_DISP_FEED_NONE }, 0u };
  static const char    *kName[2] = { "zeroed", "created" };
  RKG_DISP_PATH_PAIR    Only1[1] = { { 0u, 1u } };
  RKG_DISP_PATH_PAIR    P[2];
  D28_DISP              S;
  uint32_t              k;
  uint32_t              n;

  Section("DSP-SCAN-FLIP flip targets");

  // 纯函数本身：源接几个目标就写几个口（复制也写目标 1），就绪的口才写。
  Check(RkgDispCalcFlipTargets(0x2u) == 0x2u,
        "board context: mask 0x2 -> 0x2 (the old check compared the clone source and gave 0)");
  Check(RkgDispCalcFlipTargets(0x3u) == 0x3u,
        "clone source 0: mask 0x3 -> 0x3, both ports written (no mux, each port has its own scan address)");
  Check(RkgDispCalcFlipTargets(0x1u) == 0x1u, "single first port: 0x1 kept");
  Check(RkgDispCalcFlipTargets(0u) == 0u, "source not in the topology: 0");
  Check(RkgDispCalcFlipTargets(0xFFFFFFF8u) == 0u && RkgDispCalcFlipTargets(0xFFu) == 0x7u,
        "only bit0, bit1 and bit2 (target 2) count");
  Check(RkgDispCalcFlipTargets(0x4u) == 0x4u &&
        RkgDispCalcFlipWriteTargets(0x4u, 0x4u) == 0x4u && RkgDispCalcFlipWriteTargets(0x4u, 0x3u) == 0u,
        "source 2: target 2 is written when lit and nothing is written while it is not");
  Check(RkgDispCalcFlipWriteTargets(0x3u, 0x3u) == 0x3u && RkgDispCalcFlipWriteTargets(0x2u, 0x3u) == 0x2u,
        "clone bitmap, both ports ready: both written; a single-path bitmap stays one port");
  Check(RkgDispCalcFlipWriteTargets(0x3u, 0x1u) == 0x1u && RkgDispCalcFlipWriteTargets(0x3u, 0x2u) == 0x2u,
        "clone bitmap, one port ready: only that port is written");
  Check(RkgDispCalcFlipWriteTargets(0x3u, 0x0u) == 0x0u,
        "clone bitmap, no port ready: nothing written (the caller rejects)");

  // 清零的上下文：位图还没记上，第一次提交之前的翻页什么都不写。
  S = kZeroed;
  S.Port1Lit = 1u;
  Check(D28Flip(&S, 0u) == 0u && D28Flip(&S, 1u) == 0u,
        "zeroed context: no target mask recorded yet, a flip before the first commit writes nothing");

  for (k = 0; k < 2u; k++) {
    // 重启设备：新建上下文 → 第二个口点亮 → 提交 0->1（ptrans 0）→ 翻页；之后两次超时恢复各重提交一次
    S = (k == 0u) ? kZeroed : kCreated;
    S.Port1Lit = 1u;
    Check(D28Commit(&S, Only1, 1u) == 1u && S.Mask[0] == 0x2u && S.Feed[1] == 0u,
          "%s restart #1: commit 0->1 records mask 0x2, target 1 fed by source 0", kName[k]);
    Check(D28Flip(&S, 0u) == 0x2u, "%s restart #1: first flip writes port 1 (got 0x%x)", kName[k], D28Flip(&S, 0u));
    for (n = 2u; n <= 3u; n++) {
      Check(D28Commit(&S, Only1, 1u) == 1u && D28Flip(&S, 0u) == 0x2u,
            "%s restart #%u after timeout recovery: flip writes port 1", kName[k], n);
    }

    // 冷开机：点亮 → 提交（ptrans 0）→ 翻页 → 关输出 → 重新点亮 → 提交（ptrans 1）→ 翻页
    S = (k == 0u) ? kZeroed : kCreated;
    S.Port1Lit = 1u;
    (void)D28Commit(&S, Only1, 1u);
    Check(D28Flip(&S, 0u) == 0x2u, "%s cold boot #1: first flip writes port 1 (old code gave 0)", kName[k]);
    D28Port1Off(&S);
    Check(D28Flip(&S, 0u) == 0xFFu, "%s cold boot 25.088: port 1 off -> flip rejected (not lit)", kName[k]);
    S.Port1Lit = 1u;
    (void)D28Commit(&S, Only1, 1u);
    Check(D28Flip(&S, 0u) == 0x2u, "%s cold boot #2 (ptrans 1): flip writes port 1, same as #1", kName[k]);
  }

  // 复制与扩展：从新建的上下文起，依次换拓扑
  S = kCreated;
  S.Port1Lit = 1u;
  P[0].Source = 0u;
  P[0].Target = 0u;
  P[1].Source = 0u;
  P[1].Target = 1u;
  (void)D28Commit(&S, P, 2u);
  Check(D28Flip(&S, 0u) == 0x3u && D28Flip(&S, 1u) == 0u,
        "clone 0->0 + 0->1: source 0 writes both ports, source 1 ignored");
  S.Port1Lit = 0u;
  Check(D28Flip(&S, 0u) == 0xFFu,
        "clone with port 1 not lit: the flip is rejected instead of writing a port without timing");
  S.Port1Lit = 1u;
  (void)D28Commit(&S, Only1, 1u);
  Check(D28Flip(&S, 0u) == 0x2u, "clone -> only 0->1: source 0 writes port 1");
  P[0].Source = 0u;
  P[0].Target = 0u;
  (void)D28Commit(&S, P, 1u);
  Check(D28Flip(&S, 0u) == 0x1u, "clone -> only 0->0: source 0 writes port 0 only");
  P[0].Source = 1u;
  P[1].Source = 1u;
  (void)D28Commit(&S, P, 2u);
  Check(D28Flip(&S, 1u) == 0x3u && D28Flip(&S, 0u) == 0u,
        "clone 1->0 + 1->1: source 1 writes both ports, source 0 ignored");
  P[0].Source = 0u;
  P[1].Source = 1u;
  (void)D28Commit(&S, P, 2u);
  Check(D28Flip(&S, 0u) == 0x1u && D28Flip(&S, 1u) == 0x2u, "extend 0->0 + 1->1: 0x1 / 0x2");
  P[0].Source = 1u;
  P[1].Source = 0u;
  (void)D28Commit(&S, P, 2u);
  Check(D28Flip(&S, 0u) == 0x2u && D28Flip(&S, 1u) == 0x1u, "extend 1->0 + 0->1 (board candidate): 0x2 / 0x1");
}

// =====================================================================================================================
// DSP-MPO-AFBC desk cluster：每口当前桌面窗口与第二个口的绑定计划
// =====================================================================================================================
// 真实输入：状态 A 0x76543210 / 0xa5a47738 与状态 B 0x75643120 / 0xE4E47531，出处同 D17 与 M1。
// 端口表的 MST 偏移 0x1C14 / 0x1814；CLUSTER1 块 0x1200、MST 在块内 +0x10（与
//   dispout_mpo.h 的 RKG_DISP_MPO_CL_YRGB_MST_OFF 同值，hosttest_mpo 的 M10 交叉核对）。
void
TestDeskCluster (void)
{
  RKG_DISP_LAYER_BIND Bind;
  RKG_DISP_LAYER_PLAN Plan;
  RKG_DISP_MIXER      Mix;

  Section("DSP-MPO-AFBC desk cluster");

  // ---- 记录 → MST 偏移：开关 0 的记录（Esmart 桌面）与端口表逐项同值；Cluster 记录按块基址 + 0x10 ----
  Check(RkgDispCalcDeskMstOff(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2) == 0x1C14u &&
            RkgDispCalcDeskMstOff(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0) == 0x1814u &&
            RkgDispCalcDeskMstOff(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2) == RkgDispPortHw[RKG_DISP_PORT0].MstOff &&
            RkgDispCalcDeskMstOff(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0) == RkgDispPortHw[RKG_DISP_PORT1].MstOff,
        "the esmart desktop records give the port table offsets 0x1c14 / 0x1814: with the switch 0 the flip write point "
        "and the irq readback stay on the same registers as before");
  Check(RkgDispCalcDeskMstOff(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1) == 0x1210u &&
            RkgDispCalcDeskMstOff(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2) == 0x1410u,
        "cluster desktop records: cluster1 mst 0x1210, cluster2 mst 0x1410 (block base + 0x10)");
  Check(RkgDispCalcDeskMstOff(RKG_DISP_PORT1, 0u) == 0x1814u &&
            RkgDispCalcDeskMstOff(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART1) == 0x1814u &&
            RkgDispCalcDeskMstOff(RKG_DISP_PORT_COUNT, RKG_DISP_WIN_ESMART0) == 0u,
        "record 0 or a non-desktop window: fall back to the port table; a bad port gives 0");

  // ---- 绑定窗口的选择：请求 = 本口缺省桌面、记录 = Cluster 时换绑；其余请求原样返回 ----
  Check(RkgDispCalcBindWindow(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, RKG_DISP_WIN_ESMART0) == RKG_DISP_WIN_ESMART0 &&
            RkgDispCalcBindWindow(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, RKG_DISP_WIN_CLUSTER1) ==
                RKG_DISP_WIN_CLUSTER1,
        "port 1 bind: the caller still names esmart0, the record picks cluster1 when bit1 is set");
  Check(RkgDispCalcBindWindow(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART1, RKG_DISP_WIN_CLUSTER1) == RKG_DISP_WIN_ESMART1 &&
            RkgDispCalcBindWindow(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, RKG_DISP_WIN_CLUSTER2) ==
                RKG_DISP_WIN_ESMART0,
        "other windows or a cross-port cluster record: returned unchanged");
  Check(RkgDispCalcBindWindow(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_CLUSTER2) == RKG_DISP_WIN_CLUSTER2 &&
            RkgDispCalcBindWindow(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART3, RKG_DISP_WIN_CLUSTER2) == RKG_DISP_WIN_ESMART3,
        "port 0: the same rule for the takeover-time swap (cluster2); the cursor window is untouched");

  // ---- 绑定计划，状态 A（板上 Windows 会话的层序与归属）：CLUSTER1 已在槽 1、已归 VP1，幂等通过 ----
  memset(&Bind, 0, sizeof(Bind));
  Bind.PortSel = 0xa5a47738u;
  Bind.LayerSel = 0x76543210u;
  Bind.Port = RKG_DISP_PORT1;
  Bind.Window = RKG_DISP_WIN_CLUSTER1;
  Bind.HDisplay = 1920u;
  Bind.HSyncLen = 44u;
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_OK, "state A, cluster1 -> port 1: accepted");
  Check(Plan.WinOffset == 0x1200u && Plan.LayerSelId == 1u && Plan.Vp == RKG_DISP_VP1,
        "state A, cluster1 -> port 1: window at 0x1200, layer id 1, vp1");
  Check(Plan.PortMux == 3u && Plan.FirstSlot == 0u && Plan.LastSlot == 3u && Plan.Slot == 1u && Plan.NewMux == 3u,
        "state A, cluster1 -> port 1: slot 1 (already in vp1's slots 0..3), port mux 3 unchanged");
  Check(Plan.OwnerShift == 18u && Plan.OwnerValue == 1u && Plan.NewLayerSel == 0x76543210u &&
            Plan.NewPortSel == 0xa5a47738u,
        "state A, cluster1 -> port 1: owner [19:18] = 1 already, both shared registers keep their values");
  Check(Plan.BgOvlDly == 8u && Plan.BgDly == 46u,
        "state A, cluster1 -> port 1: bg_ovl_dly 8 and bg_dly 46 equal the esmart0 plan (mux unchanged)");

  // 桌面的混合器：槽 1 → 混合器 0（0x650）。四笔写 0（不透明覆盖空着的槽 0）由写表函数取
  // "不透明"那一档，偏移与值的核对在 hosttest_mpo 的 M1（那支链 dispout_mpo_calc.c，本支不链）
  Check(RkgDispCalcMixer(Plan.NewPortSel, Plan.NewLayerSel, Plan.Vp, 1u, &Mix) == RKG_DISP_MIXER_OK &&
            Mix.Mixer == 0u && Mix.AlphaOff == 0x650u,
        "state A, cluster1 -> port 1: the desktop mixer is mixer 0 at 0x650 (slot 1, vp1 starts at slot 0)");

  // ---- 绑定计划，状态 B（Armbian 会话的层序与归属）：CLUSTER1 在槽 2、已归 VP1，幂等通过 ----
  Bind.PortSel = 0xE4E47531u;
  Bind.LayerSel = 0x75643120u;
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_OK, "state B, cluster1 -> port 1: accepted");
  Check(Plan.Slot == 2u && Plan.NewMux == 3u,
        "state B, cluster1 -> port 1: cluster1 sits at slot 2 in vp1's slots 2..3, port mux 3 unchanged");
  Check(Plan.NewLayerSel == 0x75643120u && Plan.NewPortSel == 0xE4E47531u,
        "state B, cluster1 -> port 1: both shared registers keep their values (owner [19:18] = 1 already)");
  // 状态 B 下 CLUSTER1 是 VP1 的首槽（VP0 占槽 0～1）：zpos 0 不经混合器，桌面的四笔混合器写一笔都没有
  Check(RkgDispCalcMixer(Plan.NewPortSel, Plan.NewLayerSel, Plan.Vp, 1u, &Mix) == RKG_DISP_MIXER_REJ_BOTTOM,
        "state B, cluster1 -> port 1: the desktop is the bottom layer of vp1 (slot 2, vp0 holds slots 0..1), "
        "no mixer to write");

  // ---- 开关 0（记录是 ESMART0）时与起点逐笔相同：计划值等于 D17 的那组，混合器一步都不写 ----
  Bind.PortSel = 0xa5a47738u;
  Bind.LayerSel = 0x76543210u;
  Bind.Window = RKG_DISP_WIN_ESMART0;
  Check(RkgDispCalcLayerPlan(&Bind, &Plan) == RKG_DISP_LAYER_OK && Plan.WinOffset == 0x1800u && Plan.Slot == 2u &&
            Plan.NewMux == 3u && Plan.NewLayerSel == 0x76543210u && Plan.NewPortSel == 0xa5a47738u &&
            Plan.BgDly == 46u,
        "switch 0 (record esmart0): the esmart0 plan keeps every value of the starting point (D17)");
  Check(RkgDispCalcMixer(Plan.NewPortSel, Plan.NewLayerSel, Plan.Vp, 2u, &Mix) == RKG_DISP_MIXER_OK &&
            Mix.Mixer == 1u && Mix.AlphaOff == 0x660u,
        "switch 0: esmart0's desktop mixer offset is only computed for the log, the driver writes no mixer (0 writes)");
}

// D139 source visibility：源不可见时翻页与绑定照写整张窗口表、只把使能位写 0（RkgDispCalcWinTableHide）
// =====================================================================================================================
// 系统把源置为不可见时这个源的全部硬件平面要关 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
// multiplane-overlay-vidpn-presentation.md:20]。驱动在这期间照写窗口表与地址（下一次可见时只差使能位），所以整张表里
// 写使能位的笔必须是 0、别的笔与位不变。真实输入：1080p 桌面几何 1920×1080 行距 7680；
// ESMART2 是第一个口的缺省桌面窗口。
// Cluster 表按 WIN_CTRL0 与 CLUSTER_CTRL 两个使能寄存器手排（Cluster 写表在 dispout_mpo_calc.c，本构建不链它）。
void
TestSourceVisibility (void)
{
  RKG_DISP_WIN_GEOM  Geom;
  RKG_DISP_WIN_WRITE W[12];
  RKG_DISP_WIN_WRITE Keep[12];
  RKG_DISP_WIN_WRITE En[2];
  RKG_DISP_WIN_WRITE Cl[4];
  uint32_t           N;
  uint32_t           I;
  uint32_t           Same = 1u;
  uint32_t           EnOff;

  Section("D139 source visibility");
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Geom);
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom, W, 12u);
  memcpy(Keep, W, sizeof(W));
  (void)RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_ESMART2, 1u, En, 2u);
  EnOff = En[0].Off;
  Check(N == RKG_DISP_LAYER_WRITES && RkgDispCalcWinTableHide(W, N, RKG_DISP_WIN_ESMART2) == 1u,
        "esmart2 1080p table: exactly one write carries the window enable (region0_ctrl)");
  for (I = 0; I < N; I++) {
    if (W[I].Off == EnOff) {
      Same &= ((W[I].Val & RKG_DISP_LAYER_WIN_EN) == 0u && (W[I].Val | RKG_DISP_LAYER_WIN_EN) ==
               (Keep[I].Val | RKG_DISP_LAYER_WIN_EN) && W[I].Mask == Keep[I].Mask) ? 1u : 0u;
    } else {
      Same &= (memcmp(&W[I], &Keep[I], sizeof(W[I])) == 0) ? 1u : 0u;
    }
  }
  Check(Same == 1u, "hidden esmart2 table: win_en written 0, format, address, geometry and every other write unchanged");
  Check(RkgDispCalcWinTableHide(W, N, RKG_DISP_WIN_ESMART2) == 1u &&
            RkgDispCalcWinTableHide(W, N, RKG_DISP_WIN_ESMART0) == 0u && RkgDispCalcWinTableHide(NULL, N, 2u) == 0u &&
            RkgDispCalcWinTableHide(W, N, 0xFFu) == 0u,
        "a second pass keeps it 0; another window, an empty table or an unknown window changes nothing");

  // Cluster：两处使能（WIN_CTRL0 bit0 与 CLUSTER_CTRL bit0），一笔带别的位时只清使能位。
  (void)RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 1u, En, 2u);
  Cl[0].Off = 0x1410u;                         // YRGB_MST（不是使能寄存器）
  Cl[0].Mask = RKG_DISP_LAYER_ANY;
  Cl[0].Val = 0x10000000u;
  Cl[1].Off = En[0].Off;
  Cl[1].Mask = 0x000000FFu;                     // 格式码与使能位一笔写
  Cl[1].Val = 0x00000031u;
  Cl[2].Off = En[1].Off;
  Cl[2].Mask = En[1].Mask;
  Cl[2].Val = En[1].Val;
  Cl[3].Off = En[1].Off;
  Cl[3].Mask = 0x00000100u;                     // 同一寄存器不含使能位的一笔：不动
  Cl[3].Val = 0x00000100u;
  Check(RkgDispCalcWinTableHide(Cl, 4u, RKG_DISP_WIN_CLUSTER2) == 2u && Cl[0].Val == 0x10000000u &&
            Cl[1].Val == 0x00000030u && Cl[2].Val == 0u && Cl[3].Val == 0x00000100u,
        "cluster2: win_ctrl0 keeps its format bits and loses bit0, cluster_ctrl bit0 -> 0, other writes unchanged");
}
// =====================================================================================================================
// DSP-SCAN-FLIP flip refuse：判断表选哪一支、被拒之后怎样报完成
// =====================================================================================================================
// 驱动里"选哪一支"由纯函数 RkgDispCalcFlipBranch 定（dispout_flip.c 的每个拒绝点只填它那一支不成立的那一项，
// 返回码、Wrote 与记账都取它的结论），"记账写回源记录"由 RkgDispCalcFlipRefuseApply 定。这个组直接喂那个纯函数，
// 逐字段核支号、返回码、Wrote、由谁报、记成已扫的地址与编号；再把结论写到源记录的副本上。
// 写点的笔数接到被拒分支上：按结论里的 Wrote 跑一遍对应的写入计划（假 Mmio 真写），笔数与期望不符就失败——某支的
// Wrote 取错值（例如把"一笔没写"当作"本口地址已写"）时，计划会多写两笔，断言随之失败。
// 输入用开发板实测值：模式 1920×1080、行距 7680（整面 8 294 400 字节）；退役前板上块基址 0xDEC20000（历史读数），
// 下一块缓冲 0xDF409000 = 块基址 + 一块 1080p 的整面；板上那次拒绝：源 1、层 0、present id 1、InputFlags 0x5、
// seg 0、addr 0（开发板实测的两行）。
#define T25_BLOCK_PA   0xDEC20000ull      // 退役前板上块基址（历史读数）
#define T25_BUF_B      0xDF409000ull      // 块基址 + 1920×1080 的整面（板上换地址后的那块）
#define T25_SPAN       8294400ull         // (1080 − 1) × 7680 + 1920 × 4

typedef struct _T25_CASE {
  const char *Name;        // 判断表的那一行
  uint32_t    Branch;      // 期望支号（RKG_DISP_FLIP_BRANCH_*）
  uint32_t    PortReady;   // 第 5 条
  uint32_t    SegIs2;      // 段号是否光圈段（段号 1；退役连续块后保留的判据位）
  uint32_t    SegPresent;  // 光圈段是否可用（未就绪时为 0）
  uint32_t    Width;       // 第 8、9 条用的提交模式（格式 23 = R5G6B5）
  uint32_t    Height;
  uint32_t    Pitch;
  uint32_t    Format;
  uint32_t    ConvertOk;   // 光圈地址核对通过（段号/范围/口径/表项）
  uint32_t    Check;       // 预留位（退役连续块之后恒为 RKG_DISP_FLIP_OK）
  uint32_t    WriteOk;     // 第 12 条：写点通过
  uint32_t    Slow;        // 慢路径超时
  uint32_t    Forced;      // 第 13 条：开关强制拒绝
  uint32_t    Wrote;       // 这一支已经写进硬件的部分（慢路径与写点用）
  uint64_t    Addr;        // 系统给的段地址
  uint64_t    Pa;          // 换算结果
  uint64_t    PresentId;
  uint32_t    Targets;
  uint32_t    Ready;
  uint32_t    WantStatus;  // 回给系统的值
  uint32_t    WantWrote;   // 期望的 Wrote
  uint64_t    WantPa;      // 记成已扫的地址
  uint64_t    WantId;      // 记成已扫的编号
  uint32_t    WantReport;  // RKG_DISP_FLIP_REFUSE_*
  uint32_t    WantForce;
  uint32_t    WantBaseWrites; // 按 Wrote 跑写入计划时的笔数（ADDR/PRIOR 各 2 笔，其余 0）
} T25_CASE;

#define T25_MODE_OK  1920u
#define T25_H_OK     1080u
#define T25_P_OK     7680u
#define T25_FMT_OK   21u

static const T25_CASE kT25[] = {
  // 全部通过：不是拒绝（Branch 0），记账照算（这个分支驱动不会走到，纯函数要答得对）。
  { "all checks pass", RKG_DISP_FLIP_BRANCH_OK, 1, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK, T25_FMT_OK, 1,
    RKG_DISP_FLIP_OK, 1, 0, 0, 0, T25_BUF_B, T25_BUF_B, 1, 0x1u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  // 第 5 条：第一个口没接管（PortReady = 0）。第二个口没点亮时同一支，只是报的路是等点亮。
  { "row 5: port 0 was not taken over", RKG_DISP_FLIP_BRANCH_ROW5, 0, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 1, 0, 0, 0, T25_BUF_B, 0, 1, 0x1u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  { "row 5: port 1 is not lit yet", RKG_DISP_FLIP_BRANCH_ROW5, 0, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 1, 0, 0, 0, T25_BUF_B, 0, 1, 0x2u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_WAIT, 0, 0 },
  // 第 6 条：段号不是光圈段（1）——板上那一次（seg 0、addr 0、present id 1）。地址不可用也要报。
  { "row 6: primary segment is not the aperture segment (1)", RKG_DISP_FLIP_BRANCH_ROW6, 1, 0, 1, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 1, 0, 0, 0, 0, 0, 1, 0x1u, 0x1u, 0, 0,
    0, 1, RKG_DISP_FLIP_REFUSE_NOW, 1, 0 },
  // 第 7 条：光圈段不可用（vop_mmu 未就绪；地址本身是好的）。
  { "row 7: aperture segment unavailable", RKG_DISP_FLIP_BRANCH_ROW7, 1, 1, 0, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 1, 0, 0, 0, T25_BUF_B, 0, 1, 0x1u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  // 第 8 条：提交模式算不出整面（几何为 0）。
  { "row 8: mode has no usable geometry", RKG_DISP_FLIP_BRANCH_ROW8, 1, 1, 1, 0, T25_H_OK, T25_P_OK, T25_FMT_OK, 1,
    RKG_DISP_FLIP_OK, 1, 0, 0, 0, T25_BUF_B, 0, 1, 0x1u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  // 第 9 条：提交模式不能直接扫（格式 23 不是 32 位 RGB）。
  { "row 9: mode cannot be scanned", RKG_DISP_FLIP_BRANCH_ROW9, 1, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK, 23, 1,
    RKG_DISP_FLIP_OK, 1, 0, 0, 0, T25_BUF_B, 0, 1, 0x1u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  // 第 10 条：光圈地址核对未过（段号/范围/口径/表项任一不合格）。记系统给的原值。
  { "row 10: aperture address check failed", RKG_DISP_FLIP_BRANCH_ROW10, 1, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 0, RKG_DISP_FLIP_OK, 1, 0, 0, 0, 0x1000ull, 0, 1, 0x1u, 0x1u, 0, 0,
    0x1000ull, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  // 第 11 条：另一类核对失败（第 10 条是光圈表项核对，两支输入不同；预留位退役后恒 OK）。
  { "row 11: other check failure class", RKG_DISP_FLIP_BRANCH_ROW11, 1, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 1, RKG_DISP_FLIP_REJ_RANGE, 1, 0, 0, 0, 0xDE000000ull, 0xDE000000ull, 1, 0x1u, 0x1u, 0, 0,
    0xDE000000ull, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  // 第 12 条：写点拒绝。地址非页对齐时预核就拒，一笔没写。
  { "row 12: write point, nothing written", RKG_DISP_FLIP_BRANCH_ROW12, 1, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 0, 0, 0, RKG_DISP_FLIP_WROTE_NONE, T25_BUF_B + 0x800ull,
    T25_BUF_B + 0x800ull, 1, 0x1u, 0x1u, 0, RKG_DISP_FLIP_WROTE_NONE, T25_BUF_B + 0x800ull, 1,
    RKG_DISP_FLIP_REFUSE_NOW, 1, 0 },
  // 第 12 条：叠加窗口笔已进影子集、前一个口已写。Wrote 决定写入计划的笔数（这里 2 笔：前一个口）。
  { "row 12: write point, shadow and prior port", RKG_DISP_FLIP_BRANCH_ROW12, 1, 1, 1, T25_MODE_OK, T25_H_OK,
    T25_P_OK, T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 0, 0, 0,
    RKG_DISP_FLIP_WROTE_SHADOW | RKG_DISP_FLIP_WROTE_PRIOR, T25_BUF_B, T25_BUF_B, 1, 0x1u, 0x1u, 0,
    RKG_DISP_FLIP_WROTE_SHADOW | RKG_DISP_FLIP_WROTE_PRIOR, T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 2 },
  // 慢路径超时：本口地址已经写过（Wrote = ADDR，计划写 2 笔）。
  { "slow path: timed out after the address was written", RKG_DISP_FLIP_BRANCH_SLOW, 1, 1, 1, T25_MODE_OK, T25_H_OK,
    T25_P_OK, T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 1, 1, 0, RKG_DISP_FLIP_WROTE_ADDR, T25_BUF_B, T25_BUF_B, 1, 0x1u,
    0x1u, 0, RKG_DISP_FLIP_WROTE_ADDR, T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 2 },
  // 慢路径的写点在参数预核就拒了：一笔没写，落到第 12 支（不是超时）。
  { "slow path: write point rejected before writing", RKG_DISP_FLIP_BRANCH_ROW12, 1, 1, 1, T25_MODE_OK, T25_H_OK,
    T25_P_OK, T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 0, 0, 0, RKG_DISP_FLIP_WROTE_NONE, T25_BUF_B + 0x800ull,
    T25_BUF_B + 0x800ull, 1, 0x1u, 0x1u, 0, RKG_DISP_FLIP_WROTE_NONE, T25_BUF_B + 0x800ull, 1,
    RKG_DISP_FLIP_REFUSE_NOW, 1, 0 },
  // 第 13 条：开关强制拒绝（判在其它判据之前）。
  { "row 13: FlipRejectOnce", RKG_DISP_FLIP_BRANCH_ROW13, 1, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK, T25_FMT_OK, 1,
    RKG_DISP_FLIP_OK, 1, 0, 1, 0, T25_BUF_B, T25_BUF_B, 1, 0x1u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NOW, 0, 0 },
  // 普通翻页（没有编号）：完成按地址比。
  { "plain flip: segment is not 2", RKG_DISP_FLIP_BRANCH_ROW6, 1, 0, 1, T25_MODE_OK, T25_H_OK, T25_P_OK,
    T25_FMT_OK, 1, RKG_DISP_FLIP_OK, 1, 0, 0, 0, 0, 0, 0, 0x1u, 0x1u, 0, 0,
    0, 0, RKG_DISP_FLIP_REFUSE_NOW, 1, 0 },
  // 源不在拓扑里（第 4 条）：不是拒绝，但记账要答"没有目标可报"。
  { "row 4: source feeds no target", RKG_DISP_FLIP_BRANCH_OK, 1, 1, 1, T25_MODE_OK, T25_H_OK, T25_P_OK, T25_FMT_OK,
    1, RKG_DISP_FLIP_OK, 1, 0, 0, 0, T25_BUF_B, T25_BUF_B, 1, 0x0u, 0x1u, 0, 0,
    T25_BUF_B, 1, RKG_DISP_FLIP_REFUSE_NONE, 0, 0 },
};

// 按 Wrote 跑一遍写入计划（假 Mmio 真写）：NONE 什么都不写；ADDR 写本口地址两笔；PRIOR 写另一个口两笔；
// SHADOW 的叠加窗口笔归窗口写表（M17 核），本口的桌面地址不写。回笔数，gVop2WriteCount 同步。
static uint32_t
T25WrotePlan (uint32_t Wrote, uint64_t Pa)
{
  uint32_t N = 0u;

  Vop2Reset();
  if ((Wrote & RKG_DISP_FLIP_WROTE_ADDR) != 0u) {
    N += BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, (Pa != 0u) ? Pa : T25_BUF_B);
  }
  if ((Wrote & RKG_DISP_FLIP_WROTE_PRIOR) != 0u) {
    N += BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, T25_BUF_B);
  }
  return N;
}

// =====================================================================================================================
// stereo flip writes：立体源 + 立体分配 + FlipStereo 时两个窗口同扫一帧。生产入口
// RkgDispMpoStereoRightWrites 在 dispout_mpo.c，依赖运行中的 PRKG_DISP、池寄存器与 MMIO 状态；本支的链接清单由
// run-disp.ps1 固定，不能把 dispout_mpo.c 或 dispout_mpo_calc.c 加进来。这里改用真实池布局的 CLUSTER3（端口 0
// 第一叠加窗）与 ESMART0（端口 1 Cluster 桌面布局的第一叠加窗），按生产几何 (0, RightLine, Width,
// RightLine + Height) 用通用窗口写表钉住 MST、DSP_INFO 与 DSP_ST；生产函数多出电源、读通道与总线身份核对。
// =====================================================================================================================
void
TestS3dFlipWrites (void)
{
  RKG_S3D_WIN_IN    In;
  RKG_S3D_WIN_OUT   Out;
  RKG_DISP_WIN_GEOM Geom;
  RKG_DISP_WIN_GEOM RightGeom;
  RKG_DISP_WIN_WRITE MainW[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_WRITE RightW[RKG_DISP_LAYER_WRITES];
  RKG_DISP_LAYER_WIN DeskWin = { 0 };
  RKG_DISP_LAYER_WIN PoolWin = { 0 };
  const uint64_t Base = 0xdf409000ull;
  const uint64_t RightOffset = 0x007e9000ull;
  const uint64_t RightBase = Base + RightOffset;
  const uint32_t RightLine = 1125u;
  uint32_t N;

  Section("DSP-TOP-S3D flip writes");

  memset(&In, 0, sizeof(In));
  memset(&Out, 0, sizeof(Out));
  In.SourceStereo = 1u;
  In.AllocationStereo = 1u;
  In.FlipStereo = 1u;
  In.BaseAddress = Base;
  In.RightOffset = RightOffset;
  In.Width = 1920u;
  In.Height = 1080u;
  In.RightLine = RightLine;
  Check(RkgS3dWindows(&In, &Out) == 1u && Out.Verdict == RKG_S3D_WIN_BOTH &&
        Out.Main.Enable == 1u && Out.Main.Address == Base && Out.Main.Y == 0u &&
        Out.Right.Enable == 1u && Out.Right.Address == RightBase && Out.Right.Y == RightLine,
        "stereo source + stereo allocation + FlipStereo: main scans 0x%llx at y 0, right scans 0x%llx at y %u",
        (unsigned long long)Base, (unsigned long long)RightBase, RightLine);

  Check(RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &DeskWin) == 1u &&
        RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER3, &PoolWin) == 1u,
        "the test uses the real port 0 layout: desktop esmart2, first overlay cluster3");
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Geom);
  memset(MainW, 0, sizeof(MainW));
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, Out.Main.Address, &Geom, MainW, RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && MainW[5].Off == DeskWin.Offset + RKG_DISP_WIN_YRGB_MST_OFF &&
        MainW[5].Val == (uint32_t)Base && MainW[8].Off == DeskWin.Offset + RKG_DISP_WIN_DSP_ST_OFF &&
        MainW[8].Val == 0u,
        "stereo left window table: mst is the left view base and dsp_st is (0,0)");

  // 右视图窗口扫整幅右视图、不缩放；帧封装有效区高是 RightLine + 1080，目标矩形是生产几何 (0, RightLine, 1920, RightLine + 1080)。
  RightGeom = Geom;
  RightGeom.DstH = RightLine + 1080u;
  RightGeom.Plan.DstY = RightLine;
  memset(RightW, 0, sizeof(RightW));
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_CLUSTER3, Out.Right.Address, &RightGeom, RightW, RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && RightW[5].Off == PoolWin.Offset + RKG_DISP_WIN_YRGB_MST_OFF &&
        RightW[5].Val == (uint32_t)RightBase && RightW[8].Off == PoolWin.Offset + RKG_DISP_WIN_DSP_ST_OFF &&
        RightW[8].Val == (RightLine << 16),
        "stereo right window table: mst is base + right offset, dsp_st is (0,rightline) = 0x%08x", RightLine << 16);
  Check(RightW[7].Val == (((1080u - 1u) << 16) | (1920u - 1u)) && RightW[4].Val == 7680u / 4u,
        "stereo right window table: dsp_info keeps one view 1920x1080 and vir keeps pitch 7680");
  memset(RightW, 0, sizeof(RightW));
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART0, Out.Right.Address, &RightGeom, RightW, RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && RightW[5].Val == (uint32_t)RightBase && RightW[8].Val == (RightLine << 16),
        "real port 1 cluster-desktop layout: first overlay esmart0 gets the same right-view mst and dsp_st");

  // 立体源上的单视图内容：右窗口仍开在 RightLine，但两个窗口扫同一个左视图起点。
  memset(&Out, 0, sizeof(Out));
  In.AllocationStereo = 0u;
  In.FlipStereo = 0u;
  Check(RkgS3dWindows(&In, &Out) == 1u && Out.Verdict == RKG_S3D_WIN_MONO_ON_STEREO &&
        Out.Right.Enable == 1u && Out.Right.Address == Base && Out.Right.Y == RightLine,
        "mono content on a stereo source: the right window stays at rightline but scans the left view");
  memset(RightW, 0, sizeof(RightW));
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_CLUSTER3, Out.Right.Address, &RightGeom, RightW, RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && RightW[5].Val == (uint32_t)Base && RightW[8].Val == (RightLine << 16),
        "mono content on a stereo source: right window mst is the left view base while dsp_st keeps rightline");

  // 单目源复制立体分配时优先右视图：只开主窗口，主窗口扫描右视图起点。
  memset(&Out, 0, sizeof(Out));
  In.SourceStereo = 0u;
  In.AllocationStereo = 1u;
  In.FlipStereoPreferRight = 1u;
  Check(RkgS3dWindows(&In, &Out) == 1u && Out.Verdict == RKG_S3D_WIN_PREFER_RIGHT &&
        Out.Main.Address == RightBase && Out.Right.Enable == 0u,
        "mono source + stereo allocation + PreferRight: the desktop window scans the right view and no right window opens");
}

// =====================================================================================================================
// DSP-MPO-AFBC flip afbc：翻页判定的纯函数接 AFBC——整面长度按 AFBC 总长、写清单多一笔 HDR_PTR、按布局核行距、切换计划。
// 真实输入取开发板上那一次第 3 版的单平面翻页：源 1、平面数 1、层号 0、上下文 1、退役前段内地址 0xdf409000、
// 模式 1920x1080、格式 21、旋转 1（docs/display/mpo/caps-check/testing.md 的"输入"表）；按 256 对齐的提交模式
// 行距是 7680。AFBC 的总长 8 486 400 与尺寸公式、开发板判据第 2 步的资源长度同一个数。
// =====================================================================================================================
void
TestFlipAfbc (void)
{
  RKG_DISP_BASE_WRITE T[4];

  Section("DSP-MPO-AFBC flip afbc");

  // AFBC 的行距与总长：1920x1080（Wb 120、Hb 68、头 130 560 ✓128 对齐、数据区 8 355 840）
  Check(RkgDispCalcAfbcPitch(1920u) == 7680u, "AFBC: 1920 wide pitch is Wb x 64 = 7680");
  Check(RkgDispCalcAfbcTotal(1920u, 1080u) == 8486400ull,
        "AFBC: 1920x1080 total is 8486400 (same value as the DSP.T2 size formula and board resource)");
  Check(RkgDispCalcAfbcTotal(1920u, 1080u) - RkgDispCalcFlipSpan(1920u, 1080u, 7680u) == 192000ull,
        "AFBC: total exceeds the linear span by 192000 bytes (header 130560 plus rounding)");

  // 宽不是 64 的倍数：1366x768 的 AFBC 行距 5504 与提交模式的 5632 不同（AFBC 不按提交模式的行距核）
  Check(RkgDispCalcAfbcPitch(1366u) == 5504u, "AFBC: 1366 wide pitch is Wb x 64 = 5504");
  Check(RkgDispCalcAfbcTotal(1366u, 768u) == 4293120ull, "AFBC: 1366x768 total is 4293120");
  Check(RkgDispCalcFlipSpan(1366u, 768u, 5632u) == 4325208ull,
        "linear: 1366x768 at the commit-mode pitch 5632 spans 4325208 ((height - 1) x pitch + width x 4)");
  Check(RkgDispCalcAfbcTotal(1366u, 768u) < 4325208ull,
        "AFBC: total fits the width x 4 linear surface (used when switching back to linear)");

  // 小尺寸按整块取整：64x64 是 4 x 4 个超块
  Check(RkgDispCalcAfbcPitch(64u) == 256u && RkgDispCalcAfbcTotal(64u, 64u) == 16640ull,
        "AFBC: 64x64 pitch 256, total 16640 (1 KiB per superblock, header 256)");

  // 几何不可用与上限
  Check(RkgDispCalcAfbcPitch(0u) == 0u && RkgDispCalcAfbcPitch(16385u) == 0u,
        "AFBC: pitch returns 0 for width 0 and for width above 16384 (RKG_SURF_MAX_DIM)");
  Check(RkgDispCalcAfbcTotal(0u, 1080u) == 0ull && RkgDispCalcAfbcTotal(1920u, 0u) == 0ull &&
        RkgDispCalcAfbcTotal(16385u, 1080u) == 0ull && RkgDispCalcAfbcTotal(1920u, 16385u) == 0ull,
        "AFBC: total returns 0 for width or height 0 and above 16384");
  Check(RkgDispCalcAfbcTotal(16384u, 16384u) == 1090519040ull,
        "AFBC: 16384x16384 limit total 1090519040, 64-bit multiply does not overflow, stays under 4 GiB");

  // 整面长度按布局取
  Check(RkgDispCalcFlipSpanLayout(1920u, 1080u, 7680u, 0u) == 8294400ull,
        "linear: 1920x1080 span 8294400 (same value as RkgDispCalcFlipSpan)");
  Check(RkgDispCalcFlipSpanLayout(1920u, 1080u, 7680u, 1u) == 8486400ull,
        "AFBC: 1920x1080 span takes the total 8486400");
  Check(RkgDispCalcFlipSpanLayout(1920u, 1080u, 0u, 1u) == 8486400ull,
        "AFBC: ignores pitch, pitch 0 still gives the total (pitch is checked by RkgDispCalcDirectFlipAlloc)");
  Check(RkgDispCalcFlipSpanLayout(1920u, 1080u, 7679u, 0u) == 0ull,
        "linear: pitch cannot hold one row, span 0 (same rule as RkgDispCalcFlipSpan)");
  Check(RkgDispCalcFlipSpanLayout(1920u, 0u, 7680u, 0u) == 0ull &&
        RkgDispCalcFlipSpanLayout(1920u, 0u, 7680u, 1u) == 0ull,
        "geometry: height 0 gives span 0 for both layouts");

  // 分配尺寸与提交模式不同的矩阵：扫描跨度跟随分配尺寸。模式切换不会因分配不兼容而降级，
  // 大分配的尾页不能只按模式尺寸核；AFBC 的头表与超块数据区同样按分配宽高取。
  Check(RkgDispCalcFlipSpanLayout(1920u, 1080u, 7680u, 0u) >
            RkgDispCalcFlipSpanLayout(1280u, 720u, 5120u, 0u) &&
        RkgDispCalcFlipSpanLayout(1920u, 1080u, 7680u, 1u) >
            RkgDispCalcFlipSpanLayout(1280u, 720u, 5120u, 1u),
        "allocation span matrix: a 1920x1080 allocation spans more than a 1280x720 mode in both layouts");

  // 线性写清单与起点逐笔相同（CLUSTER2 桌面上也是两笔）
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 0u, 0xdf409000ull, T, 4u) == 2u &&
        T[0].Off == 0x1410u && T[0].Val == 0xdf409000u &&
        T[1].Off == RKG_DISP_VOP2_CFG_DONE && T[1].Val == 0x00048004u && T[2].Off == 0xAAAAAAAAu,
        "linear: 1920x1080 board flip writes CLUSTER2 MST 0x1410 then cfg_done 0x00048004, two writes only");

  // AFBC 写清单：MST、HDR_PTR（同一地址）、CFG_DONE
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 1u, 0xdf409000ull, T, 4u) == 3u &&
        T[0].Off == 0x1410u && T[0].Val == 0xdf409000u &&
        T[1].Off == 0x1458u && T[1].Val == 0xdf409000u &&
        T[2].Off == RKG_DISP_VOP2_CFG_DONE && T[2].Val == 0x00048004u,
        "AFBC: 1920x1080 board flip writes MST 0x1410, HDR_PTR 0x1458 (same address), cfg_done 0x00048004");
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 1u, 0x20000000ull, T, 4u) == 3u &&
        T[0].Off == 0x1210u && T[1].Off == 0x1258u &&
        T[2].Off == RKG_DISP_VOP2_CFG_DONE && T[2].Val == 0x00028002u,
        "AFBC: second port writes CLUSTER1 MST 0x1210, HDR_PTR 0x1258, cfg_done 0x00028002");

  // 容量不足：笔数照回，输出一格不写（调用方按容量分配，T7 用三笔）
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 1u, 0xdf409000ull, T, 2u) == 3u &&
        T[0].Off == 0xAAAAAAAAu && T[1].Off == 0xAAAAAAAAu,
        "AFBC: write table with Max 2 returns 3 writes and leaves the output untouched");

  // AFBC 只认 Cluster 桌面；不认的布局值一笔都不写
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, 1u, 0xdf409000ull, NULL, 0u) == 0u,
        "AFBC: allocation on the ESMART0 desktop returns 0 (Esmart has no decoder registers)");
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 1u, 0xdf409000ull, NULL, 0u) == 0u,
        "AFBC: allocation on the ESMART2 desktop returns 0");
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 2u, 0xdf409000ull, NULL, 0u) == 0u,
        "AFBC: layout value 2 (neither linear nor AFBC) returns 0, not guessed as linear");
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 1u, 0xdf409001ull, NULL, 0u) == 0u,
        "AFBC: unaligned address returns 0 (same parameter check as linear)");

  // 按布局核行距：线性取提交模式；AFBC 取 Wb x 64
  Check(RkgDispCalcFlipAllocPitch(0u, 7680u, 1920u) == 7680u, "linear: pitch taken from the commit mode, 7680");
  Check(RkgDispCalcFlipAllocPitch(1u, 7680u, 1920u) == 7680u, "AFBC: 1920 wide pitch is Wb x 64 = 7680");
  Check(RkgDispCalcFlipAllocPitch(1u, 5632u, 1366u) == 5504u,
        "AFBC: 1366 wide pitch is Wb x 64 = 5504, not compared with the commit-mode 5632");
  Check(RkgDispCalcFlipAllocPitch(1u, 7680u, 0u) == 0u,
        "AFBC: width 0 has no usable pitch (caller reports a pitch mismatch)");
  Check(RkgDispCalcFlipAllocPitch(7u, 7680u, 1920u) == 7680u, "unknown layout value is treated as linear");

}

// =====================================================================================================================
// DSP-MPO-AFBC flip afbc（续，AFBC × 缩放）：AFBC 布局的桌面窗口按与线性表同一份窗口几何写源矩形、目标矩形与缩放。
// 紧接 TestFlipAfbc 调用、不另开节，检查记在 D126 一节的小计里。
// 被测：RkgDispCalcDeskGeomPick（翻页与慢路径写整张表时窗口几何的来源）与 RkgDispCalcDeskAfbcGeom（AFBC 写表的几何
// 入参）。写 AFBC 表的入口都经这两个函数：翻页与慢路径（RkgDispVop2DeskTableWrites，取本口记下的窗口几何）、
// 第二个口绑定（RkgDispLayerBindCommon，取绑定的窗口几何）、第一个口接管换窗（ESMART2 正在扫的 1:1 窗口）。
// AFBC 写表 RkgDispCalcMpoClusterAfbcWrites 在 dispout_mpo_calc.c，本支不链：T126bAfbcCells 照它的算式由几何入参
// 算出几何与缩放几格（ACT_INFO = AFBCD_PIC_SIZE、DSP_INFO、DSP_ST = AFBCD_DSP_OFFSET、SCL_FACTOR 与两个缩放模式），
// 与线性表（RkgDispCalcLayerWindowWrites，同一份几何）的同名格逐格比。
// 真实输入（开发板实测）：
//   第一个口：源 1280x720 行距 5120 → 目标 0 的 1920x1080，缩放 4，矩形 (0,0,1920,1080)，因子 0xaa9f/0xaa96；
//   第二个口：源 1920x1080 行距 7680 → 目标 1 的 3840x2160，缩放 4，矩形 (0,0,3840,2160)，因子 0x7ff7/0x7ff0；
//   AFBC 主表面 1920x1080、行距 7680；改动前 CLUSTER1 读回 DSP_INFO 0x0437077F、SCL_FACTOR 0（按源尺寸 1:1）。
// =====================================================================================================================
typedef struct _T126B_CELLS {
  uint32_t Act;      // ACT_INFO（AFBC 时 AFBCD_PIC_SIZE 同值）
  uint32_t Dsp;      // DSP_INFO
  uint32_t St;       // DSP_ST（AFBC 时 AFBCD_DSP_OFFSET 同值）
  uint32_t Scl;      // SCL_FACTOR_YRGB 整字（[31:16] 竖向、[15:0] 横向）
  uint32_t ModeX;    // 横向缩放模式（RKG_DISP_SCALE_MODE_*）
  uint32_t ModeY;    // 竖向缩放模式（按隔行取之后的源高判）
} T126B_CELLS;

// AFBC 写表由几何入参得出的几格，照 RkgDispCalcMpoClusterAfbcWrites 的算式：目标宽高取目标矩形，模式按源与目标比，
// 竖向按隔行取之后的源高，因子用同一个 RkgDispCalcScaleFactor。
static void
T126bAfbcCells (const RKG_DISP_MPO_CL_AFBC_IN *In, T126B_CELLS *C)
{
  uint32_t Sw = In->SrcW;
  uint32_t Sh = In->SrcH;
  uint32_t Dw = (uint32_t)(In->DstRight - In->DstLeft);
  uint32_t Dh = (uint32_t)(In->DstBottom - In->DstTop);
  uint32_t ShAdj = (In->Skip == RKG_DISP_SCALE_SKIP_4) ? (Sh >> 2)
                   : ((In->Skip == RKG_DISP_SCALE_SKIP_2) ? (Sh >> 1) : Sh);

  C->ModeX = (Sw == Dw) ? RKG_DISP_SCALE_MODE_NONE : ((Sw < Dw) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  C->ModeY = (ShAdj == Dh) ? RKG_DISP_SCALE_MODE_NONE
             : ((ShAdj < Dh) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  C->Act = ((Sh - 1u) << 16) | (Sw - 1u);
  C->Dsp = ((Dh - 1u) << 16) | (Dw - 1u);
  C->St = ((uint32_t)In->DstTop << 16) | (uint32_t)In->DstLeft;
  C->Scl = (RkgDispCalcScaleFactor(C->ModeY, ShAdj, Dh) << 16) | RkgDispCalcScaleFactor(C->ModeX, Sw, Dw);
}

// 线性表的同名几格：按同一份几何调 Esmart 的 11 笔写表，按块内偏移取；两个模式取缩放计划（线性表按它拼 SCL_CTRL）。
static int
T126bLinearCells (uint32_t Window, const RKG_DISP_WIN_GEOM *G, T126B_CELLS *C)
{
  RKG_DISP_WIN_WRITE W[RKG_DISP_LAYER_WRITES];
  RKG_DISP_LAYER_WIN Win;
  uint32_t           Found = 0u;
  uint32_t           I;

  memset(C, 0, sizeof(*C));
  if (RkgDispCalcLayerWindow(Window, &Win) == 0u ||
      RkgDispCalcLayerWindowWrites(Window, 0x20000000ull, G, W, RKG_DISP_LAYER_WRITES) != RKG_DISP_LAYER_WRITES) {
    return 0;
  }
  for (I = 0u; I < RKG_DISP_LAYER_WRITES; I++) {
    if (W[I].Off == Win.Offset + RKG_DISP_WIN_ACT_INFO_OFF) {
      C->Act = W[I].Val;
      Found |= 1u;
    } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_DSP_INFO_OFF) {
      C->Dsp = W[I].Val;
      Found |= 2u;
    } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_DSP_ST_OFF) {
      C->St = W[I].Val;
      Found |= 4u;
    } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_SCL_FACTOR_OFF) {
      C->Scl = W[I].Val;
      Found |= 8u;
    }
  }
  C->ModeX = G->Plan.ModeX;
  C->ModeY = G->Plan.ModeY;
  return (Found == 0xFu) ? 1 : 0;
}

static int
T126bSame (const T126B_CELLS *A, const T126B_CELLS *B)
{
  return (A->Act == B->Act && A->Dsp == B->Dsp && A->St == B->St && A->Scl == B->Scl && A->ModeX == B->ModeX &&
          A->ModeY == B->ModeY)
             ? 1
             : 0;
}

void
TestDeskAfbcScale (void)
{
  RKG_DISP_EDID_MODE      Applied4k;
  RKG_DISP_WIN_GEOM       Rec0;
  RKG_DISP_WIN_GEOM       Rec1;
  RKG_DISP_WIN_GEOM       Rec4k;
  RKG_DISP_WIN_GEOM       Cent;
  RKG_DISP_WIN_GEOM       Id;
  RKG_DISP_WIN_GEOM       Use;
  RKG_DISP_WIN_GEOM       Bad;
  RKG_DISP_MPO_CL_AFBC_IN In;
  RKG_DISP_MPO_CL_AFBC_IN InBind;
  RKG_DISP_WIN_WRITE      W[RKG_DISP_LAYER_WRITES];
  RKG_DISP_LAYER_WIN      Win;
  T126B_CELLS             A;
  T126B_CELLS             L;
  uint32_t                Len = 0u;
  uint32_t                Span = 0u;
  uint32_t                SR = 0u;
  uint32_t                R;
  uint32_t                I;
  int                     Ok;

  // ---- 第一个口（翻页与慢路径换布局）：板上源 1280x720 缩放到 1920x1080 ----
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_ARCENTEREDMAX, 1280u, 720u, 5120u, 1920u,
                           1080u, &Rec0);
  Check(R == 1u && Rec0.SrcW == 1280u && Rec0.SrcH == 720u && Rec0.DstW == 1920u && Rec0.DstH == 1080u &&
            Rec0.Plan.DstX == 0u && Rec0.Plan.DstY == 0u && Rec0.Plan.DstW == 1920u && Rec0.Plan.DstH == 1080u &&
            Rec0.Plan.FactorX == 0xAA9Fu && Rec0.Plan.FactorY == 0xAA96u &&
            Rec0.Plan.ModeX == RKG_DISP_SCALE_MODE_UP && Rec0.Plan.ModeY == RKG_DISP_SCALE_MODE_UP,
        "board port 0: cluster2 window geometry 1280x720 -> rect (0,0,1920,1080), factors 0x%04X/0x%04X "
        "(the commit line says 0x0000aa9f/0x0000aa96)", Rec0.Plan.FactorX, Rec0.Plan.FactorY);
  R = RkgDispCalcDeskGeomPick(&Rec0, 1280u, 720u, 5120u, &Use);
  Check(R == 1u && memcmp(&Use, &Rec0, sizeof(Use)) == 0,
        "port 0 flip: the record matches the 1280x720 window, the afbc table takes it as it is");
  memset(&In, 0xA5, sizeof(In));
  R = RkgDispCalcDeskAfbcGeom(&Use, 1280u, 720u, &In);
  Check(R == 1u && In.BufW == 1280u && In.BufH == 720u && In.SrcW == 1280u && In.SrcH == 720u &&
            In.ScreenW == 1920u && In.ScreenH == 1080u && In.DstLeft == 0 && In.DstTop == 0 && In.DstRight == 1920 &&
            In.DstBottom == 1080 && In.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "port 0 afbc input: buffer = source 1280x720 (whole-frame scan), screen 1920x1080, dst (0,0,1920,1080)");
  T126bAfbcCells(&In, &A);
  Ok = T126bLinearCells(RKG_DISP_WIN_ESMART2, &Rec0, &L);
  Check(Ok && T126bSame(&A, &L) && A.Act == 0x02CF04FFu && A.Dsp == 0x0437077Fu && A.St == 0u &&
            A.Scl == 0xAA96AA9Fu,
        "port 0 afbc cells equal the linear cells: act/pic_size 0x%08X, dsp_info 0x%08X, dsp_st 0x%08X, "
        "scl_factor 0x%08X", A.Act, A.Dsp, A.St, A.Scl);
  // 改动前的写法（按源尺寸 1:1）就是"没有记录"那一支：开发板上 1280x720 停在左上角
  R = RkgDispCalcDeskGeomPick(NULL, 1280u, 720u, 5120u, &Use);
  (void)RkgDispCalcDeskAfbcGeom(&Use, 1280u, 720u, &In);
  T126bAfbcCells(&In, &A);
  Check(R == 0u && A.Dsp == 0x02CF04FFu && A.Scl == 0u && In.ScreenW == 1280u,
        "no record: 1:1 at the source size (dsp_info 0x%08X, factor 0), the old 1:1 fill", A.Dsp);

  // ---- 第二个口（绑定与翻页换布局）：板上源 1920x1080 缩放到 3840x2160 ----
  Applied4k = VpMode(594000u, 3840u, 4016u, 4104u, 4400u, 2160u, 2168u, 2178u, 2250u, 1u, 1u, 97u);
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_CLUSTER,
                                     &Applied4k, &Rec1, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Rec1.SrcW == 1920u && Rec1.SrcH == 1080u && Rec1.Pitch == 7680u &&
            Rec1.DstW == 3840u && Rec1.DstH == 2160u && Rec1.Plan.DstW == 3840u && Rec1.Plan.DstH == 2160u &&
            Rec1.Plan.FactorX == 0x7FF7u && Rec1.Plan.FactorY == 0x7FF0u,
        "board port 1: cluster1 bind geometry 1920x1080 -> rect (0,0,3840,2160), factors 0x%04X/0x%04X "
        "(the commit line says 0x00007ff7/0x00007ff0)", Rec1.Plan.FactorX, Rec1.Plan.FactorY);
  // 绑定入口：缓冲宽高取几何的源宽高（RkgDispLayerBindGeom），AFBC 按缓冲与源比，不再与生效模式 3840x2160 比
  Check(RkgDispCalcDeskOpenPlan(1u, (Rec1.SrcW == 1920u) ? 1u : 0u, (Rec1.SrcH == 1080u) ? 1u : 0u,
                                RKG_DISP_PORT1) == RKG_DISP_DESK_OPEN_AFBC &&
            RkgDispCalcDeskOpenPlan(1u, (1920u == Applied4k.HDisplay) ? 1u : 0u,
                                    (1080u == Applied4k.VDisplay) ? 1u : 0u, RKG_DISP_PORT1) == RKG_DISP_DESK_OPEN_HOLD,
        "port 1 bind with the afbc layout: buffer 1920x1080 vs the source opens the afbc table (vs the 3840x2160 mode "
        "it held the layer)");
  memset(&InBind, 0, sizeof(InBind));
  R = RkgDispCalcDeskAfbcGeom(&Rec1, Rec1.SrcW, Rec1.SrcH, &InBind);
  T126bAfbcCells(&InBind, &A);
  Ok = T126bLinearCells(RKG_DISP_WIN_ESMART0, &Rec1, &L);
  Check(R == 1u && Ok && T126bSame(&A, &L) && InBind.ScreenW == 3840u && InBind.ScreenH == 2160u &&
            A.Act == 0x0437077Fu && A.Dsp == 0x086F0EFFu && A.St == 0u && A.Scl == 0x7FF07FF7u,
        "port 1 bind afbc cells equal the linear cells: pic_size 0x%08X, dsp_info 0x%08X, scl_factor 0x%08X",
        A.Act, A.Dsp, A.Scl);
  Check(A.Dsp != 0x0437077Fu && A.Scl != 0u,
        "port 1: dsp_info and scl_factor differ from the board readback before the change (0x0437077F, 0)");
  // 翻页换布局：窗口记录 1920x1080（绑定时记的 Port1Win），AFBC 分配 1920x1080；与绑定入口填出同一份入参
  R = RkgDispCalcDeskGeomPick(&Rec1, 1920u, 1080u, 7680u, &Use);
  memset(&In, 0, sizeof(In));
  (void)RkgDispCalcDeskAfbcGeom(&Use, 1920u, 1080u, &In);
  Check(R == 1u && memcmp(&In, &InBind, sizeof(In)) == 0,
        "port 1 flip: the afbc input equals the bind entry's (one window geometry for both entries)");

  // ---- 隔行取：4K 源在 1080p 的第一个口（Cluster），竖向隔 1 行取 ----
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_ARCENTEREDMAX, 3840u, 2160u, 15360u, 1920u,
                           1080u, &Rec4k);
  (void)RkgDispCalcDeskAfbcGeom(&Rec4k, 3840u, 2160u, &In);
  T126bAfbcCells(&In, &A);
  Ok = T126bLinearCells(RKG_DISP_WIN_ESMART2, &Rec4k, &L);
  Check(R == 1u && Ok && In.Skip == RKG_DISP_SCALE_SKIP_2 && T126bSame(&A, &L) && A.Act == 0x086F0EFFu &&
            A.Dsp == 0x0437077Fu && A.Scl == 0x00002002u && A.ModeY == RKG_DISP_SCALE_MODE_NONE,
        "4k source on 1080p: skip 2 passed through, cells equal the linear cells (scl_factor 0x%08X)", A.Scl);

  // ---- 目标矩形不在原点：第二个口居中 1920x1080 ----
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_CENTERED, RKG_DISP_SCALE_WIN_CLUSTER,
                                     &Applied4k, &Cent, &Len, &Span, &SR);
  (void)RkgDispCalcDeskAfbcGeom(&Cent, 1920u, 1080u, &In);
  T126bAfbcCells(&In, &A);
  Ok = T126bLinearCells(RKG_DISP_WIN_ESMART0, &Cent, &L);
  Check(R == RKG_DISP_BIND_OK && Ok && In.DstLeft == 960 && In.DstTop == 540 && In.DstRight == 2880 &&
            In.DstBottom == 1620 && T126bSame(&A, &L) && A.St == 0x021C03C0u && A.Dsp == 0x0437077Fu && A.Scl == 0u,
        "centered on 4k: dst (960,540,2880,1620), dsp_st/dsp_offset 0x%08X equal the linear cells", A.St);

  // ---- 1:1：接管换窗与没有记录时，填出的值与按源宽高逐格手填的相同 ----
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Id);
  memset(&In, 0x5A, sizeof(In));
  In.Window = RKG_DISP_WIN_CLUSTER2;
  In.Format = 21u;
  In.Pa = 0xd6a10000ull;
  R = RkgDispCalcDeskAfbcGeom(&Id, 1920u, 1080u, &In);
  T126bAfbcCells(&In, &A);
  Check(R == 1u && In.BufW == 1920u && In.BufH == 1080u && In.SrcW == 1920u && In.SrcH == 1080u &&
            In.ScreenW == 1920u && In.ScreenH == 1080u && In.DstLeft == 0 && In.DstTop == 0 && In.DstRight == 1920 &&
            In.DstBottom == 1080 && In.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "1:1 1920x1080: buffer, source, screen and dst all 1920x1080 at (0,0), skip none (the old hand fill)");
  Check(In.Window == RKG_DISP_WIN_CLUSTER2 && In.Format == 21u && In.Pa == 0xd6a10000ull,
        "the geometry fill leaves window, format and address alone");
  Check(A.Act == 0x0437077Fu && A.Dsp == 0x0437077Fu && A.St == 0u && A.Scl == 0u &&
            A.ModeX == RKG_DISP_SCALE_MODE_NONE && A.ModeY == RKG_DISP_SCALE_MODE_NONE,
        "1:1 cells: act/pic_size and dsp_info 0x0437077F, no factor (the board readback of an unscaled 1080p)");
  R = RkgDispCalcDeskGeomPick(&Id, 1920u, 1080u, 7680u, &Use);
  Check(R == 1u && memcmp(&Use, &Id, sizeof(Use)) == 0, "a 1:1 record gives the same 1:1 geometry");

  // ---- 记录不可用时按窗口记录 1:1 ----
  R = RkgDispCalcDeskGeomPick(&Rec0, 1920u, 1080u, 7680u, &Use);
  Check(R == 0u && memcmp(&Use, &Id, sizeof(Use)) == 0,
        "the record is for 1280x720 but the window is 1920x1080: 1:1 for the window, the record is not used");
  Bad = Rec0;
  Bad.Plan.Result = RKG_DISP_SCALE_REJ_LIMIT;
  Check(RkgDispCalcDeskGeomPick(&Bad, 1280u, 720u, 5120u, &Use) == 0u && Use.DstW == 1280u &&
            Use.Plan.FactorX == 0u,
        "a record with a rejected scale plan: not used, 1:1");
  Bad = Rec0;
  Bad.DstW = 0u;
  Check(RkgDispCalcDeskGeomPick(&Bad, 1280u, 720u, 5120u, &Use) == 0u && Use.DstW == 1280u,
        "a record with an empty active area: not used, 1:1");
  Check(RkgDispCalcDeskGeomPick(&Rec0, 1280u, 720u, 5120u, NULL) == 0u, "no output: returns 0");
  R = RkgDispCalcDeskGeomPick(&Rec0, 1280u, 720u, 5376u, &Use);
  Check(R == 1u && Use.Pitch == 5376u && Use.SrcW == Rec0.SrcW && Use.DstW == Rec0.DstW &&
            memcmp(&Use.Plan, &Rec0.Plan, sizeof(Use.Plan)) == 0,
        "the record is taken with the pitch of this buffer (5376), the plan unchanged");

  // ---- 记录读一次的结论怎样用（RkgDispCalcDeskGeomUse）：每帧翻页把改写中按拒绝，蓝屏一支按 1:1 ----
  {
    static const uint32_t kUse[8][3] = {
      { RKG_DISP_DESK_GEOM_OK, 0u, RKG_DISP_DESK_USE_REC },
      { RKG_DISP_DESK_GEOM_OK, 1u, RKG_DISP_DESK_USE_REC },
      { RKG_DISP_DESK_GEOM_NONE, 0u, RKG_DISP_DESK_USE_IDENT },
      { RKG_DISP_DESK_GEOM_NONE, 1u, RKG_DISP_DESK_USE_IDENT },
      { RKG_DISP_DESK_GEOM_BUSY, 0u, RKG_DISP_DESK_USE_REJECT },     // 每帧翻页：这一帧不排，下一帧再排
      { RKG_DISP_DESK_GEOM_BUSY, 1u, RKG_DISP_DESK_USE_IDENT },      // 蓝屏：别的处理器停在改写中间，没有下一帧
      { 3u, 0u, RKG_DISP_DESK_USE_REJECT },                          // 无法识别的结论
      { 0xFFFFFFFFu, 1u, RKG_DISP_DESK_USE_REJECT },
    };
    uint32_t K;
    uint32_t Wrong = 0u;

    for (K = 0u; K < 8u; K++) {
      uint32_t Got = RkgDispCalcDeskGeomUse(kUse[K][0], kUse[K][1]);

      if (Got != kUse[K][2]) {
        Wrong++;
        printf("        record %u, busy as none %u: use %u (want %u)\n", kUse[K][0], kUse[K][1], Got, kUse[K][2]);
      }
    }
    Check(Wrong == 0u, "geometry record use: 8 rows, ok -> record, none -> 1:1, busy -> reject for flips and 1:1 for "
          "the bugcheck screen, unknown -> reject (%u wrong)", Wrong);
    // 开发板第一个口的桌面（源 1280x720 缩放到 1920x1080）在蓝屏时正赶上改写：按源尺寸 1:1，不缩放。
    R = RkgDispCalcDeskGeomPick((RkgDispCalcDeskGeomUse(RKG_DISP_DESK_GEOM_BUSY, 1u) == RKG_DISP_DESK_USE_REC) ? &Rec0
                                                                                                             : NULL,
                                1280u, 720u, 5120u, &Use);
    Check(R == 0u && Use.SrcW == 1280u && Use.SrcH == 720u && Use.DstW == 1280u && Use.DstH == 720u &&
              Use.Plan.DstX == 0u && Use.Plan.DstY == 0u && Use.Plan.FactorX == 0u && Use.Plan.FactorY == 0u,
          "bugcheck screen while the 1280x720 -> 1920x1080 record is being rewritten: 1280x720 at (0,0), no scaling");
  }

  // ---- 几何不可用：几何几格清 0、回 0，写表按矩形拒绝 ----
  memset(&In, 0x5A, sizeof(In));
  R = RkgDispCalcDeskAfbcGeom(NULL, 1920u, 1080u, &In);
  Check(R == 0u && In.BufW == 1920u && In.BufH == 1080u && In.SrcW == 0u && In.SrcH == 0u && In.ScreenW == 0u &&
            In.ScreenH == 0u && In.DstRight == 0 && In.DstBottom == 0 && In.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "no geometry: returns 0, geometry cells cleared, buffer size kept");
  Bad = Rec0;
  Bad.Plan.Result = RKG_DISP_SCALE_REJ_LIMIT;
  Check(RkgDispCalcDeskAfbcGeom(&Bad, 1280u, 720u, &In) == 0u && In.SrcW == 0u, "rejected scale plan: returns 0");
  Bad = Rec0;
  Bad.SrcH = 0u;
  Check(RkgDispCalcDeskAfbcGeom(&Bad, 1280u, 720u, &In) == 0u && In.ScreenW == 0u, "source height 0: returns 0");
  Check(RkgDispCalcDeskAfbcGeom(&Rec0, 1280u, 720u, NULL) == 0u, "no input struct: returns 0");

  // ---- 线性写表逐值不变：同一份板上几何的 Esmart 11 笔（第一个口 1280x720 -> 1920x1080） ----
  Ok = (RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Win) != 0u &&
        RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, 0xdc10a000ull, &Rec0, W, RKG_DISP_LAYER_WRITES) ==
            RKG_DISP_LAYER_WRITES);
  for (I = 0u; Ok && I < RKG_DISP_LAYER_WRITES; I++) {
    if (W[I].Off == Win.Offset + RKG_DISP_WIN_VIR_OFF) {
      Ok = (W[I].Val == 1280u);
    } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_SCL_CTRL_OFF) {
      Ok = (W[I].Val == 0x55u);
    } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_SCL_FACTOR_OFF) {
      Ok = (W[I].Val == 0xAA96AA9Fu);
    } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF) {
      Ok = (W[I].Val == 0xdc10a000u);
    }
  }
  Check(Ok, "linear table for the board geometry: vir 1280 (pitch 5120), scl_ctrl 0x55, scl_factor 0xAA96AA9F, "
            "mst 0xdc10a000 (the address of the board mode switch flip)");
}

// =====================================================================================================================
// DSP-MPO-AFBC flip afbc（续，线性表 × 缩放）：线性桌面表按窗口几何写目标矩形的左上角，翻页写整张线性表也取本口的窗口几何记录。
// 紧接 TestDeskAfbcScale 调用、不另开节，检查记在 D126 一节的小计里。
// 被测：RkgDispCalcDeskLinearGeom（线性 Cluster 13 笔的几何入参；第二个口绑定 Cluster 桌面与翻页写整张线性表都经它）、
// RkgDispCalcDeskGeomPick（翻页取几何）与 RkgDispCalcLayerWindowWrites（Esmart 11 笔，翻页按取到的几何调）。
// 线性 Cluster 写表 RkgDispCalcMpoClusterOpenWrites 在 dispout_mpo_calc.c，本支不链：它的源宽高、目标宽高、DSP_ST、两个
// 缩放模式与因子与 AFBC 写表同一算式，T126cLinClCells 借 T126bAfbcCells 由入参算出几格。改动前两处的几何填法照原样
// 写成 T126cOldBindFill（绑定只填目标矩形的右下角）与 T126cOldFlipFill（翻页按窗口记录的源宽高 1:1），钉住"目标矩形在
// 原点、不缩放与 16:9 缩放时写出的值逐值不变"。
// 输入：
//   开发板实测（16:9，目标矩形在原点）：第一个口源 1280x720 行距 5120 → 1920x1080；第二个口源 1920x1080 行距 7680 →
//   3840x2160（与 TestDeskAfbcScale 同两组）。
//   设想值（开发板还没跑过）：源 1280x1024（5:4）行距 5120 → 1920x1080 保持宽高比，目标矩形 (285,0,1350,1080) 不在原点。
//   缩放除 ASPECTRATIOCENTEREDMAX（4）外，SDK 的"未定"三值 UNINITIALIZED（0）、UNPINNED（254）、NOTSPECIFIED（255）与
//   IDENTITY（1，尺寸不等）各输入一遍 [SDK: shared/d3dkmdt.h 的 D3DKMDT_VIDPN_PRESENT_PATH_SCALING]，都按保持宽高比执行。
// =====================================================================================================================
static void
T126cClBase (uint32_t Window, RKG_DISP_MPO_CL_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->Window = Window;
  In->Format = 21u;
  In->YrgbId = (Window == RKG_DISP_WIN_CLUSTER1) ? 6u : 2u;
  In->UvId = (Window == RKG_DISP_WIN_CLUSTER1) ? 7u : 3u;
  In->Pa = 0xdc10a000ull;
  In->SysStatus0 = 0x00001002u;
}

// 改动前第二个口绑定 Cluster 桌面的几何填法（照原样）：目标矩形只填右下角，左上角留 0。
static void
T126cOldBindFill (const RKG_DISP_WIN_GEOM *G, RKG_DISP_MPO_CL_IN *In)
{
  In->Pitch = G->Pitch;
  In->ScreenW = G->DstW;
  In->ScreenH = G->DstH;
  In->SrcRight = (int32_t)G->SrcW;
  In->SrcBottom = (int32_t)G->SrcH;
  In->DstRight = (int32_t)(G->Plan.DstX + G->Plan.DstW);
  In->DstBottom = (int32_t)(G->Plan.DstY + G->Plan.DstH);
  In->Skip = G->Plan.Skip;
}

// 改动前翻页写整张线性 Cluster 表的几何填法（照原样）：按窗口记录的源宽高 1:1，行距取这块缓冲。
static void
T126cOldFlipFill (uint32_t W, uint32_t H, uint32_t Pitch, RKG_DISP_MPO_CL_IN *In)
{
  In->Pitch = Pitch;
  In->ScreenW = W;
  In->ScreenH = H;
  In->SrcRight = (int32_t)W;
  In->SrcBottom = (int32_t)H;
  In->DstRight = (int32_t)W;
  In->DstBottom = (int32_t)H;
}

// 线性 Cluster 13 笔由几何入参得出的几格（算式同 AFBC 表，借 T126bAfbcCells）。写表要求源矩形从 (0,0) 起、目标矩形
// 整个在屏内，不满足时回 0（写表会拒绝）。
static int
T126cLinClCells (const RKG_DISP_MPO_CL_IN *In, T126B_CELLS *C)
{
  RKG_DISP_MPO_CL_AFBC_IN A;

  memset(C, 0, sizeof(*C));
  if (In->SrcLeft != 0 || In->SrcTop != 0 || In->SrcRight <= 0 || In->SrcBottom <= 0 || In->DstLeft < 0 ||
      In->DstTop < 0 || In->DstRight <= In->DstLeft || In->DstBottom <= In->DstTop ||
      (uint32_t)In->DstRight > In->ScreenW || (uint32_t)In->DstBottom > In->ScreenH) {
    return 0;
  }
  memset(&A, 0, sizeof(A));
  A.SrcW = (uint32_t)In->SrcRight;
  A.SrcH = (uint32_t)In->SrcBottom;
  A.DstLeft = In->DstLeft;
  A.DstTop = In->DstTop;
  A.DstRight = In->DstRight;
  A.DstBottom = In->DstBottom;
  A.Skip = In->Skip;
  T126bAfbcCells(&A, C);
  return 1;
}

// Esmart 11 笔两份写表逐笔相同（偏移、掩码与值）。
static int
T126cEsmartSame (uint32_t Window, const RKG_DISP_WIN_GEOM *A, const RKG_DISP_WIN_GEOM *B)
{
  RKG_DISP_WIN_WRITE Wa[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_WRITE Wb[RKG_DISP_LAYER_WRITES];

  memset(Wa, 0, sizeof(Wa));
  memset(Wb, 0, sizeof(Wb));
  return (RkgDispCalcLayerWindowWrites(Window, 0xdc10a000ull, A, Wa, RKG_DISP_LAYER_WRITES) == RKG_DISP_LAYER_WRITES &&
          RkgDispCalcLayerWindowWrites(Window, 0xdc10a000ull, B, Wb, RKG_DISP_LAYER_WRITES) == RKG_DISP_LAYER_WRITES &&
          memcmp(Wa, Wb, sizeof(Wa)) == 0)
             ? 1
             : 0;
}

void
TestDeskLinearScale (void)
{
  static const uint32_t Unset[3] = { 0u, 254u, 255u };   // UNINITIALIZED、UNPINNED、NOTSPECIFIED
  static const uint32_t IdW[2] = { 1920u, 1280u };
  static const uint32_t IdH[2] = { 1080u, 720u };
  static const uint32_t IdP[2] = { 7680u, 5120u };
  RKG_DISP_EDID_MODE      Applied1080;
  RKG_DISP_EDID_MODE      Applied4k;
  RKG_DISP_WIN_GEOM       Rec0;     // 第一个口板上 16:9（Cluster 类）
  RKG_DISP_WIN_GEOM       Rec1;     // 第二个口板上 16:9（Cluster 类）
  RKG_DISP_WIN_GEOM       Box0;     // 第一个口 5:4，Cluster 类（CLUSTER2 桌面）
  RKG_DISP_WIN_GEOM       Box0E;    // 第一个口 5:4，Esmart 类（ESMART2 桌面）
  RKG_DISP_WIN_GEOM       Box1;     // 第二个口 5:4，Cluster 类（CLUSTER1 桌面）
  RKG_DISP_WIN_GEOM       Box1E;    // 第二个口 5:4，Esmart 类（ESMART0 桌面）
  RKG_DISP_WIN_GEOM       G;
  RKG_DISP_WIN_GEOM       Use;
  RKG_DISP_WIN_GEOM       Id;
  RKG_DISP_WIN_GEOM       Bad;
  RKG_DISP_MPO_CL_IN      New;
  RKG_DISP_MPO_CL_IN      Old;
  RKG_DISP_MPO_CL_IN      Bind1;
  RKG_DISP_MPO_CL_AFBC_IN Af;
  T126B_CELLS             C;
  T126B_CELLS             L;
  T126B_CELLS             A;
  uint32_t                Len = 0u;
  uint32_t                Span = 0u;
  uint32_t                SR = 0u;
  uint32_t                R;
  uint32_t                R2;
  uint32_t                I;
  uint32_t                J;
  int                     Ok;

  Applied1080 = VpMode(148500u, 1920u, 2008u, 2052u, 2200u, 1080u, 1084u, 1089u, 1125u, 1u, 1u, 16u);
  Applied4k = VpMode(594000u, 3840u, 4016u, 4104u, 4400u, 2160u, 2168u, 2178u, 2250u, 1u, 1u, 97u);

  // ---- 第二个口绑定 CLUSTER1 的线性 13 笔：目标矩形在原点时与改动前逐值相同 ----
  R = RkgDispCalcPort1BindCheckScale(1920u, 1080u, 7680u, RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_CLUSTER,
                                     &Applied4k, &Rec1, &Len, &Span, &SR);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &New);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &Old);
  R2 = RkgDispCalcDeskLinearGeom(&Rec1, &New);
  T126cOldBindFill(&Rec1, &Old);
  Ok = T126cLinClCells(&New, &C);
  Check(R == RKG_DISP_BIND_OK && R2 == 1u && memcmp(&New, &Old, sizeof(New)) == 0 && Ok && C.Act == 0x0437077Fu &&
            C.Dsp == 0x086F0EFFu && C.St == 0u && C.Scl == 0x7FF07FF7u,
        "port 1 bind cluster1 linear, board 16:9 at the origin (1920x1080 -> 3840x2160): the input equals the old "
        "fill byte for byte; dsp_info 0x%08X, dsp_st 0x%08X, scl_factor 0x%08X", C.Dsp, C.St, C.Scl);
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Id);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &New);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &Old);
  R2 = RkgDispCalcDeskLinearGeom(&Id, &New);
  T126cOldBindFill(&Id, &Old);
  Ok = T126cLinClCells(&New, &C);
  Check(R2 == 1u && memcmp(&New, &Old, sizeof(New)) == 0 && Ok && C.Act == 0x0437077Fu && C.Dsp == 0x0437077Fu &&
            C.St == 0u && C.Scl == 0u && C.ModeX == RKG_DISP_SCALE_MODE_NONE && C.ModeY == RKG_DISP_SCALE_MODE_NONE,
        "port 1 bind cluster1 linear, 1:1 1920x1080 (the old RkgDispLayerBind entry): the input equals the old fill, "
        "act/dsp_info 0x0437077F, dsp_st 0, no factor");

  // ---- 5:4 源在 1080p 上保持宽高比：目标矩形 (285,0,1350,1080) ----
  R = RkgDispCalcPort1BindCheckScale(1280u, 1024u, 5120u, RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_CLUSTER,
                                     &Applied1080, &Box1, &Len, &Span, &SR);
  Check(R == RKG_DISP_BIND_OK && Box1.SrcW == 1280u && Box1.SrcH == 1024u && Box1.Pitch == 5120u &&
            Box1.DstW == 1920u && Box1.DstH == 1080u && Box1.Plan.DstX == 285u && Box1.Plan.DstY == 0u &&
            Box1.Plan.DstW == 1350u && Box1.Plan.DstH == 1080u && Box1.Plan.FactorX == 0xF2B7u &&
            Box1.Plan.FactorY == 0xF2B6u && Box1.Plan.ModeX == RKG_DISP_SCALE_MODE_UP &&
            Box1.Plan.ModeY == RKG_DISP_SCALE_MODE_UP && Box1.Plan.Skip == RKG_DISP_SCALE_SKIP_NONE,
        "5:4 1280x1024 on 1080p keeping the aspect ratio: rect (%u,%u,%u,%u), factors 0x%04X/0x%04X "
        "((1279 << 16) / 1349 and (1023 << 16) / 1079, both up)", Box1.Plan.DstX, Box1.Plan.DstY, Box1.Plan.DstW,
        Box1.Plan.DstH, Box1.Plan.FactorX, Box1.Plan.FactorY);
  R = RkgDispCalcPort1BindCheckScale(1280u, 1024u, 5120u, RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_WIN_ESMART,
                                     &Applied1080, &Box1E, &Len, &Span, &SR);
  R2 = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_ARCENTEREDMAX, 1280u, 1024u, 5120u, 1920u,
                            1080u, &Box0);
  Check(R == RKG_DISP_BIND_OK && R2 == 1u && memcmp(&Box1E, &Box1, sizeof(Box1)) == 0 &&
            memcmp(&Box0, &Box1, sizeof(Box1)) == 0,
        "5:4: the same geometry for the esmart class and for port 0 (RkgDispCalcPort0Geom)");
  R2 = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_ARCENTEREDMAX, 1280u, 1024u, 5120u, 1920u,
                            1080u, &Box0E);
  Ok = (R2 == 1u && memcmp(&Box0E, &Box1, sizeof(Box1)) == 0);
  for (I = 0u; Ok && I < 3u; I++) {
    Ok = (RkgDispCalcPort1BindCheckScale(1280u, 1024u, 5120u, Unset[I], RKG_DISP_SCALE_WIN_CLUSTER, &Applied1080, &G,
                                         &Len, &Span, &SR) == RKG_DISP_BIND_OK &&
          memcmp(&G, &Box1, sizeof(G)) == 0 &&
          RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, Unset[I], 1280u, 1024u, 5120u, 1920u, 1080u, &G) == 1u &&
          memcmp(&G, &Box1, sizeof(G)) == 0);
  }
  Check(Ok, "5:4: scaling 0, 254, 255 resolve to keep-aspect, same geometry on both ports");
  Check(RkgDispCalcPort1BindCheckScale(1280u, 1024u, 5120u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_CLUSTER,
                                       &Applied1080, &G, &Len, &Span, &SR) == RKG_DISP_BIND_SIZE &&
            RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_IDENTITY, 1280u, 1024u, 5120u, 1920u,
                                 1080u, &G) == 0u,
        "5:4 with identity pinned (sizes differ): rejected on both ports, not executed as keep-aspect");

  // 绑定：DSP_ST 写左上角，DSP_INFO 写目标矩形的宽高，与同一份几何的 Esmart 11 笔、AFBC 入参的几格相同
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &Bind1);
  R2 = RkgDispCalcDeskLinearGeom(&Box1, &Bind1);
  Ok = T126cLinClCells(&Bind1, &C) && T126bLinearCells(RKG_DISP_WIN_ESMART0, &Box1, &L);
  Check(R2 == 1u && Ok && Bind1.DstLeft == 285 && Bind1.DstTop == 0 && Bind1.DstRight == 1635 &&
            Bind1.DstBottom == 1080 && Bind1.ScreenW == 1920u && Bind1.Pitch == 5120u && T126bSame(&C, &L) &&
            C.Act == 0x03FF04FFu && C.Dsp == 0x04370545u && C.St == 0x0000011Du && C.Scl == 0xF2B6F2B7u,
        "port 1 bind cluster1 linear 5:4: dst (285,0,1635,1080); act 0x%08X, dsp_info 0x%08X, dsp_st 0x%08X, "
        "scl_factor 0x%08X, equal to the esmart0 cells", C.Act, C.Dsp, C.St, C.Scl);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &Old);
  T126cOldBindFill(&Box1, &Old);
  Ok = T126cLinClCells(&Old, &A);
  Check(Ok && A.St == 0u && A.Dsp == 0x04370662u && A.Scl != C.Scl,
        "5:4: the old bind fill wrote dsp_st 0 and dsp_info 0x%08X (width 1635 = 285 + 1350); the new fill differs",
        A.Dsp);

  // ---- 翻页换布局，第二个口：AFBC -> 线性（整张线性表）、线性 -> AFBC（整张 AFBC 表），窗口记录 1280x1024 ----
  R = RkgDispCalcDeskGeomPick(&Box1, 1280u, 1024u, 5120u, &Use);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &New);
  R2 = RkgDispCalcDeskLinearGeom(&Use, &New);
  Check(R == 1u && R2 == 1u && memcmp(&New, &Bind1, sizeof(New)) == 0 && T126cEsmartSame(RKG_DISP_WIN_ESMART0, &Use,
                                                                                         &Box1),
        "port 1 flip afbc -> linear 5:4: the cluster1 linear input and the esmart0 11 writes equal the bind's "
        "(dsp_st 0x0000011D, not 1:1 at the source size)");
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &Old);
  T126cOldFlipFill(1280u, 1024u, 5120u, &Old);
  Ok = T126cLinClCells(&Old, &A);
  Check(Ok && A.Dsp == 0x03FF04FFu && A.St == 0u && A.Scl == 0u,
        "5:4: the old flip fill was 1:1 at the source size (dsp_info 0x%08X, no factor)", A.Dsp);
  memset(&Af, 0, sizeof(Af));
  R2 = RkgDispCalcDeskAfbcGeom(&Use, 1280u, 1024u, &Af);
  T126bAfbcCells(&Af, &A);
  Check(R2 == 1u && T126bSame(&A, &C) && Af.DstLeft == 285 && Af.DstRight == 1635,
        "port 1 flip linear -> afbc 5:4: the afbc cells equal the linear cells (dsp_st/dsp_offset 0x%08X)", A.St);

  // ---- 翻页换布局，第一个口：CLUSTER2（Cluster 类记录）与 ESMART2（Esmart 类记录） ----
  R = RkgDispCalcDeskGeomPick(&Box0, 1280u, 1024u, 5120u, &Use);
  T126cClBase(RKG_DISP_WIN_CLUSTER2, &New);
  R2 = RkgDispCalcDeskLinearGeom(&Use, &New);
  Ok = T126cLinClCells(&New, &C) && T126bLinearCells(RKG_DISP_WIN_ESMART2, &Box0, &L);
  Check(R == 1u && R2 == 1u && Ok && T126bSame(&C, &L) && New.DstLeft == 285 && C.Dsp == 0x04370545u &&
            C.St == 0x0000011Du && C.Scl == 0xF2B6F2B7u,
        "port 0 flip afbc -> linear 5:4: cluster2 linear cells dsp_info 0x%08X, dsp_st 0x%08X, scl_factor 0x%08X, "
        "equal to the esmart2 cells of the same geometry", C.Dsp, C.St, C.Scl);
  memset(&Af, 0, sizeof(Af));
  R2 = RkgDispCalcDeskAfbcGeom(&Use, 1280u, 1024u, &Af);
  T126bAfbcCells(&Af, &A);
  Check(R2 == 1u && T126bSame(&A, &C), "port 0 flip linear -> afbc 5:4: the afbc cells equal the linear cells");
  R = RkgDispCalcDeskGeomPick(&Box0E, 1280u, 1024u, 5120u, &Use);
  Check(R == 1u && T126cEsmartSame(RKG_DISP_WIN_ESMART2, &Use, &Box0E),
        "port 0 flip on the esmart2 desktop 5:4: the 11 writes equal the mode switch step 6 table of the same "
        "geometry (dsp_st 0x0000011D)");

  // ---- 16:9 目标矩形在原点：翻页的整张线性表与换模式第 6 步、绑定写的表逐值相同 ----
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_ARCENTEREDMAX, 1280u, 720u, 5120u, 1920u,
                           1080u, &Rec0);
  R2 = RkgDispCalcDeskGeomPick(&Rec0, 1280u, 720u, 5120u, &Use);
  T126cClBase(RKG_DISP_WIN_CLUSTER2, &New);
  T126cClBase(RKG_DISP_WIN_CLUSTER2, &Old);
  (void)RkgDispCalcDeskLinearGeom(&Use, &New);
  T126cOldBindFill(&Rec0, &Old);
  Ok = T126cLinClCells(&New, &C);
  Check(R == 1u && R2 == 1u && memcmp(&New, &Old, sizeof(New)) == 0 && Ok && C.Act == 0x02CF04FFu &&
            C.Dsp == 0x0437077Fu && C.St == 0u && C.Scl == 0xAA96AA9Fu &&
            T126cEsmartSame(RKG_DISP_WIN_ESMART2, &Use, &Rec0),
        "port 0 flip linear, board 16:9 (1280x720 -> 1920x1080): the cluster2 input and the esmart2 11 writes equal "
        "the step 6 tables (dsp_info 0x%08X, scl_factor 0x%08X)", C.Dsp, C.Scl);
  R2 = RkgDispCalcDeskGeomPick(&Rec1, 1920u, 1080u, 7680u, &Use);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &New);
  T126cClBase(RKG_DISP_WIN_CLUSTER1, &Old);
  (void)RkgDispCalcDeskLinearGeom(&Use, &New);
  T126cOldBindFill(&Rec1, &Old);
  Check(R2 == 1u && memcmp(&New, &Old, sizeof(New)) == 0 && T126cEsmartSame(RKG_DISP_WIN_ESMART0, &Use, &Rec1),
        "port 1 flip linear, board 16:9 (1920x1080 -> 3840x2160): the cluster1 input and the esmart0 11 writes equal "
        "the bind tables");

  // ---- 1:1、没有记录、记录对不上：翻页的整张线性表与改动前逐值相同（两个口、两类窗口） ----
  Ok = 1;
  for (I = 0u; Ok && I < 2u; I++) {
    const RKG_DISP_WIN_GEOM *Recs[3];

    RkgDispCalcGeomIdentity(IdW[I], IdH[I], IdP[I], &Id);
    Recs[0] = NULL;              // 没有记录
    Recs[1] = &Id;               // 1:1 的记录
    Recs[2] = &Box0;             // 记录是 1280x1024 的，窗口不是
    for (J = 0u; Ok && J < 3u; J++) {
      (void)RkgDispCalcDeskGeomPick(Recs[J], IdW[I], IdH[I], IdP[I], &Use);
      T126cClBase(RKG_DISP_WIN_CLUSTER2, &New);
      T126cClBase(RKG_DISP_WIN_CLUSTER2, &Old);
      (void)RkgDispCalcDeskLinearGeom(&Use, &New);
      T126cOldFlipFill(IdW[I], IdH[I], IdP[I], &Old);
      Ok = (memcmp(&New, &Old, sizeof(New)) == 0 && T126cEsmartSame(RKG_DISP_WIN_ESMART2, &Use, &Id) &&
            T126cEsmartSame(RKG_DISP_WIN_ESMART0, &Use, &Id));
    }
  }
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Id);
  (void)RkgDispCalcDeskGeomPick(NULL, 1920u, 1080u, 7680u, &Use);
  T126cClBase(RKG_DISP_WIN_CLUSTER2, &New);
  (void)RkgDispCalcDeskLinearGeom(&Use, &New);
  Check(Ok && T126cLinClCells(&New, &C) && C.Act == 0x0437077Fu && C.Dsp == 0x0437077Fu && C.St == 0u &&
            C.Scl == 0u,
        "flip linear 1:1 (no record, a 1:1 record, a record for another size; 1920x1080 and 1280x720): the cluster "
        "input and the esmart 11 writes equal the old 1:1 fill (1080p cells 0x0437077F, dsp_st 0, no factor)");

  // ---- 几何不可用：几何几格清 0、回 0，窗口、格式、读通道号与地址不动 ----
  memset(&New, 0x5A, sizeof(New));
  New.Window = RKG_DISP_WIN_CLUSTER1;
  New.Format = 21u;
  New.Pa = 0xdc10a000ull;
  R2 = RkgDispCalcDeskLinearGeom(NULL, &New);
  Check(R2 == 0u && New.Pitch == 0u && New.ScreenW == 0u && New.SrcRight == 0 && New.DstLeft == 0 &&
            New.DstRight == 0 && New.Skip == RKG_DISP_SCALE_SKIP_NONE && New.Window == RKG_DISP_WIN_CLUSTER1 &&
            New.Format == 21u && New.Pa == 0xdc10a000ull && New.YrgbId == 0x5A5A5A5Au,
        "linear geometry fill without geometry: returns 0, geometry cells cleared, window, format, ids and address kept");
  Bad = Box1;
  Bad.Plan.Result = RKG_DISP_SCALE_REJ_LIMIT;
  Check(RkgDispCalcDeskLinearGeom(&Bad, &New) == 0u && New.DstRight == 0, "rejected scale plan: returns 0");
  Bad = Box1;
  Bad.SrcH = 0u;
  Check(RkgDispCalcDeskLinearGeom(&Bad, &New) == 0u && New.SrcRight == 0, "source height 0: returns 0");
  Check(RkgDispCalcDeskLinearGeom(&Box1, NULL) == 0u, "no input struct: returns 0");
}

// =====================================================================================================================
// DSP-SCAN-FLIP resume layout：休眠恢复写回上一次地址时按该口记下的布局选写法。
// 真实输入取开发板实测的第 3 版单平面翻页：源 1 → 端口 0、桌面 CLUSTER2、1920×1080、AFBC 总长 8 486 400，
// 段 2 地址 0xdf409000（docs/display/mpo/caps-check/testing.md）；固件帧缓冲取 0xe76e0000
// （docs/display/scanout/port0-takeover/testing.md）。
// 该口记录是 AFBC 时：写回上一次地址只写地址，写清单是 AFBC 三笔（MST、AFBCD_HDR_PTR、CFG_DONE）；
// 写固件帧缓冲按线性两笔（MST、CFG_DONE）。两条都走 RkgDispCalcBaseWriteTableLayout，恢复路径按它写。
// =====================================================================================================================
void
TestResumeLayout (void)
{
  RKG_DISP_BASE_WRITE T[4];

  Section("DSP-SCAN-FLIP resume layout");

  // 写回上一次地址：AFBC 三笔，MST 与 HDR_PTR 同值，提交位在最后
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 1u, 0xdf409000ull, T, 4u) == 3u &&
        T[0].Off == 0x1410u && T[0].Val == 0xdf409000u &&
        T[1].Off == 0x1458u && T[1].Val == 0xdf409000u &&
        T[2].Off == RKG_DISP_VOP2_CFG_DONE && T[2].Val == 0x00048004u,
        "resume AFBC: MST 0x1410 and HDR_PTR 0x1458 carry the last address, cfg_done 0x00048004 last");

  // 写固件帧缓冲：按线性两笔（固件帧缓冲是线性的），与起点逐笔相同
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 0u, 0xe76e0000ull, T, 4u) == 2u &&
        T[0].Off == 0x1410u && T[0].Val == 0xe76e0000u &&
        T[1].Off == RKG_DISP_VOP2_CFG_DONE && T[1].Val == 0x00048004u && T[2].Off == 0xAAAAAAAAu,
        "resume to the firmware framebuffer: linear two writes (MST 0x1410, cfg_done 0x00048004)");

  // 记录是线性时写回上一次地址也是两笔（与起点相同）
  Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 0u, 0xdf409000ull, NULL, 0u) == 2u,
        "resume with the port's layout recorded as linear: two writes");
}

// =====================================================================================================================
// DSP-MPO-AFBC desk open plan：绑定桌面、第一个口换窗与"在等"结束时按本口当前布局选表。
// 布局 × 宽高相等与否 × 端口逐格：当前布局是 AFBC 时，宽高都等于新几何才按 AFBC 表打开，否则等下一帧；
// 当前布局是线性（含未记录 0）时按线性表打开；端口 0、1 之外回 HOLD。
// 真实输入取开发板实测的两组几何：1920×1080（AFBC 总长 8 486 400、行距 7680）与 1366×768（AFBC 总长 4 293 120、
// 行距 5504），出处 docs/display/mpo/caps-check/testing.md 与 docs/display/mpo/cluster-afbc/testing.md。
// =====================================================================================================================
void
TestDeskOpenPlan (void)
{
  static const uint32_t kLayouts[] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  uint32_t              L;
  uint32_t              W;
  uint32_t              H;
  uint32_t              P;
  uint32_t              How;

  Section("DSP-MPO-AFBC desk open plan");

  Check(RKG_DISP_DESK_OPEN_COUNT == 3u, "three outputs: linear table / afbc table / hold until the next frame");

  // 布局 × 宽高相等与否 × 端口 0、1：逐格核结论
  for (L = 0u; L < (uint32_t)(sizeof(kLayouts) / sizeof(kLayouts[0])); L++) {
    for (W = 0u; W <= 1u; W++) {
      for (H = 0u; H <= 1u; H++) {
        for (P = 0u; P < 2u; P++) {
          uint32_t Expect;

          if (kLayouts[L] == 0u) {
            Expect = RKG_DISP_DESK_OPEN_LINEAR;
          } else if (kLayouts[L] == 1u && W != 0u && H != 0u) {
            Expect = RKG_DISP_DESK_OPEN_AFBC;
          } else {
            Expect = RKG_DISP_DESK_OPEN_HOLD;
          }
          How = RkgDispCalcDeskOpenPlan(kLayouts[L], W, H, P);
          Check(How == Expect, "layout %lu width_equal %lu height_equal %lu port %lu: %s",
                (ULONG)kLayouts[L], (ULONG)W, (ULONG)H, (ULONG)P, RkgDispCalcDeskOpenName(How));
        }
      }
    }
  }

  // 开发板的两个几何：AFBC 1920×1080 与 1366×768，两个口都按 AFBC 表打开
  Check(RkgDispCalcDeskOpenPlan(1u, 1u, 1u, RKG_DISP_PORT0) == RKG_DISP_DESK_OPEN_AFBC &&
        RkgDispCalcDeskOpenPlan(1u, 1u, 1u, RKG_DISP_PORT1) == RKG_DISP_DESK_OPEN_AFBC,
        "board 1920x1080 and 1366x768 AFBC with matching geometry: both ports open the afbc table");
  // 这两组几何的 AFBC 行距与总长（开发板实测）：1920×1080 = 7680 / 8 486 400，1366×768 = 5504 / 4 293 120
  Check(RkgDispCalcAfbcPitch(1920u) == 7680u && RkgDispCalcAfbcTotal(1920u, 1080u) == 8486400ull &&
        RkgDispCalcAfbcPitch(1366u) == 5504u && RkgDispCalcAfbcTotal(1366u, 768u) == 4293120ull,
        "board geometries: 1920x1080 afbc pitch 7680 total 8486400, 1366x768 afbc pitch 5504 total 4293120");
  Check(RkgDispCalcDeskOpenPlan(1u, 0u, 1u, RKG_DISP_PORT0) == RKG_DISP_DESK_OPEN_HOLD &&
        RkgDispCalcDeskOpenPlan(1u, 1u, 0u, RKG_DISP_PORT1) == RKG_DISP_DESK_OPEN_HOLD,
        "board AFBC with one dimension different: both ports hold the layer for the next frame");

  // 端口范围：0、1 之外不猜
  Check(RkgDispCalcDeskOpenPlan(1u, 1u, 1u, RKG_DISP_PORT_COUNT) == RKG_DISP_DESK_OPEN_HOLD &&
        RkgDispCalcDeskOpenPlan(0u, 1u, 1u, RKG_DISP_PORT_COUNT) == RKG_DISP_DESK_OPEN_HOLD &&
        RkgDispCalcDeskOpenPlan(1u, 1u, 1u, 0xFFFFFFFFu) == RKG_DISP_DESK_OPEN_HOLD,
        "port out of range: hold, not guessed as linear or afbc");

  // 未记录（0）按线性；不认识的布局值不猜
  Check(RkgDispCalcDeskOpenPlan(0u, 0u, 0u, RKG_DISP_PORT0) == RKG_DISP_DESK_OPEN_LINEAR &&
        RkgDispCalcDeskOpenPlan(0u, 0u, 0u, RKG_DISP_PORT1) == RKG_DISP_DESK_OPEN_LINEAR,
        "unrecorded layout 0 is linear, geometry does not matter");
  Check(RkgDispCalcDeskOpenPlan(2u, 1u, 1u, RKG_DISP_PORT0) == RKG_DISP_DESK_OPEN_HOLD &&
        RkgDispCalcDeskOpenPlan(0xFFFFFFFFu, 1u, 1u, RKG_DISP_PORT1) == RKG_DISP_DESK_OPEN_HOLD,
        "layout value 2 and 0xFFFFFFFF: hold, not guessed");

  // 英文名（日志用）
  Check(strcmp(RkgDispCalcDeskOpenName(RKG_DISP_DESK_OPEN_LINEAR), "open the linear table") == 0 &&
        strcmp(RkgDispCalcDeskOpenName(RKG_DISP_DESK_OPEN_AFBC), "open the afbc table") == 0 &&
        strcmp(RkgDispCalcDeskOpenName(RKG_DISP_DESK_OPEN_HOLD), "hold the layer until the next frame") == 0 &&
        strcmp(RkgDispCalcDeskOpenName(99u), "unknown") == 0,
        "open plan names: three outputs and unknown");
}

// =====================================================================================================================
// DSP-SCAN-FLIP flip refuse：判断表每一支的选支与记账（拒绝路径）。被测对象是纯函数 RkgDispCalcFlipBranch。
// =====================================================================================================================
// D108 的后一段：开机时第二个口的一笔模式切换。开发板实测：系统先按源 0 3840×2160（行距 15360）提交并绑定 CLUSTER1，
// 再按源 0 1920×1080（行距 7680）缩放到 3840×2160 提交；第二次提交时这个源还没有新模式的地址，窗口仍是旧几何。随后的
// 模式切换送来 0xd6a10000：写点拒绝行列出的四项（端口 1 < 2、地址非 0、< 4 GiB、页对齐）都满足，排不出来的是整张
// 线性表（窗口按 3840×2160 而缓冲行距 7680）。写点拒绝时第一项不满足的条件由 RkgDispCalcDeskWriteWhy 给（Cluster
// 表的那一项在 hosttest_mpo 的 M10 里核）。
void
TestFlipRebind (void)
{
  RKG_DISP_WRITE_WHY Why;
  static const uint32_t Ports[3] = { RKG_DISP_PORT0, RKG_DISP_PORT1, 2u };
  static const uint32_t Wins[6] = { 0u, RKG_DISP_WIN_CLUSTER1, RKG_DISP_WIN_ESMART0, RKG_DISP_WIN_CLUSTER2,
                                    RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_ESMART3 };
  static const uint32_t Layouts[3] = { 0u, 1u, 2u };
  static const uint64_t Pas[4] = { 0ull, 0xd6a10000ull, 0xd6a10800ull, RKG_DISP_PA_MAX };
  uint32_t a;
  uint32_t b;
  uint32_t c;
  uint32_t d;
  uint32_t Agree = 0u;
  uint32_t Total = 0u;

  // ---- 写点"只写地址"一支：开发板那一笔的四项都满足 ----
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0u, 0xd6a10000ull, &Why) == 0u &&
            Why.Field == NULL,
        "board input port 1 cluster1 linear pa 0xd6a10000: port, pa != 0, pa < 4 GiB and page alignment all hold");

  // 开发板实测的另外三笔：第一个口 CLUSTER2 上的 AFBC 主表面 0xdf409000、第二个口 CLUSTER1 上的 AFBC 主表面
  // 0xd6a10000、第一个口 ESMART2 的固件帧缓冲 0xe76e0000（线性），都满足。
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, 1u, 0xdf409000ull, &Why) == 0u &&
            Why.Field == NULL,
        "board input port 0 cluster2 afbc pa 0xdf409000: holds");
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 1u, 0xd6a10000ull, &Why) == 0u &&
            Why.Field == NULL,
        "board input port 1 cluster1 afbc pa 0xd6a10000: holds");
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 0u, 0xe76e0000ull, &Why) == 0u &&
            Why.Field == NULL,
        "board input port 0 esmart2 linear firmware framebuffer 0xe76e0000: holds");

  // ---- 逐项不满足：字段名、取值与界限 ----
  Check(RkgDispCalcDeskWriteWhy(2u, RKG_DISP_WIN_CLUSTER1, 0u, 0xd6a10000ull, &Why) == 1u &&
            strcmp(Why.Field, "port") == 0 && Why.Value == 2u && Why.HasLimit == 1u && Why.Limit == 2u,
        "port 2: field %s value %llu, needs %s %llu", Why.Field, (unsigned long long)Why.Value, Why.Need,
        (unsigned long long)Why.Limit);
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0u, 0ull, &Why) == 1u &&
            strcmp(Why.Field, "pa") == 0 && Why.Value == 0u && Why.HasLimit == 0u,
        "pa 0: field %s, needs %s", Why.Field, Why.Need);
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0u, RKG_DISP_PA_MAX, &Why) == 1u &&
            strcmp(Why.Field, "pa") == 0 && Why.Limit == RKG_DISP_PA_MAX,
        "pa 4 GiB: field %s, needs %s 0x%llx", Why.Field, Why.Need, (unsigned long long)Why.Limit);
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0u, 0xd6a10800ull, &Why) == 1u &&
            strcmp(Why.Field, "pa offset in its 4 KiB page") == 0 && Why.Value == 0x800u,
        "pa 0xd6a10800: field %s value 0x%llx", Why.Field, (unsigned long long)Why.Value);
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 2u, 0xd6a10000ull, &Why) == 1u &&
            strcmp(Why.Field, "layout") == 0 && Why.Value == 2u,
        "layout 2: field %s value %llu", Why.Field, (unsigned long long)Why.Value);
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, 1u, 0xd6a10000ull, &Why) == 1u &&
            strcmp(Why.Field, "desktop window for an afbc layout") == 0 && Why.Value == RKG_DISP_WIN_ESMART0,
        "afbc on esmart0: field %s value %llu", Why.Field, (unsigned long long)Why.Value);
  Check(RkgDispCalcDeskWriteWhy(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0xFFFFFFFFu, 0xd6a10000ull, &Why) == 1u &&
            strcmp(Why.Field, "layout") == 0 && Why.Value == 0xFFFFFFFFu,
        "the undefined layout value 0xffffffff: field %s value 0x%llx", Why.Field, (unsigned long long)Why.Value);
  Check(RkgDispCalcDeskWriteWhy(2u, 0u, 0u, 0ull, NULL) == 1u,
        "Why NULL: only the result");

  // ---- 与写点本身的判据逐格一致（3 端口 × 6 窗口 × 3 布局 × 4 地址） ----
  for (a = 0u; a < 3u; a++) {
    for (b = 0u; b < 6u; b++) {
      for (c = 0u; c < 3u; c++) {
        for (d = 0u; d < 4u; d++) {
          uint32_t Ok = (RkgDispCalcBaseWriteTableLayout(Ports[a], Wins[b], Layouts[c], Pas[d], NULL, 0u) != 0u) ? 1u : 0u;
          uint32_t Bad = RkgDispCalcDeskWriteWhy(Ports[a], Wins[b], Layouts[c], Pas[d], &Why);

          Total++;
          if (Ok == (Bad == 0u ? 1u : 0u) && (Bad == 0u) == (Why.Field == NULL)) {
            Agree++;
          }
        }
      }
    }
  }
  Check(Agree == Total && Total == 216u, "the reason agrees with the write point checks in %u of %u combinations",
        Agree, Total);
}

void
TestFlipRefuse (void)
{
  RKG_DISP_FLIP_BRANCH     Br;
  RKG_DISP_FLIP_BRANCH_IN  In;
  RKG_DISP_FLIP_RECORD     Rec;
  uint32_t                 i;
  uint32_t                 Bad;
  uint32_t                 Kind;
  uint32_t                 Kind2;
  uint32_t                 Writes;
  uint64_t                 Span;

  Section("DSP-SCAN-FLIP flip refuse");

  // ---- 开发板那组输入的整面与块内判据 ----
  Check(RkgDispCalcFlipSpan(T25_MODE_OK, T25_H_OK, T25_P_OK) == T25_SPAN,
        "board mode 1920x1080 pitch 7680: span %llu", (unsigned long long)T25_SPAN);

  // ---- 逐支：支号、返回码、Wrote、由谁报、记账，以及按 Wrote 跑出来的写入笔数 ----
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kT25) / sizeof(kT25[0])); i++) {
    const T25_CASE *C = &kT25[i];
    RKG_DISP_MODE_DESC Mode;

    memset(&In, 0, sizeof(In));
    Span = RkgDispCalcFlipSpan(C->Width, C->Height, C->Pitch);
    memset(&Mode, 0, sizeof(Mode));
    Mode.Width = C->Width;
    Mode.Height = C->Height;
    Mode.Pitch = C->Pitch;
    Mode.Format = C->Format;
    In.PortReady = C->PortReady;
    In.SegmentIsScanout = C->SegIs2;
    In.SegPresent = C->SegPresent;
    In.Span = Span;
    In.ModeOk = (RkgDispCalcDirectFlipMode(&Mode) != 0u) ? 1u : 0u;
    In.ConvertOk = C->ConvertOk;
    In.Check = C->Check;
    In.WriteOk = C->WriteOk;
    In.SlowTimeout = C->Slow;
    In.Forced = C->Forced;
    In.Wrote = C->Wrote;
    In.Addr = C->Addr;
    In.Pa = C->Pa;
    In.PresentId = C->PresentId;
    In.Targets = C->Targets;
    In.ReadyMask = C->Ready;
    memset(&Br, 0xEE, sizeof(Br));
    if (RkgDispCalcFlipBranch(&In, &Br) == 0u || Br.Branch != C->Branch || Br.Status != C->WantStatus ||
        Br.Wrote != C->WantWrote || Br.Refuse.ScanPa != C->WantPa || Br.Refuse.ScanPresentId != C->WantId ||
        Br.Refuse.Report != C->WantReport || Br.Refuse.ForceReport != C->WantForce ||
        Br.Refuse.Targets != C->Targets) {
      Bad++;
      printf("        %s: branch %u status %u wrote 0x%x pa 0x%llx id %llu report %u force %u (want %u/%u/%u/"
             "0x%llx/%llu/%u/%u)\n", C->Name, Br.Branch, Br.Status, Br.Wrote, (unsigned long long)Br.Refuse.ScanPa,
             (unsigned long long)Br.Refuse.ScanPresentId, Br.Refuse.Report, Br.Refuse.ForceReport, C->Branch,
             C->WantStatus, C->WantWrote, (unsigned long long)C->WantPa, (unsigned long long)C->WantId,
             C->WantReport, C->WantForce);
    }
    // 记账写到源记录的副本上：待确认清 0、已扫的地址/编号/提交号、ScanRefused 按 ForceReport。
    memset(&Rec, 0xEE, sizeof(Rec));
    Rec.PendingPa = T25_BUF_B;
    Rec.PendingPresentId = 99u;
    Rec.PendingSeq = 7;
    Rec.ScanPa = 0x1111000ull;
    Rec.ScanPresentId = 5u;
    Rec.ScanSeq = 6;
    Rec.ScanRefused = 0u;
    if (RkgDispCalcFlipRefuseApply(&Br.Refuse, 42, &Rec) == 0u || Rec.PendingPa != 0u || Rec.PendingPresentId != 0u ||
        Rec.PendingSeq != 42 || Rec.ScanPa != C->WantPa || Rec.ScanPresentId != C->WantId || Rec.ScanSeq != 42 ||
        Rec.ScanRefused != C->WantForce) {
      Bad++;
      printf("        %s: record pending %llx/%llu seq %d scan %llx/%llu seq %d refused %u\n", C->Name,
             (unsigned long long)Rec.PendingPa, (unsigned long long)Rec.PendingPresentId, Rec.PendingSeq,
             (unsigned long long)Rec.ScanPa, (unsigned long long)Rec.ScanPresentId, Rec.ScanSeq, Rec.ScanRefused);
    }
    // 写入计划：按结论里的 Wrote 真写一遍假 Mmio，笔数与期望不符就失败（某支的 Wrote 改错时这里先炸）。
    Writes = T25WrotePlan(Br.Wrote, C->Pa);
    if (Writes != C->WantBaseWrites || (uint32_t)gVop2WriteCount != C->WantBaseWrites) {
      Bad++;
      printf("        %s: wrote plan %u (%d on the fake mmio), want %u (Wrote 0x%x)\n", C->Name, Writes,
             (int)gVop2WriteCount, C->WantBaseWrites, Br.Wrote);
    }
  }
  Check(Bad == 0u, "all %u table rows: branch, status, Wrote, records and the write plan chosen by Wrote as documented "
        "(%u wrong)", (uint32_t)(sizeof(kT25) / sizeof(kT25[0])), Bad);

  // ---- 判据真的改变结论：把某一项取"通过"或取"不通过"，支号必须跟着变 ----
  memset(&In, 0, sizeof(In));
  In.PortReady = 1u; In.SegmentIsScanout = 1u; In.SegPresent = 1u; In.Span = T25_SPAN; In.ModeOk = 1u;
  In.ConvertOk = 1u; In.Check = RKG_DISP_FLIP_OK; In.WriteOk = 1u; In.Addr = T25_BUF_B; In.Pa = T25_BUF_B;
  In.PresentId = 1u; In.Targets = 0x1u; In.ReadyMask = 0x1u;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_OK,
        "all conditions pass: no refuse branch");
  In.PortReady = 0u;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_ROW5,
        "port not ready alone: row 5");
  In.PortReady = 1u; In.SegPresent = 0u;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_ROW7,
        "segment not present alone: row 7");
  In.SegPresent = 1u; In.ConvertOk = 0u; In.Check = RKG_DISP_FLIP_REJ_RANGE;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_ROW10,
        "conversion failed (block check also failing): row 10 wins, the table is judged in order");
  In.ConvertOk = 1u;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_ROW11,
        "conversion ok but the block check failed: row 11 (a different input from row 10)");
  In.Check = RKG_DISP_FLIP_OK; In.WriteOk = 0u; In.Wrote = RKG_DISP_FLIP_WROTE_SHADOW;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_ROW12 &&
            Br.Wrote == RKG_DISP_FLIP_WROTE_SHADOW,
        "write point refused with shadow writes: row 12 keeps the Wrote class");
  In.WriteOk = 1u; In.Wrote = 0u; In.SlowTimeout = 1u; In.Wrote = RKG_DISP_FLIP_WROTE_ADDR;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_SLOW,
        "slow-path timeout is its own branch (not row 12)");
  In.SlowTimeout = 0u; In.Forced = 1u;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_ROW13,
        "the switch refuses before every other condition: row 13");

  // ---- FlipRejectOnce 的 2、3 两支的命中判定（纯函数 RkgDispCalcFlipInject） ----
  // 命中判定本身只吃开关值、路径、Shadow、Issued 与已命中与否；命中之后按写点拒绝选支的那一例取开发板实测：
  // 1920×1080、行距 7680、块基址 0xDEC20000、下一块 0xDF409000、present id 1。
  Check(RkgDispCalcFlipInject(0u, RKG_DISP_FLIP_PATH_PERFRAME, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_NONE &&
            RkgDispCalcFlipInject(1u, RKG_DISP_FLIP_PATH_PERFRAME, 1u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE &&
            RkgDispCalcFlipInject(4u, RKG_DISP_FLIP_PATH_SLOW, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
        "switch 0, 1 and other non-zero values inject nothing here (value 1 is handled at the entry)");
  // 入口一支：值 1 与其它不是 2、3 的非 0 值只在入口命中，2、3 与 0 在入口不命中，命中过之后都不命中。
  Check(RkgDispCalcFlipInject(1u, RKG_DISP_FLIP_PATH_ENTRY, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_ENTRY &&
            RkgDispCalcFlipInject(4u, RKG_DISP_FLIP_PATH_ENTRY, 1u, 1u, 0u) == RKG_DISP_FLIP_INJECT_ENTRY &&
            RkgDispCalcFlipInject(0xFFFFFFFFu, RKG_DISP_FLIP_PATH_ENTRY, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_ENTRY,
        "values 1, 4 and 0xffffffff hit at the entry");
  Check(RkgDispCalcFlipInject(0u, RKG_DISP_FLIP_PATH_ENTRY, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_NONE &&
            RkgDispCalcFlipInject(2u, RKG_DISP_FLIP_PATH_ENTRY, 1u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE &&
            RkgDispCalcFlipInject(3u, RKG_DISP_FLIP_PATH_ENTRY, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
        "values 0, 2 and 3 do not hit at the entry");
  Check(RkgDispCalcFlipInject(1u, RKG_DISP_FLIP_PATH_ENTRY, 0u, 0u, 1u) == RKG_DISP_FLIP_INJECT_NONE &&
            RkgDispCalcFlipInject(1u, RKG_DISP_FLIP_PATH_SLOW, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
        "value 1 after it hit once, and value 1 on the slow path: no hit");
  Check(RkgDispCalcFlipInject(2u, RKG_DISP_FLIP_PATH_PERFRAME, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
        "value 2: a per-frame flip with nothing in the shadow set and no earlier port written does not hit");
  Check(RkgDispCalcFlipInject(2u, RKG_DISP_FLIP_PATH_PERFRAME, 1u, 0u, 0u) == RKG_DISP_FLIP_INJECT_PERFRAME &&
            RkgDispCalcFlipInject(2u, RKG_DISP_FLIP_PATH_PERFRAME, 0u, 1u, 0u) == RKG_DISP_FLIP_INJECT_PERFRAME &&
            RkgDispCalcFlipInject(2u, RKG_DISP_FLIP_PATH_PERFRAME, 1u, 1u, 0u) == RKG_DISP_FLIP_INJECT_PERFRAME,
        "value 2: hits at the base write point when the shadow set already holds overlay writes or an earlier port "
        "was written");
  Check(RkgDispCalcFlipInject(2u, RKG_DISP_FLIP_PATH_SLOW, 1u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
        "value 2: never hits the slow path");
  Check(RkgDispCalcFlipInject(3u, RKG_DISP_FLIP_PATH_SLOW, 0u, 0u, 0u) == RKG_DISP_FLIP_INJECT_SLOW &&
            RkgDispCalcFlipInject(3u, RKG_DISP_FLIP_PATH_PERFRAME, 1u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
        "value 3: hits the slow path only, not the per-frame path");
  Check(RkgDispCalcFlipInject(2u, RKG_DISP_FLIP_PATH_PERFRAME, 1u, 1u, 1u) == RKG_DISP_FLIP_INJECT_NONE &&
            RkgDispCalcFlipInject(3u, RKG_DISP_FLIP_PATH_SLOW, 0u, 0u, 1u) == RKG_DISP_FLIP_INJECT_NONE,
        "both values: after the compare-exchange recorded a hit (Done 1) nothing hits again");

  // ---- 值 3 还要本口写点之前的扫描地址能回写（纯函数 RkgDispCalcFlipInjectSlow） ----
  // 开发板实测：重启 GPU 设备之后没有一笔慢路径翻页（桌面全走第 3 版设扫描地址）；开机有 8 笔慢路径翻页，前两笔都是
  // 源 0 写第二个口的 0xD6A10000，第一笔之前这个口的桌面窗口（CLUSTER1）还没绑定。旧地址取复位值 0 与这个开发板实测
  // 地址，按写点回写的同一个判据（第二个口、CLUSTER1、线性 0 与 AFBC 1）核。
  {
    static const uint64_t kBootOld[4] = { 0x0ull, 0xD6A10000ull, 0xD6A10000ull, 0xD6A10000ull };
    uint32_t              Layout;
    uint32_t              UsableBad = 0;
    uint32_t              Done = 0;
    uint32_t              Hits = 0;
    uint32_t              HitAt = 0xFFFFFFFFu;

    for (Layout = 0; Layout < 2u; Layout++) {
      if (RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, Layout, 0x0ull, NULL, 0u) != 0u ||
          RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, Layout, 0xD6A10000ull, NULL, 0u) == 0u) {
        UsableBad++;
      }
    }
    Check(UsableBad == 0u, "rollback target check on port 1 CLUSTER1, linear and afbc: 0 (reset value) is not usable, "
          "the board's 0xD6A10000 is (mismatches %u)", UsableBad);
    Check(RkgDispCalcFlipInjectSlow(3u, 0u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
          "value 3, old scan address not usable: not injected, the rollback could not be exercised");
    Check(RkgDispCalcFlipInjectSlow(3u, 1u, 0u) == RKG_DISP_FLIP_INJECT_SLOW,
          "value 3, old scan address usable: injected as a slow-path timeout");
    Check(RkgDispCalcFlipInjectSlow(3u, 1u, 1u) == RKG_DISP_FLIP_INJECT_NONE,
          "value 3 after the hit (Done 1): not injected again");
    Check(RkgDispCalcFlipInjectSlow(0u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE &&
              RkgDispCalcFlipInjectSlow(1u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE &&
              RkgDispCalcFlipInjectSlow(2u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE &&
              RkgDispCalcFlipInjectSlow(4u, 1u, 0u) == RKG_DISP_FLIP_INJECT_NONE,
          "switch 0, 1, 2 and 4 never inject at the slow-path write point");
    // 开机的前四笔慢路径翻页（第二个口）逐笔过一遍：第一笔旧地址 0 跳过，第二笔命中，之后已命中不再命中。
    for (i = 0; i < 4u; i++) {
      uint32_t Usable = (RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0u, kBootOld[i], NULL,
                                                         0u) != 0u) ? 1u : 0u;

      if (RkgDispCalcFlipInjectSlow(3u, Usable, Done) == RKG_DISP_FLIP_INJECT_SLOW) {
        Done = 1u;
        Hits++;
        HitAt = i;
      }
    }
    Check(Hits == 1u && HitAt == 1u, "boot sequence 0, 0xD6A10000 x3 with value 3: exactly one hit, on the second "
          "slow-path flip (hits %u, at %u)", Hits, HitAt);
  }
  // 命中之后按写点拒绝选支：开发板那组输入（段 2 地址 0xDF409000、present id 1、目标 0x1）落到第 12 支，
  // Wrote 是影子集与前一个口，记账的地址与编号就是这一笔。
  memset(&In, 0, sizeof(In));
  In.PortReady = 1u; In.SegmentIsScanout = 1u; In.SegPresent = 1u; In.Span = T25_SPAN; In.ModeOk = 1u;
  In.ConvertOk = 1u; In.Check = RKG_DISP_FLIP_OK; In.WriteOk = 0u;
  In.Wrote = RKG_DISP_FLIP_WROTE_SHADOW | RKG_DISP_FLIP_WROTE_PRIOR;
  In.Addr = T25_BUF_B; In.Pa = T25_BUF_B; In.PresentId = 1u; In.Targets = 0x1u; In.ReadyMask = 0x1u;
  Check(RkgDispCalcFlipBranch(&In, &Br) == 1u && Br.Branch == RKG_DISP_FLIP_BRANCH_ROW12 &&
            Br.Wrote == (RKG_DISP_FLIP_WROTE_SHADOW | RKG_DISP_FLIP_WROTE_PRIOR) &&
            Br.Refuse.ScanPa == T25_BUF_B && Br.Refuse.ScanPresentId == 1u,
        "value 2 hit: row 12 with the shadow and prior bits, the board's next buffer 0xDF409000 and present id 1 "
        "recorded as scanned");

  // ---- 写点的实际笔数：好地址两笔、坏地址零笔（计数器本身也核） ----
  Vop2Reset();
  Check(BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, T25_BUF_B) == 2u &&
            gVop2WriteCount == 2 && gVop2Writes[0].Val == 0xDF409000u,
        "the board's next buffer writes the mst and cfg_done (the counter really counts)");
  Vop2Reset();
  Check(BaseEmit(&gVop2Fake, NULL, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, T25_BUF_B + 0x800ull) == 0u &&
            gVop2WriteCount == 0,
        "the unaligned address of row 12 writes 0 registers on the fake mmio");

  // ---- 完成报一次：改报的通知类型，同一份记录第二次报的内容不变 ----
  Kind = RkgDispCalcVsyncKind(1u, 1u, 0u, 0u);
  Check(Kind == RKG_DISP_VSYNC_MPO2, "board refused flip (present id 1, nothing pending): type 10, the item's layer 0 "
        "id 1 completes it even with address 0");
  Kind2 = RkgDispCalcVsyncKind(1u, 1u, 0u, 0u);
  Check(Kind2 == Kind, "the same record two vertical syncs later: the same notification type, no new id (%u)", Kind2);
  Check(RkgDispCalcVsyncKind(1u, 0u, 0u, 0u) == RKG_DISP_VSYNC_CRTC,
        "a refused plain flip (present id 0): type 3, the address completes it");
  Check(RkgDispCalcVsyncKind(1u, 1u, T25_BUF_B, 0u) == RKG_DISP_VSYNC_CRTC,
        "a plain flip waiting for confirmation still reports type 3 (the refused record does not steal it)");

  // ---- 已写进去的笔的四种说法与三种由谁报 ----
  Check(strcmp(RkgDispCalcFlipWroteName(RKG_DISP_FLIP_WROTE_NONE), "no register written") == 0,
        "pre-check branches: no register written");
  Check(strstr(RkgDispCalcFlipWroteName(RKG_DISP_FLIP_WROTE_ADDR), "scan address of this port was written") != NULL,
        "slow-path timeout: the scan address had been written");
  Check(strstr(RkgDispCalcFlipWroteName(RKG_DISP_FLIP_WROTE_SHADOW), "shadow set") != NULL,
        "write-point reject with overlay writes: the shadow set already holds them");
  Check(strstr(RkgDispCalcFlipWroteName(RKG_DISP_FLIP_WROTE_PRIOR), "earlier port of this call") != NULL,
        "write-point reject after the first port: the earlier port was written");
  Check(strstr(RkgDispCalcFlipWroteName(RKG_DISP_FLIP_WROTE_SHADOW | RKG_DISP_FLIP_WROTE_PRIOR), "shadow set") != NULL &&
            strstr(RkgDispCalcFlipWroteName(RKG_DISP_FLIP_WROTE_ADDR | RKG_DISP_FLIP_WROTE_PRIOR),
                   "earlier port") != NULL,
        "combinations describe both");
  Check(RkgDispCalcFlipWroteName(0x40u) != NULL, "an unknown bit still prints a sentence");
  Check(strcmp(RkgDispCalcFlipRefuseName(RKG_DISP_FLIP_REFUSE_NOW),
               "reported once by the next vertical sync of the running port") == 0 &&
            strcmp(RkgDispCalcFlipRefuseName(RKG_DISP_FLIP_REFUSE_WAIT),
                   "the target port has no vertical sync yet (not lit), its first vertical sync after it lights up "
                   "reports it") == 0 &&
            strcmp(RkgDispCalcFlipRefuseName(RKG_DISP_FLIP_REFUSE_NONE),
                   "no target is fed by this source, nothing reports it (the same as a flip ignored)") == 0,
        "the three routes have their documented sentences");
  Check(RkgDispCalcFlipRefuseName(0xFFFFFFFFu) != NULL, "an unknown route still prints a sentence");

  // ---- 入参边界 ----
  Check(RkgDispCalcFlipBranch(NULL, &Br) == 0u && RkgDispCalcFlipBranch(&In, NULL) == 0u,
        "a null branch input or output is refused (0), no crash");
  // 被接受、不等读回确认就记成已扫的四种情形（端口 1 窗口停在旧提交、降级、慢路径读回已确认、只扫固件帧缓冲）
  // 都经 RkgDispCalcFlipAcceptPlan 与同一个写回：待确认两项清 0、PendingSeq 与 ScanSeq 都是本次提交号、ScanRefused 清 0
  // （上一笔被拒时置过的 1 也清掉）。地址取开发板实测的第二个口桌面 0xd6a10000，编号 1234，提交号 42。
  {
    RKG_DISP_FLIP_REFUSE Acc;
    static const char *const Cases[] = { "port 1 window on an earlier commit", "downgrade", "slow path confirmed",
                                         "firmware framebuffer only" };
    uint32_t AccBad = 0u;
    uint32_t K;

    for (K = 0u; K < 4u; K++) {
      memset(&Rec, 0xEE, sizeof(Rec));
      Rec.PendingPa = 0xd6a00000ull;
      Rec.PendingPresentId = 77u;
      Rec.PendingSeq = 7;
      Rec.ScanRefused = 1u;
      if (RkgDispCalcFlipAcceptPlan(0xd6a10000ull, 1234u, 0x2u, &Acc) == 0u ||
          RkgDispCalcFlipRefuseApply(&Acc, 42, &Rec) == 0u || Rec.PendingPa != 0u || Rec.PendingPresentId != 0u ||
          Rec.PendingSeq != 42 || Rec.ScanPa != 0xd6a10000ull || Rec.ScanPresentId != 1234u || Rec.ScanSeq != 42 ||
          Rec.ScanRefused != 0u || Acc.Targets != 0x2u) {
        AccBad++;
        printf("        accepted (%s): record pending %llx seq %d scan %llx/%llu seq %d refused %u\n", Cases[K],
               (unsigned long long)Rec.PendingPa, Rec.PendingSeq, (unsigned long long)Rec.ScanPa,
               (unsigned long long)Rec.ScanPresentId, Rec.ScanSeq, Rec.ScanRefused);
      }
    }
    Check(AccBad == 0u && RkgDispCalcFlipAcceptPlan(1u, 2u, 3u, NULL) == 0u,
          "the four accepted-and-recorded-as-scanned cases share one plan: pending cleared, both sequences 42, "
          "scan refused cleared");
  }
  Check(RkgDispCalcFlipRefuse(NULL, NULL) == 0u && RkgDispCalcFlipRefuseApply(NULL, 1, &Rec) == 0u &&
            RkgDispCalcFlipRefuseApply(&Br.Refuse, 1, NULL) == 0u,
        "null refuse/record inputs are refused (0), no crash");
}

// =====================================================================================================================
// DSP-SCAN-FLIP port1 window description：第二个口的窗口描述在提交 VidPn 时记下（几何与所属提交号，dispout_vidpn.c 的
// RkgDispPort1DeskWant），翻页按 RkgDispCalcDeskFlipPlan 消费，与第一个口同一个判定。描述记下之后，上一次提交的缓冲
// （宽高不同）与更早提交的翻页都不动窗口；送来这次提交、宽高等于描述的缓冲时整张表与地址同一笔 CFG_DONE。
// 真实输入（开发板实测）：开机时系统先按源 0 3840×2160（行距 15360）提交 #1，再按 1920×1080（行距 7680）缩放到
// 3840×2160 提交 #2；第二次提交之后的第一笔模式切换仍送来 3840×2160 的旧主表面，之后才是 1920×1080 的新主表面。
// 第一个口取第 55 包的两次切换：提交 #4 的 1280×720 行距 5120、提交 #5 的 1920×1080 行距 7680。提交号回绕一格取
// 0x7FFFFFFF 之后的 0x80000000。
// =====================================================================================================================
void
TestPort1DeskWant (void)
{
  static const struct {
    RKG_DISP_DESKFLIP_IN In;
    uint32_t             Want;
    uint32_t             WantWhy;
    const char          *What;
  } Cases[] = {
    { { 1920u, 1080u, 2, 2, 0u, 3840u, 2160u, 15360u, 15360ull * 2160u, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SIZE,
      "board boot: description 1920x1080 of commit #2, the mode switch still brings the 3840x2160 buffer: held" },
    { { 1920u, 1080u, 2, 2, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "board boot: the 1920x1080 pitch 7680 buffer of commit #2 writes the whole table" },
    { { 1920u, 1080u, 2, 1, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SEQ, "a flip that still carries commit #1 under the description of commit #2: held" },
    { { 1920u, 1080u, 3, 3, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "commit #3 keeps the geometry: the description is recorded again, the next flip writes" },
    { { 1920u, 1080u, 3, 4, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "a flip of a later commit with the same size: written" },
    { { 3840u, 2160u, 1, 1, 0u, 3840u, 2160u, 15360u, 15360ull * 2160u, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "board boot: commit #1 3840x2160 pitch 15360 is written by its own flips" },
    { { 1920u, 1080u, 0x7FFFFFFF, (int32_t)0x80000000u, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u },
      RKG_DISP_DESKFLIP_TABLE, RKG_DISP_DESKFLIP_R_OK, "commit numbers across the wrap: the later commit is written" },
    { { 1920u, 1080u, (int32_t)0x80000000u, 0x7FFFFFFF, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u },
      RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_SEQ, "commit numbers across the wrap: the earlier commit is held" },
    { { 1280u, 720u, 4, 4, 0u, 1280u, 720u, 5120u, 5120ull * 720u, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "board package 55: port 0 commit #4 1280x720 pitch 5120 is written" },
    { { 1280u, 720u, 4, 4, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SIZE, "board package 55: the 1920x1080 buffer under the 1280x720 description is held" },
    { { 1920u, 1080u, 5, 5, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "board package 55: port 0 commit #5 1920x1080 pitch 7680 is written" },
  };
  uint32_t i;
  uint32_t Why;
  uint32_t Got;

  Section("DSP-SCAN-FLIP port1 window description");
  for (i = 0u; i < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); i++) {
    Why = 0xEEu;
    Got = RkgDispCalcDeskFlipPlan(&Cases[i].In, &Why);
    Check(Got == Cases[i].Want && Why == Cases[i].WantWhy, "%s (got %u why %u, want %u why %u)", Cases[i].What, Got, Why,
          Cases[i].Want, Cases[i].WantWhy);
    Check(RkgDispCalcDeskFlipPlan(&Cases[i].In, NULL) == Cases[i].Want, "%s: the same plan without the reason output",
          Cases[i].What);
  }
  // 描述的窗口记录：提交时按这一份打包，翻页按它解出宽高。
  Check(RkgDispCalcPort0WinPack(1280u, 720u, 5120u) == 0x0000140002D00500ull &&
            RkgDispCalcPort0WinPack(1920u, 1080u, 7680u) == 0x00001E0004380780ull,
        "board windows: 1280x720 pitch 5120 and 1920x1080 pitch 7680 pack as recorded");
}

// =====================================================================================================================
// 第一个口桌面窗口在一笔翻页里的写法（RkgDispCalcDeskFlipPlan）：窗口只有一份待写描述，翻页是唯一的写点。配得上描述的
// 缓冲写整张表（与地址同一笔 CFG_DONE），配不上的不动窗口并给原因；窗口不知道时只写地址（线性）。
// 真实输入取开发板实测：桌面窗口 CLUSTER2 上的 AFBC 主表面（格式 21），提交 #2 把源换成 1280×720 行距 5120，随后的
// 新主表面是 1280×720 的 AFBC 分配（按页取整 0x393000 字节）；再提交回 1920×1080 行距 7680，主表面是 1920×1080 的 AFBC
// 分配（按页取整 0x818000）；Pixio 的 4K60 窗口 3840×2160 行距 15360，固件 1080p 帧缓冲 1920×1080 行距 7680。
// =====================================================================================================================
static RKG_DISP_DESKFLIP_IN
P0FlipIn (uint32_t WinW, uint32_t WinH, int32_t WantSeq, int32_t CommitSeq, uint32_t Layout, uint32_t BufW, uint32_t BufH,
       uint32_t Pitch, uint64_t Len, uint32_t Cluster)
{
  RKG_DISP_DESKFLIP_IN In;

  memset(&In, 0, sizeof(In));
  In.WinW = WinW;
  In.WinH = WinH;
  In.WantSeq = WantSeq;
  In.CommitSeq = CommitSeq;
  In.Layout = Layout;
  In.BufW = BufW;
  In.BufH = BufH;
  In.Pitch = Pitch;
  In.Len = Len;
  In.Cluster = Cluster;
  return In;
}

void
TestPort0FlipPlan (void)
{
  static const struct {
    RKG_DISP_DESKFLIP_IN In;
    uint32_t           Want;
    uint32_t           WantWhy;
    const char        *What;
  } Cases[] = {
    // 开发板实测：只换窗口（时序 1920×1080 不变）提交 #2 的 1280×720 AFBC 新主表面，窗口 CLUSTER2。
    { { 1280u, 720u, 2, 2, 1u, 1280u, 720u, 5120u, 0x393000ull, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE, RKG_DISP_DESKFLIP_R_OK,
      "board: commit #2 1280x720 afbc main surface on cluster2 writes the whole table" },
    // 同一份描述，提交之前那一块 1920×1080 的 AFBC 主表面（提交 #1）先到：不动窗口。
    { { 1280u, 720u, 2, 1, 1u, 1920u, 1080u, 7680u, 0x818000ull, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_SEQ,
      "board: the 1920x1080 buffer of commit #1 before the new one: window untouched (earlier commit)" },
    // 提交回 1920×1080：新主表面 1920×1080 AFBC 分配 0x818000。
    { { 1920u, 1080u, 3, 3, 1u, 1920u, 1080u, 7680u, 0x818000ull, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE, RKG_DISP_DESKFLIP_R_OK,
      "board: commit #3 back to 1920x1080 afbc writes the whole table" },
    // 同一提交号里还有 1280×720 的旧缓冲：宽高不等于描述。
    { { 1920u, 1080u, 3, 3, 1u, 1280u, 720u, 5120u, 0x393000ull, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_SIZE,
      "a 1280x720 buffer under the 1920x1080 description: window untouched (size)" },
    // Pixio 4K60 换模式：新主表面 3840×2160 线性行距 15360（33 177 600 字节）。
    { { 3840u, 2160u, 5, 5, 0u, 3840u, 2160u, 15360u, 15360ull * 2160u, 0u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "board: pixio 4k60 mode set, the 3840x2160 linear main surface opens the window" },
    // 4K 窗口下先到的 1080p 缓冲（换模式之前的主表面，提交号更早）：窗口保持关着，不越界读。
    { { 3840u, 2160u, 5, 4, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SEQ, "board: a 1080p buffer of the earlier commit under the 4k window: held, no overread" },
    // 同提交号的 1080p 缓冲（提交号对上而宽高不对）：同样不写。
    { { 3840u, 2160u, 5, 5, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SIZE, "a 1080p buffer of the same commit under the 4k window: held (size)" },
    // 新缓冲比当前窗口短：行距按分配对齐到 7936 时长度够，行距小于一行像素或长度不够时不写。
    { { 1920u, 1080u, 7, 7, 0u, 1920u, 1080u, 7936u, 7936ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "a 1920x1080 linear buffer with pitch 7936: the table takes the buffer's own pitch" },
    { { 1920u, 1080u, 7, 7, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u - 1u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SHORT, "a buffer one byte shorter than pitch x height: held (short)" },
    { { 1920u, 1080u, 7, 7, 0u, 1920u, 1080u, 7676u, 7676ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SHORT, "a pitch below 1920 x 4 bytes: held (short)" },
    { { 1920u, 1080u, 7, 7, 1u, 1920u, 1080u, 7680u, 0u, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_SHORT,
      "an afbc buffer without a length: held (short)" },
    // AFBC 缓冲而桌面窗口是 ESMART2（没有 AFBC 解码器）。
    { { 1920u, 1080u, 7, 7, 1u, 1920u, 1080u, 7680u, 0x818000ull, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_ESMART, "an afbc buffer on esmart2: held (no afbc decoder)" },
    // 布局值不认识。
    { { 1920u, 1080u, 7, 7, 2u, 1920u, 1080u, 7680u, 7680ull * 1080u, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_LAYOUT, "an unknown layout value 2: held" },
    // 窗口不知道（FirstPortModeset 为 0，或接管时没读到窗口）：线性只写地址，AFBC 不写。
    { { 0u, 0u, 0, 1, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_ADDR, RKG_DISP_DESKFLIP_R_OK,
      "window not known, linear buffer: address only" },
    { { 0u, 1080u, 0, 1, 1u, 1920u, 1080u, 7680u, 0x818000ull, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_LAYOUT,
      "window not known, afbc buffer: held" },
    // 描述的提交号为 0（按快照写回、接管时按读回的窗口 1:1）：不限提交号，宽高对上的固件尺寸缓冲写整张表。
    { { 1920u, 1080u, 0, 9, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "description of the restored firmware window (no commit number): a 1080p buffer is written" },
    { { 1920u, 1080u, 0, 9, 0u, 3840u, 2160u, 15360u, 15360ull * 2160u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SIZE, "after the write back the requested 4k buffer stays off the firmware window (size)" },
    // 提交号回绕：描述 0x7FFFFFFF，下一次提交是负数，按有符号差算更晚。
    { { 1920u, 1080u, 0x7FFFFFFF, (int32_t)0x80000000u, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u },
      RKG_DISP_DESKFLIP_TABLE, RKG_DISP_DESKFLIP_R_OK, "commit number wrap: the next commit after 0x7fffffff is later" },
    { { 1920u, 1080u, (int32_t)0x80000000u, 0x7FFFFFFF, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u },
      RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_SEQ, "commit number wrap: 0x7fffffff is before 0x80000000" },
  };
  RKG_DISP_DESKFLIP_IN In;
  uint32_t           i;
  uint32_t           Why;
  uint32_t           Got;
  uint32_t           Bad = 0u;

  Section("DSP-SCAN-FLIP port0 flip plan");
  for (i = 0u; i < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); i++) {
    Why = 0xEEu;
    Got = RkgDispCalcDeskFlipPlan(&Cases[i].In, &Why);
    Check(Got == Cases[i].Want && Why == Cases[i].WantWhy, "%s (got %u why %u, want %u why %u)", Cases[i].What, Got, Why,
          Cases[i].Want, Cases[i].WantWhy);
    // 同一输入不给原因出参时结论相同。
    Check(RkgDispCalcDeskFlipPlan(&Cases[i].In, NULL) == Cases[i].Want, "%s: the same plan without the reason output",
          Cases[i].What);
  }
  Why = 0xEEu;
  Check(RkgDispCalcDeskFlipPlan(NULL, &Why) == RKG_DISP_DESKFLIP_HOLD && Why == RKG_DISP_DESKFLIP_R_LAYOUT,
        "no input: held with the layout reason");
  // 每个原因都有一句日志用词，越界的原因按未知写。
  for (i = 0u; i < RKG_DISP_DESKFLIP_R_COUNT; i++) {
    const char *Name = RkgDispCalcDeskFlipWhyName(i);

    if (Name == NULL || strcmp(Name, "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u && strcmp(RkgDispCalcDeskFlipWhyName(RKG_DISP_DESKFLIP_R_COUNT), "unknown") == 0,
        "every hold reason has a log phrase, an out-of-range reason reads unknown");
  // 已知窗口 1920×1080、描述提交号 10 下逐格核对：提交号（8～11）、布局（线性、AFBC）、宽高（对、不对）、长度两档与
  // 桌面窗口（Cluster、Esmart）的 128 种组合。判定次序按纯函数的注释独立写一遍：更早的提交、Esmart 上的 AFBC、宽高
  // 不等，三者都不成立时写整张表；已知窗口下永远不会只写地址。
  for (i = 0u; i < 128u; i++) {
    uint32_t WantPlan = RKG_DISP_DESKFLIP_TABLE;
    uint32_t WantWhy2 = RKG_DISP_DESKFLIP_R_OK;

    In = P0FlipIn(1920u, 1080u, 10, (int32_t)(8u + (i & 3u)), (i >> 2) & 1u, ((i >> 3) & 1u) ? 1280u : 1920u,
               ((i >> 4) & 1u) ? 720u : 1080u, 7680u, ((i >> 5) & 1u) ? 0x818000ull : 7680ull * 1080u,
               ((i >> 6) & 1u) ? 0u : 1u);
    if (In.CommitSeq < 10) {
      WantPlan = RKG_DISP_DESKFLIP_HOLD;
      WantWhy2 = RKG_DISP_DESKFLIP_R_SEQ;
    } else if (In.Layout == 1u && In.Cluster == 0u) {
      WantPlan = RKG_DISP_DESKFLIP_HOLD;
      WantWhy2 = RKG_DISP_DESKFLIP_R_ESMART;
    } else if (In.BufW != 1920u || In.BufH != 1080u) {
      WantPlan = RKG_DISP_DESKFLIP_HOLD;
      WantWhy2 = RKG_DISP_DESKFLIP_R_SIZE;
    }
    Why = 0xEEu;
    Got = RkgDispCalcDeskFlipPlan(&In, &Why);
    Check(Got == WantPlan && Why == WantWhy2, "combination %u (commit #%d, layout %u, buffer %ux%u, length %llu, %s): "
          "got %u why %u, want %u why %u", i, In.CommitSeq, In.Layout, In.BufW, In.BufH, (unsigned long long)In.Len,
          (In.Cluster != 0u) ? "cluster" : "esmart", Got, Why, WantPlan, WantWhy2);
  }
}

// =====================================================================================================================
// DSP-SCAN-FLIP port1 flip plan：第二个口与第一个口同一个选写法（RkgDispCalcDeskFlipPlan），每帧写整张窗口表。
// 第二个口的描述是提交时记下的窗口记录（Port1Win）与提交号（Port1WantSeq，提交号的判定见 D128）；这里的几格
// 提交号取 0（不限）。没绑桌面时窗口记录不用（WinW = 0），线性缓冲只写地址。
// 真实输入（开发板实测）：第二个口 720×480@60 的主表面 "std alloc … 720x480 fmt 21 pitch 3072"（D78 一节）；
// 第二个口源 1920×1080 行距 7680 缩放到目标 1 的 3840×2160（D126 续一节）；1920×1080 AFBC 总长 8 486 400 = 0x817E00，
// 分配向页取整为 0x818000（D138 一节）。桌面窗口缺省是 ESMART0，开关 DeskCluster bit1 为 1 时是 CLUSTER1。
// 布局取 SDK 之外的未定值 0xFFFFFFFF 一例（驱动的分配记录只填 0 或 1，其余值一律按"不认识"处理）。
// =====================================================================================================================
void
TestPort1FlipPlan (void)
{
  static const struct {
    RKG_DISP_DESKFLIP_IN In;
    uint32_t             Want;
    uint32_t             WantWhy;
    const char          *What;
  } Cases[] = {
    { { 720u, 480u, 0, 2, 0u, 720u, 480u, 3072u, 3072ull * 480u, 0u, 0u }, RKG_DISP_DESKFLIP_TABLE, RKG_DISP_DESKFLIP_R_OK,
      "board: port 1 720x480 pitch 3072 on esmart0 writes the whole table every flip" },
    { { 1920u, 1080u, 0, 3, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "board: port 1 source 1920x1080 scaled to 3840x2160 writes the whole table" },
    { { 1920u, 1080u, 0, 1, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "no description commit number: commit #1 is written" },
    { { 1920u, 1080u, 0, (int32_t)0x80000000u, 0u, 1920u, 1080u, 7680u, 7680ull * 1080u, 0u, 0u },
      RKG_DISP_DESKFLIP_TABLE, RKG_DISP_DESKFLIP_R_OK, "no description commit number: a negative commit number is written" },
    { { 720u, 480u, 0, 2, 0u, 720u, 480u, 2880u, 2880ull * 480u, 0u, 0u }, RKG_DISP_DESKFLIP_TABLE, RKG_DISP_DESKFLIP_R_OK,
      "a 720x480 buffer with pitch 2880 (exactly one row): the table takes pitch 2880" },
    { { 720u, 480u, 0, 2, 0u, 720u, 480u, 2876u, 2876ull * 480u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_SHORT,
      "a pitch below 720 x 4 bytes: held (short)" },
    { { 720u, 480u, 0, 2, 0u, 720u, 480u, 3072u, 3072ull * 480u - 1u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SHORT, "a buffer one byte shorter than 3072 x 480: held (short)" },
    { { 1920u, 1080u, 0, 4, 0u, 3840u, 2160u, 15360u, 15360ull * 2160u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_SIZE, "a 3840x2160 buffer under the 1920x1080 window record: held until a buffer of that size comes" },
    { { 1920u, 1080u, 0, 4, 1u, 1920u, 1080u, 7680u, 0x818000ull, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_ESMART, "board: a 1920x1080 afbc buffer on esmart0: held (no afbc decoder)" },
    { { 1920u, 1080u, 0, 4, 1u, 1920u, 1080u, 7680u, 0x818000ull, 1u, 0u }, RKG_DISP_DESKFLIP_TABLE,
      RKG_DISP_DESKFLIP_R_OK, "board: the same afbc buffer on cluster1 writes the whole afbc table" },
    { { 1920u, 1080u, 0, 4, 1u, 1920u, 1080u, 7680u, 0u, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_SHORT,
      "an afbc buffer without a length on cluster1: held (short)" },
    { { 0u, 0u, 0, 2, 0u, 720u, 480u, 3072u, 3072ull * 480u, 0u, 0u }, RKG_DISP_DESKFLIP_ADDR, RKG_DISP_DESKFLIP_R_OK,
      "desktop not bound yet, linear buffer: address only, the bind opens the window" },
    { { 0u, 0u, 0, 2, 1u, 1920u, 1080u, 7680u, 0x818000ull, 1u, 0u }, RKG_DISP_DESKFLIP_HOLD, RKG_DISP_DESKFLIP_R_LAYOUT,
      "desktop not bound yet, afbc buffer: held" },
    { { 720u, 480u, 0, 2, 2u, 720u, 480u, 3072u, 3072ull * 480u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_LAYOUT, "an unknown layout value 2: held" },
    { { 720u, 480u, 0, 2, 0xFFFFFFFFu, 720u, 480u, 3072u, 3072ull * 480u, 0u, 0u }, RKG_DISP_DESKFLIP_HOLD,
      RKG_DISP_DESKFLIP_R_LAYOUT, "an undefined layout value 0xffffffff: held" },
  };
  uint32_t i;
  uint32_t Why;
  uint32_t Got;

  Section("DSP-SCAN-FLIP port1 flip plan");
  for (i = 0u; i < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); i++) {
    Why = 0xEEu;
    Got = RkgDispCalcDeskFlipPlan(&Cases[i].In, &Why);
    Check(Got == Cases[i].Want && Why == Cases[i].WantWhy, "%s (got %u why %u, want %u why %u)", Cases[i].What, Got, Why,
          Cases[i].Want, Cases[i].WantWhy);
    // 同一输入不给原因出参时结论相同（翻页的选写法在 DIRQL 上也可能不要原因）。
    Check(RkgDispCalcDeskFlipPlan(&Cases[i].In, NULL) == Cases[i].Want, "%s: the same plan without the reason output",
          Cases[i].What);
  }
  // 整张表的写法按布局分：线性、AFBC 两种，与只写地址合起来三种（RKG_DISP_DESK_SW_*）。
  Check(RKG_DISP_DESK_SW_ADDR == 0u && RKG_DISP_DESK_SW_AFBC == 1u && RKG_DISP_DESK_SW_LINEAR == 2u &&
            RKG_DISP_DESK_SW_COUNT == 3u,
        "desktop write kinds: address only, whole afbc table, whole linear table");
}

// =====================================================================================================================
// DSP-MPO-AFBC afbc scanout：两个口的桌面窗口都是 Cluster 才让用户态建 AFBC 主表面
// =====================================================================================================================
// qai.c 在适配器私有信息的 RKGPU_ADAPTER_HW_F_AFBC_KNOWN/_AFBC_SCANOUT 两位按本判定写（dispout_calc.c 的
// RkgDispCalcAfbcScanout），用户态按 SCANOUT 决定可显示资源按 AFBC 还是线性建（VOP2 只在 Cluster 窗口解 AFBC）。
// 真实输入（开发板实测）：正常时 port 0 CLUSTER2、port 1 CLUSTER1；本次故障第一口的桌面留在 ESMART2，
// 日志原文 "desktop windows keep scanning (port 0 ESMART2, port 1 CLUSTER1)"。
void
TestAfbcScanout (void)
{
  uint32_t Bad = 0xFFFFFFFFu;

  Section("DSP-MPO-AFBC afbc scanout");
  Check(RkgDispCalcAfbcScanout(RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_CLUSTER1, &Bad) == 1u,
        "board normal (port 0 CLUSTER2, port 1 CLUSTER1, both measured): both desktop windows are cluster "
        "windows, afbc scanout 1");
  Bad = 0xFFFFFFFFu;
  Check(RkgDispCalcAfbcScanout(RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_CLUSTER1, &Bad) == 0u &&
            Bad == RKG_DISP_PORT0,
        "board fault (desktop windows keep scanning (port 0 ESMART2, port 1 CLUSTER1)): afbc scanout 0, "
        "bad port 0");
  Bad = 0xFFFFFFFFu;
  Check(RkgDispCalcAfbcScanout(RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_ESMART0, &Bad) == 0u &&
            Bad == RKG_DISP_PORT1,
        "port 1 left on ESMART0 (board default when DeskCluster bit1 is clear): afbc scanout 0, bad port 1");
  Bad = 0xFFFFFFFFu;
  Check(RkgDispCalcAfbcScanout(0xFFFFFFFFu, RKG_DISP_WIN_CLUSTER1, &Bad) == 0u && Bad == RKG_DISP_PORT0,
        "unknown window record is not a cluster window: afbc scanout 0, bad port 0");
  Bad = 0xFFFFFFFFu;
  Check(RkgDispCalcAfbcScanout(RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIN_CLUSTER1, &Bad) == 0u &&
            Bad == RKG_DISP_PORT0,
        "CLUSTER0 belongs to vp0 (target 2), not to either port's desktop window record: afbc scanout 0, "
        "bad port 0");
  Check(RkgDispCalcAfbcScanout(RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIN_CLUSTER2, NULL) == 1u &&
            RkgDispCalcAfbcScanout(RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_CLUSTER1, NULL) == 0u,
        "BadPort may be NULL");
}

// 应用可显示缓冲的 afbc：每个有叠加池的口，池的第一层叠加窗口都是 Cluster 才让用户态把应用的可显示缓冲建成 AFBC
// （dispout_calc.c 的 RkgDispCalcAfbcOverlayScanout，qai.c 据此置 RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT）。判据认四个
// Cluster 窗口，含 CLUSTER0：目标 2 不在已提交拓扑时 CLUSTER0 归第二个口、作它的第一层叠加窗口。
// 真实输入（开发板实测，DeskCluster 缺省 3）："port 0 pool ok: 3 plane(s), desktop CLUSTER2, overlay CLUSTER3,
// overlay2 ESMART2"；"port 1 pool ok: 2 plane(s), desktop CLUSTER1, overlay ESMART0, overlay2 none"——那一组是
// CLUSTER0 归 VP0 时读数，`hw.flags` 低 6 位是 0x25f；CLUSTER0 归第二个口时第二个口的第一层叠加是 CLUSTER0。
void
TestAfbcOverlayScanout (void)
{
  uint32_t Bad = 0xFFFFFFFFu;
  uint32_t Win = 0xFFFFFFFFu;

  Section("afbc overlay scanout");
  Check(RkgDispCalcAfbcOverlayScanout(1u, RKG_DISP_WIN_CLUSTER3, 1u, RKG_DISP_WIN_ESMART0, &Bad, &Win) == 0u &&
            Bad == RKG_DISP_PORT1 && Win == RKG_DISP_WIN_ESMART0,
        "board (port 0 pool overlay CLUSTER3, port 1 pool overlay ESMART0, both measured): not allowed, first bad "
        "port 1, window ESMART0");
  Check(RkgDispCalcAfbcOverlayScanout(1u, RKG_DISP_WIN_CLUSTER3, 0u, 0u, NULL, NULL) == 1u,
        "port 0 pool overlay CLUSTER3 (measured), port 1 has no pool: allowed");
  Check(RkgDispCalcAfbcOverlayScanout(0u, 0u, 0u, 0u, NULL, NULL) == 1u,
        "no pool on either port (Mpo 0): no condition, allowed");
  Check(RkgDispCalcAfbcOverlayScanout(0u, RKG_DISP_WIN_ESMART3, 0u, RKG_DISP_WIN_ESMART0, NULL, NULL) == 1u,
        "windows of ports without a pool are not read: allowed");
  Bad = 0xFFFFFFFFu;
  Win = 0xFFFFFFFFu;
  Check(RkgDispCalcAfbcOverlayScanout(1u, RKG_DISP_WIN_ESMART3, 1u, RKG_DISP_WIN_ESMART1, &Bad, &Win) == 0u &&
            Bad == RKG_DISP_PORT0 && Win == RKG_DISP_WIN_ESMART3,
        "both ports on esmart overlays (Esmart desktop layout): the first bad port is 0, window ESMART3");
  Bad = 0xFFFFFFFFu;
  Win = 0xFFFFFFFFu;
  Check(RkgDispCalcAfbcOverlayScanout(1u, RKG_DISP_WIN_CLUSTER0, 0u, 0u, &Bad, &Win) == 1u &&
            Bad == 0xFFFFFFFFu && Win == 0xFFFFFFFFu,
        "CLUSTER0 (window number 0) as the first overlay of a port pool: allowed, cluster0 is a cluster window "
        "(no bad port or window written)");
  // CLUSTER0 归第二个口（OVL_PORT_SEL 0xA5A57738）时两个口的第一层叠加都是 Cluster：放行
  Bad = 0xFFFFFFFFu;
  Win = 0xFFFFFFFFu;
  Check(RkgDispCalcAfbcOverlayScanout(1u, RKG_DISP_WIN_CLUSTER3, 1u, RKG_DISP_WIN_CLUSTER0, &Bad, &Win) == 1u &&
            Bad == 0xFFFFFFFFu && Win == 0xFFFFFFFFu,
        "port 0 first overlay CLUSTER3 and port 1 first overlay CLUSTER0 (cluster0 belongs to the second port): allowed");
  Check(RkgDispCalcAfbcOverlayScanout(1u, RKG_DISP_WIN_CLUSTER3, 1u, RKG_DISP_WIN_CLUSTER1, NULL, NULL) == 1u,
        "both first overlays are cluster windows: allowed");
}

// 一笔读改写落到寄存器之后的整字（与 RkgDispVop2GroupPredict 的合入相同）。
static uint32_t
DeskClMerge (uint32_t Cur, const RKG_DISP_WIN_WRITE *W)
{
  return (W->Mask == RKG_DISP_LAYER_ANY) ? W->Val : ((Cur & ~W->Mask) | (W->Val & W->Mask));
}

// D145 Cluster 桌面表 WIN_CTRL1 的隔行取位（RkgDispCalcDeskClCtrl1）。输入取开发板实测的写组日志与读回：
//   - 第二个口桌面 2560×1440 缩到 720×480 时 CLUSTER1 写 `ctrl1 scale @0x1204: 0x00005000 -> write 0x1000a000
//     (mask 0x1000f000)`（隔 1 行取）；
//   - 之后 1920×1080 放大到 3840×2160 时写 `0x1000a000 -> write 0x10005000 (mask 0x0000f000)`，GT2 留在寄存器里；
//   - 3840×2160 1:1 时读回 0x1204 = 0x10000000（画面只占上半屏），重启 GPU 设备后的绑定写
//     `0x10000000 -> write 0x10000000 (mask 0x0000f000)`；
//   - 第一个口 CLUSTER2 1920×1080 写 `ctrl1 scale @0x1404: 0x00000000 -> write 0x00000000 (mask 0x0000f000)`。
void
TestDeskClCtrl1 (void)
{
  RKG_DISP_WIN_WRITE W[3];
  RKG_DISP_WIN_WRITE Ref;
  uint32_t           N;

  Section("DSP-MPO-AFBC cluster desktop ctrl1");
  Check(RKG_DISP_DESK_CL_CTRL1_MASK == 0x3000F000u, "the desktop ctrl1 mask covers [15:12], gt2 (bit28) and gt4 (bit29)");

  // 开发板实测的放大那一笔：改前读回 0x10005000，改后 GT2 清掉。
  W[0].Off = 0x1204u; W[0].Mask = 0x0000F000u; W[0].Val = 0x00005000u;
  W[1].Off = 0x1210u; W[1].Mask = RKG_DISP_LAYER_ANY; W[1].Val = 0xD8258000u;
  Ref = W[0];
  Check(DeskClMerge(0x1000A000u, &Ref) == 0x10005000u,
        "board: before the change the 1920x1080 -> 3840x2160 write leaves gt2 (0x1000a000 -> 0x10005000)");
  N = RkgDispCalcDeskClCtrl1(W, 2u, RKG_DISP_WIN_CLUSTER1);
  Check(N == 1u && W[0].Mask == 0x3000F000u && W[0].Val == 0x00005000u,
        "board: cluster1 ctrl1 write gets mask 0x3000f000, value 0x00005000 kept (got n %u mask 0x%08x val 0x%08x)", N,
        W[0].Mask, W[0].Val);
  Check(DeskClMerge(0x1000A000u, &W[0]) == 0x00005000u,
        "board: after the change the same write clears gt2 (0x1000a000 -> 0x00005000)");
  Check(W[1].Mask == RKG_DISP_LAYER_ANY && W[1].Val == 0xD8258000u, "the yrgb_mst write is not touched");

  // 开发板实测的 3840×2160 1:1：读回 0x10000000，改后写成 0。
  W[0].Off = 0x1204u; W[0].Mask = 0x0000F000u; W[0].Val = 0u;
  Check(DeskClMerge(0x10000000u, &W[0]) == 0x10000000u, "board: before the change 3840x2160 1:1 keeps 0x10000000");
  (void)RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER1);
  Check(DeskClMerge(0x10000000u, &W[0]) == 0u, "board: after the change 3840x2160 1:1 writes ctrl1 0");

  // 开发板实测的隔 1 行取那一笔：GT2 照写。
  W[0].Off = 0x1204u; W[0].Mask = 0x1000F000u; W[0].Val = 0x1000A000u;
  (void)RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER1);
  Check(W[0].Mask == 0x3000F000u && DeskClMerge(0x00005000u, &W[0]) == 0x1000A000u,
        "board: 2560x1440 -> 720x404 (skip 2) still writes gt2 and clears gt4 (0x1000a000)");
  W[0].Off = 0x1204u; W[0].Mask = 0x2000F000u; W[0].Val = 0x2000A000u;
  (void)RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER1);
  Check(DeskClMerge(0x10000000u, &W[0]) == 0x2000A000u, "skip 4 writes gt4 and clears a stale gt2 (0x2000a000)");

  // 第一个口 CLUSTER2 1920×1080（开发板实测 0 -> 0）：值不变。
  W[0].Off = 0x1404u; W[0].Mask = 0x0000F000u; W[0].Val = 0u;
  Check(RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER2) == 1u && W[0].Mask == 0x3000F000u &&
            DeskClMerge(0u, &W[0]) == 0u,
        "board: port 0 cluster2 1920x1080 ctrl1 stays 0 (mask widened only)");
  W[0].Off = 0x1604u; W[0].Mask = 0x0000F000u; W[0].Val = 0u;
  Check(RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER3) == 1u && W[0].Mask == 0x3000F000u,
        "cluster3 ctrl1 at 0x1604 is widened too");
  // 目标 2 的桌面窗口 CLUSTER0：+0x04 落在 0x1004，同样扩掩码（AFBC 表的 1:1 取值是 0，值不变）。
  W[0].Off = 0x1004u; W[0].Mask = 0x0000F000u; W[0].Val = 0u;
  Check(RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER0) == 1u && W[0].Mask == 0x3000F000u &&
            DeskClMerge(0x10000000u, &W[0]) == 0u,
        "cluster0 (target 2 desktop) ctrl1 at 0x1004 is widened and clears a stale gt2 (0x10000000 -> 0)");

  // 不是 Cluster、表里没有 CTRL1、整字写的那笔：不改。
  W[0].Off = 0x1804u; W[0].Mask = 0x80000000u; W[0].Val = 0u;
  Check(RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_ESMART0) == 0u && W[0].Mask == 0x80000000u,
        "esmart0 (ctrl1 at 0x1804 holds ymirror): not a cluster window, not touched");
  W[0].Off = 0x1204u; W[0].Mask = 0x0000F000u; W[0].Val = 0u;
  Check(RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER2) == 0u && W[0].Mask == 0x0000F000u,
        "a cluster1 write in a cluster2 table is not touched");
  W[0].Off = 0x1204u; W[0].Mask = RKG_DISP_LAYER_ANY; W[0].Val = 0u;
  Check(RkgDispCalcDeskClCtrl1(W, 1u, RKG_DISP_WIN_CLUSTER1) == 0u && W[0].Mask == RKG_DISP_LAYER_ANY,
        "a whole-word ctrl1 write already covers every bit: not touched");
  Check(RkgDispCalcDeskClCtrl1(NULL, 1u, RKG_DISP_WIN_CLUSTER1) == 0u && RkgDispCalcDeskClCtrl1(W, 0u, 1u) == 0u &&
            RkgDispCalcDeskClCtrl1(W, 1u, 0xFFFFFFFFu) == 0u,
        "NULL table, empty table and an undefined window: 0");
}

// D146 Cluster 窗口 AFBC 各字段的厂商取值（RkgDispCalcClAfbcRef、RkgDispCalcClAfbcRefCheck）。期望值按厂商内核
// vop2_win_atomic_update 的 AFBC 分支代入：超块列数 = ⌈宽 ÷ 16⌉，头表行距 = 列数 × 16，PIC_SIZE = ACT_INFO，
// AFBCD_CTRL = (格式码 | YTR 0x10) << 2 | 半块 0x80（格式码 8 位为 5、10 位为 2），CLUSTER_CTRL = 使能 | AFBC | 总线号 << 13。
void
TestClAfbcRef (void)
{
  static const uint32_t Want4k[RKG_DISP_CL_AFBC_REF_COUNT][3] = {
    { 0x1204u, 0x3000F000u, 0x00000000u }, { 0x1218u, 0x0000FFFFu, 0x00000F00u },
    { 0x1220u, 0xFFFFFFFFu, 0x086F0EFFu }, { 0x1224u, 0xFFFFFFFFu, 0x086F0EFFu },
    { 0x1228u, 0xFFFFFFFFu, 0x00000000u }, { 0x1230u, 0xFFFFFFFFu, 0x00000000u },
    { 0x123Cu, 0xFFFFFFFFu, 0x00000000u }, { 0x1250u, 0x00000010u, 0x00000010u },
    { 0x1254u, 0x0000000Fu, 0x00000000u }, { 0x125Cu, 0xFFFFFFFFu, 0x00F00F00u },
    { 0x1260u, 0xFFFFFFFFu, 0x086F0EFFu }, { 0x1264u, 0xFFFFFFFFu, 0x00000000u },
    { 0x1268u, 0xFFFFFFFFu, 0x00000000u }, { 0x126Cu, 0x000007FCu, 0x000000D4u },
    { 0x1300u, 0x000020F3u, 0x00000003u },
  };
  // 开发板实测（第二个口桌面 CLUSTER1 3840×2160 AFBC、画面只占上半屏时的读回）：0x1200～0x123C 与 0x1300。AFBC 一组
  // 0x1250～0x126C 当时没有读，按本驱动 AFBC 写表的算式填（与 2560×1440、1920×1080 两次绑定的写组日志同一算式）。
  RKG_DISP_WIN_WRITE Snap4k[] = {
    { 0x1204u, RKG_DISP_LAYER_ANY, 0x10000000u }, { 0x1218u, RKG_DISP_LAYER_ANY, 0x00000F00u },
    { 0x1220u, RKG_DISP_LAYER_ANY, 0x086F0EFFu }, { 0x1224u, RKG_DISP_LAYER_ANY, 0x086F0EFFu },
    { 0x1228u, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x1230u, RKG_DISP_LAYER_ANY, 0x00000000u },
    { 0x123Cu, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x1250u, RKG_DISP_LAYER_ANY, 0x00000010u },
    { 0x1254u, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x125Cu, RKG_DISP_LAYER_ANY, 0x00F00F00u },
    { 0x1260u, RKG_DISP_LAYER_ANY, 0x086F0EFFu }, { 0x1264u, RKG_DISP_LAYER_ANY, 0x00000000u },
    { 0x1268u, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x126Cu, RKG_DISP_LAYER_ANY, 0x000000D4u },
    { 0x1300u, RKG_DISP_LAYER_ANY, 0x00000003u },
  };
  // 开发板实测（第一个口桌面 CLUSTER2 1920×1080 AFBC，同一次读回）：0x1404 = 0、0x1418 = 0x780、0x1420/0x1424 =
  // 0x0437077F、0x1428/0x1430/0x143C = 0、0x1500 = 0x00002003；AFBCD_CTRL 0x146C 取写组日志的现值 0xD4。
  RKG_DISP_WIN_WRITE Snap1080[] = {
    { 0x1404u, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x1418u, RKG_DISP_LAYER_ANY, 0x00000780u },
    { 0x1420u, RKG_DISP_LAYER_ANY, 0x0437077Fu }, { 0x1424u, RKG_DISP_LAYER_ANY, 0x0437077Fu },
    { 0x1428u, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x1430u, RKG_DISP_LAYER_ANY, 0x00000000u },
    { 0x143Cu, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x1450u, RKG_DISP_LAYER_ANY, 0x00000010u },
    { 0x1454u, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x145Cu, RKG_DISP_LAYER_ANY, 0x00780780u },
    { 0x1460u, RKG_DISP_LAYER_ANY, 0x0437077Fu }, { 0x1464u, RKG_DISP_LAYER_ANY, 0x00000000u },
    { 0x1468u, RKG_DISP_LAYER_ANY, 0x00000000u }, { 0x146Cu, RKG_DISP_LAYER_ANY, 0x000000D4u },
    { 0x1500u, RKG_DISP_LAYER_ANY, 0x00002003u },
  };
  // 8 位桌面的格式 D3DDDIFMT_A8R8G8B8（开发板实测：DWM 建的 AFBC 主表面是 dxgi fmt 87，即这一种）。
  const uint32_t     F8 = RKG_DISP_FMT_A8R8G8B8;
  RKG_DISP_WIN_WRITE Ref[RKG_DISP_CL_AFBC_REF_COUNT];
  RKG_DISP_WIN_WRITE Tbl[2];
  uint32_t           N;
  uint32_t           I;
  uint32_t           Bad;
  uint32_t           Have;
  uint32_t           Same;

  Section("DSP-MPO-AFBC cluster afbc vendor values");
  // CLUSTER1 3840×2160，修饰符 0x0800000000000051：逐项等于厂商取值。
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x0800000000000051ull, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N == RKG_DISP_CL_AFBC_REF_COUNT && RKG_DISP_AFBC_MOD_DESK == 0x0800000000000051ull,
        "cluster1 3840x2160 modifier 0x0800000000000051: 15 vendor fields");
  for (I = 0u; I < RKG_DISP_CL_AFBC_REF_COUNT; I++) {
    Check(Ref[I].Off == Want4k[I][0] && Ref[I].Mask == Want4k[I][1] && Ref[I].Val == Want4k[I][2],
          "cluster1 3840x2160 %s: @0x%04x mask 0x%08x value 0x%08x (got @0x%04x mask 0x%08x value 0x%08x)",
          RkgDispCalcClAfbcRefName(I), Want4k[I][0], Want4k[I][1], Want4k[I][2], Ref[I].Off, Ref[I].Mask, Ref[I].Val);
  }
  Bad = 0xFFu;
  Have = 0u;
  Check(RkgDispCalcClAfbcRefCheck(Ref, N, Snap4k, (uint32_t)(sizeof(Snap4k) / sizeof(Snap4k[0])), &Bad, &Have) == 0u &&
            Bad == 0u && Have == 0x10000000u,
        "board: the broken cluster1 readback differs from the vendor only in ctrl1 (gt2 0x10000000; got bad %u have "
        "0x%08x)", Bad, Have);
  Snap4k[0].Val = 0u;
  Check(RkgDispCalcClAfbcRefCheck(Ref, N, Snap4k, (uint32_t)(sizeof(Snap4k) / sizeof(Snap4k[0])), NULL, NULL) == 1u,
        "board: the same readback with ctrl1 0 matches every vendor field");
  // 10 位桌面（HDR 打开后第二个口的 AFBC 主表面，格式 31 A2B10G10R10）：开发板实测 AFBCD_CTRL 读回 0xC8（格式码 2 | YTR、
  // 半块）。厂商取值按格式取格式码 2、RB 交换 0，与读数相符；按 ARGB8888 算的 0xD4 与它不符（这正是比对要避免的误报）。
  Snap4k[13].Val = 0x000000C8u;
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, RKG_DISP_MPO_FMT_A2B10G10R10, RKG_DISP_AFBC_MOD_DESK, 0u,
                           Ref, RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N == RKG_DISP_CL_AFBC_REF_COUNT && Ref[13].Val == 0xC8u && Ref[13].Mask == 0x7FCu,
        "cluster1 3840x2160 format 31 (a2b10g10r10): afbcd_ctrl 0xc8 (code 2 | ytr, half block, rb swap 0; got 0x%08x)",
        Ref[13].Val);
  Check(RkgDispCalcClAfbcRefCheck(Ref, N, Snap4k, (uint32_t)(sizeof(Snap4k) / sizeof(Snap4k[0])), NULL, NULL) == 1u,
        "board: 10-bit desktop afbcd_ctrl 0xc8 matches the vendor value for format 31");
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, RKG_DISP_MPO_FMT_A2R10G10B10, RKG_DISP_AFBC_MOD_DESK, 0u,
                           Ref, RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N == RKG_DISP_CL_AFBC_REF_COUNT && Ref[13].Val == 0xC8u &&
            RkgDispCalcClAfbcRefCheck(Ref, N, Snap4k, (uint32_t)(sizeof(Snap4k) / sizeof(Snap4k[0])), NULL, NULL) == 1u,
        "format 35 (a2r10g10b10): afbcd_ctrl 0xc8, the board readback matches");
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Bad = 0xFFu;
  Have = 0u;
  Check(RkgDispCalcClAfbcRefCheck(Ref, N, Snap4k, (uint32_t)(sizeof(Snap4k) / sizeof(Snap4k[0])), &Bad, &Have) == 0u &&
            Bad == 13u && Have == 0xC8u,
        "board: the 10-bit readback 0xc8 against the argb8888 values differs in afbcd_ctrl (got bad %u have 0x%08x)",
        Bad, Have);
  Snap4k[13].Val = 0x000000D4u;
  // 8 位的另外两种格式同为格式码 5；红蓝交换在 WIN_CTRL0，AFBCD_CTRL 的 RB 交换仍是 0。
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, RKG_DISP_FMT_X8R8G8B8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                             RKG_DISP_CL_AFBC_REF_COUNT) == RKG_DISP_CL_AFBC_REF_COUNT && Ref[13].Val == 0xD4u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, RKG_DISP_MPO_FMT_A8B8G8R8, RKG_DISP_AFBC_MOD_DESK, 0u,
                                 Ref, RKG_DISP_CL_AFBC_REF_COUNT) == RKG_DISP_CL_AFBC_REF_COUNT && Ref[13].Val == 0xD4u,
        "formats 22 (x8r8g8b8) and 32 (a8b8g8r8): afbcd_ctrl 0xd4");
  // AFBC 写表不收的格式没有厂商取值：R5G6B5（23）、0。
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, 23u, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 0u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, 0u, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 0u,
        "formats the afbc table does not take (23 r5g6b5, 0): 0");
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  // 本驱动的写表：CTRL1 一笔改前掩码 0xF000，比对按"这几位没写到"判不符；改后掩码盖住，判相符。
  Tbl[0].Off = 0x1204u; Tbl[0].Mask = 0x0000F000u; Tbl[0].Val = 0u;
  Check(RkgDispCalcClAfbcRefCheck(Ref, 1u, Tbl, 1u, &Bad, NULL) == 0u && Bad == 0u,
        "a ctrl1 write with mask 0x0000f000 does not cover gt2/gt4: mismatch on ctrl1");
  (void)RkgDispCalcDeskClCtrl1(Tbl, 1u, RKG_DISP_WIN_CLUSTER1);
  Check(RkgDispCalcClAfbcRefCheck(Ref, 1u, Tbl, 1u, NULL, NULL) == 1u, "after RkgDispCalcDeskClCtrl1 ctrl1 matches");
  // 同一偏移两笔按先后合入（WIN_CTRL0 那种先写格式、后写使能的写法）。
  Tbl[0].Off = 0x1300u; Tbl[0].Mask = 0x000000F2u; Tbl[0].Val = 0x00000002u;
  Tbl[1].Off = 0x1300u; Tbl[1].Mask = 0x00002001u; Tbl[1].Val = 0x00000001u;
  Check(RkgDispCalcClAfbcRefCheck(&Ref[14], 1u, Tbl, 2u, NULL, NULL) == 1u,
        "two writes to cluster_ctrl merge in order (afbc + lb_mode, then enable + bus)");
  Check(RkgDispCalcClAfbcRefCheck(&Ref[14], 1u, Tbl, 1u, &Bad, &Have) == 0u && Bad == 0u && Have == 0x2u,
        "only the first write: enable and bus bits not covered (have 0x%08x)", Have);
  Check(RkgDispCalcClAfbcRefCheck(NULL, 1u, Tbl, 1u, NULL, NULL) == 0u &&
            RkgDispCalcClAfbcRefCheck(Ref, 1u, NULL, 0u, NULL, NULL) == 0u,
        "NULL reference or table: 0");

  // CLUSTER2 1920×1080 同一修饰符：第一个口的现值不变（开发板实测）。
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER2, 1920u, 1080u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N == RKG_DISP_CL_AFBC_REF_COUNT && Ref[1].Val == 0x780u && Ref[9].Val == 0x00780780u &&
            Ref[10].Val == 0x0437077Fu && Ref[13].Val == 0xD4u && Ref[14].Val == 0x2003u,
        "cluster2 1920x1080: vir 0x780, vir_width 0x00780780, pic_size 0x0437077f, afbcd_ctrl 0xd4, cluster_ctrl "
        "0x2003 (bus 1)");
  Check(RkgDispCalcClAfbcRefCheck(Ref, N, Snap1080, (uint32_t)(sizeof(Snap1080) / sizeof(Snap1080[0])), &Bad, &Have) ==
            1u,
        "board: port 0 cluster2 1920x1080 readback matches every vendor field (the port 0 desktop is unchanged)");

  // 开发板实测的 CLUSTER1 2560×1440 AFBC 写组（缩到 720×480 那次）：与尺寸有关、与缩放无关的几项等于厂商取值。
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 2560u, 1440u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N == RKG_DISP_CL_AFBC_REF_COUNT && Ref[1].Val == 0xA00u && Ref[7].Val == 0x10u && Ref[8].Val == 0u &&
            Ref[9].Val == 0x00A00A00u && Ref[10].Val == 0x059F09FFu && Ref[11].Val == 0u && Ref[13].Val == 0xD4u,
        "board: cluster1 2560x1440 vir 0xa00, output_ctrl 0x10, rotate 0, vir_width 0x00a00a00, pic_size 0x059f09ff, "
        "pic_offset 0, afbcd_ctrl 0xd4 equal the logged writes");
  // 开发板实测的 CLUSTER1 1920×1080（缩到 640×480 那次）。
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 1920u, 1080u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N == RKG_DISP_CL_AFBC_REF_COUNT && Ref[1].Val == 0x780u && Ref[9].Val == 0x00780780u &&
            Ref[10].Val == 0x0437077Fu && Ref[14].Val == 0x3u,
        "board: cluster1 1920x1080 vir 0x780, vir_width 0x00780780, pic_size 0x0437077f, cluster_ctrl 0x3 (bus 0)");
  // 宽不是 16 的倍数：超块列数向上取整。
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER3, 1366u, 768u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N == RKG_DISP_CL_AFBC_REF_COUNT && Ref[0].Off == 0x1604u && Ref[1].Val == 1376u &&
            Ref[9].Val == ((86u << 16) | 1376u) && Ref[10].Val == ((767u << 16) | 1365u) && Ref[14].Val == 0x2003u,
        "cluster3 1366x768: 86 superblocks, vir 1376, vir_width 0x00560560");

  // 修饰符的各位：块拆分进 bit8，没有 YTR 时格式码不带 0x10，稀疏不影响寄存器。
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x0800000000000071ull, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N != 0u && Ref[13].Val == 0x1D4u, "modifier with split (0x...71): afbcd_ctrl 0x1d4");
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x0800000000000041ull, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Check(N != 0u && Ref[13].Val == 0x94u, "modifier without ytr (0x...41): afbcd_ctrl 0x94");
  N = RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x0800000000000011ull, 0u, Ref,
                           RKG_DISP_CL_AFBC_REF_COUNT);
  Same = (N != 0u && Ref[13].Val == 0xD4u) ? 1u : 0u;
  Check(Same == 1u, "modifier without sparse (0x...11): same registers as 0x...51");

  // 不收的输入回 0：非 16×16 超块、不是 ARM、线性、DRM_FORMAT_MOD_INVALID、带 TILED、旋转、Esmart、宽高越界、容量不足。
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x0800000000000052ull, 0u, Ref, 15u) == 0u,
        "32x8 superblocks (0x...52): 0");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x0000000000000051ull, 0u, Ref, 15u) == 0u,
        "not an arm modifier (vendor 0): 0");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0ull, 0u, Ref, 15u) == 0u,
        "DRM_FORMAT_MOD_LINEAR (0): 0");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x00FFFFFFFFFFFFFFull, 0u, Ref, 15u) == 0u,
        "DRM_FORMAT_MOD_INVALID: 0");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, 0x0800000000000151ull, 0u, Ref, 15u) == 0u,
        "afbc with tiled headers (0x...151): 0");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 90u, Ref, 15u) == 0u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 270u, Ref, 15u) == 0u,
        "rotation 90 or 270: 0 (the desktop does not scan afbc rotated)");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_ESMART0, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 0u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER0, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 0u,
        "esmart0 and cluster0: 0");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 0u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 0u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 4097u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 0u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 4096u, 4321u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 0u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 4096u, 4320u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 15u) == 15u,
        "width 0, 4097 and height 4321: 0; 4096x4320 is taken");
  Check(RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, Ref, 14u) == 0u &&
            RkgDispCalcClAfbcRef(RKG_DISP_WIN_CLUSTER1, 3840u, 2160u, F8, RKG_DISP_AFBC_MOD_DESK, 0u, NULL, 15u) == 0u,
        "output too small or NULL: 0");
  Check(strcmp(RkgDispCalcClAfbcRefName(13u), "afbcd_ctrl") == 0 && strcmp(RkgDispCalcClAfbcRefName(15u), "unknown") == 0,
        "field names: 13 is afbcd_ctrl, out of range is unknown");
}

// D147 只换桌面尺寸（3840×2160 → 2560×1440 → 3840×2160）：每次换尺寸之后，第一笔带新尺寸缓冲的翻页写整张表
// （RkgDispCalcDeskFlipPlan 回 TABLE），垂直同步 DPC 为这份描述写一行"写成"（RkgDispCalcDeskTableNote 回 WRITTEN，
// 每份描述一次）；上一次提交的缓冲判 HOLD（SEQ）。提交号取开发板实测的第 20、21、22 次提交（CLUSTER1，AFBC 缓冲）。
void
TestDeskResize (void)
{
  static const struct {
    int32_t     Commit;  // 本步的描述提交号
    uint32_t    W;       // 描述与新缓冲的宽高
    uint32_t    H;
  } Steps[] = {
    { 20, 3840u, 2160u },
    { 21, 2560u, 1440u },
    { 22, 3840u, 2160u },
  };
  RKG_DISP_DESKFLIP_IN In;
  uint32_t             S;
  uint32_t             Why;
  int32_t              Written = 0;
  int32_t              Noted = 0;
  uint32_t             PrevW = 0u;
  uint32_t             PrevH = 0u;
  int32_t              PrevCommit = 0;

  Section("DSP-MPO-AFBC desktop resize");
  for (S = 0u; S < (uint32_t)(sizeof(Steps) / sizeof(Steps[0])); S++) {
    memset(&In, 0, sizeof(In));
    In.WinW = Steps[S].W;
    In.WinH = Steps[S].H;
    In.WantSeq = Steps[S].Commit;
    In.Layout = RKG_DISP_LAYOUT_AFBC;
    In.Cluster = 1u;
    // 换尺寸之后先到的可能是上一次提交的缓冲：不动窗口，"写成"一行不出。
    if (PrevCommit != 0) {
      In.CommitSeq = PrevCommit;
      In.BufW = PrevW;
      In.BufH = PrevH;
      In.Pitch = RkgDispCalcAfbcPitch(PrevW);
      In.Len = RkgDispCalcAfbcTotal(PrevW, PrevH);
      Why = 0xEEu;
      Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_HOLD && Why == RKG_DISP_DESKFLIP_R_SEQ,
            "commit #%d %ux%u: the %ux%u buffer of commit #%d is held (seq)", Steps[S].Commit, Steps[S].W, Steps[S].H,
            PrevW, PrevH, PrevCommit);
      Check(RkgDispCalcDeskTableNote(Steps[S].Commit, Written, Noted, 0u, 16u, RKG_DISP_P0WAIT_WARN_MS) ==
                RKG_DISP_DESK_NOTE_NONE,
            "commit #%d: not written yet, 16 ms after the description: no line", Steps[S].Commit);
    }
    // 第一笔带新尺寸缓冲的翻页：整张表。
    In.CommitSeq = Steps[S].Commit;
    In.BufW = Steps[S].W;
    In.BufH = Steps[S].H;
    In.Pitch = RkgDispCalcAfbcPitch(Steps[S].W);
    In.Len = RkgDispCalcAfbcTotal(Steps[S].W, Steps[S].H);
    Why = 0xEEu;
    Check(RkgDispCalcDeskFlipPlan(&In, &Why) == RKG_DISP_DESKFLIP_TABLE && Why == RKG_DISP_DESKFLIP_R_OK,
          "commit #%d %ux%u: the first flip with a %ux%u buffer writes the whole window table", Steps[S].Commit,
          Steps[S].W, Steps[S].H, Steps[S].W, Steps[S].H);
    Written = Steps[S].Commit;
    Check(RkgDispCalcDeskTableNote(Steps[S].Commit, Written, Noted, 0u, 33u, RKG_DISP_P0WAIT_WARN_MS) ==
              RKG_DISP_DESK_NOTE_WRITTEN,
          "commit #%d: the vsync dpc writes the table-written line", Steps[S].Commit);
    Noted = Steps[S].Commit;
    // 之后的翻页照样写整张表，日志不再写。
    Check(RkgDispCalcDeskFlipPlan(&In, NULL) == RKG_DISP_DESKFLIP_TABLE &&
              RkgDispCalcDeskTableNote(Steps[S].Commit, Written, Noted, 0u, 50u, RKG_DISP_P0WAIT_WARN_MS) ==
                  RKG_DISP_DESK_NOTE_NONE,
          "commit #%d: later flips still write the table, no second line", Steps[S].Commit);
    PrevW = Steps[S].W;
    PrevH = Steps[S].H;
    PrevCommit = Steps[S].Commit;
  }
  // 描述记下 2 秒仍没有翻页写成：写一次 W；已写过 W、没有描述时不写。
  Check(RkgDispCalcDeskTableNote(23, 22, 22, 0u, 1999u, RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_DESK_NOTE_NONE &&
            RkgDispCalcDeskTableNote(23, 22, 22, 0u, 2000u, RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_DESK_NOTE_LATE &&
            RkgDispCalcDeskTableNote(23, 22, 22, 1u, 5000u, RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_DESK_NOTE_NONE,
        "not written: no line at 1999 ms, one W at 2000 ms, none after the W");
  Check(RkgDispCalcDeskTableNote(0, 0, 0, 0u, 9999u, RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_DESK_NOTE_NONE,
        "no description (commit 0): no line");
  Check(RkgDispCalcDeskTableNote(23, 23, 22, 1u, 5000u, RKG_DISP_P0WAIT_WARN_MS) == RKG_DISP_DESK_NOTE_WRITTEN,
        "written after the W: the written line still comes once");
}
