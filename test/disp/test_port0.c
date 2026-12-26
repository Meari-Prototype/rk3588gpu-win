// test_port0.c：hosttest_disp 的用例之一，覆盖第一个口的接管与桌面——固件扫描输出、重锁、图层快照与挑选、固件适配、
//   簇快照、桌面切换与图层、热插拔、写回、关闭等待、VP 停止、关屏时读 EDID、重启时的 EDID 与克隆垂直同步。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// =====================================================================================================================
// DSP-SCAN-PORT0 port0 fw scan：第一个口离开拓扑后改扫固件帧缓冲
// =====================================================================================================================
// 驱动的走法（dispout_vidpn.c 的 RkgDispCommitPort0Left）：Commit 记完位图、重建 Tgt[].Feed、按现有顺序进出复制之后，
// RkgDispCalcPort0ToFw 判目标 0 是否由有源变为无源，RkgDispCalcPort0FwFit 按 Port0Win 判端口 0 的窗口长度放不放得进
// 固件帧缓冲（按长度；窗口不知道时按已生效模式的宽、高与行距判），都过时经 RkgDispPort0ScanToFw 写端口 0 的 MST 与
// CFG_DONE（已经在扫它时只读不写）。翻页按 RkgDispCalcFlipTargets 选口。这里用同一组纯函数把这条路径搭一遍，写入打到
// 假寄存器上，按写了哪些偏移判"时序不动"。
// 板上值：
//   固件帧缓冲 0xe76e0000、1920×1080、行距 7680；
//   源 0 的主表面 0xe03db000，换 2560×1440 后起点不变；
//   源 1 喂端口 0 时的地址 0xdf409000；
//   开机直接只用第二台时源 0 的地址 0xdec20000。
// 提交序列：
//   复制 → 只用第二台：commit #5 位图 0x3 → 0 条路径（源 0 记 0）→ commit #6 位图 0x2；
//   扩展 → 只用第二台：{0x2, 0x1} → 源 1 不在新拓扑里（0xc01e0339）记 0；
//   开机直接只用第二台：第一次提交就是源 0 位图 0x2。
#define D36_FW_PA     0xe76e0000ull
#define D36_FW_W      1920u
#define D36_FW_H      1080u
#define D36_FW_PITCH  7680u
#define D36_SRC0_PA   0xe03db000ull
#define D36_SRC1_PA   0xdf409000ull
#define D36_BOOT_PA   0xdec20000ull

typedef struct {
  uint32_t Mst[RKG_DISP_PORT_COUNT];   // 两个口的 MST
  uint32_t CfgDone;                    // 最近一次写 CFG_DONE 的值
  uint32_t Writes;                     // 总笔数
  uint32_t Other;                      // MST 与 CFG_DONE 之外的笔数（时序、图层几何）：应恒为 0
} D36_HW;

typedef struct {
  uint32_t    Mask[2];                 // 各源的目标位图（Src[].TargetMask）
  uint32_t    Feed0;                   // Tgt[0].Feed
  uint32_t    AppliedValid;            // Port0AppliedValid
  uint32_t    AppW;                    // Port0Applied 的宽高与 Port0AppliedPitch
  uint32_t    AppH;
  uint32_t    AppPitch;
  const char *Why;                     // 最近一次提交不换的原因（NULL = 目标 0 没变，或换了）
  D36_HW      Hw;
} D36_DISP;

static void
D36Write (void *Ctx, uint32_t Off, uint32_t Val)
{
  D36_HW *Hw = (D36_HW *)Ctx;

  Hw->Writes++;
  if (Off == RkgDispPortHw[RKG_DISP_PORT0].MstOff) {
    Hw->Mst[RKG_DISP_PORT0] = Val;
  } else if (Off == RkgDispPortHw[RKG_DISP_PORT1].MstOff) {
    Hw->Mst[RKG_DISP_PORT1] = Val;
  } else if (Off == RKG_DISP_VOP2_CFG_DONE) {
    Hw->CfgDone = Val;
  } else {
    Hw->Other++;
  }
}

static uint32_t
D36Read (void *Ctx, uint32_t Off)
{
  D36_HW *Hw = (D36_HW *)Ctx;

  if (Off == RkgDispPortHw[RKG_DISP_PORT0].MstOff) {
    return Hw->Mst[RKG_DISP_PORT0];
  }
  if (Off == RkgDispPortHw[RKG_DISP_PORT1].MstOff) {
    return Hw->Mst[RKG_DISP_PORT1];
  }
  return (Off == RKG_DISP_VOP2_CFG_DONE) ? Hw->CfgDone : 0u;
}

static const RKG_DISP_MMIO kD36Mmio = { D36Write, D36Read };

// 能不能换，照驱动给窗口：换模式成功后 Port0Win 就是已生效模式的窗口（第 6 步写完记下），没换过模式（或已按快照写回）
// 时是快照读回的固件窗口。固件帧缓冲取板上值。
static uint32_t
D36Fit (uint32_t AppliedValid, uint32_t W, uint32_t H, uint32_t Pitch, const char **Why)
{
  uint64_t Win = (AppliedValid != 0u) ? RkgDispCalcPort0WinPack(W, H, Pitch)
                                      : RkgDispCalcPort0WinPack(D36_FW_W, D36_FW_H, D36_FW_PITCH);

  return RkgDispCalcPort0FwFit(Win, AppliedValid, W, H, Pitch, D36_FW_W, D36_FW_H, D36_FW_PITCH, Why);
}

// 接管之后：端口 0 在扫固件帧缓冲，目标 0 没有源，端口 0 没换过模式。
static void
D36Init (D36_DISP *S)
{
  memset(S, 0, sizeof(*S));
  S->Feed0 = RKG_DISP_FEED_NONE;
  S->Hw.Mst[RKG_DISP_PORT0] = (uint32_t)D36_FW_PA;
}

// 一次提交：记位图 → 重建喂源 → 目标 0 离开拓扑的处理。回这次提交写的笔数。
static uint32_t
D36Commit (D36_DISP *S, uint32_t Mask0, uint32_t Mask1)
{
  uint32_t    Masks[2];
  uint32_t    Feed[2];
  uint32_t    Old;
  uint32_t    Before = S->Hw.Writes;
  const char *Why = NULL;

  S->Mask[0] = Mask0;
  S->Mask[1] = Mask1;
  Masks[0] = Mask0;
  Masks[1] = Mask1;
  (void)RkgDispCalcMaskFeeds(Masks, 2u, Feed, 2u);
  Old = S->Feed0;
  S->Feed0 = Feed[0];
  if (RkgDispCalcPort0ToFw(Old, Feed[0], D36_FW_PA, &Why) != 0u &&
      D36Fit(S->AppliedValid, S->AppW, S->AppH, S->AppPitch, &Why) != 0u) {
    // RkgDispPort0ScanToFw：端口 0 已经在扫固件帧缓冲时只读不写
    if (RkgDispCalcBaseRead(&kD36Mmio, &S->Hw, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, NULL) != (uint32_t)D36_FW_PA) {
      (void)BaseEmit(&kD36Mmio, &S->Hw, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, D36_FW_PA);
    }
  }
  S->Why = Why;
  return S->Hw.Writes - Before;
}

// 一次翻页：按位图选口，每个口写 MST 与 CFG_DONE。回写的目标位图。
static uint32_t
D36Flip (D36_DISP *S, uint32_t Source, uint64_t Pa)
{
  uint32_t Mask = RkgDispCalcFlipTargets(S->Mask[Source]);
  uint32_t Port;

  for (Port = 0u; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Mask & RKG_DISP_PORT_BIT(Port)) != 0u) {
      (void)BaseEmit(&kD36Mmio, &S->Hw, Port,
                                (Port == RKG_DISP_PORT0) ? RKG_DISP_WIN_ESMART2 : RKG_DISP_WIN_ESMART0, Pa);
    }
  }
  return Mask;
}

static const char *
D36Str (const char *S)
{
  return (S != NULL) ? S : "(none)";
}

void
TestPort0FwScan (void)
{
  const uint32_t None = RKG_DISP_FEED_NONE;
  D36_DISP       S;
  const char    *Why = NULL;
  uint32_t       W;
  uint32_t       Got;
  uint32_t       Bad;
  uint32_t       Mw;
  uint32_t       Mh;
  uint32_t       i;

  Section("DSP-SCAN-PORT0 port0 fw scan");

  // ---- 要不要换：只认"有源 → 无源" ----
  Check(RkgDispCalcPort0ToFw(0u, None, D36_FW_PA, &Why) == 1u && Why == NULL,
        "target 0 source 0 -> none (clone -> only target 1): switch, port 0 has its own scan address");
  Check(RkgDispCalcPort0ToFw(1u, None, D36_FW_PA, &Why) == 1u && Why == NULL,
        "target 0 source 1 -> none (board extend -> only target 1): switch");
  Check(RkgDispCalcPort0ToFw(None, None, D36_FW_PA, &Why) == 0u && Why == NULL,
        "none -> none (boot straight into only target 1): nothing to do, no reason");
  Bad = 0u;
  if (RkgDispCalcPort0ToFw(0u, 0u, D36_FW_PA, &Why) != 0u || Why != NULL) {
    Bad++;
  }
  if (RkgDispCalcPort0ToFw(0u, 1u, D36_FW_PA, &Why) != 0u || Why != NULL) {
    Bad++;
  }
  if (RkgDispCalcPort0ToFw(1u, 0u, D36_FW_PA, &Why) != 0u || Why != NULL) {
    Bad++;
  }
  if (RkgDispCalcPort0ToFw(None, 1u, D36_FW_PA, &Why) != 0u || Why != NULL) {
    Bad++;
  }
  Check(Bad == 0u, "target 0 keeps or gains a source (0->0, 0->1, 1->0, none->1): nothing to do (wrong %u)", Bad);
  Check(RkgDispCalcPort0ToFw(0u, None, D36_FW_PA - 0x1000ull, &Why) == 1u && Why == NULL,
        "another page-aligned firmware address below it also switches (only the usable check gates it)");
  Check(RkgDispCalcPort0ToFw(0u, None, 0ull, &Why) == 0u && Why != NULL && strstr(Why, "taken over") != NULL,
        "firmware scan address 0 (not taken over): not switched (%s)", D36Str(Why));
  Check(RkgDispCalcPort0ToFw(0u, None, D36_FW_PA + 0x800ull, &Why) == 0u && Why != NULL &&
        RkgDispCalcPort0ToFw(0u, None, RKG_DISP_PA_MAX, &Why) == 0u && Why != NULL,
        "firmware scan address not page aligned or at 4 GiB: not switched");
  Check(RkgDispCalcPort0ToFw(5u, None, D36_FW_PA, &Why) == 0u && Why == NULL &&
        RkgDispCalcPort0ToFw(0u, 7u, D36_FW_PA, &Why) == 1u,
        "feed values >= 2 count as no source (RKG_DISP_FEED_NONE is 0x%x)", None);
  Check(RkgDispCalcPort0ToFw(0u, None, D36_FW_PA, NULL) == 1u &&
        RkgDispCalcPort0ToFw(0u, None, 0ull, NULL) == 0u, "Why may be NULL");

  // ---- 能不能换：端口 0 的窗口（行距 × 高）不超过固件帧缓冲（按长度） ----
  Check(D36Fit(0u, 3840u, 2160u, 15360u, &Why) == 1u && Why == NULL,
        "no port 0 mode change (record not valid): firmware window, fits whatever the stale record says");
  Check(D36Fit(1u, 1920u, 1080u, 7680u, &Why) == 1u && Why == NULL,
        "applied 1920x1080 pitch 7680 = the framebuffer: fits");
  Check(D36Fit(1u, 1280u, 720u, 5120u, &Why) == 1u && Why == NULL,
        "applied 1280x720 pitch 5120 (3686400 bytes <= 8294400; pitch != 7680, picture skewed): switched");
  Check(D36Fit(1u, 1360u, 768u, 5440u, &Why) == 1u && Why == NULL,
        "applied 1360x768 pitch 5440 (4177920 bytes <= 8294400): switched");
  Check(D36Fit(1u, 1280u, 720u, 7680u, &Why) == 1u && Why == NULL,
        "applied 1280x720 with pitch 7680 (same pitch, smaller window): fits");
  Check(D36Fit(1u, 1600u, 1200u, 6400u, &Why) == 1u && Why == NULL,
        "applied 1600x1200@30 pitch 6400 (7680000 bytes <= 8294400, though height 1200 > 1080): switched");
  Check(D36Fit(1u, 2560u, 1440u, 10240u, &Why) == 0u && Why != NULL && strstr(Why, "longer") != NULL,
        "applied 2560x1440 pitch 10240 (the board's source 0 mode after the switch): not switched (%s)", D36Str(Why));
  Bad = 0u;
  if (D36Fit(1u, 1921u, 1080u, 7684u, &Why) != 0u || Why == NULL || strstr(Why, "longer") == NULL) {
    Bad++;
  }
  if (D36Fit(1u, 1920u, 1081u, 7680u, &Why) != 0u || Why == NULL || strstr(Why, "longer") == NULL) {
    Bad++;
  }
  if (D36Fit(1u, 1920u, 1080u, 7684u, &Why) != 0u || Why == NULL || strstr(Why, "longer") == NULL) {
    Bad++;
  }
  Check(Bad == 0u, "one column (pitch 7684), one line or pitch 4 bytes over 7680 x 1080: not switched (wrong %u)", Bad);
  Check(D36Fit(1u, 1919u, 1080u, 7676u, &Why) == 1u && Why == NULL,
        "pitch 4 bytes under 7680 (1919x1080, 8290080 bytes): switched, the picture is skewed");
  Check(D36Fit(1u, 0u, 1080u, 7680u, &Why) == 0u && Why != NULL && D36Fit(1u, 1920u, 1080u, 0u, &Why) == 0u &&
        Why != NULL, "applied record valid but width or pitch 0 (no window either): not switched (%s)", D36Str(Why));
  Check(RkgDispCalcPort0FwFit(RkgDispCalcPort0WinPack(D36_FW_W, D36_FW_H, D36_FW_PITCH), 0u, 0u, 0u, 0u, 0u, D36_FW_H,
                              D36_FW_PITCH, &Why) == 0u && Why != NULL && strstr(Why, "unknown") != NULL &&
        RkgDispCalcPort0FwFit(0u, 0u, 0u, 0u, 0u, D36_FW_W, D36_FW_H, 0u, NULL) == 0u,
        "framebuffer geometry unknown (width or pitch 0): not switched (%s)", D36Str(Why));
  // 第一个口接 Linkr（开发板实测的 EDID）时目标 0 的模式表（行距 = 宽 × 4，同 RkgDispCommitPort0Mode 交给换模式的
  // 目标模式表）：每条都放得进 1080p 的固件帧缓冲
  {
    RKG_DISP_EDID_MODE Lk[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_MODE T0[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_INFO Info;
    RKG_DISP_PHY_ROPLL Cfg;
    uint32_t           LkOk[RKG_DISP_EDID_MAX_MODES];
    uint32_t           NLk = 0u;
    uint32_t           N0;

    (void)EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Info, Lk, RKG_DISP_EDID_MAX_MODES, &NLk);
    for (i = 0u; i < NLk; i++) {
      LkOk[i] = RkgDispHdptxRopllFromPixelClock(Lk[i].ClockKhz, &Cfg);
    }
    N0 = RkgDispCalcPort0Table(Lk, LkOk, NLk, NULL, T0, RKG_DISP_EDID_MAX_MODES);
    Bad = 0u;
    for (i = 0u; i < N0; i++) {
      Mw = T0[i].HDisplay;
      Mh = T0[i].VDisplay;
      if (D36Fit(1u, Mw, Mh, Mw * 4u, NULL) != 1u) {
        Bad++;
      }
    }
    Check(Bad == 0u && N0 == 11u,
          "%u linkr port 0 modes: all fit (pitch x height <= 7680 x 1080) (wrong %u)", N0, Bad);
  }

  // ---- 序列 1：复制 → 只用第二台 → 第二台换 2560×1440 → 回复制 ----
  D36Init(&S);
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 0u && S.Why == NULL && S.Hw.Mst[0] == (uint32_t)D36_FW_PA,
        "clone seq: start in only target 1, port 0 on the firmware framebuffer, no write");
  W = D36Commit(&S, 0x3u, 0u);
  Got = D36Flip(&S, 0u, D36_SRC0_PA);
  Check(W == 0u && S.Feed0 == 0u && Got == 0x3u && S.Hw.Mst[0] == (uint32_t)D36_SRC0_PA &&
        S.Hw.Mst[1] == (uint32_t)D36_SRC0_PA,
        "commit #5 mask 0x3 (clone): no write at commit, the flip writes both ports to source 0 0xe03db000");
  W = D36Commit(&S, 0u, 0u);
  Check(W == 2u && S.Why == NULL && S.Hw.Mst[0] == (uint32_t)D36_FW_PA &&
        S.Hw.CfgDone == RkgDispPortHw[RKG_DISP_PORT0].CfgDone,
        "0-path commit: port 0 0xe03db000 -> 0xe76e0000, 2 writes (mst, cfg_done 0x%08x)", S.Hw.CfgDone);
  W = D36Commit(&S, 0x2u, 0u);
  Got = D36Flip(&S, 0u, D36_SRC0_PA);
  Check(W == 0u && S.Why == NULL && Got == 0x2u && S.Hw.Mst[0] == (uint32_t)D36_FW_PA &&
        S.Hw.Mst[1] == (uint32_t)D36_SRC0_PA,
        "commit #6 mask 0x2: no write at commit, flips go to port 1 only, port 0 stays on the firmware framebuffer");
  W = D36Commit(&S, 0x2u, 0u);
  Got = D36Flip(&S, 0u, D36_SRC0_PA);
  Check(W == 0u && Got == 0x2u && S.Hw.Mst[0] == (uint32_t)D36_FW_PA,
        "target 1 switches to 2560x1440 (same start 0xe03db000, pitch 10240): port 0 stays on 0xe76e0000");
  Check(S.Hw.Other == 0u, "clone seq: only mst and cfg_done were written, no timing or layer register (%u other)",
        S.Hw.Other);
  W = D36Commit(&S, 0x3u, 0u);
  Got = D36Flip(&S, 0u, D36_SRC0_PA);
  Check(W == 0u && Got == 0x3u && S.Hw.Mst[0] == (uint32_t)D36_SRC0_PA && S.Hw.Mst[1] == (uint32_t)D36_SRC0_PA,
        "back to clone: nothing extra at commit, the next flip puts both ports back on source 0 0xe03db000");
  Check(D36Flip(&S, 1u, D36_SRC0_PA) == 0u && S.Hw.Mst[0] == (uint32_t)D36_SRC0_PA,
        "clone: a flip of source 1 (not in the topology) writes no port");

  // ---- 序列 2：扩展 → 只用第二台 → 回扩展 ----
  D36Init(&S);
  W = D36Commit(&S, 0x2u, 0x1u);
  (void)D36Flip(&S, 0u, D36_SRC0_PA);
  Got = D36Flip(&S, 1u, D36_SRC1_PA);
  Check(W == 0u && S.Feed0 == 1u && Got == 0x1u && S.Hw.Mst[0] == (uint32_t)D36_SRC1_PA &&
        S.Hw.Mst[1] == (uint32_t)D36_SRC0_PA, "extend {0x2, 0x1}: port 0 scans source 1 0xdf409000, port 1 source 0");
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 2u && S.Why == NULL && S.Hw.Mst[0] == (uint32_t)D36_FW_PA && S.Hw.Mst[1] == (uint32_t)D36_SRC0_PA,
        "source 1 off (0xc01e0339): port 0 0xdf409000 -> 0xe76e0000 in 2 writes, port 1 untouched");
  Got = D36Flip(&S, 0u, D36_SRC0_PA);
  Check(Got == 0x2u && S.Hw.Mst[0] == (uint32_t)D36_FW_PA && S.Hw.Other == 0u,
        "only target 1: source 0 flips leave port 0 alone; no timing or layer write");
  W = D36Commit(&S, 0x2u, 0x1u);
  Got = D36Flip(&S, 1u, D36_SRC1_PA);
  Check(W == 0u && Got == 0x1u && S.Hw.Mst[0] == (uint32_t)D36_SRC1_PA,
        "back to extend: nothing extra at commit, the next source 1 flip puts port 0 back on 0xdf409000");

  // ---- 序列 3：开机直接只用第二台 ----
  D36Init(&S);
  W = D36Commit(&S, 0x2u, 0u);
  Got = D36Flip(&S, 0u, D36_BOOT_PA);
  Check(W == 0u && S.Why == NULL && Got == 0x2u && S.Hw.Mst[0] == (uint32_t)D36_FW_PA &&
        S.Hw.Mst[1] == (uint32_t)D36_BOOT_PA,
        "boot straight into only target 1 (commit #1 mask 0x2): port 0 never left 0xe76e0000, no write");
  W = D36Commit(&S, 0x2u, 0u);
  Got = D36Flip(&S, 0u, D36_SRC0_PA);
  Check(W == 0u && Got == 0x2u && S.Hw.Mst[0] == (uint32_t)D36_FW_PA && S.Hw.Other == 0u,
        "then target 1 switches to 2560x1440: port 0 still on 0xe76e0000, no timing write");
  W = D36Commit(&S, 0x2u, 0x1u);
  Got = D36Flip(&S, 1u, D36_SRC1_PA);
  Check(W == 0u && Got == 0x1u && S.Hw.Mst[0] == (uint32_t)D36_SRC1_PA,
        "then extend: target 0 enters, the source 1 flip puts port 0 on 0xdf409000");
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 2u && S.Hw.Mst[0] == (uint32_t)D36_FW_PA, "and only target 1 again: port 0 back on 0xe76e0000");

  // ---- 目标 0 进来又走、期间没翻过页：端口 0 本来就在扫固件帧缓冲，只读不写 ----
  D36Init(&S);
  (void)D36Commit(&S, 0x2u, 0x1u);
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 0u && S.Why == NULL && S.Hw.Mst[0] == (uint32_t)D36_FW_PA,
        "target 0 left before its source flipped: already on the firmware framebuffer, no write");

  // ---- 端口 0 换过模式：窗口放得进固件帧缓冲就换（按长度；放不进的见 D40） ----
  D36Init(&S);
  (void)D36Commit(&S, 0x1u, 0u);
  S.AppliedValid = 1u;
  S.AppW = 1600u;
  S.AppH = 1200u;
  S.AppPitch = 6400u;
  (void)D36Flip(&S, 0u, D36_SRC0_PA);
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 2u && S.Why == NULL && S.Hw.Mst[0] == (uint32_t)D36_FW_PA,
        "port 0 applied 1600x1200 pitch 6400 (7680000 bytes), target 0 leaves: switched to 0xe76e0000");
  D36Init(&S);
  (void)D36Commit(&S, 0x1u, 0u);
  S.AppliedValid = 1u;
  S.AppW = 1280u;
  S.AppH = 720u;
  S.AppPitch = 5120u;
  (void)D36Flip(&S, 0u, D36_SRC0_PA);
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 2u && S.Why == NULL && S.Hw.Mst[0] == (uint32_t)D36_FW_PA,
        "port 0 applied 1280x720 pitch 5120 (3686400 bytes), target 0 leaves: switched to 0xe76e0000 (skewed)");
  D36Init(&S);
  (void)D36Commit(&S, 0x1u, 0u);
  S.AppliedValid = 1u;
  S.AppW = 1920u;
  S.AppH = 1080u;
  S.AppPitch = 7680u;
  (void)D36Flip(&S, 0u, D36_SRC0_PA);
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 2u && S.Why == NULL && S.Hw.Mst[0] == (uint32_t)D36_FW_PA,
        "port 0 applied 1920x1080 pitch 7680, target 0 leaves: switched to 0xe76e0000");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 relock：失败写回与停止写回让 PHY0 重新上锁
// =====================================================================================================================
// 驱动的走法（dispout_mode.c 的 RkgDispModeRestoreBody）：RkgDispCalcSnapRestoreRelock(Port0PhyTouched) 回 1 时，最先
// （映射 HDMI0 与写其余各项之前）按快照时的像素时钟（RkgDispCalcPort0SnapClockKhz）调 RkgDispHdptxPhyRelock，两相计划
// 就是 RkgDispHdptxPhyCmnPlan 与 RkgDispHdptxPhyLanePlan；然后按写回顺序走 56 项，RkgDispCalcSnapRestoreWrites 回 0 的项
// （PHY0 的 12 项）不逐项写。Port0PhyTouched 由 RkgDispCalcPort0PhyTouchedNext 改：取快照时清 0、换模式第 1 步置位、
// 重走成功清 0。这里用同一组纯函数走一遍。
// 板上值（固件设的第一个口，同一次冷开机）：
//   VP2 时序读回 htotal_hs_end 0x0898002c、hact_st_end 0x00c00840、vtotal_vs_end 0x04650005、vact_st_end 0x00290461、
//   dsp_ctrl 0x0000000f；
//   快照的 PHY0 12 项 7b 7b 11 30 4f 00 03 04 05 05 10 31。
// 148.5 MHz 一档的期望值见 docs/display/hdmi/phy-pll/platform.md 的"锁相环参数"一节（码率 1 485 000 kHz、mdiv 123、
//   mdiv_afc 123、pdiv 1、refdiv 1、sdiv 3、sdm_en 1、sdm_deno 4、sdm_num_sign 0、sdm_num 3、sdc_n 5、sdc_num 5、sdc_deno 16）。
#define D37_HTOTAL   0x0898002cu
#define D37_HACT     0x00c00840u
#define D37_VTOTAL   0x04650005u
#define D37_VACT     0x00290461u
#define D37_DSPCTRL  0x0000000fu
#define D37_SRST3    0x0A0Cu

static const uint32_t kD37BoardPhy[RKG_DISP_SNAP_PHY_COUNT] = {
  0x7bu, 0x7bu, 0x11u, 0x30u, 0x4fu, 0x00u, 0x03u, 0x04u, 0x05u, 0x05u, 0x10u, 0x31u,
};

// 另外两组开发板实测的快照（项表正向顺序 144 154 164 168 178 190 194 180 1a4 1b0 1c0 218）：
//   * 02:07 开机（收不下 4K 的 Linkr 接在第一个口，固件把另一口的 4K 时序克隆过来）：按寄存器反算 298 858 kHz，
//     0x218 的 bit0（PLL_PCG_CLK_EN）是 0，PHY0 没在出 TMDS 像素时钟。
//   * 00:13 开机（第一个口上的接收端没给 EDID，固件点 640×480@59.94）：反算 25 175 kHz，正是锁相环表的 251 750 一档。
static const uint32_t kD37DarkPhy[RKG_DISP_SNAP_PHY_COUNT] = {
  0x7du, 0x7du, 0x11u, 0x33u, 0x4fu, 0x08u, 0x14u, 0x4eu, 0x02u, 0x13u, 0x18u, 0x10u,
};
static const uint32_t kD37AltPhy[RKG_DISP_SNAP_PHY_COUNT] = {
  0x54u, 0x54u, 0x11u, 0xf0u, 0x4fu, 0x08u, 0x10u, 0xa8u, 0x04u, 0x01u, 0x01u, 0xf1u,
};

// 写回的一步：按快照读改写一项、发 CFG_DONE、重走 PHY0 初始化
#define D37_STEP_WRITE   1u
#define D37_STEP_COMMIT  2u
#define D37_STEP_RELOCK  3u

// 照驱动的写回本体走一遍，记下每一步：Touched 非 0 时最先重走 PHY0，再按写回顺序逐项写；*Covered 回不逐项写的项数。
// 回步数。
static uint32_t
D37RestoreWalk (uint32_t Touched, uint32_t *Seq, uint32_t *At, uint32_t Max, uint32_t *Covered)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           N = 0u;
  uint32_t           i;

  *Covered = 0u;
  if (RkgDispCalcSnapRestoreRelock(Touched) != 0u) {
    Seq[N] = D37_STEP_RELOCK;
    At[N++] = 0xFFFFFFFFu;                  // 不属于任何一项：在映射 HDMI0 与写各项之前
  }
  for (i = 0u; i < RkgDispCalcSnapItemCount() && N + 2u < Max; i++) {
    if (RkgDispCalcSnapRestoreItem(i, &It) == 0u) {
      break;
    }
    if (RkgDispCalcSnapRestoreWrites(i) == 0u) {
      (*Covered)++;
      continue;
    }
    Seq[N] = D37_STEP_WRITE;
    At[N++] = i;
    if (RkgDispCalcSnapCommitAfter(i) != 0u) {
      Seq[N] = D37_STEP_COMMIT;
      At[N++] = i;
    }
  }
  return N;
}

// "PHY0 动过"标志与写回的模型：照驱动在三处改 Port0PhyTouched（取快照清 0、换模式第 1 步、写回重走之后）。
typedef struct {
  uint32_t Touched;   // RKG_DISP.Port0.Port0PhyTouched
  uint32_t Relocks;   // 写回里重走了几次
} D37_FLAG;

// 换模式：ReachedPhy = 走到第 1 步（第 0 步核对失败时为 0，一笔不写）。
static void
D37SetMode (D37_FLAG *S, uint32_t ReachedPhy)
{
  if (ReachedPhy != 0u) {
    S->Touched = RkgDispCalcPort0PhyTouchedNext(S->Touched, 1u, 0u);
  }
}

// 一次写回（停止设备、换模式失败或重写回）：要重走就算一次，RelockOk 是重走的结果。回 1 = 重走了。
static uint32_t
D37Restore (D37_FLAG *S, uint32_t RelockOk)
{
  uint32_t Relock = RkgDispCalcSnapRestoreRelock(S->Touched);

  if (Relock != 0u) {
    S->Relocks++;
  }
  S->Touched = RkgDispCalcPort0PhyTouchedNext(S->Touched, 0u, (Relock != 0u && RelockOk != 0u) ? 1u : 0u);
  return Relock;
}

// 把计划里落在 PMU1CRU SOFTRST_CON03 的写按 hiword 语义合到 *Reg 上（PhyRunPlan 记下的是写进去的整字）。
static void
D37CruApply (const PHY_FAKE *F, uint32_t *Reg)
{
  int i;

  for (i = 0; i < F->N; i++) {
    if (F->D[i].Pa == RKG_DISP_PMU1CRU_PHYS + D37_SRST3) {
      uint32_t Mask = F->D[i].Val >> 16;

      *Reg = (*Reg & ~Mask) | (F->D[i].Val & Mask);
    }
  }
}

// 跑一遍重走初始化的两相计划（端口 0，按 Cfg）。lane 相的码率取同一份 Cfg，与执行侧"锁相环相成功时记下码率、
// lane 相取它"的做法一致。PHY 本体落在 F->Reg、SOFTRST_CON03 落在 *Cru。成功回 1。
static int
D37Relock (const RKG_DISP_PHY_ROPLL *Cfg, PHY_FAKE *F, uint32_t *Cru)
{
  const RKG_DISP_PORT_HW *Hw = &RkgDispPortHw[RKG_DISP_PORT0];
  RKG_DISP_PHY_WRITE      Plan[RKG_DISP_PHY_PLAN_MAX];
  uint32_t                N;
  uint32_t                Step5At = 0u;

  N = RkgDispHdptxPhyCmnPlan(Hw, Cfg, 8u, Plan, RKG_DISP_PHY_PLAN_MAX, &Step5At);
  F->N = 0;
  if (N == 0u || !PhyRunPlan(Hw, Plan, N, F)) {
    return 0;
  }
  D37CruApply(F, Cru);
  N = RkgDispHdptxPhyLanePlan(Hw, Cfg->BitRateKhz, Plan, RKG_DISP_PHY_PLAN_MAX);
  F->N = 0;
  if (N == 0u || !PhyRunPlan(Hw, Plan, N, F)) {
    return 0;
  }
  D37CruApply(F, Cru);
  return 1;
}

// PHY0 快照项在假寄存器里的值（按快照的掩码）与板上快照逐项比，回对不上的项数；*First 回第一项对不上的槽号。
static uint32_t
D37PhyDiff (const PHY_FAKE *F, const uint32_t *Want, uint32_t *First)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           Bad = 0u;
  uint32_t           i;

  *First = 0xFFFFFFFFu;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    if (RkgDispCalcSnapItem(i, &It) == 0u || It.Block != RKG_DISP_SNAP_BLK_PHY) {
      continue;
    }
    if (It.Slot >= RKG_DISP_SNAP_PHY_COUNT || (PhyFakeRead((PHY_FAKE *)F, It.Off) & It.Mask) != Want[It.Slot]) {
      if (Bad == 0u) {
        *First = It.Slot;
      }
      Bad++;
    }
  }
  return Bad;
}

// ---- 快照时钟的核对、快照时钟为 0 时在第 0 步拒绝 -----------------------------------------------------------------------
// 驱动的走法（dispout_mode.c）：取快照时按 RkgDispCalcPort0SnapClockKhz 算时钟（刷新率没测到按 60 Hz），查锁相环参数，
// 交给 RkgDispCalcPort0SnapClockConfirm 与快照的 PHY0 12 项比，回 0 就把 Port0SnapClockKhz 记 0；换模式拿到锁后先过
// RkgDispCalcPort0NoClock，回非 0 就放锁回失败，回 1 时才写那一行 E。下面照这个顺序走。
// 1080p50 的 VP2 时序是推算的：CEA 1080p50 的行总数是 2640，同步与有效区与 1080p60 相同 [推断]；板上没有固件设 50 Hz 的证据。
#define D37_HTOTAL_P50  0x0a50002cu

// 换模式第 0 步的模型：先看写回用的重走时钟（回 0 = 拒绝，*Logged 只在第一次拒绝时加 1），再做只读核对（PrepOk）。
// 回 1 = 过了第 0 步、往下就是第 1 步写 PHY0；回 0 = 一笔没写。
static uint32_t
D37Step0 (uint32_t RelockKhz, uint32_t PrepOk, uint32_t *Count, uint32_t *Logged)
{
  uint32_t R = RkgDispCalcPort0NoClock(RelockKhz, Count);

  if (R != 0u) {
    if (R == 1u) {
      (*Logged)++;
    }
    return 0u;
  }
  return (PrepOk != 0u) ? 1u : 0u;
}

// 照驱动取快照的次序判一次：K、Alt、R 依次用 RkgDispCalcPort0SnapClockConfirm 核对（去掉 0 与重复，第一个对上的
// 就是固件在用的那一档），再交给 RkgDispCalcPort0SnapClock。回结论码，Res 带回两个量与候选。Phy 是 12 项的值
// （按槽号），ItemsComplete 是 12 项是否全取到。
static uint32_t
D37ClockVerdict (const uint32_t *Phy, uint32_t K, uint32_t R, uint32_t ItemsComplete, uint32_t Live, uint32_t KHasPll,
                 uint32_t RHasPll, RKG_DISP_P0_SNAPCLK *Res)
{
  RKG_DISP_PHY_WRITE Scratch[RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_PHY_ROPLL Cfg;
  uint32_t           Want[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t           All = (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u;
  uint32_t           Cand[3];
  uint32_t           Exact[3] = { 0u, 0u, 0u };
  uint32_t           Bad = 0u;
  uint32_t           C;
  uint32_t           I;
  uint32_t           J;

  Cand[0] = K;
  Cand[1] = RkgDispCalcPort0ClockAlt(K);
  Cand[2] = R;
  for (J = 0u; J < 3u; J++) {
    C = Cand[J];
    if (C == 0u) {
      continue;
    }
    for (I = 0u; I < J; I++) {
      if (Cand[I] == C) {
        break;
      }
    }
    if (I < J) {
      continue;
    }
    memset(&Cfg, 0, sizeof(Cfg));
    if (RkgDispHdptxRopllFromPixelClock(C, &Cfg) == 0u) {
      continue;
    }
    if (RkgDispCalcPort0SnapClockConfirm(C, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, Phy, All, Want, &Bad) != 0u) {
      Exact[J] = 1u;
      break;
    }
  }
  return RkgDispCalcPort0SnapClock(ItemsComplete, K, Exact[0], Cand[1], Exact[1], R, Exact[2], Live, KHasPll, RHasPll,
                                   Res);
}

// ---- 取快照时第一个口时钟的判定（DSP-HDMI-P0SW-CLK） -----------------------------------------------------------
// 驱动的走法（dispout_mode.c 的 RkgDispSnapshotPort0）：K = RkgDispCalcPort0SnapClockKhz（VP2 时序与刷新率），
// Alt = RkgDispCalcPort0ClockAlt(K)，R = RkgDispHdptxRopllRateFromRegs（快照的 PHY0 12 项），
// Live = RkgDispCalcPort0PhyLive（GRF CON0 的 I_PLL_EN、PHY 0x020 的 LCPLL 位、0x218 的 CLK_EN、R），最后
// RkgDispCalcPort0SnapClock 给出结论与 Port0SnapClockKhz / Port0RelockKhz。输入全是开发板实测的四组快照。
static void
TestPort0ClockVerdict (void)
{
  RKG_DISP_PHY_WRITE  Scratch[RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_PHY_ROPLL  Cfg;
  RKG_DISP_PHY_ROPLL  Cfg60;
  RKG_DISP_PHY_ROPLL  CfgAlt;
  RKG_DISP_P0_SNAPCLK Res;
  uint32_t            FourK[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t            Got[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t            Want[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t            Want60[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t            WantAlt[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t            All = (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u;
  uint32_t            Bad = 0u;
  uint32_t            Khz;
  uint32_t            Why = 0u;
  uint32_t            Rc;
  uint32_t            LiveA;
  uint32_t            LiveC;
  uint32_t            KHasPll;
  uint32_t            RHasPll;
  uint32_t            i;

  // ---- 5 940 000 一档按 RkgDispHdptxPhyCmnPlan 合入的 12 个期望值（10-29/10-30 Pixio 接第一个口开机时核对通过的那份）----
  memset(&Cfg, 0, sizeof(Cfg));
  memset(Got, 0, sizeof(Got));
  Check(RkgDispHdptxRopllFromPixelClock(594000u, &Cfg) == 1u,
        "594000 khz has ropll parameters (rate %u)", Cfg.BitRateKhz);
  (VOID)RkgDispCalcPort0SnapClockConfirm(594000u, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, Got, All, Want, &Bad);
  for (i = 0u; i < RKG_DISP_SNAP_PHY_COUNT; i++) {
    FourK[i] = Want[i];
  }

  // ---- 反算码率：照 Linux rk_hdptx_phy_clk_calc_rate_from_pll_cfg 的读回算式 ----
  Check(RkgDispHdptxRopllRateFromRegs(kD37DarkPhy, All) == 298858u,
        "02:07 phy0 snapshot (0x218 clk_en 0): recalc %u khz", RkgDispHdptxRopllRateFromRegs(kD37DarkPhy, All));
  Check(RkgDispHdptxRopllRateFromRegs(kD37AltPhy, All) == 25175u,
        "00:13 phy0 snapshot (640x480, 59.94 hz class): recalc %u khz", RkgDispHdptxRopllRateFromRegs(kD37AltPhy, All));
  Check(RkgDispHdptxRopllRateFromRegs(kD37BoardPhy, All) == 148500u,
        "1080p60 phy0 snapshot: recalc %u khz", RkgDispHdptxRopllRateFromRegs(kD37BoardPhy, All));
  Check(RkgDispHdptxRopllRateFromRegs(FourK, All) == 594000u,
        "5 940 000 entry plan (4k60): recalc %u khz, 0x218 bit0 %u", RkgDispHdptxRopllRateFromRegs(FourK, All),
        FourK[11] & 1u);
  memcpy(Got, kD37BoardPhy, sizeof(Got));
  Check(RkgDispHdptxRopllRateFromRegs(Got, All & ~(1u << RKG_DISP_PHY_RB_PCG)) == 0u,
        "one of the 9 slots (0x218) not captured: 0 khz");
  Got[RKG_DISP_PHY_RB_DENO] = 0u;
  Check(RkgDispHdptxRopllRateFromRegs(Got, All) == 0u, "sdm_deno 0 (0x180): 0 khz");
  memcpy(Got, kD37AltPhy, sizeof(Got));
  Got[RKG_DISP_PHY_RB_SDC_DENO] = 0u;
  Got[RKG_DISP_PHY_RB_SDC_NUM] = 0u;
  Check(RkgDispHdptxRopllRateFromRegs(Got, All) == 0u,
        "sdc_deno * sdc_n - sdc_num = 0 (0x1c0 * ((0x1a4 & 7) + 3) - 0x1b0): 0 khz");
  Check(RkgDispHdptxRopllRateFromRegs(NULL, All) == 0u && RkgDispHdptxRopllRateFromRegs(kD37BoardPhy, 0u) == 0u,
        "no values or nothing captured: 0 khz");

  // ---- 深色：0x218 的 PLL_PCG_CLK_SEL [3:1] = (位深 − 8) >> 1，字符率按 8 ÷ 位深换成像素时钟 ----
  // 开发板上的四组快照都是固件的 8 位（CLK_SEL 0），上面的期望值不受换算影响。10 位的 12 项取驱动自己的写入计划：
  // 1080p60 10 位的码率 1 856 250 kHz（像素时钟 148 500 kHz × 12.5）；先按 8 位核对 185 625 kHz 得到同一组锁相环
  // 参数的 12 项，再把 0x218 换成 10 位计划（RkgDispHdptxPhyCmnPlan 位深 10）合入的值。期望值由脚本照 Linux 的
  // 读回算式与 rk_hdptx_phy_clk_recalc_rate 算出：字符率 185 625 000 Hz，8 位 185 625、10 位 148 500、
  // 12 位 123 750、16 位 92 813 kHz；CLK_SEL 3、5、6、7 不是 Linux 会写的编码，回 0。
  {
    uint32_t Pcg10 = 0u;
    uint32_t NPlan;
    uint32_t j;

    memset(&Cfg, 0, sizeof(Cfg));
    memset(Got, 0, sizeof(Got));
    Check(RkgDispHdptxRopllFromPixelClock(185625u, &Cfg) == 1u && Cfg.BitRateKhz == 1856250u,
          "185625 khz (1080p60 10 bit char rate) has ropll parameters (rate %u)", Cfg.BitRateKhz);
    (VOID)RkgDispCalcPort0SnapClockConfirm(185625u, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, Got, All, Want, &Bad);
    NPlan = RkgDispHdptxPhyCmnPlan(&RkgDispPortHw[RKG_DISP_PORT0], &Cfg, 10u, Scratch, RKG_DISP_PHY_PLAN_MAX, NULL);
    for (j = 0u; j < NPlan; j++) {
      if (Scratch[j].Space == RKG_DISP_PHY_SP_PHY && Scratch[j].Off == 0x218u) {
        Pcg10 = (Scratch[j].Mask == 0u) ? Scratch[j].Val
                                         : ((Pcg10 & ~Scratch[j].Mask) | (Scratch[j].Val & Scratch[j].Mask));
      }
    }
    Pcg10 &= 0xFFu;
    Check(NPlan != 0u && Pcg10 == (Want[RKG_DISP_PHY_RB_PCG] | (1u << 1)),
          "10 bit plan: 0x218 0x%02x = 8 bit 0x%02x with clk_sel 1", Pcg10, Want[RKG_DISP_PHY_RB_PCG]);
    Check(RkgDispHdptxRopllRateFromRegs(Want, All) == 185625u,
          "1 856 250 entry, 8 bit (clk_sel 0): recalc %u khz", RkgDispHdptxRopllRateFromRegs(Want, All));
    memcpy(Got, Want, sizeof(Got));
    Got[RKG_DISP_PHY_RB_PCG] = Pcg10;
    Check(RkgDispHdptxRopllRateFromRegs(Got, All) == 148500u,
          "1 856 250 entry, 10 bit (clk_sel 1): recalc %u khz, not the 185625 khz char rate",
          RkgDispHdptxRopllRateFromRegs(Got, All));
    Got[RKG_DISP_PHY_RB_PCG] = (Pcg10 & ~0xEu) | (2u << 1);
    Check(RkgDispHdptxRopllRateFromRegs(Got, All) == 123750u,
          "1 856 250 entry, 12 bit (clk_sel 2): recalc %u khz", RkgDispHdptxRopllRateFromRegs(Got, All));
    Got[RKG_DISP_PHY_RB_PCG] = (Pcg10 & ~0xEu) | (4u << 1);
    Check(RkgDispHdptxRopllRateFromRegs(Got, All) == 92813u,
          "1 856 250 entry, 16 bit (clk_sel 4): recalc %u khz", RkgDispHdptxRopllRateFromRegs(Got, All));
    for (j = 0u; j < 8u; j++) {
      if (j == 0u || j == 1u || j == 2u || j == 4u) {
        continue;
      }
      Got[RKG_DISP_PHY_RB_PCG] = (Pcg10 & ~0xEu) | (j << 1);
      Check(RkgDispHdptxRopllRateFromRegs(Got, All) == 0u,
            "clk_sel %u is not an 8/10/12/16 bit encoding: recalc %u khz", j, RkgDispHdptxRopllRateFromRegs(Got, All));
    }
  }

  // ---- PHY0 在不在出 TMDS 像素时钟：A 的 I_PLL_EN 与 0x020 板上没读过，两种取值各输入一遍 ----
  LiveA = RkgDispCalcPort0PhyLive(1u, 0x0080u, 0x00u, kD37DarkPhy[11], 298858u, &Why);
  Check(LiveA == RKG_DISP_P0LIVE_NO && Why == RKG_DISP_P0LIVE_WHY_PCG,
        "02:07 phy0 with i_pll_en 1: not driving, %s", RkgDispCalcPort0PhyLiveName(Why));
  Check(RkgDispCalcPort0PhyLive(1u, 0x0000u, 0x00u, kD37DarkPhy[11], 298858u, &Why) == RKG_DISP_P0LIVE_NO &&
        Why == RKG_DISP_P0LIVE_WHY_PLL_EN,
        "02:07 phy0 with i_pll_en 0: not driving, %s", RkgDispCalcPort0PhyLiveName(Why));
  LiveC = RkgDispCalcPort0PhyLive(1u, 0x0080u, 0x00u, kD37BoardPhy[11], 148500u, &Why);
  Check(LiveC == RKG_DISP_P0LIVE_YES && Why == RKG_DISP_P0LIVE_WHY_NONE,
        "1080p60 phy0 (i_pll_en 1, 0x020 bit4 0, 0x218 clk_en 1): driving");
  Check(RkgDispCalcPort0PhyLive(1u, 0x0000u, 0x00u, kD37BoardPhy[11], 148500u, &Why) == RKG_DISP_P0LIVE_NO &&
        Why == RKG_DISP_P0LIVE_WHY_PLL_EN, "1080p60 phy0 with i_pll_en 0: %s", RkgDispCalcPort0PhyLiveName(Why));
  Check(RkgDispCalcPort0PhyLive(1u, 0x0080u, 0x10u, kD37BoardPhy[11], 148500u, &Why) == RKG_DISP_P0LIVE_NO &&
        Why == RKG_DISP_P0LIVE_WHY_LCPLL, "1080p60 phy0 with 0x020 = 0x10: %s", RkgDispCalcPort0PhyLiveName(Why));
  Check(RkgDispCalcPort0PhyLive(0u, 0x0080u, 0x00u, kD37BoardPhy[11], 148500u, &Why) == RKG_DISP_P0LIVE_NO &&
        Why == RKG_DISP_P0LIVE_WHY_GRF, "grf con0 not read: %s", RkgDispCalcPort0PhyLiveName(Why));
  Check(RkgDispCalcPort0PhyLive(1u, 0x0080u, 0x00u, kD37BoardPhy[11], 0u, &Why) == RKG_DISP_P0LIVE_NO &&
        Why == RKG_DISP_P0LIVE_WHY_RATE, "rate 0: %s", RkgDispCalcPort0PhyLiveName(Why));

  // ---- 判定次序：先命中的为准 ----
  KHasPll = RkgDispHdptxRopllFromPixelClock(594000u, &Cfg);
  RHasPll = RkgDispHdptxRopllFromPixelClock(298858u, &Cfg);
  Khz = D37ClockVerdict(kD37DarkPhy, 594000u, 298858u, 1u, LiveA, KHasPll, RHasPll, &Res);
  Check(Khz == RKG_DISP_P0SPHY_DARK && Res.Verdict == RKG_DISP_P0SPHY_DARK && Res.SnapKhz == 0u &&
        Res.RelockKhz == 594000u,
        "02:07: vp2 timing 594000 khz confusable, phy0 not driving: DARK, snapshot clock 0, relock 594000 khz");
  Khz = D37ClockVerdict(kD37AltPhy, 25200u, 25175u, 1u, RKG_DISP_P0LIVE_NO, 1u, 1u, &Res);
  Check(Khz == RKG_DISP_P0SPHY_EXACT && Res.Candidate == RKG_DISP_P0SC_ALT && Res.SnapKhz == 25175u &&
        Res.RelockKhz == 25175u,
        "00:13: vp2 timing 25200 khz fails, 1000/1001 25175 khz matches: EXACT, both clocks 25175 khz");
  Khz = D37ClockVerdict(kD37BoardPhy, 148500u, 148500u, 1u, LiveC, 1u, 1u, &Res);
  Check(Khz == RKG_DISP_P0SPHY_EXACT && Res.Candidate == RKG_DISP_P0SC_VP2 && Res.SnapKhz == 148500u &&
        Res.RelockKhz == 148500u,
        "1080p60: vp2 timing matches first: EXACT, both clocks 148500 khz (as before)");
  Khz = D37ClockVerdict(FourK, 594000u, 594000u, 1u, RKG_DISP_P0LIVE_YES, 1u, 1u, &Res);
  Check(Khz == RKG_DISP_P0SPHY_EXACT && Res.Candidate == RKG_DISP_P0SC_VP2 && Res.SnapKhz == 594000u &&
        Res.RelockKhz == 594000u,
        "4k60 entry snapshot with vp2 timing 594000 khz: EXACT, both clocks 594000 khz");
  // 固件设 1080p50、刷新率没测到：按 60 Hz 算出 178200 kHz 对不上，按 PHY0 反算的 148500 kHz 对上。
  {
    uint32_t K50 = RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL_P50, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 0u);

    Khz = D37ClockVerdict(kD37BoardPhy, K50, 148500u, 1u, LiveC, 1u, 1u, &Res);
    Check(K50 == 178200u && Khz == RKG_DISP_P0SPHY_EXACT && Res.Candidate == RKG_DISP_P0SC_READBACK &&
          Res.SnapKhz == 148500u && Res.RelockKhz == 148500u,
          "1080p50 timing with 60 hz assumed (%u khz): the phy0 readback 148500 khz matches: EXACT, both clocks "
          "148500 khz (was 0 before)", K50);
  }
  // PHY0 在出、参数却是驱动算不出来的：按反算的 R 重走。0x1c0 写 0x11 时反算 148 498 kHz。
  memcpy(Got, kD37BoardPhy, sizeof(Got));
  Got[RKG_DISP_PHY_RB_SDC_DENO] = 0x11u;
  Khz = D37ClockVerdict(Got, 148500u, 148498u, 1u, RKG_DISP_P0LIVE_YES, 1u, 1u, &Res);
  Check(Khz == RKG_DISP_P0SPHY_RATE && Res.SnapKhz == 148498u && Res.RelockKhz == 148498u,
        "a phy0 snapshot off the driver's parameters (0x1c0 0x11): RATE, both clocks 148498 khz, relocked from the readback");
  Khz = D37ClockVerdict(kD37DarkPhy, 0u, 298858u, 1u, RKG_DISP_P0LIVE_NO, 0u, 1u, &Res);
  Check(Khz == RKG_DISP_P0SPHY_NOCLOCK && Res.SnapKhz == 0u && Res.RelockKhz == 0u,
        "02:07 with the vp2 timing not readable (K 0): NOCLOCK, no clock for the write back");
  Khz = D37ClockVerdict(kD37DarkPhy, 594000u, 298858u, 0u, RKG_DISP_P0LIVE_NO, 1u, 1u, &Res);
  Check(Khz == RKG_DISP_P0SPHY_UNREAD && Res.SnapKhz == 0u && Res.RelockKhz == 0u,
        "one of the 12 phy0 items missing: UNREAD, both clocks 0 even though the vp2 timing has parameters");
  Check(RkgDispCalcPort0SnapPhyName(RKG_DISP_P0SPHY_UNREAD)[0] == 'U' &&
        RkgDispCalcPort0SnapPhyName(RKG_DISP_P0SPHY_EXACT)[0] == 'E' &&
        RkgDispCalcPort0SnapPhyName(RKG_DISP_P0SPHY_RATE)[0] == 'R' &&
        RkgDispCalcPort0SnapPhyName(RKG_DISP_P0SPHY_DARK)[0] == 'D' &&
        RkgDispCalcPort0SnapPhyName(RKG_DISP_P0SPHY_FOREIGN)[0] == 'F' &&
        RkgDispCalcPort0SnapPhyName(RKG_DISP_P0SPHY_NOCLOCK)[0] == 'N' &&
        RkgDispCalcPort0SnapPhyName(99u)[0] == 'U',
        "verdict names: UNREAD / EXACT / RATE / DARK / FOREIGN / NOCLOCK (unknown reads as UNREAD)");

  // ---- 1000/1001 一档与板上 25 200 kHz 那一行（取快照时就是候选之一）----
  Check(RkgDispCalcPort0ClockAlt(25200u) == 25175u && RkgDispCalcPort0ClockAlt(148500u) == 148352u &&
        RkgDispCalcPort0ClockAlt(0u) == 0u && RkgDispCalcPort0ClockAlt(594000u) == 593407u,
        "1000/1001 of 25200, 148500, 0, 594000 khz: 25175, 148352, 0, 593407");
  memset(&Cfg60, 0, sizeof(Cfg60));
  memset(&CfgAlt, 0, sizeof(CfgAlt));
  Check(RkgDispHdptxRopllFromPixelClock(25200u, &Cfg60) == 1u && Cfg60.SdmEn == 0u &&
        RkgDispHdptxRopllFromPixelClock(25175u, &CfgAlt) == 1u && CfgAlt.BitRateKhz == 251750u && CfgAlt.SdmEn == 1u,
        "25200 khz: computed ropll, sdm off; 25175 khz: the 251750 table entry, sdm on");
  memset(Got, 0, sizeof(Got));
  (void)RkgDispCalcPort0SnapClockConfirm(25200u, &Cfg60, Scratch, RKG_DISP_PHY_PLAN_MAX, Got, All, Want60, &Bad);
  (void)RkgDispCalcPort0SnapClockConfirm(25175u, &CfgAlt, Scratch, RKG_DISP_PHY_PLAN_MAX, Got, All, WantAlt, &Bad);
  Check(Want60[4] == 0x00u && WantAlt[4] == 0x4Fu,
        "slot 4 (0x178): the 25200 plan wants 0x%02x, the 25175 plan gives 0x%02x - the board line reads 178:00/4f",
        Want60[4], WantAlt[4]);
  // 假定快照就是 25175 那一档写的样子，按 25200 核对就复现板上那一行：7 项对不上，头两项是 0x178 与 0x190。
  Rc = RkgDispCalcPort0SnapClockConfirm(25200u, &Cfg60, Scratch, RKG_DISP_PHY_PLAN_MAX, WantAlt, All, NULL, &Bad);
  {
    uint32_t NBad = 0u;

    for (i = 0u; i < RKG_DISP_SNAP_PHY_COUNT; i++) {
      NBad += ((Bad >> i) & 1u);
    }
    Check(Rc == 0u && NBad == 7u && (Bad & 0x30u) == 0x30u && (Bad & 0x80Fu) == 0u,
          "a 25175 khz phy0 checked as 25200 khz: %u of 12 differ (bad mask 0x%03x), slots 4 and 5 (0x178, 0x190) among "
          "them, mdiv/sdiv/postdiv equal - the board's '7 of 12 differ: 178:00/4f 190:00/...'", NBad, Bad);
  }
  Check(RkgDispCalcPort0SnapClockConfirm(25175u, &CfgAlt, Scratch, RKG_DISP_PHY_PLAN_MAX, WantAlt, All, NULL, &Bad) ==
        25175u && Bad == 0u, "the same phy0 checked as 25175 khz: confirmed");
}

static void
TestPort0SnapClockCheck (const uint32_t *BoardPhy)
{
  RKG_DISP_PHY_WRITE Scratch[RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_PHY_ROPLL Cfg;
  D37_FLAG           Flag;
  uint32_t           Got[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t           Want[RKG_DISP_SNAP_PHY_COUNT];
  uint32_t           All = (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u;
  uint32_t           Bad = 0u;
  uint32_t           Khz;
  uint32_t           Count;
  uint32_t           Logged;
  uint32_t           Reached;
  uint32_t           Diff;
  uint32_t           i;

  // ---- 板上同一次冷开机：VP2 时序读回（刷新率没测到）与快照 PHY0 12 项，148.5 MHz 一档判一致 ----
  Khz = RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 0u);
  memset(&Cfg, 0, sizeof(Cfg));
  Check(Khz == 148500u && RkgDispHdptxRopllFromPixelClock(Khz, &Cfg) == 1u && Cfg.BitRateKhz == 1485000u,
        "board snapshot clock %u khz has ropll parameters (rate %u)", Khz, Cfg.BitRateKhz);
  Check(RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, BoardPhy, All, Want, &Bad) == 148500u &&
        Bad == 0u, "board phy0 snapshot 7b 7b 11 30 4f 00 03 04 05 05 10 31 vs 148500 khz: confirmed (bad mask 0x%03x)", Bad);
  Diff = 0u;
  for (i = 0u; i < RKG_DISP_SNAP_PHY_COUNT; i++) {
    Diff += (Want[i] != BoardPhy[i]) ? 1u : 0u;
  }
  Check(Diff == 0u, "the 12 expected values from the 148500 khz plan equal the board snapshot slot by slot (wrong %u)", Diff);

  // ---- 刷新率取 50 Hz：同一时序算出 123750 kHz，参数与快照对不上，时钟记 0 ----
  Khz = RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 50u);
  memset(&Cfg, 0, sizeof(Cfg));
  Check(Khz == 123750u && RkgDispHdptxRopllFromPixelClock(Khz, &Cfg) == 1u,
        "board timing with refresh 50 hz: %u khz, ropll rate %u mdiv %u sdiv %u", Khz, Cfg.BitRateKhz, Cfg.Mdiv, Cfg.Sdiv);
  Khz = RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, BoardPhy, All, Want, &Bad);
  Check(Khz == 0u && Bad != 0u && (Bad & 1u) != 0u,
        "123750 khz vs the board phy0 snapshot: not confirmed, snapshot clock 0 (bad mask 0x%03x, mdiv want 0x%02x got "
        "0x%02x)", Bad, Want[0], BoardPhy[0]);

  // ---- 固件设 1080p50（推算）：刷新率没测到按 60 Hz 算成 178200 kHz，判不一致；测到 50 Hz 时算出 148500 判一致 ----
  Khz = RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL_P50, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 0u);
  memset(&Cfg, 0, sizeof(Cfg));
  Check(Khz == 178200u && RkgDispHdptxRopllFromPixelClock(Khz, &Cfg) == 1u,
        "1080p50 timing (total 2640x1125), refresh not measured (60 assumed): %u khz", Khz);
  Check(RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, BoardPhy, All, Want, &Bad) == 0u &&
        Bad != 0u, "178200 khz vs a 148.5 mhz phy0 snapshot: not confirmed (bad mask 0x%03x)", Bad);
  Khz = RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL_P50, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 50u);
  memset(&Cfg, 0, sizeof(Cfg));
  Check(Khz == 148500u && RkgDispHdptxRopllFromPixelClock(Khz, &Cfg) == 1u &&
        RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, BoardPhy, All, NULL, &Bad) == 148500u,
        "same timing with a measured 50 hz: %u khz, confirmed", Khz);

  // ---- 单项对不上、没取到、没有参数、缓冲不够：都不认 ----
  Khz = 148500u;
  memset(&Cfg, 0, sizeof(Cfg));
  (void)RkgDispHdptxRopllFromPixelClock(Khz, &Cfg);
  memcpy(Got, BoardPhy, sizeof(Got));
  Got[11] = 0x21u;                          // PLL_PCG 的 POSTDIV 差一档
  Check(RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, Got, All, Want, &Bad) == 0u &&
        Bad == (1u << 11) && Want[11] == 0x31u, "only slot 11 (0x218) differs: bad mask 0x%03x, want 0x%02x", Bad, Want[11]);
  Check(RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, BoardPhy, All & ~(1u << 4), NULL,
                                         &Bad) == 0u && Bad == (1u << 4),
        "slot 4 (0x178) not captured at the snapshot: not confirmed, bad mask 0x%03x", Bad);
  Check(RkgDispCalcPort0SnapClockConfirm(Khz, NULL, Scratch, RKG_DISP_PHY_PLAN_MAX, BoardPhy, All, NULL, &Bad) == 0u &&
        Bad == All, "no ropll parameters: not confirmed, all 12 bits set (0x%03x)", Bad);
  Check(RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, 10u, BoardPhy, All, NULL, &Bad) == 0u && Bad == All &&
        RkgDispCalcPort0SnapClockConfirm(0u, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, BoardPhy, All, NULL, &Bad) == 0u &&
        RkgDispCalcPort0SnapClockConfirm(Khz, &Cfg, Scratch, RKG_DISP_PHY_PLAN_MAX, NULL, All, NULL, &Bad) == 0u,
        "plan buffer of 10 entries, clock 0, or no snapshot values: not confirmed");

  // ---- 快照时钟为 0：换模式在第 0 步拒绝、一笔不写；连续三次只写一行 ----
  Count = 0u;
  Logged = 0u;
  Check(D37Step0(148500u, 1u, &Count, &Logged) == 1u && Count == 0u && Logged == 0u,
        "snapshot clock 148500 khz: step 0 passes, no count, no line");
  memset(&Flag, 0, sizeof(Flag));
  Reached = D37Step0(0u, 1u, &Count, &Logged);
  D37SetMode(&Flag, Reached);
  Check(Reached == 0u && Flag.Touched == 0u && RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_CHECK) == 0u &&
        D37Restore(&Flag, 1u) == 0u,
        "snapshot clock 0: refused at step 0 although the prep check would pass; phy0 not touched, no write back, no "
        "retry, stop does not re-initialize phy0");
  Reached = D37Step0(0u, 1u, &Count, &Logged);
  Reached |= D37Step0(0u, 1u, &Count, &Logged);
  Check(Reached == 0u && Count == 3u && Logged == 1u,
        "three refusals in a row: one E line, then counted (count %u, lines %u)", Count, Logged);
  Check(RkgDispCalcPort0NoClock(0u, &Count) == 4u,
        "the write back skip for the same reason shares the count and is not logged again (count %u)", Count);
  Count = 0xFFFFFFFFu;
  Check(RkgDispCalcPort0NoClock(0u, &Count) == 0xFFFFFFFFu && Count == 0xFFFFFFFFu && RkgDispCalcPort0NoClock(0u, NULL) == 1u,
        "the count stops at 0xffffffff (still a refusal, not logged); no counter: refuse and log");
}

void
TestPort0Relock (void)
{
  static const RKG_DISP_PHY_ROPLL kDoc1485 = { 1485000u, 123u, 123u, 1u, 1u, 3u, 1u, 4u, 0u, 3u, 5u, 5u, 16u };
  const RKG_DISP_PORT_HW *Hw0 = &RkgDispPortHw[RKG_DISP_PORT0];
  RKG_DISP_SNAP_ITEM      It;
  RKG_DISP_PHY_ROPLL      Cfg;
  RKG_DISP_PHY_ROPLL      Cfg720;
  PHY_FAKE                F;
  D37_FLAG                Flag;
  uint32_t                Seq[96];                 // 写回步骤 1 relock + 72 笔写 + 1 commit = 74
  uint32_t                At[96];
  uint32_t                N;
  uint32_t                Covered = 0u;
  uint32_t                Writes = 0u;
  uint32_t                Relocks = 0u;
  uint32_t                Commits = 0u;
  uint32_t                RelockAt = 0xFFFFFFFFu;
  uint32_t                CommitAt = 0xFFFFFFFFu;
  uint32_t                Bad;
  uint32_t                First = 0u;
  uint32_t                Cru;
  uint32_t                Khz;
  uint32_t                i;

  Section("DSP-HDMI-P0SW port0 relock");

  // ---- 写回步骤表：PHY0 一块是排在最前面的"重走初始化"一步，不是 12 笔写 ----
  N = D37RestoreWalk(1u, Seq, At, 96u, &Covered);
  for (i = 0u; i < N; i++) {
    if (Seq[i] == D37_STEP_WRITE) {
      Writes++;
    } else if (Seq[i] == D37_STEP_COMMIT) {
      Commits++;
      CommitAt = i;
    } else if (Seq[i] == D37_STEP_RELOCK) {
      Relocks++;
      RelockAt = i;
    }
  }
  Check(N == 77u && Writes == 74u && Commits == 2u && Relocks == 1u && Covered == RKG_DISP_SNAP_PHY_COUNT,
        "phy0 touched: 1 phy0 relock, 74 item writes (grf 2 + vp2 16 + if 2 + hdmi0 11 + mixers 8 + cluster 2x10 + "
        "cursor 6 + esmart2 9), 2 cfg_done, 12 phy0 items not written one by one (steps %u, writes %u, commits %u, relocks %u, covered %u)",
        N, Writes, Commits, Relocks, Covered);
  Check(RelockAt == 0u && CommitAt == N - 1u && N > 1u && Seq[1] == D37_STEP_WRITE && At[1] == 0u,
        "the phy0 relock is step 0, before the first item write (restore index 0) and before both cfg_done commits "
        "(last step %u) (relock step %u, commit step %u)", N - 1u, RelockAt, CommitAt);
  Writes = 0u;
  Relocks = 0u;
  N = D37RestoreWalk(0u, Seq, At, 96u, &Covered);
  for (i = 0u; i < N; i++) {
    Writes += (Seq[i] == D37_STEP_WRITE) ? 1u : 0u;
    Relocks += (Seq[i] == D37_STEP_RELOCK) ? 1u : 0u;
  }
  Check(N == 76u && Writes == 74u && Relocks == 0u && Covered == RKG_DISP_SNAP_PHY_COUNT && Seq[0] == D37_STEP_WRITE,
        "phy0 untouched: no relock, the same 74 item writes and 2 cfg_done, phy0 not written (steps %u, relocks %u)", N,
        Relocks);
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_SNAP_ITEM_COUNT; i++) {
    (void)RkgDispCalcSnapRestoreItem(i, &It);
    if ((RkgDispCalcSnapRestoreWrites(i) == 0u) != (It.Block == RKG_DISP_SNAP_BLK_PHY)) {
      Bad++;
    }
  }
  Check(Bad == 0u && RkgDispCalcSnapRestoreWrites(RKG_DISP_SNAP_ITEM_COUNT) == 0u &&
        RkgDispCalcSnapRestoreWrites(0xFFFFFFFFu) == 0u,
        "all 56 restore indices: written item by item unless phy0; index 56 and 0xffffffff not written (wrong %u)", Bad);
  Check(RkgDispCalcSnapRestoreRelock(0u) == 0u && RkgDispCalcSnapRestoreRelock(1u) == 1u &&
        RkgDispCalcSnapRestoreRelock(0xFFFFFFFFu) == 1u, "relock decision: flag 0 -> no, 1 / 0xffffffff -> yes");

  // ---- "PHY0 动过"标志：什么时候停止设备会重走 ----
  memset(&Flag, 0, sizeof(Flag));
  Check(D37Restore(&Flag, 1u) == 0u && Flag.Touched == 0u,
        "no mode change since the snapshot: stop does not re-initialize phy0");
  D37SetMode(&Flag, 0u);
  Check(D37Restore(&Flag, 1u) == 0u && Flag.Touched == 0u,
        "mode change refused at step 0 (prep check, nothing written): stop does not re-initialize phy0");
  memset(&Flag, 0, sizeof(Flag));
  D37SetMode(&Flag, 1u);
  Check(Flag.Touched == 1u, "mode change reached step 1 (phy0 pll written): flag set, and it stays set on success");
  Check(D37Restore(&Flag, 1u) == 1u && Flag.Touched == 0u,
        "mode change succeeded, then stop: phy0 re-initialized, flag cleared");
  Check(D37Restore(&Flag, 1u) == 0u && Flag.Relocks == 1u,
        "a second stop (post release, then stop device): no second relock (relocks %u)", Flag.Relocks);
  memset(&Flag, 0, sizeof(Flag));
  D37SetMode(&Flag, 1u);
  Check(D37Restore(&Flag, 1u) == 1u && Flag.Touched == 0u,
        "mode change failed at step 3: the commit-fail write back re-initializes phy0 and clears the flag");
  Check(D37Restore(&Flag, 1u) == 0u && Flag.Relocks == 1u,
        "after that write back, stop does not re-initialize phy0 again (relocks %u)", Flag.Relocks);
  memset(&Flag, 0, sizeof(Flag));
  D37SetMode(&Flag, 1u);
  Check(D37Restore(&Flag, 0u) == 1u && Flag.Touched == 1u && D37Restore(&Flag, 1u) == 1u && Flag.Touched == 0u &&
        D37Restore(&Flag, 1u) == 0u && Flag.Relocks == 2u,
        "relock failed on the commit-fail write back: flag stays set, the retry (or stop) re-initializes again, then "
        "clear (relocks %u)", Flag.Relocks);
  Check(RkgDispCalcPort0PhyTouchedNext(1u, 1u, 1u) == 0u && RkgDispCalcPort0PhyTouchedNext(0u, 0u, 0u) == 0u &&
        RkgDispCalcPort0PhyTouchedNext(0xFFFFFFFFu, 0u, 0u) == 1u,
        "flag rule: relock ok clears it, nothing keeps it, any non-zero old value reads as set");

  // ---- 快照时的像素时钟：喂板上的 VP2 时序读回 ----
  Khz = RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 0u);
  Check(Khz == 148500u, "board vp2 timing (total 2200x1125, active 1920x1080), refresh not measured yet: %u khz", Khz);
  Khz = RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 60u);
  Check(Khz == 148500u, "same timing with a measured 60 Hz: %u khz", Khz);
  Check(RkgDispCalcPort0SnapClockKhz(0u, D37_HTOTAL, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 0u) == 0u,
        "timing not read at start (Valid 0): 0 khz, no relock");
  Check(RkgDispCalcPort0SnapClockKhz(1u, 0u, 0u, 0u, 0u, 0u, 0u) == 0u,
        "all-zero readback: 0 khz (the cea 148.5 mhz fallback is not taken as the firmware clock)");
  Check(RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL, (2000u << 16) | 1000u, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 0u) == 0u &&
        RkgDispCalcPort0SnapClockKhz(1u, D37_HTOTAL, D37_HACT, D37_VTOTAL, D37_VACT, D37_DSPCTRL, 2000u) == 0u,
        "readback with start after end, or a refresh above 1000 Hz: 0 khz");

  // ---- 148.5 MHz 一档：与文档逐项相同 ----
  memset(&Cfg, 0, sizeof(Cfg));
  Check(RkgDispHdptxRopllFromPixelClock(148500u, &Cfg) == 1u, "148500 khz has ropll parameters");
  Check(Cfg.BitRateKhz == kDoc1485.BitRateKhz && Cfg.Mdiv == kDoc1485.Mdiv && Cfg.MdivAfc == kDoc1485.MdivAfc &&
        Cfg.Pdiv == kDoc1485.Pdiv && Cfg.Refdiv == kDoc1485.Refdiv && Cfg.Sdiv == kDoc1485.Sdiv &&
        Cfg.SdmEn == kDoc1485.SdmEn && Cfg.SdmDeno == kDoc1485.SdmDeno && Cfg.SdmNumSign == kDoc1485.SdmNumSign &&
        Cfg.SdmNum == kDoc1485.SdmNum && Cfg.SdcN == kDoc1485.SdcN && Cfg.SdcNum == kDoc1485.SdcNum &&
        Cfg.SdcDeno == kDoc1485.SdcDeno,
        "148.5 mhz entry equals the doc row field by field (rate %u, mdiv %u/%u, pdiv %u, refdiv %u, sdiv %u, sdm_en %u, "
        "deno %u, sign %u, num %u, sdc_n %u, sdc %u/%u)", Cfg.BitRateKhz, Cfg.Mdiv, Cfg.MdivAfc, Cfg.Pdiv, Cfg.Refdiv,
        Cfg.Sdiv, Cfg.SdmEn, Cfg.SdmDeno, Cfg.SdmNumSign, Cfg.SdmNum, Cfg.SdcN, Cfg.SdcNum, Cfg.SdcDeno);
  Check(memcmp(&Cfg, &RkgDispHdptxRopll1080p60, sizeof(Cfg)) == 0, "and equals the named 1080p60 entry in dispout_hdptx.h");

  // ---- 重走一遍（从全 0 的假寄存器起）：12 个锁相环寄存器等于板上快照，三个复位最后全放开 ----
  PhyFakeReset(&F);
  Cru = 0u;
  Check(D37Relock(&Cfg, &F, &Cru) == 1, "port 0 relock plans at 148500 khz build and run");
  Bad = D37PhyDiff(&F, kD37BoardPhy, &First);
  Check(Bad == 0u, "after the relock the 12 phy0 pll registers (snapshot masks) equal the board snapshot (wrong %u, "
        "first slot %u)", Bad, First);
  Check((Cru & (Hw0->ResetInitBit | Hw0->ResetCmnBit | Hw0->ResetLaneBit)) == 0u,
        "softrst_con03 after the relock: init/cmn/lane all released (0x%04x)", Cru);

  // ---- 1080p -> 720p 在第 3 步（控制器）失败：锁相环停在 720p、lane 复位置着，写回后回到固件的 1080p ----
  memset(&Cfg720, 0, sizeof(Cfg720));
  PhyFakeReset(&F);
  Cru = 0u;
  Check(RkgDispHdptxRopllFromPixelClock(74250u, &Cfg720) == 1u && D37Relock(&Cfg720, &F, &Cru) == 1,
        "setup: phy0 programmed for 720p (74250 khz, mdiv %u, sdiv %u)", Cfg720.Mdiv, Cfg720.Sdiv);
  Cru = Hw0->ResetLaneBit;                  // 换模式第 1 步置位的 lane 复位：第 4 步才放，第 3 步失败时还置着
  Bad = D37PhyDiff(&F, kD37BoardPhy, &First);
  Check(Bad != 0u, "before the write back the phy0 pll registers differ from the board snapshot (%u item(s))", Bad);
  Check(D37Relock(&Cfg, &F, &Cru) == 1, "write back: relock plans at the snapshot clock 148500 khz run");
  Bad = D37PhyDiff(&F, kD37BoardPhy, &First);
  Check(Bad == 0u && (Cru & Hw0->ResetLaneBit) == 0u,
        "after the write back: pll registers equal the board snapshot (wrong %u) and the lane reset 0x%x is released "
        "(softrst_con03 0x%04x)", Bad, Hw0->ResetLaneBit, Cru);
  Check(Hw0->ResetLaneBit == 0x2000u && Hw0->ResetModeOff == D37_SRST3,
        "the lane reset the old 12-register write back never touched is softrst_con03 bit13 (0x%x at +0x%03x)",
        Hw0->ResetLaneBit, Hw0->ResetModeOff);

  TestPort0SnapClockCheck(kD37BoardPhy);
  TestPort0ClockVerdict();
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 layer snap：快照加第一个口所用图层 ESMART2 的窗口几何
// =====================================================================================================================
// 驱动的走法（dispout_mode.c）：取快照时按项表读 ESMART2 的 9 项、存"原值 & 掩码"；换模式第 6 步按
// RkgDispCalcLayerWindowWrites 逐笔读改写窗口；停止设备与换模式失败的写回按写回顺序逐项 RkgDispCalcSnapMerge，
// 整张表只在 DSP_IF_CTRL 之后发一笔 CFG_DONE。这里用一块假的 ESMART2 寄存器窗照这个顺序走。
// 固件原值：ESMART2 没被 Linux 显示驱动用（dri-0-state.txt 里 Esmart2-win0 没有挂 fb），MST 0xE76E0000 与 Windows 开机快照记下的固件
// 扫描地址相同，所以是固件留下的值：CTRL0 0x4、CTRL1 0xD0C0、AXI 0x2、REGION0_CTRL 0x1、MST 0xE76E0000、VIR 0x780、
// ACT_INFO 0x0437077F、DSP_INFO 0x0437077F、DSP_ST 0、SCL_CTRL 0x44、SCL_FACTOR 0、+0x38 0x10001000。
// Windows 旧显示驱动开机读回的 region0 ctrl 0x00000001、vir 0x00000780 与它相同。
typedef struct {
  uint32_t R[D38_WIN_WORDS];
} D38_WIN;

// 假窗口里某个偏移的寄存器；不在 ESMART2 窗口块内回 NULL。
static uint32_t *
D38Reg (D38_WIN *W, uint32_t Off)
{
  if (Off < D38_WIN_BASE || Off >= D38_WIN_BASE + 4u * D38_WIN_WORDS || (Off & 3u) != 0u) {
    return NULL;
  }
  return &W->R[(Off - D38_WIN_BASE) / 4u];
}

// 填固件原值（上面那 12 个字，其余为 0）。
static void
D38Firmware (D38_WIN *W)
{
  memset(W, 0, sizeof(*W));
  *D38Reg(W, 0x1C00u) = 0x00000004u;
  *D38Reg(W, 0x1C04u) = 0x0000D0C0u;
  *D38Reg(W, 0x1C08u) = 0x00000002u;
  *D38Reg(W, 0x1C10u) = 0x00000001u;
  *D38Reg(W, 0x1C14u) = 0xE76E0000u;
  *D38Reg(W, 0x1C1Cu) = 0x00000780u;
  *D38Reg(W, 0x1C20u) = 0x0437077Fu;
  *D38Reg(W, 0x1C24u) = 0x0437077Fu;
  *D38Reg(W, 0x1C30u) = 0x00000044u;
  *D38Reg(W, 0x1C38u) = 0x10001000u;
}

// 换模式第 6 步（RkgDispModePort0Layer）：每笔只动本项的掩码位。回写了几笔，有一笔落在窗口块外回 0。
static uint32_t
D38Layer (D38_WIN *W, uint64_t Pa, uint32_t Width, uint32_t Height, uint32_t Pitch)
{
  RKG_DISP_WIN_WRITE Wr[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_GEOM  Geom;                       // 1:1 的窗口几何
  uint32_t           N;
  uint32_t           i;

  RkgDispCalcGeomIdentity(Width, Height, Pitch, &Geom);
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, Pa, &Geom, Wr, RKG_DISP_LAYER_WRITES);

  for (i = 0u; i < N; i++) {
    uint32_t *R = D38Reg(W, Wr[i].Off);

    if (R == NULL) {
      return 0u;
    }
    *R = (*R & ~Wr[i].Mask) | (Wr[i].Val & Wr[i].Mask);
  }
  return N;
}

// 取快照：正向表里 ESMART2 的项按槽号存"原值 & 掩码"。回存了几项。
static uint32_t
D38Snap (D38_WIN *W, uint32_t *Saved)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           N = 0u;
  uint32_t           i;

  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t *R;

    if (RkgDispCalcSnapItem(i, &It) == 0u || It.Block != RKG_DISP_SNAP_BLK_WIN || It.Slot >= RKG_DISP_SNAP_WIN_COUNT ||
        (R = D38Reg(W, It.Off)) == NULL) {
      continue;
    }
    Saved[It.Slot] = *R & It.Mask;
    N++;
  }
  return N;
}

// 写回（RkgDispModeRestoreBody 的逐项部分）：按写回顺序走整张表，ESMART2 的项读改写，别的块在这里不模拟。
// *FirstWin / *LastWin 回 ESMART2 第一笔与最后一笔的写回下标，*Commit 回提交点下标、*Commits 回提交笔数。回写了几笔。
static uint32_t
D38Restore (D38_WIN *W, const uint32_t *Saved, uint32_t *FirstWin, uint32_t *LastWin, uint32_t *Commit,
            uint32_t *Commits)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           N = 0u;
  uint32_t           i;

  *FirstWin = 0xFFFFFFFFu;
  *LastWin = 0xFFFFFFFFu;
  *Commit = 0xFFFFFFFFu;
  *Commits = 0u;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t *R;

    if (RkgDispCalcSnapRestoreItem(i, &It) == 0u) {
      break;
    }
    if (RkgDispCalcSnapCommitAfter(i) != 0u) {
      *Commit = i;
      (*Commits)++;
    }
    if (It.Block != RKG_DISP_SNAP_BLK_WIN || RkgDispCalcSnapRestoreWrites(i) == 0u || It.Slot >= RKG_DISP_SNAP_WIN_COUNT ||
        (R = D38Reg(W, It.Off)) == NULL) {
      continue;
    }
    *R = RkgDispCalcSnapMerge(*R, Saved[It.Slot], It.Mask);
    if (*FirstWin == 0xFFFFFFFFu) {
      *FirstWin = i;
    }
    *LastWin = i;
    N++;
  }
  return N;
}

void
TestPort0LayerSnap (void)
{
  static const uint32_t kOff[9] = { 0x1C34u, 0x1C30u, 0x1C04u, 0x1C10u, 0x1C1Cu, 0x1C20u, 0x1C24u, 0x1C28u, 0x1C00u };
  static const uint32_t kMask[9] = { 0xFFFFFFFFu, 0x000000FFu, 0x80000000u, 0x0000033Fu, 0xFFFFFFFFu,
                                     0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0000000Eu };
  static const char *kName[9] = { "scl_factor", "scl_ctrl [7:0]", "ctrl1 ymirror bit31", "region0_ctrl format + win_en",
                                  "vir (pitch)", "act_info", "dsp_info", "dsp_st (position)", "ctrl0 csc [3:1]" };
  RKG_DISP_SNAP_ITEM It;
  RKG_DISP_LAYER_WIN Win;
  RKG_DISP_WIN_WRITE Wr[RKG_DISP_LAYER_WRITES];
  D38_WIN            W;
  D38_WIN            Fw;
  uint32_t           Saved[RKG_DISP_SNAP_WIN_COUNT];
  uint32_t           N;
  uint32_t           i;
  uint32_t           j;
  uint32_t           Bad;
  uint32_t           Union;
  uint32_t           FirstWin;
  uint32_t           LastWin;
  uint32_t           Commit;
  uint32_t           Commits;

  Section("DSP-HDMI-P0SW port0 layer snap");

  // ---- 项表的 ESMART2 块：9 项，正向下标 41～49，逐项对偏移与掩码 ----
  for (i = 0u; i < 9u; i++) {
    It.Block = 0xFFFFFFFFu;
    It.Off = 0u;
    It.Mask = 0u;
    Check(RkgDispCalcSnapItem(41u + i, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == i &&
          It.Off == kOff[i] && It.Mask == kMask[i], "esmart2[%u] %s: got 0x%04x/0x%08x want 0x%04x/0x%08x", i, kName[i],
          It.Off, It.Mask, kOff[i], kMask[i]);
  }
  Check(RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Win) == 1u && Win.Offset == D38_WIN_BASE &&
        RKG_DISP_MST_OFF_PORT0 - RKG_DISP_WIN_YRGB_MST_OFF == D38_WIN_BASE,
        "esmart2 block base 0x%04x = the window table entry = port 0 mst offset 0x%04x - 0x14", Win.Offset,
        RKG_DISP_MST_OFF_PORT0);

  // ---- 与换模式第 6 步对得上：每笔写的偏移都在快照里、掩码是同一偏移各笔的并集，只有 YRGB_MST 不在 ----
  {
    RKG_DISP_WIN_GEOM GeomId;                    // 1:1 的窗口几何

    RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &GeomId);
    N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, 0xE8000000ull, &GeomId, Wr, RKG_DISP_LAYER_WRITES);
  }
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    uint32_t Found = 0u;

    Union = 0u;
    for (j = 0u; j < N; j++) {
      Union |= (Wr[j].Off == Wr[i].Off) ? Wr[j].Mask : 0u;
    }
    for (j = 0u; j < RkgDispCalcSnapItemCount(); j++) {
      (void)RkgDispCalcSnapItem(j, &It);
      if (It.Off == Wr[i].Off) {
        Found++;
        if (It.Block != RKG_DISP_SNAP_BLK_WIN || It.Mask != Union) {
          Bad++;
        }
      }
    }
    if ((Wr[i].Off == RKG_DISP_MST_OFF_PORT0) != (Found == 0u) || Found > 1u) {
      Bad++;
    }
  }
  Check(N == RKG_DISP_LAYER_WRITES && Bad == 0u,
        "the 11 layer writes of step 6: every offset but yrgb_mst 0x%04x is one esmart2 item whose mask is the union of "
        "that offset's writes; yrgb_mst is in no item (violations %u)", RKG_DISP_MST_OFF_PORT0, Bad);

  // ---- 板上固件原值：取快照 → 1080p → 720p → 停止设备，写回后 9 项等于换模式前的值 ----
  D38Firmware(&Fw);
  W = Fw;
  memset(Saved, 0xEE, sizeof(Saved));
  Check(D38Snap(&W, Saved) == 9u && Saved[3] == 0x1u && Saved[4] == 0x780u && Saved[5] == 0x0437077Fu &&
        Saved[2] == 0x0u && Saved[8] == 0x4u,
        "snapshot of the firmware values: region0 0x%x, vir 0x%x, act 0x%08x, ctrl1 & bit31 0x%x, ctrl0 & 0xE 0x%x",
        Saved[3], Saved[4], Saved[5], Saved[2], Saved[8]);
  Check(D38Layer(&W, 0xE8000000ull, 1920u, 1080u, 7680u) == RKG_DISP_LAYER_WRITES && *D38Reg(&W, 0x1C14u) == 0xE8000000u,
        "1080p (1920x1080, pitch 7680) written over the firmware window, mst now 0x%08x", *D38Reg(&W, 0x1C14u));
  Bad = 0u;
  for (i = 0u; i < 9u; i++) {
    Bad += (*D38Reg(&W, kOff[i]) != *D38Reg(&Fw, kOff[i])) ? 1u : 0u;
  }
  Check(Bad == 0u, "the 1080p window the driver writes equals the firmware window in all 9 items (differ %u)", Bad);
  Check(D38Layer(&W, 0xE9000000ull, 1280u, 720u, 5120u) == RKG_DISP_LAYER_WRITES && *D38Reg(&W, 0x1C1Cu) == 0x500u &&
        *D38Reg(&W, 0x1C20u) == 0x02CF04FFu && *D38Reg(&W, 0x1C24u) == 0x02CF04FFu,
        "720p (1280x720, pitch 5120): vir 0x%x, act 0x%08x, dsp_info 0x%08x", *D38Reg(&W, 0x1C1Cu), *D38Reg(&W, 0x1C20u),
        *D38Reg(&W, 0x1C24u));
  *D38Reg(&W, 0x1C10u) |= 0x1000u;        // REGION0_CTRL 掩码外的一位（别的功能）：写回不该碰它
  N = D38Restore(&W, Saved, &FirstWin, &LastWin, &Commit, &Commits);
  Bad = 0u;
  for (i = 0u; i < 9u; i++) {
    if (kOff[i] == 0x1C10u) {
      Bad += (*D38Reg(&W, kOff[i]) != (*D38Reg(&Fw, kOff[i]) | 0x1000u)) ? 1u : 0u;
    } else {
      Bad += (*D38Reg(&W, kOff[i]) != *D38Reg(&Fw, kOff[i])) ? 1u : 0u;
    }
  }
  Check(N == 9u && Bad == 0u, "stop after 720p: the 9 esmart2 items are back to the firmware values (vir 0x%x, act 0x%08x, "
        "dsp_info 0x%08x), the region0 bit outside the mask survives (written %u, differ %u)", *D38Reg(&W, 0x1C1Cu),
        *D38Reg(&W, 0x1C20u), *D38Reg(&W, 0x1C24u), N, Bad);
  Check(*D38Reg(&W, 0x1C14u) == 0xE9000000u && *D38Reg(&W, 0x1C08u) == 0x2u && *D38Reg(&W, 0x1C38u) == 0x10001000u,
        "the item-by-item write back leaves yrgb_mst (0x%08x; the commit point writes FwScanPa, D39), axi_ctrl and +0x38 "
        "alone", *D38Reg(&W, 0x1C14u));
  Check(FirstWin == 65u && LastWin == 73u && Commits == 2u && Commit == 73u && Commit == LastWin,
        "esmart2 is written after the cluster/mixer and cursor items (restore index %u..%u), the second cfg_done comes "
        "right after the last esmart2 item (index %u, %u commits)",
        FirstWin, LastWin, Commit, Commits);

  // ---- 换模式失败（第 3 步，图层还没写）的写回：窗口本来就是快照值，照样每项写一笔、值不变 ----
  W = Fw;
  N = D38Restore(&W, Saved, &FirstWin, &LastWin, &Commit, &Commits);
  Check(N == 9u && memcmp(&W, &Fw, sizeof(W)) == 0,
        "write back with the window untouched (failure before step 6, or stop without a mode change): 9 writes, the "
        "whole window unchanged");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 scan pick：端口 0 只扫长度够当前窗口的缓冲
// =====================================================================================================================
// RkgDispCalcPort0ScanPick 判一块缓冲（行距 × 高）装不装得下端口 0 的当前窗口（RKG_DISP.Port0.Port0Win）。驱动现在只在按快照
// 写回之前用它判固件帧缓冲装不装得下窗口；翻页与翻页之外的重写（恢复、显示器唤醒）按 RkgDispCalcDeskFlipPlan 选写法，
// 配不上就不写本口、不改扫固件帧缓冲（D138）。下面的假端口 0 按"配不上就扫固件帧缓冲"走一遍，核的是这个判定本身与
// "生效的地址够不够生效的窗口"这条不变量，不是翻页的现行走法。按快照写回
// 在 DSP_IF_CTRL 之后那一笔 CFG_DONE 之前写
// MST = 固件帧缓冲，之后 Port0Win 记成快照的窗口（dispout_mode.c）。这里用一个假的端口 0 照这个顺序走：窗口与 MST 各有
// 影子与生效两份，CFG_DONE 把影子搬进生效；每次提交都核一次"生效的地址够不够生效的窗口"，不够就是 VOP2 越界读。
// 板上值：固件帧缓冲 0xE76E0000、源 0 的缓冲 0xDEC20000；
// 源 0 提交 1920x1080 stride 7680；固件窗口 ACT_INFO
// 0x0437077F、VIR 0x780。720p 的 ACT_INFO 0x02CF04FF、
// VIR 0x500 是第 6 步按 1280x720 pitch 5120 写出的值（D38 核过）。0xE9000000 起的几块缓冲地址是设想值。
#define D39_FW_PA     0xe76e0000ull
#define D39_BOOT_PA   0xdec20000ull
#define D39_B720_A    0xe9000000ull
#define D39_B720_B    0xe9400000ull
#define D39_B1080     0xea000000ull
#define D39_LEN_1080  (7680ull * 1080u)
#define D39_LEN_720   (5120ull * 720u)

typedef struct {
  uint64_t WinShadow;     // ESMART2 窗口（打包），影子
  uint64_t WinLive;       // 生效
  uint64_t MstShadow;
  uint64_t MstLive;
  uint64_t Port0Win;      // 驱动的窗口记录
  uint64_t ScanPa;        // 源 0 的记账：DPC 报给系统的地址
  uint64_t PendingPa;
  uint32_t Commits;       // CFG_DONE 笔数
  uint32_t MstWrites;     // MST 笔数
  uint32_t BadLive;       // 提交后生效的窗口比生效地址的缓冲长的次数
} D39_PORT;

// 每块缓冲的长度（模拟内存）：固件帧缓冲与 1080p 缓冲 1920x1080x4，720p 缓冲 1280x720x4。
static uint64_t
D39Len (uint64_t Pa)
{
  return (Pa == D39_B720_A || Pa == D39_B720_B) ? D39_LEN_720 : D39_LEN_1080;
}

static void
D39Commit (D39_PORT *P)
{
  uint32_t W;
  uint32_t H;
  uint32_t Pitch;

  P->WinLive = P->WinShadow;
  P->MstLive = P->MstShadow;
  P->Commits++;
  (void)RkgDispCalcPort0WinUnpack(P->WinLive, &W, &H, &Pitch);
  if (RkgDispCalcPort0ScanPick(W, H, Pitch, D39Len(P->MstLive), Pitch, NULL) != RKG_DISP_P0SCAN_BUF) {
    P->BadLive++;
  }
}

// 开机：固件的 1080p 窗口，快照记下它；MST 是源 0 的启动缓冲（1080p）。
static void
D39Boot (D39_PORT *P)
{
  memset(P, 0, sizeof(*P));
  P->WinShadow = P->WinLive = RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x780u);
  P->MstShadow = P->MstLive = D39_BOOT_PA;
  P->Port0Win = P->WinLive;
  P->ScanPa = D39_BOOT_PA;
}

// 每帧翻页（dispout_flip.c 的每帧路径，开关为 1）。回 1 = 端口 0 扫固件帧缓冲（这块只记账）。之后跑一次垂直同步。
static uint32_t
D39Flip (D39_PORT *P, uint64_t Pa, uint32_t Width, uint32_t Height, uint32_t Pitch)
{
  uint32_t W;
  uint32_t H;
  uint32_t WinPitch;

  (void)Width;                               // 缓冲长度按行距 × 高算，宽只进驱动的日志
  (void)RkgDispCalcPort0WinUnpack(P->Port0Win, &W, &H, &WinPitch);
  if (RkgDispCalcPort0ScanPick(W, H, WinPitch, (uint64_t)Pitch * Height, Pitch, NULL) == RKG_DISP_P0SCAN_FW) {
    if (P->MstLive != D39_FW_PA) {
      P->MstShadow = D39_FW_PA;              // 只写地址：MST 与 CFG_DONE 两笔
      P->MstWrites++;
      D39Commit(P);
    }
    P->PendingPa = 0;
    P->ScanPa = Pa;
    return 1u;
  }
  P->MstShadow = Pa;
  P->MstWrites++;
  D39Commit(P);
  P->PendingPa = Pa;
  if (P->MstLive == P->PendingPa) {          // 垂直同步：ISR 读回等于 PendingPa 才记 ScanPa
    P->ScanPa = P->PendingPa;
    P->PendingPa = 0;
  }
  return 0u;
}

// 按快照写回（RkgDispModeRestoreBody 里与窗口、MST 有关的部分）。逐项写回的 ESMART2 项把影子窗口改回快照；提交判断在每项
// 之后照做、不受跳过影响。SkipIfCtrl = 快照时没取到 DSP_IF_CTRL；OldOrder = 跳过的项连提交判断一起
// 跳过、提交前不写 MST）。回发了几笔提交，*At 回提交点的写回下标。
static uint32_t
D39Restore (D39_PORT *P, uint32_t SkipIfCtrl, uint32_t OldOrder, uint32_t *At)
{
  RKG_DISP_SNAP_ITEM It;
  uint64_t           Snap = RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x780u);
  uint32_t           Before = P->Commits;
  uint32_t           i;

  *At = 0xFFFFFFFFu;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t Skip;

    if (RkgDispCalcSnapRestoreItem(i, &It) == 0u) {
      break;
    }
    Skip = (RkgDispCalcSnapRestoreWrites(i) == 0u ||
            (SkipIfCtrl != 0u && It.Block == RKG_DISP_SNAP_BLK_IF && It.Off == RKG_DISP_VOP2_DSP_IF_CTRL)) ? 1u : 0u;
    if (Skip == 0u && It.Block == RKG_DISP_SNAP_BLK_WIN) {
      P->WinShadow = Snap;
    }
    if (OldOrder != 0u && Skip != 0u) {
      continue;
    }
    if (RkgDispCalcSnapCommitAfter(i) != 0u) {
      if (OldOrder == 0u && It.Block == RKG_DISP_SNAP_BLK_WIN && P->MstLive != D39_FW_PA) {
        P->MstShadow = D39_FW_PA;
        P->MstWrites++;
      }
      D39Commit(P);
      *At = i;
    }
  }
  P->Port0Win = Snap;
  return P->Commits - Before;
}

// 停止设备的交还（RkgDispStopHandover）：MST 不是固件帧缓冲时写 MST 与 CFG_DONE。Before 是写回之前的 MST。
// 回 1 = 走"写回那一笔已换好地址、照样等 2 帧"那一支。
static uint32_t
D39Handover (D39_PORT *P, uint64_t Before)
{
  if (P->MstLive == D39_FW_PA) {
    return (RkgDispCalcScanAddrUsable(Before) != 0u && Before != D39_FW_PA) ? 1u : 0u;
  }
  P->MstShadow = D39_FW_PA;
  P->MstWrites++;
  D39Commit(P);
  return 0u;
}

void
TestPort0ScanPick (void)
{
  const char *Why = NULL;
  uint64_t    Fw1080 = RkgDispCalcPort0WinPack(1920u, 1080u, 7680u);
  uint64_t    W720 = RkgDispCalcPort0WinPack(1280u, 720u, 5120u);
  uint64_t    Win;
  uint32_t    W = 0xEEu;
  uint32_t    H = 0xEEu;
  uint32_t    Pitch = 0xEEu;
  uint32_t    N;
  uint32_t    At;
  uint32_t    Held;
  uint32_t    Writes;
  D39_PORT    P;

  Section("DSP-HDMI-P0SW port0 scan pick");

  // ---- 窗口打包与由 ESMART2 读回算窗口 ----
  Win = RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x780u);
  Check(Win == Fw1080 && RkgDispCalcPort0WinUnpack(Win, &W, &H, &Pitch) == 1u && W == 1920u && H == 1080u &&
        Pitch == 7680u, "board firmware window act_info 0x0437077f vir 0x780 -> %ux%u pitch %u", W, H, Pitch);
  Check(RkgDispCalcPort0WinFromRegs(0x02CF04FFu, 0x500u) == W720,
        "720p window written by step 6 (act_info 0x02cf04ff, vir 0x500) -> 1280x720 pitch 5120");
  Check(RkgDispCalcPort0WinFromRegs(0u, 0u) == 0u && RkgDispCalcPort0WinFromRegs(0xFFFFFFFFu, 0xFFFFu) == 0u &&
        RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x100u) == 0u,
        "unusable readbacks give 0 (not known): all zero, act_info 0xffffffff (65536 wide), vir 0x100 (pitch < width x 4)");
  Check(RkgDispCalcPort0WinPack(0u, 1080u, 7680u) == 0u && RkgDispCalcPort0WinPack(1920u, 0u, 7680u) == 0u &&
        RkgDispCalcPort0WinPack(0x10000u, 1u, 0x40000u) == 0u && RkgDispCalcPort0WinPack(1920u, 1080u, 7676u) == 0u,
        "pack refuses zero width/height, 17-bit width and a pitch that does not hold a row");
  W = H = Pitch = 0xEEu;
  Check(RkgDispCalcPort0WinUnpack(0u, &W, &H, &Pitch) == 0u && W == 0u && H == 0u && Pitch == 0u &&
        RkgDispCalcPort0WinUnpack(((uint64_t)100u << 32) | ((uint64_t)1080u << 16) | 1920u, NULL, NULL, NULL) == 0u,
        "unpack of 0 or of a pitch below width x 4 gives 0 and zero outputs; null outputs are allowed");

  // ---- 判定的四组 ----
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, D39_LEN_720, 5120u, &Why) == RKG_DISP_P0SCAN_FW && Why != NULL,
        "1080p window, 720p buffer (3686400 < 8294400 bytes): firmware framebuffer (%s)", Why);
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, D39_LEN_1080, 7680u, &Why) == RKG_DISP_P0SCAN_BUF,
        "1080p window, 1080p buffer: write the buffer (%s)", Why);
  Check(RkgDispCalcPort0ScanPick(1280u, 720u, 5120u, D39_LEN_1080, 7680u, &Why) == RKG_DISP_P0SCAN_BUF &&
        strstr(Why, "pitch differs") != NULL, "720p window, 1080p buffer: write the buffer, no overread (%s)", Why);
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, 8192ull * 1080u, 8192u, &Why) == RKG_DISP_P0SCAN_BUF &&
        strstr(Why, "pitch differs") != NULL, "pitch differs, buffer pitch 8192 over a 7680 window: write it (%s)", Why);
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 8192u, D39_LEN_1080, 7680u, &Why) == RKG_DISP_P0SCAN_FW,
        "pitch differs, 1080p buffer pitch 7680 under a window of pitch 8192 (8294400 < 8847360): firmware framebuffer");
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, D39_LEN_1080 - 1u, 7680u, NULL) == RKG_DISP_P0SCAN_FW &&
        RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, 0u, 0u, NULL) == RKG_DISP_P0SCAN_FW,
        "one byte short, or an empty buffer: firmware framebuffer");
  Check(RkgDispCalcPort0ScanPick(0u, 0u, 0u, D39_LEN_720, 5120u, &Why) == RKG_DISP_P0SCAN_BUF && strstr(Why, "not known"),
        "window not known (Port0Win 0): write the buffer as before (%s)", Why);
  // 板上真实输入：固件窗口（快照读回）配源 0 提交的 1920x1080 stride 7680。开关为 1 时第一次翻页走这条，不能判固件帧缓冲。
  (void)RkgDispCalcPort0WinUnpack(RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x780u), &W, &H, &Pitch);
  Check(RkgDispCalcPort0ScanPick(W, H, Pitch, 7680ull * 1080u, 7680u, NULL) == RKG_DISP_P0SCAN_BUF,
        "board: firmware window from the snapshot and the committed 1920x1080 stride 7680: the buffer is written");

  // ---- 序列一：1080p 固件 → 换 720p 在第 3 步失败 → 送来 720p 缓冲翻页 ----
  D39Boot(&P);
  Check(D39Flip(&P, D39_BOOT_PA, 1920u, 1080u, 7680u) == 0u && P.MstLive == D39_BOOT_PA && P.ScanPa == D39_BOOT_PA,
        "boot: the 1080p buffer 0xdec20000 is scanned and reported");
  Check((RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_CTRL) & RKG_DISP_P0SET_FAIL_RESTORE) != 0u &&
        D39Restore(&P, 0u, 0u, &At) == 2u && P.MstLive == D39_FW_PA && P.WinLive == Fw1080 && P.Port0Win == Fw1080,
        "720p fails at step 3: the write back puts the 1080p window and the firmware framebuffer in the same second cfg_done");
  Writes = P.MstWrites;
  Held = D39Flip(&P, D39_B720_A, 1280u, 720u, 5120u);
  Held += D39Flip(&P, D39_B720_B, 1280u, 720u, 5120u);
  Check(Held == 2u && P.MstLive == D39_FW_PA && P.MstWrites == Writes && P.ScanPa == D39_B720_B && P.PendingPa == 0u,
        "720p flips: port 0 stays on the firmware framebuffer with no write, the flip is reported (scan pa 0x%llx)",
        (unsigned long long)P.ScanPa);
  Check(P.BadLive == 0u, "no committed state scans a buffer shorter than the window (%u)", P.BadLive);

  // ---- 写回的提交点：DSP_IF_CTRL 没取到时仍照发两笔（第 1 笔在 19，第 2 笔在 73） ----
  D39Boot(&P);
  N = D39Restore(&P, 1u, 0u, &At);
  Check(N == 2u && At == 73u, "dsp_if_ctrl not in the snapshot: still two cfg_done commits, last at restore index %u", At);
  D39Boot(&P);
  N = D39Restore(&P, 0u, 0u, &At);
  Check(N == 2u && At == 73u, "dsp_if_ctrl in the snapshot: two cfg_done commits, last at index %u", At);

  D39Boot(&P);
  P.MstShadow = P.MstLive = D39_FW_PA;       // 没换过模式、端口 0 已在固件帧缓冲（例如目标 0 离开过拓扑）
  Check(D39Restore(&P, 0u, 0u, &At) == 2u && D39Handover(&P, D39_FW_PA) == 0u && P.BadLive == 0u,
        "stop with port 0 already on the firmware framebuffer: no address write, the handover takes the 'already' path");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 fw fit：目标 0 离开拓扑时按长度判能否改扫固件帧缓冲
// =====================================================================================================================
// 驱动的走法（dispout_vidpn.c 的 RkgDispCommitPort0Left）：RkgDispCalcPort0ToFw 判要换之后，RkgDispCalcPort0FwFit 拿
// RKG_DISP.Port0.Port0Win 与固件帧缓冲（AcquireInfo 的宽、高、行距）比长度：窗口的行距 × 高不超过 7680 × 1080 = 8294400 字节
// 就换。Port0Win 为 0（不知道）或固件帧缓冲的几何不知道时按已生效模式判。D36 的提交序列走的是同一个判定。
// 板上值：固件帧缓冲 1920×1080、行距 7680；快照读回的
// 固件窗口 ACT_INFO 0x0437077F、VIR 0x780；
// 第二台换到的 2560×1440、行距 10240。720p 的 ACT_INFO 0x02CF04FF、
// VIR 0x500 是第 6 步按 1280x720 pitch 5120 写出的值（D38 核过）；1360×768、1600×1200 的窗口按第 6 步的写法取行距 = 宽 × 4。
#define D40_FW_W      1920u
#define D40_FW_H      1080u
#define D40_FW_PITCH  7680u

// 按已生效模式的判定对一组输入给出的结果，原因里要有的词（NULL = 能换、原因为 NULL）。窗口不知道时 FwFit 要给出同样的结果。
typedef struct {
  uint32_t    Valid;
  uint32_t    W;
  uint32_t    H;
  uint32_t    Pitch;
  uint32_t    Fit;
  const char *Word;
} D40_OLD;

static const D40_OLD kD40Old[] = {
  { 0u, 3840u, 2160u, 15360u, 1u, NULL },        // 没换过模式：记录过期也能换
  { 0u, 0u, 0u, 0u, 1u, NULL },
  { 1u, 1920u, 1080u, 7680u, 1u, NULL },
  { 1u, 1280u, 720u, 7680u, 1u, NULL },
  { 1u, 1280u, 720u, 5120u, 0u, "pitch" },       // 三档非 1080p 的已验模式，原判定都拒
  { 1u, 1360u, 768u, 5440u, 0u, "pitch" },
  { 1u, 1600u, 1200u, 6400u, 0u, "larger" },
  { 1u, 2560u, 1440u, 10240u, 0u, "larger" },
  { 1u, 1920u, 1080u, 7684u, 0u, "pitch" },
  { 1u, 0u, 1080u, 7680u, 0u, "geometry" },
};

void
TestPort0FwFit (void)
{
  const uint64_t Fw1080 = RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x780u);
  const uint64_t W720 = RkgDispCalcPort0WinFromRegs(0x02CF04FFu, 0x500u);
  const uint64_t W768 = RkgDispCalcPort0WinPack(1360u, 768u, 5440u);
  const uint64_t W1200 = RkgDispCalcPort0WinPack(1600u, 1200u, 6400u);
  const uint64_t W1440 = RkgDispCalcPort0WinPack(2560u, 1440u, 10240u);
  const uint32_t N = (uint32_t)(sizeof(kD40Old) / sizeof(kD40Old[0]));
  const char    *Why = NULL;
  const char    *Why0 = NULL;
  D36_DISP       S;
  uint32_t       Fit;
  uint32_t       W;
  uint32_t       Bad;
  uint32_t       i;

  Section("DSP-HDMI-P0SW port0 fw fit");

  // ---- 四档已验模式的窗口都放得进固件帧缓冲 ----
  Check(RkgDispCalcPort0FwFit(W720, 1u, 1280u, 720u, 5120u, D40_FW_W, D40_FW_H, D40_FW_PITCH, &Why) == 1u && Why == NULL,
        "window 1280x720 pitch 5120 (act_info 0x02cf04ff, vir 0x500; 3686400 <= 8294400 bytes): switch");
  Check(RkgDispCalcPort0FwFit(W768, 1u, 1360u, 768u, 5440u, D40_FW_W, D40_FW_H, D40_FW_PITCH, &Why) == 1u && Why == NULL,
        "window 1360x768 pitch 5440 (4177920 bytes): switch");
  Check(RkgDispCalcPort0FwFit(W1200, 1u, 1600u, 1200u, 6400u, D40_FW_W, D40_FW_H, D40_FW_PITCH, &Why) == 1u &&
        Why == NULL, "window 1600x1200 pitch 6400 (7680000 bytes, though height 1200 > 1080): switch");
  Check(RkgDispCalcPort0FwFit(Fw1080, 1u, 1920u, 1080u, 7680u, D40_FW_W, D40_FW_H, D40_FW_PITCH, &Why) == 1u &&
        Why == NULL, "window 1920x1080 pitch 7680 (act_info 0x0437077f, vir 0x780; 8294400 bytes, equal): switch");

  // ---- 比固件帧缓冲长：拒绝，不写 ----
  Check(RkgDispCalcPort0FwFit(W1440, 1u, 2560u, 1440u, 10240u, D40_FW_W, D40_FW_H, D40_FW_PITCH, &Why) == 0u &&
        Why != NULL && strstr(Why, "longer") != NULL,
        "window 2560x1440 pitch 10240 (14745600 > 8294400 bytes): refused (%s)", D36Str(Why));
  Check(RkgDispCalcPort0FwFit(RkgDispCalcPort0WinPack(1600u, 1200u, 6912u), 1u, 1600u, 1200u, 6912u, D40_FW_W, D40_FW_H,
                              D40_FW_PITCH, NULL) == 1u &&
        RkgDispCalcPort0FwFit(RkgDispCalcPort0WinPack(1920u, 1081u, 7680u), 1u, 1920u, 1081u, 7680u, D40_FW_W, D40_FW_H,
                              D40_FW_PITCH, NULL) == 0u,
        "boundary: 1600x1200 pitch 6912 (exactly 8294400 bytes) switches, 1920x1081 pitch 7680 (one line over) does not");

  // ---- 窗口说了算，已生效模式的记录不参与 ----
  Check(RkgDispCalcPort0FwFit(W720, 1u, 2560u, 1440u, 10240u, D40_FW_W, D40_FW_H, D40_FW_PITCH, NULL) == 1u &&
        RkgDispCalcPort0FwFit(W1440, 0u, 0u, 0u, 0u, D40_FW_W, D40_FW_H, D40_FW_PITCH, &Why) == 0u && Why != NULL &&
        strstr(Why, "longer") != NULL,
        "the window decides: a 720p window with a 2560x1440 record switches, a 2560x1440 window with no record does not");

  // ---- 窗口不知道（Port0Win 0）：结果与原因同按已生效模式的判定 ----
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    Fit = RkgDispCalcPort0FwFit(0u, kD40Old[i].Valid, kD40Old[i].W, kD40Old[i].H, kD40Old[i].Pitch, D40_FW_W, D40_FW_H,
                                D40_FW_PITCH, &Why);
    if (Fit != kD40Old[i].Fit ||
        ((kD40Old[i].Word == NULL) ? (Why != NULL) : (Why == NULL || strstr(Why, kD40Old[i].Word) == NULL))) {
      Bad++;
    }
  }
  Check(Bad == 0u, "window not known: %u inputs give the S11-123 result and reason (720p, 1360x768, 1600x1200 still "
        "refused there) (wrong %u)", N, Bad);
  // 行距装不下一行的窗口编码同样算不知道：按记录判 720p pitch 5120，原判定拒；若当成窗口（108000 字节）就会换。
  Check(RkgDispCalcPort0FwFit(((uint64_t)100u << 32) | ((uint64_t)1080u << 16) | 1920u, 1u, 1280u, 720u, 5120u, D40_FW_W,
                              D40_FW_H, D40_FW_PITCH, &Why) == 0u && Why != NULL && strstr(Why, "pitch") != NULL,
        "unusable window (pitch 100 under 1920 x 4) counts as not known: judged by the record (%s)", D36Str(Why));

  // ---- 开关为 0：不换模式（记录无效），窗口是快照读回的固件 1080p，新旧判定相同 ----
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    if (kD40Old[i].Valid != 0u) {
      continue;
    }
    if (RkgDispCalcPort0FwFit(Fw1080, 0u, kD40Old[i].W, kD40Old[i].H, kD40Old[i].Pitch, D40_FW_W, D40_FW_H, D40_FW_PITCH,
                              &Why) != 1u || Why != NULL ||
        RkgDispCalcPort0FwFit(0u, 0u, kD40Old[i].W, kD40Old[i].H, kD40Old[i].Pitch, D40_FW_W, D40_FW_H, D40_FW_PITCH,
                              &Why0) != 1u || Why0 != NULL) {
      Bad++;
    }
  }
  Check(Bad == 0u && Fw1080 == RkgDispCalcPort0WinPack(D40_FW_W, D40_FW_H, D40_FW_PITCH),
        "FirstPortModeset 0: the board firmware window (1920x1080 pitch 7680) and no window both switch (wrong %u)", Bad);
  Check(RkgDispCalcPort0FwFit(Fw1080, 0u, 0u, 0u, 0u, 0u, D40_FW_H, D40_FW_PITCH, &Why) == 0u &&
        RkgDispCalcPort0FwFit(0u, 0u, 0u, 0u, 0u, 0u, D40_FW_H, D40_FW_PITCH, &Why0) == 0u && Why != NULL &&
        Why == Why0 && strstr(Why, "unknown") != NULL &&
        RkgDispCalcPort0FwFit(Fw1080, 0u, 0u, 0u, 0u, D40_FW_W, D40_FW_H, 0u, NULL) == 0u,
        "FirstPortModeset 0, framebuffer geometry unknown: refused with or without the window, same reason (%s)", D36Str(Why));

  // ---- 序列：端口 0 的窗口放不进固件帧缓冲，目标 0 离开时不换，端口 0 留在源的缓冲上 ----
  // 2560x1440 不在第一个口的已验模式里，这里只借它的长度走一遍拒绝那一支（设想值）。
  D36Init(&S);
  (void)D36Commit(&S, 0x1u, 0u);
  S.AppliedValid = 1u;
  S.AppW = 2560u;
  S.AppH = 1440u;
  S.AppPitch = 10240u;
  (void)D36Flip(&S, 0u, D36_SRC0_PA);
  W = D36Commit(&S, 0x2u, 0u);
  Check(W == 0u && S.Hw.Mst[0] == (uint32_t)D36_SRC0_PA && S.Why != NULL && strstr(S.Why, "longer") != NULL,
        "window 2560x1440, target 0 leaves: not switched (%s), port 0 stays at 0xe03db000, nothing written",
        D36Str(S.Why));
  Check(RkgDispCalcPort0FwFit(W1440, 1u, 2560u, 1440u, 10240u, D40_FW_W, D40_FW_H, D40_FW_PITCH, NULL) == 0u &&
        RkgDispCalcPort0FwFit(W720, 1u, 1280u, 720u, 5120u, D40_FW_W, D40_FW_H, D40_FW_PITCH, NULL) == 1u,
        "Why may be NULL");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 cluster snap：快照加 CLUSTER2、CLUSTER3 的窗口项与混合器 4、5 的 Alpha
// =====================================================================================================================
// 驱动的走法（dispout_mode.c）：取快照按项表读窗口块槽 15～42 的 28 项；整组写回按项表倒序走，先关两个 Cluster
// （CTRL0 的使能位与 CLUSTER_CTRL 的使能位回快照值），再写光标与 ESMART2 的项，全部落在同一笔 CFG_DONE 里
// （提交点仍是 dsp_if_ctrl）。这里用一组假寄存器照这个顺序走两种场景：
//   * "Cluster 开着"（bit0 = 1 时停止设备）：CLUSTER2、CLUSTER3 按 T7 打开写表的样子开着（CLUSTER2 桌面整幅、
//     CLUSTER3 一块叠加平面）、ESMART2 的 WIN_EN 已被换窗清 0、混合器 4/5 是叠加平面写进去的四个 Alpha；
//     写回后两个 Cluster 关闭、ESMART2 的窗口回固件值、Alpha 回 0，且 ESMART2 的每一笔都在两次"关 Cluster"之后。
//   * "Cluster 从没开过"（bit0 = 0）：现值与快照相同，写回一笔笔写同值，寄存器一个位都不变。
// 真实输入：ESMART2 的固件窗口取板上 Linux 开机读回（CTRL0 0x4、REGION0_CTRL 0x1、VIR 0x780、ACT_INFO 与 DSP_INFO
//   0x0437077F，出处同 D38）；CLUSTER2/3 的
//   寄存器初值 Windows 下没读过（板上读数里 CLUSTER1～3 的窗口关着、块内字段没有单读），假寄存器按 0 走 [推断]；
//   混合器的固件值也没读过（EDK2 不写这组寄存器，Windows 开机 0x660～0x66C 读 0），按 0 走；
//   叠加平面写进混合器的四个 Alpha 取光标写表的同组值（Linux 会话 0x650/0x660/0x670 都是它）。
#define D73_MIX_BASE  0x0680u    // 混合器 3～6（0x680～0x6BC）：光标（6）与 T9 的混合器 4、5 都在里面
#define D73_MIX_WORDS 0x10u
#define D73_CL_WORDS  65u        // 0x1400/0x1600 块到 CLUSTER_CTRL（+0x100）之后：0x104 字节
#define D73_E2_BASE   0x1C00u
#define D73_E3_BASE   0x1E00u

typedef struct {
  uint32_t Mix[D73_MIX_WORDS];   // 0x680..0x6BC
  uint32_t Cl2[D73_CL_WORDS];    // 0x1400..0x1503
  uint32_t Cl3[D73_CL_WORDS];    // 0x1600..0x1703
  uint32_t E2[16];               // 0x1C00..0x1C3C
  uint32_t E3[6];                // 0x1E00..0x1E14
} D73_REGS;

// 假寄存器里某个偏移的字；不在覆盖范围回 NULL（写回照驱动跳过那一项）。
static uint32_t *
D73Reg (D73_REGS *R, uint32_t Off)
{
  if (Off >= D73_MIX_BASE && Off < D73_MIX_BASE + 4u * D73_MIX_WORDS && (Off & 3u) == 0u) {
    return &R->Mix[(Off - D73_MIX_BASE) / 4u];
  }
  if (Off >= RKG_DISP_SNAP_CLUSTER2 && Off < RKG_DISP_SNAP_CLUSTER2 + 4u * D73_CL_WORDS && (Off & 3u) == 0u) {
    return &R->Cl2[(Off - RKG_DISP_SNAP_CLUSTER2) / 4u];
  }
  if (Off >= RKG_DISP_SNAP_CLUSTER3 && Off < RKG_DISP_SNAP_CLUSTER3 + 4u * D73_CL_WORDS && (Off & 3u) == 0u) {
    return &R->Cl3[(Off - RKG_DISP_SNAP_CLUSTER3) / 4u];
  }
  if (Off >= D73_E2_BASE && Off < D73_E2_BASE + 64u && (Off & 3u) == 0u) {
    return &R->E2[(Off - D73_E2_BASE) / 4u];
  }
  if (Off >= D73_E3_BASE && Off < D73_E3_BASE + 24u && (Off & 3u) == 0u) {
    return &R->E3[(Off - D73_E3_BASE) / 4u];
  }
  return NULL;
}

// 固件开机值（Cluster 与混合器没被驱动碰过，ESMART2 是固件点的桌面窗口）。
static void
D73Firmware (D73_REGS *R)
{
  memset(R, 0, sizeof(*R));
  R->E2[0x00u / 4u] = 0x00000004u;         // CTRL0
  R->E2[0x04u / 4u] = 0x0000D0C0u;         // CTRL1
  R->E2[0x08u / 4u] = 0x00000002u;         // AXI_CTRL
  R->E2[0x10u / 4u] = 0x00000001u;         // REGION0_CTRL：WIN_EN 1
  R->E2[0x14u / 4u] = 0xE76E0000u;         // YRGB_MST（不进快照）
  R->E2[0x1Cu / 4u] = 0x00000780u;         // VIR
  R->E2[0x20u / 4u] = 0x0437077Fu;         // ACT_INFO
  R->E2[0x24u / 4u] = 0x0437077Fu;         // DSP_INFO
  R->E2[0x30u / 4u] = 0x00000044u;         // SCL_CTRL
  R->E2[0x38u / 4u] = 0x10001000u;         // +0x38
}

// "Cluster 开着"：CLUSTER2 桌面（T7 打开写表的 1080p 整幅）、CLUSTER3 叠加平面（960×540 在 (960,0)）、
// ESMART2 的 WIN_EN 清 0、混合器 4/5 的四个 Alpha。
static void
D73ClustersOn (D73_REGS *R)
{
  static const uint32_t kAlpha[4] = { 0x00FF0124u, 0x00FF0060u, 0x00000024u, 0x00000074u };
  uint32_t              i;

  R->Cl2[0x00u / 4u] = 0x00000001u;        // CTRL0：格式 0、WIN_EN 1
  R->Cl2[0x04u / 4u] = 0x00000000u;        // CTRL1：1:1
  R->Cl2[0x08u / 4u] = 0x00000062u;        // CTRL2：YRGB 2、UV 3
  R->Cl2[0x18u / 4u] = 1920u;              // VIR = 7680 / 4
  R->Cl2[0x20u / 4u] = 0x0437077Fu;        // ACT_INFO 1920x1080
  R->Cl2[0x24u / 4u] = 0x0437077Fu;        // DSP_INFO
  R->Cl2[0x28u / 4u] = 0x00000000u;        // DSP_ST (0,0)
  R->Cl2[0x30u / 4u] = 0x00000000u;        // SCL_FACTOR
  R->Cl2[0x3Cu / 4u] = 0x00000000u;        // TRANSFORM_OFFSET
  R->Cl2[0x100u / 4u] = 0x00002001u;       // CLUSTER_CTRL：使能 + 总线 1
  R->Cl3[0x00u / 4u] = 0x00000001u;
  R->Cl3[0x04u / 4u] = 0x00000000u;
  R->Cl3[0x08u / 4u] = 0x000000E6u;        // CTRL2：YRGB 6、UV 7
  R->Cl3[0x18u / 4u] = 960u;               // VIR = 3840 / 4
  R->Cl3[0x20u / 4u] = 0x021B03BFu;        // ACT_INFO 960x540
  R->Cl3[0x24u / 4u] = 0x021B03BFu;        // DSP_INFO
  R->Cl3[0x28u / 4u] = 0x000003C0u;        // DSP_ST (960,0)
  R->Cl3[0x30u / 4u] = 0x00000000u;
  R->Cl3[0x3Cu / 4u] = 0x00000000u;
  R->Cl3[0x100u / 4u] = 0x00002001u;
  R->E2[0x10u / 4u] &= ~0x1u;              // 换窗把 ESMART2 的 WIN_EN 清 0
  for (i = 0u; i < 4u; i++) {
    R->Mix[(0x690u - D73_MIX_BASE) / 4u + i] = kAlpha[i];
    R->Mix[(0x6A0u - D73_MIX_BASE) / 4u + i] = kAlpha[i];
  }
}

// 取快照：正向表里落在假寄存器内的项按槽号存"原值 & 掩码"。回存了几项。
static uint32_t
D73Snap (D73_REGS *R, uint32_t *Saved)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           N = 0u;
  uint32_t           i;

  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t *P;

    if (RkgDispCalcSnapItem(i, &It) == 0u || It.Block != RKG_DISP_SNAP_BLK_WIN || It.Slot >= RKG_DISP_SNAP_WIN_COUNT ||
        (P = D73Reg(R, It.Off)) == NULL) {
      continue;
    }
    Saved[It.Slot] = *P & It.Mask;
    N++;
  }
  return N;
}

// 整组写回（RkgDispModeRestoreBody 的逐项部分）：按写回顺序走整张表，落在假寄存器内的项读改写。
// *LastCluster 回最后一笔带 Cluster 使能位的写回下标（CLUSTER2/3 的 CTRL0），*FirstE2 回 ESMART2 第一笔的下标。
static uint32_t
D73Restore (D73_REGS *R, const uint32_t *Saved, uint32_t *LastCluster, uint32_t *FirstE2, uint32_t *Commit,
            uint32_t *Changed)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           N = 0u;
  uint32_t           i;

  *LastCluster = 0xFFFFFFFFu;
  *FirstE2 = 0xFFFFFFFFu;
  *Commit = 0xFFFFFFFFu;
  *Changed = 0u;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t *P;
    uint32_t  New;

    if (RkgDispCalcSnapRestoreItem(i, &It) == 0u) {
      break;
    }
    if (RkgDispCalcSnapCommitAfter(i) != 0u) {
      *Commit = i;
    }
    if (It.Block != RKG_DISP_SNAP_BLK_WIN || RkgDispCalcSnapRestoreWrites(i) == 0u ||
        It.Slot >= RKG_DISP_SNAP_WIN_COUNT || (P = D73Reg(R, It.Off)) == NULL) {
      continue;
    }
    New = RkgDispCalcSnapMerge(*P, Saved[It.Slot], It.Mask);
    if (New != *P) {
      (*Changed)++;
    }
    *P = New;
    if (It.Off == RKG_DISP_SNAP_CLUSTER2 || It.Off == RKG_DISP_SNAP_CLUSTER3) {
      *LastCluster = i;                    // 两个 CTRL0（含使能位）是关 Cluster 的最后一笔
    }
    if (It.Off >= D73_E2_BASE && It.Off < D73_E2_BASE + 64u && *FirstE2 == 0xFFFFFFFFu) {
      *FirstE2 = i;
    }
    N++;
  }
  return N;
}

void
TestPort0ClusterSnap (void)
{
  D73_REGS R;
  D73_REGS Fw;
  uint32_t Saved[RKG_DISP_SNAP_WIN_COUNT];
  uint32_t N;
  uint32_t LastCluster;
  uint32_t FirstE2;
  uint32_t Commit;
  uint32_t Changed;
  uint32_t Bad;
  uint32_t i;

  Section("DSP-HDMI-P0SW port0 cluster snap");

  // ---- 固件开机值：快照取到窗口块全部 43 项，Cluster 与混合器的固件值都是 0 ----
  D73Firmware(&Fw);
  memset(Saved, 0xEE, sizeof(Saved));
  N = D73Snap(&Fw, Saved);
  Check(N == RKG_DISP_SNAP_WIN_COUNT,
        "snapshot of the firmware state: all %u window-block items captured (esmart2 9 + cursor 6 + cluster 2x10 + "
        "mixers 8), got %u", RKG_DISP_SNAP_WIN_COUNT, N);
  Check(Saved[15] == 0u && Saved[24] == 0u && Saved[25] == 0u && Saved[34] == 0u && Saved[35] == 0u && Saved[42] == 0u,
        "the cluster and mixer items hold the firmware zeros (ctrl0 0x%x, cluster_ctrl 0x%x, mixer5 alpha 0x%x)",
        Saved[15], Saved[24], Saved[42]);
  // CLUSTER2 的两项缩放寄存器：SCL_FACTOR_YRGB 整字，WIN_CTRL1 的掩码要盖住两个缩放模式位与隔行取位 bit28/29。
  {
    RKG_DISP_SNAP_ITEM It;

    for (i = 0u; RkgDispCalcSnapItem(i, &It) != 0u; i++) {
      if (It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 16u) {
        break;
      }
    }
    Check(It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 16u && It.Off == RKG_DISP_SNAP_CLUSTER2 + 0x04u &&
              It.Mask == 0x3000F000u,
          "snapshot slot 16 is cluster2 win_ctrl1 at 0x%04lx with mask 0x%08lx (scale modes and bit28/29)", It.Off,
          It.Mask);
    for (i = 0u; RkgDispCalcSnapItem(i, &It) != 0u; i++) {
      if (It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 22u) {
        break;
      }
    }
    Check(It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 22u && It.Off == RKG_DISP_SNAP_CLUSTER2 + 0x30u &&
              It.Mask == 0xFFFFFFFFu,
          "snapshot slot 22 is cluster2 scl_factor_yrgb at 0x%04lx with the whole word", It.Off);
  }

  // ---- 场景一：Cluster 开着（bit0 = 1 时停止设备）→ 写回关掉两个 Cluster，ESMART2 的窗口与 Alpha 回固件值 ----
  R = Fw;
  D73ClustersOn(&R);
  N = D73Restore(&R, Saved, &LastCluster, &FirstE2, &Commit, &Changed);
  Check(R.Cl2[0x00u / 4u] == 0u && (R.Cl2[0x100u / 4u] & 0x20F3u) == 0u && R.Cl3[0x00u / 4u] == 0u &&
            (R.Cl3[0x100u / 4u] & 0x20F3u) == 0u,
        "the write back closes both clusters: ctrl0 0x%x/0x%x, cluster_ctrl & mask 0x%x/0x%x", R.Cl2[0x00u / 4u],
        R.Cl3[0x00u / 4u], R.Cl2[0x100u / 4u] & 0x20F3u, R.Cl3[0x100u / 4u] & 0x20F3u);
  Check((R.E2[0x10u / 4u] & 0x33Fu) == (Fw.E2[0x10u / 4u] & 0x33Fu) && R.E2[0x1Cu / 4u] == 0x780u &&
            R.E2[0x20u / 4u] == 0x0437077Fu,
        "esmart2 is the desktop again: region0_ctrl 0x%x (win_en 1), vir 0x%x, act_info 0x%08x", R.E2[0x10u / 4u],
        R.E2[0x1Cu / 4u], R.E2[0x20u / 4u]);
  Bad = 0u;
  for (i = 0u; i < 4u; i++) {
    Bad += (R.Mix[(0x690u - D73_MIX_BASE) / 4u + i] != 0u) ? 1u : 0u;
    Bad += (R.Mix[(0x6A0u - D73_MIX_BASE) / 4u + i] != 0u) ? 1u : 0u;
  }
  Check(Bad == 0u, "the mixer 4/5 alphas are back to the firmware zeros (wrong %u)", Bad);
  Check(LastCluster != 0xFFFFFFFFu && FirstE2 != 0xFFFFFFFFu && LastCluster == 58u && FirstE2 == 65u &&
            FirstE2 > LastCluster,
        "esmart2's first write (restore %u) comes after the last cluster-close write (restore %u): the clusters are "
        "closed before the desktop goes back", FirstE2, LastCluster);
  Check(Commit == 73u && N == RKG_DISP_SNAP_WIN_COUNT,
        "the window block rides on the second cfg_done after esmart2 scl_factor (restore %u); %u window items written",
        Commit, N);

  // ---- 场景二：Cluster 从没开过（bit0 = 0）→ 写回一笔笔写同值，寄存器不变 ----
  R = Fw;
  N = D73Restore(&R, Saved, &LastCluster, &FirstE2, &Commit, &Changed);
  Check(N == RKG_DISP_SNAP_WIN_COUNT && Changed == 0u && memcmp(&R, &Fw, sizeof(R)) == 0,
        "clusters never opened: %u writes, every one a same-value write, the registers unchanged", N);
  Check(LastCluster == 58u && FirstE2 == 65u && Commit == 73u,
        "same order without the switch: cluster items (restore 31..58) first, esmart2 (65..73) after, window commit (73)");
}

// =====================================================================================================================
// DSP-SCAN-PORT0 port0 desk switch：第一个口换 CLUSTER2 / 换回 ESMART2 的计划与写清单
// =====================================================================================================================
// 驱动的走法（dispout_vop2.c 的换窗一段）：接管之后、与每帧翻页互斥的上下文里，CLUSTER2 按 T7 的 12 笔打开
// 写表整幅打开（地址取 ESMART2 当前读回的 MST、几何取 ESMART2 当前的 ACT_INFO/VIR）加 ESMART2 的 WIN_EN 清 0，
// 一笔 CFG_DONE；提交确认且读回一致才把 DeskWin[0] 记为 CLUSTER2，不符当场按快照写回（ESMART2 开、CLUSTER2 关）
// 并留在 ESMART2。反向（停止设备与交回固件之前、整组写回之前）是 RkgDispCalcPort0DeskBackWrites 的四笔。
// 这里核对三件事：计划矩阵（接管 × 待机 × 快照 × 开关 × 记录）、正向读回不符时的写回清单、反向的四笔。
// 真实输入：ESMART2 的固件窗口取板上 Linux 开机读回（REGION0_CTRL 0x1、VIR 0x780、ACT_INFO 0x0437077F，出处同
// D73）；换回的"正在扫描的地址"取板上
// 第一次换到段 2 的块 0xDEC20000（VOP2 对它的 MST 读回确认过）；
// 快照项表的掩码（ESMART2 的 REGION0_CTRL 是格式位 | WIN_EN）由 RkgDispCalcSnapItem 给出。
void
TestPort0DeskSwitch (void)
{
  static const struct {
    uint32_t Take, Sby, Snap, ClVld, ClSwitch, Win;   // 输入：接管、VP2 待机、快照、ClusterValid、开关、当前记录
    uint32_t Want;                                    // 期望的结论（RKG_DISP_DESK_R_*）
  } kPlan[] = {
    // 开关 bit0 = 0（含只有 bit1 的 2）：缺省桌面，无论其它输入是什么都不换、不算失败。
    { 0u, 0u, 0u, 0u, 0u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_OFF },
    { 1u, 0u, 1u, 1u, 0u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_OFF },
    { 1u, 1u, 1u, 1u, 2u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_OFF },
    // 开关 bit0 = 1 的 2×2×2×2 全矩阵（记录都是 ESMART2）。
    { 0u, 0u, 0u, 0u, 1u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_NOTAKEN },   // 没接管：最优先的前置，后面不用再看
    { 0u, 1u, 1u, 1u, 1u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_NOTAKEN },
    { 1u, 1u, 0u, 0u, 1u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_STANDBY },   // VP2 待机：提交位不会自清
    { 1u, 1u, 1u, 1u, 1u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_STANDBY },
    { 1u, 0u, 0u, 0u, 1u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_NOSNAP },    // 没快照：写回没有基准
    { 1u, 0u, 1u, 0u, 1u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_NOCLUSTER }, // 快照缺 Cluster 项：T9 的契约
    { 1u, 0u, 1u, 1u, 1u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_OK },        // 全部满足：换
    { 1u, 0u, 1u, 1u, 3u, RKG_DISP_WIN_ESMART2, RKG_DISP_DESK_R_OK },        // 开关 = 3：bit0 生效，照换
    // 记录不是 ESMART2：已在 CLUSTER2（不该再正向换）或层序不是可用的样子。
    { 1u, 0u, 1u, 1u, 1u, RKG_DISP_WIN_CLUSTER2, RKG_DISP_DESK_R_STATE },
    { 1u, 0u, 1u, 1u, 1u, RKG_DISP_WIN_ESMART0, RKG_DISP_DESK_R_STATE },
    { 1u, 0u, 1u, 1u, 1u, 0u, RKG_DISP_DESK_R_STATE },
  };
  const uint32_t E2Base = 0x1C00u;                  // RKG_DISP_SNAP_ESMART2（dispout_calc.c 的算式 0x1C14 - 0x14）
  const uint32_t E2MstOff = E2Base + RKG_DISP_WIN_YRGB_MST_OFF;         // 0x1C14
  const uint32_t E2CtrlOff = E2Base + RKG_DISP_WIN_REGION0_CTRL_OFF;    // 0x1C10
  RKG_DISP_SNAP_ITEM It;
  RKG_DISP_WIN_WRITE W[16];
  const char *Why = NULL;
  uint32_t E2Ctrl = 0x00000001u;                    // 板上固件读回：WIN_EN 1、格式 0
  uint32_t N;
  uint32_t i;

  Section("DSP-SCAN-PORT0 port0 desk switch");

  // ---- 计划矩阵：逐格核对结论；bit0 = 0 的格子原因串为 NULL（不写日志），其余拒绝格带静态原因 ----
  for (i = 0u; i < (uint32_t)(sizeof(kPlan) / sizeof(kPlan[0])); i++) {
    const char *Rw = NULL;
    uint32_t    Got = RkgDispCalcPort0DeskFwdPlan(kPlan[i].Take, kPlan[i].Sby, kPlan[i].Snap, kPlan[i].ClVld,
                                                  kPlan[i].ClSwitch, kPlan[i].Win, &Rw);

    if (Got != kPlan[i].Want) {
      Check(FALSE, "plan cell %u (take %u standby %u snap %u clvalid %u switch 0x%x win %u): got %u want %u", i,
            kPlan[i].Take, kPlan[i].Sby, kPlan[i].Snap, kPlan[i].ClVld, kPlan[i].ClSwitch, kPlan[i].Win, Got,
            kPlan[i].Want);
      continue;
    }
    Check(RkgDispCalcPort0DeskFwdPlan(kPlan[i].Take, kPlan[i].Sby, kPlan[i].Snap, kPlan[i].ClVld, kPlan[i].ClSwitch,
                                      kPlan[i].Win, NULL) == kPlan[i].Want,
          "plan cell %u (take %u standby %u snap %u clvalid %u switch 0x%x win %u) -> %u (why may be NULL)",
          i, kPlan[i].Take, kPlan[i].Sby, kPlan[i].Snap, kPlan[i].ClVld, kPlan[i].ClSwitch, kPlan[i].Win, Got);
  }
  Check(RkgDispCalcPort0DeskFwdPlan(1u, 0u, 1u, 1u, 1u, RKG_DISP_WIN_ESMART2, &Why) == RKG_DISP_DESK_R_OK &&
            Why == NULL,
        "the passing cell carries no reason string: the switch runs");
  Check(RkgDispCalcPort0DeskFwdPlan(1u, 0u, 1u, 0u, 1u, RKG_DISP_WIN_ESMART2, &Why) == RKG_DISP_DESK_R_NOCLUSTER &&
            Why != NULL,
        "the ClusterValid = 0 cell names the missing snapshot items (the T9 contract: bit0 does not take effect)");

  // ---- 两个窗口都不出画面时把桌面记录搬到 CLUSTER2（接管与换模式第 6 步）：按两次上板的拓扑各一例 ----
  // 开发板实测（Pixio 接第一个口、Linkr 接第二个口，冷启动）：快照 vp2 dsp_ctrl 0x0000000f（不带待机位）、PHY0 不出像素时钟
  // （pll_en 0，结论 DARK）、DeskCluster 3、固件扫描地址 0xe74d0000、快照 76 of 87 项（cluster2 10、cluster3 10、mixers 8，
  // ClusterValid 1）。VP2 不出帧，接管走"只搬记录"一路，记录在接管时就定为 CLUSTER2（6）。
  // 对照拓扑（GPU 设备重启后再接管，PHY0 已在出像素时钟，结论 EXACT；分页恒等映射）：接管当场换窗。
  {
    const uint32_t BoardDspCtrl = 0x0000000Fu;
    const uint32_t BoardTake = RkgDispCalcScanAddrUsable(0xE74D0000ull);
    const uint32_t ColdSby = RkgDispCalcPort0TakeoverStandby(BoardDspCtrl, RKG_DISP_P0SPHY_DARK, RKG_DISP_P0TAKE_PROBE_NONE);
    const uint32_t WarmSby = RkgDispCalcPort0TakeoverStandby(BoardDspCtrl, RKG_DISP_P0SPHY_EXACT, RKG_DISP_P0TAKE_PROBE_NONE);
    const uint32_t ColdIdle = RkgDispCalcPort0NotScanning(0u, 0u, ColdSby);
    const uint32_t WarmIdle = RkgDispCalcPort0NotScanning(0u, 0u, WarmSby);
    const uint32_t E2 = RKG_DISP_WIN_ESMART2;
    const uint32_t C2 = RKG_DISP_WIN_CLUSTER2;
    const uint32_t SOk = RKG_DISP_SCALE_OK;
    const char    *Lw = NULL;
    uint32_t       Bad = 99u;

    // 接管：冷启动走只搬记录，记录与硬件标志从启动 GPU 设备起就是 Cluster（第二个口的桌面按 DeskCluster bit1 在 CLUSTER1）。
    Check(BoardTake == 1u && ColdSby == 1u && ColdIdle == 1u &&
              RkgDispCalcPort0DeskTakeoverHow(ColdIdle, 0u) == RKG_DISP_DESK_TAKE_CLOSED &&
              RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, E2, 1u, SOk, &Lw) == RKG_DISP_DESK_R_OK &&
              Lw == NULL,
          "cold boot (dsp_ctrl 0x0000000f, phy0 dark): the takeover moves the record to cluster2 without opening a window");
    Check(RkgDispCalcAfbcScanout(C2, RKG_DISP_WIN_CLUSTER1, &Bad) == 1u &&
              RkgDispCalcAfbcScanout(E2, RKG_DISP_WIN_CLUSTER1, &Bad) == 0u && Bad == RKG_DISP_PORT0,
          "cold boot: with the record set at the takeover the hw flags carry afbc scanout (0x25f), esmart2 would not (0x257)");
    Check(WarmSby == 0u && WarmIdle == 0u &&
              RkgDispCalcPort0DeskTakeoverHow(WarmIdle, 0u) == RKG_DISP_DESK_TAKE_LIVE &&
              RkgDispCalcPort0DeskFwdPlan(BoardTake, WarmIdle, 1u, 1u, 3u, E2, NULL) == RKG_DISP_DESK_R_OK,
          "phy0 driven at the takeover (exact): the takeover switches the scanning buffer to cluster2 as before");
    Check(RkgDispCalcPort0DeskTakeoverHow(0u, 1u) == RKG_DISP_DESK_TAKE_CLOSED &&
              RkgDispCalcPort0DeskTakeoverHow(1u, 1u) == RKG_DISP_DESK_TAKE_CLOSED &&
              RkgDispCalcPort0DeskTakeoverHow(
                  RkgDispCalcPort0TakeoverStandby(0x8000000Fu, RKG_DISP_P0SPHY_EXACT, RKG_DISP_P0TAKE_PROBE_NONE), 0u) ==
                  RKG_DISP_DESK_TAKE_CLOSED &&
              RkgDispCalcPort0DeskTakeoverHow(
                  RkgDispCalcPort0TakeoverStandby(BoardDspCtrl, RKG_DISP_P0SPHY_NOCLOCK, RKG_DISP_P0TAKE_PROBE_NONE),
                  0u) == RKG_DISP_DESK_TAKE_CLOSED,
          "desktop window closed for paging, the standby bit or phy0 noclock: the takeover only moves the record");

    // PHY0 读不到（UNREAD）：DSP_CTRL 不带待机位时先等一次 VP2 的提交位。板上 dsp_ctrl 0x0000000f 配 UNREAD 要等，配
    // DARK、EXACT 不等；带待机位（0x8001000f，开发板实测的复制模式一亮一待机）时不等。等到提交位自清算在出帧，接管
    // 当场换窗、保留固件画面；等不到或没有等算不出帧，只搬记录。
    Check(RkgDispCalcPort0TakeoverProbe(BoardDspCtrl, RKG_DISP_P0SPHY_UNREAD) == 1u &&
              RkgDispCalcPort0TakeoverProbe(BoardDspCtrl, RKG_DISP_P0SPHY_DARK) == 0u &&
              RkgDispCalcPort0TakeoverProbe(BoardDspCtrl, RKG_DISP_P0SPHY_EXACT) == 0u &&
              RkgDispCalcPort0TakeoverProbe(BoardDspCtrl, RKG_DISP_P0SPHY_NOCLOCK) == 0u &&
              RkgDispCalcPort0TakeoverProbe(0x8001000Fu, RKG_DISP_P0SPHY_UNREAD) == 0u,
          "phy0 unread and no standby bit (dsp_ctrl 0x0000000f): probe the vp2 cfg_done once; standby bit or a read "
          "phy0: no probe");
    {
      const uint32_t UrFrame = RkgDispCalcPort0TakeoverStandby(BoardDspCtrl, RKG_DISP_P0SPHY_UNREAD,
                                                               RKG_DISP_P0TAKE_PROBE_FRAME);
      const uint32_t UrNoFrame = RkgDispCalcPort0TakeoverStandby(BoardDspCtrl, RKG_DISP_P0SPHY_UNREAD,
                                                                 RKG_DISP_P0TAKE_PROBE_NOFRAME);
      const uint32_t UrNone = RkgDispCalcPort0TakeoverStandby(BoardDspCtrl, RKG_DISP_P0SPHY_UNREAD,
                                                              RKG_DISP_P0TAKE_PROBE_NONE);
      const char *WhyFrame = RkgDispCalcPort0TakeoverWhy(BoardDspCtrl, RKG_DISP_P0SPHY_UNREAD,
                                                         RKG_DISP_P0TAKE_PROBE_FRAME);
      const char *WhyNoFrame = RkgDispCalcPort0TakeoverWhy(BoardDspCtrl, RKG_DISP_P0SPHY_UNREAD,
                                                           RKG_DISP_P0TAKE_PROBE_NOFRAME);

      Check(UrFrame == 0u && RkgDispCalcPort0NotScanning(0u, 0u, UrFrame) == 0u &&
                RkgDispCalcPort0DeskTakeoverHow(RkgDispCalcPort0NotScanning(0u, 0u, UrFrame), 0u) ==
                    RKG_DISP_DESK_TAKE_LIVE &&
                RkgDispCalcPort0DeskFwdPlan(BoardTake, UrFrame, 1u, 1u, 3u, E2, NULL) == RKG_DISP_DESK_R_OK,
            "phy0 unread, vp2 cfg_done cleared within the wait: vp2 is scanning, the takeover switches live (the "
            "firmware picture stays)");
      Check(UrNoFrame == 1u && UrNone == 1u &&
                RkgDispCalcPort0DeskTakeoverHow(RkgDispCalcPort0NotScanning(0u, 0u, UrNoFrame), 0u) ==
                    RKG_DISP_DESK_TAKE_CLOSED,
            "phy0 unread, vp2 cfg_done still set after the wait (or not probed): not scanning, the takeover only "
            "moves the record");
      Check(WhyFrame != NULL && WhyNoFrame != NULL && strcmp(WhyFrame, WhyNoFrame) != 0 &&
                strcmp(RkgDispCalcPort0TakeoverWhy(0x8001000Fu, RKG_DISP_P0SPHY_EXACT, RKG_DISP_P0TAKE_PROBE_NONE),
                       "dsp_ctrl has the standby bit") == 0,
            "the takeover log names the basis: '%s' / '%s'", WhyFrame, WhyNoFrame);
    }

    // 分页恒等不了时关桌面窗口：等不等提交按 RkgDispPort0NotScanning 的同一口径，不按 DSP_CTRL 待机位。冷启动板上读数
    // （dsp_ctrl 0x0000000f 不带待机位、PHY0 DARK）不出帧，关窗口只写影子寄存器、不等 100 ms（以前按待机位判成要等，
    // 等满后关不上、分页不开）；PHY0 EXACT 时出帧，照旧等提交。
    Check(RkgDispCalcPort0NotScanning(0u, 0u, ColdSby) == 1u && (BoardDspCtrl & RKG_DISP_VOP2_VP_STANDBY) == 0u &&
              RkgDispCalcPort0NotScanning(0u, 0u, WarmSby) == 0u,
          "paging takeover close: cold boot (no standby bit, phy0 dark) does not wait for cfg_done, exact waits");

    // 点亮按 CLUSTER2：六步关窗口按记录取 CLUSTER2 的两个使能位（都是 0，不出帧时一笔不写），第 6 步见记录已是 CLUSTER2。
    {
      RKG_DISP_WIN_WRITE En[2];
      RKG_DISP_LAYER_WIN Cw;

      Check(RkgDispCalcPort0LayerEnWrite(C2, 0u, En, 2u) == 2u && RkgDispCalcLayerWindow(C2, &Cw) == 1u &&
                En[0].Off == Cw.Offset + RKG_DISP_MPO_CL_CTRL0_OFF && En[1].Off == Cw.Offset + RKG_DISP_MPO_CL_CTRL_OFF &&
                RkgDispCalcPort0CloseWait(ColdIdle, 0u) == RKG_DISP_P0CLOSE_SKIP &&
                RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, C2, 1u, SOk, NULL) == RKG_DISP_DESK_R_STATE,
            "lighting after the cold takeover: the mode set closes cluster2 (already off, nothing written), step 6 is a no-op");
    }

    // 缩放规则：记录是 CLUSTER2 之后枚举、核对与提交都按 Cluster 类，倍率超过 4 的路径不报、提交被拒，不回落 ESMART2。
    {
      RKG_DISP_SCALE_PLAN Pl;
      uint32_t            Use = 0u;

      Check(RkgDispCalcScaleWinClass(C2) == RKG_DISP_SCALE_WIN_CLUSTER &&
                (RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_CLUSTER, 768u, 432u, 3840u, 2160u) &
                 RKG_DISP_SCALE_SUP_STRETCHED) == 0u &&
                RkgDispCalcPathScale(RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_WIN_CLUSTER, 768u, 432u, 3840u, 2160u, &Pl,
                                     &Use) != RKG_DISP_PATH_SCALE_OK &&
                (RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_CLUSTER, 1920u, 1080u, 3840u, 2160u) &
                 RKG_DISP_SCALE_SUP_STRETCHED) != 0u &&
                RkgDispCalcPathScale(RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_WIN_CLUSTER, 1920u, 1080u, 3840u, 2160u,
                                     &Pl, &Use) == RKG_DISP_PATH_SCALE_OK,
            "cluster2 record: x5 stretch is neither reported nor accepted, the board's 1920x1080 -> 3840x2160 (x2) is");
    }

    // 换模式第 6 步（整组写回把记录搬回 ESMART2 之后）用同一判定，前置与拒绝格同接管。
    Check(RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, E2, 1u, SOk, NULL) == RKG_DISP_DESK_R_OK,
          "after a write back moved the record to esmart2, step 6 (windows closed) moves it back to cluster2");
    Check(RkgDispCalcPort0DeskClosedPlan(2u, BoardTake, 1u, 1u, E2, 1u, SOk, &Lw) == RKG_DISP_DESK_R_OFF && Lw == NULL &&
              RkgDispCalcPort0DeskClosedPlan(0u, BoardTake, 1u, 1u, E2, 1u, SOk, NULL) == RKG_DISP_DESK_R_OFF,
          "DeskCluster without bit0 (2, 0): the default esmart2 desktop stays, no reason line");
    Check(RkgDispCalcPort0DeskClosedPlan(3u, 0u, 1u, 1u, E2, 1u, SOk, &Lw) == RKG_DISP_DESK_R_NOTAKEN && Lw != NULL &&
              RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 0u, 1u, E2, 1u, SOk, &Lw) == RKG_DISP_DESK_R_NOSNAP &&
              RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 0u, E2, 1u, SOk, &Lw) == RKG_DISP_DESK_R_NOCLUSTER,
          "the takeover preconditions hold: not taken over, no snapshot, no cluster items each stay esmart2");
    Check(RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, E2, 0u, SOk, &Lw) == RKG_DISP_DESK_R_POWER &&
              Lw != NULL && strcmp(Lw, "the cluster2 power domain is off") == 0,
          "cluster2 power domain off: stays esmart2 and names the power domain");
    Check(RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, RKG_DISP_WIN_ESMART0, 1u, SOk, NULL) ==
              RKG_DISP_DESK_R_STATE,
          "a record that is neither esmart2 nor cluster2 is not moved");
    Check(RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, E2, 1u, RKG_DISP_SCALE_REJ_LIMIT, &Lw) ==
                  RKG_DISP_DESK_R_SCALE &&
              Lw != NULL && strcmp(Lw, "the cluster2 window cannot do the scaling of this window geometry") == 0 &&
              RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, E2, 0u, RKG_DISP_SCALE_REJ_LIMIT, NULL) ==
                  RKG_DISP_DESK_R_POWER,
          "step 6: a geometry the cluster window cannot scale stays esmart2 with its own reason (after the power domain)");
  }

  // ---- 第 6 步搬窗前按 Cluster 类核对第 0 步按 Esmart 类算的几何（Cluster 倍率上限 4，Esmart 8） ----
  // 几何都按第 0 步的做法以 ESMART 类算（RkgDispCalcPort0Geom），再交 RkgDispCalcScaleGeomFits 按 CLUSTER 类核对。
  // 开发板实测输入：源 1920x1080、目标 0 时序 3840x2160、scaling 3（stretched）、rect (0,0,3840,2160)（GPU 设备重启后
  // 第一次复制模式提交的 commit 行）与目标 1 的 1920x1080 identity；其余是倍率 4、5、8 与 6 倍缩小的边界。
  {
    static const struct {
      uint32_t    Scaling;
      uint32_t    SrcW;
      uint32_t    SrcH;
      uint32_t    DstW;
      uint32_t    DstH;
      uint32_t    Fits;   // 按 CLUSTER 类核对的期望结果
      uint32_t    Desk;   // 第 6 步的期望判定（其余前置都满足）
      const char *What;
    } Cases[] = {
      { RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 3840u, 2160u, RKG_DISP_SCALE_OK, RKG_DISP_DESK_R_OK,
        "board: 1920x1080 stretched to 3840x2160 (x2) moves to cluster2" },
      { RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 1920u, 1080u, RKG_DISP_SCALE_OK, RKG_DISP_DESK_R_OK,
        "board: 1920x1080 identity moves to cluster2" },
      { RKG_DISP_SCALE_STRETCHED, 960u, 540u, 3840u, 2160u, RKG_DISP_SCALE_OK, RKG_DISP_DESK_R_OK,
        "960x540 stretched to 3840x2160 (x4, the cluster limit) moves to cluster2" },
      { RKG_DISP_SCALE_ARCENTEREDMAX, 1024u, 768u, 3840u, 2160u, RKG_DISP_SCALE_OK, RKG_DISP_DESK_R_OK,
        "1024x768 aspect ratio centered max in 3840x2160 (rect 2880x2160, x2.8) moves to cluster2" },
      { RKG_DISP_SCALE_STRETCHED, 768u, 432u, 3840u, 2160u, RKG_DISP_SCALE_REJ_LIMIT, RKG_DISP_DESK_R_SCALE,
        "768x432 stretched to 3840x2160 (x5, esmart only) stays esmart2" },
      { RKG_DISP_SCALE_STRETCHED, 480u, 270u, 3840u, 2160u, RKG_DISP_SCALE_REJ_LIMIT, RKG_DISP_DESK_R_SCALE,
        "480x270 stretched to 3840x2160 (x8, the esmart limit) stays esmart2" },
      { RKG_DISP_SCALE_STRETCHED, 3840u, 2160u, 640u, 360u, RKG_DISP_SCALE_REJ_LIMIT, RKG_DISP_DESK_R_SCALE,
        "3840x2160 shrunk to 640x360 (1/6, esmart only) stays esmart2" },
    };
    const uint32_t BoardTake = RkgDispCalcScanAddrUsable(0xE74D0000ull);
    uint32_t       I;

    for (I = 0; I < (uint32_t)(sizeof(Cases) / sizeof(Cases[0])); I++) {
      RKG_DISP_WIN_GEOM Esm;
      RKG_DISP_WIN_GEOM Clu;
      uint32_t          EsmOk = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, Cases[I].Scaling, Cases[I].SrcW,
                                                     Cases[I].SrcH, Cases[I].SrcW * 4u, Cases[I].DstW, Cases[I].DstH,
                                                     &Esm);
      uint32_t          CluOk = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, Cases[I].Scaling, Cases[I].SrcW,
                                                     Cases[I].SrcH, Cases[I].SrcW * 4u, Cases[I].DstW, Cases[I].DstH,
                                                     &Clu);
      uint32_t          Fits = RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_CLUSTER, &Esm);
      // 换窗之后枚举按 CLUSTER 类报这条路径的缩放支持位：搬了的路径必须仍在支持位里，没搬的不在。
      uint32_t          Bit = (Cases[I].Scaling == RKG_DISP_SCALE_IDENTITY)    ? RKG_DISP_SCALE_SUP_IDENTITY
                              : (Cases[I].Scaling == RKG_DISP_SCALE_STRETCHED) ? RKG_DISP_SCALE_SUP_STRETCHED
                                                                               : RKG_DISP_SCALE_SUP_ARCENTEREDMAX;
      uint32_t          Sup = RkgDispCalcScaleSupport(RKG_DISP_SCALE_WIN_CLUSTER, Cases[I].SrcW, Cases[I].SrcH,
                                                      Cases[I].DstW, Cases[I].DstH);

      Check(EsmOk == 1u && Esm.Plan.Result == RKG_DISP_SCALE_OK && Fits == Cases[I].Fits &&
                RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_ESMART, &Esm) == RKG_DISP_SCALE_OK &&
                RkgDispCalcPort0DeskClosedPlan(3u, BoardTake, 1u, 1u, RKG_DISP_WIN_ESMART2, 1u, Fits, NULL) ==
                    Cases[I].Desk &&
                (((Sup & Bit) != 0u) == (Cases[I].Desk == RKG_DISP_DESK_R_OK)) &&
                (Cases[I].Fits != RKG_DISP_SCALE_OK ||
                 (CluOk == 1u && memcmp(&Clu.Plan, &Esm.Plan, sizeof(Esm.Plan)) == 0)),
            Cases[I].What);
    }
  }

  // ---- 几何核对的拒绝格：空几何、计划不是 OK、计划与按矩形重算的不一致 ----
  {
    RKG_DISP_WIN_GEOM G;

    Check(RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_CLUSTER, NULL) == RKG_DISP_SCALE_REJ_PARAM,
          "geometry fit: a null geometry is a bad parameter");
    (void)RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 7680u, 3840u, 2160u,
                               &G);
    G.Plan.Result = RKG_DISP_SCALE_REJ_LIMIT;
    Check(RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_CLUSTER, &G) == RKG_DISP_SCALE_REJ_PARAM,
          "geometry fit: a geometry whose plan is not ok is a bad parameter");
    G.Plan.Result = RKG_DISP_SCALE_OK;
    G.Plan.FactorX ^= 1u;
    Check(RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_CLUSTER, &G) == RKG_DISP_SCALE_REJ_MISMATCH,
          "geometry fit: a plan that differs from the one recomputed from its rectangle is a mismatch");
  }

  // ---- 结果码的名字：13 个码都有固定的英文说明，未知码回 unknown（0xE03 尾块与日志共用这一份） ----
  Check(RkgDispCalcDeskSwName(RKG_DISP_DESK_R_OK) != NULL && RkgDispCalcDeskSwName(RKG_DISP_DESK_R_MISMATCH) != NULL &&
            RkgDispCalcDeskSwName(RKG_DISP_DESK_R_TIMEOUT) != NULL && RkgDispCalcDeskSwName(99u) != NULL,
        "the result names cover ok, mismatch, timeout and the unknown code");
  Check(RkgDispCalcDeskSwName(RKG_DISP_DESK_R_NOCLUSTER) != RkgDispCalcDeskSwName(RKG_DISP_DESK_R_NOSNAP),
        "the two snapshot reasons have distinct names (the board log tells them apart)");

  // ---- 快照项表的掩码：ESMART2 的 REGION0_CTRL 是格式位 | WIN_EN（回退写回用它合入）----
  for (i = 0u; RkgDispCalcSnapItem(i, &It) != 0u; i++) {
    if (It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 3u) {
      break;
    }
  }
  Check(It.Block == RKG_DISP_SNAP_BLK_WIN && It.Slot == 3u && It.Off == E2CtrlOff && It.Mask == 0x33Fu,
        "snapshot slot 3 is esmart2 region0_ctrl at 0x%04lx with mask 0x%08lx (format bits | win_en)", It.Off, It.Mask);

  // ---- 正向读回不符时的当场写回清单：ESMART2 开（快照值）、CLUSTER2 关（两笔 bit0），地址不动（3 笔）----
  N = RkgDispCalcPort0DeskRollbackWrites(E2Ctrl, It.Mask, W, 16u);
  Check(N == 3u, "the rollback list has 3 writes, got %u", N);
  Check(W[0].Off == E2CtrlOff && W[0].Mask == 0x33Fu && W[0].Val == E2Ctrl,
        "rollback write 1: esmart2 region0_ctrl @0x%04lx <- 0x%08lx (mask 0x33f: win_en back to 1 with the firmware "
        "format)", W[0].Off, W[0].Val);
  Check(W[1].Off == 0x1400u && W[1].Mask == RKG_DISP_MPO_CL_ENABLE && W[1].Val == 0u,
        "rollback write 2: cluster2 win_ctrl0 @0x%04lx bit0 -> 0 (same mask and value as the T7 close table)",
        W[1].Off);
  Check(W[2].Off == 0x1500u && W[2].Mask == RKG_DISP_MPO_CL_ENABLE && W[2].Val == 0u,
        "rollback write 3: cluster2 cluster_ctrl @0x%04lx bit0 -> 0; no mst write (the forward never touched esmart2's)",
        W[2].Off);
  Check(RkgDispCalcPort0DeskRollbackWrites(E2Ctrl, It.Mask, NULL, 16u) == 0u &&
            RkgDispCalcPort0DeskRollbackWrites(E2Ctrl, It.Mask, W, 2u) == 0u,
        "a null out or a too-small max gives 0 writes");

  // ---- 反向的四笔：ESMART2 的 MST 写正在扫的地址、REGION0_CTRL 按快照合入、CLUSTER2 的两个使能位清 0 ----
  N = RkgDispCalcPort0DeskBackWrites(0xDEC20000u, E2Ctrl, It.Mask, W, 16u);
  Check(N == 4u, "the back list has 4 writes, got %u", N);
  Check(W[0].Off == E2MstOff && W[0].Mask == 0xFFFFFFFFu && W[0].Val == 0xDEC20000u,
        "back write 1: esmart2 yrgb_mst @0x%04lx <- 0xdec20000 (the address cluster2 is scanning, so the picture "
        "stays on the same buffer)", W[0].Off);
  Check(W[1].Off == E2CtrlOff && W[1].Mask == 0x33Fu && W[1].Val == E2Ctrl,
        "back write 2: esmart2 region0_ctrl merged with the snapshot value (win_en 1)");
  Check(W[2].Off == 0x1400u && W[2].Mask == RKG_DISP_MPO_CL_ENABLE && W[2].Val == 0u &&
            W[3].Off == 0x1500u && W[3].Mask == RKG_DISP_MPO_CL_ENABLE && W[3].Val == 0u,
        "back writes 3 and 4: cluster2's two enable bits -> 0, everything rides one cfg_done");
  Check(RkgDispCalcPort0DeskBackWrites(0xDEC20000u, E2Ctrl, It.Mask, W, 3u) == 0u &&
            RkgDispCalcPort0DeskBackWrites(0xDEC20000u, E2Ctrl, 0u, W, 16u) == 0u,
        "a too-small max or a zero mask gives 0 writes");

  // ---- 记录到 MST 偏移的换算：换窗成功后翻页写点与中断读回按 0x1410（与 D72 的 CLUSTER2 一格互认）----
  Check(RkgDispCalcDeskMstOff(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2) == 0x1410u &&
            RkgDispCalcDeskMstOff(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2) == E2MstOff,
        "the record conversion: cluster2 mst 0x1410, esmart2 mst 0x1c14 (the port table value)");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 desk layer：翻页打开/回退的写表按当前桌面窗口核对
// =====================================================================================================================
// DeskCluster bit0 = 1 时第一个口的桌面是 CLUSTER2（块基址 0x1400，YRGB_MST 在 +0x10 = 0x1410）：翻页的写点与慢路径
// 回退按 DeskWin[0] 选写表。本组核对的是 dispout_calc.c 里的使能写表（EnWrite：Esmart 一笔、Cluster 两笔），关窗口与
// 开窗口入口都用它。
// 光标绑定的读通道号核对改按同一总线上开着的每个窗口现在用着的号（hosttest_mpo 的 M 节，RkgDispCalcMpoWinLiveIds）。
// 缓冲长度判定按桌面窗口的几何记录（两种桌面同一份）。
// 真实输入：ESMART2 固件 CTRL1 0xD0C0；1080p 窗口几何
// 1920×1080 行距 7680；CLUSTER2 的读通道号
// 2/3 取池表（板上 CLUSTER2 窗口当时关着，寄存器读数没有）[推断]。
void
TestPort0DeskLayer (void)
{
  RKG_DISP_WIN_WRITE W[4];

  Section("DSP-HDMI-P0SW port0 desk layer");

  // ---- 使能一笔/两笔（关窗口与开窗口入口）----
  Check(RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 0u, W, 2u) == 2u &&
            W[0].Off == 0x1400u && W[0].Mask == RKG_DISP_MPO_CL_ENABLE && W[0].Val == 0u &&
            W[1].Off == 0x1500u && W[1].Mask == RKG_DISP_MPO_CL_ENABLE && W[1].Val == 0u &&
            RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 1u, W, 2u) == 2u &&
            W[0].Val == RKG_DISP_MPO_CL_ENABLE && W[1].Val == RKG_DISP_MPO_CL_ENABLE &&
            RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 0u, NULL, 0u) == 2u &&
            RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 0u, W, 1u) == 0u,
        "the enable writes on cluster2 are two pens (win_ctrl0 0x1400 and cluster_ctrl 0x1500), 0 or 1");

  // ---- 缓冲长度判定按 CLUSTER2 的窗口记录（同一份 1080p 几何）----
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, D67_LEN_1080 - 1u, 7680u, NULL) == RKG_DISP_P0SCAN_FW &&
            RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, D67_LEN_1080, 7680u, NULL) == RKG_DISP_P0SCAN_BUF &&
            RkgDispCalcPort0LayerFits(RkgDispCalcPort0WinPack(1920u, 1080u, 7680u), NULL) == 1u,
        "the buffer rule takes the desk window's geometry (cluster2 keeps the same record): one byte short goes to the "
        "firmware framebuffer, step 0 passes the geometry");

}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 write back：第一个口写回的处置
// =====================================================================================================================
// 六种情形 × 三处入口（停止设备、换模式失败、10 秒重写回）。三处入口走同一份判定
// （dispout_calc.c 的 RkgDispCalcPort0WriteBack），所以同一种情形在三处入口上的结论必须一致。
// 输入用板上的真实 EDID：Linkr（256 字节，没声明 SCDC，链路上限 340 000 kHz）与 Pixio（384 字节，声明 SCDC）。

// 写回序列里的一笔（低 8 位放块号与槽号，高位放这笔的种类）
#define D72_OP_ITEM   0x10000000u   // 快照项表的一项（PHY0 那 12 项不逐项写）
#define D72_OP_COMMIT 0x20000000u   // 一笔 CFG_DONE
#define D72_OP_RELOCK 0x30000000u   // PHY0 按快照时钟重走一次
#define D72_OP_SCAN   0x40000000u   // 扫描地址写成固件帧缓冲
#define D72_OP_LINK   0x50000000u   // 链路设置那一拍（低 8 位放这一拍动哪几步）

// 拼一条写回序列：写回快照时序的那一档 = PHY0 重走（碰过才重走）+ 项表倒序逐项写 + 项表里那一笔提交
// + 扰码那一拍；不写回时序的那一档 = 只把扫描地址交回固件帧缓冲 + 一笔提交 + 扰码那一拍。
// 扰码那一拍用纯函数 RkgDispCalcLinkSteps 算：这一步里带不带 SCDC 写，看的就是那一步的位。
static uint32_t
D72BuildSeq (uint32_t *Out, uint32_t Max, uint32_t WriteTiming, uint32_t Scramble, uint32_t ScdcPresent,
             uint32_t State, uint32_t PhyTouched)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           n = 0;
  uint32_t           i;

  if (WriteTiming != 0u) {
    if ((RkgDispCalcSnapRestoreRelock(PhyTouched) != 0u) && (n < Max)) {
      Out[n++] = D72_OP_RELOCK;
    }
    for (i = 0; i < RkgDispCalcSnapItemCount(); i++) {
      if (RkgDispCalcSnapRestoreItem(i, &It) != 1u) {
        continue;
      }
      if (n >= Max) {
        break;
      }
      Out[n++] = D72_OP_ITEM | ((uint32_t)It.Block << 8) | It.Slot;
      if ((RkgDispCalcSnapCommitAfter(i) != 0u) && (n < Max)) {
        Out[n++] = D72_OP_COMMIT;
      }
    }
  } else {
    if (n < Max) {
      Out[n++] = D72_OP_SCAN;
    }
    if (n < Max) {
      Out[n++] = D72_OP_COMMIT;
    }
  }
  if (n < Max) {
    Out[n++] = D72_OP_LINK | RkgDispCalcLinkSteps(State, Scramble, ScdcPresent, 1u);
  }
  return n;
}

// 一种情形：取快照时那台的 EDID 指纹（0 = 取快照时没有 EDID）、快照的像素时钟、当前缓存的 EDID 指纹
// （0 = 现在没有 EDID）、当前那台的能力（链路上限与 SCDC 声明）、期望的结论。
typedef struct _D72_CASE {
  const char *Name;
  uint32_t    SnapHash;
  uint32_t    SnapClock;
  uint32_t    CurHash;
  uint32_t    CurMax;
  uint32_t    CurScdc;
  uint32_t    Changed;
  const char *WhyName;
  uint32_t    WriteTiming;
  const char *DispName;
  uint32_t    Scramble;
  uint32_t    ScdcPresent;
} D72_CASE;

void
TestPort0WriteBack (void)
{
  static const char *Entry[3] = {"stop", "commit-fail", "retry"};
  RKG_DISP_EDID_INFO LinkrInfo;
  RKG_DISP_EDID_INFO PixioInfo;
  D72_CASE           Cases[6];
  uint32_t           MainSeq[128];
  uint32_t           NewSeq[128];
  uint32_t           Count = 0;
  uint32_t           LinkrHash = 0;
  uint32_t           PixioHash = 0;
  uint32_t           Changed = 0;
  uint32_t           WriteTiming = 0;
  uint32_t           Scramble = 0;
  uint32_t           ScdcPresent = 0;
  const char        *WhyName = NULL;
  const char        *DispName = NULL;
  uint32_t           MainN;
  uint32_t           NewN;
  uint32_t           Steps;
  uint32_t           c;
  uint32_t           e;

  Section("DSP-HDMI-P0SW port0 write back");

  // 板上两份真实 EDID：先解出来，后面的能力输入都用解出来的值，不用写死的数。
  Check(EdidParseDefault(kEdidLinkr, (uint32_t)sizeof(kEdidLinkr), &LinkrInfo, NULL, 0, &Count) == RKG_DISP_EDID_OK,
        "the board Linkr edid (256 bytes) parses");
  Check(EdidParseDefault(kEdidPixio, (uint32_t)sizeof(kEdidPixio), &PixioInfo, NULL, 0, &Count) == RKG_DISP_EDID_OK,
        "the board Pixio edid (384 bytes) parses");
  Check(LinkrInfo.LinkMaxKhz == 340000u && LinkrInfo.HfScdcPresent == 0u,
        "Linkr declares no scdc and its link max is 340000 khz (read from its edid)");
  Check(PixioInfo.HfScdcPresent == 1u && PixioInfo.LinkMaxKhz >= 594000u,
        "Pixio declares scdc and its link max takes 594000 khz (read from its edid)");
  LinkrHash = RkgDispCalcEdidFingerprint(kEdidLinkr, (uint32_t)sizeof(kEdidLinkr));
  PixioHash = RkgDispCalcEdidFingerprint(kEdidPixio, (uint32_t)sizeof(kEdidPixio));
  Check(LinkrHash != 0u && PixioHash != 0u, "the two board edids have a non-zero fingerprint");
  Check(LinkrHash != PixioHash, "the two board edids have different fingerprints");
  Check(RkgDispCalcEdidFingerprint(NULL, 256u) == 0u && RkgDispCalcEdidFingerprint(kEdidLinkr, 0u) == 0u,
        "no edid gives no fingerprint (0)");

  // 四种情形（第五种另说）：没换过、换成不声明 SCDC 的显示器、换成能力足够的显示器、取快照时没有 EDID。
  memset(Cases, 0, sizeof(Cases));
  Cases[0].Name = "not changed (Linkr stays on port 0)";
  Cases[0].SnapHash = LinkrHash;
  Cases[0].SnapClock = 148500u;              // 固件在 Linkr 上出的 1080p60
  Cases[0].CurHash = LinkrHash;
  Cases[0].CurMax = LinkrInfo.LinkMaxKhz;
  Cases[0].CurScdc = LinkrInfo.HfScdcPresent;
  Cases[0].Changed = 0u;
  Cases[0].WhyName = "the edids are the same";
  Cases[0].WriteTiming = 1u;
  Cases[0].DispName = "write the snapshot timing back";
  Cases[0].Scramble = 0u;
  Cases[0].ScdcPresent = 0u;

  Cases[1].Name = "swapped to a display that declares no scdc (Pixio -> Linkr)";
  Cases[1].SnapHash = PixioHash;
  Cases[1].SnapClock = 594000u;              // 固件在 Pixio 上出的 4K60
  Cases[1].CurHash = LinkrHash;
  Cases[1].CurMax = LinkrInfo.LinkMaxKhz;
  Cases[1].CurScdc = LinkrInfo.HfScdcPresent;
  Cases[1].Changed = 1u;
  Cases[1].WhyName = "the edid is different";
  Cases[1].WriteTiming = 0u;
  Cases[1].DispName = "keep the current mode (the sink link max is below the snapshot clock)";
  Cases[1].Scramble = 0u;
  Cases[1].ScdcPresent = 0u;

  Cases[2].Name = "swapped to a display that can bear the snapshot (Linkr -> Pixio)";
  Cases[2].SnapHash = LinkrHash;
  Cases[2].SnapClock = 148500u;
  Cases[2].CurHash = PixioHash;
  Cases[2].CurMax = PixioInfo.LinkMaxKhz;
  Cases[2].CurScdc = PixioInfo.HfScdcPresent;
  Cases[2].Changed = 1u;
  Cases[2].WhyName = "the edid is different";
  Cases[2].WriteTiming = 1u;
  Cases[2].DispName = "write the snapshot timing back";
  Cases[2].Scramble = 0u;                     // 148500 不高于 340000，这一拍不要扰码
  Cases[2].ScdcPresent = 1u;

  Cases[3].Name = "no edid at the snapshot";
  Cases[3].SnapHash = 0u;                     // 取快照时还没有 EDID
  Cases[3].SnapClock = 594000u;
  Cases[3].CurHash = LinkrHash;
  Cases[3].CurMax = LinkrInfo.LinkMaxKhz;
  Cases[3].CurScdc = LinkrInfo.HfScdcPresent;
  Cases[3].Changed = 1u;
  Cases[3].WhyName = "there was no edid at the snapshot";
  Cases[3].WriteTiming = 0u;
  Cases[3].DispName = "keep the current mode (the sink link max is below the snapshot clock)";
  Cases[3].Scramble = 0u;
  Cases[3].ScdcPresent = 0u;

  // 第五种：时钟收得下，但要扰码而这台没声明 SCDC。板上两份 EDID 凑不出这一档（Linkr 的上限就是
  // 340 000，Pixio 声明了 SCDC），所以这一档的能力值（链路上限与 SCDC 声明）是替换值；EDID 的身份两格
  // 仍取板上的真实值。
  Cases[4].Name = "the clock fits but the sink declares no scdc";
  Cases[4].SnapHash = PixioHash;
  Cases[4].SnapClock = 400000u;              // 高于 340000：这一拍要扰码
  Cases[4].CurHash = LinkrHash;
  Cases[4].CurMax = 600000u;                 // 这一格用替换值：链路上限收得下
  Cases[4].CurScdc = 0u;                     // 这一格用替换值：没声明 SCDC
  Cases[4].Changed = 1u;
  Cases[4].WhyName = "the edid is different";
  Cases[4].WriteTiming = 0u;
  Cases[4].DispName = "keep the current mode (the snapshot needs scrambling and the sink declares no scdc)";
  Cases[4].Scramble = 0u;
  Cases[4].ScdcPresent = 0u;

  // 第六种：第一个口一直空着。开发板实测（只接第二个口、第一个口空着时停止设备）：参考指纹 0（0 字节），写回前补读
  // 时热插拔为低、没有读，当前指纹 0（0 字节），has edid 0、链路上限按缺省 340000、scdc declared 0，写回用的时钟
  // 148500。两边都没有 EDID 不算换过（不写 W），写回处置是整组写回快照时序。
  Cases[5].Name = "port 0 empty at the snapshot and now (board: no sink)";
  Cases[5].SnapHash = 0u;
  Cases[5].SnapClock = 148500u;
  Cases[5].CurHash = 0u;
  Cases[5].CurMax = 340000u;
  Cases[5].CurScdc = 0u;
  Cases[5].Changed = 0u;
  Cases[5].WhyName = "there was no edid at the snapshot and there is none now";
  Cases[5].WriteTiming = 1u;
  Cases[5].DispName = "write the snapshot timing back";
  Cases[5].Scramble = 0u;
  Cases[5].ScdcPresent = 0u;

  // 三处入口各一项：同一种情形在三处入口上的结论必须一致（判定只有一份，在写回本体里做一次）。
  for (e = 0; e < 3u; e++) {
    for (c = 0; c < 6u; c++) {
      Check(RkgDispCalcPort0WriteBack(Cases[c].SnapClock, Cases[c].SnapHash, Cases[c].CurHash, Cases[c].CurMax,
                                      Cases[c].CurScdc, &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName,
                                      &DispName) == 0u,
            "%s: the write back decision is computed (entry %s)", Cases[c].Name, Entry[e]);
      Check(Changed == Cases[c].Changed && WriteTiming == Cases[c].WriteTiming && Scramble == Cases[c].Scramble &&
            ScdcPresent == Cases[c].ScdcPresent && WhyName != NULL && DispName != NULL &&
            strcmp(WhyName, Cases[c].WhyName) == 0 && strcmp(DispName, Cases[c].DispName) == 0,
            "%s: changed %u (%s), write the snapshot timing %u, scramble %u, scdc %u, disposition: %s (entry %s)",
            Cases[c].Name, Changed, (WhyName != NULL) ? WhyName : "null", WriteTiming, Scramble, ScdcPresent,
            (DispName != NULL) ? DispName : "null", Entry[e]);
    }
  }

  // 没换显示器时，写回与改动前相同：项表逐项写 + 提交那一笔 + 扰码那一拍，顺序与数量都逐笔一样。
  // 改动前那一档：写回快照的时序，扰码按快照时钟算（RkgDispCalcLinkStateFromSnapClock），SCDC 按当前
  // 这台显示器的 EDID 声明走。这里把两条序列摆出来比。
  MainN = D72BuildSeq(MainSeq, 128u, 1u,
                      (RkgDispCalcLinkStateFromSnapClock(Cases[0].SnapClock) == RKG_DISP_LINK_STATE_ON) ? 1u : 0u,
                      Cases[0].CurScdc, RKG_DISP_LINK_STATE_OFF, 1u);
  (VOID)RkgDispCalcPort0WriteBack(Cases[0].SnapClock, Cases[0].SnapHash, Cases[0].CurHash, Cases[0].CurMax,
                                  Cases[0].CurScdc, &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName, &DispName);
  NewN = D72BuildSeq(NewSeq, 128u, WriteTiming, Scramble, ScdcPresent, RKG_DISP_LINK_STATE_OFF, 1u);
  Check(MainN == NewN && memcmp(MainSeq, NewSeq, MainN * sizeof(uint32_t)) == 0,
        "not changed: the write back sequence is the same as before the change (%u step(s))", MainN);

  // 换成不声明 SCDC 的显示器：扰码那一拍一步都不动显示器的 SCDC（源端那一位可以关）。
  (VOID)RkgDispCalcPort0WriteBack(Cases[1].SnapClock, Cases[1].SnapHash, Cases[1].CurHash, Cases[1].CurMax,
                                  Cases[1].CurScdc, &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName, &DispName);
  Steps = RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_ON, Scramble, ScdcPresent, 1u);
  Check((Steps & (RKG_DISP_LINK_STEP_SCDC_SET | RKG_DISP_LINK_STEP_SCDC_REWRITE | RKG_DISP_LINK_STEP_SCDC_CLEAR)) == 0u,
        "swapped to a sink that declares no scdc: no scdc write at all (steps 0x%02x)", Steps);
  Check((Steps & RKG_DISP_LINK_STEP_SCRAMB_ON) == 0u, "swapped to a sink that declares no scdc: the scrambler is not "
        "turned on");
  Check(WriteTiming == 0u, "swapped to a sink that declares no scdc: the snapshot timing is not written back");

  // 换成能力足够的显示器：写回照旧，扰码按快照时钟那一格走（SCDC 声明照当前这台显示器的）。
  (VOID)RkgDispCalcPort0WriteBack(Cases[2].SnapClock, Cases[2].SnapHash, Cases[2].CurHash, Cases[2].CurMax,
                                  Cases[2].CurScdc, &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName, &DispName);
  Check(WriteTiming == 1u && Scramble == 0u && ScdcPresent == 1u,
        "swapped to a sink that can bear the snapshot: the snapshot is written back as before");
  Steps = RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, Scramble, ScdcPresent, 1u);
  Check(Steps == RKG_DISP_LINK_STEP_NONE, "swapped to a sink that can bear the snapshot: the link step writes nothing");

  // 取快照时没有 EDID：按"也算换过"算，当前这台收不下的时序不写回。
  (VOID)RkgDispCalcPort0WriteBack(Cases[3].SnapClock, Cases[3].SnapHash, Cases[3].CurHash, Cases[3].CurMax,
                                  Cases[3].CurScdc, &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName, &DispName);
  Check(Changed == 1u && WhyName != NULL && strcmp(WhyName, "there was no edid at the snapshot") == 0 && WriteTiming == 0u,
        "no edid at the snapshot: counted as changed and the snapshot timing is not written back");

  // 第一问单独核：五种组合（参考有无 × 现在有无 × 指纹同否）。只有"两边都没有 EDID"与"指纹相同"
  // 两格不算换过，其余三格算换过。指纹取板上两份真实 EDID 的指纹，0 取开发板实测的"0 字节 0x00000000"。
  WhyName = NULL;
  Check(RkgDispCalcPort0EdidChanged(0u, 0u, &WhyName) == 0u && WhyName != NULL &&
        strcmp(WhyName, "there was no edid at the snapshot and there is none now") == 0,
        "edid changed: no edid at the snapshot and none now (board, port 0 empty) is not a change");
  Check(RkgDispCalcPort0EdidChanged(0u, LinkrHash, &WhyName) == 1u && WhyName != NULL &&
        strcmp(WhyName, "there was no edid at the snapshot") == 0,
        "edid changed: no edid at the snapshot but one now (plugged in after the snapshot) is a change");
  Check(RkgDispCalcPort0EdidChanged(PixioHash, 0u, &WhyName) == 1u && WhyName != NULL &&
        strcmp(WhyName, "there is no edid now") == 0,
        "edid changed: an edid at the snapshot and none now (unplugged or unreadable) is a change");
  Check(RkgDispCalcPort0EdidChanged(PixioHash, LinkrHash, &WhyName) == 1u && WhyName != NULL &&
        strcmp(WhyName, "the edid is different") == 0, "edid changed: two different edids is a change");
  Check(RkgDispCalcPort0EdidChanged(LinkrHash, LinkrHash, &WhyName) == 0u && WhyName != NULL &&
        strcmp(WhyName, "the edids are the same") == 0, "edid changed: the same edid is not a change");
  Check(RkgDispCalcPort0EdidChanged(0u, 0u, NULL) == 0u && RkgDispCalcPort0EdidChanged(0u, LinkrHash, NULL) == 1u,
        "edid changed: the name out pointer is optional");

  // 第一个口空着时的写回序列与"快照时没有 EDID、现在有一台收得下的显示器"那一档逐笔相同：第一问只改日志，
  // 写回什么只由第二问定（两档的能力输入相同：链路上限 340000、没声明 SCDC、快照时钟 148500）。
  (VOID)RkgDispCalcPort0WriteBack(Cases[5].SnapClock, 0u, LinkrHash, LinkrInfo.LinkMaxKhz, LinkrInfo.HfScdcPresent,
                                  &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName, &DispName);
  Check(Changed == 1u, "no edid at the snapshot, Linkr now at 148500: still counted as changed");
  MainN = D72BuildSeq(MainSeq, 128u, WriteTiming, Scramble, ScdcPresent, RKG_DISP_LINK_STATE_OFF, 1u);
  (VOID)RkgDispCalcPort0WriteBack(Cases[5].SnapClock, Cases[5].SnapHash, Cases[5].CurHash, Cases[5].CurMax,
                                  Cases[5].CurScdc, &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName, &DispName);
  NewN = D72BuildSeq(NewSeq, 128u, WriteTiming, Scramble, ScdcPresent, RKG_DISP_LINK_STATE_OFF, 1u);
  Check(Changed == 0u && MainN == NewN && memcmp(MainSeq, NewSeq, MainN * sizeof(uint32_t)) == 0,
        "port 0 empty: not changed, the write back sequence is the same as the changed case (%u step(s))", NewN);

  // 第五种：时钟收得下但没声明 SCDC：那一档也不写回（要扰码的时序它解不出来）。
  (VOID)RkgDispCalcPort0WriteBack(Cases[4].SnapClock, Cases[4].SnapHash, Cases[4].CurHash, Cases[4].CurMax,
                                  Cases[4].CurScdc, &Changed, &WriteTiming, &Scramble, &ScdcPresent, &WhyName, &DispName);
  Check(WriteTiming == 0u && DispName != NULL &&
        strcmp(DispName, "keep the current mode (the snapshot needs scrambling and the sink declares no scdc)") == 0,
        "the clock fits but the sink declares no scdc: the snapshot timing is not written back");

  // ---- 写回之后那一次链路设置：两档都由 RkgDispCalcLinkPlanWire 算，写回判定只决定用哪一组 ----
  // 写回快照那一档：固件的 1080p60（开发板实测快照时钟 148 500 kHz）按 8 位 RGB，不扰码、1/10。
  {
    RKG_DISP_LINK_PLAN Wb;
    RKG_DISP_LINK_PLAN Ref;

    memset(&Wb, 0xA5, sizeof(Wb));
    Check(RkgDispCalcPort0WbLinkPlan(1u, 148500u, 594000u, 10u, RKG_DISP_WIRE_YUV444, 1u, &Wb) == 1u &&
          Wb.PixelKhz == 148500u && Wb.Bpc == 8u && Wb.CharRateKhz == 148500u && Wb.TmdsRateKhz == 1485000u &&
          Wb.Scramble == 0u && Wb.Lane140 == 0u,
          "write back the snapshot (board snapshot clock 148500): 8 bit rgb, char 148500, no scramble, 1/10 (keep inputs "
          "ignored)");
    // 快照是 4K60（Pixio 由固件点成 4K60）而显示器声明 SCDC：扰码、1/40，与按同一组输入调链路计划的结果一致。
    (VOID)RkgDispCalcLinkPlanWire(594000u, 8u, RKG_DISP_WIRE_RGB, 1u, 600000u, 1u, 600000u, &Ref);
    Check(RkgDispCalcPort0WbLinkPlan(1u, 594000u, 0u, 0u, 0u, 1u, &Wb) == 1u && Wb.CharRateKhz == Ref.CharRateKhz &&
          Wb.TmdsRateKhz == Ref.TmdsRateKhz && Wb.Scramble == 1u && Wb.Lane140 == 1u,
          "write back a 4k60 snapshot to a sink with scdc: the same plan as the link plan (char %u, scramble 1, 1/40)",
          Wb.CharRateKhz);
    // 保持当前模式那一档：按进写回之前的生效时钟与实际出的编码、位深。4K60 4:2:0 8 位是 297 000，不扰码；旧写法按
    // 8 位 RGB 的 594 000 与"保持档恒不扰码"拼出"1/40、不扰码"的计划。
    Check(RkgDispCalcPort0WbLinkPlan(0u, 148500u, 594000u, 8u, RKG_DISP_WIRE_YUV420, 1u, &Wb) == 1u &&
          Wb.PixelKhz == 594000u && Wb.CharRateKhz == 297000u && Wb.Scramble == 0u && Wb.Lane140 == 0u,
          "keep the current mode at 4k60 4:2:0 8 bit: char 297000 from the actual wire format, no scramble, 1/10");
    Check(RkgDispCalcPort0WbLinkPlan(0u, 594000u, 594000u, 8u, RKG_DISP_WIRE_RGB, 1u, &Wb) == 1u &&
          Wb.CharRateKhz == 594000u && Wb.Scramble == 1u && Wb.Lane140 == 1u,
          "keep the current mode at 4k60 rgb on a sink with scdc: scramble and 1/40 follow the current mode");
    // 显示器没声明 SCDC：字符率与码率照算，不扰码（显示器的 SCDC 一个偏移都不访问）。
    Check(RkgDispCalcPort0WbLinkPlan(0u, 148500u, 594000u, 8u, RKG_DISP_WIRE_RGB, 0u, &Wb) == 1u &&
          Wb.CharRateKhz == 594000u && Wb.Scramble == 0u,
          "keep the current mode on a sink without scdc: no scramble, the char rate still 594000");
    // 没有时钟（没有生效模式、快照时钟不知道）与位深不合格：不设链路。
    Check(RkgDispCalcPort0WbLinkPlan(0u, 148500u, 0u, 8u, RKG_DISP_WIRE_RGB, 1u, &Wb) == 0u &&
          RkgDispCalcPort0WbLinkPlan(1u, 0u, 594000u, 8u, RKG_DISP_WIRE_RGB, 1u, &Wb) == 0u &&
          RkgDispCalcPort0WbLinkPlan(0u, 148500u, 148500u, 9u, RKG_DISP_WIRE_RGB, 1u, &Wb) == 0u &&
          RkgDispCalcPort0WbLinkPlan(1u, 148500u, 0u, 0u, 0u, 1u, NULL) == 0u,
          "no clock for the chosen branch, a bad depth or no output: no link plan, the link step is skipped");
  }

  // 出参为 NULL：出参不对时一个都不填，回非 0。
  Check(RkgDispCalcPort0WriteBack(148500u, LinkrHash, LinkrHash, 340000u, 0u, NULL, &WriteTiming, &Scramble,
                                   &ScdcPresent, &WhyName, &DispName) != 0u,
        "a null out pointer is refused");
  Check(RkgDispCalcPort0WriteBack(148500u, LinkrHash, LinkrHash, 340000u, 0u, &Changed, &WriteTiming, &Scramble,
                                   &ScdcPresent, NULL, NULL) == 0u,
        "the two name out pointers are optional");
}

// =====================================================================================================================
// DSP-HDMI-P0SW port0 close wait：进待机之前关桌面窗口的做法（换模式第 1 步与显示器唤醒共用一段）
// =====================================================================================================================
// 待机的 VP 不取影子寄存器，本口提交位不会自清，旧做法在唤醒路径上必等满轮询预算再写一行 W（开发板实测
// "port 0 desktop window 8 close: cfg_done after closing the desktop window did not self clear"，同一行也在
// 2044.958 s 与 2242.570 s 的唤醒里出现）。真实输入是开发板实测的 VP2 DSP_CTRL：待机读回 0x8001000f
// （disp.vop2: port 0 standby: already in standby (dsp_ctrl 0x8001000f)），出图值 0x0001000f 与 0x0000000f
// （standby committed 行的改前值）；关停把窗口关在第 3 步、第 4 步才进待机，所以唤醒换模式时是"待机 + 窗口已关"。
void
TestPort0CloseWait (void)
{
  Section("DSP-HDMI-P0SW port0 close wait");

  // ---- 待机判 RkgDispCalcVpStandby：生效读回与软件缓存都带 bit31 才算（RkgDispVpStandby 的既有口径）----
  Check(RkgDispCalcVpStandby(0x8001000fu, 0x8001000fu) == 1u,
        "board standby readback 0x8001000f on both the live and the cached value: in standby");
  Check(RkgDispCalcVpStandby(0x0001000fu, 0x0001000fu) == 0u && RkgDispCalcVpStandby(0x0000000fu, 0x0000000fu) == 0u,
        "board lit values 0x0001000f / 0x0000000f on both sides: not in standby");
  Check(RkgDispCalcVpStandby(0x8001000fu, 0x0001000fu) == 0u,
        "live 0x8001000f with cached 0x0001000f (standby mid-flight, the last write is not standby): not in standby");
  Check(RkgDispCalcVpStandby(0x0001000fu, 0x8001000fu) == 0u,
        "live 0x0001000f with cached 0x8001000f (the wake-up clear has not reached the hardware yet): not in standby");
  Check(RkgDispCalcVpStandby(0xFFFFFFFFu, 0xFFFFFFFFu) == 1u && RkgDispCalcVpStandby(0u, 0x80000000u) == 0u,
        "only bit31 decides: all-ones counts, zero live value does not");

  // ---- 做法 RkgDispCalcPort0CloseWait：（待机 × 窗口使能位读回）四格 ----
  Check(RkgDispCalcPort0CloseWait(1u, 0u) == RKG_DISP_P0CLOSE_SKIP,
        "board wake-up cell (standby 1, enable bits 0: the power-off step 3 already closed the window): skip, "
        "no write and no wait");
  Check(RkgDispCalcPort0CloseWait(1u, 1u) == RKG_DISP_P0CLOSE_NOWAIT,
        "standby with the window still open: write the close, do not wait (it lands when the standby clears)");
  Check(RkgDispCalcPort0CloseWait(0u, 0u) == RKG_DISP_P0CLOSE_WAIT &&
            RkgDispCalcPort0CloseWait(0u, 1u) == RKG_DISP_P0CLOSE_WAIT,
        "not in standby: the existing behavior, write the close and wait for cfg_done either way");
}

// =====================================================================================================================
// DSP-MON-HPD port0 vp halt：VP2 出不出帧（待机，或 PHY0 复位置位着没有像素时钟），决定关窗口与进待机等不等
// =====================================================================================================================
// 开发板实测（先 Linkr 后 Pixio 插回，Linkr 插上那一刻）："W disp.vop2: port 0 desktop window 6 close: cfg_done after
// closing the desktop window did not self clear" 与 "W disp.vop2: port 0 standby NOT confirmed"。窗口 6 是 CLUSTER2
// （第一个口接管之后的桌面窗口）。接上显示器时第一个口若由固件点亮（本层没有点亮记录），读 EDID 走临时锁相，收尾把
// PHY0 的复位置位（Port0PhyTouched 1、复位放开记录 0）；VP2 不在待机（开发板实测的出图值 0x0000000f / 0x0001000f），
// 却没有像素时钟，随后提交里的关窗口与进待机两处等待都等满预算。待机的那一格用开发板实测的待机值 0x8001000f。
void
TestPort0VpHalt (void)
{
  RKG_DISP_WIN_WRITE W[2];
  uint32_t           Halt;

  Section("DSP-MON-HPD port0 vp halt");

  // ---- 板上的窗口：CLUSTER2 的关窗口是两笔（WIN_CTRL0 与 CLUSTER_CTRL），读回其一不为 0 即开着 ----
  Check(RKG_DISP_WIN_CLUSTER2 == 6u && RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 0u, W, 2u) == 2u,
        "board desktop window 6 is cluster2: the close writes two enable fields");

  // ---- 接上显示器、读 EDID 的临时锁相刚把 PHY0 置回复位：不在待机但没有像素时钟 ----
  Halt = RkgDispCalcPort0VpHalt(RkgDispCalcVpStandby(0x0000000fu, 0x0000000fu), 1u, 0u);
  Check(Halt == RKG_DISP_P0VP_NO_CLOCK,
        "board connect: dsp_ctrl 0x0000000f (lit, no standby bit), phy0 touched 1, resets released 0: no pixel clock");
  Check(RkgDispCalcPort0CloseWait(Halt != RKG_DISP_P0VP_RUN, 1u) == RKG_DISP_P0CLOSE_NOWAIT,
        "board connect with window 6 still enabled: write the close, do not wait for cfg_done");
  Check(RkgDispCalcPort0CloseWait(Halt != RKG_DISP_P0VP_RUN, 0u) == RKG_DISP_P0CLOSE_SKIP,
        "no pixel clock and the window already closed: nothing written, no wait");
  Check(RkgDispCalcPort0VpHalt(RkgDispCalcVpStandby(0x0001000fu, 0x0001000fu), 1u, 0u) == RKG_DISP_P0VP_NO_CLOCK,
        "board lit value 0x0001000f with phy0 held in reset: no pixel clock as well");

  // ---- 第一个口刚接上、VP2 在待机、窗口 6 开着记录但未出图 ----
  Halt = RkgDispCalcPort0VpHalt(RkgDispCalcVpStandby(0x8001000fu, 0x8001000fu), 1u, 0u);
  Check(Halt == RKG_DISP_P0VP_STANDBY,
        "board standby 0x8001000f on both sides with phy0 in reset: standby decides first");
  Check(RkgDispCalcPort0CloseWait(Halt != RKG_DISP_P0VP_RUN, 1u) == RKG_DISP_P0CLOSE_NOWAIT,
        "standby, window 6 enabled in the record but not scanned: write the close, do not wait");
  Check(RkgDispCalcPort0VpHalt(1u, 0u, 0u) == RKG_DISP_P0VP_STANDBY &&
            RkgDispCalcPort0VpHalt(1u, 1u, 1u) == RKG_DISP_P0VP_STANDBY,
        "standby with any phy0 record: standby");

  // ---- VP2 在出帧：照常关并等 ----
  Halt = RkgDispCalcPort0VpHalt(RkgDispCalcVpStandby(0x0000000fu, 0x0000000fu), 0u, 0u);
  Check(Halt == RKG_DISP_P0VP_RUN && RkgDispCalcPort0CloseWait(Halt != RKG_DISP_P0VP_RUN, 1u) == RKG_DISP_P0CLOSE_WAIT,
        "firmware lit, phy0 never written by the driver (touched 0, released 0): scanning out, close and wait");
  Halt = RkgDispCalcPort0VpHalt(RkgDispCalcVpStandby(0x0001000fu, 0x0001000fu), 1u, 1u);
  Check(Halt == RKG_DISP_P0VP_RUN && RkgDispCalcPort0CloseWait(Halt != RKG_DISP_P0VP_RUN, 1u) == RKG_DISP_P0CLOSE_WAIT,
        "driver lit (touched 1, resets released 1, dsp_ctrl 0x0001000f): scanning out, close and wait");
  Check(RkgDispCalcPort0VpHalt(0u, 0u, 1u) == RKG_DISP_P0VP_RUN,
        "resets released without a touched record: scanning out");

  // ---- 日志用的说明 ----
  Check(strcmp(RkgDispCalcPort0VpHaltName(RKG_DISP_P0VP_RUN), "vp2 is scanning out") == 0 &&
            strcmp(RkgDispCalcPort0VpHaltName(RKG_DISP_P0VP_STANDBY), "vp2 is in standby") == 0 &&
            strstr(RkgDispCalcPort0VpHaltName(RKG_DISP_P0VP_NO_CLOCK), "no pixel clock") != NULL &&
            strcmp(RkgDispCalcPort0VpHaltName(99u), "unknown") == 0,
        "halt names: three known values and unknown");
}

// =====================================================================================================================
// DSP-MON-HPD port0 edid while off：第一个口关着时读 EDID 的计划（接上的处置与上电之后的补读共用一份判据）
// =====================================================================================================================
// 第一个口模拟拔掉再接上时端口时钟关着，直接经 DDC 读被拒（开发板实测：接上那一刻
// "edid read: port 0 offset 0x00 blocks 0x4 refused: cmu_status 0x0000026a has clock off bits 0x2a
// (0 = on, needed: linkqp)"， PortPowerOff 1 之后 vp2 待机、phy0 三个复位在复位里，接上时 Tgt[0].Connected 翻 1）。
// 真实输入是那一拍的四个状态：vp2 不亮（PortPowerOff 1 之后 vp2 standby）、第一个口没有一次性准备位（恒 0）、
// phy0 复位着、快照有效 → PHY_LOCK；上电成功后的 DIRECT 与两格 REFUSE 是同一判据的其余格。
void
TestPort0EdidReadPlan (void)
{
  Section("DSP-MON-HPD port0 edid while off");

  // ---- 计划 RkgDispCalcPort0EdidReadPlan ----
  Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 1u, 0u, NULL) == RKG_DISP_P0EDID_PHY_LOCK,
        "board re-plug while off (vp2 lit 0, prepared 0, phy0 resets released 0, snapshot valid 1): phy lock, "
        "lock phy0 to get the link clock before any ddc access");
  Check(RkgDispCalcPort0EdidReadPlan(1u, 0u, 1u, 1u, 0u, NULL) == RKG_DISP_P0EDID_DIRECT,
        "port lit (vp2 lit 1, resets released 1): direct read, the controller clocks are on");
  Check(RkgDispCalcPort0EdidReadPlan(0u, 1u, 0u, 1u, 0u, NULL) == RKG_DISP_P0EDID_REFUSE &&
            RkgDispCalcPort0EdidReadPlan(0u, 0u, 1u, 1u, 0u, NULL) == RKG_DISP_P0EDID_REFUSE,
        "neither lit nor off (prep done, or phy0 out of reset without vp2): refuse, a relock would interrupt "
        "the half-done sequence");
  Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 0u, 0u, NULL) == RKG_DISP_P0EDID_REFUSE,
        "off but the snapshot is invalid: refuse, the write back could not relock phy0 afterwards");
  Check(RkgDispCalcPort0EdidReadPlan(1u, 1u, 1u, 0u, 0u, NULL) == RKG_DISP_P0EDID_DIRECT,
        "lit decides first (prepared 1, snapshot invalid on top): still direct");
  Check(RkgDispCalcPort0EdidReadPlan(0u, 1u, 1u, 0u, 0u, NULL) == RKG_DISP_P0EDID_REFUSE,
        "all three refusal inputs at once: refuse");

  // ---- 固件点亮着的一档：判定在"本层点亮"之后、"口关着"之前 ----
  // 开机后、换模式之前，第一个口由固件点亮：VP 与 PHY 复位的本层记录都是 0、快照有效，只看四项会落进 PHY_LOCK，
  // 锁相的收尾把 PHY0 复位置位、固件的输出断开。固件点亮一项为 1 时直接读，原因是"固件点亮"。
  {
    uint32_t Why = 0xFFFFFFFFu;

    Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 1u, 1u, &Why) == RKG_DISP_P0EDID_DIRECT &&
              Why == RKG_DISP_P0EDID_WHY_FW_LIT,
          "board state after boot before any mode switch (vp2 lit 0, prepared 0, phy0 resets released 0, snapshot "
          "valid 1, lit by the firmware 1): direct, reason lit by the firmware, phy0 untouched");
    Why = 0xFFFFFFFFu;
    Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 1u, 0u, &Why) == RKG_DISP_P0EDID_PHY_LOCK &&
              Why == RKG_DISP_P0EDID_WHY_OFF,
          "powered off before the re-plug (lit by the firmware 0): phy lock, reason port off (unchanged)");
    Why = 0xFFFFFFFFu;
    Check(RkgDispCalcPort0EdidReadPlan(1u, 0u, 0u, 1u, 0u, &Why) == RKG_DISP_P0EDID_DIRECT &&
              Why == RKG_DISP_P0EDID_WHY_VP_LIT,
          "vp2 lit by the driver: direct, reason vp2 lit (unchanged)");
    Why = 0xFFFFFFFFu;
    Check(RkgDispCalcPort0EdidReadPlan(1u, 0u, 1u, 1u, 1u, &Why) == RKG_DISP_P0EDID_DIRECT &&
              Why == RKG_DISP_P0EDID_WHY_VP_LIT,
          "vp2 lit by the driver decides before lit by the firmware: reason vp2 lit");
    Why = 0xFFFFFFFFu;
    Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 1u, 1u, 0u, &Why) == RKG_DISP_P0EDID_REFUSE &&
              Why == RKG_DISP_P0EDID_WHY_MIDWAY,
          "neither lit nor off: refuse, reason neither lit nor off");
    Why = 0xFFFFFFFFu;
    Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 0u, 0u, &Why) == RKG_DISP_P0EDID_REFUSE &&
              Why == RKG_DISP_P0EDID_WHY_NO_SNAP,
          "snapshot invalid: refuse, reason snapshot invalid");
    Check(strcmp(RkgDispCalcPort0EdidWhyName(RKG_DISP_P0EDID_WHY_FW_LIT), "lit by the firmware, link clock on") == 0 &&
              strcmp(RkgDispCalcPort0EdidWhyName(99u), "unknown") == 0,
          "reason names: lit by the firmware has its own text, an unknown reason is \"unknown\"");
  }

  // ---- 固件点亮的取法：本驱动的记录（RkgDispCalcPort0FwRecord）加一次只读的 CMU_STATUS（RkgDispCalcPort0FwLit）----
  // 开发板实测：开机快照时钟 148 500 kHz（1080p60），固件点亮的第一个口 CMU_STATUS 0x00000255（三路全开）；
  // 关停之后接上那一拍 0x0000026a（LINKQP 关）；锁相、VP2 待机时 0x0000024a（只有 LINKQP 开）。
  Check(RkgDispCalcPort0FwRecord(1u, 148500u, 0u, 0u) == 1u,
        "board records after boot (snapshot valid 1, snapshot clock 148500 khz, phy0 touched 0, power off 0): "
        "records say lit by the firmware");
  Check(RkgDispCalcPort0FwRecord(1u, 148500u, 1u, 1u) == 0u,
        "powered off by the monitor (phy0 touched 1 by the phy step, power off 1): not lit by the firmware, the "
        "phy lock path stays");
  Check(RkgDispCalcPort0FwRecord(1u, 148500u, 0u, 1u) == 0u,
        "power off 1 alone (phy0 touched cleared): still not lit by the firmware");
  Check(RkgDispCalcPort0FwRecord(1u, 148500u, 1u, 0u) == 0u,
        "phy0 written by a mode switch or the edid phy lock (touched 1): not lit by the firmware");
  Check(RkgDispCalcPort0FwRecord(1u, 0u, 0u, 0u) == 0u,
        "snapshot clock 0 (no pll table entry matched): not lit by the firmware");
  Check(RkgDispCalcPort0FwRecord(0u, 148500u, 0u, 0u) == 0u,
        "snapshot invalid: not lit by the firmware");
  Check(RkgDispCalcPort0FwRecord(1u, 25175u, 0u, 0u) == 1u,
        "640x480 boot with the snapshot clock set to 25175 khz by the connect check: records say lit by the firmware");
  Check(RkgDispCalcPort0FwLit(1u, 1u, 0x00000255u) == 1u,
        "board firmware-lit port 0 (records 1, cmu_status 0x00000255 read): lit by the firmware");
  Check(RkgDispCalcPort0FwLit(1u, 1u, 0x0000024au) == 1u,
        "records 1, cmu_status 0x0000024a (only linkqp on, board value): the ddc can read, lit by the firmware");
  Check(RkgDispCalcPort0FwLit(1u, 1u, 0x0000026au) == 0u,
        "records 1 but cmu_status 0x0000026a (linkqp off, board value): not lit, the old judgment decides");
  Check(RkgDispCalcPort0FwLit(1u, 0u, 0x00000255u) == 0u,
        "cmu_status not read: not lit");
  Check(RkgDispCalcPort0FwLit(0u, 1u, 0x00000255u) == 0u,
        "records 0 (powered off, phy0 touched): not lit even with the clocks on");
  // 整条链：开机后不换模式、模拟接上的那一拍 → DIRECT；关停之后接上的那一拍 → PHY_LOCK。
  Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 1u,
                                     RkgDispCalcPort0FwLit(RkgDispCalcPort0FwRecord(1u, 148500u, 0u, 0u), 1u,
                                                           0x00000255u), NULL) == RKG_DISP_P0EDID_DIRECT,
        "board chain, firmware lit (148500 khz, touched 0, power off 0, cmu_status 0x00000255): direct");
  Check(RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 1u,
                                     RkgDispCalcPort0FwLit(RkgDispCalcPort0FwRecord(1u, 148500u, 1u, 1u), 0u, 0u),
                                     NULL) == RKG_DISP_P0EDID_PHY_LOCK,
        "board chain, powered off (touched 1, power off 1, cmu_status not read): phy lock (unchanged)");

  // ---- 锁相前不读、锁相后可读的判据（两个开发板实测的 CMU_STATUS 值；D46 的口关着时插回一组也核过）----
  Check(RkgDispCalcHdmiQpLinkClockOn(0x0000026au) == 0u,
        "board refused read, phy0 still in reset (cmu_status 0x0000026a, linkqp off bit set): the link clock "
        "judge is 0, no ddc access");
  Check(RkgDispCalcHdmiQpLinkClockOn(0x0000024au) == 1u,
        "board ok read after the phy lock (cmu_status 0x0000024a, linkqp on): the link clock judge is 1, "
        "the edid can be read with no vp2 timing");
}

// =====================================================================================================================
// port0 edid no sink：第一个口读 EDID 之前先看热插拔，为低时不读
// =====================================================================================================================
// 开发板实测：只接第二个口、第一个口空着时重启 GPU 设备，停机补读走 PHY_LOCK 去读，DDC 入口报
// "edid read: port 0 offset 0x00 blocks 0x4 failed: hpd is low, the sink is not connected"（E 行），读回
// status 0xc000009d。同一轮热插拔线程起线程时 SOC_STATUS1 = 0x1d200240、0xE03 查询时 0x1d200270（bit16 都是 0）；
// 第一个口接着显示器时 0x1d3fe270（bit16 = 1）。
void
TestPort0EdidPlanHpd (void)
{
  uint32_t Why;
  uint32_t VpLit;
  uint32_t Prepared;
  uint32_t Released;
  uint32_t SnapValid;
  uint32_t FwLit;
  uint32_t Mismatch = 0u;
  uint32_t Plan;

  Section("port0 edid no sink");

  // ---- 热插拔为低：不读，按没有 EDID 处置 ----
  // 开发板停机那一拍：FirstPortModeset 1、快照有效、EDID 缓存空 → 补读；VP2 待机、PHY0 在复位中 → PHY_LOCK。
  Check(RkgDispCalcRestoreStopReadEdid(1u, 1u, 0u) == 1u,
        "board stop with port 0 empty (FirstPortModeset 1, snapshot valid 1, edid valid 0): the stop re-read runs");
  Why = 0xFFFFFFFFu;
  Plan = RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 1u, 0u, &Why);
  Check(Plan == RKG_DISP_P0EDID_PHY_LOCK && Why == RKG_DISP_P0EDID_WHY_OFF,
        "board stop: plan before the hpd check is phy lock (port off)");
  Check(RkgDispCalcHpdLevel(0x1D200240u, RKG_DISP_PORT0) == 0u &&
            RkgDispCalcHpdLevel(0x1D200270u, RKG_DISP_PORT0) == 0u,
        "board soc_status1 0x1d200240 and 0x1d200270 with port 0 empty: hpd bit16 is 0");
  Plan = RkgDispCalcPort0EdidPlanHpd(Plan, 1u, RkgDispCalcHpdLevel(0x1D200270u, RKG_DISP_PORT0), &Why);
  Check(Plan == RKG_DISP_P0EDID_NO_SINK && Why == RKG_DISP_P0EDID_WHY_HPD_LOW,
        "board stop, hpd low (soc_status1 0x1d200270): phy lock becomes no sink, the edid is not read and phy0 "
        "is not written");
  Why = RKG_DISP_P0EDID_WHY_FW_LIT;
  Check(RkgDispCalcPort0EdidPlanHpd(RKG_DISP_P0EDID_DIRECT, 1u, RkgDispCalcHpdLevel(0x1D200240u, RKG_DISP_PORT0),
                                    &Why) == RKG_DISP_P0EDID_NO_SINK &&
            Why == RKG_DISP_P0EDID_WHY_HPD_LOW,
        "direct with hpd low (soc_status1 0x1d200240): no sink, no ddc access");
  Check(RkgDispCalcPort0EdidPlanHpd(RKG_DISP_P0EDID_PHY_LOCK, 1u, 0u, NULL) == RKG_DISP_P0EDID_NO_SINK,
        "why pointer may be null");
  // 停机补读之后缓存仍空：写回判定拿到的输入与读失败时相同（EDID 缓存无效），再判一次补读仍回 1。
  Check(RkgDispCalcRestoreStopReadEdid(1u, 1u, 0u) == 1u,
        "after no sink the edid cache stays invalid, the same input as after a failed read");

  // ---- I 行只写第一次 ----
  Check(RkgDispCalcPort0NoSinkLog(1u) == 1u, "no sink #1 in this start: the I line is written");
  Check(RkgDispCalcPort0NoSinkLog(2u) == 0u && RkgDispCalcPort0NoSinkLog(3u) == 0u &&
            RkgDispCalcPort0NoSinkLog(0xFFFFFFFFu) == 0u,
        "no sink #2, #3 and a wrapped count: only counted, no line");
  Check(RkgDispCalcPort0NoSinkLog(0u) == 0u, "count 0 (never incremented): no line");

  // ---- 热插拔为高：计划与原因与不做这一判时逐项相同（读成功与读失败都走原计划的同一条路） ----
  for (VpLit = 0u; VpLit < 2u; VpLit++) {
    for (Prepared = 0u; Prepared < 2u; Prepared++) {
      for (Released = 0u; Released < 2u; Released++) {
        for (SnapValid = 0u; SnapValid < 2u; SnapValid++) {
          for (FwLit = 0u; FwLit < 2u; FwLit++) {
            uint32_t WhyBase = 0xFFFFFFFFu;
            uint32_t WhyHpd;
            uint32_t Base = RkgDispCalcPort0EdidReadPlan(VpLit, Prepared, Released, SnapValid, FwLit, &WhyBase);

            WhyHpd = WhyBase;
            if (RkgDispCalcPort0EdidPlanHpd(Base, 1u, RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0), &WhyHpd) !=
                    Base ||
                WhyHpd != WhyBase) {
              Mismatch++;
            }
            WhyHpd = WhyBase;
            // 读不到热插拔（SYS_GRF 映射失败）时同样沿用原计划：哪怕读数位是 0 也不改。
            if (RkgDispCalcPort0EdidPlanHpd(Base, 0u, 0u, &WhyHpd) != Base || WhyHpd != WhyBase) {
              Mismatch++;
            }
          }
        }
      }
    }
  }
  Check(Mismatch == 0u,
        "hpd high (board soc_status1 0x1d3fe270, bit16 1) or hpd not readable: all 32 plan inputs keep their plan "
        "and reason, the read and its failure handling are as before");
  Check(RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0) == 1u,
        "board soc_status1 0x1d3fe270 with a display on port 0: hpd bit16 is 1");

  // ---- 不读的计划不受热插拔影响 ----
  Why = RKG_DISP_P0EDID_WHY_MIDWAY;
  Check(RkgDispCalcPort0EdidPlanHpd(RKG_DISP_P0EDID_REFUSE, 1u, 0u, &Why) == RKG_DISP_P0EDID_REFUSE &&
            Why == RKG_DISP_P0EDID_WHY_MIDWAY,
        "refuse with hpd low: still refuse, reason unchanged (its refusal line keeps the four values)");
  Check(RkgDispCalcPort0EdidPlanHpd(99u, 1u, 0u, NULL) == 99u, "a value outside the plan table is returned as is");

  // ---- 日志用的名字 ----
  Check(strcmp(RkgDispCalcPort0EdidPlanName(RKG_DISP_P0EDID_DIRECT), "direct") == 0 &&
            strcmp(RkgDispCalcPort0EdidPlanName(RKG_DISP_P0EDID_PHY_LOCK), "phy lock") == 0 &&
            strcmp(RkgDispCalcPort0EdidPlanName(RKG_DISP_P0EDID_REFUSE), "refused") == 0 &&
            strcmp(RkgDispCalcPort0EdidPlanName(RKG_DISP_P0EDID_NO_SINK), "no sink") == 0 &&
            strcmp(RkgDispCalcPort0EdidPlanName(99u), "unknown") == 0,
        "plan names: the three earlier names are unchanged, no sink has its own name, unknown otherwise");
  Check(strcmp(RkgDispCalcPort0EdidWhyName(RKG_DISP_P0EDID_WHY_HPD_LOW), "hpd is low, no sink on port 0") == 0,
        "reason name for hpd low");
}

// =====================================================================================================================
// port 0 restart edid and clone vsync：第一个口上电失败重启后的关态读 EDID、模式表恢复与场同步/翻页完成上报
// =====================================================================================================================
// 开发板实测输入：
//   1. 上电失败关停后 cmu_status = 0x0000026a（关闭位 0x2a）、dsp_ctrl = 0x8001000f（VP2 待机）、pll_en = 0、
//      phy0 12 项 0x7d/0x7d/0x11/0x33/0x4f/0x08/0x14/0x4e/0x02/0x13/0x18/0x10、esmart2 mst = 0xe5d10000；
//      锁相后 cmu_status = 0x0000024a（LINKQP 打开），读完置回 PHY0 复位。
//   2. 第一个口 Pixio 实测 384 字节 EDID 指纹 0x88f1d775，重建目标 0 模式表含 3840x2160@60（594000 kHz，VIC 97）。
//   3. 复制模式源 0 -> 目标 1（亮）+ 目标 0（VP2 待机，present id 180、上次完成 179）：场同步取自端口 1，目标 0 归入代报集。
//   4. 源 0 下没有任何端口在扫描（Needed = 0，Ready = 0x0）：发布即锁存并经合成 DPC 判为可报，翻页不悬空。
void
TestPort0RestartEdidAndCloneVsync (void)
{
  static const uint32_t kBoardPhy0Off[RKG_DISP_SNAP_PHY_COUNT] = {
    0x0000007Du, 0x0000007Du, 0x00000011u, 0x00000033u,
    0x0000004Fu, 0x00000008u, 0x00000014u, 0x0000004Eu,
    0x00000002u, 0x00000013u, 0x00000018u, 0x00000010u,
  };
  RKG_DISP_P0_SNAPCLK    SnapRes;
  RKG_DISP_PHY_ROPLL     Ropll1080;
  RKG_DISP_PHY_WRITE     CmnPlan[RKG_DISP_PHY_PLAN_MAX];
  RKG_DISP_PHY_WRITE     DisPlan[32];
  RKG_DISP_EDID_LIMITS   Lim;
  RKG_DISP_EDID_INFO     PixioInfo;
  RKG_DISP_EDID_MODE     Parsed[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE     Table[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE     Fw4k;
  RKG_DISP_FLIP_BRANCH_IN BrIn;
  RKG_DISP_FLIP_BRANCH   BrOut;
  uint32_t               PllOk[RKG_DISP_EDID_MAX_MODES];
  uint32_t               Step5At = 0u;
  uint32_t               CmnN;
  uint32_t               DisN;
  uint32_t               Why = 0xFFFFFFFFu;
  uint32_t               LiveWhy = 0xFFFFFFFFu;
  uint32_t               Live;
  uint32_t               Rate;
  uint32_t               Khz;
  uint32_t               ParsedCount = 0u;
  uint32_t               TableCount;
  uint32_t               Has4k = 0u;
  uint32_t               WbChanged = 0u;
  uint32_t               WbWrite = 0u;
  uint32_t               WbScramble = 0u;
  uint32_t               WbScdc = 0u;
  const char            *WbWhy = NULL;
  const char            *WbDisp = NULL;
  uint64_t               OutPa = 0u;
  uint32_t               i;

  Section("port 0 restart edid and clone vsync");

  // ---- 1. 开发板实测关态（cmu_status = 0x0000026a，关闭位 0x2a）下第一个口读 EDID 的时钟开关与按原态关回 ----
  Khz = RkgDispCalcPort0SnapClockKhz(1u, 0x0898002Cu, 0x00C00840u, 0x04650005u, 0x00290461u, 0x8001000Fu, 0u);
  Rate = RkgDispHdptxRopllRateFromRegs(kBoardPhy0Off, (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u);
  Live = RkgDispCalcPort0PhyLive(1u, 0u, 0u, kBoardPhy0Off[RKG_DISP_PHY_RB_PCG], Rate, &LiveWhy);
  memset(&SnapRes, 0, sizeof(SnapRes));
  (void)RkgDispCalcPort0SnapClock(1u, Khz, 0u, RkgDispCalcPort0ClockAlt(Khz), 0u, Rate, 0u, Live, 1u, 0u, &SnapRes);
  Check(Khz == 148500u && Rate == 298858u && Live == RKG_DISP_P0LIVE_NO &&
            SnapRes.Verdict == RKG_DISP_P0SPHY_DARK && SnapRes.SnapKhz == 0u && SnapRes.RelockKhz == 148500u,
        "board restart takeover snapshot (dsp_ctrl 0x8001000f, pll_en 0, phy0 readback 298858 khz): DARK, SnapKhz 0, RelockKhz 148500");

  // 描述符查询与模式表补读不再裸调 DDC，经 RkgDispPort0EdidReadPlan 必得 PHY_LOCK（绝不落回 DIRECT 被 0x26a 拒绝）。
  Check((0x0000026Au & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) == 0x2Au &&
            RkgDispCalcHdmiQpLinkClockOn(0x0000026Au) == 0u &&
            RkgDispCalcPort0FwRecord(1u, SnapRes.SnapKhz, 0u, 0u) == 0u &&
            RkgDispCalcPort0FwLit(0u, 1u, 0x0000026Au) == 0u &&
            RkgDispCalcPort0EdidReadPlan(0u, 0u, 0u, 1u, 0u, &Why) == RKG_DISP_P0EDID_PHY_LOCK &&
            Why == RKG_DISP_P0EDID_WHY_OFF,
        "board cmu_status 0x0000026a (off bits 0x2a, SnapValid 1, SnapKhz 0): plan is PHY_LOCK (WHY_OFF), never DIRECT/REFUSE");

  // 锁相写入计划与关回计划：1080p60 8 位（1485000 kHz）锁相打开 LINKQP（实测 0x0000024a），读完 15 项关断计划置回 PHY0 三个复位。
  memset(&Ropll1080, 0, sizeof(Ropll1080));
  Check(RkgDispHdptxRopllFromBitRate(1485000u, &Ropll1080) == 1u, "1080p60 8-bit ropll table entry found (1485000 khz)");
  CmnN = RkgDispHdptxPhyCmnPlan(&RkgDispPortHw[RKG_DISP_PORT0], &Ropll1080, 8u, CmnPlan, RKG_DISP_PHY_PLAN_MAX, &Step5At);
  DisN = RkgDispHdptxDisablePlan(&RkgDispPortHw[RKG_DISP_PORT0], DisPlan, 32u);
  Check(CmnN == 135u && Step5At > 0u && Step5At + 4u == CmnN &&
            RkgDispCalcHdmiQpLinkClockOn(0x0000024Au) == 1u &&
            DisN == 15u &&
            DisPlan[11].Space == RKG_DISP_PHY_SP_CRU && DisPlan[11].Off == 0xA0Cu && DisPlan[11].Mask == 0x2000u && DisPlan[11].Val == 0x2000u &&
            DisPlan[12].Space == RKG_DISP_PHY_SP_CRU && DisPlan[12].Off == 0xA0Cu && DisPlan[12].Mask == 0x1000u && DisPlan[12].Val == 0x1000u &&
            DisPlan[13].Space == RKG_DISP_PHY_SP_CRU && DisPlan[13].Off == 0xA0Cu && DisPlan[13].Mask == 0x0800u && DisPlan[13].Val == 0x0800u &&
            DisPlan[14].Space == RKG_DISP_PHY_SP_GRF && DisPlan[14].Off == 0x000u && DisPlan[14].Val == 0u,
        "port 0 PHY_LOCK: 135-step cmn plan opens linkqp (0x0000024a), then 15-step disable plan re-asserts 0x2000/0x1000/0x0800 resets and turns pll/bias/bgr off");

  // 停机写回一侧（restore (stop)）：上电失败已清缓存（EdidValid = 0）时先补读 EDID，补读到 0x88f1d775 后恢复整组 594000 kHz 快照。
  Check(RkgDispCalcRestoreStopReadEdid(1u, 1u, 0u) == 1u &&
            RkgDispCalcRestoreStopReadEdid(1u, 1u, 1u) == 0u &&
            RkgDispCalcRestoreStopReadEdid(0u, 1u, 0u) == 0u &&
            RkgDispCalcRestoreStopReadEdid(1u, 0u, 0u) == 0u,
        "restore (stop) pre-reads port 0 EDID iff FirstPortModeset=1, SnapValid=1 and EdidValid=0");

  // ---- 2. 重启 GPU 设备、读到 384 字节实测 EDID（0x88f1d775）后目标 0 模式表非空且含 3840x2160 ----
  memset(&Lim, 0, sizeof(Lim));
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  Check((uint32_t)sizeof(kEdidPixio) == 384u &&
            RkgDispCalcEdidFingerprint(kEdidPixio, (uint32_t)sizeof(kEdidPixio)) == 0x88F1D775u,
        "board Pixio EDID is 384 bytes with exact fingerprint 0x88f1d775");
  Check(RkgDispEdidParseEx(kEdidPixio, (uint32_t)sizeof(kEdidPixio), &Lim, &PixioInfo, Parsed, RKG_DISP_EDID_MAX_MODES,
                           &ParsedCount) == RKG_DISP_EDID_OK &&
            ParsedCount == 12u && PixioInfo.LinkMaxKhz == 600000u && PixioInfo.HfScdcPresent == 1u,
        "board 384-byte Pixio EDID parses cleanly with link max 600000 khz, SCDC present and 12 modes");
  Check(RkgDispCalcPort0WriteBack(594000u, 0x88F1D775u, 0x88F1D775u, PixioInfo.LinkMaxKhz, PixioInfo.HfScdcPresent,
                                  &WbChanged, &WbWrite, &WbScramble, &WbScdc, &WbWhy, &WbDisp) == 0u &&
            WbChanged == 0u && WbWrite == 1u && WbScramble == 1u && WbScdc == 1u,
        "after stop pre-reads 0x88f1d775, 594000 khz snapshot write-back restores full timing with scrambling on (0 E lines)");
  for (i = 0u; i < ParsedCount; i++) {
    RKG_DISP_PHY_ROPLL Cfg;

    PllOk[i] = RkgDispHdptxRopllFromPixelClock(Parsed[i].ClockKhz, &Cfg);
  }
  // 情形 A：停机已写回 4K60 快照后重启；情形 B：接管为 DARK（SnapKhz = 0）后补读 EDID 建表。两种情形表均非空且首项含 3840x2160。
  memset(&Fw4k, 0, sizeof(Fw4k));
  Check(RkgDispEdidModeFromVic(97u, &Fw4k) == 1u, "VIC 97 (3840x2160@60) mode present");
  TableCount = RkgDispCalcPort0Table(Parsed, PllOk, ParsedCount, &Fw4k, Table, RKG_DISP_EDID_MAX_MODES);
  Check(TableCount == 12u && Table[0].HDisplay == 3840u && Table[0].VDisplay == 2160u && Table[0].ClockKhz == 594000u,
        "restart with restored 4K60 snapshot: target 0 mode table has 12 modes, 3840x2160@60 first");
  TableCount = RkgDispCalcPort0Table(Parsed, PllOk, ParsedCount, NULL, Table, RKG_DISP_EDID_MAX_MODES);
  for (i = 0u; i < TableCount; i++) {
    if (Table[i].HDisplay == 3840u && Table[i].VDisplay == 2160u && Table[i].ClockKhz == 594000u) {
      Has4k = 1u;
    }
  }
  Check(TableCount == 12u && Has4k == 1u && Table[0].HDisplay == 3840u && Table[0].VDisplay == 2160u,
        "restart from DARK takeover (no firmware mode): target 0 mode table still has 12 modes including 3840x2160@60");

  // ---- 3. 复制模式源 0 -> 目标 1（亮）+ 目标 0（VP2 待机）：统一 ReadyMask、场同步取自端口 1、翻页正常确认并代报目标 0 ----
  // 实测接管：FwScanPa = 0xe5d10000 可用，Port0LeftOff 即使为 0，只要 VP2 在待机（0x8001000f）或无像素时钟（DARK），bit0 必为 0。
  Check(RkgDispCalcPort0TakeoverStandby(0x8001000Fu, RKG_DISP_P0SPHY_DARK, RKG_DISP_P0TAKE_PROBE_NONE) == 1u &&
            RkgDispCalcPort0TakeoverStandby(0x8001000Fu, RKG_DISP_P0SPHY_EXACT, RKG_DISP_P0TAKE_PROBE_NONE) == 1u &&
            RkgDispCalcPort0TakeoverStandby(0x8001000Fu, RKG_DISP_P0SPHY_UNREAD, RKG_DISP_P0TAKE_PROBE_NONE) == 1u &&
            RkgDispCalcPort0TakeoverStandby(0x0001000Fu, RKG_DISP_P0SPHY_DARK, RKG_DISP_P0TAKE_PROBE_NONE) == 1u &&
            RkgDispCalcPort0TakeoverStandby(0x0001000Fu, RKG_DISP_P0SPHY_NOCLOCK, RKG_DISP_P0TAKE_PROBE_NONE) == 1u &&
            RkgDispCalcPort0TakeoverStandby(0x0001000Fu, RKG_DISP_P0SPHY_UNREAD, RKG_DISP_P0TAKE_PROBE_NOFRAME) == 1u &&
            RkgDispCalcPort0TakeoverStandby(0x0001000Fu, RKG_DISP_P0SPHY_UNREAD, RKG_DISP_P0TAKE_PROBE_FRAME) == 0u &&
            RkgDispCalcPort0TakeoverStandby(0x0001000Fu, RKG_DISP_P0SPHY_EXACT, RKG_DISP_P0TAKE_PROBE_NONE) == 0u &&
            RkgDispCalcPort0TakeoverStandby(0x0001000Fu, RKG_DISP_P0SPHY_RATE, RKG_DISP_P0TAKE_PROBE_NONE) == 0u &&
            RkgDispCalcPort0TakeoverStandby(0x0001000Fu, RKG_DISP_P0SPHY_FOREIGN, RKG_DISP_P0TAKE_PROBE_NONE) == 0u,
        "RkgDispCalcPort0TakeoverStandby catches VP2 standby (0x8001000f), dark/noclock PHY0 and unread PHY0 without "
        "a cfg_done self clear");
  {
    uint32_t FwUsable = RkgDispCalcScanAddrUsable(0xE5D10000ull);
    uint32_t ReadyCloneOneStandby = RkgDispCalcReadyMask(FwUsable, 0u, 1u, 1u, 0u);
    uint32_t ReadyBothLit = RkgDispCalcReadyMask(FwUsable, 0u, 0u, 1u, 0u);
    uint32_t WriteMask = RkgDispCalcFlipWriteTargets(0x3u, ReadyCloneOneStandby);
    uint32_t OffSet = RkgDispCalcVsyncOffTargets(0u, 0x3u, 0u, ReadyCloneOneStandby);

    Check(FwUsable == 1u && ReadyCloneOneStandby == 0x2u && ReadyBothLit == 0x3u &&
              RkgDispCalcReadyMask(FwUsable, 1u, 0u, 1u, 0u) == 0x2u &&
              RkgDispCalcReadyMask(0u, 0u, 0u, 1u, 1u) == 0x6u,
          "unified RkgDispCalcReadyMask: VP2 standby clears bit0 (0x2) even when FwScanPa=0xe5d10000 and Port0LeftOff=0");
    // 实测卡死场景（present id 180，端口 0 锁存停在 179，端口 1 锁存到 180）：Needed = 0x2，端口 1 帧起点立即确认生效，
    // 目标 0 进入 OffSet = 0x1 由端口 1 的同一帧 DPC 代报完成。
    Check(WriteMask == 0x2u && OffSet == 0x1u &&
              RkgDispCalcFlipConfirmed(WriteMask, 180, 180, 179, 180) == 1u &&
              RkgDispCalcFlipConfirmed(WriteMask, 180, 180, 179, 179) == 0u &&
              RkgDispCalcOffTargetReportable(RKG_DISP_VSYNC_MPO2, 0xD6290000ull, 0u, 2, 2, &OutPa) == 1u &&
              OutPa == 0xD6290000ull,
          "clone source 0 -> target 1 (lit) + target 0 (vp2 standby): vsync/confirm uses port 1 only (180 confirmed), target 0 off-reported");
  }

  // ---- 4. 源 0 下没有任何端口在扫描（Ready = 0x0，Needed = 0）：翻页立即可锁存并可代报完成，绝不挂起 ----
  {
    uint32_t ReadyNone = RkgDispCalcReadyMask(1u, 1u, 1u, 0u, 0u);
    uint32_t Needed = RkgDispCalcFlipWriteTargets(0x1u, ReadyNone);
    uint32_t OffSingle = RkgDispCalcVsyncOffTargets(0u, 0x1u, 0u, ReadyNone);

    Check(ReadyNone == 0u && Needed == 0u && OffSingle == 0x1u,
          "source 0 -> target 0 with no scanning port: Ready=0x0, Needed=0x0, Off=0x1");
    // 待生效路径（如关平面 present id 307 或电源关停期间记账）：发布后 Needed=0 当场确认生效。
    Check(RkgDispCalcFlipConfirmed(Needed, 307, 307, 0, 0) == 1u &&
              RkgDispCalcFlipConfirmed(Needed, 307, 306, 0, 0) == 0u,
          "no scanning port (Needed=0): published write group (Commit >= Tag) confirms immediately without hardware FS_FIELD");
    // 拒绝分支（PortReady = 0，present id 180）：回 STATUS_SUCCESS 并记为已扫，合成 DPC 对 MPO2（含地址 0 / 跨提交号）与
    // 普通翻转（含可用地址与 ScanRefused = 1）均判为可上报。
    memset(&BrIn, 0, sizeof(BrIn));
    BrIn.PortReady = 0u;
    BrIn.SegmentIsScanout = 1u;
    BrIn.SegPresent = 1u;
    BrIn.Span = 1u;
    BrIn.ModeOk = 1u;
    BrIn.ConvertOk = 1u;
    BrIn.Check = RKG_DISP_FLIP_OK;
    BrIn.WriteOk = 1u;
    BrIn.Addr = 0x10B0000ull;
    BrIn.PresentId = 180u;
    BrIn.Targets = 0x1u;
    BrIn.ReadyMask = ReadyNone;
    Check(RkgDispCalcFlipBranch(&BrIn, &BrOut) == 1u &&
              BrOut.Status == RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS &&
              BrOut.Refuse.ScanPresentId == 180u &&
              RkgDispCalcOffTargetReportable(RKG_DISP_VSYNC_MPO2, 0u, 1u, 1, 2, &OutPa) == 1u &&
              RkgDispCalcOffTargetReportable(RKG_DISP_VSYNC_CRTC, 0xD6290000ull, 0u, 2, 2, &OutPa) == 1u &&
              RkgDispCalcOffTargetReportable(RKG_DISP_VSYNC_CRTC, 0u, 1u, 2, 2, &OutPa) == 1u &&
              RkgDispCalcOffTargetReportable(RKG_DISP_VSYNC_CRTC, 0u, 0u, 2, 2, &OutPa) == 0u &&
              RkgDispCalcOffTargetReportable(RKG_DISP_VSYNC_CRTC, 0xD6290000ull, 0u, 1, 2, &OutPa) == 0u &&
              RkgDispCalcOffTargetReportable(RKG_DISP_VSYNC_MPO2, 0xD6290000ull, 0u, 2, 2, NULL) == 0u,
          "no scanning port: MPO2 and refused/accepted CRTC flips are all reportable by synthetic off-report DPC");
  }

  // ---- 5. 时序提交含未点亮目标 0 的输出状态，且第二个口、目标 2 与既有断开上报期望一条不改 ----
  // 实测 [1] target 0 update 1 active 1，已连接但因无模式表停在待机 -> 判为未点亮，回填 0xD；
  // 息屏正常拔线（Connected = 0）、移除路径（Update = 3）、Active = 0、固件点亮运行（Standby = 0, LeftOff = 0）均保持 0xE。
  Check(RkgDispCalcSetTimingPort0Unlit(1u, 1u, 1u, 0u, 1u, 1u, 0u) == 1u &&
            RkgDispCalcSetTimingPort0Unlit(0u, 1u, 1u, 0u, 1u, 0u, 1u) == 1u &&
            RkgDispCalcSetTimingPathStatus(1u, 0u, 1u, 1u) == 0xDu &&
            RkgDispCalcSetTimingPort0Unlit(0u, 1u, 1u, 0u, 0u, 1u, 1u) == 0u &&
            RkgDispCalcSetTimingPort0Unlit(3u, 1u, 1u, 0u, 1u, 1u, 1u) == 0u &&
            RkgDispCalcSetTimingPort0Unlit(0u, 0u, 1u, 0u, 1u, 1u, 1u) == 0u &&
            RkgDispCalcSetTimingPort0Unlit(1u, 1u, 0u, 0u, 1u, 1u, 1u) == 0u &&
            RkgDispCalcSetTimingPort0Unlit(1u, 1u, 1u, 1u, 1u, 1u, 1u) == 0u &&
            RkgDispCalcSetTimingPort0Unlit(1u, 1u, 1u, 0u, 1u, 0u, 0u) == 0u &&
            RkgDispCalcDpTargetState(0x7u, 1u) == RKG_DISP_DP_USABLE &&
            RkgDispCalcDpTargetState(0x7u, 0u) == RKG_DISP_DP_DISCONNECTED,
        "SetTimings unlit active target 0 reports 0xD while unplug-while-off, removed path, firmware-lit, port 1 and target 2 stay unchanged");

  // ---- 6. 共享谓词 RkgDispCalcPort0NotScanning 与停机交还/换窗/光标解绑零超时（开发板实测：cluster2 mst 0xd6290000、固件帧缓冲 0xe5d10000） ----
  {
    RKG_DISP_WIN_WRITE  BackW[8];
    RKG_DISP_BASE_WRITE FwBase[3];
    const char         *DeskWhy = NULL;
    uint32_t            NoScanMst;
    uint32_t            LiveMst;
    uint32_t            Bad8 = 0u;
    uint32_t            p;
    uint32_t            l;
    uint32_t            s;

    for (p = 0u; p < 2u; p++) {
      for (l = 0u; l < 2u; l++) {
        for (s = 0u; s < 2u; s++) {
          uint32_t Want = (p != 0u || l != 0u || s != 0u) ? 1u : 0u;

          if (RkgDispCalcPort0NotScanning(p, l, s) != Want) {
            Bad8++;
          }
        }
      }
    }
    Check(Bad8 == 0u &&
              RkgDispCalcPort0NotScanning(0xFFFFFFFFu, 0u, 0u) == 1u &&
              RkgDispCalcPort0NotScanning(0u, 2u, 0u) == 1u &&
              RkgDispCalcPort0NotScanning(0u, 0u, 0x80000000u) == 1u,
          "RkgDispCalcPort0NotScanning: all 8 boolean combinations and non-zero flags match (0 iff port 0 is scanning)");

    // 开发板实测停机顺序：STEP_CURSOR（窗口 9 解绑）与 STEP_RESTORE 首句换回 ESMART2（cluster2 mst 0xd6290000，固件帧缓冲
    // 0xe5d10000，快照 esmart2 region0_ctrl 0x00000001 掩码 0x33f）均排在 RkgDispRestorePort0 之前；当 Port0NotScanning = 1
    // 时，反向换窗直接取 FwScanPa（0xe5d10000）填入 0x1c14 影子寄存器，绝不写入正在扫的桌面窗口 MST 0xd6290000；
    // 正在扫描时才取 0xd6290000。
    NoScanMst = RkgDispCalcPort0DeskBackMst(1u, 0xD6290000u, 0xE5D10000ull);
    LiveMst = RkgDispCalcPort0DeskBackMst(0u, 0xD6290000u, 0xE5D10000ull);
    Check(RkgDispCalcStopNext(RKG_DISP_STOP_STEP_RETRY, 1u, 1u, 1u) == RKG_DISP_STOP_STEP_CURSOR &&
              RkgDispCalcStopNext(RKG_DISP_STOP_STEP_GAMMA, 1u, 1u, 1u) == RKG_DISP_STOP_STEP_RESTORE &&
              RkgDispCalcStopNext(RKG_DISP_STOP_STEP_RESTORE, 1u, 1u, 1u) == RKG_DISP_STOP_STEP_HANDOVER &&
              RkgDispCalcPort0NotScanning(0u, 1u, 1u) == 1u &&
              NoScanMst == 0xE5D10000u &&
              LiveMst == 0xD6290000u &&
              RkgDispCalcPort0DeskBackMst(0u, 0u, 0xE5D10000ull) == 0xE5D10000u &&
              RkgDispCalcPort0DeskBackMst(1u, 0xD6290000u, 0ull) == 0u &&
              RkgDispCalcPort0DeskBackWrites(NoScanMst, 0x00000001u, 0x33Fu, BackW, 8u) == 4u &&
              BackW[0].Off == 0x1C14u && BackW[0].Val == 0xE5D10000u &&
              RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, RKG_DISP_LAYOUT_LINEAR,
                                              0xE5D10000ull, FwBase, 3u) == 2u &&
              FwBase[0].Off == 0x1C14u && FwBase[0].Val == 0xE5D10000u,
          "stop path while port 0 not scanning: cluster2->esmart2 writes FwScanPa 0xe5d10000 (never segment 2 0xd6290000) without waiting");

    // 停机交还（STEP_HANDOVER）：不出帧时同时检查活动读回 CurPa 与软件缓存 CachedPa，任一不等于 FwScanPa 即写入 FwScanPa。
    Check(RkgDispCalcStopHandoverNoScanWrite(0xE5D10000ull, 0xD6290000ull, 0xE5D10000ull) == 1u &&
              RkgDispCalcStopHandoverNoScanWrite(0xD6290000ull, 0xE5D10000ull, 0xE5D10000ull) == 1u &&
              RkgDispCalcStopHandoverNoScanWrite(0xD6290000ull, 0xD6290000ull, 0xE5D10000ull) == 1u &&
              RkgDispCalcStopHandoverNoScanWrite(0xE5D10000ull, 0xE5D10000ull, 0xE5D10000ull) == 0u,
          "stop handover while not scanning checks both active readback and software cache against FwScanPa 0xe5d10000");

    // 整组写回那一笔的扫描地址（RkgDispCalcRestoreMst），开发板实测的两个地址：固件帧缓冲 0xe5d10000、桌面在 CLUSTER2 时
    // 正在扫的 0xd6290000。保持当前模式那一档（项表一项不写）桌面记录是 CLUSTER2 时 ESMART2 关着、不是桌面窗口：不写，
    // 记 NOTDESK；记录是 ESMART2（停止设备先换回了）时照写。快照一档不看记录：项表把 ESMART2 开回来，地址同一笔写。
    Check(RkgDispCalcRestoreMst(1u, RKG_DISP_WIN_CLUSTER2, 0xD6290000ull, 0xE5D10000ull) == RKG_DISP_RESTORE_MST_NOTDESK &&
              RkgDispCalcRestoreMst(1u, RKG_DISP_WIN_CLUSTER2, 0xE5D10000ull, 0xE5D10000ull) ==
                  RKG_DISP_RESTORE_MST_NOTDESK &&
              RkgDispCalcRestoreMst(1u, RKG_DISP_WIN_ESMART2, 0xD6290000ull, 0xE5D10000ull) ==
                  RKG_DISP_RESTORE_MST_WRITTEN &&
              RkgDispCalcRestoreMst(1u, RKG_DISP_WIN_ESMART2, 0xE5D10000ull, 0xE5D10000ull) ==
                  RKG_DISP_RESTORE_MST_ALREADY,
          "write back that keeps the current mode: desktop record cluster2 (scanning 0xd6290000) -> esmart2's mst is not "
          "written (NOTDESK); record esmart2 -> FwScanPa 0xe5d10000 written, or already there");
    Check(RkgDispCalcRestoreMst(0u, RKG_DISP_WIN_CLUSTER2, 0xD6290000ull, 0xE5D10000ull) == RKG_DISP_RESTORE_MST_WRITTEN &&
              RkgDispCalcRestoreMst(0u, RKG_DISP_WIN_ESMART2, 0xE5D10000ull, 0xE5D10000ull) ==
                  RKG_DISP_RESTORE_MST_ALREADY &&
              RkgDispCalcRestoreMst(0u, RKG_DISP_WIN_CLUSTER2, 0xD6290000ull, 0ull) == RKG_DISP_RESTORE_MST_NOFW &&
              RkgDispCalcRestoreMst(1u, RKG_DISP_WIN_ESMART2, 0xD6290000ull, 0ull) == RKG_DISP_RESTORE_MST_NOFW,
          "snapshot write back: FwScanPa 0xe5d10000 goes with the esmart2 items whatever the record says; without a "
          "takeover (FwScanPa 0) nothing is written in either tier");

    // 正向桌面换窗（takeover）：即使 DspCtrl 未置 bit31（0x0001000f），只要 PHY0 无像素时钟（Port0VpStandby = 1），同样按待机跳过。
    Check(RkgDispCalcPort0DeskFwdPlan(1u, RkgDispCalcPort0NotScanning(0u, 0u, 1u), 1u, 1u, 3u,
                                      RKG_DISP_WIN_ESMART2, &DeskWhy) == RKG_DISP_DESK_R_STANDBY,
          "forward desktop switch at takeover skips with STANDBY when Port0VpStandby=1 even if DspCtrl bit31 is 0");
  }

  // ---- 7. 点亮中途失败或 PHY0 关断置回 Port0VpStandby = 1、写回保持档与恢复待机判定（开发板实测：dsp_ctrl 0x0001000f、CursorPa 0xe5250000） ----
  {
    RKG_DISP_TGT_GAMMA_PLAN GPlan;
    uint32_t                FwUsable = RkgDispCalcScanAddrUsable(0xE5D10000ull);
    uint32_t                NoClockFromStandby = RkgDispCalcPort0NotScanning(0u, 0u, 1u);
    uint32_t                NoClockFromLeftOff = RkgDispCalcPort0NotScanning(0u, 1u, 0u);
    uint32_t                ColorStateNoClk = RkgDispCalcColorPortState(0u, NoClockFromStandby);
    uint32_t                ColorStateLeftOff = RkgDispCalcColorPortState(0u, NoClockFromLeftOff);
    uint32_t                ColorStateLive = RkgDispCalcColorPortState(0u, RkgDispCalcPort0NotScanning(0u, 0u, 0u));
    uint32_t                PhyOff = RkgDispCalcPort0PhyLive(1u, 0u, 0u, kBoardPhy0Off[RKG_DISP_PHY_RB_PCG], 298858u, NULL);
    uint32_t                PhyDarkPcg = RkgDispCalcPort0PhyLive(1u, RKG_DISP_PHY_GRF_I_PLL_EN, 0u, 0x10u, 298858u, NULL);
    uint32_t                PhyNoGrf = RkgDispCalcPort0PhyLive(0u, RKG_DISP_PHY_GRF_I_PLL_EN, 0u, 0x31u, 148500u, NULL);
    uint32_t                PhyLit1080 = RkgDispCalcPort0PhyLive(1u, RKG_DISP_PHY_GRF_I_PLL_EN, 0u, 0x31u, 148500u, NULL);

    // 第 2 步清零 Port0VpStandby 后若第 4 步（DispTestCommitFail = 0x20）或第 6 步失败置回 1，即使 Port0LeftOff 尚为 0，
    // ReadyMask 仍排除 bit0（0x2），绝不误计为正在扫描。
    Check(RkgDispCalcReadyMask(FwUsable, 0u, 1u, 1u, 0u) == 0x2u &&
              RkgDispCalcReadyMask(FwUsable, 0u, 0u, 1u, 0u) == 0x3u,
          "mid-modeset failure (step 3..6 or phy0 disable) restores Port0VpStandby=1 so ReadyMask clears bit0 (0x2)");

    // 开发板实测接管缓冲 CursorPa = 0xe5250000：待机启动（Port0NotScanning = 1）与上电中 PortPowerOff[0] 尚为 1 时延后绑定；
    // 点亮完成且 Port0NotScanning = 0 时补绑一次（返回 1）；停止设备写回落入保持当前模式档（WB_KEPT）时禁止补绑（返回 0）。
    Check(RkgDispCalcPort0CursorLateBind(1u, 0xE5250000ull, 0u, 0u, RkgDispCalcPort0NotScanning(0u, 1u, 1u)) == 0u &&
              RkgDispCalcPort0CursorLateBind(1u, 0xE5250000ull, 0u, 0u, RkgDispCalcPort0NotScanning(1u, 0u, 0u)) == 0u &&
              RkgDispCalcPort0CursorLateBind(1u, 0xE5250000ull, 0u, 0u, RkgDispCalcPort0NotScanning(0u, 0u, 0u)) == 1u &&
              RkgDispCalcPort0CursorLateBind(1u, 0xE5250000ull, 1u, 0u, 0u) == 0u &&
              RkgDispCalcPort0CursorLateBind(1u, 0xE5250000ull, 0u, 1u, 0u) == 0u &&
              RkgDispCalcPort0CursorLateBind(0u, 0xE5250000ull, 0u, 0u, 0u) == 0u &&
              RkgDispCalcPort0CursorLateBind(1u, 0ull, 0u, 0u, 0u) == 0u &&
              RkgDispCalcWbKeptCursorLateBind(RKG_DISP_RESTORE_KIND_STOP) == 0u &&
              RkgDispCalcWbKeptCursorLateBind(RKG_DISP_RESTORE_KIND_COMMIT_FAIL) == 1u &&
              RkgDispCalcWbKeptCursorLateBind(RKG_DISP_RESTORE_KIND_RETRY) == 1u,
          "port 0 cursor late bind (CursorPa 0xe5250000): defers while off, binds once when lit, and never rebinds on stop WB_KEPT");

    // 休眠恢复与电源循环待机判定（RkgDispCalcResumePort0Standby）：DSP_CTRL 置 bit31（0x8001000f）或未置 bit31（0x0001000f）但
    // PHY0 未输出像素时钟（pll_en 0、0x218 clk_en 0 或 GRF 未读到）时均返回 1，仅在 VP2 与 PHY0 均正常出帧时返回 0。
    Check(RkgDispCalcResumePort0Standby(0x8001000Fu, PhyLit1080) == 1u &&
              RkgDispCalcResumePort0Standby(0x0001000Fu, PhyOff) == 1u &&
              RkgDispCalcResumePort0Standby(0x0001000Fu, PhyDarkPcg) == 1u &&
              RkgDispCalcResumePort0Standby(0x0001000Fu, PhyNoGrf) == 1u &&
              RkgDispCalcResumePort0Standby(0x0001000Fu, PhyLit1080) == 0u,
          "resume port 0 standby keeps Port0VpStandby=1 when dsp_ctrl=0x0001000f has no PHY0 pixel clock, clears to 0 when PHY0 is live");

    // 颜色端口状态：DSP_CTRL 未置待机位（0x0001000f）但 Port0VpStandby = 1 或 Port0LeftOff = 1 时按 NO_CLOCK 仅保存不装表。
    memset(&GPlan, 0, sizeof(GPlan));
    Check(RkgDispCalcColorPortState(1u, NoClockFromStandby) == RKG_DISP_COLOR_PORT_STANDBY &&
              ColorStateNoClk == RKG_DISP_COLOR_PORT_NO_CLOCK &&
              ColorStateLeftOff == RKG_DISP_COLOR_PORT_NO_CLOCK &&
              ColorStateLive == RKG_DISP_COLOR_PORT_LIVE &&
              RkgDispCalcTgtGammaPlan(0u, 1u, (ColorStateNoClk != RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u, 1u, 0u, 0u, 1u,
                                      &GPlan) == RKG_DISP_TGT_GAMMA_OK &&
              GPlan.Action == RKG_DISP_TGT_GAMMA_ACT_STORE,
          "color port state treats Port0VpStandby=1 and Port0LeftOff=1 as non-live (NO_CLOCK/STANDBY -> ACT_STORE)");
  }
}

// =====================================================================================================================
// port0 restore diff：写回的差异行（RkgDispCalcSnapGroup、RkgDispCalcSnapDiff*）
// =====================================================================================================================
// 驱动的走法（dispout_mode.c 的 RkgDispModeRestoreBody）：按写回顺序逐项 RkgDispCalcSnapMerge(现值, 快照值, 掩码)，
// 写入值等于现值的计"已同值"，不等的把"现值 ^ 写入值"连同这一项交 RkgDispCalcSnapDiffAdd；计数行之后写
// RkgDispCalcSnapDiffText 拼出的一行。这里用同一组纯函数把整张表（ColorTransform 1，87 项）走一遍。
// 开发板实测（停止设备、不改模式）：快照值取写回的值行——if 2、vp2 17、hdmi 11、esmart2 9、esmart3 6、cluster2 10、
//   cluster3 10、mixer4 4、mixer5 4；计数行"75 written, 62 already equal"，即 13 项与快照不同。值行不含 GRF 两项，
//   按快照值 0、现值同值走（设想值）。
// 写回之前的现值没有读数，以下按代码推出，取值是设想值：
//   * CLUSTER2 6 项：接管时桌面从 ESMART2 挪到 CLUSTER2，抄 ESMART2 的窗口（VIR 0xf00、ACT_INFO 与 DSP_INFO
//     0x086f0eff，开发板实测的 esmart2 快照值）；CTRL1 的缩放模式位与 SCL_FACTOR 设想为翻页放大时留下的值；
//     停止只关 CTRL0 的使能位，CLUSTER_CTRL 留着 bit1。
//   * 混合器 5 的四个 Alpha：CLUSTER2 作桌面经混合器 5 时写的四个值。
//   * 光标 ESMART3 的 CTRL0：解绑光标只写 WIN_EN、Alpha 与 CTRL1 的读通道号，CSC 位 0x4 留着。
//   * HDMI0 PKTSCHED_PKT_EN：点亮后按显示器配置的音频包位（ACR、AUDS、AMD、AUDI 共 0x8106），停止设备不关音频。
//   * 第 13 项从日志推不出，设想为层序 OVL_LAYER_SEL 的上两个槽对调（0x76540000 -> 0x67540000）。
// 另一组设想值：VP2 的 HTOTAL_HS_END 留着另一个模式的值（4400 -> 2200），这一项排在列项的最前面。
typedef struct {
  uint32_t If[RKG_DISP_SNAP_IF_COUNT];
  uint32_t Vp2[RKG_DISP_SNAP_VP2_COUNT + 1u];   // ColorTransform 1 时多 3D 表控制一项
  uint32_t Hdmi[RKG_DISP_SNAP_HDMI_COUNT];
  uint32_t Win[RKG_DISP_SNAP_WIN_COUNT];
  uint32_t Grf[RKG_DISP_SNAP_GRF_COUNT];
} RD_VALS;

// 一项在取值表里的格；PHY0 与表外的槽号回 NULL。
static uint32_t *
RdSlot (RD_VALS *V, const RKG_DISP_SNAP_ITEM *It)
{
  switch (It->Block) {
    case RKG_DISP_SNAP_BLK_IF:
      return (It->Slot < RKG_DISP_SNAP_IF_COUNT) ? &V->If[It->Slot] : NULL;
    case RKG_DISP_SNAP_BLK_VP2:
      return (It->Slot < RKG_DISP_SNAP_VP2_COUNT + 1u) ? &V->Vp2[It->Slot] : NULL;
    case RKG_DISP_SNAP_BLK_HDMI:
      return (It->Slot < RKG_DISP_SNAP_HDMI_COUNT) ? &V->Hdmi[It->Slot] : NULL;
    case RKG_DISP_SNAP_BLK_WIN:
      return (It->Slot < RKG_DISP_SNAP_WIN_COUNT) ? &V->Win[It->Slot] : NULL;
    case RKG_DISP_SNAP_BLK_GRF:
      return (It->Slot < RKG_DISP_SNAP_GRF_COUNT) ? &V->Grf[It->Slot] : NULL;
    default:
      return NULL;
  }
}

// 开发板实测的快照值（写回的值行），GRF 两项设想为 0。
static void
RdBoardSnap (RD_VALS *V)
{
  static const uint32_t kVp2[17] = {
    0x0000000Fu, 0x00000002u, 0x00000000u, 0x07B30058u, 0x09000900u, 0x048A048Au, 0x10001000u, 0x00000003u,
    0x11300058u, 0x01801080u, 0x08CA000Au, 0x005208C2u, 0x000008C2u, 0x76540000u, 0xA0000700u, 0x34000000u,
    0x00000210u,
  };
  static const uint32_t kHdmi[11] = {
    0x00000200u, 0x00000001u, 0x00000000u, 0x00000000u, 0x00002008u, 0x00000002u, 0x000D0200u, 0x08000265u,
    0x00000000u, 0x00000000u, 0x00000000u,
  };
  static const uint32_t kEsmart2[9] = {
    0x00000000u, 0x00000044u, 0x00000000u, 0x00000001u, 0x00000F00u, 0x086F0EFFu, 0x086F0EFFu, 0x00000000u, 0x00000004u,
  };
  uint32_t i;

  memset(V, 0, sizeof(*V));
  V->If[0] = 0x00060000u;                  // DSP_IF_CTRL
  V->If[1] = 0x00020008u;                  // DSP_IF_EN
  for (i = 0u; i < 17u; i++) {
    V->Vp2[i] = kVp2[i];
  }
  for (i = 0u; i < 11u; i++) {
    V->Hdmi[i] = kHdmi[i];
  }
  for (i = 0u; i < 9u; i++) {
    V->Win[i] = kEsmart2[i];
  }
  V->Win[15u + 2u] = 0x00000062u;          // CLUSTER2 CTRL2
  V->Win[15u + 9u] = 0x00002000u;          // CLUSTER2 CLUSTER_CTRL
  V->Win[25u + 2u] = 0x000000E6u;          // CLUSTER3 CTRL2
  V->Win[25u + 9u] = 0x00002000u;          // CLUSTER3 CLUSTER_CTRL
}

// 停止设备之前的现值：快照值加上按代码推出的 13 项（设想值，见本节开头）。
static void
RdBoardCur (RD_VALS *V)
{
  RdBoardSnap(V);
  V->Hdmi[4] = 0x0000A10Eu;                // PKT_EN：快照 0x2008 加音频包四位 0x8106
  V->Vp2[13] = 0x67540000u;                // OVL_LAYER_SEL 槽 6、7 对调（第 13 项，设想值）
  V->Win[9u + 5u] = 0x00000004u;           // ESMART3 CTRL0 的 CSC 位
  V->Win[15u + 1u] = 0x00005000u;          // CLUSTER2 CTRL1 的缩放模式位
  V->Win[15u + 3u] = 0x00000F00u;          // CLUSTER2 VIR
  V->Win[15u + 4u] = 0x086F0EFFu;          // CLUSTER2 ACT_INFO
  V->Win[15u + 5u] = 0x086F0EFFu;          // CLUSTER2 DSP_INFO
  V->Win[15u + 7u] = 0x08000800u;          // CLUSTER2 SCL_FACTOR
  V->Win[15u + 9u] = 0x00002002u;          // CLUSTER2 CLUSTER_CTRL 留着 bit1
  V->Win[39u] = 0x00FF01A0u;               // 混合器 5 的四个 Alpha
  V->Win[40u] = 0x00FF0060u;
  V->Win[41u] = 0x00000020u;
  V->Win[42u] = 0x00000074u;
}

// 整组写回的逐项部分：回写了几项，*Same 回其中已同值的项数，*Phy 回 PHY0 不逐项写的项数，*Lost 回取不到格的项数。
static uint32_t
RdRestore (RD_VALS *Saved, RD_VALS *Cur, RKG_DISP_SNAP_DIFF *Diff, uint32_t *Same, uint32_t *Phy, uint32_t *Lost)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           Writes = 0u;
  uint32_t           i;

  *Same = 0u;
  *Phy = 0u;
  *Lost = 0u;
  RkgDispCalcSnapDiffInit(Diff);
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t *S;
    uint32_t *C;
    uint32_t  New;

    if (RkgDispCalcSnapRestoreItem(i, &It) == 0u) {
      break;
    }
    if (RkgDispCalcSnapRestoreWrites(i) == 0u) {
      (*Phy)++;
      continue;
    }
    S = RdSlot(Saved, &It);
    C = RdSlot(Cur, &It);
    if (S == NULL || C == NULL) {
      (*Lost)++;
      continue;
    }
    New = RkgDispCalcSnapMerge(*C, *S, It.Mask);
    Writes++;
    if (New == *C) {
      (*Same)++;
    } else {
      RkgDispCalcSnapDiffAdd(Diff, &It, *C ^ New);
    }
    *C = New;
  }
  return Writes;
}

void
TestPort0RestoreDiff (void)
{
  static const char *const kNames[RKG_DISP_SNAP_GRP_COUNT] = {
    "grf", "if", "vp2", "hdmi0", "layer", "esmart2", "esmart3", "cluster2", "cluster3", "mixer4", "mixer5",
  };
  static const uint32_t kPerGroup[RKG_DISP_SNAP_GRP_COUNT] = { 2u, 2u, 14u, 11u, 3u, 9u, 6u, 10u, 10u, 4u, 4u };
  RKG_DISP_SNAP_ITEM    It;
  RKG_DISP_SNAP_DIFF    Diff;
  RD_VALS               Saved;
  RD_VALS               Cur;
  uint32_t              Count[RKG_DISP_SNAP_GRP_COUNT + 1u];
  uint32_t              Writes;
  uint32_t              Same;
  uint32_t              Phy;
  uint32_t              Lost;
  uint32_t              Len;
  uint32_t              i;
  char                  Line[RKG_DISP_SNAP_DIFF_TEXT_CAP];
  char                  Small[200];
  int                   Ok;

  Section("port0 restore diff");
  RkgDispCalcSnapCtmSet(1u);

  // ---- 1. 分组：87 项里 PHY0 12 项不分组，其余 75 项按块与槽号落进 11 组 ----
  memset(Count, 0, sizeof(Count));
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    if (RkgDispCalcSnapItem(i, &It) == 1u) {
      Count[RkgDispCalcSnapGroup(&It)]++;
    }
  }
  Ok = (Count[RKG_DISP_SNAP_GRP_NONE] == 12u);
  for (i = 0u; i < RKG_DISP_SNAP_GRP_COUNT; i++) {
    Ok = Ok && Count[i] == kPerGroup[i] && strcmp(RkgDispCalcSnapGroupName(i), kNames[i]) == 0;
  }
  Check(Ok, "87 items: phy0 %u ungrouped; grf %u, if %u, vp2 %u (12 timing + line flag + 3D LUT control), hdmi0 %u, "
        "layer %u, esmart2 %u, esmart3 %u, cluster2 %u, cluster3 %u, mixer4 %u, mixer5 %u",
        (unsigned)Count[RKG_DISP_SNAP_GRP_NONE], (unsigned)Count[0], (unsigned)Count[1], (unsigned)Count[2],
        (unsigned)Count[3], (unsigned)Count[4], (unsigned)Count[5], (unsigned)Count[6], (unsigned)Count[7],
        (unsigned)Count[8], (unsigned)Count[9], (unsigned)Count[10]);
  Check(RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_VP2, 13u, &It) == 1u &&
            RkgDispCalcSnapGroup(&It) == RKG_DISP_SNAP_GRP_LAYER &&
            RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_VP2, 12u, &It) == 1u &&
            RkgDispCalcSnapGroup(&It) == RKG_DISP_SNAP_GRP_VP &&
            RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_VP2, 16u, &It) == 1u &&
            RkgDispCalcSnapGroup(&It) == RKG_DISP_SNAP_GRP_VP,
        "vp2 slots 13..15 (layer sel, port sel, bg_dly) are the layer group; line flag and the 3D LUT control are vp2");
  It.Block = RKG_DISP_SNAP_BLK_WIN;
  It.Slot = RKG_DISP_SNAP_WIN_COUNT;
  Check(RkgDispCalcSnapGroup(&It) == RKG_DISP_SNAP_GRP_NONE && RkgDispCalcSnapGroup(NULL) == RKG_DISP_SNAP_GRP_NONE &&
            strcmp(RkgDispCalcSnapGroupName(RKG_DISP_SNAP_GRP_NONE), "unknown") == 0,
        "a window slot past the table, a NULL item and an unknown group map to none / unknown");

  // ---- 2. 开发板实测的停止设备：75 写、62 同值、13 项不同，全在 HDMI0 音频位、层序、光标、CLUSTER2 与混合器 5 ----
  RdBoardSnap(&Saved);
  RdBoardCur(&Cur);
  Writes = RdRestore(&Saved, &Cur, &Diff, &Same, &Phy, &Lost);
  Check(Writes == 75u && Same == 62u && Phy == 12u && Lost == 0u && Diff.Total == 13u,
        "board stop: %u written, %u already equal (board 75 / 62), %u phy0 items, %u lost, %u differ",
        (unsigned)Writes, (unsigned)Same, (unsigned)Phy, (unsigned)Lost, (unsigned)Diff.Total);
  Check(Diff.Group[RKG_DISP_SNAP_GRP_GRF] == 0u && Diff.Group[RKG_DISP_SNAP_GRP_IF] == 0u &&
            Diff.Group[RKG_DISP_SNAP_GRP_VP] == 0u && Diff.Group[RKG_DISP_SNAP_GRP_HDMI] == 1u &&
            Diff.Group[RKG_DISP_SNAP_GRP_LAYER] == 1u && Diff.Group[RKG_DISP_SNAP_GRP_ESMART2] == 0u &&
            Diff.Group[RKG_DISP_SNAP_GRP_CURSOR] == 1u && Diff.Group[RKG_DISP_SNAP_GRP_CLUSTER2] == 6u &&
            Diff.Group[RKG_DISP_SNAP_GRP_CLUSTER3] == 0u && Diff.Group[RKG_DISP_SNAP_GRP_MIXER4] == 0u &&
            Diff.Group[RKG_DISP_SNAP_GRP_MIXER5] == 4u,
        "board stop by group: grf/if/vp2 0, hdmi0 1, layer 1, esmart3 1, cluster2 6, mixer5 4");
  Len = RkgDispCalcSnapDiffText(&Diff, Writes, Line, (uint32_t)sizeof(Line));
  Check(strcmp(Line, "13 of 75 written item(s) differ from the snapshot: hdmi0 0xaa8^00008106, layer 0x604^11000000, "
                     "esmart3 0x1e00^00000004, cluster2 0x1500^00000002, cluster2 0x1430^08000800, "
                     "cluster2 0x1424^086f0eff, cluster2 0x1420^086f0eff, cluster2 0x1418^00000f00, "
                     "cluster2 0x1404^00005000, mixer5 0x6ac^00000074, mixer5 0x6a8^00000020, +2 more; by group grf 0, "
                     "if 0, vp2 0, hdmi0 1, layer 1, esmart2 0, esmart3 1, cluster2 6, cluster3 0, mixer4 0, "
                     "mixer5 4") == 0 && Len == (uint32_t)strlen(Line),
        "board stop line (%u chars): %s", (unsigned)Len, Line);
  // 行首 "disp.mode: port 0 restore (commit-fail): " 41 字节，整行在 GpuLog 494 字节的实参预算之内。
  Check(Len + 41u <= 494u && RKG_DISP_SNAP_DIFF_TEXT_CAP + 41u <= 494u + 1u,
        "the longest prefix plus the text cap stay in the 494-byte log budget (%u + 41)", (unsigned)Len);
  // 写回之后现值等于快照值：再走一遍全是同值，行写 none。
  Writes = RdRestore(&Saved, &Cur, &Diff, &Same, &Phy, &Lost);
  Len = RkgDispCalcSnapDiffText(&Diff, Writes, Line, (uint32_t)sizeof(Line));
  Check(Writes == 75u && Same == 75u && Diff.Total == 0u &&
            strcmp(Line, "0 of 75 written item(s) differ from the snapshot: none; by group grf 0, if 0, vp2 0, "
                         "hdmi0 0, layer 0, esmart2 0, esmart3 0, cluster2 0, cluster3 0, mixer4 0, mixer5 0") == 0,
        "a second write back finds every item equal: %s", Line);

  // ---- 3. 设想值：VP2 的 HTOTAL_HS_END 留着另一个模式的值，这一项列在最前，vp2 计 1 ----
  RdBoardSnap(&Saved);
  RdBoardCur(&Cur);
  Cur.Vp2[8] = 0x08980058u;
  Writes = RdRestore(&Saved, &Cur, &Diff, &Same, &Phy, &Lost);
  Len = RkgDispCalcSnapDiffText(&Diff, Writes, Line, (uint32_t)sizeof(Line));
  Check(Writes == 75u && Same == 61u && Diff.Total == 14u && Diff.Group[RKG_DISP_SNAP_GRP_VP] == 1u &&
            strcmp(Line, "14 of 75 written item(s) differ from the snapshot: vp2 0xe48^19a80000, "
                         "hdmi0 0xaa8^00008106, layer 0x604^11000000, esmart3 0x1e00^00000004, "
                         "cluster2 0x1500^00000002, cluster2 0x1430^08000800, cluster2 0x1424^086f0eff, "
                         "cluster2 0x1420^086f0eff, cluster2 0x1418^00000f00, cluster2 0x1404^00005000, "
                         "mixer5 0x6ac^00000074, +3 more; by group grf 0, if 0, vp2 1, hdmi0 1, layer 1, esmart2 0, "
                         "esmart3 1, cluster2 6, cluster3 0, mixer4 0, mixer5 4") == 0,
        "vp2 htotal differs: the vp2 item leads the list (%u chars): %s", (unsigned)Len, Line);

  // ---- 4. 截断：容量小时少列项、不少计，行尾的组计数总写全，结尾总有 NUL ----
  RdBoardSnap(&Saved);
  RdBoardCur(&Cur);
  (void)RdRestore(&Saved, &Cur, &Diff, &Same, &Phy, &Lost);
  Len = RkgDispCalcSnapDiffText(&Diff, 75u, Small, (uint32_t)sizeof(Small));
  Check(strcmp(Small, "13 of 75 written item(s) differ from the snapshot: hdmi0 0xaa8^00008106, +12 more; by group "
                      "grf 0, if 0, vp2 0, hdmi0 1, layer 1, esmart2 0, esmart3 1, cluster2 6, cluster3 0, mixer4 0, "
                      "mixer5 4") == 0 && Len == (uint32_t)strlen(Small),
        "a 200-byte buffer lists one item and +12 more: %s", Small);
  memset(Small, 'x', sizeof(Small));
  Len = RkgDispCalcSnapDiffText(&Diff, 75u, Small, 16u);
  Check(Len == 15u && Small[15] == '\0' && strncmp(Small, "13 of 75 writte", 15u) == 0 && Small[16] == 'x',
        "a 16-byte buffer is cut at 15 chars with a NUL and nothing written past it");
  Check(RkgDispCalcSnapDiffText(&Diff, 75u, NULL, 16u) == 0u && RkgDispCalcSnapDiffText(NULL, 75u, Small, 16u) == 0u &&
            RkgDispCalcSnapDiffText(&Diff, 75u, Small, 0u) == 0u,
        "NULL buffer, NULL diff and zero capacity write nothing");

  // ---- 5. 记满：后到的小组号项挤掉排在最后的项，列项总按组号排 ----
  RkgDispCalcSnapDiffInit(&Diff);
  for (i = 0u; i < RKG_DISP_SNAP_DIFF_KEEP + 4u; i++) {
    (void)RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 15u + (i % 10u), &It);
    RkgDispCalcSnapDiffAdd(&Diff, &It, 1u);
  }
  (void)RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_GRF, 1u, &It);
  RkgDispCalcSnapDiffAdd(&Diff, &It, 0x000000FFu);
  (void)RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_PHY, 0u, &It);
  RkgDispCalcSnapDiffAdd(&Diff, &It, 1u);
  Check(Diff.Total == RKG_DISP_SNAP_DIFF_KEEP + 5u && Diff.Kept == RKG_DISP_SNAP_DIFF_KEEP &&
            Diff.Group[RKG_DISP_SNAP_GRP_GRF] == 1u &&
            Diff.Group[RKG_DISP_SNAP_GRP_CLUSTER2] == RKG_DISP_SNAP_DIFF_KEEP + 4u &&
            Diff.Item[0].Group == RKG_DISP_SNAP_GRP_GRF && Diff.Item[0].Bits == 0x000000FFu &&
            Diff.Item[RKG_DISP_SNAP_DIFF_KEEP - 1u].Group == RKG_DISP_SNAP_GRP_CLUSTER2,
        "full list: a grf item arriving after %u cluster2 items goes first, phy0 is not counted (total %u, kept %u)",
        (unsigned)(RKG_DISP_SNAP_DIFF_KEEP + 4u), (unsigned)Diff.Total, (unsigned)Diff.Kept);
  Len = RkgDispCalcSnapDiffText(&Diff, 75u, Line, (uint32_t)sizeof(Line));
  Check(strncmp(Line, "21 of 75 written item(s) differ from the snapshot: grf 0x", 57u) == 0 &&
            strstr(Line, "more; by group grf 1, if 0, vp2 0, hdmi0 0, layer 0, esmart2 0, esmart3 0, cluster2 20, "
                         "cluster3 0, mixer4 0, mixer5 0") != NULL,
        "full list line leads with the grf item and keeps every group count: %s", Line);

  RkgDispCalcSnapCtmSet(0u);
}

// =====================================================================================================================
// DSP-SCAN-PORT0 handback fail：停机交回的失败注入（Parameters\HandbackFailAt）的判定函数
// =====================================================================================================================
// 交回的失败一支（'port 0 release FAILED'）在开发板上造不出来——它只在写回没读回确认时走到，而硬件读回总是确认，
// 所以那一支的日志与之后的显示状态一直没有上板记录（已知缺陷清单 C27）。注入让写回这一步按没读回确认处理
// （dispout_core.c 的 RkgDispStopHandover 走同一个失败分支），开关的判定拆成四个纯函数（原型与取值见
// driver/dispout_calc.h，读参数键与开机标记在 driver/device.c 的 GpuReadHandbackFailAt）：
//   RkgDispCalcHandbackFailPoint     参数键的值归一成注入点（1、2，其余按关）；
//   RkgDispCalcHandbackFailStale     本次开机第一次读到注入值的判定（上一次开机留下的值不能变成每次开机都失败）；
//   RkgDispCalcHandbackFailWriteback 写回这一步是否按失败处理；
//   RkgDispCalcHandbackFailRollback  报告的回滚结论是否确认（1 确认、2 没确认）。
// 开发板的用法与行序见 docs/display/scanout/port0-takeover/testing.md 的同名一节。
void
TestPort0HandbackFail (void)
{
  static const struct {
    uint32_t Boot, Mark, MarkOk, CacheDone, CacheBoot;   // 输入：本次开机、持久状态键里的标记、标记读出来没有、进程内缓存
    uint32_t Want;                                      // 1 = 参数键里的值按上一次开机留下的处理
  } kStale[] = {
    // 本次开机的第一次 StartDevice，还没有标记（读不出来是常态）与进程内缓存：残留值必须按 0 处理。
    { 12u, 0u, 0u, 0u, 0u, 1u },
    { 12u, 0u, 0u, 0u, 12u, 1u },                       // 缓存在别的开机记的：不算本次开机处理过
    // 标记（或进程内缓存）已经是本次开机：同一次开机内写值并重启 GPU 设备照常注入。
    { 12u, 12u, 1u, 0u, 0u, 0u },
    { 12u, 0u, 0u, 1u, 12u, 0u },                       // 标记写不进注册表时靠进程内缓存（/restart-device 之后仍有效）
    { 12u, 12u, 1u, 1u, 12u, 0u },
    // 标记是上一次开机的：驱动映像重载（/restart-device）之后，凭持久状态键仍然按残留处理。
    { 12u, 11u, 1u, 1u, 11u, 1u },
    { 12u, 11u, 1u, 0u, 0u, 1u },
    // 缓存是上一次开机的、标记却已是本次开机（这一次开机标记写成功过）：照常注入。
    { 12u, 12u, 1u, 1u, 11u, 0u },
  };
  static const struct {
    uint32_t Armed, WantWriteback, WantRollback;
  } kArm[] = {
    { RKG_DISP_HBFAIL_OFF, 0u, 0u },                    // 关：写回照常走 RkgDispPort0ScanToFw，读回确认
    { RKG_DISP_HBFAIL_WB_OK, 1u, 1u },                  // 1：写回判没确认，报告回滚确认
    { RKG_DISP_HBFAIL_WB_NORB, 1u, 0u },                // 2：写回判没确认，报告回滚也没确认（地址未知）
    { 3u, 0u, 0u },                                     // 归一之后走不到的值仍按关（防御：读参数键已归一）
    { 0xFFFFFFFFu, 0u, 0u },
  };
  uint32_t BadStale = 0u;
  uint32_t BadArm = 0u;
  uint32_t i;

  Section("DSP-SCAN-PORT0 handback fail");

  // ---- 1. 参数键的值归一成注入点：1、2 原样，0、3、0x100 与 0xFFFFFFFF 按关（调用方按 0 与非法分别记日志） ----
  Check(RkgDispCalcHandbackFailPoint(0u) == RKG_DISP_HBFAIL_OFF &&
            RkgDispCalcHandbackFailPoint(RKG_DISP_HBFAIL_WB_OK) == RKG_DISP_HBFAIL_WB_OK &&
            RkgDispCalcHandbackFailPoint(RKG_DISP_HBFAIL_WB_NORB) == RKG_DISP_HBFAIL_WB_NORB &&
            RkgDispCalcHandbackFailPoint(3u) == RKG_DISP_HBFAIL_OFF &&
            RkgDispCalcHandbackFailPoint(RKG_DISP_HBFAIL_POINTS + 1u) == RKG_DISP_HBFAIL_OFF &&
            RkgDispCalcHandbackFailPoint(0x100u) == RKG_DISP_HBFAIL_OFF &&
            RkgDispCalcHandbackFailPoint(0xFFFFFFFFu) == RKG_DISP_HBFAIL_OFF,
        "HandbackFailAt value: 1 and 2 are the two points, 0, 3, 0x101 and 0xffffffff mean off");

  // ---- 2. 开机标记：上一次开机留下的值只在本次开机的第一次 StartDevice 按 0 处理，同一次开机内照常注入 ----
  for (i = 0u; i < (uint32_t)(sizeof(kStale) / sizeof(kStale[0])); i++) {
    if (RkgDispCalcHandbackFailStale(kStale[i].Boot, kStale[i].Mark, kStale[i].MarkOk, kStale[i].CacheDone,
                                     kStale[i].CacheBoot) != kStale[i].Want) {
      BadStale++;
    }
  }
  Check(BadStale == 0u && (uint32_t)(sizeof(kStale) / sizeof(kStale[0])) == 8u,
        "HandbackFailAt boot marker: of the 8 boot/marker/cache combinations, a leftover value is ignored exactly when "
        "neither the persistent marker nor the in-memory cache says this boot was already handled");

  // ---- 3. 写回一步与回滚结论：1 报告确认、2 报告没确认；关时不注入（写回照常走 RkgDispPort0ScanToFw） ----
  for (i = 0u; i < (uint32_t)(sizeof(kArm) / sizeof(kArm[0])); i++) {
    uint32_t Wb = RkgDispCalcHandbackFailWriteback(kArm[i].Armed);
    uint32_t Rb = RkgDispCalcHandbackFailRollback(kArm[i].Armed);

    if (Wb != kArm[i].WantWriteback || Rb != kArm[i].WantRollback) {
      BadArm++;
    }
  }
  Check(BadArm == 0u &&
            RkgDispCalcHandbackFailWriteback(RKG_DISP_HBFAIL_WB_OK) == 1u &&
            RkgDispCalcHandbackFailWriteback(RKG_DISP_HBFAIL_WB_NORB) == 1u &&
            RkgDispCalcHandbackFailRollback(RKG_DISP_HBFAIL_WB_OK) == 1u &&
            RkgDispCalcHandbackFailRollback(RKG_DISP_HBFAIL_WB_NORB) == 0u,
        "armed point 1 fails the write back and reports rollback confirmed, point 2 reports rollback NOT confirmed, "
        "off and out-of-range values inject nothing");

  // ---- 4. 归一之后每个合法的注入点都进失败分支，且只报一种回滚结论（E 行的 rollback confirmed / NOT confirmed） ----
  {
    uint32_t Pt;
    uint32_t Bad = 0u;
    uint32_t Seen = 0u;

    for (Pt = 1u; Pt <= RKG_DISP_HBFAIL_POINTS; Pt++) {
      if (RkgDispCalcHandbackFailPoint(Pt) != Pt || RkgDispCalcHandbackFailWriteback(Pt) == 0u) {
        Bad++;
      }
      Seen += RkgDispCalcHandbackFailRollback(Pt);
    }
    Check(Bad == 0u && Seen == 1u,
          "every point 1..%u survives normalization, fails the write back, and exactly one of them reports the rollback "
          "as confirmed (the other is the NOT confirmed branch)", (unsigned)RKG_DISP_HBFAIL_POINTS);
  }
}
