// test_power.c：hosttest_disp 的用例之一，覆盖电源、恢复与复位——上下电步骤与事件、恢复接管与模拟、扫描状态、
//   停止与释放时保留、清理、第二个口待机、子设备电源动作、设定时序的电源、重试、端口 0 的断链、唤醒几何与上电失败、
//   CMU 恢复、TDR 关扫描、引擎复位、显示控制器电源。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// =====================================================================================================================
// DSP-MON-MPWR power steps：显示器关闭时按端口关停与恢复的步骤表、失败处置与重复调用
// =====================================================================================================================
// 驱动 RkgDispPortPower 的口径：按 RkgDispCalcPowerSteps 的表逐步做，某一步失败按 RkgDispCalcPowerFail 处置。这里照同一个
// 循环走一遍，FailMask 的第 n 位为 1 表示步骤码 n 这一步失败；Ran 记下真正执行的步骤。
static uint32_t
D45Walk (uint32_t Port, uint32_t On, uint32_t Flags, uint32_t FailMask, uint32_t *Ran, uint32_t Max, uint32_t *Stopped)
{
  uint32_t Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t N = RkgDispCalcPowerSteps(Port, On, Flags, Steps, RKG_DISP_PWR_STEP_MAX);
  uint32_t R = 0u;
  uint32_t I;

  *Stopped = 0u;
  for (I = 0u; I < N; I++) {
    if (R < Max) {
      Ran[R++] = Steps[I];
    }
    if ((FailMask & (1u << Steps[I])) == 0u) {
      continue;
    }
    switch (RkgDispCalcPowerFail(Port, Steps[I])) {
      case RKG_DISP_PWR_FAIL_NEXT:
        break;
      default:
        *Stopped = 1u;
        return R;
    }
  }
  return R;
}

static int
D45Same (const uint32_t *Got, uint32_t N, const uint32_t *Want, uint32_t WantN)
{
  uint32_t I;

  if (N != WantN) {
    return 0;
  }
  for (I = 0u; I < N; I++) {
    if (Got[I] != Want[I]) {
      return 0;
    }
  }
  return 1;
}

// 一次请求按驱动的口径：步骤表为空就一笔不写；否则除核对（只读）之外每一步都算写寄存器。关停做完置 *Off，恢复清 *Off。
static uint32_t
D45Request (uint32_t Port, uint32_t On, uint32_t Extra, uint32_t *Off)
{
  uint32_t Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t N = RkgDispCalcPowerSteps(Port, On, ((*Off != 0u) ? RKG_DISP_PWR_F_OFF : 0u) | Extra, Steps,
                                     RKG_DISP_PWR_STEP_MAX);
  uint32_t Writes = 0u;
  uint32_t I;

  for (I = 0u; I < N; I++) {
    Writes += (Steps[I] != RKG_DISP_PWR_STEP_CHECK) ? 1u : 0u;
  }
  if (N != 0u) {
    *Off = (On != 0u) ? 0u : 1u;
  }
  return Writes;
}

void
TestPowerSteps (void)
{
  // 端口 0 关停：置 avmute（BSP dw-hdmi-qp.c:3234-3238 关 PHY 之前），关链路（关扰码并清显示器 SCDC，在停 VP
  // 关掉控制器的 ipi 与 vidqp 时钟之前），关桌面窗口（参考停用 CRTC 先停用其上的平面，
  // linux-mainline-vop2/rockchip_drm_vop2.c:1022），再让 VP2 进待机并等回执，最后置 PHY0 复位（同换模式"先停止出图、
  // 再动像素时钟"的顺序）。
  static const uint32_t P0Off[] = { RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF,
                                    RKG_DISP_PWR_STEP_LAYER_OFF, RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF };
  static const uint32_t P0On[] = { RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_PROGRAM, RKG_DISP_PWR_STEP_SCAN };
  // 端口 1 关停的六步就是拔线时 RkgDispPort1Off 的硬件顺序，置 avmute 排第一（BSP 关 PHY 之前）（driver\dispout_mode.c 的 RkgDispModeOffLocked 按这张表走）。
  // 关链路排在置 avmute 之后、撤回 VP1（会关掉控制器的 ipi 与 vidqp 时钟）之前。
  static const uint32_t P1Off[] = { RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF, RKG_DISP_PWR_STEP_LAYER_OFF,
                                    RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF, RKG_DISP_PWR_STEP_TXON_OFF };
  static const uint32_t P1On[] = { RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_PROGRAM, RKG_DISP_PWR_STEP_LAYER_ON,
                                   RKG_DISP_PWR_STEP_SCAN };
  // 恢复路径没走关停（VP1 仍由本驱动点着）时：关停六步 + 恢复表。
  static const uint32_t P1OnLit[] = { RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF, RKG_DISP_PWR_STEP_LAYER_OFF, RKG_DISP_PWR_STEP_VP_OFF,
                                      RKG_DISP_PWR_STEP_PHY_OFF, RKG_DISP_PWR_STEP_TXON_OFF, RKG_DISP_PWR_STEP_CHECK,
                                      RKG_DISP_PWR_STEP_PROGRAM, RKG_DISP_PWR_STEP_LAYER_ON, RKG_DISP_PWR_STEP_SCAN };
  static const uint32_t OnlyCheck[] = { RKG_DISP_PWR_STEP_CHECK };
  static const uint32_t ProgFail[] = { RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_PROGRAM };
  static const char *const Names[13] = { "unknown", "check", "layer off", "vp off", "phy off", "tx_on off", "program", "unknown",
                                         "layer on", "unknown", "scan", "link off", "avmute on" };
  RKG_DISP_EDID_MODE Mode720;
  RKG_DISP_EDID_MODE Zero;
  uint32_t           Out[12];
  uint32_t           Ran[12];
  uint32_t           N;
  uint32_t           Stopped;
  uint32_t           Off;
  uint32_t           Flags;
  uint32_t           Port;
  uint32_t           On;
  uint32_t           Bad;
  uint32_t           I;
  uint32_t           W;
  uint32_t           H;
  uint32_t           P;
  uint64_t           FwWin;
  const char        *Why = NULL;

  Section("DSP-MON-MPWR power steps");

  // ---- 两个口各自的步骤与顺序 ----
  N = RkgDispCalcPowerSteps(0u, 0u, 0u, Out, 12u);
  Check(D45Same(Out, N, P0Off, 6u), "port 0 off: check -> avmute on (50 ms) -> link off -> layer off (desktop window closed) -> vp "
        "off (vp2 standby, wait for dsp_hold_valid) -> phy off (%u step(s))", N);
  // 置 avmute 之后到关 PHY 之间等 50 ms：BSP 停用 msleep(50)、换模式 mdelay(50)
  // [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:3234-3238、4103-4105]。两张关停表里它都在 PHY 关之前。
  Check(RKG_DISP_HDMIQP_AVMUTE_SET_MS == 50u && P0Off[1] == RKG_DISP_PWR_STEP_AVMUTE_ON &&
        P0Off[2] == RKG_DISP_PWR_STEP_LINK_OFF && P0Off[5] == RKG_DISP_PWR_STEP_PHY_OFF &&
        P1Off[0] == RKG_DISP_PWR_STEP_AVMUTE_ON && P1Off[4] == RKG_DISP_PWR_STEP_PHY_OFF,
        "avmute is set %u ms before the phy goes off on both ports (bsp disable and mode change order)",
        RKG_DISP_HDMIQP_AVMUTE_SET_MS);
  N = RkgDispCalcPowerSteps(0u, 1u, RKG_DISP_PWR_F_OFF, Out, 12u);
  Check(D45Same(Out, N, P0On, 3u), "port 0 on: unified check -> program -> scan, no snapshot restore (%u)", N);
  N = RkgDispCalcPowerSteps(0u, 1u, RKG_DISP_PWR_F_OFF | 0x4u, Out, 12u);
  Check(D45Same(Out, N, P0On, 3u), "port 0 on with reserved flag bit 0x4: same check -> program -> scan (%u)", N);
  N = RkgDispCalcPowerSteps(1u, 0u, 0u, Out, 12u);
  Check(D45Same(Out, N, P1Off, 6u), "port 1 off: avmute on -> link off -> layer off -> vp off -> phy off -> tx_on off, the unplug order, "
        "no check (%u)", N);
  N = RkgDispCalcPowerSteps(1u, 0u, 0x4u | RKG_DISP_PWR_F_LIT, Out, 12u);
  Check(D45Same(Out, N, P1Off, 6u), "port 1 off with the other flags set: the same six steps, the off table reads no flag (%u)",
        N);
  N = RkgDispCalcPowerSteps(1u, 0u, 0x4u, Out, 12u);
  Check(D45Same(Out, N, P1Off, 6u), "port 1 off ignores reserved flag bits: the same six steps (%u)", N);
  N = RkgDispCalcPowerSteps(1u, 0u, RKG_DISP_PWR_F_LIT, Out, 12u);
  Check(D45Same(Out, N, P1Off, 6u), "port 1 off ignores the still-lit flag: the same six steps (%u)", N);
  // 板上交回后再启动的原值：hdmi1_free 0x00060028 miss、HPD 1，其余项都 ok。
  // 这里只测启动门判与清位纯函数，不模拟内核 MMIO 的读、写、读回或复检编排。
  Check(RkgDispCalcPort1StartCleanup(0x00060028u, 1u, 0u) == 1u,
        "board start preflight gate (hdmi1_free 0x00060028 miss, hpd 1, no other miss): select the port 1 cleanup");
  Check(RkgDispCalcPort1StartClearHdmi1(0x00060028u) == 0x00060008u &&
        (RkgDispCalcPort1StartClearHdmi1(0x00060028u) & ~RKG_DISP_VOP2_DSP_IF_HDMI1_EN) ==
          (0x00060028u & ~RKG_DISP_VOP2_DSP_IF_HDMI1_EN),
        "board dsp_if_en 0x00060028 -> 0x00060008: the pure clear value clears hdmi1_en and preserves every other bit");
  Check(RkgDispCalcPort1StartClearHdmi1(0x00020008u) == 0x00020008u,
        "normal dsp_if_en 0x00020008: the pure clear value leaves the already-clear enable and all other bits unchanged");
  Check(RkgDispCalcPort1StartCleanup(0x00020008u, 1u, 0u) == 0u &&
        RkgDispCalcPort1StartCleanup(0x00060028u, 0u, 0u) == 0u &&
        RkgDispCalcPort1StartCleanup(0x00060028u, 1u, 1u) == 0u,
        "start preflight: hdmi1 free, hpd low, or another missing item skips the cleanup and writes nothing");
  N = RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF, Out, 12u);
  Check(D45Same(Out, N, P1On, 4u), "port 1 on: check -> program -> layer on -> scan (%u)", N);
  N = RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF | 0x4u | RKG_DISP_PWR_F_LIT, Out, 12u);
  Check(D45Same(Out, N, P1OnLit, 10u), "port 1 on with every flag set: the six off steps, then check -> program -> layer on -> "
        "scan (one table for every topology, clone included) (%u)", N);
  // 标志只影响自己那个口：端口 0 不看第二个口的仍点亮标志，端口 1 不看保留位。
  N = RkgDispCalcPowerSteps(0u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT, Out, 12u);
  Check(D45Same(Out, N, P0On, 3u), "port 0 on ignores the port 1 still-lit flag (%u)", N);
  N = RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF | 0x4u, Out, 12u);
  Check(D45Same(Out, N, P1On, 4u), "port 1 on ignores reserved flag bits (%u)", N);
  // 恢复路径没走关停、VP1 仍由本驱动点着（板上 4K60 的 dispresume，hdmi1_free 0x00060028 miss）——
  // 先走关停六步再核对，核对时 hdmi1 的使能位已经写回进入前值。
  N = RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT, Out, 12u);
  Check(D45Same(Out, N, P1OnLit, 10u), "port 1 on while vp1 is still lit by the driver (resume): avmute -> link off -> layer off -> "
        "vp off -> phy off -> tx_on off -> check -> program -> layer on -> scan (%u)", N);
  N = RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT, Out, 9u);
  Check(N == 0u, "port 1 on while vp1 is still lit needs ten slots: a buffer of nine gets 0 steps (%u)", N);
  N = RkgDispCalcPowerSteps(0u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT | 0x4u, Out, 12u);
  Check(D45Same(Out, N, P0On, 3u), "port 0 on ignores both port 1 still-lit and reserved flags (%u)", N);

  // ---- 方向不混：关停表里没有点亮类的步，恢复表里没有撤回类的步（端口 1 带 F_LIT 时撤回六步整段排在最前）；
  //      端口 0 关停只写 PHY 复位；端口 1 的关停表第一步是关链路 ----
  Bad = 0u;
  for (Port = 0u; Port < 2u; Port++) {
    for (Flags = 0u; Flags < 16u; Flags++) {
      for (On = 0u; On < 2u; On++) {
        uint32_t Lead = (Port == 1u && On != 0u && (Flags & RKG_DISP_PWR_F_LIT) != 0u) ? 6u : 0u;

        N = RkgDispCalcPowerSteps(Port, On, Flags, Out, 12u);
        Bad += (N > RKG_DISP_PWR_STEP_MAX) ? 1u : 0u;
        for (I = 0u; I < N; I++) {
          uint32_t Withdraw = (Out[I] == RKG_DISP_PWR_STEP_LINK_OFF || Out[I] == RKG_DISP_PWR_STEP_AVMUTE_ON ||
                               (Out[I] >= RKG_DISP_PWR_STEP_LAYER_OFF && Out[I] <= RKG_DISP_PWR_STEP_TXON_OFF)) ? 1u : 0u;

          if (On == 0u) {
            Bad += (Out[I] != RKG_DISP_PWR_STEP_CHECK && Withdraw == 0u) ? 1u : 0u;
            Bad += (Port == 0u && Out[I] != RKG_DISP_PWR_STEP_CHECK && Out[I] != RKG_DISP_PWR_STEP_AVMUTE_ON &&
                    Out[I] != RKG_DISP_PWR_STEP_LINK_OFF && Out[I] != RKG_DISP_PWR_STEP_LAYER_OFF &&
                    Out[I] != RKG_DISP_PWR_STEP_VP_OFF && Out[I] != RKG_DISP_PWR_STEP_PHY_OFF) ? 1u : 0u;
          } else if (I < Lead) {
            Bad += (Out[I] != P1Off[I]) ? 1u : 0u;
          } else {
            Bad += (Withdraw != 0u) ? 1u : 0u;
          }
        }
        if (N != 0u) {
          if (Port == 1u && On == 0u) {
            Bad += (Out[0] != RKG_DISP_PWR_STEP_AVMUTE_ON) ? 1u : 0u;
          } else {
            Bad += (Out[Lead] != RKG_DISP_PWR_STEP_CHECK) ? 1u : 0u;
          }
        }
      }
    }
  }
  Check(Bad == 0u, "64 port/flag/direction combinations: at most %u steps, off has no light-up step, on has no withdraw step "
        "except the six off steps in front when port 1 is still lit, port 0 off writes only avmute, link off, layer off, the vp2 standby and the phy resets, port 1 off "
        "starts with avmute on, every other table starts (after that prefix) with the read-only check (bad %u)",
        RKG_DISP_PWR_STEP_MAX, Bad);

  // ---- 重复调用：已关再关、已开再开一步都没有，Out 不动 ----
  Bad = 0u;
  for (Port = 0u; Port < 2u; Port++) {
    for (Flags = 0u; Flags < 16u; Flags++) {
      for (I = 0u; I < 12u; I++) {
        Out[I] = 0xA5A5A5A5u;
      }
      On = ((Flags & RKG_DISP_PWR_F_OFF) != 0u) ? 0u : 1u;      // 关着再关，开着再开
      N = RkgDispCalcPowerSteps(Port, On, Flags, Out, 12u);
      Bad += (N != 0u || Out[0] != 0xA5A5A5A5u) ? 1u : 0u;
    }
  }
  Check(Bad == 0u, "already off + off and already on + on: 0 steps and the output buffer untouched for both ports and all "
        "flags (bad %u)", Bad);
  // 照驱动的状态位走一串请求，数写寄存器的步：第二次关停与第二次恢复都是 0 笔。
  Off = 0u;
  W = D45Request(0u, 0u, 0u, &Off);
  H = D45Request(0u, 0u, 0u, &Off);
  P = D45Request(0u, 1u, 0u, &Off);
  I = D45Request(0u, 1u, 0u, &Off);
  Check(W == 5u && H == 0u && P == 2u && I == 0u && Off == 0u,
        "port 0 off, off, on, on: %u, %u, %u, %u writing step(s) (want 5, 0, 2, 0), ends on", W, H, P, I);
  Off = 0u;
  W = D45Request(1u, 0u, 0u, &Off);
  H = D45Request(1u, 0u, 0u, &Off);
  P = D45Request(1u, 1u, 0u, &Off);
  I = D45Request(1u, 1u, 0u, &Off);
  Check(W == 6u && H == 0u && P == 3u && I == 0u && Off == 0u,
        "port 1 off, off, on, on: %u, %u, %u, %u writing step(s) (want 6, 0, 3, 0), ends on", W, H, P, I);
  // 开着时先来恢复（系统开机后第一次报 D0）：一笔不写。
  Off = 0u;
  W = D45Request(0u, 1u, 0u, &Off) + D45Request(1u, 1u, 0u, &Off);
  Check(W == 0u && Off == 0u, "on while already on (first D0 after start): 0 writing steps on both ports (%u)", W);

  // ---- 参数不合格：回 0、Out 不动 ----
  for (I = 0u; I < 12u; I++) {
    Out[I] = 0x5A5A5A5Au;
  }
  N = RkgDispCalcPowerSteps(2u, 0u, 0u, Out, 12u) + RkgDispCalcPowerSteps(0xFFFFFFFFu, 1u, RKG_DISP_PWR_F_OFF, Out, 12u) +
      RkgDispCalcPowerSteps(1u, 0u, 0u, Out, 5u) + RkgDispCalcPowerSteps(0u, 0u, 0u, Out, 5u) +
      RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT, Out, 9u) +
      RkgDispCalcPowerSteps(0u, 0u, 0u, NULL, 12u);
  Check(N == 0u && Out[0] == 0x5A5A5A5Au, "port 2, port 0xffffffff, a buffer one step short (port 1 off needs 6, port 0 off "
        "needs 6, port 1 on while still lit needs 10) and a NULL buffer: 0 steps, buffer untouched (%u)", N);
  N = RkgDispCalcPowerSteps(1u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT, Out, RKG_DISP_PWR_STEP_MAX);
  Check(N == 10u && N == RKG_DISP_PWR_STEP_MAX, "the longest table (port 1 on while still lit: 6 off + 4 on steps) fits in "
        "RKG_DISP_PWR_STEP_MAX = %u exactly (%u)", RKG_DISP_PWR_STEP_MAX, N);

  // ---- 失败后的处置，照驱动的循环走 ----
  N = D45Walk(0u, 1u, RKG_DISP_PWR_F_OFF, 1u << RKG_DISP_PWR_STEP_PROGRAM, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, ProgFail, 2u) && Stopped == 1u, "port 0 on, lighting fails (after the 1080p60 retry): stopped "
        "before scan, no snapshot restore (%u step(s))", N);
  N = D45Walk(0u, 1u, RKG_DISP_PWR_F_OFF, 1u << RKG_DISP_PWR_STEP_SCAN, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, P0On, 3u) && Stopped == 0u, "port 0 on, scan step fails: completes without stopping (%u)", N);
  N = D45Walk(0u, 1u, RKG_DISP_PWR_F_OFF, 1u << RKG_DISP_PWR_STEP_CHECK, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, OnlyCheck, 1u) && Stopped == 1u, "port 0 on, check fails: stops before program (%u)", N);
  N = D45Walk(0u, 0u, 0u, 1u << RKG_DISP_PWR_STEP_CHECK, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, OnlyCheck, 1u) && Stopped == 1u, "port 0 off, the check fails (FirstPortModeset 0, no snapshot or "
        "snapshot clock 0): stops before phy off, nothing written (%u)", N);
  N = D45Walk(0u, 0u, 0u, 1u << RKG_DISP_PWR_STEP_PHY_OFF, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, P0Off, 6u) && Stopped == 1u, "port 0 off, the phy reset write fails: stopped, the port stays on (%u)",
        N);
  N = D45Walk(1u, 1u, RKG_DISP_PWR_F_OFF, 1u << RKG_DISP_PWR_STEP_CHECK, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, OnlyCheck, 1u) && Stopped == 1u, "port 1 on, the preflight fails: stopped, nothing lit (%u)", N);
  N = D45Walk(1u, 1u, RKG_DISP_PWR_F_OFF, 1u << RKG_DISP_PWR_STEP_PROGRAM, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, ProgFail, 2u) && Stopped == 1u, "port 1 on, lighting fails (after the 1080p60 retry): stopped "
        "before layer on and scan (%u)", N);
  N = D45Walk(1u, 1u, RKG_DISP_PWR_F_OFF, 1u << RKG_DISP_PWR_STEP_LAYER_ON, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, P1On, 4u) && Stopped == 0u, "port 1 on, layer on fails: the scan step still runs (%u)", N);
  N = D45Walk(1u, 1u, RKG_DISP_PWR_F_OFF | RKG_DISP_PWR_F_LIT, 1u << RKG_DISP_PWR_STEP_PHY_OFF, Ran, 12u, &Stopped);
  Check(D45Same(Ran, N, P1Off, 5u) && Stopped == 1u,
        "port 1 on while vp1 is still lit, the phy reset fails in the off prefix: stopped after five steps (%u)", N);
  Check(RkgDispCalcPowerFail(2u, RKG_DISP_PWR_STEP_SCAN) == RKG_DISP_PWR_FAIL_STOP &&
        RkgDispCalcPowerFail(0u, 0u) == RKG_DISP_PWR_FAIL_STOP && RkgDispCalcPowerFail(1u, 99u) == RKG_DISP_PWR_FAIL_STOP &&
        RkgDispCalcPowerFail(0u, RKG_DISP_PWR_STEP_CHECK) == RKG_DISP_PWR_FAIL_STOP &&
        RkgDispCalcPowerFail(0u, RKG_DISP_PWR_STEP_PROGRAM) == RKG_DISP_PWR_FAIL_STOP &&
        RkgDispCalcPowerFail(0u, RKG_DISP_PWR_STEP_SCAN) == RKG_DISP_PWR_FAIL_NEXT &&
        RkgDispCalcPowerFail(1u, RKG_DISP_PWR_STEP_SCAN) == RKG_DISP_PWR_FAIL_NEXT,
        "port 2, step 0 and step 99 stop; port 0 check and program stop; port 0 and port 1 scan go on");

  // ---- 步骤名：日志直接打印 ----
  Bad = 0u;
  for (I = 0u; I < 13u; I++) {
    Bad += (strcmp(RkgDispCalcPowerStepName(I), Names[I]) != 0) ? 1u : 0u;
  }
  Bad += (strcmp(RkgDispCalcPowerStepName(13u), "unknown") != 0) ? 1u : 0u;
  Bad += (strcmp(RkgDispCalcPowerStepName(0xFFFFFFFFu), "unknown") != 0) ? 1u : 0u;
  Check(Bad == 0u, "step names: 0, 7, 9, 13 and 0xffffffff are \"unknown\", 1..6 and 8, 10..12 are check / layer off / vp off / "
        "phy off / tx_on off / program / layer on / scan / link off / avmute on (bad %u)", Bad);

  // ---- 端口 0 恢复时的图层几何 ----
  FwWin = RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x780u);   // 板上固件窗口（ESMART2 的 ACT_INFO 与 VIR）
  memset(&Mode720, 0, sizeof(Mode720));
  Mode720.ClockKhz = 74250u;
  Mode720.HDisplay = 1280u;
  Mode720.VDisplay = 720u;
  memset(&Zero, 0, sizeof(Zero));
  Check(RkgDispCalcPowerPort0Layer(FwWin, &Mode720, 5120u, &W, &H, &P) == 1u && W == 1920u && H == 1080u && P == 7680u,
        "Port0Win known (board firmware window 0x0437077f / 0x780): the window wins over the applied mode, %ux%u pitch %u", W, H,
        P);
  Check(RkgDispCalcPowerPort0Layer(0u, &Mode720, 0u, &W, &H, &P) == 1u && W == 1280u && H == 720u && P == 5120u,
        "Port0Win unknown, applied 720p, no recorded pitch: 1280x720 pitch 5120 (width x 4), got %ux%u pitch %u", W, H, P);
  Check(RkgDispCalcPowerPort0Layer(0u, &Mode720, 6144u, &W, &H, &P) == 1u && P == 6144u,
        "Port0Win unknown, recorded pitch 6144: pitch 6144 (got %u)", P);
  Check(RkgDispCalcPowerPort0Layer(0u, &Zero, 0u, &W, &H, &P) == 0u && W == 0u && H == 0u && P == 0u &&
        RkgDispCalcPowerPort0Layer(0u, &Mode720, 4000u, &W, &H, &P) == 0u && W == 0u &&
        RkgDispCalcPowerPort0Layer(0u, NULL, 0u, &W, &H, &P) == 0u &&
        RkgDispCalcPowerPort0Layer(FwWin, &Mode720, 0u, NULL, &H, &P) == 0u,
        "no window: applied mode all zero, a pitch shorter than a row (4000 < 5120), no mode, or a NULL output -> 0, outputs 0");
  // 恢复后端口 0 扫哪块：照驱动的扫描一步，按当前窗口判源的缓冲够不够长（同翻页）。
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, (uint64_t)7680u * 1080u, 7680u, &Why) == RKG_DISP_P0SCAN_BUF,
        "after the mode switch steps at 1080p, the source's 1080p buffer is scanned");
  Check(RkgDispCalcPort0ScanPick(1920u, 1080u, 7680u, (uint64_t)5120u * 720u, 5120u, &Why) == RKG_DISP_P0SCAN_FW,
        "after a snapshot write back (firmware 1080p window) with a 720p source buffer: the firmware framebuffer is scanned");

  // ---- 关停结束时的 PortPowerOff：停止出图做成之后，后面一步失败也记成关着 ----
  Check(RkgDispCalcPowerOffAfter(0u, 1u) == 1u && RkgDispCalcPowerOffAfter(0u, 0u) == 1u &&
        RkgDispCalcPowerOffAfter(1u, 1u) == 1u && RkgDispCalcPowerOffAfter(1u, 0u) == 0u,
        "PortPowerOff after a stop: no failure -> 1; a later step failed but the output stop was done -> 1; "
        "the output stop itself not done -> 0");
  Check(RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, 0u, Out, 12u) == 0u &&
        RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, RKG_DISP_PWR_F_OFF, Out, 12u) != 0u &&
        RkgDispCalcPowerSteps(RKG_DISP_PORT1, 1u, 0u, Out, 12u) == 0u &&
        RkgDispCalcPowerSteps(RKG_DISP_PORT1, 1u, RKG_DISP_PWR_F_OFF, Out, 12u) != 0u,
        "the wake-up table follows PortPowerOff on both ports: recorded on -> 0 steps, recorded off -> a non-empty table");
}

// =====================================================================================================================
// DSP-MON-MPWR power events：显示器关闭期间各事件怎么做、第一个口的开关门槛与两个口各自唤醒
// =====================================================================================================================
// 驱动在每个电源事件上先问 RkgDispCalcPowerEvent，再按返回值执行（翻页与 Commit 只记、光标跳过、
// 10 秒定时器取消、停止设备照常）。所以这里逐格核对的就是驱动在关闭期间的行为。
void
TestPowerEvents (void)
{
  // 每一格四种关闭状态：两个口都开着、只有第一个口关、只有第二个口关、都关。
  static const struct {
    uint32_t    Event;
    uint32_t    Port;
    const char *Name;
    const char *PortName;           // 失败信息用：口号原样写出来，停止设备是"any port"
    uint32_t    Want[4];            // (0,0)、(1,0)、(0,1)、(1,1)
  } Cell[] = {
    { RKG_DISP_PWR_EV_FLIP,    0u,   "flip",       "port 0",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_RECORD,
                                                               RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_RECORD } },
    { RKG_DISP_PWR_EV_FLIP,    1u,   "flip",       "port 1",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_NORMAL,
                                                               RKG_DISP_PWR_ACT_RECORD, RKG_DISP_PWR_ACT_RECORD } },
    { RKG_DISP_PWR_EV_HPD_OUT, 1u,   "hpd out",    "port 1",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_NORMAL,
                                                               RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_NORMAL } },
    { RKG_DISP_PWR_EV_COMMIT,  0u,   "commit",     "port 0",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_RECORD,
                                                               RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_RECORD } },
    { RKG_DISP_PWR_EV_COMMIT,  1u,   "commit",     "port 1",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_NORMAL,
                                                               RKG_DISP_PWR_ACT_RECORD, RKG_DISP_PWR_ACT_RECORD } },
    { RKG_DISP_PWR_EV_RETRY,   0u,   "retry timer","port 0",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_CANCEL,
                                                               RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_CANCEL } },
    { RKG_DISP_PWR_EV_STOP,    RKG_DISP_PWR_EV_ANY_PORT, "stop device", "any port", { RKG_DISP_PWR_ACT_NORMAL,
                                                               RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_NORMAL,
                                                               RKG_DISP_PWR_ACT_NORMAL } },
    { RKG_DISP_PWR_EV_CURSOR,  0u,   "cursor",     "port 0",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_SKIP,
                                                               RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_SKIP } },
    { RKG_DISP_PWR_EV_CURSOR,  1u,   "cursor",     "port 1",  { RKG_DISP_PWR_ACT_NORMAL, RKG_DISP_PWR_ACT_NORMAL,
                                                               RKG_DISP_PWR_ACT_SKIP, RKG_DISP_PWR_ACT_SKIP } },
  };
  static const uint32_t State[4][2] = { { 0u, 0u }, { 1u, 0u }, { 0u, 1u }, { 1u, 1u } };
  static const char *const StateName[4] = { "both on", "port 0 off", "port 1 off", "both off" };
  static const char *const EventName[8] = { "unknown", "flip", "unknown", "hpd out", "commit", "retry timer", "stop device",
                                            "cursor" };
  static const char *const ActionName[6] = { "normal", "recorded only", "skipped", "cancelled", "unknown", "unknown" };
  static const char *const Gate[4] = {
    "Port0PowerOff is 0: the first port keeps its output",
    "FirstPortModeset is 0: Port0PowerOff is ignored, the first port keeps the firmware timing",
    "Port0PowerOff is 0: the first port keeps its output",
    "port 0 stops with the display" };
  static const uint32_t GateWant[4] = { 0u, 0u, 0u, 1u };
  static const uint32_t GateIn[4][2] = { { 0u, 0u }, { 1u, 0u }, { 0u, 1u }, { 1u, 1u } };
  uint32_t    Bad;
  uint32_t    Get;
  uint32_t    I;
  uint32_t    S;

  Section("DSP-MON-MPWR power events");

  // ---- 事件表逐格：9 行 × 4 种关闭状态，每格一条 ----
  for (I = 0u; I < (uint32_t)(sizeof(Cell) / sizeof(Cell[0])); I++) {
    for (S = 0u; S < 4u; S++) {
      Get = RkgDispCalcPowerEvent(Cell[I].Event, Cell[I].Port, State[S][0], State[S][1]);
      Check(Get == Cell[I].Want[S], "event %s on %s while %s: %s, want %s", Cell[I].Name, Cell[I].PortName,
            StateName[S], RkgDispCalcPowerActionName(Get), RkgDispCalcPowerActionName(Cell[I].Want[S]));
    }
  }
  // 表中逐格写出来（与驱动同一批常量），板上比对日志时按这张表看。
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, 0u, 1u, 0u) == RKG_DISP_PWR_ACT_RECORD &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, 1u, 0u, 1u) == RKG_DISP_PWR_ACT_RECORD &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, 1u, 1u, 0u) == RKG_DISP_PWR_ACT_NORMAL,
        "flip: only the port that is off records its address, the other port is written as usual");
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_HPD_OUT, 1u, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL,
        "hpd out while both ports are off: the unplug is done as usual (report the disconnect, release the buffers)");
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_RETRY, 1u, 1u, 0u) == RKG_DISP_PWR_ACT_CANCEL &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_RETRY, 1u, 0u, 1u) == RKG_DISP_PWR_ACT_NORMAL,
        "retry timer: cancelled when port 0 is off (it would write the snapshot back), untouched otherwise");
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, 1u, 0u, 1u) == RKG_DISP_PWR_ACT_SKIP &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, 1u, 1u, 0u) == RKG_DISP_PWR_ACT_NORMAL &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, 2u, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL,
        "cursor: each port's cursor window is skipped while that port is off, the other port's is written as usual");
  // 口关着时读 EDID 只要链路时钟：PHY1 锁相、VP1 没出时序时板上 cmu_status 是 0x0000024a（ipi 与 vidqp 关、linkqp
  // 开），这一档读到了 384 字节；PHY1 在复位中、口关着时是 0x0000026a（三路都关），不读；出图时 0x00000255。
  // 三路全开的判定（控制器配置用）对 0x24a 仍回 0：这一档只放行 I2CM，不放行控制器的其它偏移。
  Check(RkgDispCalcHdmiQpLinkClockOn(0x0000024au) == 1u && RkgDispCalcHdmiQpLinkClockOn(0x0000025au) == 1u &&
        RkgDispCalcHdmiQpLinkClockOn(0x00000255u) == 1u && RkgDispCalcHdmiQpLinkClockOn(0x0000026au) == 0u &&
        RkgDispCalcHdmiQpLinkClockOn(0x00000020u) == 0u && RkgDispCalcHdmiQpLinkClockOn(0u) == 1u,
        "link clock for the edid read while port 1 is off: on at board cmu_status 0x24a (pll locked, no vp1 timing), "
        "0x25a and 0x255, off at 0x26a (phy1 in reset)");
  Check(RkgDispCalcHdmiQpCmuClocksOn(0x0000024au) == 0u && RkgDispCalcHdmiQpCmuClocksOn(0x00000255u) == 1u,
        "the three-clock guard still refuses 0x24a: only the i2cm is reachable there, not the controller config");
  // 不认识的事件码、坏口号：照常做，免得一笔误把硬件动作全停掉。
  Check(RkgDispCalcPowerEvent(0u, 0u, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL &&
        RkgDispCalcPowerEvent(8u, 1u, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL &&
        RkgDispCalcPowerEvent(0xFFFFFFFFu, 0u, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, 2u, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, RKG_DISP_PWR_EV_ANY_PORT, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, 2u, 1u, 1u) == RKG_DISP_PWR_ACT_NORMAL,
        "event 0, 8 and 0xffffffff, and port 2 or the any-port code on flip and commit: normal");

  // ---- 名字：日志里直接打印 ----
  Bad = 0u;
  for (I = 0u; I < 8u; I++) {
    Bad += (strcmp(RkgDispCalcPowerEventName(I), EventName[I]) != 0) ? 1u : 0u;
  }
  Bad += (strcmp(RkgDispCalcPowerEventName(8u), "unknown") != 0) ? 1u : 0u;
  Bad += (strcmp(RkgDispCalcPowerEventName(0xFFFFFFFFu), "unknown") != 0) ? 1u : 0u;
  Check(Bad == 0u, "event names: 0, 2, 8 and 0xffffffff are \"unknown\", 1 is flip, 3..7 are hpd out / commit / "
        "retry timer / stop device / cursor (bad %u)", Bad);
  Bad = 0u;
  for (I = 0u; I < 6u; I++) {
    Bad += (strcmp(RkgDispCalcPowerActionName(I), ActionName[I]) != 0) ? 1u : 0u;
  }
  Bad += (strcmp(RkgDispCalcPowerActionName(0xFFFFFFFFu), "unknown") != 0) ? 1u : 0u;
  Check(Bad == 0u, "action names: 0..3 are normal / recorded only / skipped / cancelled, anything else is \"unknown\" "
        "(bad %u)", Bad);

  // ---- 时序提交只记录时的原因：系统关了显示器，或恢复接管重做失败后等重试（两种 PortPowerOff 都非 0） ----
  Check(RkgDispCalcCommitRecordWhy(0u) == RKG_DISP_COMMIT_RECORD_DISPLAY_OFF &&
        RkgDispCalcCommitRecordWhy(1u) == RKG_DISP_COMMIT_RECORD_RESUME_RETRY &&
        RkgDispCalcCommitRecordWhy(0xFFFFFFFFu) == RKG_DISP_COMMIT_RECORD_RESUME_RETRY,
        "commit recorded only: PortResumeRetry 0 is the display being off, non-zero is the pending resume retry");
  Check(strcmp(RkgDispCalcCommitRecordWhyName(RKG_DISP_COMMIT_RECORD_DISPLAY_OFF), "the display is off") == 0 &&
        strstr(RkgDispCalcCommitRecordWhyName(RKG_DISP_COMMIT_RECORD_RESUME_RETRY), "resume redo") != NULL &&
        strcmp(RkgDispCalcCommitRecordWhyName(2u), "unknown") == 0 &&
        strcmp(RkgDispCalcCommitRecordWhyName(0xFFFFFFFFu), "unknown") == 0,
        "commit recorded only: the two reasons have their own text (\"%s\" / \"%s\"), other codes are \"unknown\"",
        RkgDispCalcCommitRecordWhyName(RKG_DISP_COMMIT_RECORD_DISPLAY_OFF),
        RkgDispCalcCommitRecordWhyName(RKG_DISP_COMMIT_RECORD_RESUME_RETRY));

  // ---- 输出色彩空间切换能不能现在写硬件：没点亮留给点亮，显示器关着（含等重试）留给唤醒，其余现在写 ----
  Check(RkgDispCalcHdrSwitchGate(1u, 0u) == RKG_DISP_HDR_SWITCH_DONE &&
        RkgDispCalcHdrSwitchGate(1u, 1u) == RKG_DISP_HDR_SWITCH_POWER_OFF &&
        RkgDispCalcHdrSwitchGate(1u, 0xFFFFFFFFu) == RKG_DISP_HDR_SWITCH_POWER_OFF &&
        RkgDispCalcHdrSwitchGate(0u, 0u) == RKG_DISP_HDR_SWITCH_NOT_LIT &&
        RkgDispCalcHdrSwitchGate(0u, 1u) == RKG_DISP_HDR_SWITCH_NOT_LIT,
        "hdr color space switch: a lit port with the display on is written now, a lit port with the display off "
        "waits for the wake-up, a port that is not lit waits for the next lightup");

  // ---- 第一个口的开关门槛：四种组合，每格一条（门槛值与英文原因一起核） ----
  for (I = 0u; I < 4u; I++) {
    Get = RkgDispCalcPowerPort0Gate(GateIn[I][0], GateIn[I][1]);
    Check(Get == GateWant[I] && strcmp(RkgDispCalcPowerGateName(GateIn[I][0], GateIn[I][1]), Gate[I]) == 0,
          "port 0 gate with Port0PowerOff %lu, FirstPortModeset %lu: gate %lu, want %lu; reason \"%s\"",
          (unsigned long)GateIn[I][0], (unsigned long)GateIn[I][1], (unsigned long)Get,
          (unsigned long)GateWant[I], RkgDispCalcPowerGateName(GateIn[I][0], GateIn[I][1]));
  }
  // 开关取非 1 的非 0 值（板上是 REG_DWORD，可能写成 2）也当打开。
  Check(RkgDispCalcPowerPort0Gate(2u, 7u) == 1u && RkgDispCalcPowerPort0Gate(1u, 0xFFFFFFFFu) == 1u,
        "any non-zero value counts as on for both switches");

  // ---- 两个口各自唤醒：第二个口的动作只按自己那个口的关闭状态判，不等第一个口 ----
  // 接口复用时代第二台的像素由 VP2 供，第一个口没恢复时先点亮第二台只会失败，所以那时端口 1 的 D0 会延后。
  // 两个口各自点亮后 VP1 有自己的时钟，这条依赖不存在了：端口 0 关着时端口 1 的提交照常做。
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, 1u, 1u, 0u) == RKG_DISP_PWR_ACT_NORMAL &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, 1u, 0u, 1u) == RKG_DISP_PWR_ACT_RECORD,
        "port 1 commit follows port 1's own off state only: no wake-up dependency on port 0");

  // ---- 关着的目标代报时用哪块地址 ----
  // 驱动逐目标取喂它的那个源的记录（Tgt[t].Feed，不看代报方自己的目标位图）：扩展模式下目标 1 关着时取源 1 的记录，
  // 关着第一个口时取源 0 的记录。下面喂板上两次提交的地址：源 0 在提交 #1 是 0xe03db000、源 1 在提交 #5 是 0xdec20000。
  // 只取已生效的一笔：关着的口上待生效的一笔由中断在写组发布之后整笔搬成已生效（RkgDispCalcFlipConfirmed 的 Needed 为
  // 0 一支），层 0 的地址与叠加层的编号出自同一份记录。
  Check(RkgDispCalcOffTargetPa(0xDEC20000u, 5, 5) == 0xDEC20000u,
        "off target fed by source 1 (board commit #5): the address comes from source 1, not from the port that reports");
  Check(RkgDispCalcOffTargetPa(0xE03DB000u, 1, 1) == 0xE03DB000u,
        "off target fed by source 0 (board commit #1): the address comes from source 0");
  Check(RkgDispCalcOffTargetPa(0xDEC20000u, 1, 1) == 0xDEC20000u,
        "a flip issued before the port went off and not latched yet (pending 0xe03db000): the latched 0xdec20000 is "
        "reported, the pending one after the interrupt latches it");
  Check(RkgDispCalcOffTargetPa(0xE03DB000u, 5, 5) == 0xE03DB000u && RkgDispCalcOffTargetPa(0xDEC20000u, 4, 5) == 0u,
        "the latched address of the current commit is reported, one of an older commit is not");

  // CommitSeq 不同号：换过模式之后的旧地址不拿去报（整面长度对不上新模式的分配）。
  Check(RkgDispCalcOffTargetPa(0xDEC20000u, 4, 5) == 0u,
        "the latched address is from an older commit (#4, now #5): 0, the target is not reported this vsync");
  Check(RkgDispCalcOffTargetPa(0xDEC20000u, 6, 5) == 0u,
        "a latched seq that is not the current commit in either direction: 0");
  // 提交失败按保存的提交前序号回滚之后：ScanSeq（以及主表面记录的 Seq）已改记本次的新号时，这块缓冲可以继续用；
  // 没改记、仍停在旧号时不能用。地址取源 1 在板上提交 #5 的 0xdec20000。
  Check(RkgDispCalcOffTargetPa(0xDEC20000u, 5, 5) == 0xDEC20000u,
        "after a failed commit rewrote the sequence to the new commit (#5): the buffer is usable");
  Check(RkgDispCalcOffTargetPa(0xDEC20000u, 4, 5) == 0u,
        "without the rewrite the sequence stays at the pre-commit number (#4, now #5): the buffer is not used");
  Check(RkgDispCalcOffTargetPa(0xE03DB000u, -2147483647 - 1, -2147483647 - 1) == 0xE03DB000u,
        "commit sequence numbers compare as equal values, including INT32_MIN");
  Check(RkgDispCalcOffTargetPa(0u, 1, 1) == 0u,
        "no address recorded for that source yet (no flip since the commit): 0");

  // 地址不可用（非 0、< 4 GiB、页对齐三者缺一）：跳过这个目标，不按不存在的地址排翻转计时。
  Check(RkgDispCalcOffTargetPa(RKG_DISP_PA_MAX, 1, 1) == 0u,
        "scanned address 4 GiB: unusable, the target is skipped");
  Check(RkgDispCalcOffTargetPa(0x3E000FFFull, 1, 1) == 0u,
        "scanned address not page aligned: unusable (the flip path already checks alignment, so this is no trusted address)");
  Check(RkgDispCalcOffTargetPa(RKG_DISP_PA_MAX + 0x1000ull, 1, 1) == 0u,
        "scanned address above 4 GiB: unusable, the target is skipped");
}

// =====================================================================================================================
// DSP-MON-MPWR default：开关 Port0PowerOff 没写时第一个口跟着显示器关，注册表写 0 才保持输出
// =====================================================================================================================
// 两个缺省值只引用 dispout_regs.h 的 RKG_DISP_DEF_PORT0_POWER_OFF 与 RKG_DISP_DEF_FIRST_PORT_MODESET（驱动读这两个
// 开关时传的同一对常量），经 RkgDispCalcDisplaySwitch 归一后交门槛 RkgDispCalcPowerPort0Gate 与原因串
// RkgDispCalcPowerGateName，再把门槛的结论接到第一个口的关停与恢复步骤表上。
// 真实输入：开发板实测 Port0PowerOff 为 0 时的日志取值 "Port0PowerOff 0, FirstPortModeset 1: Port0PowerOff is 0:
// the first port keeps its output"；Port0PowerOff 写 1 时第一个口关停两步（check、phy off）、唤醒三步
// （check、program、scan）。注册表开关没有"未定"取值：没写、0、1、2 与 0xFFFFFFFF 各输入一遍。
void
TestPort0PowerOffDefault (void)
{
  static const struct {
    uint32_t    FromRegistry;
    uint32_t    Value;
    uint32_t    Want;
    const char *Name;
  } Rows[] = {
    { 0u, 0u,          1u, "not set" },
    { 0u, 0xFFFFFFFFu, 1u, "not set (the value argument is ignored)" },
    { 1u, 0u,          0u, "registry 0" },
    { 1u, 1u,          1u, "registry 1" },
    { 1u, 2u,          1u, "registry 2 (any non-zero value counts as 1)" },
    { 1u, 0xFFFFFFFFu, 1u, "registry 0xFFFFFFFF (any non-zero value counts as 1)" },
  };
  uint32_t Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t PowerOn;
  uint32_t PowerOff;
  uint32_t ModesetOn;
  uint32_t ModesetOff;
  uint32_t N;
  uint32_t i;

  Section("DSP-MON-MPWR default");

  for (i = 0u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    Check(RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, Rows[i].FromRegistry, Rows[i].Value) == Rows[i].Want,
          "Port0PowerOff %s -> %u", Rows[i].Name, Rows[i].Want);
    Check(RkgDispCalcDisplaySwitch(RKG_DISP_DEF_FIRST_PORT_MODESET, Rows[i].FromRegistry, Rows[i].Value) == Rows[i].Want,
          "FirstPortModeset %s -> %u", Rows[i].Name, Rows[i].Want);
  }
  PowerOn = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, 0u, 0u);
  PowerOff = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, 1u, 0u);
  ModesetOn = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_FIRST_PORT_MODESET, 0u, 0u);
  ModesetOff = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_FIRST_PORT_MODESET, 1u, 0u);

  // 两个开关都没写：门槛为 1，第一个口跟着显示器关。
  Check(RkgDispCalcPowerPort0Gate(PowerOn, ModesetOn) == 1u &&
        strcmp(RkgDispCalcPowerGateName(PowerOn, ModesetOn), "port 0 stops with the display") == 0,
        "default: both switches unset -> gate 1, \"%s\"", RkgDispCalcPowerGateName(PowerOn, ModesetOn));
  // Port0PowerOff 写 0：门槛为 0，原因与缺省值改为打开之前没写开关时开发板上的那一行相同。
  Check(RkgDispCalcPowerPort0Gate(PowerOff, ModesetOn) == 0u &&
        strcmp(RkgDispCalcPowerGateName(PowerOff, ModesetOn),
               "Port0PowerOff is 0: the first port keeps its output") == 0,
        "Port0PowerOff registry 0 -> gate 0, \"%s\"", RkgDispCalcPowerGateName(PowerOff, ModesetOn));
  // FirstPortModeset 写 0：第一个口归固件管，Port0PowerOff 的缺省值不起作用。
  Check(RkgDispCalcPowerPort0Gate(PowerOn, ModesetOff) == 0u &&
        strcmp(RkgDispCalcPowerGateName(PowerOn, ModesetOff),
               "FirstPortModeset is 0: Port0PowerOff is ignored, the first port keeps the firmware timing") == 0,
        "FirstPortModeset registry 0 -> gate 0, \"%s\"", RkgDispCalcPowerGateName(PowerOn, ModesetOff));
  // 两个都写 0：原因按 Port0PowerOff 给。
  Check(RkgDispCalcPowerPort0Gate(PowerOff, ModesetOff) == 0u &&
        strcmp(RkgDispCalcPowerGateName(PowerOff, ModesetOff),
               "Port0PowerOff is 0: the first port keeps its output") == 0,
        "both registry 0 -> gate 0, the reason names Port0PowerOff");
  // 注册表写 1、2 与 0xFFFFFFFF 的结果与没写相同：门槛都是 1。
  for (i = 3u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    Check(RkgDispCalcPowerPort0Gate(
            RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, Rows[i].FromRegistry, Rows[i].Value),
            RkgDispCalcDisplaySwitch(RKG_DISP_DEF_FIRST_PORT_MODESET, Rows[i].FromRegistry, Rows[i].Value)) == 1u,
          "both switches %s -> gate 1", Rows[i].Name);
  }

  // 门槛为 1 时子设备电源请求经第一个口的步骤表：关停是核对、置 avmute、关链路、关桌面窗口、VP2 待机与 PHY 关六步；
  // 唤醒统一是核对、点亮尝试、扫描地址三步，点亮失败停下收口并报断开，不在运行中写回固件快照。
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(N == 6u && Steps[0] == RKG_DISP_PWR_STEP_CHECK && Steps[1] == RKG_DISP_PWR_STEP_AVMUTE_ON &&
        Steps[2] == RKG_DISP_PWR_STEP_LINK_OFF && Steps[3] == RKG_DISP_PWR_STEP_LAYER_OFF &&
        Steps[4] == RKG_DISP_PWR_STEP_VP_OFF && Steps[5] == RKG_DISP_PWR_STEP_PHY_OFF,
        "default: port 0 power off is check, avmute on, link off, layer off, vp off, phy off (got %u step(s))", N);
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, RKG_DISP_PWR_F_OFF, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(N == 3u && Steps[0] == RKG_DISP_PWR_STEP_CHECK && Steps[1] == RKG_DISP_PWR_STEP_PROGRAM &&
        Steps[2] == RKG_DISP_PWR_STEP_SCAN,
        "default: port 0 power on is check, program, scan (got %u step(s))", N);
  Check(RkgDispCalcPowerFail(RKG_DISP_PORT0, RKG_DISP_PWR_STEP_PROGRAM) == RKG_DISP_PWR_FAIL_STOP &&
        RkgDispCalcPowerFail(RKG_DISP_PORT0, RKG_DISP_PWR_STEP_SCAN) == RKG_DISP_PWR_FAIL_NEXT &&
        RkgDispCalcPowerFail(RKG_DISP_PORT0, RKG_DISP_PWR_STEP_PHY_OFF) == RKG_DISP_PWR_FAIL_STOP,
        "default: a failed wake-up program stops (port off + disconnect), scan continues, a failed phy off stops");
  // 第一个口关着的期间：10 秒重写回取消、光标跳过、翻页与提交只记录（缺省打开后这些格在显式关显示器时生效）。
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_RETRY, RKG_DISP_PORT0, 1u, 0u) == RKG_DISP_PWR_ACT_CANCEL &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, RKG_DISP_PORT0, 1u, 0u) == RKG_DISP_PWR_ACT_SKIP &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, RKG_DISP_PORT0, 1u, 0u) == RKG_DISP_PWR_ACT_RECORD &&
        RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, RKG_DISP_PORT0, 1u, 0u) == RKG_DISP_PWR_ACT_RECORD,
        "default: while port 0 is off the retry is cancelled, the cursor is skipped, flips and commits are recorded");
}

// D50：恢复后重新接管显示的判定。三个输入是纯函数的全部依据：
//   * 扫描地址、主表面地址、接管时的固件帧缓冲地址（板上 0xe76e0000）；
//   * 读回的时序是否等于已应用的模式、VP2 是否在待机；
//   * 第二个口按软件状态应当出图、硬件是否使能。
// 回执只决定日志，另用同一个可用性函数核对板上两份回执原文。
void
TestResumeTakeover (void)
{
  // 板上原值：固件帧缓冲 0xe76e0000；主表面在可扫描内存段里（D45 用的同一个板上地址）。
  const uint64_t Fw    = 0x00000000e76e0000ull;
  const uint64_t Main  = 0x00000000e03db000ull;
  const uint64_t Other = 0x00000000e03dc000ull;
  uint32_t       Usable;
  uint32_t       Steps[4];
  uint32_t       N;

  // 回执原文一：`acquire: status 0x00000000 w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e76e0000 target 4294967295 acpi 0`。
  // 回执原文二：`acquire fallback: status 0x00000000 width 0 -> fb 0x00000000e76e0000 1920x1080 pitch 7680 A8R8G8B8`（驱动把回退值写回回执，宽度仍是 0）。

  Section("DSP-BOOT-RESM resume takeover");

  // ---- 回执能不能当模式用 ----
  Check(RkgDispCalcResumeAcquireUsable(0x00000000u, 1920u, 1080u, 7680u) == 1u,
        "board receipt: status 0 w 1920 h 1080 pitch 7680 -> usable");
  Check(RkgDispCalcResumeAcquireUsable(0x00000000u, 0u, 1920u, 7680u) == 0u,
        "board fallback receipt: status 0 but width 0 -> not usable, the takeover uses the readback");
  Check(RkgDispCalcResumeAcquireUsable(0x80000001u, 1920u, 1080u, 7680u) == 0u &&
        RkgDispCalcResumeAcquireUsable(0x00000000u, 1920u, 0u, 7680u) == 0u &&
        RkgDispCalcResumeAcquireUsable(0x00000000u, 1920u, 1080u, 7676u) == 0u,
        "receipt refused: status 0x80000001, height 0, pitch 7676 < 1920 x 4");

  // ---- 三类判定 ----
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Main, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_NONE,
        "unchanged: scanning the main surface, timing matches, port 1 enabled -> no action");
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Fw, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_PORT0,
        "scan address equals the firmware framebuffer recorded at takeover -> port 0 re-takeover");
  Check(RkgDispCalcResumeClass(1u, 0u, 0u, Main, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_PORT0,
        "vp2 timing differs from the applied mode -> port 0 re-takeover");
  Check(RkgDispCalcResumeClass(1u, 1u, 1u, Main, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_PORT0,
        "vp2 standby with the timing unchanged -> port 0 re-takeover");
  // 待机位只有换模式六步里的 program 那一步清得掉（清 DSP_CTRL 的 standby 位）；只换扫描地址不碰它，待机后本口
  // 不取影子寄存器。所以判定为待机时第一个口落在 port 0 恢复表的 check -> program -> scan 上（无快照写回步）。
  N = RkgDispCalcPowerSteps(0u, 1u, RKG_DISP_PWR_F_OFF, Steps, 4u);
  Check(N == 3u && Steps[0] == RKG_DISP_PWR_STEP_CHECK && Steps[1] == RKG_DISP_PWR_STEP_PROGRAM &&
            Steps[2] == RKG_DISP_PWR_STEP_SCAN,
        "vp2 standby: port 0 on runs check -> program -> scan (%u step(s)), program clears the standby bit", N);
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Main, Main, Fw, 1u, 0u) == RKG_DISP_RESUME_PORT1,
        "port 1 wanted but not enabled -> port 1 relight");
  Check(RkgDispCalcResumeClass(1u, 0u, 0u, Fw, Main, Fw, 1u, 0u) ==
        (RKG_DISP_RESUME_PORT0 | RKG_DISP_RESUME_PORT1),
        "both at once: firmware rewrote port 0 and port 1 is off -> 0x3");

  // ---- 不该动的组合 ----
  Check(RkgDispCalcResumeClass(0u, 0u, 0u, Fw, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_NONE,
        "port 0 not managed (FirstPortModeset 0 or the child turned it off): the firmware buffer is left alone");
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Fw, Fw, Fw, 1u, 1u) == RKG_DISP_RESUME_NONE,
        "no main surface yet: scanning the firmware framebuffer is the normal state, no takeover");
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Main, Main, Fw, 0u, 0u) == RKG_DISP_RESUME_NONE,
        "port 1 not wanted (not connected, no applied mode): its disabled state is normal");
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Other, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_PORT0,
        "scan address is neither the main surface nor the firmware buffer (timing unchanged): port 0 re-takeover");
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, 0u, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_PORT0,
        "scan address reads 0 (timing unchanged): port 0 re-takeover");
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Fw, 0u, Fw, 1u, 1u) == RKG_DISP_RESUME_NONE &&
            RkgDispCalcResumeClass(1u, 0u, 1u, Other, 0u, Fw, 1u, 1u) == RKG_DISP_RESUME_NONE,
        "no main surface recorded by a flip yet: nothing to write, the readback is not judged");

  // ---- 板上两份回执原样喂进判定：判据只看读回的扫描地址，回执不影响结果，只决定日志写回执还是回退 ----
  Usable = RkgDispCalcResumeAcquireUsable(0x00000000u, 1920u, 1080u, 7680u);
  Check(Usable == 1u && RkgDispCalcResumeClass(1u, 0u, 1u, Fw, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_PORT0,
        "d3 board log: receipt usable, scan 0xe76e0000 = firmware buffer -> port 0");
  Usable = RkgDispCalcResumeAcquireUsable(0x00000000u, 0u, 1920u, 7680u);
  Check(Usable == 0u && RkgDispCalcResumeClass(1u, 0u, 1u, Fw, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_PORT0,
        "fallback board log: width 0 receipt is ignored, port 0 still judged from the scan address");

  Check(strcmp(RkgDispCalcResumeName(RKG_DISP_RESUME_NONE), "unchanged") == 0 &&
        strcmp(RkgDispCalcResumeName(RKG_DISP_RESUME_PORT0 | RKG_DISP_RESUME_PORT1),
               "port 0 rewritten by the firmware, port 1 lost") == 0 &&
        strcmp(RkgDispCalcResumeName(0xFFu), "unknown") == 0,
        "class names for the log: unchanged / both / unknown");
}

// D51：模拟固件接管的固定值与三段判定。模拟只做一遍：第一个口写回接管时记下的固件帧缓冲与时序、
// 第二个口待机、停 1 s（固定，不做参数）、再调恢复入口。这里核对固定停留、开关与模拟前/模拟后的两组判定输入。
void
TestResumeSimulation (void)
{
  // 板上原值：固件帧缓冲 0xe76e0000（两份回执都在这个地址）；主表面在可扫描内存段里。
  const uint64_t Fw   = 0x00000000e76e0000ull;
  const uint64_t Main = 0x00000000e03db000ull;
  uint32_t       Usable;

  // 回执原文一：`acquire: status 0x00000000 w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e76e0000 target 4294967295 acpi 0`。
  // 回执原文二：`acquire fallback: status 0x00000000 width 0 -> fb 0x00000000e76e0000 1920x1080 pitch 7680 A8R8G8B8`。

  Section("DSP-BOOT-RESM resume simulation");

  // ---- 固定停留与开关（缺省 0 一律拒绝）----
  Check(RkgDispCalcResumeHoldMs() == 1000u, "hold is fixed at 1000 ms (1 s, not a parameter): the picture switches once");
  Check(RkgDispCalcResumeTestAccept(1u) == 1u && RkgDispCalcResumeTestAccept(0u) == 0u &&
        RkgDispCalcResumeTestAccept(2u) == 0u && RkgDispCalcResumeTestAccept(0xFFFFFFFFu) == 0u,
        "PowerCycleTest: 1 accepts, 0 (the default), 2 and 0xffffffff refuse");

  // ---- 模拟前的一组输入：桌面在主表面上、时序与已应用模式相同、第二个口使能 ----
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Main, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_NONE,
        "before the simulation: scan 0x…e03db000 (main), timing matches, port 1 enabled -> unchanged");

  // ---- 模拟后的一组输入：扫固件帧缓冲、时序来自接管时那份固件时序、第二个口待机 ----
  Check(RkgDispCalcResumeClass(1u, 0u, 0u, Fw, Main, Fw, 1u, 0u) ==
          (RKG_DISP_RESUME_PORT0 | RKG_DISP_RESUME_PORT1),
        "after the simulation: scan 0xe76e0000 (the firmware buffer), firmware timing, port 1 in standby -> 0x3");
  // 时序与已应用模式相同的板上情形：只靠扫描地址也要判出第一个口被改写。
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Fw, Main, Fw, 1u, 0u) ==
          (RKG_DISP_RESUME_PORT0 | RKG_DISP_RESUME_PORT1),
        "after the simulation with the timing already equal to the applied mode: the scan address alone flags port 0, port 1 lost");

  // ---- 两份板上回执原样喂进可用性判定，判定仍靠读回 ----
  Usable = RkgDispCalcResumeAcquireUsable(0x00000000u, 1920u, 1080u, 7680u);
  Check(Usable == 1u && RkgDispCalcResumeClass(1u, 0u, 1u, Fw, Main, Fw, 1u, 0u) ==
          (RKG_DISP_RESUME_PORT0 | RKG_DISP_RESUME_PORT1),
        "board receipt (status 0 w 1920 h 1080 pitch 7680 pa 0xe76e0000): usable, the simulated state judges 0x3");
  Usable = RkgDispCalcResumeAcquireUsable(0x00000000u, 0u, 1920u, 7680u);
  Check(Usable == 0u && RkgDispCalcResumeClass(1u, 0u, 1u, 0x00000000e76e0000ull, Main, 0x00000000e76e0000ull, 1u, 0u) ==
          (RKG_DISP_RESUME_PORT0 | RKG_DISP_RESUME_PORT1),
        "board fallback receipt (width 0, fb 0xe76e0000 1920x1080 pitch 7680): not usable, the simulated state still judges 0x3");

  // ---- 模拟没生效时判定仍是"未变"：调用方据此记 SIMULATE 失败 ----
  Check(RkgDispCalcResumeClass(1u, 0u, 1u, Main, Main, Fw, 1u, 1u) == RKG_DISP_RESUME_NONE,
        "simulation wrote nothing: the judgement stays unchanged, the caller reports the simulate step as failed");
}

// D127 休眠恢复的"只换扫描地址"：读回值与目标是否一致。判据只取扫描寄存器的读回值，不看软件记录的主表面地址。
// 四组输入用板上的实测值（模拟固件接管那一轮）：
// 固件帧缓冲 0xe74d0000、主表面（目标）0xd919d000，写回之后换基址那一行读回 0xd919d000。
// 读回是这一口硬件现在的地址，主表面只是软件最后一次提交的值，两者相同不代表硬件在扫目标。
void
TestResumeScanState (void)
{
  // 板上实测：固件帧缓冲 0xe74d0000、主表面 0xd919d000。
  const uint64_t Fw      = 0x00000000e74d0000ull;
  const uint64_t Main    = 0x00000000d919d000ull;
  const uint64_t Other   = 0x00000000d919e000ull;

  Section("D127 resume scan state");

  // 读回等于目标：已在扫目标，一笔不写。
  Check(RkgDispCalcResumeScanState(Main, Main, Fw) == RKG_DISP_RESUME_SCAN_TARGET,
        "board readback 0xd919d000 equals the target: already scanning the target, no register written");
  // 读回是固件帧缓冲：板上模拟之后的状态，写回目标是这一格。
  Check(RkgDispCalcResumeScanState(Fw, Main, Fw) == RKG_DISP_RESUME_SCAN_FWFB,
        "board readback 0xe74d0000 is the firmware framebuffer recorded at takeover: the target must be written back");
  // 读回是 0：这一口没扫任何地址。
  Check(RkgDispCalcResumeScanState(0u, Main, Fw) == RKG_DISP_RESUME_SCAN_ZERO,
        "readback 0: nothing is scanned, the target must be written back");
  // 读回是别的地址：既不是目标也不是固件帧缓冲。
  Check(RkgDispCalcResumeScanState(Other, Main, Fw) == RKG_DISP_RESUME_SCAN_OTHER,
        "readback 0xd919e000 is neither the target nor the firmware framebuffer: the target must be written back");

  // 目标本身就是固件帧缓冲（窗口比主表面大，驱动按它扫）：读回等于它也算已在扫目标，不必写。
  Check(RkgDispCalcResumeScanState(Fw, Fw, Fw) == RKG_DISP_RESUME_SCAN_TARGET,
        "target equal to the firmware framebuffer and read back equal: already scanning the target");
  // 接管时没记下固件帧缓冲（FwScanPa 为 0）：不认这一格，读回 0 归"读回是 0"。
  Check(RkgDispCalcResumeScanState(Fw, Main, 0u) == RKG_DISP_RESUME_SCAN_OTHER &&
        RkgDispCalcResumeScanState(0u, Main, 0u) == RKG_DISP_RESUME_SCAN_ZERO,
        "no firmware framebuffer recorded (FwScanPa 0): 0xe74d0000 is just another address, 0 stays the zero state");

  // 状态名进日志：写的是读回值是什么。
  Check(strcmp(RkgDispCalcResumeScanName(RKG_DISP_RESUME_SCAN_TARGET), "already scanning the target") == 0 &&
        strcmp(RkgDispCalcResumeScanName(RKG_DISP_RESUME_SCAN_FWFB), "the readback is the firmware framebuffer") == 0 &&
        strcmp(RkgDispCalcResumeScanName(RKG_DISP_RESUME_SCAN_ZERO), "the readback is 0") == 0 &&
        strcmp(RkgDispCalcResumeScanName(RKG_DISP_RESUME_SCAN_OTHER), "the readback is another address") == 0 &&
        strcmp(RkgDispCalcResumeScanName(0xFFu), "unknown") == 0,
        "state names for the log: target / firmware framebuffer / zero / another address / unknown");
}

// D59：停机交回保留哪个口：两个口都在活动拓扑里（都点亮）时目标 0、1 各一组，另覆盖原四行规则；入参目标取 0、1、2、3 与
// D3DDDI_ID_UNINITIALIZED，并原样输入板上的情形（系统传目标 1、两个口都接着、复制拓扑）。判据是 Active，不是 Connected：
// 两个口都接着但只有一口点亮（含 INS-HU-PROC:upgrade-once 现场 port 0 connected 1 active 0、port 1 active 1）不再拒绝交回。
// 目标 2（DP）一律"不能保留"：系统要求保留它时
// 改选第一个口，目标 2 点亮与否结论相同。固件帧缓冲的几何取板上两份原文：回执
// `acquire: status 0x00000000 w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e76e0000 target 4294967295 acpi 0`
// 与回退
// `acquire fallback: status 0x00000000 width 0 -> fb 0x00000000e76e0000 1920x1080 pitch 7680 A8R8G8B8
// (VP2 readback timing)`。两份的宽高与行距相同，
// 选择只看宽高；另有一组固件帧缓冲宽高为 0 的入参（两份都没给出可用几何），此时没有口能保持原模式。
static void
D59Set (RKG_DISP_POST_PORT *Port, uint32_t Connected, uint32_t Active, uint32_t Width, uint32_t Height)
{
  Port->Connected = Connected;
  Port->Active = Active;
  Port->Width = Width;
  Port->Height = Height;
}

void
TestPostKeep (void)
{
  RKG_DISP_POST_PORT P0;
  RKG_DISP_POST_PORT P1;
  RKG_DISP_POST_KEEP Keep;
  RKG_DISP_POST_KEEP Keep2;
  uint32_t           Action;

  Section("DSP-BOOT-HAND post stop+release keep");

  // ---- 两个口都亮：目标 0 与目标 1 都不接受交回，让系统走普通停设备 ----
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  D59Set(&P1, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Action == Action && Keep.Target == 0u &&
        Keep.Port1ToFw == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both ports active, target 1: keep none, return NOT_SUPPORTED so StopDevice closes both ports");
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both ports active, target 0: keep none, return NOT_SUPPORTED so StopDevice closes both ports");

  // ---- 只有第二个口亮：入参目标由自己的视频端口供像素，模式相同则保留它 ----
  D59Set(&P0, 0u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT1 && Keep.Action == Action && Keep.Target == 1u && Keep.Port1ToFw == 1u &&
        Keep.Port1Off == 0u && strcmp(Keep.Rule, "target 1 keeps its own port on the firmware framebuffer") == 0,
        "only port 1 lit, own vp, same mode: keep port 1 on the firmware buffer, report target 1");

  // ---- 双口规则只在两个口都点亮（都在活动拓扑里）时生效：只接着显示器、没有源喂它的口由停设备按 Port1Used 关掉 ----
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  // 板上是复制拓扑：hdmi1 由 VP2 的像素经 mux 取得，Tgt[1].Feed 是 RKG_DISP_FEED_NONE，所以第二个口的活动位是 0。
  D59Set(&P1, 1u, 0u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 1u &&
        strcmp(Keep.Rule, "target 1 is not in the active topology, port 0 keeps the firmware framebuffer") == 0,
        "board (target 1, port 0 active, port 1 connected but fed by no source): keep port 0, close port 1 in the stop");
  // 第二个口接着但没有模式、也没在活动拓扑里：同一处置，不是在事件里判"两个口都亮"。
  D59Set(&P1, 1u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1Off == 1u &&
        strcmp(Keep.Rule, "target 1 is not in the active topology, port 0 keeps the firmware framebuffer") == 0,
        "port 1 connected without a mode or a feed: the same choice, port 1 is closed in the stop");
  // 两个口都点亮时模式不同也不能绕过双口拒绝：第二个口的 2560×1440 与固件帧缓冲的 1920×1080 不同，VP1 的时序改不了。
  D59Set(&P1, 1u, 1u, 2560u, 1440u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both ports active, target 1 at 2560x1440: keep none, return NOT_SUPPORTED");
  // 第一个口的模式与活动状态：两个口都点亮时仍是双口拒绝。
  D59Set(&P0, 1u, 1u, 2560u, 1440u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both ports active, target 0 at 2560x1440: keep none, return NOT_SUPPORTED");
  // 第二个口点亮、第一个口只接着（active 0）：不是双口都亮，保留第一个口、停设备关掉第二个口。
  D59Set(&P0, 1u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 1u &&
        strcmp(Keep.Rule, "target 0 is not in the active topology, the firmware framebuffer and timing go back") == 0,
        "port 0 connected but not active while port 1 is lit: keep port 0 and close port 1, no dual-port refusal");
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both ports active, target 0: keep none, return NOT_SUPPORTED");

  // ---- 只有第一个口亮：目标 0 的模式不同、非活动与复制规则保持原有覆盖 ----
  D59Set(&P1, 0u, 0u, 0u, 0u);
  D59Set(&P0, 1u, 1u, 2560u, 1440u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "the port 0 mode differs from the firmware framebuffer, the firmware timing goes back") == 0,
        "only port 0 lit, target 0 at 2560x1440: keep port 0 and restore the firmware timing");
  D59Set(&P0, 1u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "target 0 is not in the active topology, the firmware framebuffer and timing go back") == 0,
        "only port 0 lit, target 0 not in the active topology: keep port 0 and restore the firmware state");
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "target 0 keeps the firmware framebuffer") == 0,
        "only port 0 lit, target 0 already at the firmware geometry: keep port 0 as it is (no clone rule left)");

  // ---- 第三行：入参目标没接显示器 → 不动硬件，回 NOT_SUPPORTED ----
  D59Set(&P1, 0u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u && Keep.Port1ToFw == 0u &&
        strcmp(Keep.Rule, "the target has no monitor connected") == 0,
        "target 1 without a monitor: nothing is touched, NOT_SUPPORTED");
  D59Set(&P0, 0u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && strcmp(Keep.Rule, "the target has no monitor connected") == 0,
        "target 0 without a monitor: NOT_SUPPORTED");

  // ---- 目标号：3 与更大越界；未初始化（0xffffffff）按目标 0 处理 ----
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(3u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED &&
        strcmp(Keep.Rule, "no such target (this driver owns targets 0, 1 and 2)") == 0,
        "target 3: no such target, NOT_SUPPORTED");
  Action = RkgDispCalcPostKeep(0xFFFFFFFEu, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u &&
        strcmp(Keep.Rule, "no such target (this driver owns targets 0, 1 and 2)") == 0,
        "target 0xfffffffe: no such target, NOT_SUPPORTED, nothing touched");
  Action = RkgDispCalcPostKeep(0xFFFFFFFFu, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u &&
        strcmp(Keep.Rule, "target 0 keeps the firmware framebuffer") == 0,
        "D3DDDI_ID_UNINITIALIZED (0xffffffff) is treated as target 0");
  Check(RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, NULL) == RKG_DISP_POST_KEEP_BAD_ARG &&
        RkgDispCalcPostKeep(1u, NULL, &P1, 0u, 1920u, 1080u, &Keep) == RKG_DISP_POST_KEEP_BAD_ARG,
        "null output or null port state: bad argument, no plan");

  // ---- 目标 2（DP）一律不保留：系统要求保留它时按"不能保留"处理、改选第一个口，目标 2 点亮与否结论相同。
  // 目标 2 的开发板读数还没有（第一次上板之后补），这里用两个 HDMI 口的板上读数与 1920×1080 的固件帧缓冲；目标 2
  // 自己的模式（DP 屏的 1920×1080）与两个 HDMI 口无关，不参与这里的判定。 ----
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  D59Set(&P1, 0u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(2u, &P0, &P1, 1u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Action == Action && Keep.Target == 0u && Keep.Port1ToFw == 0u &&
        Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "target 2 cannot be kept (its dp output runs on vp0 at its own mode and link rate), port 0 "
                          "keeps the firmware framebuffer") == 0,
        "target 2 lit, only port 0 connected: keep port 0 on the firmware buffer, report target 0");
  Action = RkgDispCalcPostKeep(2u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "target 2 cannot be kept (its dp output is not lit), port 0 keeps the firmware framebuffer") == 0,
        "target 2 not lit, only port 0 connected: same choice, the rule names the dp output state");
  // 目标 2 点亮而第二个口在活动拓扑里、但没接显示器（Tgt[1].Feed 还有源、HPD 已低）：判据只看 Active，
  // 这一组按双口拒绝，让系统走普通停设备收尾（Active 留着而没接显示器的状态只是拓扑更新前的瞬时态）。
  D59Set(&P1, 0u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(2u, &P0, &P1, 1u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "target 2 lit, port 1 still active in the topology but unplugged: the Active-based rule refuses, StopDevice closes");
  // 第一个口没接显示器：目标 2 不能保留，两个目标都不能用，回失败让系统调 StopDevice。
  D59Set(&P0, 0u, 0u, 0u, 0u);
  D59Set(&P1, 0u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(2u, &P0, &P1, 1u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_FAIL && Keep.Target == 0u && Keep.Port1ToFw == 0u &&
        strcmp(Keep.Rule, "neither port can be kept: target 2 cannot stay and port 0 has no monitor") == 0,
        "target 2 lit, no hdmi monitor: neither target can be kept, the caller returns failure");
  // 两个 HDMI 口都亮时双口规则先于目标 2 的改选：让系统走普通停设备收尾两个口。
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  D59Set(&P1, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(2u, &P0, &P1, 1u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both hdmi ports lit, target 2 asked: keep none, return NOT_SUPPORTED");
  // 目标 0、1 的结论不因目标 2 点亮而改变（DpLit 只进目标 2 那一支的规则名）。
  D59Set(&P0, 0u, 0u, 0u, 0u);
  D59Set(&P1, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 1u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT1 && Keep.Target == 1u && Keep.Port1ToFw == 1u &&
        strcmp(Keep.Rule, "target 1 keeps its own port on the firmware framebuffer") == 0,
        "target 1 with the dp target lit: its own port is still the one kept");
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  D59Set(&P1, 0u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 1u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "target 0 keeps the firmware framebuffer") == 0,
        "target 0 with the dp target lit: port 0 keeps the firmware framebuffer");

  // ---- 第四行：目标 1 自己的口能留就留；留不住又没有第一个口可退时才回失败 ----
  D59Set(&P0, 0u, 0u, 0u, 0u);
  D59Set(&P1, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT1 && Keep.Target == 1u && Keep.Port1ToFw == 1u &&
        strcmp(Keep.Rule, "target 1 keeps its own port on the firmware framebuffer") == 0,
        "target 1 at the firmware geometry with port 0 unconnected: keep target 1's own port (it has its own timing)");
  D59Set(&P1, 1u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_FAIL && Keep.Target == 0u && Keep.Port1ToFw == 0u &&
        strcmp(Keep.Rule, "neither port can be kept: target 1 cannot stay and port 0 has no monitor") == 0,
        "target 1 not in the active topology and port 0 unconnected: neither port can be kept, the caller returns failure");

  // ---- 板上两份原文的几何各喂一遍：回执与回退的宽高、行距相同（1920×1080 / 7680），选择只比宽高。
  // ---- 另喂一组固件帧缓冲宽高为 0 的入参（回执与回退都没给出可用几何），此时没有口能保持原模式 ----
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  D59Set(&P1, 1u, 0u, 1920u, 1080u);                                     // 复制拓扑：没有源喂目标 1
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);    // 回执那一组的几何
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1Off == 1u &&
        strcmp(Keep.Rule, "target 1 is not in the active topology, port 0 keeps the firmware framebuffer") == 0,
        "board receipt (w 1920 h 1080 pitch 7680), port 1 connected but not fed: keep port 0, close port 1");
  D59Set(&P1, 1u, 1u, 1920u, 1080u);                                     // 第二个口自己出图，不是复制
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 0u, 0u, &Keep2);        // 固件帧缓冲 0×0
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep2.Target == 0u &&
        strcmp(Keep2.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "firmware framebuffer 0x0, both ports active: keep none, return NOT_SUPPORTED");

  // ---- 只接第一个口（Linkr）原地升级那一组：系统传目标 0；第一个口是常连子设备
  // （uid 0，always-connected），驱动按"接管了它"给连接态 1，不取 Tgt[0].Connected；第二个口没接、不活动。
  // 不是复制，固件帧缓冲为 1920×1080。
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  D59Set(&P1, 0u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "target 0 keeps the firmware framebuffer") == 0,
        "board (target 0, only port 0 connected and active, port 1 not connected): keep port 0, report target 0");

  // ---- INS-HU-PROC:upgrade-once 现场（2026-12-16 上板）：系统传目标 1，第一个口 connected 1 active 0、模式
  // 3840×2160，第二个口 connected 1 active 1、模式 1920×1080（固件帧缓冲的几何是第一个口的 3840×2160）。
  // 旧判据看 Connected，把这一组当成"两个口都亮"回 NOT_SUPPORTED，系统只能改调 StopDevice，多一次重启；
  // 新判据看 Active：第一个口没点亮，交回被接受（第二个口模式与固件帧缓冲不同，改选第一个口，第二个口停设备关掉）。
  D59Set(&P0, 1u, 0u, 3840u, 2160u);
  D59Set(&P1, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 3840u, 2160u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 1u &&
        strcmp(Keep.Rule, "the port 1 mode differs from the firmware framebuffer, port 0 keeps the firmware framebuffer") == 0,
        "field geometry (target 1, port 0 connected but inactive at 3840x2160, port 1 active at 1920x1080): hand back "
        "accepted, keep port 0, no NOT_SUPPORTED");
  // 同一现场换成第二个口的模式等于固件帧缓冲：直接保留第二个口（自己的视频端口改扫固件帧缓冲），第一个口不动。
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT1 && Keep.Target == 1u && Keep.Port1ToFw == 1u && Keep.Port1Off == 0u &&
        strcmp(Keep.Rule, "target 1 keeps its own port on the firmware framebuffer") == 0,
        "field shape (target 1, port 0 connected but inactive, port 1 connected and active at the firmware geometry): "
        "keep port 1, no NOT_SUPPORTED");
  // 两个口都点亮：双口拒绝照旧，规则名写 active（旧名把"都接着"说成"都点亮"）。
  D59Set(&P0, 1u, 1u, 1920u, 1080u);
  D59Set(&P1, 1u, 1u, 1920u, 1080u);
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both ports active, target 1: keep none, NOT_SUPPORTED so StopDevice closes both ports");
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED && Keep.Target == 0u &&
        strcmp(Keep.Rule, "both ports are lit; accepting the hand back would leave the other port without cleanup") == 0,
        "both ports active, target 0: keep none, NOT_SUPPORTED so StopDevice closes both ports");
  // 两个口都接着、都没点亮：按 Tgt 选择与 Port1Used 现语义收尾——目标 0 保留第一个口（恢复固件时序），第二个口
  // 仍由停设备关掉（connected 1 就够），目标 1 留不住时改选第一个口，同样关掉第二个口。
  D59Set(&P0, 1u, 0u, 0u, 0u);
  D59Set(&P1, 1u, 0u, 0u, 0u);
  Action = RkgDispCalcPostKeep(0u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 1u &&
        strcmp(Keep.Rule, "target 0 is not in the active topology, the firmware framebuffer and timing go back") == 0,
        "both ports connected and inactive, target 0: keep port 0 with the firmware state, Port1Used still closes port 1");
  Action = RkgDispCalcPostKeep(1u, &P0, &P1, 0u, 1920u, 1080u, &Keep);
  Check(Action == RKG_DISP_POST_KEEP_PORT0 && Keep.Target == 0u && Keep.Port1ToFw == 0u && Keep.Port1Off == 1u &&
        strcmp(Keep.Rule, "target 1 is not in the active topology, port 0 keeps the firmware framebuffer") == 0,
        "both ports connected and inactive, target 1: fall back to port 0, Port1Used still closes port 1");
}

// D60：停机交回前的清理：清黑范围按回报给系统的行距与高度算，保留口的可见性窗口按口取。
// 几何原样取板上两份原文——回执 `acquire: status 0x00000000 w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e76e0000
// target 4294967295 acpi 0` 与回退
// `acquire fallback: status 0x00000000 width 0 -> fb 0x00000000e76e0000 1920x1080 pitch 7680 A8R8G8B8
// (VP2 readback timing)`：1920×1080、行距 7680，
// 整块 7680 × 1080 = 8 294 400 字节。另喂不合规的几何（宽 0、高 0、行距短于一行）、超过上限的块、恰好等于上限的块、
// 保留口号越界与空出参；失败时范围字段留在 0，调用方据此一笔内存都不写。
void
TestPostClean (void)
{
  RKG_DISP_POST_CLEAN Clean;

  Section("DSP-BOOT-HAND post cleanup");

  // ---- 两份板上原文的几何：两个口各算一遍，除了窗口号其余相同 ----
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_OK && Clean.RowBytes == 7680u &&
        Clean.Pitch == 7680u && Clean.Rows == 1080u && Clean.Bytes == 8294400ull &&
        Clean.Window == RKG_DISP_WIN_ESMART2,
        "board receipt (1920x1080 pitch 7680), keep port 0: 8 294 400 bytes over 1080 rows, esmart2 (window 8)");
  Check(RkgDispCalcPostClean(1u, RKG_DISP_WIN_ESMART0, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_OK && Clean.RowBytes == 7680u &&
        Clean.Rows == 1080u && Clean.Bytes == 8294400ull && Clean.Window == RKG_DISP_WIN_ESMART0,
        "board fallback (1920x1080 pitch 7680), keep port 1: same range, esmart0 (window 2)");
  // 行距大于宽 × 4 时整块仍按行距算（多出来的字节也在同一个映射里，但不清），每行只写宽 × 4。
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 1280u, 720u, 5632u, &Clean) == RKG_DISP_POST_CLEAN_OK && Clean.RowBytes == 5120u &&
        Clean.Bytes == 4055040ull,
        "pitch larger than width x 4 (1280x720 pitch 5632): the block follows the pitch, the row write follows the width");

  // ---- 不合规的几何：宽 0、高 0、行距短于一行 ----
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 0u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_BAD_GEOM && Clean.Bytes == 0ull,
        "width 0: no picture to clear, nothing planned");
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 1920u, 0u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_BAD_GEOM && Clean.Rows == 0u,
        "height 0: no picture to clear, nothing planned");
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 1920u, 1080u, 7676u, &Clean) == RKG_DISP_POST_CLEAN_BAD_PITCH,
        "pitch 7676 < 1920 x 4: one row of 32-bit pixels does not fit");
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 1920u, 1080u, 0u, &Clean) == RKG_DISP_POST_CLEAN_BAD_PITCH, "pitch 0: rejected");

  // ---- 上限：恰好 256 MiB 受理，多一行就拒绝 ----
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 4096u, 16384u, 16384u, &Clean) == RKG_DISP_POST_CLEAN_OK &&
        Clean.Bytes == RKG_DISP_POST_CLEAN_MAX,
        "4096x16384 pitch 16384 = 268 435 456 bytes: exactly at the 256 MiB bound, accepted");
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 4096u, 16385u, 16384u, &Clean) == RKG_DISP_POST_CLEAN_TOO_BIG && Clean.Bytes == 0ull,
        "one row more than 256 MiB: rejected, no range left behind");

  // ---- 入参：保留口号越界、出参为空 ----
  Check(RkgDispCalcPostClean(2u, RKG_DISP_WIN_ESMART0, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_BAD_ARG,
        "keep port 2: this driver has ports 0 and 1 only");
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 1920u, 1080u, 7680u, NULL) == RKG_DISP_POST_CLEAN_BAD_ARG, "null output: bad argument");

  // ---- 保留口的窗口取该口当前的桌面窗口，使能位按类别 ----
  // DeskCluster bit1 = 1 时第二个口的桌面是 CLUSTER1（RkgDispCreate 按它填 DeskWin[1]）：打开的是 CLUSTER1 的 WIN_CTRL0，
  // 不是 ESMART0 的 REGION0_CTRL（改前固定 ESMART0）。
  Check(RkgDispCalcPostClean(1u, RKG_DISP_WIN_CLUSTER1, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_OK &&
        Clean.Window == RKG_DISP_WIN_CLUSTER1 && Clean.EnOff == 0x1200u + RKG_DISP_MPO_CL_CTRL0_OFF,
        "DeskCluster bit1 = 1, keep port 1: cluster1 (window 1), enable bit in win_ctrl0 @0x%04x", Clean.EnOff);
  Check(RkgDispCalcPostClean(1u, RKG_DISP_WIN_ESMART0, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_OK &&
        Clean.EnOff == 0x1800u + RKG_DISP_WIN_REGION0_CTRL_OFF,
        "DeskCluster bit1 = 0, keep port 1: esmart0, enable bit in region0_ctrl @0x%04x", Clean.EnOff);
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_ESMART2, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_OK &&
        Clean.EnOff == 0x1C00u + RKG_DISP_WIN_REGION0_CTRL_OFF, "keep port 0: esmart2 region0_ctrl @0x%04x", Clean.EnOff);
  Check(RkgDispCalcPostClean(0u, RKG_DISP_WIN_CLUSTER2, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_OK &&
        Clean.Window == RKG_DISP_WIN_CLUSTER2 && Clean.EnOff == 0x1400u + RKG_DISP_MPO_CL_CTRL0_OFF,
        "keep port 0 with a cluster2 record: cluster2 win_ctrl0 @0x%04x", Clean.EnOff);
  Check(RkgDispCalcPostClean(1u, 4u, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_BAD_ARG && Clean.EnOff == 0u &&
        RkgDispCalcPostClean(1u, 0xFFFFFFFFu, 1920u, 1080u, 7680u, &Clean) == RKG_DISP_POST_CLEAN_BAD_ARG,
        "desk window 4 / 0xffffffff not in the window table: bad argument, nothing planned");

  // ---- 蓝屏钉住线性口：写回的是读回的 MST，写进本口当前桌面窗口，再写本口 CFG_DONE ----
  // 布局 0 是线性（RKG_DISP_LAYOUT_LINEAR）。软件记录（Src[].ScanPa）是 0xE8000000、影子里那一笔未生效的翻页是 0xE9000000、读回是 0xE8800000：钉住只用读回。
  {
    RKG_DISP_BASE_WRITE Pin[3];                  // AFBC 三笔是写表的最大笔数
    uint32_t            N;

    memset(Pin, 0, sizeof(Pin));
    N = RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, 0u, 0xE8800000ull,
                                        Pin, 3u);
    Check(N == 2u && Pin[0].Off == 0x1200u + RKG_DISP_MPO_CL_YRGB_MST_OFF && Pin[0].Val == 0xE8800000u &&
          Pin[1].Off == RKG_DISP_VOP2_CFG_DONE && Pin[1].Val == RkgDispPortHw[RKG_DISP_PORT1].CfgDone,
          "bugcheck pin, port 1 on cluster1 (DeskCluster bit1 = 1): mst @0x%04x = 0x%08x, then port 1 cfg_done 0x%08x",
          Pin[0].Off, Pin[0].Val, Pin[1].Val);
    N = RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 0u, 0xE8800000ull,
                                        Pin, 3u);
    Check(N == 2u && Pin[0].Off == RkgDispCalcDeskMstOff(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2) &&
          Pin[1].Val == RkgDispPortHw[RKG_DISP_PORT0].CfgDone,
          "bugcheck pin, port 0 on esmart2: mst @0x%04x, port 0 cfg_done", Pin[0].Off);
    Check(RkgDispCalcBaseWriteTableLayout(RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, 0u, 0u, Pin,
                                          3u) == 0u,
          "bugcheck pin with a readback of 0 (port not taken over): nothing written");
  }
}

// D61：第二个口待机回执的处置：关之前已在待机、待机确认、没确认再关一次确认、再关一次仍没确认四种。
// 回执与 dsp_ctrl 原样取板上那一行 `W disp.vop2: port 1 standby NOT confirmed: int_raw 0x000002af after the clear ->
// 0x000002af (dsp_hold_valid), polls 8 106 ms, dsp_ctrl now 0x8000000f`：
// bit6（dsp_hold_valid）没置上，而 bit31（standby）已置上
// ——第二个口在待机，但"当前帧结束生效"的回执没来。判定调驱动里的 RkgDispCalcPort1HoldAction（dispout_calc.c 末尾）。
void
TestPort1StandbySettle (void)
{
  unsigned BoardRaw = 0x000002afu;       // 板上那一行的 int_raw（清之后仍同一值）
  unsigned BoardCtrl = 0x8000000fu;      // 板上那一行的 dsp_ctrl：bit31 standby 置上
  unsigned HeldRaw = 0x000002efu;        // 同一位置把 bit6 置上：回执到了
  uint32_t BoardHeld;                    // 关之后读到的回执：板上是 0
  uint32_t BoardStandby;                 // 关之前 DSP_CTRL 的待机位：板上这一行是 1

  Section("DSP-BOOT-HAND port 1 standby hold");

  BoardHeld = ((BoardRaw & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0u) ? 1u : 0u;
  BoardStandby = ((BoardCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0u) ? 1u : 0u;

  // ---- 板上原文的两个取值：回执位是 bit6，dsp_ctrl 的 standby 位是 bit31 ----
  Check(BoardHeld == 0u,
        "board int_raw 0x000002af: bit6 (dsp_hold_valid) is clear, the standby frame-end hold never arrived");
  Check(BoardStandby == 1u && (HeldRaw & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0u,
        "board dsp_ctrl 0x8000000f: bit31 standby is set; int_raw 0x000002ef: bit6 is the one that decides");
  Check((BoardRaw & RKG_DISP_VOP2_VP_STANDBY) == 0u,
        "the standby bit is not in int_raw: reading int_raw never reports the standby bit by accident");

  // ---- 第一种：关之前已在待机（板上 dsp_ctrl 的 bit31，或复制标志）：无需回执、不算泄漏 ----
  Check(RkgDispCalcPort1HoldAction(BoardHeld, BoardStandby, 0u) == RKG_DISP_CALC_P1HOLD_ALREADY,
        "board dsp_ctrl 0x8000000f with int_raw 0x000002af: the port was already in standby, no receipt to wait for, "
        "nothing leaked");
  Check(RkgDispCalcPort1HoldAction(1u, 1u, 0u) == RKG_DISP_CALC_P1HOLD_ALREADY,
        "already in standby decides first: a hold bit left over from an earlier standby does not change it");
  Check(RkgDispCalcPort1HoldAction(0u, 1u, 1u) == RKG_DISP_CALC_P1HOLD_ALREADY,
        "already in standby never turns into a retry, even if a second close reported a hold");

  // ---- 第二种：待机确认 ----
  Check(RkgDispCalcPort1HoldAction((HeldRaw & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0u ? 1u : 0u, 0u, 0u) ==
        RKG_DISP_CALC_P1HOLD_NONE,
        "hold confirmed on the first close: no register written, nothing leaked");

  // ---- 第三种：没确认，再关一次确认了 ----
  Check(RkgDispCalcPort1HoldAction(BoardHeld, 0u, 1u) == RKG_DISP_CALC_P1HOLD_RETRIED,
        "board int_raw 0x000002af, then the second close confirms: the scanout segment can be released");

  // ---- 第四种：没确认，再关一次仍没确认 ----
  Check(RkgDispCalcPort1HoldAction(BoardHeld, 0u, 0u) == RKG_DISP_CALC_P1HOLD_LEAK,
        "board int_raw 0x000002af and not in standby before the close, on both closes: the scanout segment is kept "
        "(leaked on purpose)");

  // ---- 回执位与别的位混在一起：其余位全开也不改变判定 ----
  Check(RkgDispCalcPort1HoldAction((0xFFFFFFFFu & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0u ? 1u : 0u, 0u, 0u) ==
        RKG_DISP_CALC_P1HOLD_NONE &&
        RkgDispCalcPort1HoldAction((0u & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0u ? 1u : 0u, 0u, 1u) ==
        RKG_DISP_CALC_P1HOLD_RETRIED,
        "all int_raw bits set decides on bit6 only; int_raw 0 decides on the second close only");
}

// =====================================================================================================================
// DSP-MON-MPWR resume retry：恢复接管失败留下的待重试在门槛为 0 时也有一条路径重做
// =====================================================================================================================
// 子设备电源请求先问 RkgDispCalcChildPowerAction（驱动的 RkgDispChildPower 按返回值执行）。门槛取两个开关经
// RkgDispCalcDisplaySwitch 与 RkgDispCalcPowerPort0Gate 的结果：没写（缺省）为 1，Port0PowerOff 或 FirstPortModeset
// 写 0 为 0。真实输入：开发板实测 Port0PowerOff 为 0 时每次请求的日志 "uid 0 -> D3 recorded, no hardware action
// (Port0PowerOff 0, FirstPortModeset 1: ...)"，即门槛 0、没有待重试时关与开都只记录。
void
TestChildPowerAction (void)
{
  static const struct {
    uint32_t    On;
    uint32_t    Gate;
    uint32_t    Retry;
    uint32_t    Want;
    const char *Name;
  } Rows[] = {
    { 0u, 1u, 0u, RKG_DISP_CHILD_PWR_HW,           "gate 1, D3, no retry: hardware" },
    { 1u, 1u, 0u, RKG_DISP_CHILD_PWR_HW,           "gate 1, D0, no retry: hardware" },
    { 0u, 1u, 1u, RKG_DISP_CHILD_PWR_HW,           "gate 1, D3, retry pending: hardware (the off table is empty)" },
    { 1u, 1u, 1u, RKG_DISP_CHILD_PWR_HW,           "gate 1, D0, retry pending: hardware (the normal wake-up retries)" },
    { 0u, 0u, 0u, RKG_DISP_CHILD_PWR_RECORD,       "gate 0, D3, no retry: recorded (board line)" },
    { 1u, 0u, 0u, RKG_DISP_CHILD_PWR_RECORD,       "gate 0, D0, no retry: recorded (board line)" },
    { 0u, 0u, 1u, RKG_DISP_CHILD_PWR_RECORD,       "gate 0, D3, retry pending: still recorded" },
    { 1u, 0u, 1u, RKG_DISP_CHILD_PWR_RESUME_RETRY, "gate 0, D0, retry pending: the wake-up steps run once" },
    { 1u, 0u, 0xFFFFFFFFu, RKG_DISP_CHILD_PWR_RESUME_RETRY, "gate 0, D0, retry 0xFFFFFFFF: any non-zero value counts" },
    { 2u, 0u, 1u, RKG_DISP_CHILD_PWR_RESUME_RETRY, "gate 0, on 2, retry pending: any non-zero on counts as D0" },
    { 1u, 0xFFFFFFFFu, 0u, RKG_DISP_CHILD_PWR_HW,  "gate 0xFFFFFFFF: any non-zero gate counts as 1" },
  };
  uint32_t PowerDef = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, 0u, 0u);
  uint32_t PowerZero = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, 1u, 0u);
  uint32_t ModesetDef = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_FIRST_PORT_MODESET, 0u, 0u);
  uint32_t ModesetZero = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_FIRST_PORT_MODESET, 1u, 0u);
  uint32_t i;

  Section("DSP-MON-MPWR resume retry");

  for (i = 0u; i < (uint32_t)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    Check(RkgDispCalcChildPowerAction(Rows[i].On, Rows[i].Gate, Rows[i].Retry) == Rows[i].Want, "%s", Rows[i].Name);
  }
  // 接到开关上：Port0PowerOff 写 0（缺省值改为打开之前的缺省配置）时，恢复接管失败之后的 D0 重做，D3 与没有待重试的
  // 请求照旧只记录。
  Check(RkgDispCalcChildPowerAction(1u, RkgDispCalcPowerPort0Gate(PowerZero, ModesetDef), 1u) ==
          RKG_DISP_CHILD_PWR_RESUME_RETRY &&
        RkgDispCalcChildPowerAction(0u, RkgDispCalcPowerPort0Gate(PowerZero, ModesetDef), 1u) ==
          RKG_DISP_CHILD_PWR_RECORD &&
        RkgDispCalcChildPowerAction(1u, RkgDispCalcPowerPort0Gate(PowerZero, ModesetDef), 0u) ==
          RKG_DISP_CHILD_PWR_RECORD &&
        RkgDispCalcChildPowerAction(0u, RkgDispCalcPowerPort0Gate(PowerZero, ModesetDef), 0u) ==
          RKG_DISP_CHILD_PWR_RECORD,
        "Port0PowerOff registry 0: only a D0 with a pending resume retry runs the wake-up steps");
  // 缺省（两个开关都没写）：门槛为 1，待重试不改变处置，正常的 D0 唤醒就是重做。
  Check(RkgDispCalcChildPowerAction(1u, RkgDispCalcPowerPort0Gate(PowerDef, ModesetDef), 1u) == RKG_DISP_CHILD_PWR_HW &&
        RkgDispCalcChildPowerAction(0u, RkgDispCalcPowerPort0Gate(PowerDef, ModesetDef), 1u) == RKG_DISP_CHILD_PWR_HW,
        "default switches: gate 1, the pending retry does not change the action");
  // FirstPortModeset 写 0：门槛为 0。恢复接管在这个配置下不重做第一个口，待重试不会置上；置上时纯函数照样放行，
  // 唤醒步骤表的前提核对再按 FirstPortModeset 为 0 拒绝、一笔不写。
  Check(RkgDispCalcChildPowerAction(1u, RkgDispCalcPowerPort0Gate(PowerDef, ModesetZero), 0u) ==
          RKG_DISP_CHILD_PWR_RECORD,
        "FirstPortModeset registry 0: gate 0, requests are recorded");
  // 重做用的步骤表：恢复接管失败后这一口记着关（F_OFF），端口 0 唤醒统一为核对、点亮尝试、扫描地址。
  {
    uint32_t Steps[RKG_DISP_PWR_STEP_MAX];
    uint32_t N;

    memset(Steps, 0, sizeof(Steps));
    N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, RKG_DISP_PWR_F_OFF, Steps, RKG_DISP_PWR_STEP_MAX);
    Check(N == 3u && Steps[0] == RKG_DISP_PWR_STEP_CHECK && Steps[1] == RKG_DISP_PWR_STEP_PROGRAM &&
          Steps[2] == RKG_DISP_PWR_STEP_SCAN,
          "retry on port 0 power on: check, program, scan (got %u step(s))", N);
    // 重做之后这一口记成开着：再来一次 D0 时步骤表为空，一笔不写。
    N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
    Check(N == 0u, "after the retry the port is recorded on: a second D0 has no step (got %u)", N);
  }
}

// =====================================================================================================================
// DSP-MON-MPWR set timings power：时序提交的 Active 位接到显示器电源
// =====================================================================================================================
// 系统挂上 DxgkDdiSetTimingsFromVidPn 之后，关开显示器按路径给 Active 位。入口对每条路径先问
// RkgDispCalcSetTimingPower 要不要向显示器电源的共用入口提请求，入口再按 RkgDispCalcChildPowerAction 决定做硬件
// 动作还是只记录，硬件动作的步骤取 RkgDispCalcPowerSteps。这里把三个纯函数接起来核对。
// 真实输入（开发板实测的时序提交聚合行，目标 1 在前、目标 0 在后）：
//   关显示器："2 path(s); [0] target 1 update 0 active 0 ...; [1] target 0 update 0 active 0 ..."
//   开显示器："2 path(s); [0] target 1 update 0 active 1 ...; [1] target 0 update 0 active 1 ..."
//   目标 0 离开拓扑："[0] target 1 update 0 active 1 ...; [1] target 0 update 3 active 0 ..."
//   换模式与新增路径：update 2 active 1、update 1 active 1
//   缺省配置的门槛行："Port0PowerOff 1 (default), FirstPortModeset 1 ...: port 0 stops with the display"
//   Port0PowerOff 写 0 的对照行："uid 0 -> D3 recorded, no hardware action (Port0PowerOff 0, FirstPortModeset 1: ...)"
typedef struct _T131_PORT {
  uint32_t Off;        // PortPowerOff[口]
  uint32_t Prev;       // PowerTimingActive[口]
  uint32_t Gate;       // 这个口的门槛
  uint32_t Retry;      // PortResumeRetry[口]
  uint32_t HwOff;      // 走过几遍关停步骤
  uint32_t HwOn;       // 走过几遍唤醒步骤
  uint32_t Recorded;   // 只记录的请求数
} T131_PORT;

// 驱动一侧的接法（RkgDispSetTimingsFromVidPn 的电源一段加 RkgDispPortPowerRequest）：判定、记 PrevActive、按门槛
// 执行。步骤表为空时不算走过一遍。返回本次的动作，*Why 给原因。
static uint32_t
T131Timing (T131_PORT *P, uint32_t Port, uint32_t Update, uint32_t Active, uint32_t Accepted, uint32_t *Why)
{
  RKG_DISP_STPWR_IN  In;
  RKG_DISP_STPWR_OUT Out;
  uint32_t           Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t           On;
  uint32_t           Act;

  In.Update = Update;
  In.Active = Active;
  In.Accepted = Accepted;
  In.PrevActive = P->Prev;
  In.PortOff = P->Off;
  In.Gate = P->Gate;
  In.ResumeRetry = P->Retry;
  memset(&Out, 0xEE, sizeof(Out));
  (void)RkgDispCalcSetTimingPower(&In, &Out);
  P->Prev = Out.NextActive;
  if (Why != NULL) {
    *Why = Out.Why;
  }
  if (Out.Action == RKG_DISP_STPWR_NONE) {
    return Out.Action;
  }
  On = (Out.Action == RKG_DISP_STPWR_ON) ? 1u : 0u;
  Act = RkgDispCalcChildPowerAction(On, P->Gate, P->Retry);
  if (Act == RKG_DISP_CHILD_PWR_RECORD) {
    P->Recorded++;
    return Out.Action;
  }
  if (RkgDispCalcPowerSteps(Port, On, (P->Off != 0u) ? RKG_DISP_PWR_F_OFF : 0u, Steps,
                            RKG_DISP_PWR_STEP_MAX) != 0u) {
    if (On != 0u) {
      P->HwOn++;
    } else {
      P->HwOff++;
    }
  }
  P->Off = (On != 0u) ? 0u : 1u;
  P->Retry = (On != 0u) ? 0u : P->Retry;
  return Out.Action;
}

// 子设备电源请求经同一个入口：门槛、步骤表与状态记录都是同一份。
static void
T131Child (T131_PORT *P, uint32_t Port, uint32_t On)
{
  uint32_t Steps[RKG_DISP_PWR_STEP_MAX];

  if (RkgDispCalcChildPowerAction(On, P->Gate, P->Retry) == RKG_DISP_CHILD_PWR_RECORD) {
    P->Recorded++;
    return;
  }
  if (RkgDispCalcPowerSteps(Port, On, (P->Off != 0u) ? RKG_DISP_PWR_F_OFF : 0u, Steps,
                            RKG_DISP_PWR_STEP_MAX) != 0u) {
    if (On != 0u) {
      P->HwOn++;
    } else {
      P->HwOff++;
    }
  }
  P->Off = (On != 0u) ? 0u : 1u;
}

static void
T131Init (T131_PORT *P, uint32_t Gate)
{
  memset(P, 0, sizeof(*P));
  P->Prev = 1u;        // 驱动启动时口在出图
  P->Gate = Gate;
}

void
TestSetTimingPower (void)
{
  uint32_t           PowerDef = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, 0u, 0u);
  uint32_t           PowerZero = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_PORT0_POWER_OFF, 1u, 0u);
  uint32_t           ModesetDef = RkgDispCalcDisplaySwitch(RKG_DISP_DEF_FIRST_PORT_MODESET, 0u, 0u);
  uint32_t           GateDef = RkgDispCalcPowerPort0Gate(PowerDef, ModesetDef);
  uint32_t           GateZero = RkgDispCalcPowerPort0Gate(PowerZero, ModesetDef);
  uint32_t           Steps[RKG_DISP_PWR_STEP_MAX];
  T131_PORT          P0;
  T131_PORT          P1;
  RKG_DISP_STPWR_IN  In;
  RKG_DISP_STPWR_OUT Out;
  uint32_t           Why = 99u;
  uint32_t           A0;
  uint32_t           A1;
  uint32_t           N;
  uint32_t           i;

  Section("DSP-MON-MPWR set timings power");

  Check(GateDef == 1u && GateZero == 0u, "gates: default switches 1 (board line 'port 0 stops with the display'), "
        "Port0PowerOff registry 0 gives 0");

  // 目标 2 的记录-only 判定：时序 Active 0 或子设备明确在 D1/D2/D3 时不写硬件；Unspecified/D0 与未知值不拦。
  Check(RkgDispCalcDpCommitRecordOnly(0u, RKG_DISP_DEVPOWER_D0) == 1u &&
        RkgDispCalcDpCommitRecordOnly(1u, RKG_DISP_DEVPOWER_D1) == 1u &&
        RkgDispCalcDpCommitRecordOnly(1u, 3u) == 1u &&
        RkgDispCalcDpCommitRecordOnly(1u, RKG_DISP_DEVPOWER_D3) == 1u &&
        RkgDispCalcDpCommitRecordOnly(1u, RKG_DISP_DEVPOWER_D0) == 0u &&
        RkgDispCalcDpCommitRecordOnly(1u, 0u) == 0u && RkgDispCalcDpCommitRecordOnly(1u, 99u) == 0u,
        "target 2 record-only gate: timing active 0 or child D1/D2/D3; unspecified, D0 and unknown states do not gate");

  // 目标 2 的 D0/reset 重放门：同一组电源语义，另加连接态与已记录模式。D1/D2/D3 拦住恢复；Unspecified/D0
  // 与未知值仍按可恢复，避免系统尚未报告子设备电源态时把首次点亮误挡掉。
  Check(RkgDispCalcDpPowerRestoreAllowed(1u, 148500u, RKG_DISP_DEVPOWER_D0, 1u) == 1u &&
        RkgDispCalcDpPowerRestoreAllowed(1u, 148500u, 0u, 1u) == 1u &&
        RkgDispCalcDpPowerRestoreAllowed(1u, 148500u, 99u, 1u) == 1u &&
        RkgDispCalcDpPowerRestoreAllowed(0u, 148500u, RKG_DISP_DEVPOWER_D0, 1u) == 0u &&
        RkgDispCalcDpPowerRestoreAllowed(1u, 0u, RKG_DISP_DEVPOWER_D0, 1u) == 0u &&
        RkgDispCalcDpPowerRestoreAllowed(1u, 148500u, RKG_DISP_DEVPOWER_D1, 1u) == 0u &&
        RkgDispCalcDpPowerRestoreAllowed(1u, 148500u, 3u, 1u) == 0u &&
        RkgDispCalcDpPowerRestoreAllowed(1u, 148500u, RKG_DISP_DEVPOWER_D3, 1u) == 0u &&
        RkgDispCalcDpPowerRestoreAllowed(1u, 148500u, RKG_DISP_DEVPOWER_D0, 0u) == 0u,
        "target 2 power restore gate: connected + recorded mode + child not D1/D2/D3 + timing active");

  // ---- 开发板实测：关显示器，两条路径、更新类型 0、Active 0 ----
  T131Init(&P0, GateDef);
  T131Init(&P1, 1u);
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 0u, 1u, &Why);
  Check(A1 == RKG_DISP_STPWR_OFF && Why == RKG_DISP_STPWR_WHY_EDGE && P1.Off == 1u && P1.HwOff == 1u && P1.Prev == 0u,
        "board off line, [0] target 1 update 0 active 0: off request, the port sequence runs once");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_OFF && Why == RKG_DISP_STPWR_WHY_EDGE && P0.Off == 1u && P0.HwOff == 1u && P0.Prev == 0u &&
        P0.Recorded == 0u,
        "board off line, [1] target 0 update 0 active 0, default gate: off request, hardware action");
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(N == 6u && Steps[0] == RKG_DISP_PWR_STEP_CHECK && Steps[1] == RKG_DISP_PWR_STEP_AVMUTE_ON &&
        Steps[2] == RKG_DISP_PWR_STEP_LINK_OFF && Steps[3] == RKG_DISP_PWR_STEP_LAYER_OFF &&
        Steps[4] == RKG_DISP_PWR_STEP_VP_OFF && Steps[5] == RKG_DISP_PWR_STEP_PHY_OFF,
        "port 0 off table: check, avmute on, link off, layer off, vp off, phy off (one disp.power line per step on the board; got "
        "%u)", N);
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT1, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(N == 6u && Steps[0] == RKG_DISP_PWR_STEP_AVMUTE_ON && Steps[1] == RKG_DISP_PWR_STEP_LINK_OFF &&
        Steps[4] == RKG_DISP_PWR_STEP_PHY_OFF,
        "port 1 off table: six steps, avmute on first, then link off (got %u)", N);

  // 同一个关请求重复到达（系统在显示器关着期间再提交 Active 0）：不再走序列。
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 0u, 1u, &Why);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, NULL);
  Check(A1 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_SAME && A0 == RKG_DISP_STPWR_NONE && P0.HwOff == 1u &&
        P1.HwOff == 1u, "the same off commit again: no request, the off sequence still ran once per port");
  // 关着期间换模式的提交（更新类型 2、Active 仍为 0）：同样不提请求。
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 2u, 0u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_SAME && P0.Off == 1u,
        "update 2 active 0 while off: no request, the port stays off");

  // ---- 开发板实测：开显示器，同样两条路径、Active 1 ----
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 1u, 1u, &Why);
  Check(A1 == RKG_DISP_STPWR_ON && Why == RKG_DISP_STPWR_WHY_EDGE && P1.Off == 0u && P1.HwOn == 1u && P1.Prev == 1u,
        "board on line, [0] target 1 update 0 active 1: on request, the wake-up runs once");
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, RKG_DISP_PWR_F_OFF, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(N == 3u && Steps[0] == RKG_DISP_PWR_STEP_CHECK && Steps[1] == RKG_DISP_PWR_STEP_PROGRAM &&
        Steps[2] == RKG_DISP_PWR_STEP_SCAN,
        "port 0 on table while recorded off: check, program, scan (the mode set runs although the timing is "
        "unchanged; got %u)", N);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_ON && Why == RKG_DISP_STPWR_WHY_EDGE && P0.Off == 0u && P0.HwOn == 1u && P0.Prev == 1u,
        "board on line, [1] target 0 update 0 active 1: on request, hardware action");
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 1u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A1 == RKG_DISP_STPWR_NONE && A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_SAME && P0.HwOn == 1u &&
        P1.HwOn == 1u, "the same on commit again: no request, the wake-up still ran once per port");
  // 开发板实测的其余组合：换模式（更新类型 2）与新增路径（更新类型 1），Active 1，口开着。
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 2u, 1u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 1u, 1u, 1u, NULL);
  Check(A1 == RKG_DISP_STPWR_NONE && A0 == RKG_DISP_STPWR_NONE && P0.HwOn == 1u && P1.HwOn == 1u && P0.HwOff == 1u,
        "board lines update 2 active 1 and update 1 active 1 on a lit port: no request");

  // ---- 只有一个目标变化 ----
  T131Init(&P0, GateDef);
  T131Init(&P1, 1u);
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 1u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, NULL);
  Check(A1 == RKG_DISP_STPWR_NONE && A0 == RKG_DISP_STPWR_OFF && P1.Off == 0u && P0.Off == 1u && P1.HwOff == 0u,
        "target 1 stays active 1, target 0 goes 1 -> 0: only port 0 stops");
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 0u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, NULL);
  Check(A1 == RKG_DISP_STPWR_OFF && A0 == RKG_DISP_STPWR_ON && P1.Off == 1u && P0.Off == 0u && P0.HwOn == 1u &&
        P1.HwOn == 0u, "target 1 goes 1 -> 0 while target 0 goes 0 -> 1: port 1 stops, port 0 wakes");

  // ---- Port0PowerOff 为 0：第一个口只记录，第二个口照常关 ----
  T131Init(&P0, GateZero);
  T131Init(&P1, 1u);
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 0u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, &Why);
  Check(A1 == RKG_DISP_STPWR_OFF && P1.Off == 1u && A0 == RKG_DISP_STPWR_OFF && Why == RKG_DISP_STPWR_WHY_EDGE &&
        P0.Off == 0u && P0.HwOff == 0u && P0.Recorded == 1u,
        "Port0PowerOff 0, board off line: port 1 stops, port 0 is recorded once with no hardware action");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_GATE_QUIET && P0.Recorded == 1u,
        "Port0PowerOff 0, the same off commit again: no second recorded line");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_ON && Why == RKG_DISP_STPWR_WHY_EDGE && P0.Off == 0u && P0.HwOn == 0u && P0.Recorded == 2u,
        "Port0PowerOff 0, board on line: recorded once, no hardware action");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_SAME && P0.Recorded == 2u,
        "Port0PowerOff 0, the same on commit again: nothing");
  // 门槛为 0 而恢复接管留下待重试：Active 没变也提"开"，入口放行重做一次；没有待重试时不提。
  P0.Off = 1u;
  P0.Retry = 1u;
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_ON && Why == RKG_DISP_STPWR_WHY_LEVEL && P0.Off == 0u && P0.HwOn == 1u && P0.Retry == 0u,
        "Port0PowerOff 0 with a pending resume retry: the wake-up steps run once");
  P0.Off = 1u;
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_GATE_QUIET && P0.HwOn == 1u,
        "Port0PowerOff 0, recorded off without a retry and active unchanged: no request");

  // ---- 路径被移除：拓扑变化，不是关显示器 ----
  T131Init(&P0, GateDef);
  T131Init(&P1, 1u);
  A1 = T131Timing(&P1, RKG_DISP_PORT1, 0u, 1u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 3u, 0u, 1u, &Why);
  Check(A1 == RKG_DISP_STPWR_NONE && A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_REMOVED && P0.Off == 0u &&
        P0.HwOff == 0u && P0.Prev == 1u,
        "board line target 0 update 3 active 0: no off sequence, the recorded active stays 1");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 1u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_SAME && P0.HwOn == 0u,
        "the path comes back (update 1 active 1) on a lit port: no wake-up sequence");
  // 口关着时路径被移除：仍不提请求，口留在关着；路径带着 Active 1 回来时唤醒，带着 Active 0 回来时不动。
  (void)T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 3u, 0u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_REMOVED && P0.Off == 1u && P0.HwOff == 1u,
        "removed while the port is off: no second off sequence, the port stays off");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 1u, 0u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_SAME && P0.Off == 1u,
        "added back with active 0 while off: stays off");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 1u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_ON && P0.Off == 0u && P0.HwOn == 1u, "added back with active 1 while off: wakes once");
  // 移除的路径带 Active 1（SDK 没有禁止的组合）：同样不提请求。
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 3u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_REMOVED, "update 3 active 1: no request");
  // 口开着、路径新增时就是 Active 0：按关处理（Active 的含义是主机不应输出信号）。
  T131Init(&P0, GateDef);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 1u, 0u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_OFF && Why == RKG_DISP_STPWR_WHY_EDGE && P0.Off == 1u,
        "update 1 active 0 on a lit port: off request");

  // ---- 两个入口先后到达同一个口 ----
  T131Init(&P0, GateDef);
  (void)T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, NULL);
  T131Child(&P0, RKG_DISP_PORT0, 0u);
  Check(P0.Off == 1u && P0.HwOff == 1u, "timing off, then child D3: the off sequence ran once");
  T131Child(&P0, RKG_DISP_PORT0, 1u);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_SAME && P0.Off == 0u && P0.HwOn == 1u,
        "child D0, then timing active 1: the wake-up ran once");
  // 子设备请求把口的状态取成与 Active 不符：下一次时序提交按电平对回来。
  (void)T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, NULL);
  T131Child(&P0, RKG_DISP_PORT0, 1u);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_OFF && Why == RKG_DISP_STPWR_WHY_LEVEL && P0.Off == 1u && P0.HwOff == 3u,
        "timing off, child D0, timing active 0 again: off request by level");
  (void)T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, NULL);
  T131Child(&P0, RKG_DISP_PORT0, 0u);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, &Why);
  Check(A0 == RKG_DISP_STPWR_ON && Why == RKG_DISP_STPWR_WHY_LEVEL && P0.Off == 0u,
        "timing on, child D3, timing active 1 again: on request by level");
  // 任意交替 64 次：每次请求之后口的状态等于最后一次请求的方向，序列次数不超过状态变化的次数。
  {
    uint32_t Changes = 0u;
    uint32_t Bad = 0u;
    uint32_t Seed = 0x1234567u;

    T131Init(&P0, GateDef);
    for (i = 0u; i < 64u; i++) {
      uint32_t Was = P0.Off;
      uint32_t On;

      Seed = Seed * 1664525u + 1013904223u;
      On = (Seed >> 16) & 1u;
      if (((Seed >> 20) & 1u) != 0u) {
        T131Child(&P0, RKG_DISP_PORT0, On);
      } else {
        (void)T131Timing(&P0, RKG_DISP_PORT0, 0u, On, 1u, NULL);
      }
      Changes += (P0.Off != Was) ? 1u : 0u;
      Bad += (P0.Off != ((On != 0u) ? 0u : 1u)) ? 1u : 0u;
    }
    Check(Bad == 0u && P0.HwOff + P0.HwOn == Changes && Changes != 0u,
          "64 mixed requests from both sources: the port follows the last request, %u sequence(s) for %u state "
          "change(s)", P0.HwOff + P0.HwOn, Changes);
  }

  // ---- 没被收下的路径：提交失败或色彩空间不支持 ----
  T131Init(&P0, GateDef);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 0u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_NOT_ACCEPTED && P0.Off == 0u && P0.Prev == 1u,
        "active 0 on a path that was not accepted: display power untouched, the recorded active stays 1");
  (void)T131Timing(&P0, RKG_DISP_PORT0, 0u, 0u, 1u, NULL);
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 0u, &Why);
  Check(A0 == RKG_DISP_STPWR_NONE && Why == RKG_DISP_STPWR_WHY_NOT_ACCEPTED && P0.Off == 1u && P0.Prev == 0u,
        "active 1 on a path that was not accepted: the port stays off, the next accepted active 1 wakes it");
  A0 = T131Timing(&P0, RKG_DISP_PORT0, 0u, 1u, 1u, NULL);
  Check(A0 == RKG_DISP_STPWR_ON && P0.Off == 0u, "the accepted active 1 after it: wakes");

  // ---- 每个字段的全部取值与边界 ----
  // 更新类型 0～3 各输入一遍（3 以外都按未移除）；Active 是 1 位的字段，非 0 一律按 1。
  for (i = 0u; i < 4u; i++) {
    memset(&In, 0, sizeof(In));
    In.Update = i;
    In.Active = 0u;
    In.Accepted = 1u;
    In.PrevActive = 1u;
    In.Gate = 1u;
    Check(RkgDispCalcSetTimingPower(&In, &Out) == ((i == 3u) ? RKG_DISP_STPWR_NONE : RKG_DISP_STPWR_OFF) &&
          Out.NextActive == ((i == 3u) ? 1u : 0u),
          "update %u active 0 on a lit port: %s", i, (i == 3u) ? "no request" : "off request");
  }
  memset(&In, 0, sizeof(In));
  In.Active = 0xFFFFFFFFu;
  In.Accepted = 1u;
  In.PrevActive = 0u;
  In.PortOff = 0xFFFFFFFFu;
  In.Gate = 0xFFFFFFFFu;
  Check(RkgDispCalcSetTimingPower(&In, &Out) == RKG_DISP_STPWR_ON && Out.Why == RKG_DISP_STPWR_WHY_EDGE &&
        Out.NextActive == 1u, "non-zero values count as 1 (active, port off, gate)");
  In.PrevActive = 2u;
  Check(RkgDispCalcSetTimingPower(&In, &Out) == RKG_DISP_STPWR_ON && Out.Why == RKG_DISP_STPWR_WHY_LEVEL,
        "previous active 2 counts as 1: on request by level");
  memset(&Out, 0xEE, sizeof(Out));
  Check(RkgDispCalcSetTimingPower(NULL, &Out) == RKG_DISP_STPWR_NONE && Out.Action == RKG_DISP_STPWR_NONE &&
        Out.Why == RKG_DISP_STPWR_WHY_NOT_ACCEPTED && Out.NextActive == 1u, "no input: no request");
  Check(RkgDispCalcSetTimingPower(&In, NULL) == RKG_DISP_STPWR_ON, "no output block: the action is still returned");
  for (i = 0u; i < RKG_DISP_STPWR_WHY_COUNT; i++) {
    Check(strcmp(RkgDispCalcSetTimingPowerWhyName(i), "unknown") != 0, "reason %u has a name: %s", i,
          RkgDispCalcSetTimingPowerWhyName(i));
  }
  Check(strcmp(RkgDispCalcSetTimingPowerWhyName(RKG_DISP_STPWR_WHY_COUNT), "unknown") == 0 &&
        strcmp(RkgDispCalcSetTimingPowerWhyName(0xFFFFFFFFu), "unknown") == 0, "reasons outside the table print unknown");
}

// =====================================================================================================================
// DSP-MON-MPWR retry thread：10 秒重写回线程在垂直同步中断被屏蔽时不按计数判没有出帧
// =====================================================================================================================
// 真实输入：IrqEnable 镜像取开发板实测的四种 0x00、0x20、0x40、0x60（系统关着 CRTC_VSYNC 时是 0x00，第二个口
// 点亮时多 0x40）；INT_RAW 取开发板实测的两个读数 0x000002AF 与 0x000002EF（都含 FS_FIELD 位 0x20）。
void
TestPort0RetryVerdict (void)
{
  static const uint32_t kMirror[] = { 0x00u, 0x20u, 0x40u, 0x60u };
  uint32_t i;

  Section("DSP-MON-MPWR retry thread");

  // 计数涨了：不论镜像，都是在出帧。
  for (i = 0u; i < 4u; i++) {
    Check(RkgDispCalcPort0RetryFirst(600u, kMirror[i]) == RKG_DISP_P0RETRY_ALIVE_VSYNC &&
          RkgDispCalcPort0RetryFirst(1u, kMirror[i]) == RKG_DISP_P0RETRY_ALIVE_VSYNC,
          "vsync count moved, IrqEnable 0x%02x: frames are going out", kMirror[i]);
  }
  // 计数没涨：镜像里有 FS_FIELD（0x20、0x60）时确实没有帧开始；没有（0x00、0x40）时计数来源不可用，要看 INT_RAW。
  Check(RkgDispCalcPort0RetryFirst(0u, 0x20u) == RKG_DISP_P0RETRY_DEAD &&
        RkgDispCalcPort0RetryFirst(0u, 0x60u) == RKG_DISP_P0RETRY_DEAD,
        "count unchanged, IrqEnable 0x20 / 0x60 (CRTC_VSYNC on): no frame, write back again");
  Check(RkgDispCalcPort0RetryFirst(0u, 0x00u) == RKG_DISP_P0RETRY_PROBE &&
        RkgDispCalcPort0RetryFirst(0u, 0x40u) == RKG_DISP_P0RETRY_PROBE,
        "count unchanged, IrqEnable 0x00 / 0x40 (CRTC_VSYNC off): the count is no evidence, probe int_raw");
  Check(RkgDispCalcPort0RetryFirst(0u, 0x7Du) == RKG_DISP_P0RETRY_DEAD &&
        RkgDispCalcPort0RetryFirst(0u, 0xFFFFFFFFu) == RKG_DISP_P0RETRY_DEAD &&
        RkgDispCalcPort0RetryFirst(0u, 0xFFFFFFDFu) == RKG_DISP_P0RETRY_PROBE,
        "only the FS_FIELD bit of the mirror decides (0x7D, 0xFFFFFFFF dead; 0xFFFFFFDF probe)");
  Check(RkgDispCalcPort0RetryFirst(0xFFFFFFFFFFFFFFFFull, 0x00u) == RKG_DISP_P0RETRY_ALIVE_VSYNC,
        "a wrapped 64-bit delta still counts as moved");

  // 观察窗口之后：INT_RAW 的 FS_FIELD 置位就是在出帧（开发板实测的两个读数都含它）。
  Check(RkgDispCalcPort0RetryProbe(0u, 0x000002AFu) == RKG_DISP_P0RETRY_ALIVE_RAW &&
        RkgDispCalcPort0RetryProbe(0u, 0x000002EFu) == RKG_DISP_P0RETRY_ALIVE_RAW &&
        RkgDispCalcPort0RetryProbe(0u, 0x00000020u) == RKG_DISP_P0RETRY_ALIVE_RAW,
        "probe: int_raw 0x2AF / 0x2EF (board) / 0x20 has FS_FIELD: frames are going out");
  // FS_FIELD 没置位：其它位（帧开始 0x01、行标志、欠载 0x10、待机回执 0x40）不算出帧的证据。
  Check(RkgDispCalcPort0RetryProbe(0u, 0x00000000u) == RKG_DISP_P0RETRY_DEAD &&
        RkgDispCalcPort0RetryProbe(0u, 0x0000028Fu) == RKG_DISP_P0RETRY_DEAD &&
        RkgDispCalcPort0RetryProbe(0u, 0x00000040u) == RKG_DISP_P0RETRY_DEAD &&
        RkgDispCalcPort0RetryProbe(0u, 0xFFFFFFDFu) == RKG_DISP_P0RETRY_DEAD,
        "probe: int_raw without FS_FIELD (0, 0x28F, 0x40, 0xFFFFFFDF): no frame, write back again");
  // 观察期间系统打开了 CRTC_VSYNC：中断服务例程清掉 INT_RAW 并累加计数，计数先看。
  Check(RkgDispCalcPort0RetryProbe(3u, 0x00000000u) == RKG_DISP_P0RETRY_ALIVE_VSYNC &&
        RkgDispCalcPort0RetryProbe(3u, 0x000002AFu) == RKG_DISP_P0RETRY_ALIVE_VSYNC,
        "probe: the count moved during the window (the isr cleared int_raw): frames are going out");
  // 观察窗口至少覆盖最低刷新率（24 Hz，一帧约 42 ms）的两帧。
  Check(RKG_DISP_P0RETRY_PROBE_MS >= 2u * 42u, "probe window %u ms covers two frames at 24 hz",
        (unsigned)RKG_DISP_P0RETRY_PROBE_MS);
}

// =====================================================================================================================
// DSP-MON-MPWR color：第一个口关着时系统送来的颜色表只缓存；唤醒末尾 Gamma 表与 3D 表分开补做
// =====================================================================================================================
// 真实输入：开发板实测的关停日志 "phy0 init/cmn/lane resets asserted, vp2 and esmart2 untouched"，即第一个口关着时
// PortPowerOff[0] 为 1、VP2 的待机位为 0；第二个口关停时 VP1 进待机（待机位 1、PortPowerOff[1] 为 1）。
void
TestPowerColor (void)
{
  RKG_DISP_TGT_GAMMA_PLAN Plan;
  uint32_t                State;

  Section("DSP-MON-MPWR color");

  Check(RkgDispCalcColorPortState(0u, 0u) == RKG_DISP_COLOR_PORT_LIVE, "not in standby, powered on: live");
  Check(RkgDispCalcColorPortState(0u, 1u) == RKG_DISP_COLOR_PORT_NO_CLOCK,
        "board state of port 0 while the display is off (vp2 not in standby, PortPowerOff 1): no pixel clock");
  Check(RkgDispCalcColorPortState(1u, 1u) == RKG_DISP_COLOR_PORT_STANDBY,
        "board state of port 1 while the display is off (vp1 in standby, PortPowerOff 1): standby wins");
  Check(RkgDispCalcColorPortState(1u, 0u) == RKG_DISP_COLOR_PORT_STANDBY, "standby, powered on (clone mode): standby");
  Check(RkgDispCalcColorPortState(0u, 0xFFFFFFFFu) == RKG_DISP_COLOR_PORT_NO_CLOCK &&
        RkgDispCalcColorPortState(0x80000000u, 0u) == RKG_DISP_COLOR_PORT_STANDBY,
        "any non-zero value counts for both inputs");

  // 接到按目标的处置上：口没有像素时钟时按"只存不装"，与待机同一格；在出帧时照常装。恒等斜坡仍是关表。
  State = RkgDispCalcColorPortState(0u, 1u);
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgDispCalcTgtGammaPlan(0u, 1u, (State != RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u, 1u, 0u, 0u, 1u, &Plan) ==
          RKG_DISP_TGT_GAMMA_OK && Plan.Action == RKG_DISP_TGT_GAMMA_ACT_STORE &&
        Plan.Why == RKG_DISP_TGT_GAMMA_WHY_STANDBY,
        "target 0 ramp while port 0 has no pixel clock: store only (action %u why %u)", Plan.Action, Plan.Why);
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgDispCalcTgtGammaPlan(0u, 1u, (State != RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u, 1u, 0u, 1u, 1u, &Plan) ==
          RKG_DISP_TGT_GAMMA_OK && Plan.Action == RKG_DISP_TGT_GAMMA_ACT_STORE,
        "target 0 type 4 matrix while port 0 has no pixel clock: store only (action %u)", Plan.Action);
  State = RkgDispCalcColorPortState(0u, 0u);
  memset(&Plan, 0, sizeof(Plan));
  Check(RkgDispCalcTgtGammaPlan(0u, 1u, (State != RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u, 1u, 0u, 0u, 1u, &Plan) ==
          RKG_DISP_TGT_GAMMA_OK && Plan.Action == RKG_DISP_TGT_GAMMA_ACT_INSTALL,
        "target 0 ramp while port 0 is live: install (action %u)", Plan.Action);

  // 电源恢复的末尾：两样各按自己的装表次数判。
  Check(RkgDispCalcPowerOnColor(5u, 5u, 2u, 2u) == (RKG_DISP_PWRON_COLOR_GAMMA | RKG_DISP_PWRON_COLOR_CTM),
        "neither table was written during the wake-up: both are redone");
  Check(RkgDispCalcPowerOnColor(5u, 5u, 2u, 3u) == RKG_DISP_PWRON_COLOR_GAMMA,
        "the gamma table is not in use, the 3D table was reinstalled by the mode switch event: no second 3D write");
  Check(RkgDispCalcPowerOnColor(5u, 6u, 2u, 2u) == RKG_DISP_PWRON_COLOR_CTM,
        "the gamma table was installed, the 3D table was not written: only the 3D table is redone");
  Check(RkgDispCalcPowerOnColor(5u, 6u, 2u, 3u) == 0u, "both were written during the wake-up: nothing is redone");
  Check(RkgDispCalcPowerOnColor(0u, 0u, 0u, 0u) == (RKG_DISP_PWRON_COLOR_GAMMA | RKG_DISP_PWRON_COLOR_CTM) &&
        RkgDispCalcPowerOnColor(0xFFFFFFFFu, 0u, 0xFFFFFFFFu, 0u) == 0u,
        "zero counts (ColorTransform 0) ask for both, the callee then writes nothing; a wrapped count is a change");
}

// =====================================================================================================================
// DSP-MON-MPWR port 0 link off：第一个口关停加入"关链路"一步，复用统一写入决定与时钟守卫判定
// =====================================================================================================================
// 覆盖四组场景，全部使用开发板实测输入（Pixio/Linkr EDID、SYS_GRF SOC_STATUS1 电平、CMU_STATUS 读数 0x255/0x25a/
// 0x24a/0x26a、594 000 kHz / 148 500 kHz 时钟），同时输入扰码状态枚举之外的未定义取值：
//   1. 第一个口关停步骤表顺序（CHECK → AVMUTE_ON → LINK_OFF → LAYER_OFF → VP_OFF → PHY_OFF），第二个口表不变；
//   2. 扰码状态"开"且显示器声明 SCDC：写源端扰码关（0x960）并写显示器 0x20 = 0x00，逐项核对 hdmi0 白名单偏移；
//   3. 扰码状态"关"，或"未知"而显示器未声明 SCDC：一笔不写；
//   4. 扰码状态"未知"且本口时钟关着：一笔不写、不算失败（对比状态"开"且时钟关着判失败）。
void
TestPort0LinkOff (void)
{
  static const uint32_t kP0OffWant[6] = {
    RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF,
    RKG_DISP_PWR_STEP_LAYER_OFF, RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF
  };
  static const uint32_t kP1OffWant[6] = {
    RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF, RKG_DISP_PWR_STEP_LAYER_OFF,
    RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF, RKG_DISP_PWR_STEP_TXON_OFF
  };
  static const uint32_t kOffFlags[4] = {
    0u, 0x4u, RKG_DISP_PWR_F_LIT, 0x4u | RKG_DISP_PWR_F_LIT
  };
  // 开发板实测的 CMU_STATUS 读数：0x255 三路全开；0x25a（VP 待机后 ipi/vidqp 关，off 位 0x0a）、
  // 0x24a（PHY 锁相而 VP 未出时序）、0x26a（PHY 在复位中，三路全关，off 位 0x2a）。
  static const uint32_t kCmuOn = 0x00000255u;
  static const uint32_t kCmuOff[3] = { 0x0000025au, 0x0000024au, 0x0000026au };
  static const uint32_t kUnknownStates[3] = {
    RKG_DISP_LINK_STATE_UNKNOWN, RKG_DISP_LINK_STATE_COUNT, 0xFFFFFFFFu
  };
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  uint32_t             Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t             N;
  uint32_t             LinkSteps;
  uint32_t             Plan;
  uint32_t             HpdHigh;
  uint32_t             HpdLow;
  uint32_t             State4k;
  uint32_t             State1080;
  uint32_t             Bad;
  uint32_t             I;
  uint32_t             J;

  Section("DSP-MON-MPWR port 0 link off");

  // ---- 1. 第一个口关停步骤表顺序；第二个口表不变 ----
  Bad = 0u;
  for (I = 0u; I < 4u; I++) {
    memset(Steps, 0, sizeof(Steps));
    N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 0u, kOffFlags[I], Steps, RKG_DISP_PWR_STEP_MAX);
    if (!D45Same(Steps, N, kP0OffWant, 6u)) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "port 0 off table (all non-off flag combos): check -> avmute on -> link off -> layer off -> vp off -> phy off (bad %u)",
        Bad);
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(N == 6u && Steps[1] == RKG_DISP_PWR_STEP_AVMUTE_ON && Steps[2] == RKG_DISP_PWR_STEP_LINK_OFF &&
            Steps[3] == RKG_DISP_PWR_STEP_LAYER_OFF && Steps[4] == RKG_DISP_PWR_STEP_VP_OFF &&
            Steps[5] == RKG_DISP_PWR_STEP_PHY_OFF &&
            strcmp(RkgDispCalcPowerStepName(Steps[2]), "link off") == 0,
        "port 0 link off is step 3/6 (after avmute on, before layer off and vp2 standby) and named \"link off\"");
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT1, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(D45Same(Steps, N, kP1OffWant, 6u),
        "port 1 off table is unchanged: avmute on -> link off -> layer off -> vp off -> phy off -> tx_on off (%u step(s))",
        N);

  // 解析开发板实测的两份 EDID（Pixio 声明 SCDC，Linkr 不声明 SCDC）并取端口 0 真实 HPD 电平。
  memset(&Lim, 0, sizeof(Lim));
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  N = 0u;
  Bad = (RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) !=
         RKG_DISP_EDID_OK) ? 1u : 0u;
  N = 0u;
  Bad += (RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N) !=
          RKG_DISP_EDID_OK) ? 1u : 0u;
  HpdHigh = RkgDispCalcHpdLevel(D70_SOC_BOTH, RKG_DISP_PORT0);
  HpdLow = RkgDispCalcHpdLevel(D70_SOC_P0_OUT, RKG_DISP_PORT0);
  State4k = RkgDispCalcLinkStateFromSnapClock(594000u);
  State1080 = RkgDispCalcLinkStateFromSnapClock(148500u);
  Check(Bad == 0u && Pk.HfScdcPresent == 1u && Lk.HfScdcPresent == 0u &&
            HpdHigh == 1u && RkgDispCalcHpdLevel(D70_SOC_P0_ONLY, RKG_DISP_PORT0) == 1u && HpdLow == 0u &&
            State4k == RKG_DISP_LINK_STATE_ON && State1080 == RKG_DISP_LINK_STATE_OFF,
        "board inputs: pixio scdc %u, linkr scdc %u, port 0 raw hpd %u/%u, 594 mhz state %u, 148.5 mhz state %u",
        Pk.HfScdcPresent, Lk.HfScdcPresent, HpdHigh, HpdLow, State4k, State1080);

  // ---- 2. 第一个口关链路：扰码状态"开"且显示器声明 SCDC → 写源端扰码关（0x960）与显示器 0x20 = 0x00 ----
  LinkSteps = 0xFFFFFFFFu;
  Plan = RkgDispCalcLinkOffCmuPlan(State4k, Pk.HfScdcPresent, HpdHigh, kCmuOn, &LinkSteps);
  Check(Plan == RKG_DISP_LINK_OFF_WRITE &&
            LinkSteps == (RKG_DISP_LINK_STEP_SCRAMB_OFF | RKG_DISP_LINK_STEP_SCDC_CLEAR) &&
            RkgDispCalcScdcTmdsWrite(0u, 0u) == 0x00u,
        "port 0 link off (state on, pixio scdc 1, raw hpd 1, cmu_status 0x%08x): write scramb_config0 = 0 and sink 0x20 = 0x00 "
        "(plan %u, steps 0x%x)", kCmuOn, Plan, LinkSteps);
  // 真实 HPD 低时只关源端扰码，不经 DDC 写已拔下的显示器。
  LinkSteps = 0xFFFFFFFFu;
  Plan = RkgDispCalcLinkOffCmuPlan(State4k, Pk.HfScdcPresent, HpdLow, kCmuOn, &LinkSteps);
  Check(Plan == RKG_DISP_LINK_OFF_WRITE && LinkSteps == RKG_DISP_LINK_STEP_SCRAMB_OFF,
        "port 0 link off with raw hpd low (soc_status1 0x%08x): write scramb_config0 = 0 only, sink untouched (steps 0x%x)",
        D70_SOC_P0_OUT, LinkSteps);
  // 核对端口 0 关链路与清 SCDC 经过的每一个 hdmi0 偏移均已在白名单内，且只写不读/只读不写/挂总线约束不变。
  Check(RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_CMU_STATUS, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_CMU_STATUS, 1u) == RKG_DISP_HDMI0_ACCESS_READ_ONLY &&
            RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_SCRAMB_CONFIG0, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_SCRAMB_CONFIG0, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY,
        "hdmi0 whitelist: cmu_status 0x0b0 is read-only and scramb_config0 0x960 is write-only");
  Check(RkgDispCalcHdmi0Access(0x0ECu, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x0ECu, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY &&
            RkgDispCalcHdmi0Access(0x0F4u, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x0F4u, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x0FCu, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x0FCu, 0u) == RKG_DISP_HDMI0_ACCESS_WRITE_ONLY &&
            RkgDispCalcHdmi0Access(0x10Cu, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x10Cu, 1u) == RKG_DISP_HDMI0_ACCESS_READ_ONLY &&
            RkgDispCalcHdmi0Access(0x3020u, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x3024u, 0u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x3024u, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x3028u, 1u) == RKG_DISP_HDMI0_ACCESS_OK &&
            RkgDispCalcHdmi0Access(0x0E0u, 1u) == RKG_DISP_HDMI0_ACCESS_UNKNOWN &&
            RkgDispCalcHdmi0Access(0x148u, 0u) == RKG_DISP_HDMI0_ACCESS_HANG,
        "hdmi0 whitelist: all i2cm/mainunit1 offsets used for scdc 0x20 clear are allowed; 0x0e0 skipped, 0x148 hang-blocked");
  // 关停把扰码状态置为"关"（或时钟已关时保持"未知"）；唤醒重入 4K60 按现有规则写 0x20 = 0x02 → 0x03 并写 0x960 = 1。
  Check(RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, 1u, Pk.HfScdcPresent, HpdHigh) ==
                (RKG_DISP_LINK_STEP_SCRAMB_ON | RKG_DISP_LINK_STEP_SCDC_SET) &&
            RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_UNKNOWN, 1u, Pk.HfScdcPresent, HpdHigh) ==
                (RKG_DISP_LINK_STEP_SCRAMB_ON | RKG_DISP_LINK_STEP_SCDC_SET) &&
            RkgDispCalcScdcTmdsWrite(1u, 1u) == 0x02u && RkgDispCalcScdcTmdsWrite(1u, 0u) == 0x03u,
        "port 0 wake-up from off or unknown to 4k60: writes sink 0x20 (0x02 -> 0x03) and scramb_config0 = 1");

  // ---- 3. 扰码状态"关"，或"未知"而显示器未声明 SCDC → 一笔不写 ----
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    uint32_t Scdc = (I == 0u) ? Lk.HfScdcPresent : Pk.HfScdcPresent;

    for (J = 0u; J < 2u; J++) {
      uint32_t Hpd = (J == 0u) ? HpdLow : HpdHigh;

      LinkSteps = 0xFFFFFFFFu;
      if (RkgDispCalcLinkSteps(State1080, 0u, Scdc, Hpd) != RKG_DISP_LINK_STEP_NONE ||
          RkgDispCalcLinkOffCmuPlan(State1080, Scdc, Hpd, kCmuOn, &LinkSteps) != RKG_DISP_LINK_OFF_SKIP_OK ||
          LinkSteps != RKG_DISP_LINK_STEP_NONE ||
          RkgDispCalcLinkOffCmuPlan(State1080, Scdc, Hpd, kCmuOff[0], &LinkSteps) != RKG_DISP_LINK_OFF_SKIP_OK ||
          LinkSteps != RKG_DISP_LINK_STEP_NONE) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u,
        "port 0 link off with state off (1080p60): zero writes and not a failure for both sinks, hpd 0/1, clocks on/off (bad %u)",
        Bad);
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    for (J = 0u; J < 2u; J++) {
      uint32_t Hpd = (J == 0u) ? HpdLow : HpdHigh;

      LinkSteps = 0xFFFFFFFFu;
      if (RkgDispCalcLinkSteps(kUnknownStates[I], 0u, Lk.HfScdcPresent, Hpd) != RKG_DISP_LINK_STEP_NONE ||
          RkgDispCalcLinkOffCmuPlan(kUnknownStates[I], Lk.HfScdcPresent, Hpd, kCmuOn, &LinkSteps) !=
              RKG_DISP_LINK_OFF_SKIP_OK ||
          LinkSteps != RKG_DISP_LINK_STEP_NONE ||
          RkgDispCalcLinkOffCmuPlan(kUnknownStates[I], 0u, Hpd, kCmuOff[0], &LinkSteps) != RKG_DISP_LINK_OFF_SKIP_OK ||
          LinkSteps != RKG_DISP_LINK_STEP_NONE) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u,
        "port 0 link off with state unknown/undefined and sink declaring no scdc (linkr): zero writes, not a failure (bad %u)",
        Bad);

  // ---- 4. 扰码状态"未知"且本口时钟关着 → 一笔不写，不算失败 ----
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    if (RkgDispCalcHdmiQpCmuClocksOn(kCmuOff[I]) != 0u) {
      Bad++;
    }
    for (J = 0u; J < 3u; J++) {
      LinkSteps = 0xFFFFFFFFu;
      Plan = RkgDispCalcLinkOffCmuPlan(kUnknownStates[J], Pk.HfScdcPresent, HpdHigh, kCmuOff[I], &LinkSteps);
      if (Plan != RKG_DISP_LINK_OFF_SKIP_OK || LinkSteps != RKG_DISP_LINK_STEP_NONE) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u,
        "port 0 link off with state unknown/undefined and clocks off (board cmu_status 0x25a/0x24a/0x26a): zero writes, not a failure "
        "(bad %u)", Bad);
  // 对照：状态"开"而时钟关着判失败（同样一笔不写）；状态"未知"且声明 SCDC 而时钟全开则照常清两端。
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    LinkSteps = 0xFFFFFFFFu;
    Plan = RkgDispCalcLinkOffCmuPlan(RKG_DISP_LINK_STATE_ON, Pk.HfScdcPresent, HpdHigh, kCmuOff[I], &LinkSteps);
    if (Plan != RKG_DISP_LINK_OFF_FAIL_CLOCK || LinkSteps != RKG_DISP_LINK_STEP_NONE) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "contrast: state on with clocks off (board cmu_status 0x25a/0x24a/0x26a): zero writes and reported as clock-off failure "
        "(bad %u)", Bad);
  LinkSteps = 0xFFFFFFFFu;
  Plan = RkgDispCalcLinkOffCmuPlan(RKG_DISP_LINK_STATE_UNKNOWN, Pk.HfScdcPresent, HpdHigh, kCmuOn, &LinkSteps);
  Check(Plan == RKG_DISP_LINK_OFF_WRITE &&
            LinkSteps == (RKG_DISP_LINK_STEP_SCRAMB_OFF | RKG_DISP_LINK_STEP_SCDC_CLEAR) &&
            RkgDispCalcLinkOffCmuPlan(RKG_DISP_LINK_STATE_UNKNOWN, Pk.HfScdcPresent, HpdHigh, kCmuOff[0], NULL) ==
                RKG_DISP_LINK_OFF_SKIP_OK,
        "contrast: state unknown with pixio scdc and clocks on (0x%08x) clears both ends (steps 0x%x); NULL OutSteps safe",
        kCmuOn, LinkSteps);
}

// =====================================================================================================================
// DSP-HDMI-H20 port 0 write-back link order：第一个口整组写回（停止设备交还固件等三个入口）的链路步骤表
// =====================================================================================================================
// 开发板实测：复制模式，Pixio 接第一个口（3840x2160@60，594 000 kHz），停止设备按快照写回固件的 1080p（重走时钟
// 148 500 kHz）；写回之前第一个口的扰码状态是"开"（scramb_config0 last wrote 0x1, state on），写回之后 cmu_status 0x25a，
// 链路一步被时钟守卫拒绝、记 E。核对：
//   1. 开发板这一格：写回判定 → 写回计划 → 步骤表依次接起来，第一步是关链路，之后才恢复视频端口与 PHY，最后设链路；
//      关链路时（恢复之前，cmu_status 0x255）判为写，恢复之后（0x25a）的设链路因状态已是"关"判为零写入。
//   2. 状态"关"、"未知"而显示器不声明 SCDC（Linkr）：与改前相同，没有关链路一步；"未知"或枚举之外的取值而显示器
//      声明 SCDC：同"开"，先关链路（改前这一格同样在恢复之后被时钟守卫拒绝）。
//   3. 写回之后的固件时序要扰码（固件点成 4K60）：不先关；保持当前模式一档只有恢复；保持固件时序、计划不可用时不设链路。
//   4. 出参与上限；第一、第二个口的关停表与改前逐项相同。
void
TestPort0WbLinkOrder (void)
{
  static const uint32_t kP0OffWant[6] = {
    RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF,
    RKG_DISP_PWR_STEP_LAYER_OFF, RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF
  };
  static const uint32_t kP1OffWant[6] = {
    RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF, RKG_DISP_PWR_STEP_LAYER_OFF,
    RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF, RKG_DISP_PWR_STEP_TXON_OFF
  };
  static const uint32_t kOffOrder[3] = {
    RKG_DISP_WB_STEP_LINK_OFF, RKG_DISP_WB_STEP_RESTORE, RKG_DISP_WB_STEP_LINK_SET
  };
  static const uint32_t kKeepOrder[2] = { RKG_DISP_WB_STEP_RESTORE, RKG_DISP_WB_STEP_LINK_SET };
  static const uint32_t kUnknownStates[3] = {
    RKG_DISP_LINK_STATE_UNKNOWN, RKG_DISP_LINK_STATE_COUNT, 0xFFFFFFFFu
  };
  // 开发板实测：写回之前 VP2 按 4K60 出图，三路时钟全开（点亮时读到 0x255）；写回之后 0x25a（ipi/vidqp 关）。
  static const uint32_t kCmuBefore = 0x00000255u;
  static const uint32_t kCmuAfter = 0x0000025au;
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_INFO   Lk;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_LINK_PLAN   Wb;
  uint32_t             Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t             Wbs[RKG_DISP_WB_STEP_MAX + 1u];
  uint32_t             Hash;
  uint32_t             Changed = 9u;
  uint32_t             WriteTiming = 9u;
  uint32_t             Scramble = 9u;
  uint32_t             Scdc = 9u;
  uint32_t             PlanOk;
  uint32_t             StateBoard;
  uint32_t             LinkSteps = 0xFFFFFFFFu;
  uint32_t             N;
  uint32_t             Bad;
  uint32_t             I;

  Section("DSP-HDMI-H20 port 0 write-back link order");

  memset(&Lim, 0, sizeof(Lim));
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  N = 0u;
  Bad = (RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) !=
         RKG_DISP_EDID_OK) ? 1u : 0u;
  N = 0u;
  Bad += (RkgDispEdidParseEx(kEdidLinkr, sizeof(kEdidLinkr), &Lim, &Lk, Modes, RKG_DISP_EDID_MAX_MODES, &N) !=
          RKG_DISP_EDID_OK) ? 1u : 0u;
  Check(Bad == 0u && Pk.HfScdcPresent == 1u && Lk.HfScdcPresent == 0u,
        "board edids parsed: pixio scdc %u (link max %u khz), linkr scdc %u", Pk.HfScdcPresent, Pk.LinkMaxKhz,
        Lk.HfScdcPresent);

  // ---- 1. 开发板这一格：同一台 Pixio，按快照写回 148 500 kHz，状态"开" ----
  Hash = RkgDispCalcEdidFingerprint(kEdidPixio, (uint32_t)sizeof(kEdidPixio));
  Check(RkgDispCalcPort0WriteBack(148500u, Hash, Hash, Pk.LinkMaxKhz, Pk.HfScdcPresent, &Changed, &WriteTiming,
                                  &Scramble, &Scdc, NULL, NULL) == 0u &&
            Changed == 0u && WriteTiming == 1u && Scramble == 0u && Scdc == 1u,
        "board write back (snapshot 148500 khz, same pixio): changed %u, write timing %u, scramble %u, scdc %u", Changed,
        WriteTiming, Scramble, Scdc);
  memset(&Wb, 0, sizeof(Wb));
  PlanOk = RkgDispCalcPort0WbLinkPlan(WriteTiming, 148500u, 594000u, 8u, RKG_DISP_WIRE_RGB, Scdc, &Wb);
  Check(PlanOk == 1u && Wb.PixelKhz == 148500u && Wb.CharRateKhz == 148500u && Wb.Scramble == 0u && Wb.Lane140 == 0u,
        "board write-back link plan: pixel %u khz, char rate %u khz, scramble %u, 1/40 %u", Wb.PixelKhz, Wb.CharRateKhz,
        Wb.Scramble, Wb.Lane140);
  // scramb_config0 last wrote 0x1, state on：4K60 点亮之后的状态，与按快照时钟 594 000 kHz 推断的一档相同。
  StateBoard = RkgDispCalcLinkStateFromSnapClock(594000u);
  memset(Wbs, 0, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(WriteTiming, 1u, PlanOk, Wb.Scramble, StateBoard, Scdc, Wbs, RKG_DISP_WB_STEP_MAX);
  Check(StateBoard == RKG_DISP_LINK_STATE_ON && D45Same(Wbs, N, kOffOrder, 3u) &&
            strcmp(RkgDispCalcPort0WbStepName(Wbs[0]), "link off") == 0 &&
            strcmp(RkgDispCalcPort0WbStepName(Wbs[1]), "restore vp2 and phy0") == 0 &&
            strcmp(RkgDispCalcPort0WbStepName(Wbs[2]), "link set") == 0,
        "board stop write back (state on, pixio, 148500 khz): link off -> restore vp2 and phy0 -> link set (%u step(s))", N);
  Check(RkgDispCalcLinkOffCmuPlan(StateBoard, Scdc, 1u, kCmuBefore, &LinkSteps) == RKG_DISP_LINK_OFF_WRITE &&
            LinkSteps == (RKG_DISP_LINK_STEP_SCRAMB_OFF | RKG_DISP_LINK_STEP_SCDC_CLEAR) &&
            RkgDispCalcLinkOffCmuPlan(StateBoard, Scdc, 1u, kCmuAfter, NULL) == RKG_DISP_LINK_OFF_FAIL_CLOCK &&
            RkgDispCalcLinkSteps(RKG_DISP_LINK_STATE_OFF, Wb.Scramble, Scdc, 1u) == RKG_DISP_LINK_STEP_NONE,
        "board: link off before the restore (cmu_status 0x%08x) writes scramb_config0 = 0 and sink 0x20 = 0 (steps 0x%x); "
        "after the restore (0x%08x) it would be a clock-off failure; the final link set with state off writes nothing",
        kCmuBefore, LinkSteps, kCmuAfter);

  // ---- 2. 状态"关"、"未知"与枚举之外的取值 ----
  memset(Wbs, 0, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(1u, 1u, 1u, 0u, RKG_DISP_LINK_STATE_OFF, Scdc, Wbs, RKG_DISP_WB_STEP_MAX);
  Bad = D45Same(Wbs, N, kKeepOrder, 2u) ? 0u : 1u;
  memset(Wbs, 0, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(1u, 0u, 1u, 0u, RKG_DISP_LINK_STATE_OFF, Lk.HfScdcPresent, Wbs, RKG_DISP_WB_STEP_MAX);
  Bad += D45Same(Wbs, N, kKeepOrder, 2u) ? 0u : 1u;
  Check(Bad == 0u, "state off (pixio or linkr, with or without an applied mode): restore -> link set, as before (bad %u)",
        Bad);
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    memset(Wbs, 0, sizeof(Wbs));
    N = RkgDispCalcPort0WbSteps(1u, 1u, 1u, 0u, kUnknownStates[I], Lk.HfScdcPresent, Wbs, RKG_DISP_WB_STEP_MAX);
    Bad += D45Same(Wbs, N, kKeepOrder, 2u) ? 0u : 1u;
    memset(Wbs, 0, sizeof(Wbs));
    N = RkgDispCalcPort0WbSteps(1u, 1u, 1u, 0u, kUnknownStates[I], Pk.HfScdcPresent, Wbs, RKG_DISP_WB_STEP_MAX);
    Bad += D45Same(Wbs, N, kOffOrder, 3u) ? 0u : 1u;
  }
  Check(Bad == 0u,
        "state unknown / %u / 0x%x: linkr (no scdc) restore -> link set as before; pixio (scdc) link off first like state on "
        "(bad %u)", RKG_DISP_LINK_STATE_COUNT, 0xFFFFFFFFu, Bad);

  // ---- 3. 其余几档 ----
  // 固件点成 4K60（快照 594 000 kHz）：写回之后要扰码，状态"开"也不先关。
  Bad = 0u;
  memset(&Wb, 0, sizeof(Wb));
  PlanOk = RkgDispCalcPort0WbLinkPlan(1u, 594000u, 148500u, 8u, RKG_DISP_WIRE_RGB, 1u, &Wb);
  memset(Wbs, 0, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(1u, 1u, PlanOk, Wb.Scramble, RKG_DISP_LINK_STATE_ON, 1u, Wbs, RKG_DISP_WB_STEP_MAX);
  Bad += (PlanOk == 1u && Wb.Scramble == 1u && D45Same(Wbs, N, kKeepOrder, 2u)) ? 0u : 1u;
  // 保持当前模式（显示器收不下快照时序）：只有恢复（点亮序列自带链路），状态"开"也一样。
  memset(Wbs, 0, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(0u, 1u, 1u, 0u, RKG_DISP_LINK_STATE_ON, 1u, Wbs, RKG_DISP_WB_STEP_MAX);
  Bad += (N == 1u && Wbs[0] == RKG_DISP_WB_STEP_RESTORE) ? 0u : 1u;
  // 保持固件时序（没有生效模式）：当前时钟为 0，计划不可用，只清待机。
  memset(&Wb, 0, sizeof(Wb));
  PlanOk = RkgDispCalcPort0WbLinkPlan(0u, 148500u, 0u, 8u, RKG_DISP_WIRE_RGB, 1u, &Wb);
  memset(Wbs, 0, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(0u, 0u, PlanOk, Wb.Scramble, RKG_DISP_LINK_STATE_ON, 1u, Wbs, RKG_DISP_WB_STEP_MAX);
  Bad += (PlanOk == 0u && N == 1u && Wbs[0] == RKG_DISP_WB_STEP_RESTORE) ? 0u : 1u;
  // 按快照写回而计划不可用（重走时钟 0）：不关也不设链路。
  memset(Wbs, 0, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(1u, 1u, 0u, 0u, RKG_DISP_LINK_STATE_ON, 1u, Wbs, RKG_DISP_WB_STEP_MAX);
  Bad += (N == 1u && Wbs[0] == RKG_DISP_WB_STEP_RESTORE) ? 0u : 1u;
  Check(Bad == 0u,
        "firmware 4k60 snapshot keeps the scrambler; kept mode has restore only; firmware timing kept or no plan: no link "
        "step (bad %u)", Bad);

  // ---- 4. 出参与上限；两个口的关停表 ----
  memset(Wbs, 0xA5, sizeof(Wbs));
  N = RkgDispCalcPort0WbSteps(1u, 1u, 1u, 0u, RKG_DISP_LINK_STATE_ON, 1u, Wbs, 2u);
  Check(N == 0u && Wbs[0] == 0xA5A5A5A5u &&
            RkgDispCalcPort0WbSteps(1u, 1u, 1u, 0u, RKG_DISP_LINK_STATE_ON, 1u, NULL, RKG_DISP_WB_STEP_MAX) == 0u &&
            strcmp(RkgDispCalcPort0WbStepName(0u), "unknown") == 0 &&
            strcmp(RkgDispCalcPort0WbStepName(0xFFFFFFFFu), "unknown") == 0,
        "write-back table: Max too small or NULL Out returns 0 and leaves Out alone; codes 0 and 0xffffffff are unknown");
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Bad = D45Same(Steps, N, kP0OffWant, 6u) ? 0u : 1u;
  memset(Steps, 0, sizeof(Steps));
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT1, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Bad += D45Same(Steps, N, kP1OffWant, 6u) ? 0u : 1u;
  Check(Bad == 0u, "port 0 and port 1 off tables are unchanged item by item (bad %u)", Bad);
}

// =====================================================================================================================
// DSP-MON-MPWR port 0 wake geometry：端口 0 关闭期间提交的几何记录与唤醒三级求解
// =====================================================================================================================
// 使用开发板实测输入（Pixio 3840x2160@60 594 000 kHz、源 0 复制模式 1920x1080 行距 7680、1280x720 行距 5120
// 实测缩放因子 0x5549/0x5541、1:1 3840x2160 行距 15360），覆盖全部六组核心情形与边界条件：
//   1. 显示器关闭期间提交 1920x1080 -> 3840x2160：核对记录纯函数保留完整几何（Port0GeomValid = 1）；
//   2. 唤醒优先使用已记录几何（recorded geometry）：缩放因子 0x7FF7 / 0x7FF0（CLUSTER2 与 ESMART2 均核对）；
//   3. 无有效已记录几何时走源模式回退（source mode fallback）：含 IDENTITY / 0 / 254 / 255 / STRETCHED / ARCENTEREDMAX；
//   4. 开发板原文输入（目标 3840x2160 + 行距 7680、无 Port0Geom、源 0 为 1920x1080 行距 7680）：新回退成功，同时
//      断言 RkgDispCalcPort0WinPack(3840, 2160, 7680) == 0 保持不变；
//   5. 1:1 场景（3840x2160 行距 15360 -> 3840x2160）：缩放因子 0、0，与恒等几何逐字段一致；
//   6. 开发板实测 1280x720 行距 5120 -> 3840x2160：缩放因子 0x5549 / 0x5541；
//   7. 额外边界：Port0Geom 目标尺寸不匹配自动跳过走源模式回退、无源提交模式时走 window fallback、CLUSTER2 4 倍上限
//      与 ESMART2 8 倍上限差异、空指针与非法参数安全。
void
TestPort0WakeGeom (void)
{
  static const uint32_t kWins[2] = { RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_ESMART2 };
  static const uint32_t kScales[6] = {
    0u, RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_ARCENTEREDMAX, 254u, 255u
  };
  RKG_DISP_EDID_MODE Mode4k;
  RKG_DISP_EDID_MODE Mode1080;
  RKG_DISP_WIN_GEOM  CommitGeom;
  RKG_DISP_WIN_GEOM  RecGeom;
  RKG_DISP_WIN_GEOM  OutGeom;
  RKG_DISP_WIN_GEOM  Id4k;
  uint32_t           GeomSrc;
  uint32_t           WinClass;
  uint32_t           W;
  uint32_t           H;
  uint32_t           P;
  uint32_t           Bad;
  uint32_t           I;
  uint32_t           J;
  uint64_t           FwWin;

  Section("DSP-MON-MPWR port 0 wake geometry");

  memset(&Mode4k, 0, sizeof(Mode4k));
  Mode4k.ClockKhz = 594000u;
  Mode4k.HDisplay = 3840u;
  Mode4k.VDisplay = 2160u;
  Mode4k.Vic = 97u;

  memset(&Mode1080, 0, sizeof(Mode1080));
  Mode1080.ClockKhz = 148500u;
  Mode1080.HDisplay = 1920u;
  Mode1080.VDisplay = 1080u;
  Mode1080.Vic = 16u;

  // ---- 1. 关着时提交：目标 3840x2160 (594 000 kHz)，源 0 为 1920x1080 行距 7680 → 记下完整几何 ----
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    WinClass = RkgDispCalcScaleWinClass(kWins[I]);
    if (RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_COMMIT, RKG_DISP_PORT0, 1u, 0u) != RKG_DISP_PWR_ACT_RECORD ||
        RkgDispCalcPort0Geom(WinClass, RKG_DISP_SCALE_ARCENTEREDMAX, 1920u, 1080u, 7680u, 3840u, 2160u,
                             &CommitGeom) == 0u ||
        RkgDispCalcPowerPort0Record(&CommitGeom, &Mode4k, &RecGeom) != 1u ||
        RecGeom.SrcW != 1920u || RecGeom.SrcH != 1080u || RecGeom.Pitch != 7680u ||
        RecGeom.DstW != 3840u || RecGeom.DstH != 2160u ||
        RecGeom.Plan.DstX != 0u || RecGeom.Plan.DstY != 0u ||
        RecGeom.Plan.DstW != 3840u || RecGeom.Plan.DstH != 2160u ||
        RecGeom.Plan.FactorX != 0x7FF7u || RecGeom.Plan.FactorY != 0x7FF0u) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "commit while port 0 off (3840x2160 594000 khz, src 0 1920x1080 pitch 7680): records Port0GeomValid 1 with full "
        "geometry (0,0,3840,2160) for cluster2 & esmart2 (bad %u)", Bad);

  // ---- 2. 上电用记下的几何 → recorded geometry，缩放因子 0x7FF7 / 0x7FF0 ----
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    WinClass = RkgDispCalcScaleWinClass(kWins[I]);
    (void)RkgDispCalcPort0Geom(WinClass, RKG_DISP_SCALE_ARCENTEREDMAX, 1920u, 1080u, 7680u, 3840u, 2160u, &CommitGeom);
    (void)RkgDispCalcPowerPort0Record(&CommitGeom, &Mode4k, &RecGeom);
    GeomSrc = 0xFFFFFFFFu;
    if (RkgDispCalcPowerPort0Geom(WinClass, &Mode4k, 1u, &RecGeom, 0u, 0u, 0u, 0u, 0u, 7680u, &OutGeom, &GeomSrc) != 1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_RECORDED ||
        strcmp(RkgDispCalcPowerPort0GeomSourceName(GeomSrc), "recorded geometry") != 0 ||
        RkgDispCalcPort0GeomSame(&OutGeom, &RecGeom) != 1u ||
        OutGeom.SrcW != 1920u || OutGeom.SrcH != 1080u || OutGeom.Pitch != 7680u ||
        OutGeom.Plan.DstX != 0u || OutGeom.Plan.DstY != 0u ||
        OutGeom.Plan.DstW != 3840u || OutGeom.Plan.DstH != 2160u ||
        OutGeom.Plan.FactorX != 0x7FF7u || OutGeom.Plan.FactorY != 0x7FF0u ||
        OutGeom.Plan.ModeX != RKG_DISP_SCALE_MODE_UP || OutGeom.Plan.ModeY != RKG_DISP_SCALE_MODE_UP ||
        OutGeom.Plan.Skip != RKG_DISP_SCALE_SKIP_NONE) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "wake-up with recorded geometry (1920x1080 pitch 7680 -> (0,0,3840,2160)): source \"recorded geometry\", "
        "factors 0x7FF7 / 0x7FF0 for cluster2 & esmart2 (bad %u)", Bad);

  // ---- 3. 上电 Port0GeomValid = 0，源 0 提交模式 1920x1080 行距 7680 → source mode fallback ----
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    WinClass = RkgDispCalcScaleWinClass(kWins[I]);
    for (J = 0u; J < 6u; J++) {
      GeomSrc = 0xFFFFFFFFu;
      if (RkgDispCalcPowerPort0Geom(WinClass, &Mode4k, 0u, NULL, 1920u, 1080u, 7680u, kScales[J], 0u, 7680u, &OutGeom,
                                    &GeomSrc) != 1u ||
          GeomSrc != RKG_DISP_P0PWR_GEOM_SRC_MODE ||
          strcmp(RkgDispCalcPowerPort0GeomSourceName(GeomSrc), "source mode fallback") != 0 ||
          OutGeom.SrcW != 1920u || OutGeom.SrcH != 1080u || OutGeom.Pitch != 7680u ||
          OutGeom.DstW != 3840u || OutGeom.DstH != 2160u ||
          OutGeom.Plan.DstX != 0u || OutGeom.Plan.DstY != 0u ||
          OutGeom.Plan.DstW != 3840u || OutGeom.Plan.DstH != 2160u ||
          OutGeom.Plan.FactorX != 0x7FF7u || OutGeom.Plan.FactorY != 0x7FF0u) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u,
        "wake-up with Port0GeomValid 0 and source 0 mode 1920x1080 pitch 7680 -> 3840x2160 (scaling 0/ID/STRETCH/ARC/"
        "254/255, cluster2 & esmart2): source \"source mode fallback\", factors 0x7FF7 / 0x7FF0 (bad %u)", Bad);

  // ---- 4. 开发板原文输入：目标 3840x2160、AppliedPitch 7680、无 Port0Geom、Port0Win 0 ----
  // RkgDispCalcPort0WinPack(3840, 2160, 7680) 保持返回 0（纯函数不改），既有 RkgDispCalcPowerPort0Layer 行为不变；
  // 新入口在喂本口的源 0 提交模式 1920x1080 行距 7680 存在时走 source mode fallback 成功。
  Check(RkgDispCalcPort0WinPack(3840u, 2160u, 7680u) == 0u &&
            RkgDispCalcPowerPort0Layer(0u, &Mode4k, 7680u, &W, &H, &P) == 0u && W == 0u && H == 0u && P == 0u,
        "board input: RkgDispCalcPort0WinPack(3840, 2160, 7680) stays 0 and legacy RkgDispCalcPowerPort0Layer stays 0");
  GeomSrc = 0xFFFFFFFFu;
  Check(RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), &Mode4k, 0u, NULL, 1920u, 1080u,
                                  7680u, RKG_DISP_SCALE_IDENTITY, 0u, 7680u, &OutGeom, &GeomSrc) == 1u &&
            GeomSrc == RKG_DISP_P0PWR_GEOM_SRC_MODE &&
            OutGeom.SrcW == 1920u && OutGeom.SrcH == 1080u && OutGeom.Pitch == 7680u &&
            OutGeom.Plan.FactorX == 0x7FF7u && OutGeom.Plan.FactorY == 0x7FF0u,
        "board input with source 0 1920x1080 pitch 7680: new fallback succeeds (0x%04x / 0x%04x)",
        OutGeom.Plan.FactorX, OutGeom.Plan.FactorY);
  // 对照：既无 Port0Geom、也无源模式与 Port0Win 时，仅靠 3840x2160 + pitch 7680 仍安全返回 0（不捏造窗口）。
  GeomSrc = 0xFFFFFFFFu;
  Check(RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), &Mode4k, 0u, NULL, 0u, 0u, 0u, 0u,
                                  0u, 7680u, &OutGeom, &GeomSrc) == 0u &&
            GeomSrc == RKG_DISP_P0PWR_GEOM_NONE,
        "contrast: 3840x2160 + applied pitch 7680 with no Port0Geom, no source mode and Port0Win 0 returns 0 (none)");

  // ---- 5. 源 3840x2160 行距 15360 -> 目标 3840x2160：1:1，缩放因子 0、0，与恒等几何逐项相同 ----
  RkgDispCalcGeomIdentity(3840u, 2160u, 15360u, &Id4k);
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    WinClass = RkgDispCalcScaleWinClass(kWins[I]);
    // 5a) recorded geometry 路径
    GeomSrc = 0xFFFFFFFFu;
    if (RkgDispCalcPowerPort0Geom(WinClass, &Mode4k, 1u, &Id4k, 3840u, 2160u, 15360u, RKG_DISP_SCALE_IDENTITY, 0u,
                                  15360u, &OutGeom, &GeomSrc) != 1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_RECORDED || RkgDispCalcPort0GeomSame(&OutGeom, &Id4k) != 1u ||
        OutGeom.Plan.FactorX != 0u || OutGeom.Plan.FactorY != 0u) {
      Bad++;
    }
    // 5b) source mode fallback 路径
    GeomSrc = 0xFFFFFFFFu;
    if (RkgDispCalcPowerPort0Geom(WinClass, &Mode4k, 0u, NULL, 3840u, 2160u, 15360u, RKG_DISP_SCALE_IDENTITY, 0u,
                                  15360u, &OutGeom, &GeomSrc) != 1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_SRC_MODE || RkgDispCalcPort0GeomSame(&OutGeom, &Id4k) != 1u ||
        OutGeom.Plan.FactorX != 0u || OutGeom.Plan.FactorY != 0u) {
      Bad++;
    }
    // 5c) window fallback 路径（无源模式、有 Port0Win = 3840x2160 pitch 15360）
    GeomSrc = 0xFFFFFFFFu;
    if (RkgDispCalcPowerPort0Geom(WinClass, &Mode4k, 0u, NULL, 0u, 0u, 0u, RKG_DISP_SCALE_IDENTITY,
                                  RkgDispCalcPort0WinPack(3840u, 2160u, 15360u), 15360u, &OutGeom, &GeomSrc) != 1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_WINDOW || RkgDispCalcPort0GeomSame(&OutGeom, &Id4k) != 1u ||
        OutGeom.Plan.FactorX != 0u || OutGeom.Plan.FactorY != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "1:1 3840x2160 pitch 15360 -> 3840x2160 across recorded/source/window paths (cluster2 & esmart2): identical to "
        "identity geometry, factors 0 / 0 (bad %u)", Bad);

  // ---- 6. 开发板实测 1280x720 行距 5120 -> 目标 3840x2160：缩放因子 0x5549 / 0x5541 ----
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    WinClass = RkgDispCalcScaleWinClass(kWins[I]);
    // 6a）源模式回退
    GeomSrc = 0xFFFFFFFFu;
    if (RkgDispCalcPowerPort0Geom(WinClass, &Mode4k, 0u, NULL, 1280u, 720u, 5120u, RKG_DISP_SCALE_IDENTITY, 0u, 5120u,
                                  &OutGeom, &GeomSrc) != 1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_SRC_MODE ||
        OutGeom.SrcW != 1280u || OutGeom.SrcH != 720u || OutGeom.Pitch != 5120u ||
        OutGeom.Plan.DstX != 0u || OutGeom.Plan.DstY != 0u ||
        OutGeom.Plan.DstW != 3840u || OutGeom.Plan.DstH != 2160u ||
        OutGeom.Plan.FactorX != 0x5549u || OutGeom.Plan.FactorY != 0x5541u) {
      Bad++;
    }
    // 6b) recorded geometry
    if (RkgDispCalcPowerPort0Record(&OutGeom, &Mode4k, &RecGeom) != 1u ||
        RkgDispCalcPowerPort0Geom(WinClass, &Mode4k, 1u, &RecGeom, 0u, 0u, 0u, 0u, 0u, 5120u, &CommitGeom, &GeomSrc) !=
            1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_RECORDED ||
        CommitGeom.Plan.FactorX != 0x5549u || CommitGeom.Plan.FactorY != 0x5541u) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "board measured 1280x720 pitch 5120 -> 3840x2160 (cluster2 & esmart2, source fallback & recorded): factors "
        "0x5549 / 0x5541 (bad %u)", Bad);

  // ---- 7. 额外边界：目标尺寸不匹配的 Port0Geom 跳过、window fallback、窗口类倍率上限与参数安全 ----
  // 7a) Port0Geom 目标是 1920x1080，当前 Applied 是 3840x2160 → 跳过陈旧 Port0Geom，自动走 source mode fallback
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &RecGeom);
  GeomSrc = 0xFFFFFFFFu;
  Check(RkgDispCalcPowerPort0Record(&RecGeom, &Mode4k, NULL) == 0u &&
            RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), &Mode4k, 1u, &RecGeom, 1920u,
                                      1080u, 7680u, RKG_DISP_SCALE_STRETCHED, 0u, 7680u, &OutGeom, &GeomSrc) == 1u &&
            GeomSrc == RKG_DISP_P0PWR_GEOM_SRC_MODE &&
            OutGeom.DstW == 3840u && OutGeom.DstH == 2160u &&
            OutGeom.Plan.FactorX == 0x7FF7u && OutGeom.Plan.FactorY == 0x7FF0u,
        "stale recorded Port0Geom (1920x1080 != applied 3840x2160): skipped, falls back to source mode (0x%04x / 0x%04x)",
        OutGeom.Plan.FactorX, OutGeom.Plan.FactorY);

  // 7b) 无 Port0Geom 且无源提交模式，仅有固件窗口记录 Port0Win → window fallback
  FwWin = RkgDispCalcPort0WinFromRegs(0x0437077Fu, 0x780u);
  GeomSrc = 0xFFFFFFFFu;
  Check(RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_ESMART2), &Mode1080, 0u, NULL, 0u, 0u, 0u, 0u,
                                  FwWin, 7680u, &OutGeom, &GeomSrc) == 1u &&
            GeomSrc == RKG_DISP_P0PWR_GEOM_WINDOW &&
            strcmp(RkgDispCalcPowerPort0GeomSourceName(GeomSrc), "window fallback") == 0 &&
            OutGeom.SrcW == 1920u && OutGeom.SrcH == 1080u && OutGeom.Pitch == 7680u &&
            OutGeom.Plan.FactorX == 0u && OutGeom.Plan.FactorY == 0u,
        "no Port0Geom and no source mode, board firmware Port0Win -> window fallback 1920x1080 pitch 7680 1:1");

  // 7c) 窗口类上限差异：640x480 -> 3840x2160（横向 6 倍）：ESMART2（上限 8 倍）通过，CLUSTER2（上限 4 倍）拒绝且不回退陈旧 Port0Win
  GeomSrc = 0xFFFFFFFFu;
  Check(RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_ESMART2), &Mode4k, 0u, NULL, 640u, 480u, 2560u,
                                  RKG_DISP_SCALE_STRETCHED, FwWin, 2560u, &OutGeom, &GeomSrc) == 1u &&
            GeomSrc == RKG_DISP_P0PWR_GEOM_SRC_MODE && OutGeom.SrcW == 640u && OutGeom.DstW == 3840u &&
            RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), &Mode4k, 0u, NULL, 640u, 480u,
                                      2560u, RKG_DISP_SCALE_STRETCHED, FwWin, 2560u, &OutGeom, &GeomSrc) == 0u &&
            GeomSrc == RKG_DISP_P0PWR_GEOM_NONE,
        "window class limit: 640x480 -> 3840x2160 (6x) allowed on esmart2 (8x), rejected on cluster2 (4x) without "
        "using stale Port0Win");

  // 7d) 非法已记录几何（行距不是 4 字节倍数、Plan.Result 非 OK、目标矩形越界）与空指针、名称纯函数核对
  (void)RkgDispCalcPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), RKG_DISP_SCALE_STRETCHED, 1920u, 1080u,
                             7682u, 3840u, 2160u, &RecGeom);
  CommitGeom = Id4k;
  CommitGeom.Plan.Result = RKG_DISP_SCALE_REJ_LIMIT;
  Check(RkgDispCalcPowerPort0Record(&RecGeom, &Mode4k, NULL) == 0u &&
            RkgDispCalcPowerPort0Record(&CommitGeom, &Mode4k, NULL) == 0u &&
            RkgDispCalcPowerPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, NULL, 1u, &Id4k, 0u, 0u, 0u, 0u, 0u, 0u, &OutGeom,
                                      &GeomSrc) == 0u &&
            RkgDispCalcPowerPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, &Mode4k, 1u, &Id4k, 0u, 0u, 0u, 0u, 0u, 0u, NULL,
                                      &GeomSrc) == 0u &&
            RkgDispCalcPowerPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, &Mode4k, 1u, &Id4k, 0u, 0u, 0u, 0u, 0u, 0u, &OutGeom,
                                      NULL) == 1u &&
            strcmp(RkgDispCalcPowerPort0GeomSourceName(RKG_DISP_P0PWR_GEOM_NONE), "none") == 0 &&
            strcmp(RkgDispCalcPowerPort0GeomSourceName(4u), "unknown") == 0 &&
            strcmp(RkgDispCalcPowerPort0GeomSourceName(0xFFFFFFFFu), "unknown") == 0,
        "invalid recorded geometry, NULL guards and source name pure function verified");
}

// =====================================================================================================================
// 第一个口上电失败处置：不写回固件快照，改为重试、回落 1080p60、关输出并报告断开
// =====================================================================================================================
// 模拟驱动端口 0 上电循环（RkgDispPortPower + RkgDispPowerProgram + RkgDispModeOffLocked + RkgDispChildReportConnection）
// 的纯逻辑编排，核对完整路径：
//   * FailSwitch：测试开关 DispTestCommitFail（bit4 仅请求模式失败，bit5 每次尝试都失败，bit0..bit3 不影响上电）；
//   * ForceFailMask：额外强制失败的尝试类位图（1 << RKG_DISP_P1TRY_REQUEST / _FALLBACK）；
//   * 输出：试过的模式列表（Tries）、最终点亮与否（Lit）、点亮到的模式（Applied）、是否走关停并清连接态报断开（Off/Conn/Report）。
typedef struct _P0_PWRON_SIM {
  uint32_t           Tries;
  uint32_t           TryKind[4];
  RKG_DISP_EDID_MODE TryMode[4];
  uint32_t           Lit;
  uint32_t           LitKind;
  RKG_DISP_EDID_MODE Applied;
  uint32_t           StepCount;
  uint32_t           StepsRan[12];
  uint32_t           Stopped;
  uint32_t           ShutOffCount;
  uint32_t           ShutOffSteps[8];
  uint32_t           Connected;
  uint32_t           LeftOff;
  uint32_t           ReportedDisconnected;
} P0_PWRON_SIM;

static void
P0PowerOnSim (const RKG_DISP_EDID_MODE *Req, const RKG_DISP_EDID_MODE *Fallback, uint32_t TestSwitch,
              uint32_t ForceFailMask, P0_PWRON_SIM *Out)
{
  uint32_t Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t N;
  uint32_t I;
  uint32_t K;

  memset(Out, 0, sizeof(*Out));
  Out->Connected = 1u;
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, RKG_DISP_PWR_F_OFF, Steps, RKG_DISP_PWR_STEP_MAX);
  for (I = 0u; I < N && Out->Stopped == 0u; I++) {
    uint32_t Failed = 0u;

    Out->StepsRan[Out->StepCount++] = Steps[I];
    if (Steps[I] == RKG_DISP_PWR_STEP_PROGRAM) {
      K = RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_NONE, Req, Fallback);
      while (K != RKG_DISP_P1TRY_NONE) {
        const RKG_DISP_EDID_MODE *M = (K == RKG_DISP_P1TRY_REQUEST) ? Req : Fallback;
        uint32_t                  FailNow = RkgDispCalcTestPowerOnFail(TestSwitch, RKG_DISP_PORT0, K) |
                                            (((ForceFailMask & (1u << K)) != 0u) ? 1u : 0u);

        if (Out->Tries < 4u) {
          Out->TryKind[Out->Tries] = K;
          Out->TryMode[Out->Tries] = *M;
        }
        Out->Tries++;
        if (FailNow == 0u) {
          Out->Lit = 1u;
          Out->LitKind = K;
          Out->Applied = *M;
          Out->LeftOff = 0u;
          break;
        }
        K = RkgDispCalcPort0PowerOnNextTry(K, Req, Fallback);
      }
      if (Out->Lit == 0u) {
        Failed = 1u;
      }
    }
    if (Failed != 0u) {
      if (RkgDispCalcPowerFail(RKG_DISP_PORT0, Steps[I]) != RKG_DISP_PWR_FAIL_NEXT) {
        Out->Stopped = 1u;
      }
    }
  }
  if (Out->Stopped != 0u) {
    uint32_t OffSteps[RKG_DISP_PWR_STEP_MAX];
    uint32_t OffN = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 0u, 0u, OffSteps, RKG_DISP_PWR_STEP_MAX);

    for (I = 0u; I < OffN; I++) {
      if (OffSteps[I] != RKG_DISP_PWR_STEP_CHECK && Out->ShutOffCount < 8u) {
        Out->ShutOffSteps[Out->ShutOffCount++] = OffSteps[I];
      }
    }
    Out->Connected = 0u;
    Out->LeftOff = 1u;
    Out->ReportedDisconnected = 1u;
  }
}

void
TestPort0PowerOnFail (void)
{
  static const uint32_t kWins[2] = { RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_ESMART2 };
  static const uint32_t kP0OffHw[5] = {
    RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF, RKG_DISP_PWR_STEP_LAYER_OFF,
    RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF
  };
  static const uint32_t kP1OnWant[4] = {
    RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_PROGRAM, RKG_DISP_PWR_STEP_LAYER_ON, RKG_DISP_PWR_STEP_SCAN
  };
  static const uint32_t kP1OffWant[6] = {
    RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF, RKG_DISP_PWR_STEP_LAYER_OFF,
    RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF, RKG_DISP_PWR_STEP_TXON_OFF
  };
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Pk;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Mode4k;
  RKG_DISP_EDID_MODE   Mode1080;
  RKG_DISP_EDID_MODE   Mode720;
  RKG_DISP_WIN_GEOM    Geom;
  RKG_DISP_WIN_GEOM    Id1080;
  P0_PWRON_SIM         Sim;
  uint32_t             Steps[RKG_DISP_PWR_STEP_MAX];
  uint32_t             Seq[8];
  uint32_t             N;
  uint32_t             GeomSrc;
  uint32_t             WinClass;
  uint32_t             Found4k = 0u;
  uint32_t             Bad;
  uint32_t             I;

  Section("port 0 power-on fail");

  // 解析开发板实测 Pixio EDID，取出真实的 3840x2160@60 (594 000 kHz, VIC 97) 与 CTA VIC 16 1080p60。
  memset(&Lim, 0, sizeof(Lim));
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  N = 0u;
  memset(&Mode4k, 0, sizeof(Mode4k));
  memset(&Mode1080, 0, sizeof(Mode1080));
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Modes, RKG_DISP_EDID_MAX_MODES, &N) ==
            RKG_DISP_EDID_OK &&
            RkgDispEdidModeFromVic(16u, &Mode1080) != 0u,
        "board inputs: Pixio EDID parsed (%u modes) and CTA VIC 16 1080p60 built", N);
  for (I = 0u; I < N; I++) {
    if (Modes[I].HDisplay == 3840u && Modes[I].VDisplay == 2160u && Modes[I].ClockKhz == 594000u) {
      Mode4k = Modes[I];
      Found4k = 1u;
      break;
    }
  }
  Check(Found4k == 1u &&
            Mode1080.ClockKhz == 148500u && Mode1080.HDisplay == 1920u && Mode1080.HSyncStart == 2008u &&
            Mode1080.HSyncEnd == 2052u && Mode1080.HTotal == 2200u && Mode1080.VDisplay == 1080u &&
            Mode1080.VSyncStart == 1084u && Mode1080.VSyncEnd == 1089u && Mode1080.VTotal == 1125u,
        "Pixio 4K60 (3840x2160 594000 khz) and VIC 16 1080p60 (148500 khz 1920/2008/2052/2200 x 1080/1084/1089/1125) exact");

  // ---- 1. 第一个口上电，请求 3840x2160@60 失败 → 下一次为 1080p60（VIC 16） ----
  Check(RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_NONE, &Mode4k, &Mode1080) == RKG_DISP_P1TRY_REQUEST &&
            RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_REQUEST, &Mode4k, &Mode1080) == RKG_DISP_P1TRY_FALLBACK &&
            RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_FALLBACK, &Mode4k, &Mode1080) == RKG_DISP_P1TRY_NONE,
        "port 0 power-on next try (4K60): NONE -> REQUEST -> FALLBACK (1080p60) -> NONE");
  P0PowerOnSim(&Mode4k, &Mode1080, RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_REQ, 0u, &Sim);
  Check(Sim.Tries == 2u && Sim.TryKind[0] == RKG_DISP_P1TRY_REQUEST && Sim.TryKind[1] == RKG_DISP_P1TRY_FALLBACK &&
            Sim.Lit == 1u && Sim.LitKind == RKG_DISP_P1TRY_FALLBACK &&
            RkgDispCalcModeSame(&Sim.Applied, &Mode1080) == 1u &&
            Sim.StepCount == 3u && Sim.StepsRan[0] == RKG_DISP_PWR_STEP_CHECK &&
            Sim.StepsRan[1] == RKG_DISP_PWR_STEP_PROGRAM && Sim.StepsRan[2] == RKG_DISP_PWR_STEP_SCAN &&
            Sim.Stopped == 0u && Sim.ShutOffCount == 0u && Sim.Connected == 1u && Sim.LeftOff == 0u &&
            Sim.ReportedDisconnected == 0u,
        "4K60 fails (DispTestCommitFail bit4=0x10) -> falls back to 1080p60 ok, runs scan, stays connected");

  // ---- 2. 请求 3840x2160@60 失败、1080p60 也失败 → 关输出（P0Off）、Tgt[0].Connected = 0、报断开，无快照写回 ----
  P0PowerOnSim(&Mode4k, &Mode1080, RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_ALL, 0u, &Sim);
  Check(Sim.Tries == 2u && Sim.TryKind[0] == RKG_DISP_P1TRY_REQUEST && Sim.TryKind[1] == RKG_DISP_P1TRY_FALLBACK &&
            Sim.Lit == 0u && Sim.Stopped == 1u &&
            Sim.StepCount == 2u && Sim.StepsRan[0] == RKG_DISP_PWR_STEP_CHECK &&
            Sim.StepsRan[1] == RKG_DISP_PWR_STEP_PROGRAM &&
            D45Same(Sim.ShutOffSteps, Sim.ShutOffCount, kP0OffHw, 5u) &&
            Sim.Connected == 0u && Sim.LeftOff == 1u && Sim.ReportedDisconnected == 1u,
        "4K60 and 1080p60 both fail (DispTestCommitFail bit5=0x20): stopped without snapshot restore or scan, runs P0Off "
        "5 hw steps, Tgt[0].Connected 0, Port0LeftOff 1, reports disconnected");

  // ---- 3. 请求的就是 1080p60 且失败 → 不重复试，直接关输出、报断开 ----
  Check(RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_NONE, &Mode1080, &Mode1080) == RKG_DISP_P1TRY_REQUEST &&
            RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_REQUEST, &Mode1080, &Mode1080) == RKG_DISP_P1TRY_NONE,
        "port 0 power-on next try when requested is already 1080p60: REQUEST -> NONE (no duplicate 1080p60 try)");
  P0PowerOnSim(&Mode1080, &Mode1080, RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_REQ, 0u, &Sim);
  Check(Sim.Tries == 1u && Sim.TryKind[0] == RKG_DISP_P1TRY_REQUEST && Sim.Lit == 0u && Sim.Stopped == 1u &&
            D45Same(Sim.ShutOffSteps, Sim.ShutOffCount, kP0OffHw, 5u) &&
            Sim.Connected == 0u && Sim.LeftOff == 1u && Sim.ReportedDisconnected == 1u,
        "requested 1080p60 fails: 1 try only (no retry), shuts port 0 off, Tgt[0].Connected 0, reports disconnected");
  // 未定义枚举值与空指针输入：全部安全回 NONE。
  Check(RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_NONE, NULL, &Mode1080) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_REQUEST, &Mode4k, NULL) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcPort0PowerOnNextTry(RKG_DISP_P1TRY_BACK, &Mode4k, &Mode1080) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcPort0PowerOnNextTry(99u, &Mode4k, &Mode1080) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcPort0PowerOnNextTry(0xFFFFFFFFu, &Mode4k, &Mode1080) == RKG_DISP_P1TRY_NONE,
        "port 0 power-on next try NULL pointers and undefined Failed enum values (BACK, 99, 0xffffffff) return NONE");

  // ---- 4. 上电步骤表与失败处置：端口 0 不再出现 RESTORE（码 9 与 1） ----
  Bad = 0u;
  for (I = 0u; I <= 14u; I++) {
    uint32_t Act = RkgDispCalcPowerFail(RKG_DISP_PORT0, I);
    uint32_t Want = (I == RKG_DISP_PWR_STEP_SCAN) ? RKG_DISP_PWR_FAIL_NEXT : RKG_DISP_PWR_FAIL_STOP;

    if (Act != Want || Act == 1u) {
      Bad++;
    }
  }
  if (RkgDispCalcPowerFail(RKG_DISP_PORT0, 0xFFFFFFFFu) != RKG_DISP_PWR_FAIL_STOP ||
      strcmp(RkgDispCalcPowerStepName(9u), "unknown") != 0) {
    Bad++;
  }
  Check(Bad == 0u,
        "RkgDispCalcPowerFail(port 0, 0..14 & 0xffffffff): only SCAN -> NEXT, PROGRAM and all others -> STOP, never RESTORE (bad %u)",
        Bad);
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT0, 1u, RKG_DISP_PWR_F_OFF, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(N == 3u && Steps[0] == RKG_DISP_PWR_STEP_CHECK && Steps[1] == RKG_DISP_PWR_STEP_PROGRAM &&
            Steps[2] == RKG_DISP_PWR_STEP_SCAN,
        "RkgDispCalcPowerSteps(port 0, on): unified check -> program -> scan, no snapshot restore (%u step(s))", N);

  // ---- 5. Commit 换模式失败表与停止设备快照写回不变 ----
  Check(RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_CHECK) == 0u &&
            RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_PHY_PLL) ==
                (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY) &&
            RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_VP2) ==
                (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY) &&
            RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_CTRL) ==
                (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY) &&
            RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_LANE) ==
                (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY) &&
            RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_AVMUTE) ==
                (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY) &&
            RkgDispCalcPort0FailAction(RKG_DISP_P0SET_STEP_LAYER) ==
                (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY) &&
            RkgDispCalcPort0FailAction(7u) == (RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY),
        "Commit failure table RkgDispCalcPort0FailAction unchanged: step 0 -> 0, steps 1..6 and non-zero -> RESTORE | RETRY");
  N = StopWalk(1u, 1u, Seq, 8u);
  Check(N == 5u && Seq[0] == RKG_DISP_STOP_STEP_HPD && Seq[1] == RKG_DISP_STOP_STEP_RETRY &&
            Seq[2] == RKG_DISP_STOP_STEP_GAMMA && Seq[3] == RKG_DISP_STOP_STEP_RESTORE &&
            Seq[4] == RKG_DISP_STOP_STEP_HANDOVER,
        "StopDevice order unchanged: hpd stop -> retry stop -> gamma off -> snapshot restore -> handover (%u steps)", N);

  // ---- 6. DispTestCommitFail 位隔离：bit4 (0x10) / bit5 (0x20) vs Commit bit0..bit3 (0x1..0x8) ----
  Check(RKG_DISP_TEST_COMMIT_FAIL_PORT0 == 0x1u && RKG_DISP_TEST_COMMIT_FAIL_PORT1 == 0x2u &&
            RKG_DISP_TEST_COMMIT_FAIL_PORT0_KEEP == 0x4u && RKG_DISP_TEST_COMMIT_FAIL_PORT1_KEEP == 0x8u &&
            RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_REQ == 0x10u && RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_ALL == 0x20u,
        "DispTestCommitFail bit assignments: bit0..3 commit unchanged, bit4 (0x10) port 0 power-on req, bit5 (0x20) all");
  // bit4 (0x10)：仅上电请求模式失败、1080p60 回落不受影响；对端口 1 与 Commit 无影响。
  Check(RkgDispCalcTestPowerOnFail(0x10u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 1u &&
            RkgDispCalcTestPowerOnFail(0x10u, RKG_DISP_PORT0, RKG_DISP_P1TRY_FALLBACK) == 0u &&
            RkgDispCalcTestPowerOnFail(0x10u, RKG_DISP_PORT1, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestCommitFail(0x10u, RKG_DISP_PORT0, 0u) == 0u &&
            RkgDispCalcTestCommitFail(0x10u, RKG_DISP_PORT1, 0u) == 0u,
        "DispTestCommitFail 0x10 (bit4): fails port 0 power-on requested mode only, fallback ok, port 1 and Commit unaffected");
  // bit5 (0x20) 及 bit4|bit5 (0x30)：上电请求模式与 1080p60 回落均失败；对端口 1 与 Commit 无影响。
  Check(RkgDispCalcTestPowerOnFail(0x20u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 1u &&
            RkgDispCalcTestPowerOnFail(0x20u, RKG_DISP_PORT0, RKG_DISP_P1TRY_FALLBACK) == 1u &&
            RkgDispCalcTestPowerOnFail(0x30u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 1u &&
            RkgDispCalcTestPowerOnFail(0x30u, RKG_DISP_PORT0, RKG_DISP_P1TRY_FALLBACK) == 1u &&
            RkgDispCalcTestPowerOnFail(0x20u, RKG_DISP_PORT1, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestCommitFail(0x20u, RKG_DISP_PORT0, 0u) == 0u &&
            RkgDispCalcTestCommitFail(0x20u, RKG_DISP_PORT1, 0u) == 0u,
        "DispTestCommitFail 0x20 (bit5) / 0x30: fails every port 0 power-on try, port 1 and Commit unaffected");
  // Commit 位（0x1, 0x2, 0x4, 0x8, 0xF）与高位（0x40, 0x80）绝不影响上电；Commit 位自身保持原语义。
  Check(RkgDispCalcTestPowerOnFail(0x01u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x01u, RKG_DISP_PORT0, RKG_DISP_P1TRY_FALLBACK) == 0u &&
            RkgDispCalcTestPowerOnFail(0x02u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x04u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x08u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x0Fu, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x40u, RKG_DISP_PORT0, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x01u, RKG_DISP_PORT0, RKG_DISP_P1TRY_NONE) == 0u &&
            RkgDispCalcTestPowerOnFail(0x20u, 2u, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x20u, 0xFFFFFFFFu, RKG_DISP_P1TRY_REQUEST) == 0u &&
            RkgDispCalcTestPowerOnFail(0x20u, RKG_DISP_PORT0, RKG_DISP_P1TRY_NONE) == 0u &&
            RkgDispCalcTestPowerOnFail(0x20u, RKG_DISP_PORT0, RKG_DISP_P1TRY_BACK) == 0u &&
            RkgDispCalcTestPowerOnFail(0x20u, RKG_DISP_PORT0, 99u) == 0u &&
            RkgDispCalcTestCommitFail(0x01u, RKG_DISP_PORT0, 0u) == 1u &&
            RkgDispCalcTestCommitFail(0x02u, RKG_DISP_PORT1, 0u) == 1u,
        "DispTestCommitFail commit bits 0x1..0xf and reserved bits do not affect power-on; invalid port/try -> 0");
  // bit0=0x1 置位时端口 0 上电不失败（请求 4K60 一次点亮）。
  P0PowerOnSim(&Mode4k, &Mode1080, RKG_DISP_TEST_COMMIT_FAIL_PORT0, 0u, &Sim);
  Check(Sim.Tries == 1u && Sim.Lit == 1u && Sim.LitKind == RKG_DISP_P1TRY_REQUEST &&
            RkgDispCalcModeSame(&Sim.Applied, &Mode4k) == 1u && Sim.Connected == 1u && Sim.LeftOff == 0u,
        "DispTestCommitFail 0x1 (bit0 commit only): port 0 power-on lights 4K60 on first try");

  // ---- 7. 1080p60 回落时的图层与缩放几何（保持桌面窗口 CLUSTER2/ESMART2，核对 scale.py 缩放因子与 GT2 抽行） ----
  // 核对原始 VOP2 缩放公式与参考脚本 scale.py 一致：3840->1920 = 0x2002, 2160->1080 = 0x2003,
  // 1280->3840 = 0x5549, 720->2160 = 0x5541。
  Check(RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 3840u, 1920u) == 0x2002u &&
            RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 2160u, 1080u) == 0x2003u &&
            RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 1280u, 3840u) == 0x5549u &&
            RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 720u, 2160u) == 0x5541u,
        "VOP2 scale factor exact match: 3840->1920 0x2002, 2160->1080 0x2003, 1280->3840 0x5549, 720->2160 0x5541");
  // 源 3840x2160 行距 15360 -> 1080p60 回落（整屏 Scaling=0）：在 CLUSTER2 与 ESMART2 两个桌面窗口类上均产生
  // 横向 0x2002（DOWN）+ 纵向 GT2 隔行抽取（Skip=2, SrcHAdj=1080 -> ModeY=NONE, FactorY=0），满屏 (0,0,1920,1080)。
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    WinClass = RkgDispCalcScaleWinClass(kWins[I]);
    GeomSrc = 0xFFFFFFFFu;
    if (RkgDispCalcPowerPort0Geom(WinClass, &Mode1080, 0u, NULL, 3840u, 2160u, 15360u, 0u, 0u, 0u, &Geom, &GeomSrc) !=
            1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_SRC_MODE ||
        Geom.SrcW != 3840u || Geom.SrcH != 2160u || Geom.Pitch != 15360u ||
        Geom.DstW != 1920u || Geom.DstH != 1080u ||
        Geom.Plan.DstX != 0u || Geom.Plan.DstY != 0u || Geom.Plan.DstW != 1920u || Geom.Plan.DstH != 1080u ||
        Geom.Plan.ModeX != RKG_DISP_SCALE_MODE_DOWN || Geom.Plan.FactorX != 0x2002u ||
        Geom.Plan.Skip != RKG_DISP_SCALE_SKIP_2 ||
        Geom.Plan.ModeY != RKG_DISP_SCALE_MODE_NONE || Geom.Plan.FactorY != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "1080p60 fallback geom for 3840x2160 pitch 15360 -> (0,0,1920,1080) on cluster2 & esmart2: FactorX 0x2002 DOWN, "
        "vertical GT2 skip 2 (FactorY 0x0000 NONE) (bad %u)", Bad);
  // 源 1920x1080 行距 7680 -> 1080p60 回落：1:1 无缩放（FactorX = 0, FactorY = 0, Skip = 0）。
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Id1080);
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    WinClass = RkgDispCalcScaleWinClass(kWins[I]);
    GeomSrc = 0xFFFFFFFFu;
    if (RkgDispCalcPowerPort0Geom(WinClass, &Mode1080, 0u, NULL, 1920u, 1080u, 7680u, 0u, 0u, 0u, &Geom, &GeomSrc) !=
            1u ||
        GeomSrc != RKG_DISP_P0PWR_GEOM_SRC_MODE || RkgDispCalcPort0GeomSame(&Geom, &Id1080) != 1u ||
        Geom.Plan.FactorX != 0u || Geom.Plan.FactorY != 0u || Geom.Plan.Skip != RKG_DISP_SCALE_SKIP_NONE) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "1080p60 fallback geom for 1920x1080 pitch 7680 -> 1920x1080 on cluster2 & esmart2: 1:1 identity (0/0, skip 0) (bad %u)",
        Bad);
  // 源 2560x1440 行距 10240 -> 1080p60 回落（不足 2 倍不触发 GT2）：横纵均走常规缩小因子。
  GeomSrc = 0xFFFFFFFFu;
  Check(RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), &Mode1080, 0u, NULL, 2560u, 1440u,
                                  10240u, 0u, 0u, 0u, &Geom, &GeomSrc) == 1u &&
            Geom.Plan.DstW == 1920u && Geom.Plan.DstH == 1080u &&
            Geom.Plan.Skip == RKG_DISP_SCALE_SKIP_NONE &&
            Geom.Plan.ModeX == RKG_DISP_SCALE_MODE_DOWN && Geom.Plan.FactorX != 0u &&
            Geom.Plan.ModeY == RKG_DISP_SCALE_MODE_DOWN && Geom.Plan.FactorY != 0u,
        "1080p60 fallback geom for 2560x1440 -> 1920x1080 on cluster2: downscale both axes without GT2 skip (0x%04x / 0x%04x)",
        Geom.Plan.FactorX, Geom.Plan.FactorY);
  // 极端源尺寸（超 8 倍缩小上限）无法缩放：RkgDispCalcPowerPort0Geom 返回 0，由驱动退回 1920x1080 1:1 兜底。
  GeomSrc = 0xFFFFFFFFu;
  Check(RkgDispCalcPowerPort0Geom(RkgDispCalcScaleWinClass(RKG_DISP_WIN_CLUSTER2), &Mode1080, 0u, NULL, 16384u, 1080u,
                                  65536u, 0u, 0u, 0u, &Geom, &GeomSrc) == 0u &&
            GeomSrc == RKG_DISP_P0PWR_GEOM_NONE,
        "1080p60 fallback extreme source (16384x1080 > 8x downscale limit): returns 0 so driver falls back to 1080p60 1:1");

  // ---- 8. 第二个口的上电、关停与回落顺序一条不改 ----
  memset(&Mode720, 0, sizeof(Mode720));
  Mode720.ClockKhz = 74250u;
  Mode720.HDisplay = 1280u;
  Mode720.VDisplay = 720u;
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, &Mode4k, &Mode720, &Mode1080) == RKG_DISP_P1TRY_REQUEST &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &Mode4k, &Mode720, &Mode1080) == RKG_DISP_P1TRY_BACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_BACK, &Mode4k, &Mode720, &Mode1080) == RKG_DISP_P1TRY_FALLBACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_FALLBACK, &Mode4k, &Mode720, &Mode1080) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &Mode4k, NULL, &Mode1080) == RKG_DISP_P1TRY_FALLBACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &Mode1080, NULL, &Mode1080) == RKG_DISP_P1TRY_FALLBACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_BACK, &Mode4k, &Mode1080, &Mode1080) == RKG_DISP_P1TRY_NONE,
        "port 1 next-try order unchanged (request -> back -> fallback, power-on request -> fallback)");
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT1, 1u, RKG_DISP_PWR_F_OFF, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(D45Same(Steps, N, kP1OnWant, 4u) &&
            RkgDispCalcPowerFail(RKG_DISP_PORT1, RKG_DISP_PWR_STEP_PROGRAM) == RKG_DISP_PWR_FAIL_STOP &&
            RkgDispCalcPowerFail(RKG_DISP_PORT1, RKG_DISP_PWR_STEP_LAYER_ON) == RKG_DISP_PWR_FAIL_NEXT &&
            RkgDispCalcPowerFail(RKG_DISP_PORT1, RKG_DISP_PWR_STEP_SCAN) == RKG_DISP_PWR_FAIL_NEXT,
        "port 1 power-on table and failure disposition unchanged");
  N = RkgDispCalcPowerSteps(RKG_DISP_PORT1, 0u, 0u, Steps, RKG_DISP_PWR_STEP_MAX);
  Check(D45Same(Steps, N, kP1OffWant, 6u), "port 1 power-off table unchanged");
}

// =====================================================================================================================
// 按快照写回的块次序、两笔 CFG_DONE 与 CMU_STATUS 守卫
// =====================================================================================================================
// 写回本体（RkgDispModeRestoreBody）按点亮因果序执行：
//   1) PHY0 重走初始化（自快照以来写过 PHY0 时）；
//   2) 先写 GRF（2 项，立即生效）→ VP2（16 项，ColorTransform = 1 时 17 项，含 DSP_CTRL 清待机位）→ IF（2 项），
//      在 IF 末尾（DSP_IF_CTRL 0x02C）发第 1 笔 CFG_DONE（不写 FwScanPa），解除 VP2 待机并向 hdmi0 输出像素时钟；
//   3) 在第 1 笔 CFG_DONE 之后读 CMU_STATUS（0x0B0）：IPI（bit1）、VIDQP（bit3）、LINKQP（bit5）三路全开时写 hdmi0 块
//      11 项，仍有 off 位（如开发板实测 0x0000025a，off bits 0x0a）时整块跳过并记一行 W；
//   4) 写窗口块 43 项（先关两个 Cluster、再写 ESMART2），在末尾（ESMART2 SCL_FACTOR 0x1C34）连同 FwScanPa 发第 2 笔
//      CFG_DONE；
//   5) PHY0 的 12 项在循环内跳过。
typedef struct _P0_WB_CMU_SIM {
  uint32_t Relocked;
  uint32_t Written;
  uint32_t Skipped;
  uint32_t PhyItems;
  uint32_t Commits;
  uint32_t CommitIdx[4];
  uint32_t Commit1VpStandby;
  uint32_t Commit1IfEn;
  uint32_t Commit1MstWritten;
  uint32_t CmuReadAfterCommit1;
  uint32_t CmuReadBeforeHdmi;
  uint32_t HdmiWritten;
  uint32_t HdmiSkipped;
  uint32_t WarnLogged;
  uint32_t WinWritten;
  uint32_t LastClusterIdx;
  uint32_t FirstEsmart2Idx;
  uint32_t Commit2MstWritten;
  uint32_t VpDspCtrlLive;
  uint32_t DspIfEnLive;
  uint64_t MstLive;
} P0_WB_CMU_SIM;

static void
P0WbCmuRun (uint32_t CtmOn, uint32_t PhyTouched, uint32_t CmuAfterCommit1, P0_WB_CMU_SIM *Sim)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           Total;
  uint32_t           I;
  uint32_t           VpDspCtrlShadow = 0x8001000Fu; // 开发板实测 VP2 待机值（bit31 = 1）
  uint32_t           DspIfEnShadow = 0u;
  uint64_t           MstShadow = 0xD6290000ull;    // 开发板实测写回前扫描地址
  const uint64_t     FwPa = 0xE5D10000ull;         // 开发板实测固件帧缓冲地址
  uint32_t           HdmiMapped = 0u;
  uint32_t           CmuChecked = 0u;

  memset(Sim, 0, sizeof(*Sim));
  Sim->VpDspCtrlLive = VpDspCtrlShadow;
  Sim->MstLive = MstShadow;
  Sim->LastClusterIdx = 0xFFFFFFFFu;
  Sim->FirstEsmart2Idx = 0xFFFFFFFFu;

  RkgDispCalcSnapCtmSet(CtmOn);
  Total = RkgDispCalcSnapItemCount();
  if (RkgDispCalcSnapRestoreRelock(PhyTouched) != 0u) {
    Sim->Relocked = 1u;
  }
  for (I = 0u; I < Total; I++) {
    if (RkgDispCalcSnapRestoreItem(I, &It) == 0u) {
      break;
    }
    if (RkgDispCalcSnapRestoreWrites(I) == 0u) {
      Sim->PhyItems++;
    } else if (It.Block == RKG_DISP_SNAP_BLK_HDMI) {
      if (CmuChecked != 0u && Sim->HdmiWritten == 0u && Sim->HdmiSkipped == 0u) {
        Sim->CmuReadBeforeHdmi = 1u;
      }
      if (HdmiMapped != 0u) {
        Sim->Written++;
        Sim->HdmiWritten++;
      } else {
        Sim->Skipped++;
        Sim->HdmiSkipped++;
      }
    } else {
      Sim->Written++;
      if (It.Block == RKG_DISP_SNAP_BLK_VP2 && It.Off == RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2)) {
        // 开发板实测快照中 VP2 出图态 DSP_CTRL 为 0x0000000F（待机位 bit31 清 0）
        VpDspCtrlShadow = RkgDispCalcSnapMerge(VpDspCtrlShadow, 0x0000000Fu, It.Mask);
      } else if (It.Block == RKG_DISP_SNAP_BLK_IF && It.Off == RKG_DISP_VOP2_DSP_IF_EN) {
        DspIfEnShadow = RkgDispCalcSnapMerge(DspIfEnShadow, 0x00020008u, It.Mask);
      } else if (It.Block == RKG_DISP_SNAP_BLK_WIN) {
        Sim->WinWritten++;
        if (It.Off == RKG_DISP_SNAP_CLUSTER2 || It.Off == RKG_DISP_SNAP_CLUSTER3) {
          Sim->LastClusterIdx = I;
        }
        if (It.Off >= D38_WIN_BASE && It.Off < D38_WIN_BASE + 0x40u &&
            Sim->FirstEsmart2Idx == 0xFFFFFFFFu) {
          Sim->FirstEsmart2Idx = I;
        }
      }
    }
    if (RkgDispCalcSnapCommitAfter(I) != 0u) {
      if (Sim->Commits < 4u) {
        Sim->CommitIdx[Sim->Commits] = I;
      }
      Sim->Commits++;
      if (It.Block == RKG_DISP_SNAP_BLK_WIN) {
        MstShadow = FwPa;
        Sim->MstLive = MstShadow;
        Sim->Commit2MstWritten = 1u;
      } else {
        Sim->VpDspCtrlLive = VpDspCtrlShadow;
        Sim->DspIfEnLive = DspIfEnShadow;
        Sim->Commit1VpStandby = RkgDispCalcVpStandby(Sim->VpDspCtrlLive, VpDspCtrlShadow);
        Sim->Commit1IfEn = (Sim->DspIfEnLive & 0x8u) ? 1u : 0u;
        Sim->Commit1MstWritten = (Sim->MstLive == FwPa) ? 1u : 0u;
        // 第 1 笔 CFG_DONE 之后映射 HDMI0 并读 CMU_STATUS
        CmuChecked = 1u;
        Sim->CmuReadAfterCommit1 = 1u;
        if (RkgDispCalcHdmiQpCmuClocksOn(CmuAfterCommit1) != 0u) {
          HdmiMapped = 1u;
        } else {
          HdmiMapped = 0u;
          Sim->WarnLogged = 1u;
        }
      }
    }
  }
}

void
TestPort0RestoreCmu (void)
{
  P0_WB_CMU_SIM      Sim;
  RKG_DISP_SNAP_ITEM It;
  uint32_t           Ctm;

  Section("DSP-HDMI-P0SW port0 restore cmu");

  // ---- 1. 开发板实测 CMU_STATUS 0x0000025a 的各位核对 ----
  // PHY0 重锁后 LINKQP（bit5 = 0x20）已打开（值为 0，运行指示位 bit4 = 1），但 VP2 仍在待机（0x8001000f）时
  // IPI（bit1 = 0x02）与 VIDQP（bit3 = 0x08）两路时钟关着，off bits = 0x0a。
  Check((0x0000025Au & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) == 0x0Au &&
            (0x0000025Au & RKG_DISP_HDMIQP_CMU_IPI_CLK_OFF) == 0x02u &&
            (0x0000025Au & RKG_DISP_HDMIQP_CMU_VIDQPCLK_OFF) == 0x08u &&
            (0x0000025Au & RKG_DISP_HDMIQP_CMU_LINKQPCLK_OFF) == 0u &&
            RkgDispCalcHdmiQpLinkClockOn(0x0000025Au) == 1u &&
            RkgDispCalcHdmiQpCmuClocksOn(0x0000025Au) == 0u,
        "board cmu_status 0x0000025a: linkqp bit5 is on (0), ipi bit1 and vidqp bit3 are off (0x0a)");
  // VP2 解除待机出时序后 IPI 与 VIDQP 打开：开发板实测 0x00000255（含 bit0/2/4 运行位）与 0x00000250 / 0x00000240。
  Check(RkgDispCalcHdmiQpCmuClocksOn(0x00000255u) == 1u &&
            RkgDispCalcHdmiQpCmuClocksOn(0x00000250u) == 1u &&
            RkgDispCalcHdmiQpCmuClocksOn(0x00000240u) == 1u &&
            RkgDispCalcHdmiQpCmuClocksOn(0x00000258u) == 0u &&
            RkgDispCalcHdmiQpCmuClocksOn(0x00000252u) == 0u,
        "cmu_status with ipi and vidqp on (0x255, 0x250, 0x240) -> all clocks on; either bit still 1 -> off");

  // ---- 2. 写回次序（ColorTransform = 0 与 1）：PHY0 重走 → GRF + VP2 + IF、CFG_DONE #1 → 读 CMU_STATUS → hdmi0 → WIN + FwScanPa、CFG_DONE #2 ----
  for (Ctm = 0u; Ctm <= 1u; Ctm++) {
    uint32_t VpCount = 16u + Ctm;
    uint32_t Commit1 = 19u + Ctm;
    uint32_t HdmiFirst = 20u + Ctm;
    uint32_t HdmiLast = 30u + Ctm;
    uint32_t WinFirst = 31u + Ctm;
    uint32_t Commit2 = 73u + Ctm;
    uint32_t PhyFirst = 74u + Ctm;

    P0WbCmuRun(Ctm, 1u, 0x00000255u, &Sim);
    Check(Sim.Relocked == 1u && Sim.Commits == 2u &&
              Sim.CommitIdx[0] == Commit1 && Sim.CommitIdx[1] == Commit2 &&
              Sim.Commit1VpStandby == 0u && Sim.Commit1IfEn == 1u && Sim.Commit1MstWritten == 0u &&
              Sim.CmuReadAfterCommit1 == 1u && Sim.CmuReadBeforeHdmi == 1u &&
              Sim.HdmiWritten == 11u && Sim.HdmiSkipped == 0u && Sim.WarnLogged == 0u &&
              Sim.WinWritten == 43u && Sim.LastClusterIdx == 58u + Ctm && Sim.FirstEsmart2Idx == 65u + Ctm &&
              Sim.FirstEsmart2Idx > Sim.LastClusterIdx &&
              Sim.Commit2MstWritten == 1u && Sim.MstLive == 0xE5D10000ull &&
              Sim.PhyItems == 12u && Sim.Written == 74u + Ctm && Sim.Skipped == 0u,
          "ctm %u restore sequence with clocks on (0x00000255): relock -> grf+vp2(%u)+if + cfg_done #1 (at %u, vp2 awake, "
          "no mst write) -> cmu_status -> hdmi 11 (%u..%u) -> win 43 (%u..%u, clusters closed before esmart2) + FwScanPa "
          "+ cfg_done #2 (at %u) -> phy 12 skipped",
          Ctm, VpCount, Commit1, HdmiFirst, HdmiLast, WinFirst, Commit2, Commit2);
    Check(RkgDispCalcSnapRestoreItem(HdmiFirst, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Off == 0xBF0u &&
              RkgDispCalcSnapRestoreItem(HdmiLast, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_HDMI && It.Off == 0x864u &&
              RkgDispCalcSnapRestoreItem(PhyFirst, &It) == 1u && It.Block == RKG_DISP_SNAP_BLK_PHY && It.Off == 0x218u,
          "ctm %u boundary items: hdmi runs 0xBF0..0x864 (%u..%u) after commit #1, phy starts at %u",
          Ctm, HdmiFirst, HdmiLast, PhyFirst);
  }

  // ---- 3. 第 3 步读到开发板实测 0x0000025a（off bits 0x0a）→ hdmi0 块 11 项跳过、写 W，其余块与两笔 CFG_DONE 照常 ----
  for (Ctm = 0u; Ctm <= 1u; Ctm++) {
    P0WbCmuRun(Ctm, 1u, 0x0000025Au, &Sim);
    Check(Sim.Commits == 2u && Sim.CmuReadAfterCommit1 == 1u && Sim.CmuReadBeforeHdmi == 1u &&
              Sim.HdmiWritten == 0u && Sim.HdmiSkipped == 11u && Sim.WarnLogged == 1u &&
              Sim.Written == 63u + Ctm && Sim.Skipped == 11u &&
              Sim.Commit2MstWritten == 1u && Sim.MstLive == 0xE5D10000ull && Sim.PhyItems == 12u,
          "ctm %u board cmu_status 0x0000025a (off bits 0x0a): hdmi0 11 items skipped with W logged, %u written, 2 commits",
          Ctm, Sim.Written);
  }

  // ---- 4. 第 3 步读到 IPI 与 VIDQP 均已打开（0x00000250）→ hdmi0 块 11 项全部写入 ----
  P0WbCmuRun(1u, 1u, 0x00000250u, &Sim);
  Check(Sim.HdmiWritten == 11u && Sim.HdmiSkipped == 0u && Sim.WarnLogged == 0u &&
            Sim.Written == 75u && Sim.Skipped == 0u && Sim.Commits == 2u,
        "cmu_status 0x00000250 (off bits 0x00, ColorTransform 1): all 11 hdmi0 items written (75 total, 0 skipped, 2 commits)");

  // 恢复文件级开关缺省态 0。
  RkgDispCalcSnapCtmSet(0u);
}

// =====================================================================================================================
// port 0 power-on fail disconnect：第一个口上电两次均失败后清缓存与模式表、DDI 外延迟上报断开及后续提交与查询
// =====================================================================================================================
// 真实输入取自开发板实测：
//   * 复制模式（源 0 1920x1080 行距 7680）：Pixio 3840x2160@60（594 000 kHz，384 字节 EDID，12 条模式）接目标 0，
//     Linkr 1920x1080@60（148 500 kHz）接目标 1，PortMask = 0x7，HpdPorts = 0x7；
//   * DispTestCommitFail = 0x20（bit5）：上电唤醒时 [0] target 1 update 0 active 1 rgb 8-bit cs 0、[1] target 0
//     update 0 active 1 rgb 8-bit cs 0，目标 0 在 3840x2160 与 1080p60 两次尝试均在第 4 步失败；
//   * 物理显示器保持连接，硬件 SOC_STATUS1 实测读数 0x1d3fe270 与 0x1d3f6240（bit16 恒为 1）；
//   * 失败后系统送来两条路径（[0] target 1 update 0 active 1、[1] target 0 update 0 active 0，以及 update 1 变体）
//     带强制连接检查，以及随后的单条路径 [0] target 1 update 1 active 1。
void
TestPort0PowerOnFailDisconnect (void)
{
  RKG_DISP_EDID_LIMITS    Lim;
  RKG_DISP_EDID_INFO      Pk;
  RKG_DISP_EDID_MODE      Parsed[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE      Port0Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE      Mode4k;
  RKG_DISP_EDID_MODE      Mode1080;
  uint32_t                PllOk[RKG_DISP_EDID_MAX_MODES];
  P0_PWRON_SIM            Sim;
  RKG_DISP_SET_TIMING_IN  StIn[2];
  RKG_DISP_SET_TIMING_OUT StOut[2];
  RKG_DISP_SET_TIMING_REJECT Rej;
  RKG_DISP_STPWR_IN       PwrIn;
  RKG_DISP_STPWR_OUT      PwrOut;
  RKG_DISP_HPD_DEB_N      Deb0 = RKG_DISP_HPD_DEB_N_INIT;
  RKG_DISP_REC_PATH       Rec[RKG_DISP_TGT_COUNT];
  uint32_t                CurEnc[RKG_DISP_TGT_COUNT] = { RKG_DISP_WIRE_RGB, RKG_DISP_WIRE_RGB, RKG_DISP_WIRE_RGB };
  uint32_t                CurBits[RKG_DISP_TGT_COUNT] = { 8u, 8u, 8u };
  uint32_t                EdidValid;
  uint32_t                EdidLen;
  uint32_t                EdidInfoValid;
  uint32_t                EdidModeCount;
  uint32_t                EdidTried;
  uint32_t                ModeCount;
  uint32_t                TgtModeCount;
  uint32_t                PwrDisc = 0u;
  uint32_t                Steps;
  uint32_t                ConnMask;
  uint64_t                ConnState = 0ull;
  uint32_t                NextLeft = 0u;
  uint32_t                Left = 0u;
  uint32_t                N = 0u;
  uint32_t                I;
  uint32_t                Tick;

  Section("port 0 power-on fail disconnect");

  // 解析开发板实测 Pixio 384 字节 EDID（12 条可用模式）并建出目标 0 的初始模式表。
  memset(&Lim, 0, sizeof(Lim));
  Lim.MaxClockKhz = 600000u;
  Lim.MaxHActive = RKG_DISP_EDID_PORT_MAX_HACTIVE;
  Lim.MaxVActive = RKG_DISP_EDID_PORT_MAX_VACTIVE;
  Lim.UseLinkMax = 1u;
  memset(&Mode4k, 0, sizeof(Mode4k));
  memset(&Mode1080, 0, sizeof(Mode1080));
  Check(RkgDispEdidParseEx(kEdidPixio, sizeof(kEdidPixio), &Lim, &Pk, Parsed, RKG_DISP_EDID_MAX_MODES, &N) ==
            RKG_DISP_EDID_OK &&
            N == 12u && RkgDispEdidModeFromVic(16u, &Mode1080) != 0u,
        "board Pixio 384-byte EDID parsed: %u modes", N);
  for (I = 0u; I < N; I++) {
    RKG_DISP_PHY_ROPLL Cfg;

    PllOk[I] = RkgDispHdptxRopllFromPixelClock(Parsed[I].ClockKhz, &Cfg);
    if (Parsed[I].HDisplay == 3840u && Parsed[I].VDisplay == 2160u && Parsed[I].ClockKhz == 594000u) {
      Mode4k = Parsed[I];
    }
  }
  EdidValid = 1u;
  EdidLen = (uint32_t)sizeof(kEdidPixio);
  EdidInfoValid = 1u;
  EdidModeCount = N;
  EdidTried = 1u;
  ModeCount = RkgDispCalcPort0Table(Parsed, PllOk, EdidModeCount, &Mode4k, Port0Modes, RKG_DISP_EDID_MAX_MODES);
  TgtModeCount = ModeCount;
  Check(ModeCount == 12u && Port0Modes[0].HDisplay == 3840u && Port0Modes[0].VDisplay == 2160u,
        "initial target 0 mode table from Pixio EDID: %u modes, first 3840x2160", ModeCount);
  // 正常未发生上电失败时（Port0PwrDisc = 0）：HpdPorts = 0（工作项场景，HpdThread == NULL）与 HpdPorts = 0x2
  // （Port0Hotplug = 0，仅采端口 1）下，上报与 QueryChildStatus(0) 均返回 1。
  Check(RkgDispCalcHpdPorts(1u, 0x1u, 0u) == 0u &&
            RkgDispCalcHpdPorts(1u, 0x3u, 0u) == 0x2u &&
            RkgDispCalcPort0Connected(0u, 0u, PwrDisc) == 1u &&
            RkgDispCalcPort0Connected(0u, 1u, PwrDisc) == 1u &&
            RkgDispCalcPort0Connected(0x2u, 0u, PwrDisc) == 1u &&
            RkgDispCalcPort0Connected(0x2u, 1u, PwrDisc) == 1u,
        "before power-on failure (Port0PwrDisc = 0): HpdPorts 0 and 0x2 report and answer QueryChildStatus(0) as 1");

  // ---- 1. 开发板实测唤醒提交（DispTestCommitFail = 0x20，两次尝试均失败）：关输出、清缓存与模式表、DDI 内不派发回调 ----
  memset(StIn, 0, sizeof(StIn));
  StIn[0].Target = RKG_DISP_PORT1;
  StIn[0].Update = 0u;
  StIn[0].Active = 1u;
  StIn[0].WireFormat = (RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_RGB);
  StIn[0].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  StIn[0].Copy = 1u;
  StIn[0].FirstPortModeset = 1u;
  StIn[1].Target = RKG_DISP_PORT0;
  StIn[1].Update = 0u;
  StIn[1].Active = 1u;
  StIn[1].WireFormat = (RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_RGB);
  StIn[1].ColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  StIn[1].Copy = 1u;
  StIn[1].FirstPortModeset = 1u;
  Check(RkgDispCalcSetTimingPaths(StIn, 2u, StOut, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK,
        "board wake-up SetTimings input ([0] target 1 active 1, [1] target 0 active 1, rgb 8-bit cs 0) accepted");

  P0PowerOnSim(&Mode4k, &Mode1080, 0x20u, 0u, &Sim);
  PwrDisc = (Sim.Stopped != 0u) ? 1u : 0u;
  Steps = RkgDispCalcPort0HpdSteps(0u, 1u);
  if ((Steps & RKG_DISP_P0HPD_CLEAR_EDID) != 0u) {
    EdidValid = 0u;
    EdidLen = 0u;
    EdidInfoValid = 0u;
    EdidModeCount = 0u;
    EdidTried = 1u;
  }
  if ((Steps & RKG_DISP_P0HPD_RESET_MODES) != 0u) {
    ModeCount = 0u;
    TgtModeCount = 0u;
  }
  // 校验清缓存之后重建目标 0 模式表得 0 条 EDID 模式，且 Port0EdidTried = 1 阻断描述符与模式枚举重读 DDC。
  Check(Sim.Tries == 2u && Sim.Stopped == 1u && Sim.Connected == 0u && Sim.LeftOff == 1u &&
            EdidValid == 0u && EdidLen == 0u && EdidInfoValid == 0u && EdidModeCount == 0u && EdidTried == 1u &&
            ModeCount == 0u && TgtModeCount == 0u &&
            RkgDispCalcPort0Table(Parsed, PllOk, EdidModeCount, &Mode4k, Port0Modes, RKG_DISP_EDID_MAX_MODES) == 0u,
        "DispTestCommitFail 0x20: port 0 output off, Tgt[0].Connected 0, Port0LeftOff 1, EDID cache and mode list cleared");

  // 校验在 SetTimingsFromVidPn / 子设备电源 DDI 调用栈内（DdiInFlight = 1）绝不派发子设备状态回调；
  // 离开 DDI（DdiInFlight = 0）后优先唤醒热插拔线程上报，热插拔线程未启动时回退到系统工作项上报。
  Check(RkgDispCalcPort0DiscDispatch(1u, 1u, 0u, 1u) == RKG_DISP_P0DISC_ACT_NONE &&
            RkgDispCalcPort0DiscDispatch(1u, 1u, 0u, 0u) == RKG_DISP_P0DISC_ACT_NONE &&
            RkgDispCalcPort0DiscDispatch(1u, 2u, 0u, 1u) == RKG_DISP_P0DISC_ACT_NONE,
        "deferred child 0 disconnect never fires while SetTimingsFromVidPn or SetPowerState is in flight");
  Check(RkgDispCalcPort0DiscDispatch(1u, 0u, 0u, 1u) == RKG_DISP_P0DISC_ACT_HPD_THREAD &&
            RkgDispCalcPort0DiscDispatch(1u, 0u, 0u, 0u) == RKG_DISP_P0DISC_ACT_WORK_ITEM &&
            RkgDispCalcPort0DiscDispatch(0u, 0u, 0u, 1u) == RKG_DISP_P0DISC_ACT_NONE &&
            RkgDispCalcPort0DiscDispatch(1u, 0u, 1u, 1u) == RKG_DISP_P0DISC_ACT_NONE,
        "after DDI returns: dispatches to hpd thread when running, work item when not running, none when stopping or idle");
  Check(strcmp(RkgDispCalcPort0DiscSourceName(RKG_DISP_P0DISC_SRC_HOTPLUG), "hotplug") == 0 &&
            strcmp(RkgDispCalcPort0DiscSourceName(RKG_DISP_P0DISC_SRC_POWER_FAIL), "power-on failure") == 0 &&
            strcmp(RkgDispCalcPort0DiscSourceName(99u), "unknown") == 0 &&
            strcmp(RkgDispCalcPort0DiscContextName(RKG_DISP_P0DISC_CTX_HPD_THREAD), "hpd thread") == 0 &&
            strcmp(RkgDispCalcPort0DiscContextName(RKG_DISP_P0DISC_CTX_WORK_ITEM), "work item") == 0 &&
            strcmp(RkgDispCalcPort0DiscContextName(0xFFFFFFFFu), "unknown") == 0,
        "disconnect source and context names cover hotplug, power-on failure, hpd thread, work item and unknown");

  // 本次唤醒调用的输出字段：目标 1 唤醒成功报 0xE，目标 0 唤醒两次失败报 0xD（LinkConfigurationFailed）；移除路径（3）仍报 0xE。
  Check(RkgDispCalcSetTimingPathStatus(StOut[0].Update, 0u, 1u, 0u) == 0xEu &&
            RkgDispCalcSetTimingPathStatus(StOut[1].Update, 0u, 1u, 1u) == 0xDu &&
            RkgDispCalcSetTimingPathStatus(1u, 0u, 1u, 1u) == 0xDu &&
            RkgDispCalcSetTimingPathStatus(2u, 0u, 1u, 1u) == 0xDu &&
            RkgDispCalcSetTimingPathStatus(3u, 0u, 1u, 1u) == 0xEu &&
            RkgDispCalcSetTimingPathStatus(0u, 0u, 1u, 0u) == RkgDispCalcSetTimingLinkStatus(0u, 0u, 1u),
        "wake-up SetTimings TargetState: target 1 -> 0xE, failed target 0 -> 0xD (removed path 3 still 0xE)");

  // 校验工作项场景（HpdPorts = 0，HpdThread == NULL）与 Port0Hotplug = 0（HpdPorts = 0x2 / 0x6）下：
  // 上电两次失败关输出（Port0PwrDisc = 1、Connected = 0）时，延迟断开上报值与 QueryChildStatus(0) 均返回 0；
  // 后续真实点亮成功或重启设备清零 Port0PwrDisc 后，两场景均恢复返回 1；RkgDispCalcPort0Reported 原语义保持不变。
  Check(PwrDisc == 1u &&
            RkgDispCalcPort0Connected(0u, Sim.Connected, PwrDisc) == 0u &&
            RkgDispCalcPort0Connected(0x2u, Sim.Connected, PwrDisc) == 0u &&
            RkgDispCalcPort0Connected(0x6u, Sim.Connected, PwrDisc) == 0u &&
            RkgDispCalcPort0Connected(0x7u, Sim.Connected, PwrDisc) == 0u &&
            RkgDispCalcPort0Reported(0u, Sim.Connected) == 1u &&
            RkgDispCalcPort0Reported(0x2u, Sim.Connected) == 1u,
        "power-on fail (Port0PwrDisc = 1): HpdPorts 0 (work item) and 0x2 (Port0Hotplug = 0) report 0 and QueryChildStatus(0) returns 0");
  Check(RkgDispCalcPort0Connected(0u, 0u, 0u) == 1u &&
            RkgDispCalcPort0Connected(0x2u, 0u, 0u) == 1u &&
            RkgDispCalcPort0Connected(0x7u, 1u, 1u) == 1u &&
            RkgDispCalcPort0Connected(0x7u, 0u, 0u) == 0u,
        "once Port0PwrDisc is cleared (lightup success or device start), HpdPorts 0 and 0x2 return 1 again");

  // ---- 2. 失败后系统按开发板实测送来两条路径（目标 1 active 1、目标 0 active 0）与单目标 1 提交 ----
  // 强制检查连接（MCC_ENFORCE）且含路径 0->0 时，目标 0 连接态为 0，提交返回 STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY
  // （0xC01E0300），两条路径输出均为 0xD，且电源侧不动作（WHY_NOT_ACCEPTED）。
  Check(RkgDispCalcPort0Connected(0x7u, Sim.Connected, PwrDisc) == 0u &&
            RkgDispCalcPort0Connected(0x2u, Sim.Connected, PwrDisc) == 0u &&
            RkgDispCalcPort0Connected(0u, Sim.Connected, PwrDisc) == 0u,
        "MCC_ENFORCE target 0 connection check sees 0 across HpdPorts 0x7, 0x2 and 0 -> commit rejects path 0->0 with 0xC01E0300");
  StIn[0].Target = RKG_DISP_PORT1;
  StIn[0].Update = 0u;
  StIn[0].Active = 1u;
  StIn[1].Target = RKG_DISP_PORT0;
  StIn[1].Update = 0u;
  StIn[1].Active = 0u;
  Check(RkgDispCalcSetTimingPaths(StIn, 2u, StOut, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
            RkgDispCalcSetTimingPathStatus(StOut[0].Update, 0u, 0u, 0u) == 0xDu &&
            RkgDispCalcSetTimingPathStatus(StOut[1].Update, 0u, 0u, 0u) == 0xDu,
        "board 2-path SetTimings ([0] target 1 active 1, [1] target 0 active 0) with rejected commit 0xC01E0300 -> both status 0xd");
  memset(&PwrIn, 0, sizeof(PwrIn));
  PwrIn.Update = StOut[1].Update;
  PwrIn.Active = StOut[1].Active;
  PwrIn.PrevActive = 1u;
  PwrIn.PortOff = 0u;
  PwrIn.Gate = 1u;
  PwrIn.Accepted = 0u;
  Check(RkgDispCalcSetTimingPower(&PwrIn, &PwrOut) == RKG_DISP_STPWR_NONE &&
            PwrOut.Why == RKG_DISP_STPWR_WHY_NOT_ACCEPTED && PwrOut.NextActive == 1u,
        "rejected 2-path commit leaves target 0 power timing state untouched (WHY_NOT_ACCEPTED)");

  // 仅含目标 1 的单路径提交（开发板实测：[0] target 1 update 1 active 1 rgb 8-bit cs 0 -> status 0xe, commit 0x00000000）成功。
  StIn[0].Target = RKG_DISP_PORT1;
  StIn[0].Update = 1u;
  StIn[0].Active = 1u;
  StIn[0].Copy = 0u;
  Check(RkgDispCalcSetTimingPaths(StIn, 1u, StOut, 1u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
            RkgDispCalcPathAllowed(0u, RKG_DISP_PORT1) == 1u &&
            RkgDispCalcSetTimingPathStatus(StOut[0].Update, 0u, 1u, 0u) == 0xEu,
        "single-path SetTimings ([0] target 1 update 1 active 1) succeeds -> status 0xe");
  // 推荐拓扑在目标 0 断开、仅目标 1 连接时返回 0 条推荐（由系统建立单目标 1 拓扑）。
  Check(RkgDispCalcRecommendPaths(0x7u, (1u << RKG_DISP_PORT1), Rec, RKG_DISP_TGT_COUNT) == 0u,
        "RecommendFunctionalVidPn returns 0 paths while target 0 is disconnected");

  // ---- 3. 失败后查询子设备 0 与 HPD 轮询保持为 0，直至真实 HPD 边沿、HdmiTestMask 边沿或重启设备 ----
  // 播种开机稳定态 1；失败后物理显示器仍接着（实测 SOC_STATUS1 = 0x1d3fe270，bit16 = 1）：连续轮询不翻转，查询恒回 0。
  (void)RkgDispHpdDebStepN(&Deb0, (int)RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0),
                           RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
  for (Tick = 0u; Tick < 32u; Tick++) {
    int Chg = RkgDispHpdDebStepN(&Deb0, (int)RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0),
                                 RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
    if (Chg == 1) {
      Sim.Connected = 1u;
    }
  }
  ConnMask = RkgDispCalcConnMask(0x7u, RkgDispCalcPort0Reported(0x7u, Sim.Connected), 1u, 0u, 0u);
  Check(Sim.Connected == 0u && RkgDispCalcPort0Reported(0x7u, Sim.Connected) == 0u &&
            ConnMask == 0x2u && RkgDispCalcConnStep(0x3ull, ConnMask, &ConnState) == 1u &&
            (uint32_t)ConnState == 0x2u,
        "board SOC_STATUS1 0x1d3fe270 (bit16 high): 32 HPD polls keep Tgt[0].Connected 0, QueryChildStatus(0) 0, 0xE03 mask 0x3 -> 0x2");

  // 恢复方式 A：真实 HPD 翻转（拔线 8 拍低电平 0x1de24240 -> 插回 2 拍高电平 0x1d3fe270）后重新算连接（1）。
  for (Tick = 0u; Tick < RKG_DISP_HPD_PORT0_OFF_SAMPLES; Tick++) {
    (void)RkgDispHpdDebStepN(&Deb0, (int)RkgDispCalcHpdLevel(0x1DE24240u, RKG_DISP_PORT0),
                             RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
  }
  Check(Deb0.Stable == 0 && RkgDispCalcPort0Reported(0x7u, Sim.Connected) == 0u,
        "real HPD low for 8 samples: debouncer reaches 0, child 0 still 0");
  for (Tick = 0u; Tick < RKG_DISP_HPD_PORT0_ON_SAMPLES; Tick++) {
    if (RkgDispHpdDebStepN(&Deb0, (int)RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0),
                           RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES) == 1) {
      Sim.Connected = 1u;
      PwrDisc = 0u;
    }
  }
  Check(Sim.Connected == 1u && PwrDisc == 0u &&
            RkgDispCalcPort0Connected(0x7u, Sim.Connected, PwrDisc) == 1u,
        "real HPD rising edge (2 high samples after unplug): child 0 returns 1 again");

  // 恢复方式 B：再次置失败断开态（Connected = 0、PwrDisc = 1、Deb0.Stable = 1），经 HdmiTestMask bit0 的 0->1 边沿（实测 0x1d3f6240）
  // 走完 20 s 模拟拔掉窗口后自动恢复为 1；窗口内查询一直回 0。
  Sim.Connected = 0u;
  PwrDisc = 1u;
  Left = 0u;
  for (Tick = 0u; Tick < RKG_DISP_HPD_PORT0_FAKE_TICKS; Tick++) {
    uint32_t S = RkgDispCalcPort0Sample(RkgDispCalcHpdLevel(0x1D3F6240u, RKG_DISP_PORT0),
                                        (Tick == 0u) ? RkgDispCalcTestBitRising(0x0u, 0x1u, RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG) : 0u,
                                        Left, &NextLeft);
    Left = NextLeft;
    if (RkgDispHpdDebStepN(&Deb0, (int)S, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES) == 1) {
      Sim.Connected = 1u;
      PwrDisc = 0u;
    }
  }
  Check(Sim.Connected == 0u && Deb0.Stable == 0 &&
            RkgDispCalcPort0Connected(0x7u, Sim.Connected, PwrDisc) == 0u,
        "during the 80-tick (20 s) HdmiTestMask bit0 window: child 0 stays 0");
  for (Tick = 0u; Tick < RKG_DISP_HPD_PORT0_ON_SAMPLES; Tick++) {
    uint32_t S = RkgDispCalcPort0Sample(RkgDispCalcHpdLevel(0x1D3F6240u, RKG_DISP_PORT0), 0u, Left, &NextLeft);
    Left = NextLeft;
    if (RkgDispHpdDebStepN(&Deb0, (int)S, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES) == 1) {
      Sim.Connected = 1u;
      PwrDisc = 0u;
    }
  }
  Check(Sim.Connected == 1u && PwrDisc == 0u &&
            RkgDispCalcPort0Connected(0x7u, Sim.Connected, PwrDisc) == 1u,
        "after HdmiTestMask bit0 20 s window expires + 2 high samples: child 0 returns 1 again");

  // 恢复方式 C：重启 GPU 设备（新建上下文，清零 Port0PwrDisc 并按开机高电平 0x1d3fe270 播种）立即恢复连接态 1。
  Sim.Connected = 0u;
  PwrDisc = 1u;
  Deb0.Stable = -1;
  Deb0.Last = -1;
  Deb0.Run = 0u;
  PwrDisc = 0u;
  (void)RkgDispHpdDebStepN(&Deb0, (int)RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0),
                           RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
  Sim.Connected = (Deb0.Stable != 0) ? 1u : 0u;
  Check(Sim.Connected == 1u && PwrDisc == 0u &&
            RkgDispCalcPort0Connected(0x7u, Sim.Connected, PwrDisc) == 1u &&
            RkgDispCalcPort0Connected(0x2u, 0u, PwrDisc) == 1u &&
            RkgDispCalcPort0Connected(0u, 0u, PwrDisc) == 1u,
        "GPU device restart clears Port0PwrDisc and seeds Tgt[0].Connected = 1 from boot HPD high");

  // ---- 4. 模拟拔掉一路（HdmiTestMask bit0）清缓存、清模式表与上报次序不变 ----
  Check(RkgDispCalcPort0HpdSteps(0u, 1u) == (RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES) &&
            RkgDispCalcPort0HpdSteps(1u, 1u) ==
                (RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES | RKG_DISP_P0HPD_READ_EDID),
        "simulated unplug (HdmiTestMask bit0) keeps identical clear-edid -> reset-modes -> report order");

  // ---- 5. 第二个口的上电失败与回落、目标 2 原有期望值一条不改 ----
  Check(RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_NONE, &Mode4k, NULL, &Mode1080) == RKG_DISP_P1TRY_REQUEST &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_REQUEST, &Mode4k, NULL, &Mode1080) == RKG_DISP_P1TRY_FALLBACK &&
            RkgDispCalcPort1NextTry(RKG_DISP_P1TRY_FALLBACK, &Mode4k, NULL, &Mode1080) == RKG_DISP_P1TRY_NONE &&
            RkgDispCalcDpTargetState(0x7u, 0u) == RKG_DISP_DP_DISCONNECTED &&
            RkgDispCalcDpTargetState(0x7u, 1u) == RKG_DISP_DP_USABLE &&
            RkgDispCalcDpTargetState(0x3u, 1u) == RKG_DISP_DP_NOT_REPORTED &&
            RkgDispCalcSetTimingPathStatus(0u, 0u, 1u, 0u) == 0xEu &&
            RkgDispCalcSetTimingPathStatus(2u, 0u, 0u, 0u) == 0xDu,
        "port 1 power-on fallback and target 2 state expectations unchanged");

  // ---- 6. 休眠恢复路径重做第一个口失败的收口判定（RkgDispCalcResumePort0FailAction） ----
  // 开发板实测 DispTestCommitFail = 0x20 两次上电失败经 RkgDispModeOffLocked 关输出收口后：
  // RetryStopped = 1, Port0PwrDisc = 1, Port0LeftOff = 1, Tgt[0].Connected = 0 -> 走 DISCONNECT，
  // 不再置矛盾的 PortPowerOff[0] = 1 / PortResumeRetry[0] = 1，而是放锁后经延迟断开路径上报子设备 0 断开。
  P0PowerOnSim(&Mode4k, &Mode1080, 0x20u, 0u, &Sim);
  PwrDisc = (Sim.Stopped != 0u) ? 1u : 0u;
  Check(RkgDispCalcResumePort0FailAction(1u, PwrDisc, Sim.LeftOff, Sim.Connected) == RKG_DISP_RESUME_P0FAIL_DISCONNECT &&
            RkgDispCalcResumePort0FailAction(2u, 0xFFFFFFFFu, 2u, 0u) == RKG_DISP_RESUME_P0FAIL_DISCONNECT,
        "resume port 0 twice-failed shutoff (DispTestCommitFail 0x20): chooses DISCONNECT instead of dead PortResumeRetry");
  // 重写回线程未退出（RetryStopped = 0）或核对未改状态即失败（任一关输出收口标志不成立）-> 保持 RETRY 留待下次上电重试。
  Check(RkgDispCalcResumePort0FailAction(0u, 0u, 0u, 1u) == RKG_DISP_RESUME_P0FAIL_RETRY &&
            RkgDispCalcResumePort0FailAction(0u, 1u, 1u, 0u) == RKG_DISP_RESUME_P0FAIL_RETRY &&
            RkgDispCalcResumePort0FailAction(1u, 0u, 1u, 0u) == RKG_DISP_RESUME_P0FAIL_RETRY &&
            RkgDispCalcResumePort0FailAction(1u, 1u, 0u, 0u) == RKG_DISP_RESUME_P0FAIL_RETRY &&
            RkgDispCalcResumePort0FailAction(1u, 1u, 1u, 1u) == RKG_DISP_RESUME_P0FAIL_RETRY,
        "resume port 0 failure without shutoff (retry thread not exited or check failed) stays RETRY");

  // ---- 7. 息屏期间正常拔线后再收到 SetTimings(Active = 1)：不误判为唤醒失败 ----
  // 息屏期间正常拔线后 Tgt[0].Connected = 0、Port0PwrDisc = 0；SetTimings(Active = 1) 中 RkgDispPowerCheck 返回 DONE
  // 并置 Port0LeftOff = 1、Ok = TRUE（并未因上电失败排队断开，OutWakeFailedDisc = FALSE），路径状态保持 0xE 不误改 0xD。
  StIn[0].Target = RKG_DISP_PORT1;
  StIn[0].Update = 0u;
  StIn[0].Active = 1u;
  StIn[0].Copy = 1u;
  StIn[1].Target = RKG_DISP_PORT0;
  StIn[1].Update = 0u;
  StIn[1].Active = 1u;
  StIn[1].Copy = 1u;
  Check(RkgDispCalcSetTimingPaths(StIn, 2u, StOut, 2u, HOST_TGT_HDMI, CurEnc, CurBits, &Rej) == RKG_DISP_SET_TIMING_OK &&
            RkgDispCalcPort0Connected(0x7u, 0u, 0u) == 0u &&
            RkgDispCalcSetTimingPathStatus(StOut[1].Update, 0u, 1u, 0u) == 0xEu &&
            RkgDispCalcSetTimingPathStatus(StOut[1].Update, 0u, 1u, 1u) == 0xDu &&
            RkgDispCalcPort0DiscDispatch(0u, 0u, 0u, 1u) == RKG_DISP_P0DISC_ACT_NONE,
        "normal unplug during display-off followed by SetTimings Active=1 keeps 0xE when OutWakeFailedDisc is FALSE");

  // ---- 8. 关输出的原子写序；Commit（如 MCC_IGNORE）重新点亮端口 0 不改连接态 ----
  // 关输出先置 Port0PwrDisc = 1 再清 Connected = 0（中间态 (Connected=1, PwrDisc=1) 仍一致报 1，终态 (0, 1) 一致报 0）。
  Check(RkgDispCalcPort0Connected(0x7u, 1u, 1u) == 1u &&
            RkgDispCalcPort0Connected(0x2u, 1u, 1u) == 1u &&
            RkgDispCalcPort0Connected(0x0u, 1u, 1u) == 1u &&
            RkgDispCalcPort0Connected(0x7u, 0u, 1u) == 0u &&
            RkgDispCalcPort0Connected(0x2u, 0u, 1u) == 0u &&
            RkgDispCalcPort0Connected(0x0u, 0u, 1u) == 0u,
        "shutoff (PwrDisc=1 -> Connected=0) has tear-free visibility");
  // 重新点亮（RkgDispPort0TryModeLocked）成功：Tgt[0].Connected 保持原值，只在点亮前 Port0PwrDisc 为 1 时清它。
  // 开发板实测失败处置之后的状态 (Connected 0, PwrDisc 1)、物理显示器仍接着（SOC_STATUS1 0x1d3fe270，HPD 去抖稳定为 1、
  // 不翻转）：线程在采端口 0（0x7）时点亮后仍报 0，直到下一次 HPD 翻转、HdmiTestMask 边沿或重启设备；
  // 线程不采端口 0（0x2、0）时没有插拔依据，PwrDisc 清掉后按恒连接的口径回到 1。
  {
    uint32_t RelitConn = 0u;
    uint32_t RelitPwrDisc = 1u;
    RKG_DISP_HPD_DEB_N RelitDeb = RKG_DISP_HPD_DEB_N_INIT;
    int      RelitChg = 0;

    (void)RkgDispHpdDebStepN(&RelitDeb, (int)RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0),
                             RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
    // 点亮成功：与驱动相同，Connected 不动，PwrDisc 只在为 1 时清 0。
    if (RelitPwrDisc == 1u) {
      RelitPwrDisc = 0u;
    }
    for (Tick = 0u; Tick < 32u; Tick++) {
      if (RkgDispHpdDebStepN(&RelitDeb, (int)RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0),
                             RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES) != -1) {
        RelitChg = 1;
      }
    }
    Check(RelitConn == 0u && RelitPwrDisc == 0u && RelitChg == 0 &&
              RkgDispCalcPort0Connected(0x7u, RelitConn, RelitPwrDisc) == 0u &&
              RkgDispCalcPort0QueryConn(0x7u, RelitConn, RelitPwrDisc, 1u) == 0u &&
              RkgDispCalcConnMask(0x7u, RkgDispCalcPort0Connected(0x7u, RelitConn, RelitPwrDisc), 1u, 0u, 0u) == 0x2u,
          "relight after power-on failure (polled, hpd steady high 0x1d3fe270): Connected stays 0, child 0 and 0xE03 stay 0");
    Check(RkgDispCalcPort0Connected(0x2u, RelitConn, RelitPwrDisc) == 1u &&
              RkgDispCalcPort0Connected(0x0u, RelitConn, RelitPwrDisc) == 1u,
          "relight after power-on failure (port 0 not polled): PwrDisc cleared, child 0 reported 1 as always-connected");
    // 正常状态下的换模式点亮 (Connected 1, PwrDisc 0)：两项都不变，三种 HpdPorts 均报 1。
    Check(RkgDispCalcPort0Connected(0x7u, 1u, 0u) == 1u &&
              RkgDispCalcPort0Connected(0x2u, 1u, 0u) == 1u &&
              RkgDispCalcPort0Connected(0x0u, 1u, 0u) == 1u,
          "mode set relight with Connected 1 and PwrDisc 0 leaves both unchanged and reports 1");
    // 点亮之后真实 HPD 翻转（实测拔线 0x1de24240 8 拍 -> 插回 0x1d3fe270 2 拍）才重新算接上。
    for (Tick = 0u; Tick < RKG_DISP_HPD_PORT0_OFF_SAMPLES; Tick++) {
      (void)RkgDispHpdDebStepN(&RelitDeb, (int)RkgDispCalcHpdLevel(0x1DE24240u, RKG_DISP_PORT0),
                               RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
    }
    for (Tick = 0u; Tick < RKG_DISP_HPD_PORT0_ON_SAMPLES; Tick++) {
      if (RkgDispHpdDebStepN(&RelitDeb, (int)RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0),
                             RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES) == 1) {
        RelitConn = 1u;
      }
    }
    Check(RelitConn == 1u && RkgDispCalcPort0Connected(0x7u, RelitConn, RelitPwrDisc) == 1u,
          "after the relight only a real HPD edge (unplug 8 samples, replug 2 samples) reconnects child 0");
  }

  // ---- 9. 0xE03 连接查询在 Port0Hotplug = 0 与工作项模式下与 RkgDispPort0Connected 同口径（RkgDispCalcPort0QueryConn） ----
  // 开发板实测 SOC_STATUS1 = 0x1d3fe270（bit16 = 1，物理显示器仍接）与 0x1de24240（bit16 = 0）。
  {
    uint32_t HpdHigh = RkgDispCalcHpdLevel(0x1D3FE270u, RKG_DISP_PORT0);
    uint32_t HpdLow = RkgDispCalcHpdLevel(0x1DE24240u, RKG_DISP_PORT0);

    Check(HpdHigh == 1u && HpdLow == 0u &&
              RkgDispCalcPort0QueryConn(0x2u, 0u, 0u, HpdHigh) == 1u &&
              RkgDispCalcPort0QueryConn(0x2u, 0u, 0u, HpdLow) == 0u &&
              RkgDispCalcPort0QueryConn(0x0u, 0u, 0u, HpdHigh) == 1u &&
              RkgDispCalcPort0QueryConn(0x0u, 0u, 0u, HpdLow) == 0u,
          "0xE03 port 0 query without power-fail disconnect (Port0PwrDisc 0) follows hardware HPD when unpolled");
    Check(RkgDispCalcPort0QueryConn(0x2u, 0u, 1u, HpdHigh) == 0u &&
              RkgDispCalcPort0QueryConn(0x0u, 0u, 1u, HpdHigh) == 0u &&
              RkgDispCalcPort0QueryConn(0x7u, 0u, 1u, HpdHigh) == 0u &&
              RkgDispCalcConnMask(0x7u, RkgDispCalcPort0QueryConn(0x2u, 0u, 1u, HpdHigh), 1u, 0u, 0u) == 0x2u &&
              RkgDispCalcConnMask(0x7u, RkgDispCalcPort0QueryConn(0x0u, 0u, 1u, HpdHigh), 1u, 0u, 0u) == 0x2u,
          "0xE03 port 0 query under power-on failure (Port0PwrDisc 1, Connected 0) reports 0 across HpdPorts 0x7, 0x2 and 0");
    Check(RkgDispCalcPort0QueryConn(0x7u, 1u, 0u, HpdLow) == 1u &&
              RkgDispCalcPort0QueryConn(0x2u, 1u, 0u, HpdHigh) == 1u &&
              RkgDispCalcPort0QueryConn(0x0u, 1u, 0u, HpdHigh) == 1u &&
              RkgDispCalcConnMask(0x7u, RkgDispCalcPort0QueryConn(0x2u, 1u, 0u, HpdHigh), 1u, 0u, 0u) == 0x3u,
          "0xE03 port 0 query returns 1 and mask 0x3 once relit or restarted (Connected 1, Port0PwrDisc 0)");
  }
}

// =====================================================================================================================
// SetVidPnSourceVisibility(FALSE) 等锁存判定与受控只读页错误注入规划
// =====================================================================================================================
void
TestVisCloseAndFaultTest (void)
{
  RKG_DISP_FAULTTEST_PLAN FP;

  Section("vis close and vopmmu fault test");

  // 1. 开发板实测 SetVidPnSourceVisibility(source 0 -> visible 0, irql 0)：端口 1 在出帧（PortReady = 1, VpStandby = 0）、
  //    CLUSTER1 使能（WinEnabled = 1）时必须写关窗并等 CFG_DONE 自清再返回，防止紧随其后的 UNMAP #9 让 AFBC 读到哑页。
  Check(RkgDispCalcVisCloseAction(1u, 0u, 1u, 0u) == RKG_DISP_VIS_CLOSE_WAIT &&
            RkgDispCalcVisCloseAction(1u, 0u, 0u, 1u) == RKG_DISP_VIS_CLOSE_WAIT,
        "[board e680] visibility -> 0 on live scanning port with window on or cfg_done pending: write close and wait");
  Check(RkgDispCalcVisCloseAction(1u, 0u, 0u, 0u) == RKG_DISP_VIS_CLOSE_ALREADY,
        "visibility -> 0 after all-planes-off already latched WIN_EN = 0 (cfg_done 0): no duplicate commit wait");
  Check(RkgDispCalcVisCloseAction(1u, 1u, 1u, 0u) == RKG_DISP_VIS_CLOSE_NOWAIT &&
            RkgDispCalcVisCloseAction(1u, 1u, 0u, 0u) == RKG_DISP_VIS_CLOSE_ALREADY &&
            RkgDispCalcVisCloseAction(0u, 0u, 1u, 0u) == RKG_DISP_VIS_CLOSE_SKIP,
        "vp in standby -> NOWAIT / ALREADY; unready or powered-off port -> SKIP");

  // 2. Parameters\VopMmuFaultTest：缺省 0、其它非 1、2 的值、未就绪、已执行、不出帧或候选窗口已开着时一律不触发。
  Check(RkgDispCalcVopMmuFaultTestPlan(0u, 1u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u && FP.Run == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(3u, 1u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(0xFFFFFFFFu, 1u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(1u, 0u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(2u, 0u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(1u, 1u, 1u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(2u, 1u, 1u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(1u, 1u, 0u, 1u, 0u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(2u, 1u, 0u, 1u, 0u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(1u, 1u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 1u, &FP) == 0u &&
            RkgDispCalcVopMmuFaultTestPlan(2u, 1u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 1u, &FP) == 0u,
        "VopMmuFaultTest off/not 1 or 2, vop_mmu not ready, already done, port halted or candidate busy -> 0 writes");

  // 3. VopMmuFaultTest = 1：端口 1（CLUSTER1 桌面）选底槽空闲 ESMART0 读 0x00001000（保护区间 0..4 MiB）并配关窗 2 笔；
  //    端口 0（CLUSTER2 桌面）选底槽空闲 ESMART2。
  Check(RkgDispCalcVopMmuFaultTestPlan(1u, 1u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 1u &&
            FP.Run == 1u && FP.Win == RKG_DISP_WIN_ESMART0 && FP.Iova == 0x00001000ull &&
            FP.OpenCount == RKG_DISP_LAYER_WRITES && FP.CloseCount == 2u &&
            FP.CloseWrites[0].Off == 0x1810u && FP.CloseWrites[0].Val == 0u,
        "[board e680 port 1] VopMmuFaultTest = 1 on CLUSTER1 desktop picks idle ESMART0 reading 0x00001000 then closes");
  Check(RkgDispCalcVopMmuFaultTestPlan(1u, 1u, 0u, 0u, 1u, RKG_DISP_WIN_CLUSTER2, 0u, &FP) == 1u &&
            FP.Win == RKG_DISP_WIN_ESMART2 && FP.CloseWrites[0].Off == 0x1C10u,
        "port 0 on CLUSTER2 desktop picks idle ESMART2 reading 0x00001000 then closes");

  // 4. VopMmuFaultTest = 2：只有第二个口的 ESMART0（AXI0，组 0）读目录项无效的 0x3FC00000——开发板实测那次致命故障的
  //    诱因就是光圈基址之下的读（组 0 读 0x3FA8C180、组 1 读 0x3FA7C080，目录项 0xFE）；开窗 11 笔里
  //    MST 一笔写 0x3FC00000、使能一笔置 WIN_EN，关窗仍 2 笔。
  Check(RkgDispCalcVopMmuFaultTestPlan(2u, 1u, 0u, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u, &FP) == 1u &&
            FP.Run == 1u && FP.Win == RKG_DISP_WIN_ESMART0 && FP.Iova == 0x3FC00000ull &&
            FP.OpenCount == RKG_DISP_LAYER_WRITES &&
            FP.OpenWrites[5].Off == 0x1800u + RKG_DISP_WIN_YRGB_MST_OFF && FP.OpenWrites[5].Val == 0x3FC00000u &&
            FP.OpenWrites[9].Val == RKG_DISP_LAYER_WIN_EN && FP.CloseCount == 2u &&
            FP.CloseWrites[0].Off == 0x1800u + RKG_DISP_WIN_REGION0_CTRL_OFF && FP.CloseWrites[0].Val == 0u,
        "[board e735 pkg32] VopMmuFaultTest = 2 on port 1 selects ESMART0, writes MST 0x3FC00000 with WIN_EN, closes "
        "after one frame");
  Check(RkgDispCalcVopMmuFaultTestWin(2u, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1) == RKG_DISP_WIN_ESMART0 &&
            RkgDispCalcVopMmuFaultTestWin(2u, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER2) == RKG_DISP_WIN_ESMART0 &&
            RkgDispCalcVopMmuFaultTestWin(2u, RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2) == 0u &&
            RkgDispCalcVopMmuFaultTestWin(2u, RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER1) == 0u &&
            RkgDispCalcVopMmuFaultTestWin(1u, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1) == RKG_DISP_WIN_ESMART0 &&
            RkgDispCalcVopMmuFaultTestWin(0u, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1) == 0u &&
            RkgDispCalcVopMmuFaultTestWin(3u, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1) == 0u,
        "VopMmuFaultTest = 2 picks ESMART0 on port 1 whatever the desktop window is, and nothing on port 0; 0 and 3 pick "
        "nothing");
  Check(RkgDispCalcVopMmuFaultTestPlan(2u, 1u, 0u, 0u, 1u, RKG_DISP_WIN_CLUSTER2, 0u, &FP) == 0u && FP.Run == 0u,
        "VopMmuFaultTest = 2 does not inject on port 0: the second port is the one whose ESMART0 reads group 0");
  Check(RKG_DISP_FAULTTEST_IOVA2 == 0x3FC00000ull && (RKG_DISP_FAULTTEST_IOVA2 >> 22) == 0xFFu &&
            (RKG_DISP_FAULTTEST_IOVA2 & (RKG_DISP_PA_PAGE_MASK)) == 0u &&
            RKG_DISP_FAULTTEST_SWITCH1 == 1u && RKG_DISP_FAULTTEST_SWITCH2 == 2u,
        "[board e735 pkg32] the injected address 0x3FC00000 is page aligned, sits in directory entry 0xFF and is outside "
        "the aperture [0x40000000, 0x80000000)");
}

// =====================================================================================================================
// 整卡复位返回之前的关窗计划与窗口归属
// =====================================================================================================================
// 开发板实测输入（整卡复位时的现状）：OVL_PORT_SEL 0xa5a47730；第二个口 VP1 出帧、桌面 CLUSTER1（AFBC）扫描
// 0x41030000（光圈 [0x40000000, 0x80000000) 里 UNMAP #4 撤下的那一块，2072 页）；第一个口 VP2 不出帧、桌面 CLUSTER2
// 扫描固件帧缓冲 0xe74d0000（恒等窗口）；光标 ESMART3 在驱动自管区的光标缓冲 0x00400000。
#define TDR_PORTSEL     0xa5a47730u
#define TDR_AP_BASE     0x40000000ull
#define TDR_AP_SIZE     0x40000000ull

static void
TdrWinSet (RKG_DISP_TDR_WIN_IN *W, uint32_t Win, uint32_t On, uint32_t Scanning, uint64_t Yrgb, uint64_t Cbcr,
           uint64_t Hdr)
{
  memset(W, 0, sizeof(*W));
  W->Win = Win;
  W->On = On;
  W->Vp = RkgDispCalcLayerWinOwner(TDR_PORTSEL, Win);
  W->Scanning = Scanning;
  W->Addr[RKG_DISP_TDR_ADDR_YRGB] = Yrgb;
  W->Addr[RKG_DISP_TDR_ADDR_CBCR] = Cbcr;
  W->Addr[RKG_DISP_TDR_ADDR_HDR] = Hdr;
}

void
TestTdrScanClose (void)
{
  RKG_DISP_TDR_CLOSE_IN   In;
  RKG_DISP_TDR_CLOSE_PLAN P;

  Section("tdr scanout close");

  // 1. 归属按窗口表的归属字段序号（PortOffset）取：CLUSTER1 [19:18] = 1、CLUSTER2 [21:20] = 2、ESMART3 [31:30] = 2、
  //    CLUSTER0 [17:16] = 0、ESMART0 [25:24] = 1。不认识的窗口回 NONE。
  Check(RkgDispCalcLayerWinOwner(TDR_PORTSEL, RKG_DISP_WIN_CLUSTER1) == RKG_DISP_VP1 &&
            RkgDispCalcLayerWinOwner(TDR_PORTSEL, RKG_DISP_WIN_CLUSTER2) == RKG_DISP_VP2 &&
            RkgDispCalcLayerWinOwner(TDR_PORTSEL, RKG_DISP_WIN_ESMART3) == RKG_DISP_VP2 &&
            RkgDispCalcLayerWinOwner(TDR_PORTSEL, RKG_DISP_WIN_CLUSTER0) == RKG_DISP_VP0 &&
            RkgDispCalcLayerWinOwner(TDR_PORTSEL, RKG_DISP_WIN_ESMART0) == RKG_DISP_VP1 &&
            RkgDispCalcLayerWinOwner(TDR_PORTSEL, 0xFFu) == RKG_DISP_LAYER_OWNER_NONE,
        "[board pkg23] ovl_port_sel 0xa5a47730: cluster1 -> vp1, cluster2 -> vp2, esmart3 -> vp2, cluster0 -> vp0, "
        "esmart0 -> vp1; unknown window -> none");

  // 2. 开发板实测的复位现状：只关 CLUSTER1、等 VP1；CLUSTER2（固件画面）与 ESMART3（光标）不关；VP2 不发 CFG_DONE。
  memset(&In, 0, sizeof(In));
  In.MmuReady = 1u;
  In.ApertureBase = TDR_AP_BASE;
  In.ApertureSize = TDR_AP_SIZE;
  TdrWinSet(&In.Win[0], RKG_DISP_WIN_CLUSTER1, 1u, 1u, 0x41030000ull, 0ull, 0x41030000ull);
  TdrWinSet(&In.Win[1], RKG_DISP_WIN_CLUSTER2, 1u, 0u, 0xe74d0000ull, 0ull, 0ull);
  TdrWinSet(&In.Win[2], RKG_DISP_WIN_ESMART3, 1u, 0u, 0x00400000ull, 0ull, 0ull);
  TdrWinSet(&In.Win[3], RKG_DISP_WIN_ESMART0, 0u, 1u, 0x40818000ull, 0ull, 0ull);
  In.Count = 4u;
  Check(RkgDispCalcTdrScanClose(&In, &P) == 1u && P.CloseMask == 0x1u &&
            P.CfgVpMask == (1u << RKG_DISP_VP1) && P.WaitVpMask == (1u << RKG_DISP_VP1) &&
            P.HitAddr[0] == 0x41030000ull && P.HitAddr[1] == 0ull && P.HitAddr[2] == 0ull,
        "[board pkg23] tdr reset: close cluster1 at 0x41030000 and wait on vp1; cluster2 at firmware 0xe74d0000, "
        "cursor esmart3 at 0x00400000 and disabled esmart0 stay");

  // 3. 色度地址在光圈之内、亮度地址不在：关（命中的是色度地址）。
  memset(&In, 0, sizeof(In));
  In.MmuReady = 1u;
  In.ApertureBase = TDR_AP_BASE;
  In.ApertureSize = TDR_AP_SIZE;
  TdrWinSet(&In.Win[0], RKG_DISP_WIN_ESMART0, 1u, 1u, 0xe74d0000ull, 0x41030000ull, 0ull);
  In.Count = 1u;
  Check(RkgDispCalcTdrScanClose(&In, &P) == 1u && P.CloseMask == 0x1u && P.HitAddr[0] == 0x41030000ull &&
            P.WaitVpMask == (1u << RKG_DISP_VP1),
        "chroma address 0x41030000 inside the aperture with luma 0xe74d0000 outside: close and wait");

  // 4. AFBC 头地址在光圈之内、YRGB_MST 不在：关。光圈末页之后（0x80000000）不关。
  TdrWinSet(&In.Win[0], RKG_DISP_WIN_CLUSTER1, 1u, 1u, 0xe74d0000ull, 0ull, 0x7ffff000ull);
  Check(RkgDispCalcTdrScanClose(&In, &P) == 1u && P.HitAddr[0] == 0x7ffff000ull,
        "afbc header pointer on the last aperture page with mst outside: close");
  TdrWinSet(&In.Win[0], RKG_DISP_WIN_CLUSTER1, 1u, 1u, 0x80000000ull, 0ull, 0x80000000ull);
  Check(RkgDispCalcTdrScanClose(&In, &P) == 0u && P.CloseMask == 0u && P.CfgVpMask == 0u,
        "addresses at the aperture end 0x80000000: nothing closed");

  // 5. 端口不出帧：关但不等。
  TdrWinSet(&In.Win[0], RKG_DISP_WIN_CLUSTER2, 1u, 0u, 0x40000000ull, 0ull, 0ull);
  Check(RkgDispCalcTdrScanClose(&In, &P) == 1u && P.CfgVpMask == (1u << RKG_DISP_VP2) && P.WaitVpMask == 0u,
        "vp not scanning: close written to the shadow registers, cfg_done sent, no wait");

  // 6. IOMMU 没有就绪，或没有光圈规划：什么都不关。
  TdrWinSet(&In.Win[0], RKG_DISP_WIN_CLUSTER1, 1u, 1u, 0x41030000ull, 0ull, 0x41030000ull);
  In.MmuReady = 0u;
  Check(RkgDispCalcTdrScanClose(&In, &P) == 0u && P.CloseMask == 0u && P.CfgVpMask == 0u && P.WaitVpMask == 0u,
        "vop_mmu not ready: nothing closed");
  In.MmuReady = 1u;
  In.ApertureBase = 0ull;
  In.ApertureSize = 0ull;
  Check(RkgDispCalcTdrScanClose(&In, &P) == 0u && P.CloseMask == 0u,
        "no aperture plan (size 0): nothing closed");

  // 7. 归属 VP3 的窗口（本驱动不用）不关；空入参不写计划之外的位。
  In.ApertureBase = TDR_AP_BASE;
  In.ApertureSize = TDR_AP_SIZE;
  In.Win[0].Vp = RKG_DISP_VP3;
  Check(RkgDispCalcTdrScanClose(&In, &P) == 0u && P.CloseMask == 0u, "window owned by vp3: not closed");
  Check(RkgDispCalcTdrScanClose(NULL, &P) == 0u && P.CloseMask == 0u && RkgDispCalcTdrScanClose(&In, NULL) == 0u,
        "null input or output: 0 and an empty plan");

  // 8. VP2 是否出帧取数（RkgDispCalcVp2Scanning）：停扫描读窗口之前的等待、页错误注入选口与平面全关的口就绪共用这
  //    一份判据。第一组是开发板实测（第 27 包）：第一个口没有像素时钟（接管时 PHY0 的快照说 phy0 不出像素时钟，
  //    Port0VpStandby 为 1），PortPowerOff 与 Port0LeftOff 都是 0，VP2 的 DSP_CTRL 读回 0x0000000f（不带待机位 bit31），
  //    固件扫描地址 0x00000000e6030000 可用（同一次停设备那一行写的 `firmware scan address 0x00000000e6030000`）；
  //    期望 0，即不等 VP2 那一笔提交。
  Check(RkgDispCalcVp2Scanning(1u, 0u, 0u, 1u, 0x0000000Fu) == 0u,
        "[board pkg27] fw scan addr usable, port 0 off 0, Port0LeftOff 0, Port0VpStandby 1, dsp_ctrl 0x0000000f: vp2 not "
        "scanning (phy0 drives no pixel clock)");
  Check(RkgDispCalcVp2Scanning(1u, 0u, 0u, 0u, 0x0000000Fu) == 1u,
        "dsp_ctrl 0x0000000f without the standby bit and a pixel clock: vp2 scanning");
  Check(RkgDispCalcVp2Scanning(1u, 0u, 0u, 0u, 0x8000000Fu) == 0u,
        "dsp_ctrl 0x8000000f (bit31 standby): vp2 not scanning");
  Check(RkgDispCalcVp2Scanning(0u, 0u, 0u, 0u, 0x0000000Fu) == 0u,
        "no usable firmware scan address (not taken over): vp2 not scanning");
  Check(RkgDispCalcVp2Scanning(1u, 1u, 0u, 0u, 0x0000000Fu) == 0u, "port 0 powered off: vp2 not scanning");
  Check(RkgDispCalcVp2Scanning(1u, 0u, 1u, 0u, 0x0000000Fu) == 0u, "port 0 left off: vp2 not scanning");

  // 9. 与另外两个共用判据的口径一致：FwScanUsable 的 2 档与三项待机、待机位的 16 种组合共 32 组，
  //    RkgDispCalcVp2Scanning 必须等于「RkgDispCalcReadyMask 的端口 0 一位为 1、PortPowerOff 为 0、bit31 为 0」，
  //    也必须等于「FwScanUsable 非 0、RkgDispCalcPort0NotScanning 为 0、bit31 为 0」。
  {
    uint32_t Fw;
    uint32_t Off;
    uint32_t Left;
    uint32_t Sby;
    uint32_t Bit;
    uint32_t Bad = 0u;

    for (Fw = 0u; Fw < 2u; Fw++) {
      for (Off = 0u; Off < 2u; Off++) {
        for (Left = 0u; Left < 2u; Left++) {
          for (Sby = 0u; Sby < 2u; Sby++) {
            for (Bit = 0u; Bit < 2u; Bit++) {
              uint32_t DspCtrl = (Bit != 0u) ? 0x8000000Fu : 0x0000000Fu;
              uint32_t Got = RkgDispCalcVp2Scanning(Fw, Off, Left, Sby, DspCtrl);
              uint32_t Ready = RkgDispCalcReadyMask(Fw, Left, Sby, 0u, 0u) & RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
              uint32_t FromReady = (Ready != 0u && Off == 0u && Bit == 0u) ? 1u : 0u;
              uint32_t FromNotScan =
                  (Fw != 0u && RkgDispCalcPort0NotScanning(Off, Left, Sby) == 0u && Bit == 0u) ? 1u : 0u;

              if (Got != FromReady || Got != FromNotScan) {
                Bad++;
              }
            }
          }
        }
      }
    }
    Check(Bad == 0u,
          "all 32 combinations of fw scan, power off, left off, Port0VpStandby and bit31 agree with "
          "RkgDispCalcReadyMask port 0 and RkgDispCalcPort0NotScanning");
  }
}

// =====================================================================================================================
// DSP-SCAN-FLIP all off standby：平面全关时等不等本口 CFG_DONE 的那一项
// =====================================================================================================================
// 驱动在 RkgDispMpoAllOffSync 里把 RkgDispCalcMpoAllOffVpStandby 的结论交给 RkgDispCalcMpoAllOffPlan 的 In.VpStandby。
// 第一个口的那一项取停扫描同一判据（RkgDispCalcVp2Scanning）的反值，第二个口仍看 VP1 DSP_CTRL 的待机位 bit31。
// DSP_CTRL 的读回取开发板实测值（出图 0x0001000f、0x0000000f，VP2 与 VP1 待机 0x8001000f）：第一个口的两组见
// docs/display/hdmi/port0-mode-switch/testing.md 的 DSP-HDMI-P0SW port0 close wait 与 docs/display/monitors/hotplug/testing.md
// （0x0001000f 两边、写过 1、放开 0 判 NO_CLOCK）。
void
TestMpoAllOffVpStandby (void)
{
  RKG_DISP_MPO_ALLOFF_IN   In;
  RKG_DISP_MPO_ALLOFF_PLAN Plan;
  uint32_t                 Scan1;
  uint32_t                 Scan2;
  uint32_t                 Scan3;
  uint32_t                 Wait[3];
  uint32_t                 I;

  Section("DSP-SCAN-FLIP all off standby");

  // 1. 开发板实测：第一个口已接管、Port0VpStandby = 1（PHY0 不出像素时钟）、VP2 的 DSP_CTRL 读回 0x0001000f（不带待机位
  //    bit31）→ VP2 不在出帧，关桌面窗口之后不等它。改动前只看 bit31，这一格判成"等"，白等满轮询预算。
  Scan1 = RkgDispCalcVp2Scanning(1u, 0u, 0u, 1u, 0x0001000Fu);
  Check(Scan1 == 0u && RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, Scan1, 0u) == 1u,
        "[board] fw scan usable, Port0VpStandby 1, dsp_ctrl 0x0001000f: vp2 not scanning (%lu), port 0 does not wait for "
        "cfg_done (want 1)",
        (ULONG)Scan1);

  // 2. 开发板实测：Port0VpStandby = 0、DSP_CTRL 读回 0x8001000f（待机位 bit31）→ 不在出帧，不等。与改动前相同。
  Scan2 = RkgDispCalcVp2Scanning(1u, 0u, 0u, 0u, 0x8001000Fu);
  Check(Scan2 == 0u && RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, Scan2, 0u) == 1u,
        "[board] dsp_ctrl 0x8001000f (bit31): vp2 not scanning (%lu), port 0 does not wait", (ULONG)Scan2);

  // 3. 开发板实测：Port0VpStandby = 0、DSP_CTRL 读回 0x0001000f 与 0x0000000f（出图两种取值）→ 在出帧，等。与改动前
  //    相同。
  Scan3 = RkgDispCalcVp2Scanning(1u, 0u, 0u, 0u, 0x0001000Fu);
  Check(Scan3 == 1u && RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, Scan3, 0u) == 0u,
        "[board] dsp_ctrl 0x0001000f with a pixel clock: vp2 scanning (%lu), port 0 waits for cfg_done",
        (ULONG)Scan3);
  Check(RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, RkgDispCalcVp2Scanning(1u, 0u, 0u, 0u, 0x0000000Fu), 0u) == 0u,
        "[board] dsp_ctrl 0x0000000f with a pixel clock: vp2 scanning, port 0 waits for cfg_done");

  // 4. 判据的前两项各一格：未接管（固件扫描地址不可用）、PortPowerOff[0] = 1、Port0LeftOff = 1 → 不等。DSP_CTRL 取
  //    0x0001000f（不带待机位）：改动前这三格都判成"等"。
  Check(RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, RkgDispCalcVp2Scanning(0u, 0u, 0u, 0u, 0x0001000Fu), 0u) == 1u,
        "no usable firmware scan address (not taken over): port 0 does not wait");
  Check(RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, RkgDispCalcVp2Scanning(1u, 1u, 0u, 0u, 0x0001000Fu), 0u) == 1u,
        "port 0 powered off: port 0 does not wait");
  Check(RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, RkgDispCalcVp2Scanning(1u, 0u, 1u, 0u, 0x0001000Fu), 0u) == 1u,
        "port 0 left off: port 0 does not wait");

  // 5. 第二个口只看 VP1 DSP_CTRL 的待机位，与第一个口那一支无关：0x8001000f 不等、0x0001000f 等。开发板实测两种取值，
  //    改动前后相同；传进第一个口的判据（0，即"没有扫描"）对这一支没有影响。
  Check(RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT1, 0u, 0x8001000Fu) == 1u,
        "[board] port 1: vp1 dsp_ctrl 0x8001000f (bit31): does not wait");
  Check(RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT1, 0u, 0x0001000Fu) == 0u,
        "[board] port 1: vp1 dsp_ctrl 0x0001000f without bit31: waits");
  Check(RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT1, 1u, 0x0001000Fu) == 0u,
        "port 1: the first port's scanning verdict does not change this branch");

  // 6. 组合：第 1～3 格的结论作为 In.VpStandby 交给关窗计划（桌面窗口 CLUSTER1 在光圈之内、状态 PASSIVE）：
  //    WaitCfgDone 依次 0、0、1，CloseDesktop 三格都是 1（关窗照写，口恢复出帧的第一帧就是关着的）。
  Wait[0] = RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, Scan1, 0u);
  Wait[1] = RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, Scan2, 0u);
  Wait[2] = RkgDispCalcMpoAllOffVpStandby(RKG_DISP_PORT0, Scan3, 0u);
  for (I = 0u; I < 3u; I++) {
    static const uint32_t WantWait[3] = { 0u, 0u, 1u };

    memset(&In, 0, sizeof(In));
    In.Version = 3u;
    In.PlaneCount = 0u;
    In.Port = RKG_DISP_PORT0;
    In.DeskWin = RKG_DISP_WIN_CLUSTER1;
    In.PortReady = 1u;
    In.VpStandby = Wait[I];
    In.Passive = 1u;
    In.DeskWinOn = 1u;
    In.MmuReady = 1u;
    In.DeskScanAddr = 0x41030000ull;
    In.ApertureBase = TDR_AP_BASE;
    In.ApertureSize = TDR_AP_SIZE;
    Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_ZERO && Plan.Desk == RKG_DISP_ALLOFF_DESK_CLOSE &&
              Plan.CloseDesktop == 1u && Plan.CfgDone == RKG_DISP_CFG_DONE_VP2 && Plan.WaitCfgDone == WantWait[I],
          "all off cell %lu (vp standby %lu): close the desktop window and cfg_done 0x%08x, wait %lu (want %lu)",
          (ULONG)I, (ULONG)Wait[I], (ULONG)Plan.CfgDone, (ULONG)Plan.WaitCfgDone, (ULONG)WantWait[I]);
  }
}

// =====================================================================================================================
// DSP-TOP-RST plan：显示引擎复位的判定次序、DDI 返回值、步骤表与等提交位上限
// =====================================================================================================================
// 驱动的 RkgDispEngineReset 按 RkgDispCalcEngineResetPlan 的结论与步骤表逐步做，一处拒绝不再看后面。这里只核判定与
// 表本身，不碰硬件。帧长取板上两个口 1080p60 的实测值 166667（100 ns，见 dispout_calc.c 的 RkgDispCalcRefreshHz）。
static void
RstFill (RKG_DISP_RST_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->HaveDisp = 1u;
  In->GpuDisplay = 1u;
  In->VopMapped = 1u;
  In->LitMask = RKG_DISP_TGT_MASK_ALL;
  In->IommuOn = 1u;
  In->Period100ns[RKG_DISP_PORT0] = 166667u;
  In->Period100ns[RKG_DISP_PORT1] = 166667u;
}

// 判定那一格成立、且非 RUN 的结论一步都不做（StepCount 为 0）。回 1 = 与 Code 相同。
static int
RstPlanOf (RKG_DISP_RST_IN *In, RKG_DISP_RST_PLAN *P, uint32_t Code)
{
  if (RkgDispCalcEngineResetPlan(In, P) != 1u) {
    return 0;
  }
  if (P->Code != Code) {
    return 0;
  }
  return (Code != RKG_DISP_RST_RUN && P->StepCount != 0u) ? 0 : 1;
}

static int
RstStepsSame (const RKG_DISP_RST_PLAN *P, const uint32_t *Want, uint32_t WantN)
{
  uint32_t I;

  if (P->StepCount != WantN) {
    return 0;
  }
  for (I = 0u; I < WantN; I++) {
    if (P->Steps[I] != Want[I]) {
      return 0;
    }
  }
  return 1;
}

void
TestEngineResetPlan (void)
{
  static const uint32_t Full[9] = { RKG_DISP_RST_STEP_HOLD, RKG_DISP_RST_STEP_PORTS, RKG_DISP_RST_STEP_IOMMU_OFF,
                                    RKG_DISP_RST_STEP_READ, RKG_DISP_RST_STEP_AXI, RKG_DISP_RST_STEP_COMPARE,
                                    RKG_DISP_RST_STEP_IOMMU_ON, RKG_DISP_RST_STEP_RELIGHT, RKG_DISP_RST_STEP_VERDICT };
  static const uint32_t NoMmu[7] = { RKG_DISP_RST_STEP_HOLD, RKG_DISP_RST_STEP_PORTS, RKG_DISP_RST_STEP_READ,
                                     RKG_DISP_RST_STEP_AXI, RKG_DISP_RST_STEP_COMPARE, RKG_DISP_RST_STEP_RELIGHT,
                                     RKG_DISP_RST_STEP_VERDICT };
  static const uint32_t NoPorts[8] = { RKG_DISP_RST_STEP_HOLD, RKG_DISP_RST_STEP_IOMMU_OFF, RKG_DISP_RST_STEP_READ,
                                       RKG_DISP_RST_STEP_AXI, RKG_DISP_RST_STEP_COMPARE, RKG_DISP_RST_STEP_IOMMU_ON,
                                       RKG_DISP_RST_STEP_RELIGHT, RKG_DISP_RST_STEP_VERDICT };
  static const uint32_t NoPortsMmu[6] = { RKG_DISP_RST_STEP_HOLD, RKG_DISP_RST_STEP_READ, RKG_DISP_RST_STEP_AXI,
                                          RKG_DISP_RST_STEP_COMPARE, RKG_DISP_RST_STEP_RELIGHT,
                                          RKG_DISP_RST_STEP_VERDICT };
  RKG_DISP_RST_IN    In;
  RKG_DISP_RST_PLAN  P;

  Section("DSP-TOP-RST plan");

  // ---- 六个结论各一格；三个"没有显示上下文"的字段各一格 ----
  RstFill(&In);
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_RUN) != 0 && P.Status == RKG_DISP_RST_STATUS_OK &&
            P.StepCount == RKG_DISP_RST_STEP_MAX,
        "every input clear: RUN with STATUS_SUCCESS and the full nine steps (%u)", P.StepCount);
  RstFill(&In);
  In.HaveDisp = 0u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_NO_DISPLAY) != 0 && P.Status == RKG_DISP_RST_STATUS_FAIL,
        "no display context: NO_DISPLAY with STATUS_UNSUCCESSFUL, no step runs");
  RstFill(&In);
  In.GpuDisplay = 0u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_NO_DISPLAY) != 0 && P.Status == RKG_DISP_RST_STATUS_FAIL,
        "GpuDisplay is 0: NO_DISPLAY with STATUS_UNSUCCESSFUL");
  RstFill(&In);
  In.VopMapped = 0u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_NO_DISPLAY) != 0 && P.Status == RKG_DISP_RST_STATUS_FAIL,
        "the vop2 block is not mapped: NO_DISPLAY with STATUS_UNSUCCESSFUL");
  RstFill(&In);
  In.Bugcheck = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_BUGCHECK) != 0 && P.Status == RKG_DISP_RST_STATUS_FAIL,
        "the display is handed to the bugcheck path: BUGCHECK with STATUS_UNSUCCESSFUL");
  RstFill(&In);
  In.TdrActive = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_TDR_ACTIVE) != 0 && P.Status == RKG_DISP_RST_STATUS_FAIL,
        "a timeout recovery is running: TDR_ACTIVE with STATUS_UNSUCCESSFUL");
  RstFill(&In);
  In.ResetActive = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_BUSY) != 0 && P.Status == RKG_DISP_RST_STATUS_FAIL,
        "the interlock is taken: BUSY with STATUS_UNSUCCESSFUL");
  RstFill(&In);
  In.PoweredDown = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_POWERED_DOWN) != 0 && P.Status == RKG_DISP_RST_STATUS_OK,
        "the display component is in f1: POWERED_DOWN with STATUS_SUCCESS, no step runs");

  // ---- 多个拒绝条件同时成立时取最前的一个 ----
  RstFill(&In);
  In.HaveDisp = 0u;
  In.TdrActive = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_NO_DISPLAY) != 0,
        "no display context and a timeout recovery at once: NO_DISPLAY is reported first");
  RstFill(&In);
  In.ResetActive = 1u;
  In.PoweredDown = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_BUSY) != 0, "the interlock and f1 at once: BUSY is reported first");
  RstFill(&In);
  In.Bugcheck = 1u;
  In.TdrActive = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_BUGCHECK) != 0, "the bugcheck path and a timeout recovery: BUGCHECK first");

  // ---- 步骤表的两个缺口：IOMMU 不在用时去掉停与重接，没有目标在出图时去掉关停那一步 ----
  RstFill(&In);
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, Full, 9u),
        "two ports and target 2 lit, iommu on: hold, ports, iommu off, read, axi, compare, iommu on, relight, "
        "verdict (%u)", P.StepCount);
  In.IommuOn = 0u;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, NoMmu, 7u), "iommu off: the stop and the reattach steps are dropped (%u)", P.StepCount);
  RstFill(&In);
  In.LitMask = 0u;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, NoPorts, 8u), "nothing lit, not even target 2: the port step is dropped (%u)", P.StepCount);
  In.IommuOn = 0u;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, NoPortsMmu, 6u), "nothing lit and iommu off: six steps (%u)", P.StepCount);
  RstFill(&In);
  In.LitMask = RKG_DISP_TGT_BIT_DP;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, Full, 9u) && P.Steps[1] == RKG_DISP_RST_STEP_PORTS,
        "only target 2 (vp0) lit: the port step is still there (%u)", P.StepCount);

  // ---- 持锁之后重定：驱动在第 1 步取锁之后按重读的输入再调一次本函数，换成新表后从新表的第 2 项接着做 ----
  // 这要求每张执行的表第一步都是 HOLD：出图掩码与 IOMMU 的全部组合逐格核对。
  {
    uint32_t Lit;
    uint32_t Mmu;
    uint32_t Bad = 0u;

    for (Lit = 0u; Lit <= RKG_DISP_TGT_MASK_ALL; Lit++) {
      for (Mmu = 0u; Mmu <= 1u; Mmu++) {
        RstFill(&In);
        In.LitMask = Lit;
        In.IommuOn = Mmu;
        if (RkgDispCalcEngineResetPlan(&In, &P) != 1u || P.Code != RKG_DISP_RST_RUN || P.StepCount < 2u ||
            P.Steps[0] != RKG_DISP_RST_STEP_HOLD) {
          Bad++;
        }
      }
    }
    Check(Bad == 0u, "every RUN table over the 8 lit masks x iommu on/off starts with hold, so the driver can swap in the "
                     "table rebuilt under the lock after step 1 (%u bad)", Bad);
  }
  // 锁外读到没有口在出图（表里没有停口一步），取锁之前提交点亮了第二个口：重定的表补上停口一步，第 2 项就是它。
  RstFill(&In);
  In.LitMask = 0u;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, NoPorts, 8u), "first read, nothing lit: no port step (%u)", P.StepCount);
  In.LitMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, Full, 9u) && P.Steps[1] == RKG_DISP_RST_STEP_PORTS,
        "locked read, port 1 lit by a commit in between: the rebuilt table has the port step right after hold (%u)",
        P.StepCount);
  // 开发板实测的复位前掩码 0x3（两个口都在出图）；锁外只读到第一个口时，两遍的表相同，差别只在停口那一步停几口。
  RstFill(&In);
  In.LitMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, Full, 9u), "first read, only port 0 lit: nine steps (%u)", P.StepCount);
  In.LitMask = 0x3u;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(RstStepsSame(&P, Full, 9u), "locked read 0x3 (board value, both ports lit): the same nine steps (%u)",
        P.StepCount);
  // 取锁之前关停了最后一个出帧的口并关掉 Cluster 域：重定的结论是 POWERED_DOWN，一步都不做。
  RstFill(&In);
  In.LitMask = 0u;
  In.PoweredDown = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_POWERED_DOWN) != 0 && P.Status == RKG_DISP_RST_STATUS_OK,
        "locked read, the cluster domains went off in between: POWERED_DOWN, no step runs");
  // 取锁之前超时恢复已开始：重定的结论是 TDR_ACTIVE，一步都不做。
  RstFill(&In);
  In.TdrActive = 1u;
  Check(RstPlanOf(&In, &P, RKG_DISP_RST_TDR_ACTIVE) != 0 && P.Status == RKG_DISP_RST_STATUS_FAIL,
        "locked read, a timeout recovery started in between: TDR_ACTIVE, no step runs");

  // ---- 等提交位的上限：2 帧向上取整到 ms，帧长未知取 50 ms（板上 1080p60 的帧长 166667）----
  RstFill(&In);
  In.Period100ns[RKG_DISP_PORT0] = 166667u;
  In.Period100ns[RKG_DISP_PORT1] = 200000u;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(P.WaitMs[RKG_DISP_PORT0] == 34u && P.WaitMs[RKG_DISP_PORT1] == 40u,
        "60 Hz and 50 Hz frame periods: %u ms and %u ms", P.WaitMs[RKG_DISP_PORT0], P.WaitMs[RKG_DISP_PORT1]);
  In.Period100ns[RKG_DISP_PORT0] = 416667u;
  In.Period100ns[RKG_DISP_PORT1] = 0u;
  RkgDispCalcEngineResetPlan(&In, &P);
  Check(P.WaitMs[RKG_DISP_PORT0] == 84u && P.WaitMs[RKG_DISP_PORT1] == RKG_DISP_RST_WAIT_UNKNOWN_MS,
        "24 Hz and an unknown frame period: %u ms and %u ms", P.WaitMs[RKG_DISP_PORT0], P.WaitMs[RKG_DISP_PORT1]);
  Check(RkgDispCalcEngineResetPlan(NULL, &P) == 0u && RkgDispCalcEngineResetPlan(&In, NULL) == 0u,
        "a null input or output: 0, nothing is written");
}

// =====================================================================================================================
// DSP-TOP-RST words：复位的三个字、复位前后的读回比较与结论名、步骤的英文名
// =====================================================================================================================
// 读回的真实输入取板上实测：SYS_PD_CTRL = 0 与 SYS_STATUS0 = 0x00001002（docs/external/vop2-hdmi/README.md 第 201
// 行），两个口 1080p60 的 VTOTAL_VS_END = 0x04650005（同文件"开发板实测值"表），提交后 CFG_DONE 读回 0x00008000
// （同文件第 56 行）。
// =====================================================================================================================
// DSP-TOP-RST restore：AXI 复位清掉的 VOP2 全局状态在重新点亮之前怎样恢复
// =====================================================================================================================
// 开发板实测（disp-reset #1，两个口都在出图，LitMask 0x3）：复位前 SYS_PD_CTRL 0x00000000、SYS_STATUS0
// 0x00001002、第二个口 VTOTAL_VS_END 0x04650005、第一个口 0x08ca000a、CFG_DONE 0x00008006；复位后依次为 0x000000ff、
// 0x0000ff02、0x00fa000a、0x00fa000a、0。重新点亮时第一个口 cmu_status 0x0000025a（IPI 与 VIDQP 关）、控制器配置被拒。
// 复位 #2（两个口都已关，LitMask 0）：SYS_PD_CTRL 复位前后都是 0x000000ff（#1 之后没有打开），只有第一个口时序与提交位变。
void
TestEngineResetRestore (void)
{
  const uint32_t       Before[RKG_DISP_RST_RB_COUNT] = { 0x00000000u, 0x00001002u, 0x04650005u, 0x08ca000au, 0x00008006u };
  const uint32_t       After[RKG_DISP_RST_RB_COUNT] = { 0x000000ffu, 0x0000ff02u, 0x00fa000au, 0x00fa000au, 0x00000000u };
  const uint32_t       Before2[RKG_DISP_RST_RB_COUNT] = { 0x000000ffu, 0x0000ff02u, 0x00fa000au, 0x04650005u, 0x00008006u };
  const uint32_t       After2[RKG_DISP_RST_RB_COUNT] = { 0x000000ffu, 0x0000ff02u, 0x00fa000au, 0x00fa000au, 0x00000000u };
  uint32_t             Saved[RKG_DISP_RST_SAVE_COUNT];
  RKG_DISP_BASE_WRITE  W[RKG_DISP_RST_RESTORE_WRITES];
  RKG_DISP_RST_RESTORE R;
  uint32_t             N;
  uint32_t             I;
  uint32_t             IfPolIdx = 0xFFFFFFFFu;
  uint32_t             IfEnIdx = 0xFFFFFFFFu;
  uint32_t             IfCtrlIdx = 0xFFFFFFFFu;
  uint32_t             OvlCtrlIdx = 0xFFFFFFFFu;
  uint32_t             PortSelIdx = 0xFFFFFFFFu;
  uint32_t             Seen;

  Section("DSP-TOP-RST restore");

  // ---- 开发板实测 #1：电源域上电、写回全局寄存器、两个口的时序重写，全部在第 8 步（早于第 9 步的判定）----
  memset(&R, 0xEE, sizeof(R));
  Check(RkgDispCalcEngineResetRestore(Before, After, 0x3u, &R) == 1u && R.Count == 4u &&
            R.Actions[0] == RKG_DISP_RST_ACT_PD_ON && R.Actions[1] == RKG_DISP_RST_ACT_REGS &&
            R.Actions[2] == RKG_DISP_RST_ACT_PORT0 && R.Actions[3] == RKG_DISP_RST_ACT_PORT1 && R.PdOnMask == 0x8Fu,
        "board reset #1: %u action(s): power domains (mask 0x%02X), registers, port 0 and port 1 timing", R.Count,
        R.PdOnMask);
  Check(R.Step == RKG_DISP_RST_STEP_RELIGHT && R.Step < RKG_DISP_RST_STEP_VERDICT,
        "the restore runs in step %u (relight), before step %u (verdict)", R.Step, RKG_DISP_RST_STEP_VERDICT);

  // ---- 第一个口在出图、第二个口没出图（LitMask 0x1）：第二个口不列入，其余同上 ----
  Check(RkgDispCalcEngineResetRestore(Before, After, 0x1u, &R) == 1u && R.Count == 3u &&
            R.Actions[2] == RKG_DISP_RST_ACT_PORT0,
        "only port 0 lit before the reset: port 1 is not restored");

  // ---- 复位前第一个口未点亮：不恢复第一个口（结论 port 0 off 由第 9 步按"不该出图"给出）----
  Check(RkgDispCalcEngineResetRestore(Before, After, 0x2u, &R) == 1u && R.Count == 3u &&
            R.Actions[0] == RKG_DISP_RST_ACT_PD_ON && R.Actions[1] == RKG_DISP_RST_ACT_REGS &&
            R.Actions[2] == RKG_DISP_RST_ACT_PORT1,
        "port 0 off before the reset: no port 0 action");

  // ---- 开发板实测 #2：电源域复位前就是关的（上一次复位留下），照样打开；没有在出图的口 ----
  Check(RkgDispCalcEngineResetRestore(Before2, After2, 0x0u, &R) == 1u && R.Count == 2u &&
            R.Actions[0] == RKG_DISP_RST_ACT_PD_ON && R.Actions[1] == RKG_DISP_RST_ACT_REGS && R.PdOnMask == 0x8Fu,
        "board reset #2: the domains left off by #1 are powered on, the registers are written back");

  // ---- 寄存器保留、电源域开着：不做任何恢复；空指针回 0 ----
  Check(RkgDispCalcEngineResetRestore(Before, Before, 0x3u, &R) == 1u && R.Count == 0u && R.PdOnMask == 0u,
        "registers kept and domains on: nothing to restore");
  Check(RkgDispCalcEngineResetRestore(NULL, After, 0x3u, &R) == 0u && RkgDispCalcEngineResetRestore(Before, NULL, 0x3u, &R) == 0u &&
            RkgDispCalcEngineResetRestore(Before, After, 0x3u, NULL) == 0u,
        "a null argument: 0");

  // ---- 读下的寄存器表：19 项 SYS_CTRL 加 OVERLAY 0x600～0x6F8 的 63 项，不含提交位、版本、电源域、状态与中断 ----
  Seen = 0u;
  for (I = 0u; I < RKG_DISP_RST_SAVE_COUNT; I++) {
    uint32_t Off = RkgDispCalcEngineResetSaveOff(I);

    if (Off == 0x000u || Off == 0x004u || Off == 0x00Cu || Off == RKG_DISP_VOP2_SYS_PD_CTRL ||
        (Off >= 0x060u && Off <= 0x06Cu) || (Off >= 0x080u && Off < 0x600u) || Off > 0x6F8u || (Off & 3u) != 0u) {
      Seen |= 1u;
    }
    if (Off == RKG_DISP_VOP2_DSP_IF_POL) {
      IfPolIdx = I;
    } else if (Off == RKG_DISP_VOP2_DSP_IF_EN) {
      IfEnIdx = I;
    } else if (Off == RKG_DISP_VOP2_DSP_IF_CTRL) {
      IfCtrlIdx = I;
    } else if (Off == RKG_DISP_VOP2_OVL_CTRL) {
      OvlCtrlIdx = I;
    } else if (Off == RKG_DISP_VOP2_OVL_PORT_SEL) {
      PortSelIdx = I;
    }
  }
  Check(RKG_DISP_RST_SAVE_COUNT == 82u && Seen == 0u && RkgDispCalcEngineResetSaveOff(RKG_DISP_RST_SAVE_COUNT) == 0xFFFFFFFFu,
        "%u saved registers, none of them a commit, version, power domain, status or interrupt register",
        RKG_DISP_RST_SAVE_COUNT);
  Check(IfPolIdx != 0xFFFFFFFFu && IfEnIdx != 0xFFFFFFFFu && IfCtrlIdx != 0xFFFFFFFFu && OvlCtrlIdx != 0xFFFFFFFFu &&
            PortSelIdx != 0xFFFFFFFFu && IfCtrlIdx < IfEnIdx,
        "the interface registers and the overlay control are saved; the divider (ctrl) is written before the enable");

  // ---- 写回的次序：先置 CFG_DONE 的全局提交使能（bit15 与写掩码位 bit31，不带提交位；开发板实测复位前读回
  //      0x00008006、复位后 0），再先置立即生效位（DSP_INFACE_POL、OVL_CTRL 各 | bit28），再写各项，最后两项还原 ----
  // 读下的值取复位前的典型值：DSP_INFACE_POL 0（bit28 清，同步口 VP0，与复位后的缺省相同）、OVL_CTRL 0、
  // OVL_PORT_SEL 取 TRM 的缺省 0xA0507753 以外的值。
  for (I = 0u; I < RKG_DISP_RST_SAVE_COUNT; I++) {
    Saved[I] = 0x1000u + I;
  }
  Saved[IfPolIdx] = 0x00000000u;
  Saved[OvlCtrlIdx] = 0x00000000u;
  Saved[IfEnIdx] = 0x00020028u;
  Saved[PortSelIdx] = 0x80008873u;
  N = RkgDispCalcEngineResetRestoreWrites(Saved, W, RKG_DISP_RST_RESTORE_WRITES);
  Check(N == RKG_DISP_RST_RESTORE_WRITES && N == 85u, "%u write(s) for %u saved register(s)", N, RKG_DISP_RST_SAVE_COUNT);
  // 按 TRM 的写掩码规则（[31:16] 为 1 的位才写入）作用在开发板实测的复位后读回 0 上，bit15 成为 1、提交位仍为 0
  Check(W[0].Off == 0x000u && W[0].Val == 0x80008000u && (W[0].Val & 0x007F007Fu) == 0u &&
            (((After[RKG_DISP_RST_RB_CFG_DONE] & ~(W[0].Val >> 16)) | (W[0].Val & (W[0].Val >> 16))) & 0xFFFFu) == 0x8000u,
        "first cfg_done 0x%08X: the global regdone enable (bit15) with its write-mask bit, no port commit bit", W[0].Val);
  Check(W[1].Off == RKG_DISP_VOP2_DSP_IF_POL && W[1].Val == 0x10000000u && W[2].Off == RKG_DISP_VOP2_OVL_CTRL &&
            W[2].Val == 0x10000000u,
        "then the interface and overlay update-immediately bits: dsp_if_pol 0x%08X, ovl_ctrl 0x%08X", W[1].Val, W[2].Val);
  Check(W[N - 2u].Off == RKG_DISP_VOP2_OVL_CTRL && W[N - 2u].Val == 0u && W[N - 1u].Off == RKG_DISP_VOP2_DSP_IF_POL &&
            W[N - 1u].Val == 0u,
        "last the two registers get the saved values back (ovl_ctrl, then dsp_if_pol)");
  Seen = 0u;
  for (I = 3u; I + 2u < N; I++) {
    if (W[I].Off == RKG_DISP_VOP2_DSP_IF_POL || W[I].Off == RKG_DISP_VOP2_OVL_CTRL || W[I].Off == 0x000u) {
      Seen |= 1u;
    }
    if (W[I].Off == RKG_DISP_VOP2_DSP_IF_EN && W[I].Val == 0x00020028u) {
      Seen |= 2u;
    }
    if (W[I].Off == RKG_DISP_VOP2_OVL_PORT_SEL && W[I].Val == 0x80008873u) {
      Seen |= 4u;
    }
  }
  Check(Seen == 6u, "between them every other saved register once with its saved value (dsp_if_en, ovl_port_sel); "
        "cfg_done is not written again");
  Saved[IfPolIdx] = 0x10000000u;
  N = RkgDispCalcEngineResetRestoreWrites(Saved, W, RKG_DISP_RST_RESTORE_WRITES);
  Check(N == 85u && W[1].Val == 0x10000000u && W[N - 1u].Val == 0x10000000u,
        "a saved dsp_if_pol with bit28 already set stays set at the end");
  Check(RkgDispCalcEngineResetRestoreWrites(Saved, W, RKG_DISP_RST_RESTORE_WRITES - 1u) == 0u &&
            RkgDispCalcEngineResetRestoreWrites(NULL, W, RKG_DISP_RST_RESTORE_WRITES) == 0u &&
            RkgDispCalcEngineResetRestoreWrites(Saved, NULL, RKG_DISP_RST_RESTORE_WRITES) == 0u,
        "a short table or a null argument: 0 writes");

  // ---- 控制器配置的时钟守卫：开发板实测 0x0000025a 判"时钟关闭位置位"（IPI 与 VIDQP，off 位 0x0A），不写控制器；
  //      三路全开取开发板实测的 0x00000255（off 位全 0，与 0x2A 掩码算出的结果一致），允许写 ----
  Check(RkgDispCalcHdmiQpCmuClocksOn(0x0000025au) == 0u && (0x0000025au & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) == 0x0Au,
        "cmu_status 0x0000025a (board): clock off bits 0x%02X, the controller is not written",
        0x0000025au & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK);
  Check(RkgDispCalcHdmiQpCmuClocksOn(0x00000255u) == 1u && (0x00000255u & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) == 0u,
        "cmu_status 0x00000255 (board, all three clocks on): the controller may be written");

  // ---- 动作名 ----
  Check(strcmp(RkgDispCalcEngineResetActName(RKG_DISP_RST_ACT_PD_ON), "power on the window power domains") == 0 &&
            strcmp(RkgDispCalcEngineResetActName(0u), "not a restore action value") == 0 &&
            strcmp(RkgDispCalcEngineResetActName(5u), "not a restore action value") == 0,
        "restore action names");
}

void
TestEngineResetWords (void)
{
  const uint32_t Before[RKG_DISP_RST_RB_COUNT] = { 0x00000000u, 0x00001002u, 0x04650005u, 0x04650005u, 0x00008000u };
  uint32_t       After[RKG_DISP_RST_RB_COUNT];
  uint32_t       Mask;
  uint32_t       I;
  const char    *Name;

  Section("DSP-TOP-RST words");

  // ---- 复位的三个字与偏移（expect.txt 第 1 节）----
  Check(RKG_DISP_CRU_SOFTRST_CON52_OFF == 0x0AD0u && RKG_DISP_RST_A_VOP_ASSERT == 0x02000200u &&
            RKG_DISP_RST_A_VOP_RELEASE == 0x02000000u && RKG_DISP_RST_HOLD_US == 10u,
        "SOFTRST_CON52 at 0x%03X, assert 0x%08X, release 0x%08X, hold %u us", RKG_DISP_CRU_SOFTRST_CON52_OFF,
        RKG_DISP_RST_A_VOP_ASSERT, RKG_DISP_RST_A_VOP_RELEASE, RKG_DISP_RST_HOLD_US);

  // ---- 复位前后的五项：全相同回 1、掩码 0；只改一项时掩码只有那一位（板上读数）----
  memset(After, 0, sizeof(After));
  Mask = 0xEEu;
  Check(RkgDispCalcEngineResetKept(Before, Before, &Mask) == 1u && Mask == 0u,
        "the board registers before and after are the same: kept, changed mask 0");
  for (I = 0u; I < RKG_DISP_RST_RB_COUNT; I++) {
    After[I] = Before[I];
  }
  After[RKG_DISP_RST_RB_SYS_STATUS0] = 0x00009002u;
  Check(RkgDispCalcEngineResetKept(Before, After, &Mask) == 0u && Mask == 0x2u,
        "only SYS_STATUS0 changed: not kept, mask 0x%X", Mask);
  for (I = 0u; I < RKG_DISP_RST_RB_COUNT; I++) {
    After[I] = Before[I];
  }
  After[RKG_DISP_RST_RB_SYS_PD_CTRL] = 0x0000008Fu;
  After[RKG_DISP_RST_RB_VP2_TOTAL] = 0x04650004u;
  Check(RkgDispCalcEngineResetKept(Before, After, &Mask) == 0u && Mask == 0x9u,
        "the first and the fourth changed: not kept, mask 0x%X", Mask);
  Check(RkgDispCalcEngineResetKept(Before, Before, NULL) == 1u &&
            RkgDispCalcEngineResetKept(Before, After, NULL) == 0u,
        "a null mask pointer only skips writing the mask, the answer stays");
  Mask = 0xEEu;
  Check(RkgDispCalcEngineResetKept(NULL, After, &Mask) == 0u && Mask == 0u,
        "a null before array: 0 and the mask is cleared");

  // ---- 六个结论与九个步骤各有英文名，表外的值回固定的说明 ----
  Name = RkgDispCalcEngineResetName(RKG_DISP_RST_NO_DISPLAY);
  Check(strcmp(Name, "no display context or the vop2 block is not mapped") == 0, "the NO_DISPLAY name is printed");
  Check(strcmp(RkgDispCalcEngineResetName(RKG_DISP_RST_BUGCHECK), "the display was handed to the bugcheck path") == 0,
        "the BUGCHECK name is printed");
  Check(strcmp(RkgDispCalcEngineResetName(RKG_DISP_RST_TDR_ACTIVE), "a timeout recovery is in progress") == 0,
        "the TDR_ACTIVE name is printed");
  Check(strcmp(RkgDispCalcEngineResetName(RKG_DISP_RST_BUSY), "another display engine reset is in progress") == 0,
        "the BUSY name is printed");
  Check(strcmp(RkgDispCalcEngineResetName(RKG_DISP_RST_POWERED_DOWN),
               "the cluster power domains are off, only the pending planes are cleared") == 0,
        "the POWERED_DOWN name is printed");
  Check(strcmp(RkgDispCalcEngineResetName(RKG_DISP_RST_RUN), "run") == 0 &&
            strcmp(RkgDispCalcEngineResetName(6u), "not a reset decision value") == 0 &&
            strcmp(RkgDispCalcEngineResetName(0xFFFFFFFFu), "not a reset decision value") == 0,
        "the RUN name is printed and values past the table say what they are");
  Name = RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_HOLD);
  Check(strcmp(Name, "hold the lock and mark the reset") == 0, "the hold step name is printed");
  Check(strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_PORTS),
               "stop the lit outputs and wait for the commit bits") == 0,
        "the port step name is printed");
  Check(strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_IOMMU_OFF), "stop the vop2 iommu") == 0 &&
            strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_READ),
                   "read the registers before the reset") == 0 &&
            strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_AXI), "reset the vop2 axi master") == 0,
        "the iommu off, read and axi step names are printed");
  Check(strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_COMPARE),
               "compare the registers after the reset") == 0 &&
            strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_IOMMU_ON), "attach the vop2 iommu again") == 0 &&
            strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_RELIGHT), "relight the outputs") == 0 &&
            strcmp(RkgDispCalcEngineResetStepName(RKG_DISP_RST_STEP_VERDICT),
                   "check the outputs after the relight") == 0,
        "the compare, iommu on, relight and verdict step names are printed");
  Check(strcmp(RkgDispCalcEngineResetStepName(0u), "not a reset step value") == 0 &&
            strcmp(RkgDispCalcEngineResetStepName(10u), "not a reset step value") == 0,
        "step values past the table say what they are");
}

// =====================================================================================================================
// DSP-TOP-PWR：显示控制器电源组件——"全部输出都关"、关停最后一个口时关 Cluster 域、开电的逐笔写入与 F1 的判定
// =====================================================================================================================
// Cluster 域的关电位随 CFG_DONE 在该域窗口所挂视频端口的下一个帧起点生效，所以只在关停最后一个仍在出帧的口时、写待机
// 之前，关窗口挂在本口上的域（父域 Cluster0 另要求子域都关）；PD_ESMART 保持打开；开电不看读回，五笔逐位写 0；F1 只按
// 状态位记录。开发板实测的输入：两组 F1 读数（显示器关闭后系统下发 F1 时）第一次 SYS_PD_CTRL 0x00000070、SYS_STATUS0
// 0x00007002，第二次 0x000000fe、0x0000fe02；OVL_PORT_SEL 0xa5a47738（CLUSTER0 归 VP0）与 0xA5A57738（CLUSTER0
// 归第二个口，目标 2 不在已提交拓扑）。
void
TestDispPwr (void)
{
  // 开电：起点 0x8F（五位全关）与开发板实测的两个 SYS_PD_CTRL，各五笔的写入值；状态位与域的次序三者相同
  static const uint32_t OnFrom8F[5] = { 0x8Eu, 0x8Cu, 0x88u, 0x80u, 0x00u };
  static const uint32_t OnFrom70[5] = { 0x70u, 0x70u, 0x70u, 0x70u, 0x70u };
  static const uint32_t OnFromFE[5] = { 0xFEu, 0xFCu, 0xF8u, 0xF0u, 0x70u };
  static const uint32_t OnBit[5] = { 0x0100u, 0x0200u, 0x0400u, 0x0800u, 0x8000u };
  static const uint32_t OnDom[5] = { RKG_DISP_PD_DOMAIN_CLUSTER0, RKG_DISP_PD_DOMAIN_CLUSTER1,
                                     RKG_DISP_PD_DOMAIN_CLUSTER2, RKG_DISP_PD_DOMAIN_CLUSTER3,
                                     RKG_DISP_PD_DOMAIN_ESMART };
  static const uint32_t OffOrder[RKG_DISP_PDOFF_STEP_MAX] = { RKG_DISP_PDOFF_STEP_WRITE, RKG_DISP_PDOFF_STEP_CFGDONE,
                                                              RKG_DISP_PDOFF_STEP_POLL, RKG_DISP_PDOFF_STEP_STANDBY };
  RKG_DISP_PD_OFF_IN    In;
  RKG_DISP_PD_OFF_STATE S;
  RKG_DISP_PD_OFF_PLAN  P;
  RKG_DISP_PD_WRITE     W[RKG_DISP_PD_ON_WRITES];
  uint32_t              K;
  int                   Ok;

  Section("DSP-TOP-PWR");

  // ---- 常量：五位全关 0x8F、状态掩码 0x8F00、四个 Cluster 位 0x0F 与其状态 0x0F00、ESMART 位 0x80、轮询 50 ms ----
  Check(RKG_DISP_PD_ALL_OFF == 0x8Fu && RKG_DISP_PD_MASK_ALL == 0x8Fu && RKG_DISP_PD_STATUS_MASK == 0x8F00u &&
            RKG_DISP_PD_CLUSTER_MASK == 0x0Fu && RKG_DISP_PD_CLUSTER_STAT == 0x0F00u && RKG_DISP_PD_ESMART_BIT == 0x80u &&
            RKG_DISP_PD_STATUS_BASE == 8u && RKG_DISP_PD_POLL_US == 50000u && RKG_DISP_PD_ON_DELAY_US == 5u,
        "all off 0x%02X, cluster bits 0x%02X status 0x%04X, esmart 0x%02X, poll %u us, esmart power up delay %u us",
        RKG_DISP_PD_ALL_OFF, RKG_DISP_PD_CLUSTER_MASK, RKG_DISP_PD_CLUSTER_STAT, RKG_DISP_PD_ESMART_BIT,
        RKG_DISP_PD_POLL_US, RKG_DISP_PD_ON_DELAY_US);

  // ---- 关停最后一个出帧的口，对照组：四个 Cluster 窗口都挂在本口的 VP2 上（OVL_PORT_SEL 0xa5aa7738）。域都开着
  //      （开发板起点 SYS_PD_CTRL 0、SYS_STATUS0 0x1002）、本口出帧、别的口待机、Cluster 窗口都关 → 四位一笔 0x0F，
  //      等 0x0F00；次序是写 SYS_PD_CTRL、本口 CFG_DONE、轮询、写待机 ----
  memset(&S, 0, sizeof(S));
  S.Reported = 1u;
  S.PortSel = 0xA5AA7738u;
  S.Vp = 2u;
  S.PdCtrl = 0x00u;
  S.Status = 0x1002u;
  S.PortLive = 1u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x0Fu &&
            P.Value == 0x0Fu && P.StatusMask == 0x0F00u && P.N == RKG_DISP_PDOFF_STEP_MAX,
        "all clusters on vp2, last outputting port vp2 (0x00, 0x1002): write 0x%02X, wait 0x%04X, %u steps", P.Value,
        P.StatusMask, P.N);
  Ok = 1;
  for (K = 0u; K < RKG_DISP_PDOFF_STEP_MAX; K++) {
    if (P.Steps[K] != OffOrder[K]) {
      Ok = 0;
    }
  }
  Check(Ok != 0, "power down order: write SYS_PD_CTRL, port cfg_done, poll the status bits, then the standby");
  Check(P.Owner[0] == 2u && P.Owner[1] == 2u && P.Owner[2] == 2u && P.Owner[3] == 2u &&
            P.Why[0] == RKG_DISP_PDOFF_WRITE && P.Why[1] == RKG_DISP_PDOFF_WRITE &&
            P.Why[2] == RKG_DISP_PDOFF_WRITE && P.Why[3] == RKG_DISP_PDOFF_WRITE,
        "all clusters on vp2: every domain owned by vp2 is written, the parent with its children");
  // 开发板实测的第一组读数作起点（读回 0x70：bit4～6 不属窗口域，保持）→ 写 0x7F
  S.PdCtrl = 0x70u;
  S.Status = 0x7002u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.Value == 0x7Fu,
        "board readback SYS_PD_CTRL 0x70, SYS_STATUS0 0x7002: write 0x%02X (bits 4..6 kept)", P.Value);
  // ESMART 位不论读回如何都写 0（PD_ESMART 保持打开）：读回 0xF0 → 写 0x7F
  S.PdCtrl = 0xF0u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.Value == 0x7Fu,
        "the esmart bit is never set: readback 0xF0 writes 0x%02X", P.Value);
  // 开发板实测的第二组读数：Cluster1～3 已关、父域 Cluster0 还开着 → 只写父域 0x01，一笔 0x7F，等 0x0100
  S.PdCtrl = 0xFEu;
  S.Status = 0xFE02u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x01u &&
            P.Value == 0x7Fu && P.StatusMask == 0x0100u && P.Why[1] == RKG_DISP_PDOFF_ALREADY,
        "board readback SYS_PD_CTRL 0xFE, SYS_STATUS0 0xFE02 (children off): only cluster 0, write 0x%02X", P.Value);
  // Cluster2 的窗口还开着：Cluster2 留着，父域因此也留着，只关 Cluster1、3
  S.PdCtrl = 0x70u;
  S.Status = 0x7002u;
  S.ClusterWinOn = 0x4u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x0Au &&
            P.Value == 0x7Au && P.Why[2] == RKG_DISP_PDOFF_WIN_ON && P.Why[0] == RKG_DISP_PDOFF_CHILD_ON,
        "cluster 2 window enabled: cluster 1 and 3 written (0x%02X), cluster 2 kept, the parent kept", P.Value);
  S.ClusterWinOn = 0x10u;    // 表外的位不算 Cluster 窗口
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.OffMask == 0x0Fu, "bits past the four cluster windows are ignored");
  S.ClusterWinOn = 0u;

  // ---- 本板缺省归属：开发板实测 OVL_PORT_SEL 0xa5a47738 → Cluster0 挂 VP0、Cluster1 挂 VP1、Cluster2 与 3 挂 VP2 ----
  S.PortSel = 0xA5A47738u;
  S.Vp = 2u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Owner[0] == 0u && P.Owner[1] == 1u && P.Owner[2] == 2u &&
            P.Owner[3] == 2u,
        "board OVL_PORT_SEL 0xa5a47738: cluster 0 on vp0, cluster 1 on vp1, cluster 2 and 3 on vp2");
  Check(P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x0Cu && P.Value == 0x7Cu && P.StatusMask == 0x0C00u &&
            P.Why[0] == RKG_DISP_PDOFF_OTHER_VP && P.Why[1] == RKG_DISP_PDOFF_OTHER_VP,
        "first port (vp2) last: only cluster 2 and 3 written (0x%02X, wait 0x%04X); cluster 0 and 1 on other ports",
        P.Value, P.StatusMask);
  S.Vp = 1u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x02u &&
            P.Value == 0x72u && P.StatusMask == 0x0200u && P.Why[0] == RKG_DISP_PDOFF_OTHER_VP &&
            P.Why[2] == RKG_DISP_PDOFF_OTHER_VP,
        "second port (vp1) last: only cluster 1 written (0x%02X)", P.Value);
  S.Vp = 0u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_KEPT && P.N == 0u && P.OffMask == 0u &&
            P.Why[0] == RKG_DISP_PDOFF_CHILD_ON,
        "target 2 (vp0) last: cluster 0 is owned but its children stay on elsewhere, nothing written");
  S.PdCtrl = 0xFEu;
  S.Status = 0xFE02u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x01u,
        "target 2 (vp0) last with the board readback 0xFE02: the children are off, cluster 0 is written");
  S.Vp = 2u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_KEPT && P.Why[0] == RKG_DISP_PDOFF_OTHER_VP,
        "first port (vp2) last with the board readback 0xFE02: cluster 0 is on vp0, nothing written");

  // ---- CLUSTER0 归第二个口（OVL_PORT_SEL 0xA5A57738，目标 2 不在已提交拓扑）：同一节的两组读回值各算一遍 ----
  // 归属由开发板实测的状态 A 的归属值算出（CLUSTER0 的归属字段是 1，其余位与状态 A 相同）。按父子域规则：父域 CLUSTER0
  // 在 VP1 上，子域 CLUSTER2、3 在 VP2 上还开着时父域不能先关，第二个口最后停时只写 CLUSTER1。
  S.PortSel = 0xA5A57738u;
  S.PdCtrl = 0x70u;
  S.Status = 0x7002u;
  S.Vp = 2u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x0Cu &&
            P.Value == 0x7Cu && P.StatusMask == 0x0C00u && P.Owner[0] == 1u && P.Why[0] == RKG_DISP_PDOFF_OTHER_VP,
        "cluster0 on vp1, first port (vp2) last: only cluster 2 and 3 written (0x%02X); cluster0 is owned by vp %u",
        P.Value, P.Owner[0]);
  S.Vp = 1u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x02u &&
            P.Value == 0x72u && P.StatusMask == 0x0200u && P.Why[0] == RKG_DISP_PDOFF_CHILD_ON &&
            P.Why[2] == RKG_DISP_PDOFF_OTHER_VP,
        "cluster0 on vp1, second port (vp1) last: only cluster 1 written (0x%02X); cluster0's children stay on",
        P.Value);
  S.PdCtrl = 0xFEu;
  S.Status = 0xFE02u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_WRITE && P.OffMask == 0x01u &&
            P.Value == 0x7Fu && P.StatusMask == 0x0100u,
        "cluster0 on vp1, second port (vp1) last with the board readback 0xFE02 (children off): only cluster 0, "
        "write 0x%02X", P.Value);
  S.Vp = 2u;

  // ---- 整次的判定次序：未报告组件先于其余；本口不出帧先于另一个口出帧；四个状态位都是 1 → 已关 ----
  S.PortSel = 0xA5AA7738u;
  S.PdCtrl = 0x7Fu;
  S.Status = 0x7F02u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_ALREADY && P.N == 0u,
        "status 0x7F02: already off, nothing written");
  S.PdCtrl = 0x70u;
  S.Status = 0x7002u;
  S.OtherLive = 1u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_OTHER_LIVE && P.N == 0u &&
            P.Value == 0x70u && P.Why[0] == RKG_DISP_PDOFF_OTHER_LIVE,
        "another video port still outputting: not switched off, nothing written");
  S.PortLive = 0u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_NO_FRAME && P.N == 0u,
        "this video port is not outputting (no frame start): decided before another port outputting");
  S.Reported = 0u;
  Check(RkgDispCalcPwrPdOffPlan(&S, &P) == 1u && P.Action == RKG_DISP_PDOFF_NOT_REPORTED && P.N == 0u &&
            P.OffMask == 0u,
        "DisplayRtpm not 1 (component not reported): nothing written, decided first");
  Check(RkgDispCalcPwrPdOffPlan(NULL, &P) == 0u && RkgDispCalcPwrPdOffPlan(&S, NULL) == 0u,
        "a null input or output: 0");
  Check(strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_WRITE), "switched off with the cfg_done of this port") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_ALREADY), "already off") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_OTHER_LIVE), "another video port is still outputting") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_NO_FRAME),
                   "this video port is not outputting, a power down would never take effect") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_WIN_ON), "the cluster window is still enabled") == 0,
        "the first five power down decisions have names");
  Check(strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_NOT_REPORTED), "the display power component is not reported") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_OTHER_VP),
                   "the cluster window is attached to another video port, whose frame start would be needed") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_CHILD_ON),
                   "a child cluster domain stays on, the parent cluster 0 cannot go off first") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_KEPT), "no cluster domain can be switched off") == 0 &&
            strcmp(RkgDispCalcPwrPdOffName(RKG_DISP_PDOFF_COUNT), "unknown") == 0,
        "the other four power down decisions have names; values past the table say unknown");

  // ---- 开电：五笔，CLUSTER0、1、2、3、ESMART，每笔都写（读回已开也写）----
  Check(RkgDispCalcPwrPdOnWrites(0x8Fu, W) == RKG_DISP_PD_ON_WRITES, "power up gives five writes");
  Ok = 1;
  for (K = 0u; K < RKG_DISP_PD_ON_WRITES; K++) {
    if (W[K].Value != OnFrom8F[K] || W[K].StatusBit != OnBit[K] || W[K].Domain != OnDom[K]) {
      Ok = 0;
    }
  }
  Check(Ok != 0, "power up from 0x8F: 0x8E, 0x8C, 0x88, 0x80, 0x00; status bits 0x0100, 0x0200, 0x0400, 0x0800, 0x8000");
  (void)RkgDispCalcPwrPdOnWrites(0x70u, W);
  Ok = 1;
  for (K = 0u; K < RKG_DISP_PD_ON_WRITES; K++) {
    if (W[K].Value != OnFrom70[K] || W[K].StatusBit != OnBit[K]) {
      Ok = 0;
    }
  }
  Check(Ok != 0, "power up from the board readback 0x70 (reads as on): still five writes of 0x70, none skipped");
  (void)RkgDispCalcPwrPdOnWrites(0xFEu, W);
  Ok = 1;
  for (K = 0u; K < RKG_DISP_PD_ON_WRITES; K++) {
    if (W[K].Value != OnFromFE[K]) {
      Ok = 0;
    }
  }
  Check(Ok != 0, "power up from the board readback 0xFE: 0xFE, 0xFC, 0xF8, 0xF0, 0x70 (bits 4..6 kept)");
  Check(RkgDispCalcPwrPdOnWrites(0x00u, NULL) == 0u, "a null output: 0");

  // ---- F1 只按四个 Cluster 状态位判：开发板实测 0x7002 → 开着；0xFE02 → 部分已关；0x0F00 → 已关 ----
  Check(RkgDispCalcPwrF1Verdict(0x7002u) == RKG_DISP_PWRF1_ON, "f1 with the board status 0x7002: on");
  Check(RkgDispCalcPwrF1Verdict(0xFE02u) == RKG_DISP_PWRF1_PARTIAL,
        "f1 with the board status 0xFE02: only cluster 1..3 off, partial");
  Check(RkgDispCalcPwrF1Verdict(0x0F00u) == RKG_DISP_PWRF1_OFF && RkgDispCalcPwrF1Verdict(0x8F02u) == RKG_DISP_PWRF1_OFF,
        "f1 with status 0x0F00 or 0x8F02: off");
  Check(RkgDispCalcPwrF1Verdict(0x1002u) == RKG_DISP_PWRF1_ON, "f1 with the start up status 0x1002: on");
  Check(strcmp(RkgDispCalcPwrF1VerdictName(RKG_DISP_PWRF1_OFF), "the cluster power domains are off") == 0 &&
            strcmp(RkgDispCalcPwrF1VerdictName(RKG_DISP_PWRF1_ON), "the cluster power domains are on") == 0 &&
            strcmp(RkgDispCalcPwrF1VerdictName(RKG_DISP_PWRF1_PARTIAL), "only some cluster power domains are off") == 0 &&
            strcmp(RkgDispCalcPwrF1VerdictName(RKG_DISP_PWRF1_COUNT), "unknown") == 0,
        "the f1 verdicts have names; values past the table say unknown");

  // ---- 全部输出都关：两个口都关停 → 1；一个口关停、另一个口没接显示器 → 1；一个口关停、另一个口接着但没点亮
  //      → 1；两个口都点亮 → 0；目标 2 点亮 → 0；复位中 → 0；没接显示器却点亮（旧标志）→ 1 ----
  memset(&In, 0, sizeof(In));
  In.Port[RKG_DISP_PORT0].Off = 1u;
  In.Port[RKG_DISP_PORT1].Off = 1u;
  Check(RkgDispPwrAllOff(&In) == 1u, "both ports stopped: all outputs are off");
  In.Port[RKG_DISP_PORT1].Off = 0u;
  Check(RkgDispPwrAllOff(&In) == 1u, "one port stopped, the other has no monitor: all outputs are off");
  In.Port[RKG_DISP_PORT1].Connected = 1u;
  Check(RkgDispPwrAllOff(&In) == 1u, "one port stopped, the other is connected but not lit: all outputs are off");
  In.Port[RKG_DISP_PORT0].Off = 0u;
  In.Port[RKG_DISP_PORT0].Connected = 1u;
  In.Port[RKG_DISP_PORT0].Lit = 1u;
  In.Port[RKG_DISP_PORT1].Lit = 1u;
  Check(RkgDispPwrAllOff(&In) == 0u, "both ports connected and lit: the display still needs power");
  In.Port[RKG_DISP_PORT1].Connected = 0u;
  Check(RkgDispPwrAllOff(&In) == 0u, "the first port is lit: the display still needs power");
  In.Port[RKG_DISP_PORT0].Lit = 0u;
  In.Tgt2Lit = 1u;
  Check(RkgDispPwrAllOff(&In) == 0u, "target 2 is lit: the display still needs power");
  In.Tgt2Lit = 0u;
  In.ResetHold = 1u;
  Check(RkgDispPwrAllOff(&In) == 0u, "a display engine reset is running: the display needs power");
  In.ResetHold = 0u;
  In.Port[RKG_DISP_PORT1].Lit = 1u;
  Check(RkgDispPwrAllOff(&In) == 1u, "a stale lit flag on an unconnected port does not need power");
  Check(RkgDispPwrAllOff(NULL) == 0u, "a null input: 0");

  // ---- 停机路径：快照写回的哪些项落在 Cluster 窗口块（RkgDispCalcClusterWinOfOff）。PwrPdOff 为 1 时这些项先按
  //      SYS_STATUS0 核这个窗口的域；开发板实测 0xFE02 时 CLUSTER2、CLUSTER3 的域关着，这 20 项不读不写 ----
  {
    RKG_DISP_SNAP_ITEM It;
    uint32_t           I;
    uint32_t           Win;
    uint32_t           Cl2 = 0u;
    uint32_t           Cl3 = 0u;
    uint32_t           Other = 0u;
    uint32_t           WinItems = 0u;

    for (I = 0u; I < RkgDispCalcSnapItemCount(); I++) {
      if (RkgDispCalcSnapRestoreItem(I, &It) == 0u) {
        break;
      }
      if (It.Block != RKG_DISP_SNAP_BLK_WIN) {
        continue;                                  // 其余块的偏移不在 VOP2 主窗里，写回不按它判
      }
      WinItems++;
      Win = 0xFFu;
      if (RkgDispCalcClusterWinOfOff(It.Off, &Win) == 0u) {
        continue;
      }
      if (Win == RKG_DISP_WIN_CLUSTER2) {
        Cl2++;
      } else if (Win == RKG_DISP_WIN_CLUSTER3) {
        Cl3++;
      } else {
        Other++;
      }
    }
    Check(WinItems == RKG_DISP_SNAP_WIN_COUNT && Cl2 == RKG_DISP_SNAP_WIN_CLUSTER_COUNT &&
              Cl3 == RKG_DISP_SNAP_WIN_CLUSTER_COUNT && Other == 0u,
          "snapshot write back: of %u window block items, %u fall in cluster2 and %u in cluster3 (want 10 each), %u in "
          "other clusters; esmart2, the cursor (esmart3) and the mixers are not cluster blocks", WinItems, Cl2, Cl3,
          Other);
    Win = 0xFFu;
    Check(RkgDispCalcClusterWinOfOff(0x1000u, &Win) == 1u && Win == RKG_DISP_WIN_CLUSTER0 &&
              RkgDispCalcClusterWinOfOff(0x11FCu, &Win) == 1u && Win == RKG_DISP_WIN_CLUSTER0 &&
              RkgDispCalcClusterWinOfOff(0x1200u, &Win) == 1u && Win == RKG_DISP_WIN_CLUSTER1 &&
              RkgDispCalcClusterWinOfOff(0x1410u, &Win) == 1u && Win == RKG_DISP_WIN_CLUSTER2 &&
              RkgDispCalcClusterWinOfOff(0x1500u, &Win) == 1u && Win == RKG_DISP_WIN_CLUSTER2 &&
              RkgDispCalcClusterWinOfOff(0x17FCu, &Win) == 1u && Win == RKG_DISP_WIN_CLUSTER3,
          "cluster blocks: 0x1000 and 0x11fc cluster0, 0x1200 cluster1, mst 0x1410 and cluster_ctrl 0x1500 cluster2, "
          "0x17fc cluster3");
    Win = 0xFFu;
    Check(RkgDispCalcClusterWinOfOff(0x0FFCu, &Win) == 0u && RkgDispCalcClusterWinOfOff(0x1800u, &Win) == 0u &&
              RkgDispCalcClusterWinOfOff(0x1C14u, &Win) == 0u && RkgDispCalcClusterWinOfOff(0x1E10u, &Win) == 0u &&
              RkgDispCalcClusterWinOfOff(0x0690u, &Win) == 0u && RkgDispCalcClusterWinOfOff(0x2400u, &Win) == 0u &&
              Win == 0xFFu && RkgDispCalcClusterWinOfOff(0x1400u, NULL) == 1u,
          "not a cluster block: 0x0ffc, esmart0 0x1800, esmart2 mst 0x1c14, esmart3 0x1e10, mixer4 0x690, 0x2400; the "
          "window is left as it was; a null output still answers");
  }
}

// =====================================================================================================================
// DSP-TOP-PWR refs：两个口都关时五类不取活跃引用的路径都只记录、不写 VOP2 寄存器
// =====================================================================================================================
// 显示组件的活跃引用只由点亮路径取（Ensure），翻页、光标、Gamma 表、3D 表与 HDR 信息帧不取：两个口都关着时它们已经
// 按关闭期间的事件表与各自的口状态判定只记录、不写寄存器。这里逐类核对驱动执行前查的那一个纯函数，输入取开发板实测的
// 关停状态（docs/display/monitors/monitor-power/testing.md 的 DSP-MON-MPWR color 一节：第一个口关停时 VP2 不在待机、
// PortPowerOff 为 1，开发板实测 dsp_ctrl 0x0001000f，待机位为 0；第二个口关停时 VP1 在待机）。
void
TestDispPwrRefs (void)
{
  // 两个口都关停：PortPowerOff[0] = 1、PortPowerOff[1] = 1；第一个口 VP2 不在待机（Standby 0），第二个口 VP1 在待机。
  const uint32_t Off0 = 1u;
  const uint32_t Off1 = 1u;

  Section("DSP-TOP-PWR refs");

  // ---- 翻页与多平面翻页：两个口都关着一个口的事件回 RECORD（只记地址），多平面叠加层直接记成已生效 ----------------
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, RKG_DISP_PORT0, Off0, Off1) == RKG_DISP_PWR_ACT_RECORD &&
            RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, RKG_DISP_PORT1, Off0, Off1) == RKG_DISP_PWR_ACT_RECORD,
        "flip on either port while both are off: %s, no register is written",
        RkgDispCalcPowerActionName(RKG_DISP_PWR_ACT_RECORD));
  Check(RkgDispCalcMpoRecordDirect(RKG_DISP_PORT0, Off0, Off1, 0u) == 1u &&
            RkgDispCalcMpoRecordDirect(RKG_DISP_PORT1, Off0, Off1, 0u) == 1u,
        "an overlay flip records the address instead of writing the window");
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, RKG_DISP_PORT1, 0u, 0u) == RKG_DISP_PWR_ACT_NORMAL,
        "the same flip while the port is on does the hardware action (the condition above is not always true)");

  // ---- 光标形状与位置：两个口都关着时回 SKIP（每一笔 CFG_DONE 都不会自清，写进去只会等满轮询预算）----------------
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, RKG_DISP_PORT0, Off0, Off1) == RKG_DISP_PWR_ACT_SKIP &&
            RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, RKG_DISP_PORT1, Off0, Off1) == RKG_DISP_PWR_ACT_SKIP,
        "cursor shape and position on either port while both are off: %s",
        RkgDispCalcPowerActionName(RKG_DISP_PWR_ACT_SKIP));
  Check(RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, RKG_DISP_PORT1, 0u, 0u) == RKG_DISP_PWR_ACT_NORMAL,
        "the same cursor update while the port is on is written");

  // ---- Gamma 表：第一个口（不在待机、没有像素时钟）回 NO_CLOCK，第二个口（在待机）回 STANDBY，都不写 ------------------
  Check(RkgDispCalcColorPortState(0u, Off0) == RKG_DISP_COLOR_PORT_NO_CLOCK &&
            RkgDispCalcColorPortState(0u, Off0) != RKG_DISP_COLOR_PORT_LIVE,
        "gamma table on port 0 while it is off and vp2 is not in standby: no clock (the ramp is stored only)");
  Check(RkgDispCalcColorPortState(1u, Off1) == RKG_DISP_COLOR_PORT_STANDBY &&
            RkgDispCalcColorPortState(1u, Off1) != RKG_DISP_COLOR_PORT_LIVE,
        "gamma table on port 1 while it is off and vp1 is in standby: standby (the ramp is stored only)");
  Check(RkgDispCalcColorPortState(0u, 0u) == RKG_DISP_COLOR_PORT_LIVE,
        "the same ramp while the port is on is installed (the condition above is not always true)");

  // ---- 3D 表：口不在出帧时回 STORE（只记待装），装表与关表都不写寄存器 --------------------------------------------
  Check(RkgDispCtmPortAction(0u, 0u, 1u) == RKG_DISP_CTM_ACT_STORE && RkgDispCtmPortAction(0u, 1u, 1u) == RKG_DISP_CTM_ACT_STORE,
        "3d table on a port that is not scanning: %s (the request waits for the port)", "store");
  Check(RkgDispCtmPortAction(0u, 1u, 0u) == RKG_DISP_CTM_ACT_NOTHING,
        "closing a table that is already closed on a port that is not scanning: nothing");
  Check(RkgDispCtmPortAction(1u, 0u, 1u) == RKG_DISP_CTM_ACT_WRITE,
        "the same table while the port is scanning is written (the condition above is not always true)");

  // ---- HDR 信息帧：显示器关着的口回 POWER_OFF（记录留给唤醒时），没点亮的口回 NOT_LIT ------------------------------
  Check(RkgDispCalcHdrSwitchGate(1u, Off0) == RKG_DISP_HDR_SWITCH_POWER_OFF &&
            RkgDispCalcHdrSwitchGate(1u, Off1) == RKG_DISP_HDR_SWITCH_POWER_OFF,
        "drm infoframe on either port while both are off: the switch is deferred to the wake path");
  Check(RkgDispCalcHdrSwitchGate(1u, 0u) == RKG_DISP_HDR_SWITCH_DONE,
        "the same infoframe while the port is on may be written (the condition above is not always true)");
}

// =====================================================================================================================
// DSP-TOP-PWR ensure：点亮之前取不取活跃引用、在哪个线程取
// =====================================================================================================================
// 适配器回 D0 的电源 IRP 与 F 状态 DDI 里不调 DxgkCbSetPowerComponentActive：设备回到 D0 之前组件激活不了，dxgkrnl 的
// 回调阻塞等激活，与 D0 互相等待（开发板实测蓝屏 0x9F_3，栈 RkgDispAdapterPowerUpBody → RkgDispPwrEnsure →
// DxgSetPowerComponentActiveCB → PopFxActivateComponent → KeWaitForSingleObject）。开发板实测的状态取自同一次的内核日志：
// "control started (... active reference taken, idle paired in the same call)" 之后 STARTED 为 1、STOPPED 为 0；
// "display controller idle (port 0 off, port 1 no monitor, ...; port power off, component 0x1)" 之后 PwrHeld 为 0；
// 随后 "F0 -> F1 done"，再进 D3、回 D0。
void
TestDispPwrEnsure (void)
{
  Section("DSP-TOP-PWR ensure");

  // ---- 开关为 0：没报告组件，任何上下文都直接返回、不调回调（与没有本组件时相同）----------------------------------
  Check(RkgDispCalcPwrEnsureDecide(0u, 0u, 0u, 0u, RKG_DISP_PWR_CTX_NORMAL, 0u) == RKG_DISP_PWR_ENSURE_SKIP &&
            RkgDispCalcPwrEnsureDecide(0u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_POWER_IRP, 0u) == RKG_DISP_PWR_ENSURE_SKIP &&
            RkgDispCalcPwrEnsureDecide(0u, 1u, 0u, 1u, RKG_DISP_PWR_CTX_FSTATE, 0u) == RKG_DISP_PWR_ENSURE_SKIP,
        "no display component reported (DisplayRtpm 0): skip in every context, no callback");
  // 开关为 0 先于 DROP：工作项上下文、适配器已离开 D0 时仍判 SKIP（开关为 0 时不排工作项，这一格只核判定次序）
  Check(RkgDispCalcPwrEnsureDecide(0u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_UP_WORK, 1u) == RKG_DISP_PWR_ENSURE_SKIP &&
            RkgDispCalcPwrEnsureDecide(0u, 0u, 0u, 0u, RKG_DISP_PWR_CTX_UP_WORK, 0u) == RKG_DISP_PWR_ENSURE_SKIP,
        "no display component reported, work item context with the adapter down: skip, the switch is checked before drop");

  // ---- 报告了、已 STARTED、未 STOPPED、没持有：电源 IRP 与 F 状态 DDI 推迟，普通线程取引用 ----------------------------
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_POWER_IRP, 0u) == RKG_DISP_PWR_ENSURE_DEFER,
        "adapter power irp back to D0, no reference held: defer to the work item, no callback");
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_FSTATE, 0u) == RKG_DISP_PWR_ENSURE_DEFER,
        "inside the F state ddi, no reference held: defer to the work item, no callback");
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_NORMAL, 0u) == RKG_DISP_PWR_ENSURE_TAKE,
        "an ordinary thread, no reference held: call active and wait for F0");

  // ---- 已持有：组件在 F0，任何上下文都直接点亮 ----------------------------------------------------------------------
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 1u, RKG_DISP_PWR_CTX_POWER_IRP, 0u) == RKG_DISP_PWR_ENSURE_HELD &&
            RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 1u, RKG_DISP_PWR_CTX_NORMAL, 0u) == RKG_DISP_PWR_ENSURE_HELD,
        "a reference is held: light up directly in the power irp and in an ordinary thread");

  // ---- 已 STOPPED 或还没 STARTED：不调任何运行时电源回调（判在"推迟"之前）----------------------------------------------
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 1u, 0u, RKG_DISP_PWR_CTX_POWER_IRP, 0u) == RKG_DISP_PWR_ENSURE_SKIP,
        "stopped, in the power irp: skip (no runtime power callback after STOPPED)");
  Check(RkgDispCalcPwrEnsureDecide(1u, 0u, 0u, 0u, RKG_DISP_PWR_CTX_NORMAL, 0u) == RKG_DISP_PWR_ENSURE_SKIP,
        "not started, an ordinary thread: skip (no runtime power callback before STARTED)");
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 1u, 1u, RKG_DISP_PWR_CTX_NORMAL, 0u) == RKG_DISP_PWR_ENSURE_SKIP,
        "stopped while a reference is recorded: skip, not held");

  // ---- 开发板实测：F0 -> F1 done 之后 PwrHeld 0、组件序 0x1、回 D0 的电源 IRP → 推迟 ---------------------------------
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_POWER_IRP, 0u) == RKG_DISP_PWR_ENSURE_DEFER,
        "board: after F0 -> F1 (PwrHeld 0, component 0x1, started), the D0 power irp defers, no callback");

  // ---- 表外的上下文值按普通线程判（调用方只传三个常量）----------------------------------------------------------------
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, 4u, 0u) == RKG_DISP_PWR_ENSURE_TAKE &&
            RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, 0xFFFFFFFFu, 1u) == RKG_DISP_PWR_ENSURE_TAKE,
        "a context value past the table is treated as an ordinary thread (adapter down is only read by the work item)");

  // ---- 回 D0 推迟的点亮的工作项：适配器已离开 D0 时一律 DROP（只排在开关之后），在 D0 时与普通线程相同 --------------
  // 适配器在 D3 时工作项若调 Active，激活要等下一次 D0，而下一次 D0 的电源 IRP 要取同一把 PwrLock：互相等待。
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_UP_WORK, 1u) == RKG_DISP_PWR_ENSURE_DROP &&
            RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 1u, RKG_DISP_PWR_CTX_UP_WORK, 1u) == RKG_DISP_PWR_ENSURE_DROP &&
            RkgDispCalcPwrEnsureDecide(1u, 1u, 1u, 0u, RKG_DISP_PWR_CTX_UP_WORK, 1u) == RKG_DISP_PWR_ENSURE_DROP &&
            RkgDispCalcPwrEnsureDecide(1u, 0u, 0u, 0u, RKG_DISP_PWR_CTX_UP_WORK, 1u) == RKG_DISP_PWR_ENSURE_DROP,
        "work item after the adapter went to D3: drop (no active, no register write), even when held or stopped");
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_UP_WORK, 0u) == RKG_DISP_PWR_ENSURE_TAKE &&
            RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 1u, RKG_DISP_PWR_CTX_UP_WORK, 0u) == RKG_DISP_PWR_ENSURE_HELD &&
            RkgDispCalcPwrEnsureDecide(1u, 1u, 1u, 0u, RKG_DISP_PWR_CTX_UP_WORK, 0u) == RKG_DISP_PWR_ENSURE_SKIP,
        "work item with the adapter in D0: take / held / skip as an ordinary thread");
  // 子设备 D0（"port power on"）先于工作项取到引用（PwrHeld 1）：工作项判 HELD，不再调 Active
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 1u, RKG_DISP_PWR_CTX_UP_WORK, 0u) == RKG_DISP_PWR_ENSURE_HELD,
        "the child D0 took the reference first, the work item finds it held");
  // 适配器离开 D0 的标志只对工作项起作用：电源 IRP 与普通线程照旧
  Check(RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_POWER_IRP, 1u) == RKG_DISP_PWR_ENSURE_DEFER &&
            RkgDispCalcPwrEnsureDecide(1u, 1u, 0u, 0u, RKG_DISP_PWR_CTX_NORMAL, 1u) == RKG_DISP_PWR_ENSURE_TAKE &&
            RkgDispCalcPwrEnsureDecide(0u, 0u, 0u, 0u, RKG_DISP_PWR_CTX_NORMAL, 1u) == RKG_DISP_PWR_ENSURE_SKIP,
        "adapter down is ignored outside the work item");
}
