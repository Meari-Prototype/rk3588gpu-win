// test_irq.c：hosttest_disp 的用例之一，覆盖中断、热插拔与资源——垂直同步目标、中断的初始化与重装、
//   周期帧通知与中断镜像、热插拔的去抖与脉冲、测试开关、连接状态、资源窗口与视频中断资源、显示诊断、连接器变化队列。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// =====================================================================================================================
// DSP-SCAN-VSYNC vsync targets：DPC 按源的目标位图报 CRTC_VSYNC——喂板上实际提交的两组拓扑
// =====================================================================================================================
// 板上 25.990989 的 commit 是 1 path：0->1（源 0 的目标位图 = bit1 = 0x2）。系统在 31.36 s 还探测过 2 条
// 路径的复制拓扑（0->0 目标未 pin + 0->1）；如果真按复制提交，源 0 的位图是 0x3，同一扫描地址要报两个目标。
// 旧代码恒报目标 0，0->1 的翻页项等不到目标 1 的 cookie（dxgmms2!VidSchiIsExpectedVSyncCookie）。
void
TestVsyncTargets (void)
{
  uint32_t T[4];

  Section("DSP-SCAN-VSYNC vsync targets");

  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcVsyncTargets(RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1), T, 4u) == 2u &&
        T[0] == 0u && T[1] == 1u,
        "clone (0->0 + 0->1, mask 0x3): two reports, target 0 then 1, same source address");
  Check(RkgDispCalcVsyncTargets(RKG_DISP_PORT_BIT(RKG_DISP_PORT1), T, 4u) == 1u && T[0] == 1u,
        "board commit (0->1 only, mask 0x2): one report for target 1 (the old code always sent target 0)");
  Check(RkgDispCalcVsyncTargets(RKG_DISP_PORT_BIT(RKG_DISP_PORT0), T, 4u) == 1u && T[0] == 0u,
        "single first port (0->0, mask 0x1): target 0");
  Check(RkgDispCalcVsyncTargets(0u, T, 4u) == 0u, "no path (mask 0): no report (no invented target)");
  Check(RkgDispCalcVsyncTargets(0xFFFFFFFFu, T, 4u) == 3u && T[0] == 0u && T[1] == 1u && T[2] == 2u,
        "unknown bits above target 2 are ignored, targets 0, 1 and 2 exist");
  memset(T, 0xAA, sizeof(T));
  Check(RkgDispCalcVsyncTargets(3u, T, 1u) == 2u && T[0] == 0u && T[1] == 0xAAAAAAAAu,
        "Max 1: returns 2, writes only the first target");
  Check(RkgDispCalcVsyncTargets(3u, NULL, 0u) == 2u, "Out NULL: still returns 2");
  Check(RkgDispCalcVsyncTargets(RKG_DISP_TGT_BIT_DP, T, 4u) == 1u && T[0] == RKG_DISP_TGT_DP,
        "target 2 alone (source 2 -> dp): one report for target 2");
  Check(RkgDispCalcVsyncTargets(0x7u, T, 4u) == 3u && T[0] == 0u && T[1] == 1u && T[2] == 2u,
        "all three targets in topology: reports in ascending target order");
}

// =====================================================================================================================
// DSP-SCAN-VSYNC irq init：中断初始化后该开哪几位——喂板上点亮与初始化的两种先后
// =====================================================================================================================
// 镜像的其余变化照 dispout_irq.c 抄成下面的小函数：点亮/待机（RkgDispIrqPort1）、系统开关 CRTC_VSYNC
// （RkgDispControlInterrupt）。Vp1 记 VP1 的 INT_EN 里 FS_FIELD 是否已写使能。
// 板上重启设备：969.716 requested →
// 969.787 点亮 → 970.098 初始化只开 VP2 → 970.219 CRTC_VSYNC enabled、IrqEnable 0x20；之后超时恢复连发，蓝屏 0x116。
// 冷开机：先后相同，27.62 s 拔、
// 28.16 s 插回，重新点亮时补开 VP1（IrqEnable 0x60），29.35 s CRTC_VSYNC enabled、IrqEnable 0x60。
typedef struct _D27_IRQ {
  uint32_t En;     // Disp->Irq.IrqEnable
  uint32_t Vp1;    // 1 = VP1 的 FS_FIELD 已写使能
} D27_IRQ;

static void
D27Port1 (D27_IRQ *S, int On)
{
  if (On) {
    S->En |= RKG_DISP_IRQ_PORT1;
    if ((S->En & RKG_DISP_VOP2_INT_FS_FIELD) != 0) {
      S->Vp1 = 1;                                // 全局关着时只记意图，不写硬件
    }
  } else {
    S->En &= ~RKG_DISP_IRQ_PORT1;
    S->Vp1 = 0;
  }
}

static void
D27Init (D27_IRQ *S)
{
  S->Vp1 = 0;                                    // 先屏蔽、清 VP0～VP3
  S->En = RkgDispCalcIrqInitEnable(S->En);
  if ((S->En & RKG_DISP_IRQ_PORT1) != 0) {
    S->Vp1 = 1;
  }
}

static void
D27Vsync (D27_IRQ *S, int On)
{
  if (On) {
    S->En |= RKG_DISP_VOP2_INT_FS_FIELD;
    if ((S->En & RKG_DISP_IRQ_PORT1) != 0) {
      S->Vp1 = 1;
    }
  } else {
    S->En &= ~RKG_DISP_VOP2_INT_FS_FIELD;
    S->Vp1 = 0;
  }
}

void
TestIrqInit (void)
{
  D27_IRQ Restart = { 0u, 0u };
  D27_IRQ Cold    = { 0u, 0u };
  D27_IRQ Rev     = { 0u, 0u };
  D27_IRQ Solo    = { 0u, 0u };
  D27_IRQ Standby = { 0u, 0u };
  int     i;

  Section("DSP-SCAN-VSYNC irq init");

  // 纯函数本身：FS_FIELD 总开；PORT1 只按初值保留；别的位一律清掉
  Check(RkgDispCalcIrqInitEnable(0u) == 0x20u, "fresh context (0x00): 0x20, VP2 only");
  Check(RkgDispCalcIrqInitEnable(RKG_DISP_IRQ_PORT1) == 0x60u,
        "board restart: second port requested before init (0x40) -> 0x60, request kept (old code gave 0x20)");
  Check(RkgDispCalcIrqInitEnable(0x60u) == 0x60u && RkgDispCalcIrqInitEnable(0x20u) == 0x20u,
        "already 0x60 / 0x20: unchanged");
  Check(RkgDispCalcIrqInitEnable(0xFFFFFFFFu) == 0x64u && RkgDispCalcIrqInitEnable(0x5Fu) == 0x64u,
        "stray bits dropped: 0xffffffff and 0x5f -> 0x64 (FS_FIELD, PORT1 and target 2 kept)");
  Check(RkgDispCalcIrqInitEnable(0x00200020u) == 0x20u && RkgDispCalcIrqInitEnable(0x19u) == 0x20u,
        "no PORT1 and no target 2 bit (0x00200020, 0x19) -> 0x20");
  Check(RkgDispCalcIrqInitEnable(0x1Fu) == 0x24u &&
        RkgDispCalcIrqInitEnable(RKG_DISP_TGT_BIT_DP) == 0x24u &&
        RkgDispCalcIrqInitEnable(RKG_DISP_IRQ_PORT1 | RKG_DISP_TGT_BIT_DP) == 0x64u,
        "target 2 was running before init: its bit is kept (0x1f, 0x04 -> 0x24; 0x44 -> 0x64)");

  // 重启设备：点亮 → 初始化 → 系统开 CRTC_VSYNC，之后板上成对的关/开（970.311 起，每次超时恢复后也一样）
  D27Port1(&Restart, 1);
  Check(Restart.En == 0x40u && Restart.Vp1 == 0u, "restart 969.716: lit while CRTC_VSYNC off -> 0x40, VP1 not written yet");
  D27Init(&Restart);
  Check(Restart.En == 0x60u && Restart.Vp1 == 1u, "restart 970.098: init -> 0x60, VP1 enabled (got 0x%02x)", Restart.En);
  D27Vsync(&Restart, 1);
  Check(Restart.En == 0x60u && Restart.Vp1 == 1u, "restart 970.219: CRTC_VSYNC enabled -> IrqEnable 0x60 (board had 0x20)");
  for (i = 0; i < 4; i++) {
    D27Vsync(&Restart, 0);
    D27Vsync(&Restart, 1);
  }
  Check(Restart.En == 0x60u && Restart.Vp1 == 1u, "restart: four disable/enable pairs keep 0x60 and VP1");

  // 冷开机：先后相同，之后拔掉又插回
  D27Port1(&Cold, 1);
  D27Init(&Cold);
  D27Vsync(&Cold, 1);
  Check(Cold.En == 0x60u && Cold.Vp1 == 1u, "cold boot 25.919: init after lit -> 0x60 already, no reconnect needed");
  D27Port1(&Cold, 0);
  Check(Cold.En == 0x20u && Cold.Vp1 == 0u, "cold boot 27.62: unplugged -> 0x20, VP1 masked");
  D27Port1(&Cold, 1);
  Check(Cold.En == 0x60u && Cold.Vp1 == 1u, "cold boot 28.222: relit -> 0x60 (board line IrqEnable 0x60)");
  D27Vsync(&Cold, 1);
  Check(Cold.En == 0x60u && Cold.Vp1 == 1u, "cold boot 29.348: CRTC_VSYNC enabled -> 0x60 (board line IrqEnable 0x60)");

  // 先初始化后点亮：结果与上面两种相同
  D27Init(&Rev);
  Check(Rev.En == 0x20u && Rev.Vp1 == 0u, "init first: 0x20, VP1 still masked");
  D27Port1(&Rev, 1);
  D27Vsync(&Rev, 1);
  Check(Rev.En == Restart.En && Rev.Vp1 == Restart.Vp1 && Rev.En == Cold.En,
        "init first then lit: 0x%02x, same as restart and cold boot", Rev.En);

  // 只用第一个口：初始化与开 CRTC_VSYNC 都不碰 VP1
  D27Init(&Solo);
  D27Vsync(&Solo, 1);
  Check(Solo.En == 0x20u && Solo.Vp1 == 0u, "no second port: 0x20, VP1 never enabled");

  // 点亮后又进待机（复制）再初始化：待机已清 PORT1，初始化不能把 VP1 打开
  D27Port1(&Standby, 1);
  D27Port1(&Standby, 0);
  D27Init(&Standby);
  D27Vsync(&Standby, 1);
  Check(Standby.En == 0x20u && Standby.Vp1 == 0u, "lit then standby before init: 0x20, VP1 stays masked");
}

// =====================================================================================================================
// DSP-SCAN-VSYNC rearm：恢复接管时按 IrqEnable 镜像要开哪几个口的 FS_FIELD
// =====================================================================================================================
// 镜像的四种取值是开发板实测（内核日志的 IrqEnable）：0x00 = 系统关着 CRTC_VSYNC（"CRTC_VSYNC disabled
// (VP2/VP1 INT_EN 0x00200000, IrqEnable 0x00)"）；0x20 = 系统开着、第二个口没亮（"CRTC_VSYNC enabled
// (VP2/VP1 INT_EN 0x00200020, IrqEnable 0x20)"）；0x40 = 第二个口先点亮、系统还没开（"IrqEnable 0x40 -> 0x60"
// 的初值）；0x60 = 两者都在。0x7D（全部已知中断位）与 0xFFFFFFFF 核其余位不参与判定。
// 目标 2 的位 RKG_DISP_TGT_BIT_DP（0x4）与它们大小写组合：位图里 bit2 是目标 2 的 VP0。
// 重设不改镜像：恢复后系统再调 ControlInterrupt 时，结果要与没有恢复过相同。
void
TestIrqRearm (void)
{
  static const struct {
    uint32_t    Mirror;
    uint32_t    Ports;      // 期望的端口位图：bit0 = VP2、bit1 = VP1、bit2 = 目标 2 的 VP0
    const char *What;
  } Rows[] = {
    { 0x00u,       0x0u, "board 0x00: CRTC_VSYNC off -> every vp stays masked" },
    { 0x20u,       0x1u, "board 0x20: CRTC_VSYNC on, second port not lit -> VP2 only" },
    { 0x40u,       0x0u, "board 0x40: second port lit, CRTC_VSYNC off -> every vp stays masked" },
    { 0x60u,       0x3u, "board 0x60: CRTC_VSYNC on, second port lit -> VP2 and VP1" },
    { 0x24u,       0x5u, "VP0 request with CRTC_VSYNC on -> VP2 and the VP0 of target 2" },
    { 0x04u,       0x0u, "VP0 request alone, CRTC_VSYNC off -> every vp stays masked" },
    { 0x64u,       0x7u, "0x64: CRTC_VSYNC on, second port lit, target 2 running -> VP2, VP1 and VP0" },
    { 0x7Du,       0x7u, "0x7d: every known bit -> VP2, VP1 and VP0, other bits ignored" },
    { 0xFFFFFFFFu, 0x7u, "0xffffffff -> VP2, VP1 and VP0" },
  };
  D27_IRQ  S;
  uint32_t Ports;
  uint32_t i;

  Section("DSP-SCAN-VSYNC rearm");

  for (i = 0; i < sizeof(Rows) / sizeof(Rows[0]); i++) {
    Ports = RkgDispCalcIrqRearmPorts(Rows[i].Mirror);
    Check(Ports == Rows[i].Ports, "%s (got 0x%x)", Rows[i].What, Ports);
  }
  Check(RKG_DISP_PORT_BIT(RKG_DISP_PORT0) == 0x1u && RKG_DISP_PORT_BIT(RKG_DISP_PORT1) == 0x2u &&
        RKG_DISP_TGT_BIT_DP == 0x4u,
        "port bitmap: bit0 = first port, bit1 = second port, bit2 = target 2 (VP0)");
  // 目标 2 的 VP0 与两个口同一套写法：镜像由关到开、开着与关着
  Check(RkgDispCalcIrqPortAct(0x00u, 0x24u, RKG_DISP_TGT_DP) == RKG_DISP_IRQ_ACT_OPEN &&
        RkgDispCalcIrqPortAct(0x24u, 0x24u, RKG_DISP_TGT_DP) == RKG_DISP_IRQ_ACT_KEEP &&
        RkgDispCalcIrqPortAct(0x24u, 0x00u, RKG_DISP_TGT_DP) == RKG_DISP_IRQ_ACT_MASK,
        "target 2: open on 0x00 -> 0x24, keep at 0x24, mask at 0x00");

  // 四种实测镜像各走一遍"重设 → 系统开 → 系统关"：重设后 VP1 的使能等于"两位都在"，镜像不变；
  // 之后系统开 CRTC_VSYNC 时 VP1 按第二个口的位补开，与没有恢复过相同。
  for (i = 0; i < 4; i++) {
    S.En = Rows[i].Mirror;
    Ports = RkgDispCalcIrqRearmPorts(S.En);
    S.Vp1 = ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0) ? 1u : 0u;      // 重设只写硬件，S.En 不动
    Check(S.En == Rows[i].Mirror && S.Vp1 == ((Rows[i].Mirror == 0x60u) ? 1u : 0u),
          "rearm at 0x%02x: mirror kept, VP1 %u", Rows[i].Mirror, S.Vp1);
    Check(((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0) == ((Rows[i].Mirror & RKG_DISP_VOP2_INT_FS_FIELD) != 0),
          "rearm at 0x%02x: VP2 follows the FS_FIELD bit of the mirror", Rows[i].Mirror);
    D27Vsync(&S, 1);
    Check(S.En == (Rows[i].Mirror | 0x20u) && S.Vp1 == (((Rows[i].Mirror & RKG_DISP_IRQ_PORT1) != 0) ? 1u : 0u),
          "rearm at 0x%02x then CRTC_VSYNC enabled: 0x%02x, VP1 %u", Rows[i].Mirror, S.En, S.Vp1);
    D27Vsync(&S, 0);
    Check(S.En == (Rows[i].Mirror & RKG_DISP_IRQ_PORT1) && S.Vp1 == 0u && RkgDispCalcIrqRearmPorts(S.En) == 0u,
          "rearm at 0x%02x then CRTC_VSYNC disabled: 0x%02x, a second rearm opens nothing", Rows[i].Mirror, S.En);
  }

  // 保持位（RKG_DISP_IRQ_HWFQ_HOLD = 0x80）：系统关着 CRTC_VSYNC（镜像没有 FS_FIELD）而硬件翻转队列还有待回放
  // 的项时，帧开始（场）中断仍要开——它把保持位与 FS_FIELD 一样当作打开 VP2 的条件，第二个口与目标 2 的位照旧。
  Check(RKG_DISP_IRQ_HWFQ_HOLD == 0x80u && (RKG_DISP_IRQ_HWFQ_HOLD & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_PORT1 |
                                                                   RKG_DISP_TGT_BIT_DP)) == 0u,
        "the hold bit is 0x80 and does not collide with the existing mirror bits (0x20, 0x40, 0x04)");
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_IRQ_HWFQ_HOLD) == RKG_DISP_PORT_BIT(RKG_DISP_PORT0),
        "hold bit alone (CRTC_VSYNC off, the flip queue is not empty): VP2 stays on");
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_IRQ_PORT1 | RKG_DISP_IRQ_HWFQ_HOLD) ==
            (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1)),
        "0x40 with the hold bit: VP2 and VP1");
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_TGT_BIT_DP | RKG_DISP_IRQ_HWFQ_HOLD) ==
            (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_TGT_BIT_DP),
        "0x04 with the hold bit: VP2 and the VP0 of target 2");
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_HWFQ_HOLD) ==
            RkgDispCalcIrqRearmPorts(RKG_DISP_VOP2_INT_FS_FIELD),
        "both bits: the same ports as FS_FIELD alone");

  // 与初始化的区别：系统关着时初始化仍把 FS_FIELD 记成开，重设不开。
  Check(RkgDispCalcIrqInitEnable(0x00u) == 0x20u && RkgDispCalcIrqRearmPorts(0x00u) == 0u,
        "CRTC_VSYNC off: init forces 0x20, rearm keeps both ports masked");
  Check(RkgDispCalcIrqRearmPorts(RkgDispCalcIrqInitEnable(0x00u)) == 0x1u &&
        RkgDispCalcIrqRearmPorts(RkgDispCalcIrqInitEnable(0x40u)) == 0x3u,
        "right after init (0x20 / 0x60): rearm opens the same ports as init");
}

// =====================================================================================================================
// D155 周期帧通知：中断镜像的行标志 1 位
// =====================================================================================================================
// 每个目标一位（位号 8 + 目标号），RkgDispCalcIrqRearmPorts 把它当作"中断在用"：右移 RKG_DISP_IRQ_LINE1_SHIFT 就是
// 端口位图（bit0 = VP2、bit1 = VP1、bit2 = 目标 2 的 VP0），另两位（第二个口在运行、目标 2 在运行）照旧各管自己的。
// 没有这三位时函数与它们出现之前逐格相同，所以先用 TestIrqRearm 的六种镜像核一遍。
void
TestPfnMirror (void)
{
  static const struct {
    uint32_t    Mirror;
    uint32_t    Ports;      // 期望的端口位图：bit0 = VP2、bit1 = VP1、bit2 = 目标 2 的 VP0
    const char *What;
  } Rows[] = {
    { 0x00u, 0x0u, "0x00: every vp stays masked" },
    { 0x20u, 0x1u, "0x20: CRTC_VSYNC on -> VP2" },
    { 0x40u, 0x0u, "0x40: second port lit, CRTC_VSYNC off -> every vp stays masked" },
    { 0x60u, 0x3u, "0x60: CRTC_VSYNC on, second port lit -> VP2 and VP1" },
    { 0x24u, 0x5u, "0x24: target 2 running with CRTC_VSYNC on -> VP2 and VP0" },
    { 0x04u, 0x0u, "0x04: target 2 running alone, CRTC_VSYNC off -> every vp stays masked" },
  };
  uint32_t Ports;
  uint32_t i;

  Section("DSP-SCAN-PFN pfn mirror");

  Check(RKG_DISP_IRQ_LINE1(0) == 0x100u && RKG_DISP_IRQ_LINE1(1) == 0x200u && RKG_DISP_IRQ_LINE1(2) == 0x400u &&
        RKG_DISP_IRQ_LINE1_ALL == 0x700u && RKG_DISP_IRQ_LINE1_SHIFT == 8u,
        "one line flag bit per target: 0x100, 0x200, 0x400 (bit 8 + target)");
  Check((RKG_DISP_IRQ_LINE1_ALL & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_PORT1 | RKG_DISP_TGT_BIT_DP |
                                  RKG_DISP_IRQ_HWFQ_HOLD)) == 0u,
        "the three bits do not collide with FS_FIELD, the second port, target 2 or the hold bit");
  Check(RKG_PFN_LINE_FLAG_NUM1 == (RKG_DISP_VOP2_VP_LINE_FLAG_NUM0 << RKG_PFN_LINE_FLAG_SHIFT) &&
        RKG_PFN_LINE_FLAG_SHIFT == 16u,
        "the NUM1 mask is the NUM0 mask shifted into [28:16]");

  // 没有行标志位：六种镜像的结果与 TestIrqRearm 的同一张表相同。
  for (i = 0; i < sizeof(Rows) / sizeof(Rows[0]); i++) {
    Ports = RkgDispCalcIrqRearmPorts(Rows[i].Mirror);
    Check(Ports == Rows[i].Ports, "no line flag bit, %s (got 0x%x)", Rows[i].What, Ports);
  }
  // 有行标志位：单独出现时打开本目标的 VP；第二个口在运行那一位照旧管 VP1。
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_IRQ_LINE1(0)) == 0x1u,
        "0x00 plus the VP2 line flag (0x100): VP2 opens for the line flag");
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_IRQ_PORT1 | RKG_DISP_IRQ_LINE1(2)) == 0x6u,
        "0x40 plus the VP0 line flag (0x400): VP1 and VP0");
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_IRQ_LINE1(1)) == 0x2u &&
        RkgDispCalcIrqRearmPorts(RKG_DISP_IRQ_LINE1(2)) == 0x4u,
        "the VP1 / VP0 line flag alone opens that target's vp");
  Check(RkgDispCalcIrqRearmPorts(RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_PORT1 | RKG_DISP_IRQ_LINE1(1)) == 0x3u &&
        RkgDispCalcIrqRearmPorts(RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_TGT_BIT_DP | RKG_DISP_IRQ_LINE1(2)) == 0x5u,
        "CRTC_VSYNC on with a line flag: the same ports as without it");

  // 口一直开着、只有行标志位变化：RkgDispCalcIrqPortAct 回 KEEP（不清帧开始（场）的 pending）。写 INT_EN 由
  // RkgDispIrqApply 按"这一位变了"另写一笔，不经过 OPEN。
  Check(RkgDispCalcIrqPortAct(0x20u, 0x20u | RKG_DISP_IRQ_LINE1(0), RKG_DISP_PORT0) == RKG_DISP_IRQ_ACT_KEEP &&
        RkgDispCalcIrqPortAct(0x20u | RKG_DISP_IRQ_LINE1(0), 0x20u, RKG_DISP_PORT0) == RKG_DISP_IRQ_ACT_KEEP,
        "line flag set or cleared on an open vp: KEEP, the INT_EN is rewritten without reopening");
  // 行标志位是本口唯一的打开条件时，毁通知把它清掉之后这一口屏蔽。
  Check(RkgDispCalcIrqPortAct(RKG_DISP_IRQ_LINE1(0), 0x00u, RKG_DISP_PORT0) == RKG_DISP_IRQ_ACT_MASK &&
        RkgDispCalcIrqPortAct(0x00u, RKG_DISP_IRQ_LINE1(0), RKG_DISP_PORT0) == RKG_DISP_IRQ_ACT_OPEN,
        "a line flag that is the only opener: open on 0x00 -> 0x100, mask on 0x100 -> 0x00");
}

// =====================================================================================================================
// DSP-SCAN-VSYNC mirror：镜像是两个口 INT_EN 的唯一依据，四个改动方在锁内先改镜像再按镜像写
// =====================================================================================================================
// 驱动里初始化、恢复重设、RkgDispIrqPort1 与 ControlInterrupt 都在 Disp->Lock 内"改镜像 → 按 RkgDispCalcIrqPortAct
// 写两个口"。本组用一个模型（Hw = 两个口 FS_FIELD 的使能位图）按同样的步骤执行，核对任意操作序列之后
// Hw == RkgDispCalcIrqRearmPorts(镜像)。镜像取值 0x00/0x20/0x40/0x60 是开发板实测（见 TestIrqRearm 的说明）。
// 交错一节按旧写法（不持锁，第二个口"置镜像位 → 判全局位 → 写 VP1"被 ControlInterrupt(FALSE) 插在中间）复现
// 硬件与镜像相反的状态，再核对锁内执行的两种先后次序都不会出现。
typedef struct _D97_IRQ {
  uint32_t En;      // Disp->Irq.IrqEnable
  uint32_t Hw;      // 两个口 FS_FIELD 的使能位图（bit0 = VP2，bit1 = VP1）
  uint32_t Opens;   // 由关变开（先清 pending 再开）的次数
  uint32_t Bad;     // KEEP 时硬件其实没开的次数（模型自检）
} D97_IRQ;

static void
D97Apply (D97_IRQ *S, uint32_t Prev, uint32_t New)
{
  uint32_t Port;
  uint32_t Bit;
  uint32_t Act;

  S->En = New;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    Bit = RKG_DISP_PORT_BIT(Port);
    Act = RkgDispCalcIrqPortAct(Prev, New, Port);
    if (Act == RKG_DISP_IRQ_ACT_OPEN) {
      S->Hw |= Bit;
      S->Opens++;
    } else if (Act == RKG_DISP_IRQ_ACT_KEEP) {
      if ((S->Hw & Bit) == 0) {
        S->Bad++;
      }
    } else {
      S->Hw &= ~Bit;
    }
  }
}

// 操作：0 = ControlInterrupt 开、1 = 关、2 = 第二个口点亮、3 = 第二个口待机、4 = 初始化、5 = 恢复重设
static void
D97Op (D97_IRQ *S, uint32_t Op)
{
  uint32_t Prev = S->En;

  switch (Op) {
    case 0:
      D97Apply(S, Prev, Prev | RKG_DISP_VOP2_INT_FS_FIELD);
      break;
    case 1:
      D97Apply(S, Prev, Prev & ~RKG_DISP_VOP2_INT_FS_FIELD);
      break;
    case 2:
      D97Apply(S, Prev, Prev | RKG_DISP_IRQ_PORT1);
      break;
    case 3:
      D97Apply(S, Prev, Prev & ~RKG_DISP_IRQ_PORT1);
      break;
    case 4:
      S->Hw = 0;                                   // 整组屏蔽
      D97Apply(S, 0u, RkgDispCalcIrqInitEnable(Prev));
      break;
    default:
      S->Hw = 0;
      D97Apply(S, 0u, Prev);
      break;
  }
}

void
TestIrqMirror (void)
{
  static const uint32_t Board[] = { 0x00u, 0x20u, 0x40u, 0x60u };
  D97_IRQ  S;
  D97_IRQ  A;
  D97_IRQ  B;
  uint32_t Old;
  uint32_t OldHw;
  uint32_t Seed = 0x2545F491u;
  uint32_t Viol = 0;
  uint32_t i;
  uint32_t j;
  uint32_t Port;
  uint32_t Act;
  uint32_t Want;

  Section("DSP-SCAN-VSYNC mirror");

  // 写法表：四种实测镜像两两组合、两个口
  for (i = 0; i < 4; i++) {
    for (j = 0; j < 4; j++) {
      for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
        Act = RkgDispCalcIrqPortAct(Board[i], Board[j], Port);
        if ((RkgDispCalcIrqRearmPorts(Board[j]) & RKG_DISP_PORT_BIT(Port)) == 0) {
          Want = RKG_DISP_IRQ_ACT_MASK;
        } else if ((RkgDispCalcIrqRearmPorts(Board[i]) & RKG_DISP_PORT_BIT(Port)) != 0) {
          Want = RKG_DISP_IRQ_ACT_KEEP;
        } else {
          Want = RKG_DISP_IRQ_ACT_OPEN;
        }
        Check(Act == Want, "act 0x%02x -> 0x%02x port %u: %u (want %u)", Board[i], Board[j], Port, Act, Want);
      }
    }
  }
  Check(RkgDispCalcIrqPortAct(0x00u, 0x60u, RKG_DISP_PORT0) == RKG_DISP_IRQ_ACT_OPEN &&
        RkgDispCalcIrqPortAct(0x00u, 0x60u, RKG_DISP_PORT1) == RKG_DISP_IRQ_ACT_OPEN,
        "board init after the second port lit (0x40 -> 0x60, hardware masked first): both ports open");
  Check(RkgDispCalcIrqPortAct(0x60u, 0x40u, RKG_DISP_PORT0) == RKG_DISP_IRQ_ACT_MASK &&
        RkgDispCalcIrqPortAct(0x60u, 0x40u, RKG_DISP_PORT1) == RKG_DISP_IRQ_ACT_MASK,
        "CRTC_VSYNC off with the second port lit (0x60 -> 0x40): both ports masked, request bit kept");
  Check(RkgDispCalcIrqPortAct(0x60u, 0x60u, RKG_DISP_PORT1) == RKG_DISP_IRQ_ACT_KEEP,
        "repeated enable (0x60 -> 0x60): not written, a pending FS_FIELD is not cleared");
  Check(RkgDispCalcIrqPortAct(0x60u, 0x60u, 2u) == RKG_DISP_IRQ_ACT_MASK &&
        RkgDispCalcIrqPortAct(0x60u, 0x60u, 0xFFFFFFFFu) == RKG_DISP_IRQ_ACT_MASK,
        "target 2 not running (bit2 clear) and a port out of range (0xffffffff): mask");
  Check(RkgDispCalcIrqPortAct(0xFFFFFFFFu, 0x7Du, RKG_DISP_PORT1) == RKG_DISP_IRQ_ACT_KEEP &&
        RkgDispCalcIrqPortAct(0x1Fu, 0x7Du, RKG_DISP_PORT0) == RKG_DISP_IRQ_ACT_OPEN,
        "stray bits (0xffffffff, 0x7d, 0x1f) follow the FS_FIELD and PORT1 bits only");

  // 任意序列：每一步之后硬件等于镜像推出的位图
  memset(&S, 0, sizeof(S));
  for (i = 0; i < 4000u; i++) {
    Seed = Seed * 1664525u + 1013904223u;
    D97Op(&S, (Seed >> 16) % 6u);
    if (S.Hw != RkgDispCalcIrqRearmPorts(S.En)) {
      Viol++;
    }
  }
  Check(Viol == 0u && S.Bad == 0u, "4000 random steps under the lock: hardware always equals the mirror (%u, keep %u)",
        Viol, S.Bad);

  // 交错：旧写法里第二个口点亮判到全局位已开，ControlInterrupt(FALSE) 插进来关掉全局位并屏蔽两个口，点亮随后写 VP1。
  Old = 0x20u | RKG_DISP_IRQ_PORT1;                 // 点亮先置镜像位，读到全局位开着
  Old &= ~RKG_DISP_VOP2_INT_FS_FIELD;               // ControlInterrupt(FALSE) 清全局位
  OldHw = 0u;                                       //   并屏蔽 VP2、VP1
  OldHw |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);       // 点亮接着写 VP1 使能
  Check(Old == 0x40u && OldHw != RkgDispCalcIrqRearmPorts(Old),
        "old unlocked interleaving: mirror 0x%02x but VP1 enabled while CRTC_VSYNC is off", Old);
  // 锁内两种先后次序
  memset(&A, 0, sizeof(A));
  D97Op(&A, 0);
  D97Op(&A, 2);
  D97Op(&A, 1);
  memset(&B, 0, sizeof(B));
  D97Op(&B, 0);
  D97Op(&B, 1);
  D97Op(&B, 2);
  Check(A.En == 0x40u && A.Hw == 0u && B.En == 0x40u && B.Hw == 0u,
        "under the lock, lit then disable or disable then lit: 0x40, both ports masked (0x%x, 0x%x)", A.Hw, B.Hw);
  // 反向交错：ControlInterrupt(TRUE) 与待机
  memset(&A, 0, sizeof(A));
  D97Op(&A, 2);
  D97Op(&A, 3);
  D97Op(&A, 0);
  memset(&B, 0, sizeof(B));
  D97Op(&B, 2);
  D97Op(&B, 0);
  D97Op(&B, 3);
  Check(A.En == 0x20u && A.Hw == 0x1u && B.En == 0x20u && B.Hw == 0x1u,
        "under the lock, standby and CRTC_VSYNC enable in either order: 0x20, VP1 masked (0x%x, 0x%x)", A.Hw, B.Hw);

  // 系统中断组：偏移取厂商头文件，屏蔽覆盖低半字全部，清按读到的状态
  Check(RKG_DISP_VOP2_SYS_INT_EN(0) == 0x80u && RKG_DISP_VOP2_SYS_INT_CLR(0) == 0x84u &&
        RKG_DISP_VOP2_SYS_INT_STATUS(0) == 0x88u, "SYS0 INT_EN/CLR/STATUS at 0x80/0x84/0x88");
  Check(RKG_DISP_VOP2_SYS_INT_EN(1) == 0x90u && RKG_DISP_VOP2_SYS_INT_CLR(1) == 0x94u &&
        RKG_DISP_VOP2_SYS_INT_STATUS(1) == 0x98u, "SYS1 INT_EN/CLR/STATUS at 0x90/0x94/0x98");
  Check(RkgDispCalcIntMask(RKG_DISP_VOP2_SYS_INT_ALL) == 0xFFFF0000u, "SYS mask word 0xffff0000: every data bit to 0");
  Check(RkgDispCalcIntClear(0x1u) == 0x00010001u && RkgDispCalcIntClear(0u) == 0u &&
        RkgDispCalcIntClear(0xFFFFFFFFu) == 0xFFFFFFFFu, "SYS clear word follows the status read (0x1, 0, 0xffffffff)");

  // 总线错误位：BUS_ERRPR 是 bit1（厂商表 rk3568_vop_axi_intrs 第 1 项），初始化先清后开，写字都是 0x00020002
  Check(RKG_DISP_VOP2_SYS_INT_BUS_ERR == 0x2u, "BUS_ERRPR is bit 1 of SYSn INT_EN/STATUS");
  Check(RkgDispCalcIntEnable(RKG_DISP_VOP2_SYS_INT_BUS_ERR) == 0x00020002u &&
            RkgDispCalcIntClear(RKG_DISP_VOP2_SYS_INT_BUS_ERR) == 0x00020002u,
        "BUS_ERRPR clear and enable words are 0x00020002 (rockchip_drm_vop2.c writes BUS_ERRPR << 16 | BUS_ERRPR)");
  // ISR 的认领：只有总线错误位算；别的位（没有使能的源）只清不认领
  Check(RkgDispCalcSysIrqClaim(0u, 0u) == 0u, "no status: not claimed");
  Check(RkgDispCalcSysIrqClaim(0x2u, 0u) == 1u && RkgDispCalcSysIrqClaim(0u, 0x2u) == 2u &&
            RkgDispCalcSysIrqClaim(0x2u, 0x2u) == 3u,
        "BUS_ERRPR in SYS0 / SYS1 / both: claim bits 1 / 2 / 3");
  Check(RkgDispCalcSysIrqClaim(0xFFFDu, 0x1u) == 0u, "every other bit set, BUS_ERRPR clear: not claimed");
  Check(RkgDispCalcSysIrqClaim(0xFFFFFFFFu, 0x0003u) == 3u, "BUS_ERRPR with other bits: still claimed");
}

// =====================================================================================================================
// DSP-SCAN-VSYNC setup：写不写 VP 中断寄存器——设备启动时的初始化与恢复接管时的重设用同一个判定
// =====================================================================================================================
// 驱动里 RkgDispIrqInit 与 RkgDispIrqRearm 都按 RkgDispCalcIrqSetup(有上下文, VOP2 已映射) 决定写不写；上下文建不建
// 由 RkgDispCalcContextWanted(GpuDisplay, Vop2Irq) 决定。本组把两个函数接起来，按开关组合核对结论。
// 开发板实测的两种配置：缺省 "GpuDisplay 1, Vop2Irq 0"（初始化行 "VP2 FS_FIELD enabled (INT_EN 0x00200020,
// IrqEnable 0x00 -> 0x20, GpuDisplay 1, Vop2Irq 0)"）；只设 Vop2Irq 的 "GpuDisplay 0, Vop2Irq 1"（"disp: context
// created: GpuDisplay 0, Vop2Irq 1" 与 "VP2 FS_FIELD enabled (INT_EN 0x00200020, GpuDisplay 0, Vop2Irq 1)"）。
// 注册表开关没有"未定"取值：0、1 之外另输入 2 与 0xFFFFFFFF（非 0 都按开）。
void
TestIrqSetup (void)
{
  static const struct {
    uint32_t    GpuDisplay;
    uint32_t    Vop2Irq;
    uint32_t    Context;    // 期望：建不建显示上下文
    const char *What;
  } Rows[] = {
    { 0u,          0u,          0u, "GpuDisplay 0, Vop2Irq 0: no context" },
    { 1u,          0u,          1u, "board default GpuDisplay 1, Vop2Irq 0" },
    { 0u,          1u,          1u, "board GpuDisplay 0, Vop2Irq 1 (interrupt only, no display source)" },
    { 1u,          1u,          1u, "GpuDisplay 1, Vop2Irq 1" },
    { 2u,          0u,          1u, "GpuDisplay 2, Vop2Irq 0 (non-zero counts as on)" },
    { 0u,          0xFFFFFFFFu, 1u, "GpuDisplay 0, Vop2Irq 0xffffffff (non-zero counts as on)" },
  };
  uint32_t Ctx;
  uint32_t Mirror;
  uint32_t i;

  Section("DSP-SCAN-VSYNC setup");

  Check(RKG_DISP_IRQ_SETUP_NONE != RKG_DISP_IRQ_SETUP_NOT_MAPPED && RKG_DISP_IRQ_SETUP_NONE != RKG_DISP_IRQ_SETUP_WRITE &&
        RKG_DISP_IRQ_SETUP_NOT_MAPPED != RKG_DISP_IRQ_SETUP_WRITE, "the three setup results are distinct");

  for (i = 0; i < sizeof(Rows) / sizeof(Rows[0]); i++) {
    Ctx = RkgDispCalcContextWanted(Rows[i].GpuDisplay, Rows[i].Vop2Irq);
    Check(Ctx == Rows[i].Context, "%s: context %u", Rows[i].What, Ctx);
    // VOP2 已映射：有上下文就写，不看是哪个开关建的上下文；没有上下文时不写、不记日志。
    Check(RkgDispCalcIrqSetup(Ctx, 1u) == ((Rows[i].Context != 0u) ? RKG_DISP_IRQ_SETUP_WRITE : RKG_DISP_IRQ_SETUP_NONE),
          "%s, vop2 mapped: init and rearm both %s", Rows[i].What,
          (Rows[i].Context != 0u) ? "write INT_EN" : "return without a register access");
    // VOP2 没有映射：有上下文时记原因、不写；没有上下文时仍是"无"。
    Check(RkgDispCalcIrqSetup(Ctx, 0u) ==
            ((Rows[i].Context != 0u) ? RKG_DISP_IRQ_SETUP_NOT_MAPPED : RKG_DISP_IRQ_SETUP_NONE),
          "%s, vop2 not mapped: %s", Rows[i].What,
          (Rows[i].Context != 0u) ? "not written, the reason is logged" : "no context comes first");
  }
  Check(RkgDispCalcIrqSetup(0u, 1u) == RKG_DISP_IRQ_SETUP_NONE && RkgDispCalcIrqSetup(7u, 9u) == RKG_DISP_IRQ_SETUP_WRITE,
        "inputs are booleans: no context wins over a mapping, any non-zero value counts as set");

  // 只设 Vop2Irq 的配置走一遍"初始化 → 恢复"：系统没有显示源，不调 ControlInterrupt，镜像停在初始化的 0x20；
  // 恢复时判定为写，按镜像重新打开 VP2。固件在电源循环中屏蔽过 INT_EN 时，计数用的中断因此回来。
  Ctx = RkgDispCalcContextWanted(0u, 1u);
  Mirror = (RkgDispCalcIrqSetup(Ctx, 1u) == RKG_DISP_IRQ_SETUP_WRITE) ? RkgDispCalcIrqInitEnable(0x00u) : 0x00u;
  Check(Mirror == 0x20u && RkgDispCalcIrqSetup(Ctx, 1u) == RKG_DISP_IRQ_SETUP_WRITE &&
        RkgDispCalcIrqRearmPorts(Mirror) == RKG_DISP_PORT_BIT(RKG_DISP_PORT0),
        "GpuDisplay 0, Vop2Irq 1: init leaves the mirror at 0x20, the resume re-arm writes and opens VP2 again");
  // 两个开关都为 0：初始化与恢复都不写，镜像保持 0x00。
  Ctx = RkgDispCalcContextWanted(0u, 0u);
  Check(RkgDispCalcIrqSetup(Ctx, 1u) == RKG_DISP_IRQ_SETUP_NONE,
        "GpuDisplay 0, Vop2Irq 0: neither init nor the resume re-arm touches INT_EN");
}

// =====================================================================================================================
// DSP-MON-HPD hpd：热插拔的去抖状态机——用例与 TestDebounce 相同，另输入开发板原值
// =====================================================================================================================
// 状态机规则：连续 2 次相同且与稳定态不同才翻转；单次毛刺只更新 PrevRaw。
// 开发板原值（"hpd: hdmi1 status change" 行）：
// 拔掉时 SOC_STATUS1 = 0x005f2240 / 0x009f2240 / 0x00df2240，插回时 0x1d7f2240 / 0x1dbf2240 / 0x1dff2240。
// 同一个文件里每次变化前后还有若干次同值采样，所以每个值按轮询周期连续喂两次。
// 第二个口的去抖：驱动用 RkgDispHpdDebStepN 两个方向各 2 个采样。HOST_DEB2 是去抖器合一之前第二个口的两采样状态机，
// 只留在单测里作参照模型（D70 核对两者逐拍相同）：新采样与上一次原始采样相同、且与稳定态不同才翻转。
#define HOST_DEB_P1(D, S) RkgDispHpdDebStepN((D), (S), RKG_DISP_HPD_PORT1_SAMPLES, RKG_DISP_HPD_PORT1_SAMPLES)
typedef struct _HOST_DEB2 {
  int PrevRaw;
  int Stable;
} HOST_DEB2;
#define HOST_DEB2_INIT { -1, -1 }

static int
HostDebStep2 (HOST_DEB2 *Deb, int Sample)
{
  if (Sample != 0 && Sample != 1) {
    return -1;
  }
  if (Deb->PrevRaw < 0) {
    Deb->PrevRaw = Sample;
    Deb->Stable = Sample;
    return -1;
  }
  if (Sample == Deb->PrevRaw && Sample != Deb->Stable) {
    Deb->Stable = Sample;
    return Sample;
  }
  Deb->PrevRaw = Sample;
  return -1;
}

void
TestHpd (void)
{
  RKG_DISP_HPD_DEB_N D = RKG_DISP_HPD_DEB_N_INIT;
  int              Notifies = 0;
  int              R;

  Section("DSP-MON-HPD hpd");

  // 轮询口径：250 ms 一轮、连续 2 个采样才翻转，所以稳定态变化最迟 500 ms 报出。
  Check(RKG_DISP_HPD_POLL_MS == 250u, "poll period 250 ms: a stable change is reported within 500 ms");
  Check(RKG_DISP_SYS_GRF_SOC_STATUS1_OFF == 0x384u && RKG_DISP_SYS_GRF_HDMI1_HPD_BIT == 24u,
        "hpd sample = sys_grf+0x384 bit24 (hdmi1)");

  // 未初始化：第一个采样只播种，不报变化（开机电平就是初始稳定态）
  R = HOST_DEB_P1(&D, 1);
  Check(R == -1 && D.Stable == 1 && D.Last == 1, "first sample seeds only: no change, stable 1");
  Check(HOST_DEB_P1(&D, 1) == -1, "same as stable again: no change");
  // 单次毛刺 0：只更新 PrevRaw，稳定态不动
  Check(HOST_DEB_P1(&D, 0) == -1 && HOST_DEB_P1(&D, 1) == -1 && D.Stable == 1,
        "one-sample glitch (0 between 1s): stable stays 1");
  // 连续 2 个 0：翻转一次，之后同值不再报
  Check(HOST_DEB_P1(&D, 0) == -1, "first 0 after stable 1: no change yet");
  R = HOST_DEB_P1(&D, 0);
  if (R >= 0) {
    Notifies++;
  }
  Check(R == 0 && Notifies == 1, "second 0 in a row: change to 0, reported once");
  Check(HOST_DEB_P1(&D, 0) == -1, "0 again while stable 0: no change");
  // 单次毛刺 1
  Check(HOST_DEB_P1(&D, 1) == -1 && HOST_DEB_P1(&D, 0) == -1 && D.Stable == 0,
        "one-sample glitch (1 between 0s): stable stays 0");
  // 连续 2 个 1：第二次翻转
  Check(HOST_DEB_P1(&D, 1) == -1, "first 1 after stable 0: no change yet");
  R = HOST_DEB_P1(&D, 1);
  if (R >= 0) {
    Notifies++;
  }
  Check(R == 1 && D.Stable == 1 && Notifies == 2, "second 1 in a row: change to 1, reported once");
  // 非法采样：按无变化处理，不动状态
  Check(HOST_DEB_P1(&D, 7) == -1 && D.Stable == 1 && D.Last == 1,
        "sample 7: no change, state untouched");
  Check(HOST_DEB_P1(&D, -1) == -1 && D.Stable == 1 && D.Last == 1,
        "sample -1: no change, state untouched");

  // 开发板原值：六次稳定态（拔、插、拔、插、拔、插）各喂两次，第一次播种、其余五次各报一次变化。
  {
    static const uint32_t kBoard[12] = {
      0x005f2240u, 0x005f2240u,      // 拔掉（播种：开机后第一次采到断开）
      0x1d7f2240u, 0x1d7f2240u,      // 插回 → connected 1
      0x009f2240u, 0x009f2240u,      // 拔掉 → connected 0
      0x1dbf2240u, 0x1dbf2240u,      // 插回 → connected 1
      0x00df2240u, 0x00df2240u,      // 拔掉 → connected 0
      0x1dff2240u, 0x1dff2240u,      // 插回 → connected 1
    };
    static const int kBit[12] = { 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1 };
    int i;
    int Bad = 0;

    for (i = 0; i < 12; i++) {
      if ((int)((kBoard[i] >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u) != kBit[i]) {
        Bad++;
      }
    }
    Check(Bad == 0, "board soc_status1 samples: bit24 gives the six connected values of the board log (mismatches %d)",
          Bad);

    D.Last = -1;
    D.Stable = -1;
    D.Run = 0u;
    Notifies = 0;
    for (i = 0; i < 12; i++) {
      if (HOST_DEB_P1(&D, (int)((kBoard[i] >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u)) >= 0) {
        Notifies++;
      }
    }
    Check(Notifies == 5 && D.Stable == 1, "board sequence: one seed + five changes, ends connected 1 (got %d)", Notifies);
  }
}

// =====================================================================================================================
// 第二个口的 HPD 脉冲：两档规则（低电平不超过 2000 ms 回到高时重读 EDID 比对，超过按拔掉），不看拓扑与点亮状态
// =====================================================================================================================
// 开发板实测的 Pixio 脉冲（毫秒）：第二个口关闭之后 750、800；从无信号收到信号之后 631、642、679；点亮之后 504、796；
// HdmiTestMask = 2 模拟拔线的一段 11 289。另按阈值两侧取 1 999、2 000、2 001 ms 与 5 000 ms。
// 逐拍模拟与热插拔线程的 RkgDispHpdPort1Tick 相同：先记原始低电平的起止，再去抖（两个方向各 2 个采样），翻转时取
// 处置，最后看压着的一段有没有超过阈值。采样取开发板实测的两个 SOC_STATUS1 原值（bit24）。
// 时间轴（毫秒）：0、250 两拍高（第一拍播种）；从 500 起每 250 ms 一拍低，直到满 LowMs；500 + LowMs 读到高，之后每
// 250 ms 再一拍高。
typedef struct _HPD_PULSE_SIM {
  uint32_t Unplugs;    // 按拔掉处置并上报的次数
  uint32_t Connects;   // 按接上处置的次数
  uint32_t Ignores;    // 回到高时按脉冲忽略（重读比对）的次数
  uint32_t RiseStep;   // 上升沿那一拍的结论；没有上升沿时为 0xFFFFFFFF
} HPD_PULSE_SIM;

static HPD_PULSE_SIM
HpdPulseSim (uint32_t LowMs)
{
  static const uint32_t kLow = 0x005f2240u;    // 开发板实测：拉低那一拍的 SOC_STATUS1
  static const uint32_t kHigh = 0x1d7f2250u;   // 开发板实测：回到高之后的 SOC_STATUS1
  RKG_DISP_HPD_DEB_N D = RKG_DISP_HPD_DEB_N_INIT;
  HPD_PULSE_SIM      S;
  uint32_t           Times[64];
  uint32_t           Regs[64];
  uint32_t           N = 0;
  uint32_t           T;
  uint32_t           k;
  uint32_t           LowSince = 0;
  uint32_t           LowActive = 0;
  uint32_t           LastLowMs = 0;
  uint32_t           Pending = 0;

  memset(&S, 0, sizeof(S));
  S.RiseStep = 0xFFFFFFFFu;
  for (k = 0; k < 2u; k++) {
    Times[N] = k * RKG_DISP_HPD_POLL_MS;
    Regs[N++] = kHigh;
  }
  for (T = 0; T < LowMs && N < 56u; T += RKG_DISP_HPD_POLL_MS) {
    Times[N] = 500u + T;
    Regs[N++] = kLow;
  }
  for (k = 0; k < 4u; k++) {
    Times[N] = 500u + LowMs + k * RKG_DISP_HPD_POLL_MS;
    Regs[N++] = kHigh;
  }

  for (k = 0; k < N; k++) {
    int      Sample = (int)((Regs[k] >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u);
    uint32_t Now = Times[k];
    uint32_t Step;
    uint32_t Ms;
    int      Changed;

    if (Sample == 0) {
      if (LowActive == 0u) {
        LowActive = 1;
        LowSince = Now;
      }
    } else if (LowActive != 0u) {
      LastLowMs = Now - LowSince;
      LowActive = 0;
    }
    Changed = RkgDispHpdDebStepN(&D, Sample, RKG_DISP_HPD_PORT1_SAMPLES, RKG_DISP_HPD_PORT1_SAMPLES);
    if (Changed >= 0) {
      Ms = (LowActive != 0u) ? Now - LowSince : LastLowMs;
      Step = RkgDispCalcHpdPulseStep((uint32_t)Changed, Ms, Pending);
      if (Changed != 0) {
        S.RiseStep = Step;
      }
      switch (Step) {
        case RKG_DISP_HPD_PULSE_DEFER:
          Pending = 1;
          break;
        case RKG_DISP_HPD_PULSE_IGNORE:
          Pending = 0;
          S.Ignores++;
          break;
        case RKG_DISP_HPD_PULSE_REPLUG:
          Pending = 0;
          S.Unplugs++;
          S.Connects++;
          break;
        case RKG_DISP_HPD_PULSE_UNPLUG:
          Pending = 0;
          S.Unplugs++;
          break;
        default:
          Pending = 0;
          S.Connects++;
          break;
      }
    }
    if (Pending != 0u && D.Stable == 0) {
      Ms = (LowActive != 0u) ? Now - LowSince : LastLowMs;
      if (RkgDispCalcHpdPulseStep(0u, Ms, 1u) == RKG_DISP_HPD_PULSE_UNPLUG) {
        Pending = 0;
        S.Unplugs++;
      }
    }
  }
  return S;
}

void
TestHpdPulse (const uint8_t *BoardEdid, uint32_t BoardEdidLen)
{
  static const uint32_t kBoardMs[] = { 504u, 631u, 642u, 679u, 750u, 796u, 800u };
  static const uint32_t kEdgeMs[] = { 1999u, 2000u, 2001u, 5000u, 11289u };
  HPD_PULSE_SIM Sim;
  uint32_t      i;
  uint32_t      Bad;

  Section("DSP-MON-HPD hpd pulse");

  Check(RKG_DISP_HPD_PULSE_MS == 2000u && RKG_DISP_HPD_PORT1_SAMPLES == 2u,
        "pulse threshold 2000 ms, port 1 debounce 2 samples each way");

  // 纯函数逐格：下降沿与压着的一段只看时长；上升沿看这一段有没有压着（没压着 = 已按拔掉上报或从没低过）。
  Check(RkgDispCalcHpdPulseStep(0u, 0u, 0u) == RKG_DISP_HPD_PULSE_DEFER &&
            RkgDispCalcHpdPulseStep(0u, 2000u, 0u) == RKG_DISP_HPD_PULSE_DEFER &&
            RkgDispCalcHpdPulseStep(0u, 2001u, 0u) == RKG_DISP_HPD_PULSE_UNPLUG &&
            RkgDispCalcHpdPulseStep(0u, 2001u, 1u) == RKG_DISP_HPD_PULSE_UNPLUG,
        "falling edge / pending: 0 and 2000 ms defer, 2001 ms unplugs whether pending or not");
  Check(RkgDispCalcHpdPulseStep(1u, 0u, 0u) == RKG_DISP_HPD_PULSE_CONNECT &&
            RkgDispCalcHpdPulseStep(1u, 11289u, 0u) == RKG_DISP_HPD_PULSE_CONNECT,
        "rising edge without a pending low (unplug already reported): connect, whatever the duration");
  Check(RkgDispCalcHpdPulseStep(1u, 2000u, 1u) == RKG_DISP_HPD_PULSE_IGNORE &&
            RkgDispCalcHpdPulseStep(1u, 2001u, 1u) == RKG_DISP_HPD_PULSE_REPLUG,
        "rising edge of a pending low: up to 2000 ms ignored (re-read and compare), over it unplug then connect");
  Bad = 0u;
  for (i = 0; i < (uint32_t)(sizeof(kBoardMs) / sizeof(kBoardMs[0])); i++) {
    if (RkgDispCalcHpdPulseStep(0u, kBoardMs[i], 0u) != RKG_DISP_HPD_PULSE_DEFER ||
        RkgDispCalcHpdPulseStep(1u, kBoardMs[i], 1u) != RKG_DISP_HPD_PULSE_IGNORE) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the 7 board pulses (504-800 ms): deferred, then ignored (mismatches %u)", Bad);

  // 整段逐拍：开发板实测的七个时长都整段忽略（一次重读比对、不上报）；超过阈值的按拔掉上报一次、回到高接上一次。
  Bad = 0u;
  for (i = 0; i < (uint32_t)(sizeof(kBoardMs) / sizeof(kBoardMs[0])); i++) {
    Sim = HpdPulseSim(kBoardMs[i]);
    if (Sim.Unplugs != 0u || Sim.Connects != 0u || Sim.Ignores != 1u || Sim.RiseStep != RKG_DISP_HPD_PULSE_IGNORE) {
      Bad++;
      printf("        %u ms: unplugs %u, connects %u, ignores %u, rise step %u\n", kBoardMs[i], Sim.Unplugs,
             Sim.Connects, Sim.Ignores, Sim.RiseStep);
    }
  }
  Check(Bad == 0u, "board pulses end to end: each ignored once with a re-read, no unplug, no connect (mismatches %u)",
        Bad);
  Bad = 0u;
  for (i = 0; i < (uint32_t)(sizeof(kEdgeMs) / sizeof(kEdgeMs[0])); i++) {
    Sim = HpdPulseSim(kEdgeMs[i]);
    if (kEdgeMs[i] <= RKG_DISP_HPD_PULSE_MS) {
      if (Sim.Unplugs != 0u || Sim.Connects != 0u || Sim.Ignores != 1u) {
        Bad++;
      }
    } else if (Sim.Unplugs != 1u || Sim.Connects != 1u || Sim.Ignores != 0u ||
               Sim.RiseStep != RKG_DISP_HPD_PULSE_CONNECT) {
      Bad++;
    }
    if (Bad != 0u) {
      printf("        %u ms: unplugs %u, connects %u, ignores %u, rise step %u\n", kEdgeMs[i], Sim.Unplugs,
             Sim.Connects, Sim.Ignores, Sim.RiseStep);
    }
  }
  Check(Bad == 0u, "1999/2000 ms ignored; 2001, 5000 and the board's 11289 ms simulated unplug: one unplug after the "
        "threshold, one connect when high (mismatches %u)", Bad);
  Sim = HpdPulseSim(200u);
  Check(Sim.Unplugs == 0u && Sim.Connects == 0u && Sim.Ignores == 0u && Sim.RiseStep == 0xFFFFFFFFu,
        "a 200 ms low (one low sample) never flips the debounce: nothing happens");

  // ---- 被忽略的脉冲之后的 EDID 比对（RkgDispCalcHpdEdidSame）：真实输入用板上 Pixio 的 384 字节 EDID（第二个口
  // 那台）。与自己比相同；一个字节不同时位置与两边的值都报得出；长度不同而公共前缀相同时，位置取短侧的长度、短侧
  // 回"没有字节"。
  {
    // = driver\dispout.h 的 RKG_DISP_EDID_MAX（目标缓存 512 字节；本测试不包含 dispout.h，值改了要跟着改）
    uint8_t  Changed[512u];
    uint32_t Idx = 0xFFFFFFFFu;
    uint32_t OldVal = 0u;
    uint32_t NewVal = 0u;

    Check(RkgDispCalcHpdEdidSame(BoardEdid, BoardEdidLen, BoardEdid, BoardEdidLen, &Idx, &OldVal, &NewVal) == 1u,
          "the board pixio edid (%u byte(s)) compared with itself: identical, no index written", BoardEdidLen);
    memcpy(Changed, BoardEdid, BoardEdidLen);
    Changed[126] = (uint8_t)(BoardEdid[126] ^ 0xFFu);   // 字节 126 是扩展块数：显示器长出扩展块时变的正是它
    Check(RkgDispCalcHpdEdidSame(BoardEdid, BoardEdidLen, Changed, BoardEdidLen, &Idx, &OldVal, &NewVal) == 0u &&
              Idx == 126u && OldVal == BoardEdid[126] && NewVal == Changed[126],
          "byte 126 flipped 0x%02x -> 0x%02x: differs at byte 126 with both values", BoardEdid[126], Changed[126]);
    Check(RkgDispCalcHpdEdidSame(BoardEdid, 256u, BoardEdid, BoardEdidLen, &Idx, &OldVal, &NewVal) == 0u &&
              Idx == 256u && OldVal == RKG_DISP_HPD_EDID_NO_BYTE && NewVal == BoardEdid[256],
          "256 bytes against 384 with a common prefix: differs at byte 256, the short side has no byte there");
    Check(RkgDispCalcHpdEdidSame(BoardEdid, BoardEdidLen, BoardEdid, 0u, &Idx, &OldVal, &NewVal) == 0u &&
              Idx == 0u && OldVal == BoardEdid[0] && NewVal == RKG_DISP_HPD_EDID_NO_BYTE,
          "an empty re-read: differs at byte 0, the re-read has no byte there");
  }
  Check(((0x005f2240u >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u) == 0u &&
            ((0x1d7f2250u >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u) == 1u,
        "board soc_status1 0x005f2240 reads hpd low, 0x1d7f2250 reads hpd high");
}

// =====================================================================================================================
// DSP-HDMI-H20 hpd test switches：第二个口的两个测试开关的判据（纯函数 RkgDispCalcHpdMasked、
// RkgDispCalcTestBitRising、RkgDispCalcEdidTestAccept）逐项核对。
// 覆盖：
//   * HPD 掩码对原始电平 0/1 × 掩码 0、0x2、0x200、0x202、0xFFFFFFFF × 端口 0/1 共 20 格，逐格钉字面量，
//     端口 0 的一条都不许被掩码改掉（第一个口是远程验收通道，开着掩码重启 GPU 设备也要照常出图）；
//     另补 4 格端口号不是 1 的取值（含越界），它们与端口 0 走同一条判据。
//   * bit9 的上升沿对旧值、新值的四种组合，另补"只有别的位在变"与"位宽传 0"。
//   * EdidTestPort1 的用例拿两份真实 EDID 各输入一遍（板上第一个口的 Linkr 256 字节、Pixio 384 字节），
//     外加长度 0、255、257 与全 0 四种坏输入；长度与校验两格先按 RkgDispEdidValidate 判再喂进受理，
//     本组不另算一遍校验和（不留第二套判定）。
// 真实输入：掩码的原始电平取自板上 HPD 状态寄存器 SYS_GRF +0x384 的实际位形状——端口 1 = bit24、端口 0 =
// bit16，拔掉读到 0x005f2240、插回读到 0x1d7f2240，开机播种值 0x1d3f2240。
// 先把那一位取出来，再喂进掩码。
// =====================================================================================================================
typedef struct _HOST_HPD_MASK_CELL {
  uint32_t Raw;      // 按端口取出的一位电平（0/1）
  uint32_t Mask;     // HdmiTestMask 的取值
  uint32_t Port;     // 端口号（0 = 第一个口，1 = 第二个口）
  uint32_t Want;     // 期望的掩码后电平
} HOST_HPD_MASK_CELL;

static const HOST_HPD_MASK_CELL kHpdMaskCells[] = {
  // ---- 端口 0：五种掩码 × 两个电平，十格全都原样回（含 0xFFFFFFFF）----
  { 0u, 0x00000000u, 0u, 0u }, { 0u, 0x00000002u, 0u, 0u }, { 0u, 0x00000200u, 0u, 0u },
  { 0u, 0x00000202u, 0u, 0u }, { 0u, 0xFFFFFFFFu, 0u, 0u }, { 1u, 0x00000000u, 0u, 1u },
  { 1u, 0x00000002u, 0u, 1u }, { 1u, 0x00000200u, 0u, 1u }, { 1u, 0x00000202u, 0u, 1u },
  { 1u, 0xFFFFFFFFu, 0u, 1u },
  // ---- 端口 1：只有 bit1（0x2）置位时读成低；0x202 与 0xFFFFFFFF 都含 bit1 ----
  { 0u, 0x00000000u, 1u, 0u }, { 0u, 0x00000002u, 1u, 0u }, { 0u, 0x00000200u, 1u, 0u },
  { 0u, 0x00000202u, 1u, 0u }, { 0u, 0xFFFFFFFFu, 1u, 0u }, { 1u, 0x00000000u, 1u, 1u },
  { 1u, 0x00000002u, 1u, 0u }, { 1u, 0x00000200u, 1u, 1u }, { 1u, 0x00000202u, 1u, 0u },
  { 1u, 0xFFFFFFFFu, 1u, 0u },
  // ---- 端口号不是 1 的另外四格（2 与 0xFFFFFFFF 是调用方传错端口号时的形状）：与端口 0 同一条判据 ----
  { 1u, 0xFFFFFFFFu, 2u, 1u }, { 0u, 0xFFFFFFFFu, 2u, 0u }, { 1u, 0xFFFFFFFFu, 0xFFFFFFFFu, 1u },
  { 0u, 0x00000002u, 2u, 0u },
};

// bit9 的上升沿：旧值与新值这一位的四种组合，另加"别的位在变""一次写满""位宽传 0"。
typedef struct _HOST_TEST_EDGE_CELL {
  uint32_t Old;
  uint32_t New;
  uint32_t Bit;
  uint32_t Want;
} HOST_TEST_EDGE_CELL;

static const HOST_TEST_EDGE_CELL kTestEdgeCells[] = {
  { 0x00000000u, 0x00000000u, 0x00000200u, 0u },   // 旧 0、新 0
  { 0x00000000u, 0x00000200u, 0x00000200u, 1u },   // 旧 0、新 1：唯一的上升沿
  { 0x00000200u, 0x00000000u, 0x00000200u, 0u },   // 旧 1、新 0：下降沿不重复清
  { 0x00000200u, 0x00000200u, 0x00000200u, 0u },   // 一直保持：每秒重读同一个值都回 0
  { 0x00000002u, 0x00000202u, 0x00000200u, 1u },   // bit1 开着时再开 bit9
  { 0x00000202u, 0x00000002u, 0x00000200u, 0u },   // 只清 bit9、bit1 留着
  { 0x00000000u, 0x00000002u, 0x00000200u, 0u },   // 只有 bit1 在变：bit9 那格不动
  { 0x00000000u, 0xFFFFFFFFu, 0x00000200u, 1u },   // 一次写满：bit9 也过了一次上升沿
  { 0xFFFFFFFFu, 0x00000000u, 0x00000200u, 0u },   // 一次清光：是下降沿
  { 0x00000000u, 0x00000002u, 0x00000002u, 1u },   // 同一份判据给 bit1（判据不认位号）
  { 0x00000000u, 0xFFFFFFFFu, 0x00000000u, 0u },   // 位宽传 0：没有这一位
  { 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0u },   // 位宽传 0 且旧值全 1
};

// EdidTestPort1 的受理输入：字节来源 + 注册表类型 + 长度 + 期望结论。Want 用宏名写，读得出是哪一格拦下的。
typedef struct _HOST_EDID_TEST_CELL {
  const uint8_t *Edid;
  uint32_t       Len;
  uint32_t       TypeIsBinary;
  uint32_t       Want;
  const char    *Why;
} HOST_EDID_TEST_CELL;

static const uint8_t kEdidAllZero[128] = { 0 };

void
TestHpdTestSwitches (void)
{
  // 板上那八次读数（拔掉 3 次、插回 3 次、另一次开机后的接上、开机播种值）：bit24 是端口 1，bit16 是端口 0。
  static const uint32_t kSocBoard[] = {
    0x005f2240u, 0x009f2240u, 0x00df2240u, 0x1d7f2240u, 0x1dbf2240u, 0x1dff2240u, 0x1d7f2250u, 0x1d3f2240u
  };
  // 五种掩码：RkgDispCalcHpdMasked 的 24 格与板上八次读数都用这五个。
  static const uint32_t kMasks[] = { 0x00000000u, 0x00000002u, 0x00000200u, 0x00000202u, 0xFFFFFFFFu };
  // 长度不对的两份坏输入从真实的 Linkr 那份截出来 / 多出一字节：255 与 257 都在 128～512 之间，
  // 挡住它们的只能是"整块数"这一格。
  uint8_t               Bad255[RKG_DISP_EDID_BLOCK_SIZE * 2u];
  uint8_t               Bad257[RKG_DISP_EDID_TEST_MAX_BYTES];
  const HOST_EDID_TEST_CELL kEdidCells[] = {
    { kEdidLinkr,   256u, 1u, RKG_DISP_EDID_TEST_OK,       "the board's Linkr, 2 whole blocks" },
    { kEdidPixio,   384u, 1u, RKG_DISP_EDID_TEST_OK,       "Pixio, 3 whole blocks" },
    { kEdidLinkr,     0u, 1u, RKG_DISP_EDID_TEST_BAD_LEN,  "zero bytes" },
    { Bad255,       255u, 1u, RKG_DISP_EDID_TEST_BAD_LEN,  "255 bytes of a valid 2 block edid" },
    { Bad257,       257u, 1u, RKG_DISP_EDID_TEST_BAD_LEN,  "257 bytes: one byte past the last block" },
    { kEdidAllZero, 128u, 1u, RKG_DISP_EDID_TEST_BAD_EDID, "128 bytes of zeros" },
    { kEdidLinkr,   256u, 0u, RKG_DISP_EDID_TEST_BAD_TYPE, "the same bytes stored as REG_DWORD" },
  };
  RKG_DISP_EDID_INFO    Info;
  uint32_t              Row;
  uint32_t              MaskIdx;
  uint32_t              Bad;
  uint32_t              BadPort0;
  uint32_t              BadPort1;
  uint32_t              BadRange;
  uint32_t              Got;
  uint32_t              Want;
  uint32_t              Fires;
  uint32_t              State;
  uint32_t              Lit;
  uint32_t              PowerOff;
  uint32_t              Present;
  uint32_t              HpdHigh;
  uint32_t              Next;
  uint32_t              Step;
  uint32_t              Blocks;
  uint32_t              Validate;
  uint32_t              ModeCount = 0u;
  char                  Mfg[4];

  Section("DSP-HDMI-H20 hpd test switches");

  // ---- 开关的位与界：bit1 = 0x2、bit9 = 0x200，两个界的出处 ----
  Check(RKG_DISP_HDMI_TEST_BIT_HPD_LOW_PORT1 == 0x2u && RKG_DISP_HDMI_TEST_BIT_SCDC_CLEAR == 0x200u,
        "the two switch bits are bit1 (0x%02x) and bit9 (0x%03x)",
        (uint32_t)RKG_DISP_HDMI_TEST_BIT_HPD_LOW_PORT1, (uint32_t)RKG_DISP_HDMI_TEST_BIT_SCDC_CLEAR);
  Check(RKG_DISP_EDID_TEST_MIN_BYTES == (uint32_t)RKG_DISP_EDID_BLOCK_SIZE &&
        RKG_DISP_EDID_TEST_MIN_BYTES == 128u && RKG_DISP_EDID_TEST_MAX_BYTES == 512u,
        "the registry edid takes %u..%u bytes, the short bound being one block",
        (uint32_t)RKG_DISP_EDID_TEST_MIN_BYTES, (uint32_t)RKG_DISP_EDID_TEST_MAX_BYTES);

  // ---- HPD 掩码：24 格逐格钉字面量 ----
  Bad = 0u;
  BadPort0 = 0u;
  BadPort1 = 0u;
  BadRange = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kHpdMaskCells) / sizeof(kHpdMaskCells[0])); Row++) {
    const HOST_HPD_MASK_CELL *C = &kHpdMaskCells[Row];

    Got = RkgDispCalcHpdMasked(C->Raw, C->Mask, C->Port);
    Check(Got == C->Want, "raw %u, mask 0x%08x, port %u -> %u (want %u)", C->Raw, C->Mask, C->Port, Got, C->Want);
    if (Got != C->Want) {
      Bad++;
    }
    if (Got > 1u) {
      BadRange++;                                   // 出的必须还是一位的电平，不能把整字带出来
    }
    // 端口 0（与端口号不是 1 的四格）：任何掩码都不能改它的读数。
    if (C->Port != 1u && Got != C->Raw) {
      BadPort0++;
    }
    // 端口 1：掩码里有 bit1 时一定是 0，没有时一定是原值。
    if (C->Port == 1u && Got != ((C->Mask & 0x2u) != 0u ? 0u : C->Raw)) {
      BadPort1++;
    }
  }
  Check(Bad == 0u, "the %u pinned cells (raw 0/1 x mask 0, 0x2, 0x200, 0x202, 0xFFFFFFFF x port 0/1, plus four "
        "ports other than 1) all match (violations %u)",
        (uint32_t)(sizeof(kHpdMaskCells) / sizeof(kHpdMaskCells[0])), Bad);
  Check(BadPort0 == 0u, "no mask, not even 0xFFFFFFFF, changes what a port other than 1 reads (violations %u)",
        BadPort0);
  Check(BadPort1 == 0u, "port 1 goes low exactly when the mask has bit1 (violations %u)", BadPort1);
  Check(BadRange == 0u, "the masked value is still one bit of level, never a whole word (violations %u)", BadRange);

  // ---- 真实输入：板上八次 SOC_STATUS1 原值按位取出电平再喂 ----
  Bad = 0u;
  BadPort0 = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kSocBoard) / sizeof(kSocBoard[0])); Row++) {
    uint32_t Soc = kSocBoard[Row];
    uint32_t P1 = (Soc >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u;
    uint32_t P0 = (Soc >> RKG_DISP_SYS_GRF_HDMI0_HPD_BIT) & 1u;

    for (MaskIdx = 0u; MaskIdx < (uint32_t)(sizeof(kMasks) / sizeof(kMasks[0])); MaskIdx++) {
      uint32_t M = kMasks[MaskIdx];

      Want = ((M & RKG_DISP_HDMI_TEST_BIT_HPD_LOW_PORT1) != 0u) ? 0u : P1;
      Got = RkgDispCalcHpdMasked(P1, M, RKG_DISP_PORT1);
      if (Got != Want) {
        Bad++;
      }
      // 板上的 Linkr 一直接着：bit16 在这八次读数里都是 1，第一个口的远程通道不能被开关弄断。
      if (RkgDispCalcHpdMasked(P0, M, RKG_DISP_PORT0) != P0 || P0 != 1u) {
        BadPort0++;
      }
    }
    Check(P1 == ((Row < 3u) ? 0u : 1u) && P0 == 1u,
          "board reading 0x%08x: bit24 (port 1) %u, bit16 (port 0) %u - the first three are the unplug samples",
          Soc, P1, P0);
  }
  Check(Bad == 0u, "the eight board readings of sys_grf +0x384 masked for port 1 match the level in the log "
        "(violations %u)", Bad);
  Check(BadPort0 == 0u, "port 0 keeps its connected level for all 8 readings x 5 masks (violations %u)", BadPort0);

  // ---- bit9 的上升沿：旧值 / 新值四种组合与别的位在变的几种 ----
  Bad = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kTestEdgeCells) / sizeof(kTestEdgeCells[0])); Row++) {
    const HOST_TEST_EDGE_CELL *C = &kTestEdgeCells[Row];

    Got = RkgDispCalcTestBitRising(C->Old, C->New, C->Bit);
    Check(Got == C->Want, "old 0x%08x, new 0x%08x, bit 0x%08x -> rising %u (want %u)", C->Old, C->New, C->Bit,
          Got, C->Want);
    if (Got != C->Want) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the edge cells fire only on old 0 / new 1, including the four combinations of bit9 "
        "(violations %u)", Bad);
  Check(RkgDispCalcTestBitRising(0x200u, 0x200u, RKG_DISP_HDMI_TEST_BIT_SCDC_CLEAR) == 0u &&
        RkgDispCalcTestBitRising(0u, 0x2u, RKG_DISP_HDMI_TEST_BIT_HPD_LOW_PORT1) == 1u,
        "holding the switch at one value clears nothing, and bit1's own edge is still a single edge");

  // ---- bit9 那一笔写不写：门判复用守护那一拍的，另加"声明 SCDC"与"真实 HPD 高"两格 ----
  // 64 格里只有一格该写（状态开 + 在出图 + 没关显示器 + 声明 SCDC + 真实 HPD 高），
  // 而且写与不写一律由 RkgDispCalcScdcWatchStep 给——测试开关这一路没有第二套判定。
  Fires = 0u;
  Bad = 0u;
  for (State = 0u; State < 4u; State++) {
    for (Lit = 0u; Lit < 2u; Lit++) {
      for (PowerOff = 0u; PowerOff < 2u; PowerOff++) {
        for (Present = 0u; Present < 2u; Present++) {
          for (HpdHigh = 0u; HpdHigh < 2u; HpdHigh++) {
            Step = RkgDispCalcScdcWatchStep(State, Lit, PowerOff, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next);
            Got = (uint32_t)((Step != RKG_DISP_WATCH_SKIP && Present != 0u && HpdHigh != 0u) ? 1u : 0u);
            if (Got == 1u) {
              Fires++;
              if (State != RKG_DISP_LINK_STATE_ON || Lit == 0u || PowerOff != 0u) {
                Bad++;                                // 写出来了却是门判没过的格：与本组的钉值不符
              }
            }
          }
        }
      }
    }
  }
  Check(Fires == 1u && Bad == 0u, "of the 64 combinations (state x lit x power off x sink declares scdc x real hpd) "
        "exactly one writes the sink scdc (fires %u, violations %u)", Fires, Bad);
  // 五格各自单独不过：去掉哪一格都不写，四格门判与两格附加条件都要在。
  Check(RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_OFF, 1u, 0u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next) ==
        RKG_DISP_WATCH_SKIP, "state off: the watch gate skips, so bit9 writes nothing");
  Check(RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_UNKNOWN, 1u, 0u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next) ==
        RKG_DISP_WATCH_SKIP, "state unknown (port 0's kind): the same gate skips it");
  Check(RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 0u, 0u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next) ==
        RKG_DISP_WATCH_SKIP, "not lit: the same gate skips it");
  Check(RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 1u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next) ==
        RKG_DISP_WATCH_SKIP, "the system has the display off: the same gate skips it");
  Check(RkgDispCalcScdcWatchStep(RKG_DISP_LINK_STATE_ON, 1u, 0u, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next) ==
        RKG_DISP_WATCH_READ, "state on + lit + display on: the gate lets the beat through, so bit9 may write");

  // ---- EdidTestPort1：两份真实 EDID 与四种坏输入 ----
  memcpy(Bad255, kEdidLinkr, sizeof(Bad255));
  memcpy(Bad257, kEdidLinkr, RKG_DISP_EDID_BLOCK_SIZE * 2u);
  Bad257[RKG_DISP_EDID_BLOCK_SIZE * 2u] = 0u;
  Bad = 0u;
  for (Row = 0u; Row < (uint32_t)(sizeof(kEdidCells) / sizeof(kEdidCells[0])); Row++) {
    const HOST_EDID_TEST_CELL *C = &kEdidCells[Row];

    Blocks = 0u;
    // 照驱动的算法：类型与长度前两格拦下时第三格不参与，这时第三个入参传的是"没算过"的占位值。
    Validate = (C->TypeIsBinary != 0u && C->Len <= RKG_DISP_EDID_TEST_MAX_BYTES)
                   ? (uint32_t)RkgDispEdidValidate(C->Edid, C->Len, &Blocks) : (uint32_t)RKG_DISP_EDID_BAD_PARAM;
    Got = RkgDispCalcEdidTestAccept(C->TypeIsBinary, C->Len, Validate);
    Check(Got == C->Want, "%s: type binary %u, %u byte(s), validate %u -> %u (%s, want %u)", C->Why,
          C->TypeIsBinary, C->Len, Validate, Got, RkgDispCalcEdidTestAcceptName(Got), C->Want);
    if (Got != C->Want) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the two real edids are accepted and the four bad lengths plus the wrong type are not "
        "(violations %u)", Bad);
  // 255 与 257 两份都还能整份校验或短一块，挡下它们的必须是"整块数"这一格：把两格的结论都写出来读得清。
  Check((uint32_t)RkgDispEdidValidate(Bad257, 257u, &Blocks) == RKG_DISP_EDID_OK &&
        RkgDispCalcEdidTestAccept(1u, 257u, (uint32_t)RKG_DISP_EDID_OK) == RKG_DISP_EDID_TEST_BAD_LEN,
        "a 257 byte buffer validates but is still refused on the length");
  Check((uint32_t)RkgDispEdidValidate(Bad255, 255u, &Blocks) == RKG_DISP_EDID_SHORT &&
        RkgDispCalcEdidTestAccept(1u, 255u, (uint32_t)RKG_DISP_EDID_SHORT) == RKG_DISP_EDID_TEST_BAD_LEN,
        "a 255 byte buffer is refused on the length, not on the checksum");

  // 两份真实 EDID 的厂商字符串按解析结果读得出（板上判据第 8 步按"256 字节、厂商 RDX"判那一行）。
  (VOID)EdidParseDefault(kEdidLinkr, sizeof(kEdidLinkr), &Info, NULL, 0u, &ModeCount);
  RkgDispEdidManufacturerString(Info.ManufacturerId, Mfg);
  Check(strcmp(Mfg, "RDX") == 0 && Info.ProductCode == 0x0404u,
        "the board's Linkr edid reads as vendor %s product 0x%04x (the replacement line prints both)",
        Mfg, (uint32_t)Info.ProductCode);
  (VOID)EdidParseDefault(kEdidPixio, sizeof(kEdidPixio), &Info, NULL, 0u, &ModeCount);
  RkgDispEdidManufacturerString(Info.ManufacturerId, Mfg);
  Check(Mfg[0] != '\0' && Mfg[3] == '\0' && Info.ProductCode != 0u,
        "the Pixio edid reads as vendor %s product 0x%04x", Mfg, (uint32_t)Info.ProductCode);

  // 结论的英文名都要印得出来（拒绝行只写数字读不出原因），表外的取值要说清那不是原因。
  Check(strcmp(RkgDispCalcEdidTestAcceptName(RKG_DISP_EDID_TEST_OK), "accepted") == 0 &&
        strcmp(RkgDispCalcEdidTestAcceptName(RKG_DISP_EDID_TEST_BAD_TYPE),
               "the registry value is not REG_BINARY") == 0 &&
        strcmp(RkgDispCalcEdidTestAcceptName(RKG_DISP_EDID_TEST_BAD_LEN),
               "the byte count is not a whole number of 128 byte blocks inside 128..512") == 0 &&
        strcmp(RkgDispCalcEdidTestAcceptName(RKG_DISP_EDID_TEST_BAD_EDID),
               "the bytes do not validate as an edid") == 0 &&
        strcmp(RkgDispCalcEdidTestAcceptName(RKG_DISP_EDID_TEST_COUNT), "not a reason value") == 0,
        "all four reasons and the out-of-range code print a name the log can be read with");
  Check(RKG_DISP_EDID_TEST_COUNT == 4u, "the reason codes stay four (the reject dedupe bitmap has one bit each)");
}

// =====================================================================================================================
// DSP-MON-HPD port 1 connect readiness：第二个口接上时补做设备启动那一步就绪准备
// =====================================================================================================================
// 开发板实测的两拍：
//   开机、Pixio 关着：preflight `hpd 0 miss, hdmi1_free 0x000a2029 miss`，其余项 ok
//   之后打开 Pixio：`hpd 1 ok, hdmi1_free 0x000a2029 miss`，其余项 ok；接上入口当时没补做收尾，跳过并报未接
//   清掉 hdmi1_en 之后（重启 GPU 设备的启动预检）：`hdmi1_free 0x000a2009 ok`，全部 ready
// 这里只测门判与清位两个纯函数：收尾的寄存器读写、读回与复检编排要内核 MMIO，主机单测不模拟（与 D45 同一口径）。
void
TestPort1ConnectReadiness (void)
{
  Section("DSP-MON-HPD port 1 connect readiness");

  // 开机时第二个口没接：HPD 低是另一个缺项，收尾不做、一笔不写（固件留下的 hdmi1_en 留到接上时再清）。
  Check(RkgDispCalcPort1StartCleanup(0x000A2029u, 0u, 1u) == 0u,
        "headless boot (board hpd 0 miss, hdmi1_free 0x000a2029 miss, one other miss): no cleanup, no write");

  // 之后接上：HPD 已经是高，唯一缺项是 hdmi1_free —— 接上入口要补做与设备启动同一个收尾。
  Check(RkgDispCalcPort1StartCleanup(0x000A2029u, 1u, 0u) == 1u,
        "display plugged after the headless boot (board hpd 1 ok, hdmi1_free 0x000a2029 miss, no other miss): "
        "select the port 1 cleanup on the connect path");

  // 清位：只清 hdmi1_en，第一个口字段与其它位原样保留。板上重启设备后读到 0x000a2009。
  Check(RkgDispCalcPort1StartClearHdmi1(0x000A2029u) == 0x000A2009u &&
        (RkgDispCalcPort1StartClearHdmi1(0x000A2029u) & ~RKG_DISP_VOP2_DSP_IF_HDMI1_EN) ==
          (0x000A2029u & ~RKG_DISP_VOP2_DSP_IF_HDMI1_EN),
        "board dsp_if_en 0x000a2029 -> 0x000a2009: hdmi1_en cleared, every other bit kept");

  // 接上时就绪准备失败：HPD 高但另一个前提项仍缺（例如时钟门没开），不写、不点亮、报未接。
  Check(RkgDispCalcPort1StartCleanup(0x000A2029u, 1u, 1u) == 0u,
        "display plugged but one more prerequisite is missing (other miss 1): the cleanup is not selected, "
        "the connect path writes nothing and reports disconnected");

  // 重启设备那条路：启动预检已经全部 ok（hdmi1_free 0x000a2009），不需要收尾，清位也不改任何位。
  Check(RkgDispCalcPort1StartCleanup(0x000A2009u, 1u, 0u) == 0u && RkgDispCalcPort1StartClearHdmi1(0x000A2009u) == 0x000A2009u,
        "after the cleanup (board dsp_if_en 0x000a2009, preflight ready): no second cleanup and the clear value is unchanged");
}

// =====================================================================================================================
// DSP-MON-HPD conn state：0xE03 的 ConnectedMask 与 ConnectedSeq
// =====================================================================================================================
// 模拟 InterlockedCompareExchange64：*State 等于 Cmp 时换成 New；总是回比较之前的值。
static uint64_t
D48Cas (uint64_t *State, uint64_t New, uint64_t Cmp)
{
  uint64_t Old = *State;

  if (Old == Cmp) {
    *State = New;
  }
  return Old;
}

// 照 RkgDispHpdQueryConn 的循环：Cur 是这个查询先前读到的状态（并发时可能已过时），回本次报出的序号，
// *Bumps 加上这个查询让序号加 1 的次数（比较交换成功的次数）。
static uint32_t
D48Query (uint64_t *State, uint64_t Cur, uint32_t Mask, uint32_t *Bumps)
{
  uint64_t Next = 0u;
  uint64_t Seen;

  while (RkgDispCalcConnStep(Cur, Mask, &Next) != 0u) {
    Seen = D48Cas(State, Next, Cur);
    if (Seen == Cur) {
      (*Bumps)++;
      Cur = Next;
      break;
    }
    Cur = Seen;
  }
  return RkgDispCalcConnSeqOf(Cur);
}

#define D48_STATE(Mask, Seq)  (((uint64_t)(Seq) << 32) | (uint64_t)(Mask))

void
TestConnState (void)
{
  // 板上 SOC_STATUS1 原值：bit16 是端口 0（Linkr 一直接着），bit24 是端口 1。拔掉 4 个、插回 6 个（含开机播种值）。
  static const uint32_t kBoard[10] = { 0x005f2240u, 0x009f2240u, 0x009f2270u, 0x00df2240u, 0x1d7f2240u,
                                       0x1d7f2250u, 0x1d7f2270u, 0x1dbf2240u, 0x1dff2240u, 0x1d3f2240u };
  static const uint32_t kWant[10] = { 0x1u, 0x1u, 0x1u, 0x1u, 0x3u, 0x3u, 0x3u, 0x3u, 0x3u, 0x3u };
  // 上板步骤：两口都接 → 再查一次 → HpdForceMask = 2 → = 3 → 删掉 → 系统关显示器后端口 1 掉 HPD → 唤醒。
  // 每步是（SOC_STATUS1 原值、HpdForceMask、期望掩码、期望序号）；端口 1 的连接态取线程跟随的 bit24。
  static const uint32_t kWalk[7][4] = {
    { 0x1d7f2240u, 0u, 0x3u, 1u },
    { 0x1d7f2240u, 0u, 0x3u, 1u },
    { 0x1d7f2240u, 2u, 0x1u, 2u },
    { 0x1d7f2240u, 3u, 0x0u, 3u },
    { 0x1d7f2240u, 0u, 0x3u, 4u },
    { 0x005f2240u, 0u, 0x1u, 5u },
    { 0x1d7f2240u, 0u, 0x3u, 6u },
  };
  const uint32_t Board = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);   // 板上 PortMask 0x3
  uint64_t State;
  uint64_t Next;
  uint32_t Bumps;
  uint32_t SeqA;
  uint32_t SeqB;
  uint32_t SeqC;
  uint32_t Bad;
  uint32_t i;

  Section("DSP-MON-HPD conn state");
  Bad = 0u;
  for (i = 0u; i < 10u; i++) {
    uint32_t P0 = (kBoard[i] >> RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) & 1u;
    uint32_t P1 = (kBoard[i] >> RkgDispPortHpdLevelBit[RKG_DISP_PORT1]) & 1u;

    if (RkgDispCalcConnMask(Board, P0, P1, 0u, 0u) != kWant[i]) {
      Bad++;
    }
  }
  Check(Bad == 0u, "board soc_status1 0x%08x..0x%08x: unplugged -> mask 0x1, plugged -> 0x3 (mismatches %u)", kBoard[0],
        kBoard[9], Bad);

  Check(RkgDispCalcConnMask(Board, 1u, 1u, 0u, 0u) == 0x3u && RkgDispCalcConnMask(Board, 1u, 0u, 0u, 0u) == 0x1u &&
        RkgDispCalcConnMask(Board, 0u, 1u, 0u, 0u) == 0x2u && RkgDispCalcConnMask(Board, 0u, 0u, 0u, 0u) == 0x0u,
        "both ports -> 0x3, port 0 only -> 0x1, port 1 only -> 0x2, none -> 0x0");
  Check(RkgDispCalcConnMask(0x1u, 1u, 1u, 0u, 0u) == 0x1u && RkgDispCalcConnMask(0x0u, 1u, 1u, 0u, 0u) == 0x0u,
        "ports outside PortMask report not connected (Hdmi1Port 0 -> bit1 clear; Vop2Irq only -> 0)");

  // HpdForceMask 与真实断开叠加：强制位落在已断开的口上不改结果，落在另一个口上两者都清。
  Check(RkgDispCalcConnMask(Board, 1u, 1u, 0u, 0x2u) == 0x1u && RkgDispCalcConnMask(Board, 1u, 1u, 0u, 0x3u) == 0x0u &&
        RkgDispCalcConnMask(Board, 1u, 1u, 0u, 0x1u) == 0x2u,
        "force mask on two connected ports: 2 -> 0x1, 3 -> 0x0, 1 -> 0x2");
  Check(RkgDispCalcConnMask(Board, 1u, 0u, 0u, 0x2u) == 0x1u && RkgDispCalcConnMask(Board, 1u, 0u, 0u, 0x1u) == 0x0u &&
        RkgDispCalcConnMask(Board, 0u, 1u, 0u, 0x1u) == 0x2u && RkgDispCalcConnMask(Board, 0u, 0u, 0u, 0x3u) == 0x0u,
        "force bit on top of a real disconnect: same port -> unchanged, other port -> both clear");
  Check(RkgDispCalcConnMask(Board, 1u, 1u, 0u, 0xFFFFFFFCu) == 0x3u,
        "force bits above port 1 (0xfffffffc) change nothing");

  // 目标 2（Type-C 的 DP 输出）也算：只接 DP 时掩码是 0x4，不是 0，虚拟显示器因此不报告。PortMask 里没有目标 2
  // 时照旧报未连接；HpdForceMask 3 只盖两个 HDMI 口，7 连 DP 一起盖。
  {
    const uint32_t All = Board | RKG_DISP_TGT_BIT_DP;   // 报了目标 2 的板子：PortMask 0x7

    Check(RkgDispCalcConnMask(All, 0u, 0u, 1u, 0u) == 0x4u && RkgDispCalcConnMask(All, 1u, 1u, 1u, 0u) == 0x7u &&
          RkgDispCalcConnMask(All, 0u, 1u, 1u, 0u) == 0x6u && RkgDispCalcConnMask(All, 0u, 0u, 0u, 0u) == 0x0u,
          "dp only -> 0x4 (not 0: the virtual monitor stays away), all three -> 0x7, port 1 and dp -> 0x6, none -> 0");
    Check(RkgDispCalcConnMask(Board, 0u, 0u, 1u, 0u) == 0x0u,
          "dp connected but target 2 outside PortMask (0x3) -> not connected");
    Check(RkgDispCalcConnMask(All, 1u, 1u, 1u, 0x3u) == 0x4u && RkgDispCalcConnMask(All, 1u, 1u, 1u, 0x7u) == 0x0u &&
          RkgDispCalcConnMask(All, 0u, 0u, 1u, 0xFFFFFFF8u) == 0x4u,
          "force mask 3 leaves dp -> 0x4, force mask 7 -> 0x0, force bits above target 2 (0xfffffff8) change nothing");
  }

  // 掩码不变时序号不变；变了加 1；到 0xFFFFFFFF 后回到 0；Next 为空时不动。
  Next = 0xEEEEEEEEEEEEEEEEull;
  Check(RkgDispCalcConnStep(D48_STATE(0x3u, 7u), 0x3u, &Next) == 0u && Next == D48_STATE(0x3u, 7u),
        "same mask: no compare-exchange, state stays (mask 0x3, seq 7)");
  Check(RkgDispCalcConnStep(D48_STATE(0x3u, 7u), 0x1u, &Next) == 1u && Next == D48_STATE(0x1u, 8u) &&
        RkgDispCalcConnSeqOf(Next) == 8u,
        "mask 0x3 -> 0x1: next state mask 0x1, seq 8");
  Check(RkgDispCalcConnStep(D48_STATE(0x3u, 0xFFFFFFFFu), 0x1u, &Next) == 1u && Next == D48_STATE(0x1u, 0u),
        "seq 0xffffffff wraps to 0 on the next change");
  Check(RkgDispCalcConnStep(D48_STATE(0x3u, 7u), 0x1u, NULL) == 0u, "NULL next: returns 0");
  Check(RkgDispCalcConnStep(0u, 0x0u, &Next) == 0u && Next == 0u,
        "fresh context (state 0) and nothing connected: seq stays 0");

  // 并发：两个查询都先读到旧状态，再各自比较交换。第二个的比较交换失败，按读回的状态重算，掩码相同不再加 1。
  State = D48_STATE(0x3u, 5u);
  Bumps = 0u;
  SeqA = D48Query(&State, D48_STATE(0x3u, 5u), 0x1u, &Bumps);
  SeqB = D48Query(&State, D48_STATE(0x3u, 5u), 0x1u, &Bumps);
  Check(Bumps == 1u && SeqA == 6u && SeqB == 6u && State == D48_STATE(0x1u, 6u),
        "two concurrent queries see the same change: one bump (bumps %u, seq %u / %u)", Bumps, SeqA, SeqB);
  Bumps = 0u;
  SeqA = D48Query(&State, D48_STATE(0x1u, 6u), 0x3u, &Bumps);
  SeqB = D48Query(&State, D48_STATE(0x1u, 6u), 0x3u, &Bumps);
  SeqC = D48Query(&State, D48_STATE(0x1u, 6u), 0x3u, &Bumps);
  Check(Bumps == 1u && SeqA == 7u && SeqB == 7u && SeqC == 7u && State == D48_STATE(0x3u, 7u),
        "three concurrent queries: still one bump (bumps %u, seq %u)", Bumps, SeqC);
  Bumps = 0u;
  SeqA = D48Query(&State, State, 0x3u, &Bumps);
  Check(Bumps == 0u && SeqA == 7u, "a later query with the same mask: no bump");

  // 按上板步骤走一遍：新上下文的状态为 0，第一次查到两口都接时序号是 1。
  State = 0u;
  Bad = 0u;
  for (i = 0u; i < 7u; i++) {
    uint32_t P0 = (kWalk[i][0] >> RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) & 1u;
    uint32_t P1 = (kWalk[i][0] >> RkgDispPortHpdLevelBit[RKG_DISP_PORT1]) & 1u;
    uint32_t Mask = RkgDispCalcConnMask(Board, P0, P1, 0u, kWalk[i][1]);
    uint32_t Seq;

    Bumps = 0u;
    Seq = D48Query(&State, State, Mask, &Bumps);
    if (Mask != kWalk[i][2] || Seq != kWalk[i][3]) {
      Bad++;
    }
  }
  Check(Bad == 0u && State == D48_STATE(0x3u, 6u),
        "board steps: both 0x3/1, again 0x3/1, force 2 0x1/2, force 3 0x0/3, cleared 0x3/4, port 1 hpd low 0x1/5, "
        "wake 0x3/6 (mismatches %u)", Bad);

  // 强制端口 1 期间它真的断开：报出的掩码不变，序号也不变。
  Bumps = 0u;
  State = D48_STATE(0x1u, 2u);
  SeqA = D48Query(&State, State, RkgDispCalcConnMask(Board, 1u, 0u, 0u, 0x2u), &Bumps);
  Check(Bumps == 0u && SeqA == 2u, "port 1 drops while HpdForceMask 2 hides it: mask 0x1 and seq 2 unchanged");
}

// INS-ACPI-DISP resource windows：GPU0 _CRS 的 6 块或 7 块内存 → 六块显示窗口。
// 输入按资源表的描述符顺序原样给（Type 用 CM_RESOURCE_TYPE：2 = 中断、3 = 内存）：
//   * 1 块表：acpi/gpu0-ssdt.asl 的 _CRS——1 块内存 0xFB000000/0x200000 + 4 个中断 124/125/126/188
//     [参考: acpi/gpu0-ssdt.asl]；
//   * 6 块表：_CRS 列出 GPU、VOP2、HDMI0、HDMI1、PHY0、PHY1 + 4 个中断，Gamma 按固定地址；
//   * 7 块表：PHY1 之后还有 Gamma 0xFDD95000/0x1000。
// 个数不足与类型不符各喂一份，核对报出的资源序号/类型/长度。
static void
D49Fill (RKG_DISP_RES *R, uint32_t I, uint32_t Type, uint64_t Pa, uint32_t Len)
{
  R[I].Type = Type;
  R[I].Pa = Pa;
  R[I].Len = Len;
}

void
TestWinResources (void)
{
  RKG_DISP_RES    R[12];
  RKG_DISP_WIN_RES Win;
  uint32_t        I;

  Section("INS-ACPI-DISP resource windows");

  // 旧表：只有 GPU 寄存器窗口，显示侧照旧自映射（UseResource = 0）。
  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  D49Fill(R, 1, 2u, 0, 0);
  D49Fill(R, 2, 2u, 0, 0);
  D49Fill(R, 3, 2u, 0, 0);
  D49Fill(R, 4, 2u, 0, 0);
  Check(RkgDispCalcWinFromRes(5u, R, &Win) == 0u && Win.UseResource == 0u && Win.MemCount == 0u && Win.BadIndex == 0u,
        "older table (1 memory + 4 interrupts): self-mapped, no bad resource");

  // 6 块表：6 块内存 + 4 个中断，五块显示控制器窗口取自资源，Gamma 按固定地址。
  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  D49Fill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  D49Fill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  D49Fill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  D49Fill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  D49Fill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  for (I = 6u; I < 10u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(10u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 5u &&
        Win.GammaFromRes == 0u && Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0u && Win.BadIndex == 0u,
        "6 memory + 4 interrupts: five windows from the resource list, gamma at the fixed address");
  Check(Win.Pa[RKG_DISP_RES_WIN_VOP2] == 0xFDD90000ull && Win.Len[RKG_DISP_RES_WIN_VOP2] == 0x4200u &&
        Win.Pa[RKG_DISP_RES_WIN_HDMI0] == 0xFDE80000ull && Win.Len[RKG_DISP_RES_WIN_HDMI0] == 0x20000u &&
        Win.Pa[RKG_DISP_RES_WIN_HDMI1] == 0xFDEA0000ull && Win.Len[RKG_DISP_RES_WIN_HDMI1] == 0x20000u &&
        Win.Pa[RKG_DISP_RES_WIN_PHY0] == 0xFED60000ull && Win.Len[RKG_DISP_RES_WIN_PHY0] == 0x10000u &&
        Win.Pa[RKG_DISP_RES_WIN_PHY1] == 0xFED70000ull && Win.Len[RKG_DISP_RES_WIN_PHY1] == 0x10000u,
        "window addresses and lengths match the plan row and EDK2");

  // 个数不足：新表少了 PHY1（5 块内存 + 4 个中断），报到第一个中断（第 6 个描述符）。
  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  for (I = 1u; I < 5u; I++) {
    D49Fill(R, I, RKG_DISP_RES_MEMORY, 0xFDD90000ull + (uint64_t)(I - 1u) * 0x100000ull, 0x00020000u);
  }
  for (I = 5u; I < 9u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(9u, R, &Win) == 0u && Win.UseResource == 0u && Win.MemCount == 4u &&
        Win.BadIndex == 6u && Win.BadType == 2u && Win.BadLen == 0u,
        "5 memory resources: reports resource 6 type 2 length 0, self-mapped");

  // 内存块多于 7：8 块内存 + 4 个中断。前 7 块按 7 块表的规则判定（六块显示窗口取自资源），第 8 块起不再
  // 判为不合格——第 8 块起的识别在 hosttest_core 的 INS-ACPI-MVID 组（video_calc.h 的 RkgVidCalcWinFromRes）。
  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  D49Fill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  D49Fill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  D49Fill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  D49Fill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  D49Fill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  D49Fill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  D49Fill(R, 7, RKG_DISP_RES_MEMORY, 0xFED80000ull, 0x00010000u);
  for (I = 8u; I < 12u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(12u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 7u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u &&
        Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0xFDD95000ull && Win.Len[RKG_DISP_RES_WIN_GAMMA] == 0x1000u,
        "8 memory resources: six windows from the first 7 memories, the 8th is not a bad resource");

  // 类型不符：第 3 个资源是端口（类型 1），内存仍是 6 块。非内存描述符没有内存长度，日志记 0。
  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  D49Fill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  D49Fill(R, 2, 1u, 0xFDE80000ull, 0u);
  D49Fill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  D49Fill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  D49Fill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  D49Fill(R, 6, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  for (I = 7u; I < 11u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(11u, R, &Win) == 0u && Win.UseResource == 0u && Win.MemCount == 5u &&
        Win.BadIndex == 3u && Win.BadType == 1u && Win.BadLen == 0u,
        "resource 3 is a port: reports index/type/length, self-mapped");

  // 长度不够：六块内存都在，但 VOP2 只给了 0x1000。
  D49Fill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00001000u);
  D49Fill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  D49Fill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  D49Fill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  D49Fill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  D49Fill(R, 6, 2u, 0, 0);
  Check(RkgDispCalcWinFromRes(11u, R, &Win) == 0u && Win.BadIndex == 2u && Win.BadType == 3u &&
        Win.BadLen == 0x1000u, "VOP2 window shorter than 0x4200: reports resource 2 length 0x1000, self-mapped");

  // 空表不越界。
  Check(RkgDispCalcWinFromRes(0u, R, &Win) == 0u && Win.BadIndex == 1u && Win.UseResource == 0u,
        "empty resource list: resource 1 reported, no read past the array");
  Check(RkgDispCalcWinFromRes(10u, NULL, &Win) == 0u && Win.BadIndex == 1u,
        "NULL resource array: returns self-mapped with resource 1");
}

// D109 video IRQ resources：GPU0 的 _CRS 在 vop 之后又给了两路视频中断（GSIV 127 = vdec0、128 = vdec0 的 IOMMU），
// 显示判定只数内存块，6 路中断不得改变结果。输入按资源表的描述符顺序原样给（类型 2 = 中断、3 = 内存）：8 块内存
// 0xFB000000/0x00200000、VOP2 0xFDD90000/0x4200、HDMI0 0xFDE80000/0x20000、HDMI1 0xFDEA0000/0x20000、
// PHY0 0xFED60000/0x10000、PHY1 0xFED70000/0x10000、Gamma 0xFDD95000/0x1000、vdec0 0xFDC38000/0x800，
// 随后 6 个中断，取值取自 acpi/gpu0-ssdt.asl 的 _CRS。同时与只有 4 个中断的同一份内存逐个窗口比较。
// AV1 的两块窗口（0xFDC70000/0x800、0xFDCA0000/0x600）与两路中断（GSIV 140/141）并入后是 10 块内存 + 8 路中断，
// 前七块的显示判定与 8+6 的表逐项相同。编码核 0/1 的四块窗口（0xFDBD0000/0x6000、0xFDBDF000/0x80、0xFDBE0000/0x6000、
// 0xFDBEF000/0x80）与六路中断并入后是 14 块内存 + 14 路中断，前七块的显示判定与 10+8 的表逐项相同。
// vdec1 的窗口（0xFDC48000/0x800）与两路中断（GSIV 129/130）并入后是 15 块内存 + 16 路中断，前七块的显示判定与
// 14+14 的表逐项相同。VDPU121 与 rkjpegd 的两块窗口（0xFDB50000/0x1000、0xFDB90000/0x500）与四路中断
// （GSIV 151/150/161/162）并入后是 17 块内存 + 20 路中断，前七块的显示判定同样不变。
void
TestWinResourcesVideoIrqs (void)
{
  RKG_DISP_RES     R[32];
  RKG_DISP_WIN_RES Win;
  RKG_DISP_WIN_RES Four;
  RKG_DISP_WIN_RES Ten;
  uint32_t         I;
  uint32_t         Bad = 0u;

  Section("INS-ACPI-DISP video irq resources");

  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  D49Fill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  D49Fill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  D49Fill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  D49Fill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  D49Fill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  D49Fill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  D49Fill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  for (I = 8u; I < 14u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(14u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 7u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
        "8 memory + 6 interrupts: six windows from the first 7 memories, no bad resource");
  Check(Win.Pa[RKG_DISP_RES_WIN_VOP2] == 0xFDD90000ull && Win.Len[RKG_DISP_RES_WIN_VOP2] == 0x4200u &&
        Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0xFDD95000ull && Win.Len[RKG_DISP_RES_WIN_GAMMA] == 0x1000u,
        "8 memory + 6 interrupts: vop2 0xfdd90000/4200 and gamma 0xfdd95000/1000 from the resource list");

  // 同一份 8 块内存只给 4 个中断（vop 之前的表）：逐项相同——中断描述符不占内存块号。
  Check(RkgDispCalcWinFromRes(12u, R, &Four) == 1u && Four.UseResource == Win.UseResource &&
        Four.GammaFromRes == Win.GammaFromRes && Four.MemCount == Win.MemCount && Four.BadIndex == 0u,
        "8 memory + 4 interrupts: the same decision (use resource %u, gamma from resource %u, %u windows)",
        Four.UseResource, Four.GammaFromRes, Four.MemCount);
  for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
    if (Four.Pa[I] != Win.Pa[I] || Four.Len[I] != Win.Len[I]) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the two extra video interrupts leave all %u window addresses and lengths unchanged "
        "(mismatches %u)", (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);

  // AV1 并入后的表：10 块内存 + 8 路中断（acpi/gpu0-ssdt.asl 原样，第 9 块 AV1 解码器 0xFDC70000/0x800、第 10 块
  // AV1 的 VSI IOMMU 0xFDCA0000/0x600，随后 GSIV 140/141）。前 7 块照旧归显示判定，逐项与 8+6 的表相同。
  D49Fill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  D49Fill(R, 9, RKG_DISP_RES_MEMORY, 0xFDCA0000ull, 0x00000600u);
  for (I = 10u; I < 18u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(18u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 9u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
        "10 memory + 8 interrupts: six windows from the first 7 memories, no bad resource");
  Check(Win.Pa[RKG_DISP_RES_WIN_VOP2] == 0xFDD90000ull && Win.Len[RKG_DISP_RES_WIN_VOP2] == 0x4200u &&
        Win.Pa[RKG_DISP_RES_WIN_HDMI0] == 0xFDE80000ull && Win.Len[RKG_DISP_RES_WIN_HDMI0] == 0x20000u &&
        Win.Pa[RKG_DISP_RES_WIN_HDMI1] == 0xFDEA0000ull && Win.Len[RKG_DISP_RES_WIN_HDMI1] == 0x20000u &&
        Win.Pa[RKG_DISP_RES_WIN_PHY0] == 0xFED60000ull && Win.Len[RKG_DISP_RES_WIN_PHY0] == 0x10000u &&
        Win.Pa[RKG_DISP_RES_WIN_PHY1] == 0xFED70000ull && Win.Len[RKG_DISP_RES_WIN_PHY1] == 0x10000u &&
        Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0xFDD95000ull && Win.Len[RKG_DISP_RES_WIN_GAMMA] == 0x1000u,
        "10 memory + 8 interrupts: all six window addresses and lengths match the board table");
  Ten = Win;

  // 编码核 0/1 并入后的表：14 块内存 + 14 路中断（acpi/gpu0-ssdt.asl 原样，第 11 块 venc0 0xFDBD0000/0x6000、
  // 第 12 块 venc0 的 IOMMU 组 0xFDBDF000/0x80、第 13 块 venc1 0xFDBE0000/0x6000、第 14 块 venc1 的 IOMMU 组
  // 0xFDBEF000/0x80，随后 GSIV 133/131/132/136/134/135）。前 7 块照旧归显示判定，逐项与 10+8 的表相同。
  D49Fill(R, 10, RKG_DISP_RES_MEMORY, 0xFDBD0000ull, 0x00006000u);
  D49Fill(R, 11, RKG_DISP_RES_MEMORY, 0xFDBDF000ull, 0x00000080u);
  D49Fill(R, 12, RKG_DISP_RES_MEMORY, 0xFDBE0000ull, 0x00006000u);
  D49Fill(R, 13, RKG_DISP_RES_MEMORY, 0xFDBEF000ull, 0x00000080u);
  for (I = 14u; I < 28u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(28u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 13u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
        "14 memory + 14 interrupts: six windows from the first 7 memories, no bad resource");
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
    if (Win.Pa[I] != Ten.Pa[I] || Win.Len[I] != Ten.Len[I] ||
        Win.UseResource != Ten.UseResource || Win.GammaFromRes != Ten.GammaFromRes) {
      Bad++;
    }
  }
  Check(Bad == 0u, "14 memory + 14 interrupts: all %u window addresses and lengths unchanged from 10+8 "
        "(mismatches %u)", (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);

  // vdec1 并入后的表：15 块内存 + 16 路中断（acpi/gpu0-ssdt.asl 原样，第 15 块 vdec1 0xFDC48000/0x800，随后
  // GSIV 129/130）。前 7 块照旧归显示判定，逐项与 14+14 的表相同。
  D49Fill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  for (I = 15u; I < 31u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(31u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 14u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
        "15 memory + 16 interrupts: six windows from the first 7 memories, no bad resource");
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
    if (Win.Pa[I] != Ten.Pa[I] || Win.Len[I] != Ten.Len[I] ||
        Win.UseResource != Ten.UseResource || Win.GammaFromRes != Ten.GammaFromRes) {
      Bad++;
    }
  }
  Check(Bad == 0u, "15 memory + 16 interrupts: all %u window addresses and lengths unchanged from 14+14 "
        "(mismatches %u)", (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);

  // VDPU121 与 rkjpegd 并入后的表：17 块内存 + 20 路中断（acpi/gpu0-ssdt.asl 原样，第 16 块 VDPU121
  // 0xFDB50000/0x1000、第 17 块 rkjpegd 0xFDB90000/0x500，随后 GSIV 151/150/161/162）。前七块照旧归显示判定，
  // 逐项与 14+14 的表相同。描述符 37 个，用单独的数组（上面的数组只有 32 项）。
  {
    RKG_DISP_RES Big[40];

    for (I = 0u; I < 15u; I++) {
      Big[I] = R[I];
    }
    D49Fill(Big, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
    D49Fill(Big, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
    for (I = 17u; I < 37u; I++) {
      D49Fill(Big, I, 2u, 0, 0);
    }
    Check(RkgDispCalcWinFromRes(37u, Big, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 16u &&
          Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
          "17 memory + 20 interrupts: six windows from the first 7 memories, no bad resource");
    Bad = 0u;
    for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
      if (Win.Pa[I] != Ten.Pa[I] || Win.Len[I] != Ten.Len[I] ||
          Win.UseResource != Ten.UseResource || Win.GammaFromRes != Ten.GammaFromRes) {
        Bad++;
      }
    }
    Check(Bad == 0u, "17 memory + 20 interrupts: all %u window addresses and lengths unchanged from 14+14 "
          "(mismatches %u)", (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);
  }

  // VEPU121 并入后的表：18 块内存 + 28 路中断（acpi/gpu0-ssdt.asl 原样，第 18 块 VEPU121 0xFDBA0000/0x10000，
  // 随后 GSIV 154/153/156/155/158/157/160/159）。前七块照旧归显示判定，逐项与 14+14 的表相同。描述符 46 个，
  // 用单独的数组（上面的数组只有 32 项）。
  {
    RKG_DISP_RES Big[48];

    for (I = 0u; I < 15u; I++) {
      Big[I] = R[I];
    }
    D49Fill(Big, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
    D49Fill(Big, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
    D49Fill(Big, 17, RKG_DISP_RES_MEMORY, 0xFDBA0000ull, 0x00010000u);
    for (I = 18u; I < 46u; I++) {
      D49Fill(Big, I, 2u, 0, 0);
    }
    Check(RkgDispCalcWinFromRes(46u, Big, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 17u &&
          Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
          "18 memory + 28 interrupts: six windows from the first 7 memories, no bad resource");
    Bad = 0u;
    for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
      if (Win.Pa[I] != Ten.Pa[I] || Win.Len[I] != Ten.Len[I] ||
          Win.UseResource != Ten.UseResource || Win.GammaFromRes != Ten.GammaFromRes) {
        Bad++;
      }
    }
    Check(Bad == 0u, "18 memory + 28 interrupts: all %u window addresses and lengths unchanged from 14+14 "
          "(mismatches %u)", (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);
  }

  // RGA3 并入后的表：21 块内存 + 30 路中断（acpi/gpu0-ssdt.asl 原样，第 19 块 DP0、第 20、21 块 RGA3 核 0
  // 0xFDB60000/0x1000 与核 1 0xFDB70000/0x1000，随后 GSIV 146/147）。前七块照旧归显示判定，逐项与 14+14 的表
  // 相同。描述符 51 个，用单独的数组（上面的数组只有 32 项）。
  {
    RKG_DISP_RES Big[56];

    for (I = 0u; I < 15u; I++) {
      Big[I] = R[I];
    }
    D49Fill(Big, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
    D49Fill(Big, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
    D49Fill(Big, 17, RKG_DISP_RES_MEMORY, 0xFDBA0000ull, 0x00010000u);
    D49Fill(Big, 18, RKG_DISP_RES_MEMORY, 0xFDE50000ull, 0x00004000u);
    D49Fill(Big, 19, RKG_DISP_RES_MEMORY, 0xFDB60000ull, 0x00001000u);
    D49Fill(Big, 20, RKG_DISP_RES_MEMORY, 0xFDB70000ull, 0x00001000u);
    for (I = 21u; I < 51u; I++) {
      D49Fill(Big, I, 2u, 0, 0);
    }
    Check(RkgDispCalcWinFromRes(51u, Big, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 20u &&
          Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
          "21 memory + 30 interrupts: six windows from the first 7 memories, no bad resource");
    Bad = 0u;
    for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
      if (Win.Pa[I] != Ten.Pa[I] || Win.Len[I] != Ten.Len[I] ||
          Win.UseResource != Ten.UseResource || Win.GammaFromRes != Ten.GammaFromRes) {
        Bad++;
      }
    }
    Check(Bad == 0u, "21 memory + 30 interrupts: all %u window addresses and lengths unchanged from 14+14 "
          "(mismatches %u)", (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);
  }

  // IEP2 并入后的表：23 块内存 + 31 路中断（acpi/gpu0-ssdt.asl 原样，第 19 块 DP0、第 20 块 vop_mmu、第 21、22 块
  // RGA3 核 0 0xFDB60000/0x1000 与核 1 0xFDB70000/0x1000、第 23 块 IEP2 0xFDBB0000/0x1000，随后 GSIV 146/147/149）。
  // 前七块照旧归显示判定，逐项与 14+14 的表相同。描述符 54 个，用单独的数组（上面的数组只有 32 项）。
  {
    RKG_DISP_RES Big[56];

    for (I = 0u; I < 15u; I++) {
      Big[I] = R[I];
    }
    D49Fill(Big, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
    D49Fill(Big, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
    D49Fill(Big, 17, RKG_DISP_RES_MEMORY, 0xFDBA0000ull, 0x00010000u);
    D49Fill(Big, 18, RKG_DISP_RES_MEMORY, 0xFDE50000ull, 0x00004000u);
    D49Fill(Big, 19, RKG_DISP_RES_MEMORY, 0xFDD97E00ull, 0x00000200u);
    D49Fill(Big, 20, RKG_DISP_RES_MEMORY, 0xFDB60000ull, 0x00001000u);
    D49Fill(Big, 21, RKG_DISP_RES_MEMORY, 0xFDB70000ull, 0x00001000u);
    D49Fill(Big, 22, RKG_DISP_RES_MEMORY, 0xFDBB0000ull, 0x00001000u);
    for (I = 23u; I < 54u; I++) {
      D49Fill(Big, I, 2u, 0, 0);
    }
    Check(RkgDispCalcWinFromRes(54u, Big, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 22u &&
          Win.GammaFromRes == 1u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
          "23 memory + 31 interrupts: six windows from the first 7 memories, no bad resource");
    Bad = 0u;
    for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
      if (Win.Pa[I] != Ten.Pa[I] || Win.Len[I] != Ten.Len[I] ||
          Win.UseResource != Ten.UseResource || Win.GammaFromRes != Ten.GammaFromRes) {
        Bad++;
      }
    }
    Check(Bad == 0u, "23 memory + 31 interrupts: all %u window addresses and lengths unchanged from 14+14 "
          "(mismatches %u)", (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);
  }
}

// DPA-OUT-CTRL-RES dp0 window：GPU0 _CRS 里的 DP0 寄存器窗口（0xFDE50000/0x4000）按基址识别。
// 输入按资源表的描述符顺序原样给（类型 2 = 中断、3 = 内存）：开发板现有的 17 块内存 + 20 路中断取自
// acpi/gpu0-ssdt.asl 的 _CRS（与 D109 的 17+20 表相同），DP0 的窗口排在第 17 块内存之后、第一个中断之前。
// 四种输入：现有的 17 块；加一块 0xFDE50000/0x4000；长度 0x1000；基址 0xFDE60000（DP1 的基址）。
// 每种都核对六块显示窗口不因 DP0 的窗口改变。
void
TestDpWindowResource (void)
{
  RKG_DISP_RES     R[40];
  RKG_DISP_WIN_RES Win;
  RKG_DISP_DP_WIN  Dp;
  uint64_t         WinPa[RKG_DISP_RES_WIN_TOTAL];
  uint32_t         WinLen[RKG_DISP_RES_WIN_TOTAL];
  uint32_t         I;
  uint32_t         Bad = 0u;

  Section("DPA-OUT-CTRL-RES dp0 window");

  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  D49Fill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  D49Fill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  D49Fill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  D49Fill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  D49Fill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  D49Fill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  D49Fill(R, 7, RKG_DISP_RES_MEMORY, 0xFDC38000ull, 0x00000800u);
  D49Fill(R, 8, RKG_DISP_RES_MEMORY, 0xFDC70000ull, 0x00000800u);
  D49Fill(R, 9, RKG_DISP_RES_MEMORY, 0xFDCA0000ull, 0x00000600u);
  D49Fill(R, 10, RKG_DISP_RES_MEMORY, 0xFDBD0000ull, 0x00006000u);
  D49Fill(R, 11, RKG_DISP_RES_MEMORY, 0xFDBDF000ull, 0x00000080u);
  D49Fill(R, 12, RKG_DISP_RES_MEMORY, 0xFDBE0000ull, 0x00006000u);
  D49Fill(R, 13, RKG_DISP_RES_MEMORY, 0xFDBEF000ull, 0x00000080u);
  D49Fill(R, 14, RKG_DISP_RES_MEMORY, 0xFDC48000ull, 0x00000800u);
  D49Fill(R, 15, RKG_DISP_RES_MEMORY, 0xFDB50000ull, 0x00001000u);
  D49Fill(R, 16, RKG_DISP_RES_MEMORY, 0xFDB90000ull, 0x00000500u);
  for (I = 17u; I < 37u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }

  // 开发板现有的表：没有 DP0 窗口，六块显示窗口照旧取自前 7 块内存。
  Check(RkgDispCalcDpWinFromRes(37u, R, &Dp) == 0u && Dp.Have == 0u && Dp.Index == RKG_DISP_DP_WIN_NONE &&
        Dp.ShortIndex == RKG_DISP_DP_WIN_NONE && Dp.Pa == 0u && Dp.Len == 0u,
        "board 17 memory + 20 interrupts: no dp0 window, no short block");
  Check(RkgDispCalcWinFromRes(37u, R, &Win) == 1u && Win.UseResource == 1u && Win.GammaFromRes == 1u &&
        Win.BadIndex == 0u,
        "board 17 memory + 20 interrupts: the six display windows still come from the resource list");
  Check(Win.Pa[RKG_DISP_RES_WIN_VOP2] == 0xFDD90000ull && Win.Len[RKG_DISP_RES_WIN_VOP2] == 0x00004200u &&
        Win.Pa[RKG_DISP_RES_WIN_HDMI0] == 0xFDE80000ull && Win.Pa[RKG_DISP_RES_WIN_HDMI1] == 0xFDEA0000ull &&
        Win.Pa[RKG_DISP_RES_WIN_PHY0] == 0xFED60000ull && Win.Pa[RKG_DISP_RES_WIN_PHY1] == 0xFED70000ull &&
        Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0xFDD95000ull,
        "board 17 memory + 20 interrupts: display windows 0..5 keep the board addresses");
  for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
    WinPa[I] = Win.Pa[I];
    WinLen[I] = Win.Len[I];
  }

  // 加一块 DP0 的窗口（第 17 块内存之后、第一个中断之前）：认出，下标 17。
  D49Fill(R, 17, RKG_DISP_RES_MEMORY, 0xFDE50000ull, 0x00004000u);
  for (I = 18u; I < 38u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcDpWinFromRes(38u, R, &Dp) == 1u && Dp.Have == 1u && Dp.Index == 17u &&
        Dp.Pa == 0xFDE50000ull && Dp.Len == 0x00004000u && Dp.ShortIndex == RKG_DISP_DP_WIN_NONE,
        "17 memory + dp0 0xfde50000/4000 + 20 interrupts: found at index 17");
  Check(RkgDispCalcWinFromRes(38u, R, &Win) == 1u && Win.UseResource == 1u && Win.GammaFromRes == 1u &&
        Win.BadIndex == 0u,
        "with the dp0 window: the six display windows still come from the resource list");
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_RES_WIN_TOTAL; I++) {
    if (Win.Pa[I] != WinPa[I] || Win.Len[I] != WinLen[I]) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the dp0 window leaves all %u display window addresses and lengths unchanged (mismatches %u)",
        (uint32_t)RKG_DISP_RES_WIN_TOTAL, Bad);

  // 同一基址只有 0x1000 字节：不接受，报出那一块的序号与长度（DP 控制器另要求不短于 0x0D10）。
  D49Fill(R, 17, RKG_DISP_RES_MEMORY, 0xFDE50000ull, 0x00001000u);
  Check(RkgDispCalcDpWinFromRes(38u, R, &Dp) == 0u && Dp.Have == 0u && Dp.Index == RKG_DISP_DP_WIN_NONE &&
        Dp.ShortIndex == 17u && Dp.ShortLen == 0x00001000u,
        "dp0 window of 0x1000 bytes is shorter than 0x4000: not accepted, block 17 reported");

  // DP1 的基址 0xFDE60000：不是 DP0 的窗口，不认（本板的 DP1 悬空）。
  D49Fill(R, 17, RKG_DISP_RES_MEMORY, 0xFDE60000ull, 0x00004000u);
  Check(RkgDispCalcDpWinFromRes(38u, R, &Dp) == 0u && Dp.Have == 0u && Dp.ShortIndex == RKG_DISP_DP_WIN_NONE,
        "dp1 at 0xfde60000/4000 is not the dp0 window: not recognized");

  // 空表：不越界读。
  Check(RkgDispCalcDpWinFromRes(0u, NULL, &Dp) == 0u && Dp.Have == 0u && Dp.ShortIndex == RKG_DISP_DP_WIN_NONE,
        "empty resource list: no dp0 window");
}

// D50 Gamma window resource：资源判定。第 7 块内存是 VOP2 Gamma 查找表，长度必须不小于 0x1000；
// 6 块表没有这一块，Gamma 按固定地址 0xFDD95000/0x1000 自映射；旧表 1 块时显示窗口全部自映射。
// 板上实值取 acpi/gpu0-ssdt.asl 的 _CRS 段（开发板实测）。
void
TestGammaWindowResource (void)
{
  RKG_DISP_RES     R[12];
  RKG_DISP_WIN_RES Win;
  uint32_t         I;

  Section("INS-ACPI-DISP gamma window resource");

  // 板上真实的 6 块内存 + 4 个中断（6 块表）：五块显示窗口取自资源，Gamma 按固定地址。
  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  D49Fill(R, 1, RKG_DISP_RES_MEMORY, 0xFDD90000ull, 0x00004200u);
  D49Fill(R, 2, RKG_DISP_RES_MEMORY, 0xFDE80000ull, 0x00020000u);
  D49Fill(R, 3, RKG_DISP_RES_MEMORY, 0xFDEA0000ull, 0x00020000u);
  D49Fill(R, 4, RKG_DISP_RES_MEMORY, 0xFED60000ull, 0x00010000u);
  D49Fill(R, 5, RKG_DISP_RES_MEMORY, 0xFED70000ull, 0x00010000u);
  for (I = 6u; I < 10u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(10u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 5u &&
        Win.GammaFromRes == 0u && Win.BadIndex == 0u && Win.BadType == 0u && Win.BadLen == 0u,
        "board 6 memory resources: five windows from the resource list, gamma at the fixed address, no bad resource");
  Check(Win.Pa[RKG_DISP_RES_WIN_VOP2] == 0xFDD90000ull && Win.Len[RKG_DISP_RES_WIN_VOP2] == 0x4200u &&
        Win.Pa[RKG_DISP_RES_WIN_HDMI0] == 0xFDE80000ull && Win.Len[RKG_DISP_RES_WIN_HDMI0] == 0x20000u &&
        Win.Pa[RKG_DISP_RES_WIN_HDMI1] == 0xFDEA0000ull && Win.Len[RKG_DISP_RES_WIN_HDMI1] == 0x20000u &&
        Win.Pa[RKG_DISP_RES_WIN_PHY0] == 0xFED60000ull && Win.Len[RKG_DISP_RES_WIN_PHY0] == 0x10000u &&
        Win.Pa[RKG_DISP_RES_WIN_PHY1] == 0xFED70000ull && Win.Len[RKG_DISP_RES_WIN_PHY1] == 0x10000u &&
        Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0u && Win.Len[RKG_DISP_RES_WIN_GAMMA] == 0u,
        "board values: vop2 0xfdd90000/4200, hdmi0 0xfde80000/20000, hdmi1 0xfdea0000/20000, "
        "phy0 0xfed60000/10000, phy1 0xfed70000/10000, gamma slot empty");

  // 7 块内存 + 4 个中断（7 块表）：第 7 块 0xFDD95000/0x1000 是 Gamma 窗口。
  D49Fill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00001000u);
  Check(RkgDispCalcWinFromRes(11u, R, &Win) == 1u && Win.UseResource == 1u && Win.MemCount == 6u &&
        Win.GammaFromRes == 1u && Win.BadIndex == 0u &&
        Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0xFDD95000ull && Win.Len[RKG_DISP_RES_WIN_GAMMA] == 0x1000u,
        "7 memory resources: gamma window from the resource list at 0xfdd95000/1000");

  // 7 块内存，但 Gamma 只有 0x800：整表不按资源映射，报第 7 个资源。
  D49Fill(R, 6, RKG_DISP_RES_MEMORY, 0xFDD95000ull, 0x00000800u);
  Check(RkgDispCalcWinFromRes(11u, R, &Win) == 0u && Win.UseResource == 0u && Win.MemCount == 6u &&
        Win.GammaFromRes == 0u && Win.BadIndex == 7u && Win.BadType == RKG_DISP_RES_MEMORY && Win.BadLen == 0x00000800u,
        "gamma window shorter than 0x1000: reports resource 7 type 3 length 0x800, self-mapped");

  // 旧表：只有 GPU 寄存器窗口，显示窗口全部按固定地址。
  D49Fill(R, 0, RKG_DISP_RES_MEMORY, 0xFB000000ull, 0x00200000u);
  for (I = 1u; I < 5u; I++) {
    D49Fill(R, I, 2u, 0, 0);
  }
  Check(RkgDispCalcWinFromRes(5u, R, &Win) == 0u && Win.UseResource == 0u && Win.MemCount == 0u &&
        Win.GammaFromRes == 0u && Win.BadIndex == 0u && Win.Pa[RKG_DISP_RES_WIN_GAMMA] == 0u,
        "older table (1 memory + 4 interrupts): self-mapped, gamma at the fixed address, no bad resource");
}

// =====================================================================================================================
// DSP-MON-HPD port0 hotplug：第一个口的插拔检测
// =====================================================================================================================
// 真实输入（开发板实测两批插拔）：
//   * 运行中拔掉两根线：0xE03 先读到端口 0 掉（0x1de24240），约 3.6 s 后线程报端口 1 掉（0x00024240），之后 0x00024250；
//     之前两口都接着时第二个口点亮那一拍读到 0x1dff2240。
//   * 线拔着重启后插上 Linkr：0xE03 读到 0x001f2240（端口 0 hpd 1、端口 1 没接）；快照时钟核对按 60 Hz 算出 25 200 kHz，
//     "7 of 12 phy0 item(s) differ (off:want/got): 178:00/4f 190:00/…"，快照时钟记 0。
//   * 开机快照时钟 148 500 kHz（Linkr 在第一个口的平常开机）。
// 喂 Count 个同一电平给端口 0 的去抖，回最后一次翻转的结果（-1 = 这一段没翻），*Flips 加上翻转次数，*At 记第一次
// 翻转是这一段的第几个采样（从 1 数，没翻是 0）。
static int
D70Feed (RKG_DISP_HPD_DEB_N *D, int Sample, uint32_t Count, uint32_t *Flips, uint32_t *At)
{
  int      Last = -1;
  uint32_t i;

  if (At != NULL) {
    *At = 0u;
  }
  for (i = 0u; i < Count; i++) {
    int R = RkgDispHpdDebStepN(D, Sample, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);

    if (R >= 0) {
      Last = R;
      (*Flips)++;
      if (At != NULL && *At == 0u) {
        *At = i + 1u;
      }
    }
  }
  return Last;
}

void
TestPort0Hotplug (void)
{
  // 线程采哪几个口：GpuDisplay × PortMask × Port0Hotplug，期望钉字面量（0 = 不起线程）
  static const struct {
    uint32_t Gd, Pm, Hp, Want;
  } kPorts[] = {
    { 0u, 0x3u, 1u, 0x0u }, { 0u, 0x0u, 0u, 0x0u },
    { 1u, 0x0u, 1u, 0x0u }, { 1u, 0x0u, 0u, 0x0u },
    { 1u, 0x1u, 0u, 0x0u }, { 1u, 0x1u, 1u, 0x1u },     // Hdmi1Port = 0：改动前不起线程，开关为 1 时为端口 0 起
    { 1u, 0x3u, 0u, 0x2u }, { 1u, 0x3u, 1u, 0x3u },     // 缺省两口：开关为 0 时与改动前相同，只采端口 1
    { 1u, 0x3u, 2u, 0x3u }, { 1u, 0x2u, 1u, 0x2u },     // 开关非 0 都算开；PortMask 没有端口 0 时不采它
    { 1u, 0x4u, 1u, 0x4u }, { 1u, 0x4u, 0u, 0x4u },     // 只有目标 2：采不采由 bit2 决定，与 Port0Hotplug 无关
    { 1u, 0x5u, 1u, 0x5u }, { 1u, 0x5u, 0u, 0x4u },     // 端口 0 加目标 2：开关为 0 时只剩目标 2
    { 1u, 0x7u, 1u, 0x7u },                             // 两个口加目标 2
  };
  HOST_DEB2          D1 = HOST_DEB2_INIT;
  RKG_DISP_HPD_DEB_N D2 = RKG_DISP_HPD_DEB_N_INIT;
  RKG_DISP_HPD_DEB_N D0 = RKG_DISP_HPD_DEB_N_INIT;
  uint32_t           Flips;
  uint32_t           At;
  uint32_t           Left;
  uint32_t           Next;
  uint32_t           Tick;
  uint32_t           Got;
  uint32_t           Viol;
  uint32_t           ViolDp;
  uint32_t           i;
  int                R;

  Section("DSP-MON-HPD port0 hotplug");

  // ---- 线程起停条件 ----
  Viol = 0u;
  ViolDp = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kPorts) / sizeof(kPorts[0])); i++) {
    Got = RkgDispCalcHpdPorts(kPorts[i].Gd, kPorts[i].Pm, kPorts[i].Hp);
    Check(Got == kPorts[i].Want, "GpuDisplay %u, PortMask 0x%x, Port0Hotplug %u -> polled ports 0x%x (want 0x%x)",
          kPorts[i].Gd, kPorts[i].Pm, kPorts[i].Hp, Got, kPorts[i].Want);
    // DpPort = 0（PortMask 不含 bit2）时与改动前完全相同：只看端口 1 在不在 PortMask 里，开关为 1 时另加端口 0；
    // 结果里不含目标 2。
    if ((kPorts[i].Pm & RKG_DISP_TGT_BIT_DP) == 0u) {
      if (Got != ((kPorts[i].Gd != 0u) ?
                  ((kPorts[i].Pm & 0x2u) | ((kPorts[i].Hp != 0u) ? (kPorts[i].Pm & 0x1u) : 0u)) : 0u)) {
        Viol++;
      }
      if ((Got & RKG_DISP_TGT_BIT_DP) != 0u) {
        ViolDp++;
      }
    }
  }
  Check(Viol == 0u, "DpPort 0 (bit2 clear): the polled ports are exactly the pre-change result (violations %u)", Viol);
  Check(ViolDp == 0u, "DpPort 0 (bit2 clear): target 2 is never polled (violations %u)", ViolDp);

  // ---- 板上 SOC_STATUS1 原值取两口电平 ----
  Check(RkgDispCalcHpdLevel(D70_SOC_BOTH, 0u) == 1u && RkgDispCalcHpdLevel(D70_SOC_BOTH, 1u) == 1u,
        "board 0x%08x: port 0 1, port 1 1", D70_SOC_BOTH);
  Check(RkgDispCalcHpdLevel(D70_SOC_P0_OUT, 0u) == 0u && RkgDispCalcHpdLevel(D70_SOC_P0_OUT, 1u) == 1u,
        "board 0x%08x (0xE03 'port 0 hpd 0'): port 0 0, port 1 1", D70_SOC_P0_OUT);
  Check(RkgDispCalcHpdLevel(D70_SOC_NONE, 0u) == 0u && RkgDispCalcHpdLevel(D70_SOC_NONE, 1u) == 0u &&
        RkgDispCalcHpdLevel(D70_SOC_NONE_B, 0u) == 0u && RkgDispCalcHpdLevel(D70_SOC_NONE_B, 1u) == 0u,
        "board 0x%08x and 0x%08x (both cables out): both ports 0", D70_SOC_NONE, D70_SOC_NONE_B);
  Check(RkgDispCalcHpdLevel(D70_SOC_P0_ONLY, 0u) == 1u && RkgDispCalcHpdLevel(D70_SOC_P0_ONLY, 1u) == 0u,
        "board 0x%08x (Linkr plugged after the headless boot): port 0 1, port 1 0", D70_SOC_P0_ONLY);
  Check(RkgDispCalcHpdLevel(0xFFFFFFFFu, 2u) == 0u, "port 2 is not a port: level 0");

  // ---- 计数去抖：两个方向都传 2 时与第二个口的状态机逐拍相同 ----
  {
    static const int kSeq[] = { 1, 1, 0, 1, 0, 0, 0, 7, 1, -1, 1, 0, 1, 1, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 1, 0, 0 };
    uint32_t Diff = 0u;
    uint32_t N = 0u;

    for (i = 0u; i < (uint32_t)(sizeof(kSeq) / sizeof(kSeq[0])); i++) {
      int A = HostDebStep2(&D1, kSeq[i]);
      int B = RkgDispHpdDebStepN(&D2, kSeq[i], 2u, 2u);

      if (A != B || D1.Stable != D2.Stable) {
        Diff++;
      }
      if (A >= 0) {
        N++;
      }
    }
    Check(Diff == 0u && N == 5u, "need 2/2 behaves exactly like the port 1 debounce over %u samples with glitches and "
          "illegal samples (%u differences, %u flips)", (uint32_t)(sizeof(kSeq) / sizeof(kSeq[0])), Diff, N);
    D2.Stable = -1;
    D2.Last = -1;
    (void)RkgDispHpdDebStepN(&D2, 1, 0u, 1u);
    Check(RkgDispHpdDebStepN(&D2, 0, 0u, 1u) == -1 && RkgDispHpdDebStepN(&D2, 0, 0u, 1u) == 0,
          "need 0 or 1 is raised to %u: no port debounces shorter than port 1", (uint32_t)RKG_DISP_HPD_MIN_SAMPLES);
  }
  Check(RKG_DISP_HPD_PORT0_ON_SAMPLES >= RKG_DISP_HPD_MIN_SAMPLES && RKG_DISP_HPD_PORT0_OFF_SAMPLES >=
        RKG_DISP_HPD_MIN_SAMPLES && RKG_DISP_HPD_PORT0_OFF_SAMPLES * RKG_DISP_HPD_POLL_MS == 2000u,
        "port 0 needs %u samples to plug and %u (%u ms) to unplug, both not shorter than port 1's 2",
        (uint32_t)RKG_DISP_HPD_PORT0_ON_SAMPLES, (uint32_t)RKG_DISP_HPD_PORT0_OFF_SAMPLES,
        (uint32_t)(RKG_DISP_HPD_PORT0_OFF_SAMPLES * RKG_DISP_HPD_POLL_MS));

  // ---- 端口 0 的去抖：短暂的 HPD 抖动不报断开 ----
  Flips = 0u;
  (void)D70Feed(&D0, (int)RkgDispCalcHpdLevel(D70_SOC_BOTH, 0u), 1u, &Flips, NULL);   // 播种
  Check(D0.Stable == 1 && Flips == 0u, "seeded from the boot level 1: stable 1, nothing reported");
  for (i = 1u; i < RKG_DISP_HPD_PORT0_OFF_SAMPLES; i++) {
    (void)D70Feed(&D0, 0, i, &Flips, NULL);                 // 1..7 个低采样（250..1750 ms），中间回到高
    (void)D70Feed(&D0, 1, 1u, &Flips, NULL);
  }
  Check(Flips == 0u && D0.Stable == 1, "hpd dips of 1 to 7 samples (up to 1.75 s) are not reported (flips %u)", Flips);
  R = D70Feed(&D0, 0, RKG_DISP_HPD_PORT0_OFF_SAMPLES, &Flips, &At);
  Check(R == 0 && Flips == 1u && At == RKG_DISP_HPD_PORT0_OFF_SAMPLES,
        "8 low samples in a row: reported unplugged once, on sample %u (2 s)", At);
  R = D70Feed(&D0, 1, 1u, &Flips, NULL);
  Check(R == -1 && D0.Stable == 0, "one high sample after the unplug: still unplugged");
  R = D70Feed(&D0, 0, 3u, &Flips, NULL);
  R = D70Feed(&D0, 1, 2u, &Flips, &At);
  Check(R == 1 && Flips == 2u && At == 2u, "2 high samples in a row: reported plugged (0.5 s, same as port 1)");

  // ---- 板上：运行中拔掉两根线（14-9-klog-a）。改动前端口 0 没有断开报告，这里要有一次 ----
  {
    RKG_DISP_HPD_DEB_N P1 = RKG_DISP_HPD_DEB_N_INIT;
    RKG_DISP_HPD_DEB_N P0 = RKG_DISP_HPD_DEB_N_INIT;
    // 每 250 ms 一拍：两口都接 4 拍 → 端口 0 先掉 14 拍（约 3.6 s，日志 1442.1 → 1445.7）→ 两口都掉 8 拍
    static const struct {
      uint32_t Soc, Ticks;
    } kRun[] = { { D70_SOC_BOTH, 4u }, { D70_SOC_P0_OUT, 14u }, { D70_SOC_NONE, 4u }, { D70_SOC_NONE_B, 4u } };
    uint32_t P0Flip = 0u, P1Flip = 0u, P0Tick = 0u, P1Tick = 0u;
    uint32_t k;

    Tick = 0u;
    for (i = 0u; i < (uint32_t)(sizeof(kRun) / sizeof(kRun[0])); i++) {
      for (k = 0u; k < kRun[i].Ticks; k++, Tick++) {
        if (RkgDispHpdDebStepN(&P0, (int)RkgDispCalcHpdLevel(kRun[i].Soc, 0u), RKG_DISP_HPD_PORT0_ON_SAMPLES,
                               RKG_DISP_HPD_PORT0_OFF_SAMPLES) == 0) {
          P0Flip++;
          P0Tick = Tick;
        }
        if (RkgDispHpdDebStepN(&P1, (int)RkgDispCalcHpdLevel(kRun[i].Soc, 1u), RKG_DISP_HPD_PORT1_SAMPLES,
                               RKG_DISP_HPD_PORT1_SAMPLES) == 0) {
          P1Flip++;
          P1Tick = Tick;
        }
      }
    }
    Check(P0Flip == 1u && P0Tick == 4u + RKG_DISP_HPD_PORT0_OFF_SAMPLES - 1u && P1Flip == 1u && P1Tick == 18u + 1u,
          "board unplug of both cables: port 0 reported unplugged once at tick %u (2 s after its hpd fell), port 1 at "
          "tick %u as before (port 0 flips %u, port 1 flips %u)", P0Tick, P1Tick, P0Flip, P1Flip);
  }

  // ---- 子设备 0 报什么：开关为 0 或线程没起时恒连接；在采时取去抖后的值 ----
  Check(RkgDispCalcPort0Reported(0x2u, 0u) == 1u && RkgDispCalcPort0Reported(0x2u, 1u) == 1u &&
        RkgDispCalcPort0Reported(0x0u, 0u) == 1u,
        "port 0 not polled (Port0Hotplug 0, or the thread did not start): child 0 is connected all the time");
  Check(RkgDispCalcPort0Reported(0x1u, 0u) == 0u && RkgDispCalcPort0Reported(0x3u, 0u) == 0u &&
        RkgDispCalcPort0Reported(0x3u, 1u) == 1u && RkgDispCalcPort0Reported(0x3u, 5u) == 1u,
        "port 0 polled: child 0 follows Tgt[0].Connected (non-zero counts as connected)");
  // 线拔着重启（9-3）：开机电平取两根线都拔着时的读数，播种即初值
  {
    RKG_DISP_HPD_DEB_N Boot = RKG_DISP_HPD_DEB_N_INIT;
    uint32_t           Level = RkgDispCalcHpdLevel(D70_SOC_NONE, 0u);
    uint32_t           Ports = RkgDispCalcHpdPorts(1u, 0x3u, 1u);

    Check(RkgDispHpdDebStepN(&Boot, (int)Level, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES) == -1 &&
          Boot.Stable == 0 && RkgDispCalcPort0Reported(Ports, (uint32_t)Boot.Stable) == 0u,
          "headless boot (sys_grf 0x%08x): seed 0, no change reported, child 0 disconnected from the first query",
          D70_SOC_NONE);
    Check(RkgDispCalcPort0Reported(RkgDispCalcHpdPorts(1u, 0x3u, 0u), (uint32_t)Boot.Stable) == 1u,
          "same boot with Port0Hotplug 0: child 0 connected, as on the board (the os kept the primary on port 0)");
    // 之后插上 Linkr（0xE03 读到 0x001f2240）：2 拍后报接上
    Flips = 0u;
    R = D70Feed(&Boot, (int)RkgDispCalcHpdLevel(D70_SOC_P0_ONLY, 0u), 2u, &Flips, &At);
    Check(R == 1 && Flips == 1u && At == 2u && RkgDispCalcPort0Reported(Ports, (uint32_t)Boot.Stable) == 1u,
          "Linkr plugged after the headless boot (0x%08x): reported plugged on sample %u", D70_SOC_P0_ONLY, At);
  }

  // ---- 翻转之后做哪几步：一个寄存器都不写，拔掉不关输出 ----
  {
    static const struct {
      uint32_t Conn, Fpm, Want;
      const char *Note;
    } kSteps[] = {
      { 0u, 1u, RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES, "unplug, Linkr boot clock" },
      { 0u, 1u, RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES, "unplug, clock 0" },
      { 0u, 0u, RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES, "unplug, FirstPortModeset 0" },
      { 1u, 1u, RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES | RKG_DISP_P0HPD_READ_EDID,
        "plug, Linkr boot clock 148500 khz" },
      { 1u, 1u, RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES | RKG_DISP_P0HPD_READ_EDID,
        "plug after the headless boot: the clock was judged at the snapshot, no second check" },
      { 1u, 0u, RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES,
        "plug, FirstPortModeset 0 (the ddc entry refuses port 0)" },
    };
    const uint32_t Known = RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES | RKG_DISP_P0HPD_READ_EDID;

    for (i = 0u; i < (uint32_t)(sizeof(kSteps) / sizeof(kSteps[0])); i++) {
      Got = RkgDispCalcPort0HpdSteps(kSteps[i].Conn, kSteps[i].Fpm);
      Check(Got == kSteps[i].Want && (Got & ~Known) == 0u, "%s: steps 0x%x (want 0x%x)", kSteps[i].Note, Got,
            kSteps[i].Want);
    }
  }

  // ---- 软件模拟拔掉：HdmiTestMask bit0 的上升沿，30 s 内自己恢复 ----
  Check(RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG == 0x1u &&
        (RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG & (RKG_DISP_HDMI_TEST_BIT_HPD_LOW_PORT1 | RKG_DISP_HDMI_TEST_BIT_SCDC_CLEAR |
                                                RKG_DISP_HDMI_TEST_BIT_SCDC_DIAG | RKG_DISP_HDMI_TEST_BIT_SCDC_NO_FLUSH)) == 0u,
        "bit0 (0x1) is free of the port 1 bits 0x2, 0x200, 0x400, 0x800");
  Check(RkgDispCalcTestBitRising(0x0u, 0x1u, RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG) == 1u &&
        RkgDispCalcTestBitRising(0x1u, 0x1u, RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG) == 0u &&
        RkgDispCalcTestBitRising(0x2u, 0x3u, RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG) == 1u &&
        RkgDispCalcTestBitRising(0x1u, 0x0u, RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG) == 0u,
        "bit0 edge: 0->1 starts it, a value left at 1 never restarts it, other bits do not matter");
  Check(RkgDispCalcHpdMasked(1u, 0x1u, RKG_DISP_PORT0) == 1u && RkgDispCalcHpdMasked(1u, 0xFFFFFFFFu, RKG_DISP_PORT0) == 1u,
        "the port 1 mask still never changes port 0: bit0 works through the edge and the countdown only");
  Got = RkgDispCalcPort0Sample(1u, 1u, 0u, &Next);
  Check(Got == 0u && Next == RKG_DISP_HPD_PORT0_FAKE_TICKS - 1u, "rising edge with hpd high: sample 0, %u ticks left",
        Next);
  Check(RkgDispCalcPort0Sample(1u, 0u, 0u, &Next) == 1u && Next == 0u &&
        RkgDispCalcPort0Sample(0u, 0u, 0u, NULL) == 0u && RkgDispCalcPort0Sample(3u, 0u, 0u, NULL) == 1u,
        "no countdown: the real level passes through (one bit only)");
  // 照线程的顺序走一遍：边沿那一拍起按低读，去抖报拔掉；时间到读回真实的高，再报接上
  {
    RKG_DISP_HPD_DEB_N Sim = RKG_DISP_HPD_DEB_N_INIT;
    uint32_t           Low = 0u;
    uint32_t           OffTick = 0u;
    uint32_t           OnTick = 0u;
    uint32_t           RestartLow;

    (void)RkgDispHpdDebStepN(&Sim, 1, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
    Left = 0u;
    for (Tick = 0u; Tick < 200u; Tick++) {
      uint32_t S = RkgDispCalcPort0Sample(1u, (Tick == 0u) ? 1u : 0u, Left, &Next);

      Left = Next;
      Low += (S == 0u) ? 1u : 0u;
      R = RkgDispHpdDebStepN(&Sim, (int)S, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
      if (R == 0 && OffTick == 0u) {
        OffTick = Tick + 1u;
      }
      if (R == 1 && OnTick == 0u) {
        OnTick = Tick + 1u;
      }
    }
    Check(Low == RKG_DISP_HPD_PORT0_FAKE_TICKS && Low * RKG_DISP_HPD_POLL_MS == RKG_DISP_HPD_PORT0_FAKE_MS,
          "the simulated unplug reads low for %u samples = %u ms, then the real level again", Low,
          Low * RKG_DISP_HPD_POLL_MS);
    Check(OffTick == RKG_DISP_HPD_PORT0_OFF_SAMPLES && OnTick == RKG_DISP_HPD_PORT0_FAKE_TICKS +
          RKG_DISP_HPD_PORT0_ON_SAMPLES && Sim.Stable == 1,
          "reported unplugged after %u samples, plugged again after %u samples, stays plugged", OffTick, OnTick);
    // 开关每 1 s 才重读一次：改开关到看到边沿最多再差 1 s。恢复必须在 30 s 之内
    Check(OnTick * RKG_DISP_HPD_POLL_MS + RKG_DISP_HPD_WATCH_PERIOD_MS <= 30000u,
          "switch change to plugged again: at most %u ms (limit 30000)",
          OnTick * RKG_DISP_HPD_POLL_MS + RKG_DISP_HPD_WATCH_PERIOD_MS);
    // 模拟期间又来一次上升沿：从头数，不叠加
    Left = 10u;
    (void)RkgDispCalcPort0Sample(1u, 1u, Left, &Next);
    RestartLow = Next;
    Check(RestartLow == RKG_DISP_HPD_PORT0_FAKE_TICKS - 1u, "a second edge with %u ticks left restarts at %u, not %u",
          Left, RestartLow, Left + RKG_DISP_HPD_PORT0_FAKE_TICKS);
  }
}

// =====================================================================================================================
// KMD-DIAG-DDIAG 显示诊断的纯映射：非侵入与侵入两种读法的每个字段、采样伽马与 float 位型
//
// 期望值取工作区 tmp 下 KMD-DIAG\calc_expect.out 的 [A]、[B] 两节（由数值期望脚本算出，单测不重算）。
// 真实输入两处：
//   * 第二个口 Pixio 4K60 的 char_khz 594000、link_max_khz 600000、link_why 2（论坛块）；
//   * int_raw 0x000002af（清完 bit6 之后）与 0x000002ef（事件到了之后），bit4 都是 0；
//   * 第一个口 Linkr 1080p60 的 char_khz 148500 与 link_max_khz 340000、link_why 0 = NO_CAP（没有能力块）。
// 0xE04 第 2 版块的一段诊断（第 7 段）用同一组读数按两读法的组合规则算十项，目标 2 另按"不发 AUX"一路的两个
// 电源态（流已开 = D0、未开 = D3）各输入一遍。
// 尚无实测的枚举按 km/dispmprt.h 把 UNINITIALIZED（0）与 UNKNOWN 取值各输入一遍：DPCD 0x600 读到 0（未初始化）、
// 拓扑能力无效（CONNECTED_UNKNOWN）、链路状态与带宽没有结论时（子状态 0 与 ERROR_HARDWARE）。
// =====================================================================================================================

// 两个 HDMI 口的缺省快照：接上、EDID 有效、TMDS、模式已生效、出图、一个图层、链路上限 340 000（VSDB）。
static void
DiagSnapHdmi (RKG_DISP_DIAG_SNAP *Snap, uint32_t Target)
{
  memset(Snap, 0, sizeof(*Snap));
  Snap->Target = Target;
  Snap->InPortMask = RKG_DISP_PORT_BIT(Target);
  Snap->Connected = 1u;
  Snap->EdidValid = 1u;
  Snap->LinkKind = RKG_DISP_DIAG_LINK_TMDS;
  Snap->SetTimingValid = 1u;
  Snap->SetTimingActive = 1u;
  Snap->VpLit = 1u;
  Snap->EnabledLayers = 1u;
  Snap->RegsRead = 1u;
  Snap->CharRateKhz = 148500u;
  Snap->LinkMaxKhz = 340000u;
  Snap->LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_VSDB;
}

// 目标 2（DP）的缺省快照：能力读到、点对点、4 通道 HBR2 训练完成、链路状态六字节全 0x77（每通道三位全 1、
// 通道间对齐位置 1）、DPCD 0x600 读到 D0、视频流打开。
static void
DiagSnapDp (RKG_DISP_DIAG_SNAP *Snap)
{
  uint32_t i;

  memset(Snap, 0, sizeof(*Snap));
  Snap->Target = RKG_DISP_TGT_DP;
  Snap->InPortMask = RKG_DISP_TGT_BIT_DP;
  Snap->Connected = 1u;
  Snap->EdidValid = 1u;
  Snap->LinkKind = RKG_DISP_DIAG_LINK_DP;
  Snap->DpCapsValid = 1u;
  Snap->DpTrained = 1u;
  Snap->DpLanes = 4u;
  Snap->DpRateKhz = 540000u;
  Snap->DpClockKhz = 594000u;
  Snap->DpBitsPerPixel = 24u;         // 与 RkgDpCalcBandwidthOk 同口径：8 位 RGB 每像素 24 位，不是每分量 8 位
  Snap->DpStreamOn = 1u;
  for (i = 0u; i < 6u; i++) {
    Snap->DpLinkStatus[i] = 0x77u;
  }
  Snap->SetTimingValid = 1u;
  Snap->SetTimingActive = 1u;
  Snap->VpLit = 1u;
  Snap->EnabledLayers = 1u;
  Snap->RegsRead = 1u;
  Snap->DpcdSetPowerValid = 1u;
  Snap->DpcdSetPower = 0x01u;
}

// 0xE04 第 2 版一段诊断的十项（rkgpu_disp_diag_tgt）：前四个取非侵入读法的映射，后五个取侵入读法的映射，
// 子状态取两者的按位或。与 driver/dispout_mode.c 的 RkgDispLinkQuery2 同一规则；Intrusive 为 0 表示这一趟硬件
// 不能读，后六项留 0。
typedef struct _DIAG_SECTION {
  uint32_t Connectivity;
  uint32_t Topology;
  uint32_t LinkState;
  uint32_t ModeSet;
  uint32_t MonitorState;
  uint32_t ScanoutState;
  uint32_t ErrorState;
  uint32_t Bandwidth;
  uint32_t BufferCrc;
  uint32_t SubStatus;
} DIAG_SECTION;

static void
DiagSectionFromSnap (const RKG_DISP_DIAG_SNAP *Snap, uint32_t Intrusive, DIAG_SECTION *Sec)
{
  RKG_DISP_DIAG_NONINTR Ni;
  RKG_DISP_DIAG_INTR   In;

  memset(Sec, 0, sizeof(*Sec));
  memset(&Ni, 0, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(Snap, &Ni);
  Sec->Connectivity = Ni.DisplayConnectivity;
  Sec->Topology = Ni.DisplayTopology;
  Sec->LinkState = Ni.DisplayLinkState;
  Sec->ModeSet = Ni.DisplayModeSet;
  Sec->SubStatus = Ni.ReturnSubStatus;
  if (Intrusive != 0u) {
    memset(&In, 0, sizeof(In));
    RkgDispDiagMapIntrusive(Snap, &In);
    Sec->MonitorState = In.MonitorState;
    Sec->ScanoutState = In.DisplayScanoutState;
    Sec->ErrorState = In.DisplayErrorState;
    Sec->Bandwidth = In.DisplayBandwidth;
    Sec->BufferCrc = In.DisplayBufferContent.ScanoutBufferCrc;
    Sec->SubStatus |= In.ReturnSubStatus;
  }
}

void
TestDispDiag (void)
{
  // calc_expect.out [B]：16 个采样下标、恒等 LUT 与平方 LUT 的 16 个位型。
  static const uint32_t Idx[16] = { 0u, 68u, 136u, 205u, 273u, 341u, 409u, 477u,
                                    546u, 614u, 682u, 750u, 818u, 887u, 955u, 1023u };
  static const uint32_t IdentBits[16] = {
    0x00000000u, 0x3D882209u, 0x3E082209u, 0x3E4D334Du, 0x3E88A229u, 0x3EAAAAABu, 0x3ECCB32Du, 0x3EEEBBAFu,
    0x3F08A229u, 0x3F19A66Au, 0x3F2AAAABu, 0x3F3BAEECu, 0x3F4CB32Du, 0x3F5DF77Eu, 0x3F6EFBBFu, 0x3F800000u };
  static const uint32_t SquareBits[16] = {
    0x00000000u, 0x3B802008u, 0x3C902409u, 0x3D24290Au, 0x3D902409u, 0x3DE2388Eu, 0x3E2328CAu, 0x3E5E378Eu,
    0x3E91A469u, 0x3EB82E0Cu, 0x3EE338CEu, 0x3F096259u, 0x3F23A8EAu, 0x3F40701Cu, 0x3F5EF7BEu, 0x3F800000u };
  static uint32_t              Lut[RKG_DISP_GAMMA_LUT_ENTRIES];
  RKG_DISP_DIAG_SNAP           Snap;
  RKG_DISP_DIAG_NONINTR        Ni;
  RKG_DISP_DIAG_INTR           In;
  RKG_DISP_DIAG_GAMMA          G;
  DIAG_SECTION                 Sec;
  int32_t                      Ctm[3][4];
  uint32_t                     Bad;
  uint32_t                     Prev;
  uint32_t                     i;

  Section("KMD-DIAG-DDIAG");

  // ---- 1. 与 km/dispmprt.h 同值的取值（换枚举名为常量的那一份）：越界与未初始化的取值逐个钉住 ----
  Check(RKG_DISP_DIAG_CONN_UNINITIALIZED == 0u && RKG_DISP_DIAG_CONN_NOT_CONNECTED == 1u &&
            RKG_DISP_DIAG_CONN_CONNECTED == 2u &&
            RKG_DISP_DIAG_TOPO_UNINITIALIZED == 0u && RKG_DISP_DIAG_TOPO_DIRECTLY == 1u &&
            RKG_DISP_DIAG_TOPO_INDIRECT_CONV == 2u && RKG_DISP_DIAG_TOPO_INDIRECT_HUB == 3u &&
            RKG_DISP_DIAG_TOPO_INDIRECT == 4u && RKG_DISP_DIAG_TOPO_UNKNOWN == 5u &&
            RKG_DISP_DIAG_LINKSTATE_UNINITIALIZED == 0u && RKG_DISP_DIAG_LINKSTATE_NOTAPPLICABLE == 1u &&
            RKG_DISP_DIAG_LINKSTATE_STABLE == 2u && RKG_DISP_DIAG_LINKSTATE_FAILED == 3u &&
            RKG_DISP_DIAG_MODESET_UNINITIALIZED == 0u && RKG_DISP_DIAG_MODESET_NO == 1u &&
            RKG_DISP_DIAG_MODESET_YES == 2u && RKG_DISP_DIAG_LID_NOTAPPLICABLE == 1u,
        "connectivity/topology/link-state/mode-set/lid constants equal dispmprt.h (UNINITIALIZED 0, UNKNOWN 5)");
  Check(RKG_DISP_DIAG_SUB_SUCCESS == 0x0u && RKG_DISP_DIAG_SUB_CAUSED_GLITCH == 0x1u &&
            RKG_DISP_DIAG_SUB_CHANGED_DISPLAY_STATE == 0x2u && RKG_DISP_DIAG_SUB_MONITOR_NOT_CONNECTED == 0x4u &&
            RKG_DISP_DIAG_SUB_TIMEOUT == 0x8u && RKG_DISP_DIAG_SUB_ERROR_HARDWARE == 0x10u &&
            RKG_DISP_DIAG_SUB_ERROR_DRIVER == 0x20u && RKG_DISP_DIAG_SUB_VIDPNTARGETID_NOT_FOUND == 0x40u &&
            RKG_DISP_DIAG_MONITOR_UNINITIALIZED == 0u && RKG_DISP_DIAG_MONITOR_READY == 1u &&
            RKG_DISP_DIAG_MONITOR_NOT_READY == 2u && RKG_DISP_DIAG_SCANOUT_UNINITIALIZED == 0u &&
            RKG_DISP_DIAG_SCANOUT_DISABLED == 1u && RKG_DISP_DIAG_SCANOUT_ACTIVE == 2u &&
            RKG_DISP_DIAG_SCANOUT_ACTIVE_BLACK == 3u && RKG_DISP_DIAG_CRC_UNINITIALIZED == 0u &&
            RKG_DISP_DIAG_CRC_UNKNOWN == 4u && RKG_DISP_DIAG_ERR_UNINITIALIZED == 0u &&
            RKG_DISP_DIAG_ERR_NONE == 1u && RKG_DISP_DIAG_ERR_SCANOUT_UNDERFLOW == 2u &&
            RKG_DISP_DIAG_BW_UNINITIALIZED == 0u && RKG_DISP_DIAG_BW_SUFFICIENT == 1u &&
            RKG_DISP_DIAG_BW_LINK_LIMITED == 2u && RKG_DISP_DIAG_BW_UNKNOWN == 5u &&
            (uint32_t)sizeof(RKG_DISP_DIAG_NONINTR) == 28u && (uint32_t)sizeof(RKG_DISP_DIAG_INTR) == 264u &&
            (uint32_t)sizeof(RKG_DISP_DIAG_GAMMA) == 228u && (uint32_t)sizeof(RKG_DISP_DIAG_BUFFER_CONTENT) == 12u,
        "sub-status/monitor/scanout/CRC/error/bandwidth constants equal dispmprt.h; mirrors are 28 and 264 bytes");

  // ---- 2. float 位型：calc_expect.out [B] 的 9 个值、0～1023 全量的单调与首尾、量程为 0 与超过量程 ----
  Check(RkgDispDiagUnitFloatBits(0u, 1023u) == 0x00000000u &&
            RkgDispDiagUnitFloatBits(1u, 1023u) == 0x3A802008u &&
            RkgDispDiagUnitFloatBits(2u, 1023u) == 0x3B002008u &&
            RkgDispDiagUnitFloatBits(341u, 1023u) == 0x3EAAAAABu &&
            RkgDispDiagUnitFloatBits(511u, 1023u) == 0x3EFFBFF0u &&
            RkgDispDiagUnitFloatBits(512u, 1023u) == 0x3F002008u &&
            RkgDispDiagUnitFloatBits(682u, 1023u) == 0x3F2AAAABu &&
            RkgDispDiagUnitFloatBits(1022u, 1023u) == 0x3F7FBFF0u &&
            RkgDispDiagUnitFloatBits(1023u, 1023u) == 0x3F800000u,
        "unit float bits: 9 values of calc_expect [B] (1 -> 0x3a802008, 511 -> 0x3effbff0, 1023 -> 0x3f800000)");
  Bad = 0u;
  Prev = 0u;
  for (i = 0u; i < 1024u; i++) {
    uint32_t Bits = RkgDispDiagUnitFloatBits(i, 1023u);

    if (Bits < Prev) {
      Bad++;
    }
    if ((i == 0u && Bits != 0x00000000u) || (i == 1023u && Bits != 0x3F800000u)) {
      Bad++;
    }
    Prev = Bits;
  }
  Check(Bad == 0u, "unit float bits: all 1024 values are monotone non-decreasing, ends are 0x00000000 and 0x3f800000");
  Check(RkgDispDiagUnitFloatBits(0u, 0u) == 0u && RkgDispDiagUnitFloatBits(500u, 0u) == 0u &&
            RkgDispDiagUnitFloatBits(2000u, 1023u) == 0x3F800000u &&
            RkgDispDiagUnitFloatBits(65536u, 65536u) == 0x3F800000u &&
            RkgDispDiagUnitFloatBits(32768u, 65536u) == 0x3F000000u,
        "unit float bits: zero range and over-range report 0.0 and 1.0; 0.5 of a Q16 range is 0x3f000000");

  // ---- 3. 采样伽马：16 个下标、恒等 LUT、平方 LUT、矩阵未设时为单位矩阵 ----
  {
    uint32_t IdxOut[16];
    uint32_t N = RKG_DISP_GAMMA_LUT_ENTRIES;

    Bad = 0u;
    for (i = 0u; i < 16u; i++) {
      IdxOut[i] = (i * (N - 1u) + 7u) / 15u;
      if (IdxOut[i] != Idx[i]) {
        Bad++;
      }
    }
    Check(Bad == 0u, "sample indices: (i*1023+7)/15 gives 0/68/136/205/273/341/409/477/546/614/682/750/818/887/955/1023");
  }
  // 恒等 LUT：按驱动真实的打包形态，Lut[k] = RkgDispCalcGammaPack(k, k, k)（三项同值）。
  for (i = 0u; i < RKG_DISP_GAMMA_LUT_ENTRIES; i++) {
    Lut[i] = RkgDispCalcGammaPack(i, i, i);
  }
  memset(&G, 0, sizeof(G));
  RkgDispDiagSampleGamma(Lut, RKG_DISP_GAMMA_LUT_ENTRIES, NULL, &G);
  Bad = 0u;
  for (i = 0u; i < 16u; i++) {
    if (G.Red[i] != IdentBits[i] || G.Green[i] != IdentBits[i] || G.Blue[i] != IdentBits[i]) {
      Bad++;
    }
  }
  Check(Bad == 0u, "identity LUT (lut[k] = k) sampled at the 16 indices gives the calc_expect [B] identity bits");
  // 同样的答案从"没设过伽马"一路拿到：Lut 为空、Entries 为 0。
  memset(&G, 0, sizeof(G));
  RkgDispDiagSampleGamma(NULL, 0u, NULL, &G);
  Bad = 0u;
  for (i = 0u; i < 16u; i++) {
    if (G.Red[i] != IdentBits[i] || G.Green[i] != IdentBits[i] || G.Blue[i] != IdentBits[i]) {
      Bad++;
    }
  }
  Check(Bad == 0u, "target without gamma (no LUT, 0 entries) samples as the identity LUT, same 16 bits");
  // 平方 LUT：按打包形态，三项都是 k*k/1023（整数除法）。
  for (i = 0u; i < RKG_DISP_GAMMA_LUT_ENTRIES; i++) {
    uint32_t Sq = i * i / 1023u;

    Lut[i] = RkgDispCalcGammaPack(Sq, Sq, Sq);
  }
  memset(&G, 0, sizeof(G));
  RkgDispDiagSampleGamma(Lut, RKG_DISP_GAMMA_LUT_ENTRIES, NULL, &G);
  Bad = 0u;
  for (i = 0u; i < 16u; i++) {
    if (G.Red[i] != SquareBits[i] || G.Green[i] != SquareBits[i] || G.Blue[i] != SquareBits[i]) {
      Bad++;
    }
  }
  {
    static const uint32_t SqVal[16] = { 0u, 4u, 18u, 41u, 72u, 113u, 163u, 222u,
                                        291u, 368u, 454u, 549u, 654u, 769u, 891u, 1023u };

    for (i = 0u; i < 16u; i++) {
      uint32_t Entry = Lut[Idx[i]];

      if (((Entry & RKG_DISP_GAMMA_LUT_R_MASK) >> RKG_DISP_GAMMA_LUT_R_SHIFT) != SqVal[i] ||
          ((Entry & RKG_DISP_GAMMA_LUT_G_MASK) >> RKG_DISP_GAMMA_LUT_G_SHIFT) != SqVal[i] ||
          ((Entry & RKG_DISP_GAMMA_LUT_B_MASK) >> RKG_DISP_GAMMA_LUT_B_SHIFT) != SqVal[i]) {
        Bad++;
      }
    }
  }
  Check(Bad == 0u,
        "square LUT (lut[k] = k*k/1023, packed per channel) samples to the calc_expect [B] square bits "
        "(values 0/4/18/41/72/113/.../1023)");
  // 三通道可以不同：R 递增（第 k 项 = k）、G 恒 1.0（1023）、B 恒 0。三项从同一项的不同位段取出，分别换算：
  // R 是恒等位型，G 全是 0x3f800000，B 全是 0x00000000。
  for (i = 0u; i < RKG_DISP_GAMMA_LUT_ENTRIES; i++) {
    Lut[i] = RkgDispCalcGammaPack(i, 1023u, 0u);
  }
  memset(&G, 0, sizeof(G));
  RkgDispDiagSampleGamma(Lut, RKG_DISP_GAMMA_LUT_ENTRIES, NULL, &G);
  Bad = 0u;
  for (i = 0u; i < 16u; i++) {
    if (G.Red[i] != IdentBits[i] || G.Green[i] != 0x3F800000u || G.Blue[i] != 0x00000000u) {
      Bad++;
    }
  }
  Check(Bad == 0u,
        "packed LUT (R = k, G = 1023, B = 0): red follows the identity bits, green is 1.0, blue is 0.0");
  // 矩阵未设：单位矩阵。
  Check(G.ColorMatrix[0][0] == 0x3F800000u && G.ColorMatrix[0][1] == 0u && G.ColorMatrix[0][2] == 0u &&
            G.ColorMatrix[1][0] == 0u && G.ColorMatrix[1][1] == 0x3F800000u && G.ColorMatrix[1][2] == 0u &&
            G.ColorMatrix[2][0] == 0u && G.ColorMatrix[2][1] == 0u && G.ColorMatrix[2][2] == 0x3F800000u,
        "color matrix with no effective transform is the identity (diagonal 0x3f800000, off-diagonal 0)");
  // 矩阵已设：Q16 的 1.0、0.5、-1.0、-0.25 与 0 各一个，第 4 列（偏移）不参与。
  memset(Ctm, 0, sizeof(Ctm));
  Ctm[0][0] = 65536;
  Ctm[0][1] = 32768;
  Ctm[0][2] = -65536;
  Ctm[0][3] = 0x7FFFFFFF;        // 常量偏移：诊断只要 3×3，这一列必须被忽略
  Ctm[1][0] = -16384;
  Ctm[2][2] = 65536;
  memset(&G, 0, sizeof(G));
  RkgDispDiagSampleGamma(NULL, 0u, &Ctm[0][0], &G);
  Check(G.ColorMatrix[0][0] == 0x3F800000u && G.ColorMatrix[0][1] == 0x3F000000u &&
            G.ColorMatrix[0][2] == 0xBF800000u && G.ColorMatrix[1][0] == 0xBE800000u &&
            G.ColorMatrix[1][1] == 0u && G.ColorMatrix[2][2] == 0x3F800000u,
        "color matrix takes the 3x3 part in float bits (1.0/0.5/-1.0/-0.25), the constant-offset column is ignored");

  // ---- 4. 非侵入读法：三个目标 × 连接态 × 链路 × 模式 ----
  // 目标 0，TMDS，模式有效且生效：连接、无盖子、点对点、链路不适用、模式是。
  DiagSnapHdmi(&Snap, 0u);
  memset(&Ni, 0xA5, sizeof(Ni));
  Ni.VidPnTargetId = 0u;
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.VidPnTargetId == 0u && Ni.DisplayConnectivity == 2u && Ni.DisplayLidState == 1u &&
            Ni.DisplayTopology == 1u && Ni.DisplayLinkState == 1u && Ni.DisplayModeSet == 2u &&
            Ni.ReturnSubStatus == 0u,
        "target 0 TMDS connected, timing active: connected/directly/notapplicable/yes, sub-status success");
  // 模式有效但不生效 → NO；模式无效（SetTimingValid = 0）→ NO。
  Snap.SetTimingActive = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayModeSet == 1u && Ni.ReturnSubStatus == 0u,
        "target 0 timing valid but not active: mode set is NO");
  Snap.SetTimingActive = 1u;
  Snap.SetTimingValid = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayModeSet == 1u && Ni.DisplayLinkState == 1u,
        "target 0 timing never accepted: mode set is NO, link state still notapplicable for TMDS");
  // FRL 三档：训练通过 → STABLE；训练未通过 → FAILED；没有训练 → FAILED。
  DiagSnapHdmi(&Snap, 1u);
  Snap.LinkKind = RKG_DISP_DIAG_LINK_FRL;
  Snap.FrlTrained = 1u;
  Snap.FrlOk = 1u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 2u, "target 1 FRL trained and ok: link state stable");
  Snap.FrlOk = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 3u, "target 1 FRL trained but not ok: link state failed");
  Snap.FrlTrained = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 3u, "target 1 FRL not trained: link state failed");
  // 没接显示器：只写连接态，其余字段保持系统预置的 0xA5A5A5A5。
  DiagSnapHdmi(&Snap, 1u);
  Snap.Connected = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayConnectivity == 1u && Ni.DisplayLidState == 0xA5A5A5A5u && Ni.DisplayTopology == 0xA5A5A5A5u &&
            Ni.DisplayLinkState == 0xA5A5A5A5u && Ni.DisplayModeSet == 0xA5A5A5A5u && Ni.ReturnSubStatus == 0u,
        "target 1 disconnected: only connectivity is written (not connected), other fields keep 0xa5a5a5a5");
  // 目标 1 不在端口掩码里：同样只写连接态。
  DiagSnapHdmi(&Snap, 1u);
  Snap.InPortMask = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayConnectivity == 1u && Ni.DisplayTopology == 0xA5A5A5A5u && Ni.ReturnSubStatus == 0u,
        "target 1 not in the port mask: connectivity is not connected, the rest untouched");
  // 目标号越界：3 与 0xFFFFFFFF 都只写 VIDPNTARGETID_NOT_FOUND。
  DiagSnapHdmi(&Snap, 3u);
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayConnectivity == 0xA5A5A5A5u && Ni.ReturnSubStatus == 0x40u,
        "target 3 (out of range): only ReturnSubStatus = 0x40 (VIDPNTARGETID_NOT_FOUND) is written");
  DiagSnapHdmi(&Snap, 0xFFFFFFFFu);
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayConnectivity == 0xA5A5A5A5u && Ni.ReturnSubStatus == 0x40u,
        "target 0xffffffff (out of range): only ReturnSubStatus = 0x40 is written");
  // 目标 2（DP）：能力有效 + 转换器、能力有效 + 点对点、能力无效（UNKNOWN）。
  DiagSnapDp(&Snap);
  Snap.DpDownstreamPort = 1u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayConnectivity == 2u && Ni.DisplayTopology == 2u && Ni.DisplayLinkState == 2u &&
            Ni.DisplayModeSet == 2u && Ni.ReturnSubStatus == 0u,
        "target 2 DP with DOWNSTREAMPORT_PRESENT: topology indirectly-connected-convertor, link stable");
  Snap.DpDownstreamPort = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayTopology == 1u && Ni.DisplayLinkState == 2u,
        "target 2 DP without a downstream port: topology connected-directly, link stable");
  Snap.DpCapsValid = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayTopology == 5u && Ni.DisplayLinkState == 2u,
        "target 2 DP without DPCD caps: topology connected-unknown (5), link state unchanged");
  // DP 链路：一个通道状态不全、通道没对齐、未训练、通道数为 0 → 都报 FAILED。
  DiagSnapDp(&Snap);
  Snap.DpLinkStatus[0] = 0x67u;        // 通道 0 的符号锁定位清掉
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 3u, "target 2 DP with one lane missing symbol lock: link state failed");
  DiagSnapDp(&Snap);
  Snap.DpLinkStatus[2] = 0x76u;        // 通道间对齐位清掉
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 3u, "target 2 DP without lane alignment: link state failed");
  DiagSnapDp(&Snap);
  Snap.DpTrained = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 3u, "target 2 DP never trained: link state failed");
  DiagSnapDp(&Snap);
  Snap.DpLanes = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 3u, "target 2 DP trained with zero lanes: link state failed");
  // 每通道状态为 0xF：高一位是保留位，只比低三位，仍算就绪。
  DiagSnapDp(&Snap);
  Snap.DpLinkStatus[0] = 0xFFu;
  Snap.DpLinkStatus[1] = 0xFFu;
  Snap.DpLinkStatus[2] = 0x7Fu;        // 低半字节 0xF，bit0 的通道对齐仍为 1
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  Check(Ni.DisplayLinkState == 2u,
        "target 2 DP lane status 0xF per channel (reserved bit3 set): link state stable");

  // ---- 5. 侵入读法：就绪、扫描三态、帧内容、欠载、带宽三态 ----
  // 目标 0 接上、EDID 有效、出图、两个图层、int_raw 0x000002af（板上读数，bit4 为 0）、链路上限 340 000（VSDB）。
  DiagSnapHdmi(&Snap, 0u);
  Snap.EnabledLayers = 2u;
  Snap.IntRaw = 0x000002AFu;
  memset(&In, 0xA5, sizeof(In));
  In.VidPnTargetId = 0u;
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.VidPnTargetId == 0u && In.MonitorState == 1u && In.DisplayScanoutState == 2u &&
            In.DisplayErrorState == 1u && In.DisplayBandwidth == 1u &&
            In.DisplayBufferContent.ScanoutBufferCrc == 4u && In.DisplayBufferContent.MinPixelValue == 0 &&
            In.DisplayBufferContent.MaxPixelValue == 0 && In.ReturnSubStatus == 0u,
        "target 0 board int_raw 0x000002af: monitor ready, scanout active, no error, bandwidth sufficient");
  // EDID 无效 → NOT_READY。
  Snap.EdidValid = 0u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 2u && In.ReturnSubStatus == 0u,
        "target 0 without a valid EDID: monitor not ready (HDMI sinks have no readable power state)");
  // 扫描三态：口关停、没出图 → DISABLED；出图但只有背景色 → ACTIVE_BLACK。
  DiagSnapHdmi(&Snap, 1u);
  Snap.PortPowerOff = 1u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayScanoutState == 1u, "target 1 port powered off: scanout disabled");
  Snap.PortPowerOff = 0u;
  Snap.VpLit = 0u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayScanoutState == 1u, "target 1 video port not lit: scanout disabled");
  Snap.VpLit = 1u;
  Snap.EnabledLayers = 0u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayScanoutState == 3u, "target 1 lit with no enabled layer (background only): scanout active-black");
  // int_raw 的 bit4 置上（0x000002bf）→ 扫描欠载；位清掉 → NONE。
  Snap.IntRaw = 0x000002BFu;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayErrorState == 2u, "int_raw bit4 (POST_BUF_EMPTY) set: error state is scanout underflow");
  Snap.IntRaw = 0x000002EFu;           // 板上清 bit6 之后的读数，bit4 仍为 0
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayErrorState == 1u, "board int_raw 0x000002ef (bit4 clear): error state is none");
  // 带宽三态：NO_CAP → UNKNOWN；字符率高于上限 → LINK_BANDWIDTH_LIMITED；不高于 → SUFFICIENT。
  DiagSnapHdmi(&Snap, 1u);
  Snap.LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_NO_CAP;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayBandwidth == 5u, "link max from NO_CAP (no capability block): bandwidth unknown");
  Snap.LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_VSDB;
  Snap.CharRateKhz = 340001u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayBandwidth == 2u, "char rate 340001 kHz above the 340000 kHz link max: bandwidth link limited");
  Snap.CharRateKhz = 340000u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayBandwidth == 1u, "char rate exactly at the link max: bandwidth sufficient");
  // 目标 2：DPCD 0x600 读到 D0 / 读到 2（D3）/ 读失败 / 读到 0（未初始化）。
  DiagSnapDp(&Snap);
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 1u && In.DisplayScanoutState == 2u && In.DisplayBandwidth == 1u &&
            In.ReturnSubStatus == 0u,
        "target 2 DPCD 0x600 reads D0: monitor ready, scanout active, bandwidth sufficient, no sub-status");
  // 目标 2 的出图判据取 DpStreamOn，不看 VpLit（RkgDispVpLit 只接受端口 0/1）：
  // 视频流打开且有一个使能图层 → ACTIVE；视频流关闭 → DISABLED。
  DiagSnapDp(&Snap);
  Snap.VpLit = 0u;
  Snap.DpStreamOn = 1u;
  Snap.EnabledLayers = 1u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayScanoutState == 2u,
        "target 2 DP stream on, VpLit 0, one enabled layer: scanout active");
  Snap.DpStreamOn = 0u;
  Snap.VpLit = 1u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayScanoutState == 1u,
        "target 2 DP stream off with VpLit 1: scanout disabled (VpLit alone does not decide)");
  Snap.DpcdSetPower = 0x02u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 2u && In.ReturnSubStatus == 0u,
        "target 2 DPCD 0x600 reads D3: monitor not ready, no hardware error bit");
  Snap.DpcdSetPower = 0x00u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 2u && In.ReturnSubStatus == 0u,
        "target 2 DPCD 0x600 reads the uninitialized value 0: monitor not ready");
  Snap.DpcdSetPowerValid = 0u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 2u && In.ReturnSubStatus == 0x10u,
        "target 2 DPCD 0x600 read failed: monitor not ready plus ERROR_HARDWARE (0x10)");
  // DP 带宽：训练未做、通道数为 0 → UNKNOWN；要求超出现有通道容量 → LINK_BANDWIDTH_LIMITED。
  DiagSnapDp(&Snap);
  Snap.DpTrained = 0u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayBandwidth == 5u, "target 2 DP never trained: bandwidth unknown");
  DiagSnapDp(&Snap);
  Snap.DpLanes = 0u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayBandwidth == 5u && Ni.DisplayLinkState == 3u,
        "target 2 DP with zero lanes: bandwidth unknown and link state failed");
  DiagSnapDp(&Snap);
  Snap.DpClockKhz = 810000u;           // 810000 kHz × 24 位 / 8 = 2430000 > 2 × 270000
  Snap.DpLanes = 2u;
  Snap.DpRateKhz = 270000u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplayBandwidth == 2u,
        "target 2 DP needs 2430000 kbps at 24 bpp on 2 x 270000 kHz: bandwidth link limited");
  // 没接显示器 / 目标号越界：侵入读法只写子状态与（没接时）不写任何字段。
  DiagSnapDp(&Snap);
  Snap.Connected = 0u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 0xA5A5A5A5u && In.DisplayScanoutState == 0xA5A5A5A5u &&
            In.DisplayBandwidth == 0xA5A5A5A5u && In.ReturnSubStatus == 0x4u,
        "target 2 disconnected: only ReturnSubStatus = 0x4 (MONITOR_NOT_CONNECTED) is written");
  DiagSnapDp(&Snap);
  Snap.Target = 3u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 0xA5A5A5A5u && In.DisplaySampledGamma.Red[0] == 0xA5A5A5A5u &&
            In.DisplayBufferContent.MinPixelValue == (int32_t)0xA5A5A5A5u && In.ReturnSubStatus == 0x40u,
        "intrusive target 3 (out of range): only ReturnSubStatus = 0x40 is written, gamma untouched");
  // 设过伽马与颜色变换：侵入读法按快照里的 1024 项与原矩阵算。
  DiagSnapHdmi(&Snap, 0u);
  for (i = 0u; i < RKG_DISP_GAMMA_LUT_ENTRIES; i++) {
    Snap.Gamma[i] = RkgDispCalcGammaPack(i, i, i);   // 驱动里 LUT 的真实打包形态
  }
  Snap.GammaValid = 1u;
  memset(Snap.Ctm, 0, sizeof(Snap.Ctm));
  Snap.Ctm[0][0] = 65536;
  Snap.Ctm[1][1] = 32768;
  Snap.Ctm[2][2] = -65536;
  Snap.CtmValid = 1u;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.DisplaySampledGamma.Red[0] == 0x00000000u && In.DisplaySampledGamma.Red[1] == 0x3D882209u &&
            In.DisplaySampledGamma.Green[15] == 0x3F800000u && In.DisplaySampledGamma.Blue[8] == 0x3F08A229u &&
            In.DisplaySampledGamma.ColorMatrix[0][0] == 0x3F800000u &&
            In.DisplaySampledGamma.ColorMatrix[1][1] == 0x3F000000u &&
            In.DisplaySampledGamma.ColorMatrix[2][2] == 0xBF800000u,
        "target 0 with a set gamma and CTM: identity samples plus the Q16 matrix as float bits");

  // ---- 6. 真实输入：板上两个口的一组读数（出处见本组开头的注释） ----
  // 第二个口 Pixio 4K60：char_khz 594000、link_max_khz 600000、link_why 2、int_raw 0x000002af。
  DiagSnapHdmi(&Snap, 1u);
  Snap.CharRateKhz = 594000u;
  Snap.LinkMaxKhz = 600000u;
  Snap.LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_FORUM;
  Snap.IntRaw = 0x000002AFu;
  Snap.EnabledLayers = 1u;
  memset(&Ni, 0xA5, sizeof(Ni));
  RkgDispDiagMapNonIntrusive(&Snap, &Ni);
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(Ni.DisplayConnectivity == 2u && Ni.DisplayTopology == 1u && Ni.DisplayLinkState == 1u &&
            Ni.DisplayModeSet == 2u && In.MonitorState == 1u && In.DisplayScanoutState == 2u &&
            In.DisplayErrorState == 1u && In.DisplayBandwidth == 1u && In.ReturnSubStatus == 0u,
        "board port 1 Pixio 4K60 (char 594000, link max 600000, why 2, int_raw 0x000002af): all fields normal");
  // 第一个口 Linkr 1080p60：char_khz 148500、link_max_khz 340000、link_why 0 = NO_CAP、int_raw 0x000002ef。
  DiagSnapHdmi(&Snap, 0u);
  Snap.CharRateKhz = 148500u;
  Snap.LinkMaxKhz = 340000u;
  Snap.LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_NO_CAP;
  Snap.IntRaw = 0x000002EFu;
  memset(&In, 0xA5, sizeof(In));
  RkgDispDiagMapIntrusive(&Snap, &In);
  Check(In.MonitorState == 1u && In.DisplayScanoutState == 2u && In.DisplayErrorState == 1u &&
            In.DisplayBandwidth == 5u && In.ReturnSubStatus == 0u,
        "board port 0 Linkr 1080p60 (char 148500, link max 340000 from NO_CAP, int_raw 0x000002ef): bandwidth unknown");

  // ---- 7. 0xE04 第 2 版块的一段诊断（10 个 u32） ----
  // 段的组成与 driver/dispout_mode.c 的 RkgDispLinkQuery2 同一规则：前四个字段取非侵入读法，后五个取侵入读法，
  // 子状态取两者的按位或。0xE04 那一路不发 AUX（RkgDispDiagCollect 的 NoAux），目标 2 的显示器电源按 DP 视频流
  // 是否打开推算：流已开写 D0、未开写 D3，并置有效位。下面按这三个口径给出快照，核对段里的十项。
  // 目标 0、1 的取值就是上面两段板上读数，段里的十项按同一张字段表算。
  DiagSnapHdmi(&Snap, 1u);
  Snap.CharRateKhz = 594000u;
  Snap.LinkMaxKhz = 600000u;
  Snap.LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_FORUM;
  Snap.IntRaw = 0x000002AFu;
  DiagSectionFromSnap(&Snap, 1u, &Sec);
  Check(Sec.Connectivity == 2u && Sec.Topology == 1u && Sec.LinkState == 1u && Sec.ModeSet == 2u &&
            Sec.MonitorState == 1u && Sec.ScanoutState == 2u && Sec.ErrorState == 1u && Sec.Bandwidth == 1u &&
            Sec.BufferCrc == 4u && Sec.SubStatus == 0u,
        "0xE04 v2 section of port 1 Pixio 4K60: connected/directly/notapplicable/yes, ready/active/none/sufficient, crc unknown");
  DiagSnapHdmi(&Snap, 0u);
  Snap.CharRateKhz = 148500u;
  Snap.LinkMaxKhz = 340000u;
  Snap.LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_NO_CAP;
  Snap.IntRaw = 0x000002EFu;
  DiagSectionFromSnap(&Snap, 1u, &Sec);
  Check(Sec.Connectivity == 2u && Sec.ModeSet == 2u && Sec.ErrorState == 1u && Sec.Bandwidth == 5u &&
            Sec.BufferCrc == 4u && Sec.SubStatus == 0u,
        "0xE04 v2 section of port 0 Linkr 1080p60: connected/yes/none, bandwidth unknown (NO_CAP)");
  // 目标 2 没接：非侵入读法只写连接态，侵入读法只写子状态 MONITOR_NOT_CONNECTED，其余九项为 0（UNINITIALIZED）。
  DiagSnapDp(&Snap);
  Snap.Connected = 0u;
  DiagSectionFromSnap(&Snap, 1u, &Sec);
  Check(Sec.Connectivity == 1u && Sec.Topology == 0u && Sec.MonitorState == 0u && Sec.ScanoutState == 0u &&
            Sec.Bandwidth == 0u && Sec.BufferCrc == 0u && Sec.SubStatus == 0x4u,
        "0xE04 v2 section of target 2 disconnected: only connectivity (NOT_CONNECTED) and substatus 0x4");
  // 目标 2 已接、视频流已开：不发 AUX 的那一路把 SET_POWER 推算成 D0，显示器就绪 READY。
  DiagSnapDp(&Snap);
  Snap.DpcdSetPowerValid = 1u;
  Snap.DpcdSetPower = 0x01u;
  DiagSectionFromSnap(&Snap, 1u, &Sec);
  Check(Sec.Connectivity == 2u && Sec.Topology == 1u && Sec.LinkState == 2u && Sec.ModeSet == 2u &&
            Sec.MonitorState == 1u && Sec.ScanoutState == 2u && Sec.ErrorState == 1u && Sec.Bandwidth == 1u &&
            Sec.BufferCrc == 4u && Sec.SubStatus == 0u,
        "0xE04 v2 section of target 2 with the stream on (SET_POWER derived as D0): ready/active, substatus 0");
  // 目标 2 已接、视频流未开：推算成 D3，显示器没就绪，扫描关停；没有读失败，子状态不加 ERROR_HARDWARE。
  DiagSnapDp(&Snap);
  Snap.DpStreamOn = 0u;
  Snap.DpcdSetPowerValid = 1u;
  Snap.DpcdSetPower = 0x03u;
  DiagSectionFromSnap(&Snap, 1u, &Sec);
  Check(Sec.MonitorState == 2u && Sec.ScanoutState == 1u && Sec.SubStatus == 0u,
        "0xE04 v2 section of target 2 with the stream off (SET_POWER derived as D3): not_ready/disabled, no hardware error");
  // 对比 DDI 那一路：现读 DPCD 0x600 失败时有效位为 0，显示器没就绪并在子状态加 ERROR_HARDWARE（0x10）。
  DiagSnapDp(&Snap);
  Snap.DpcdSetPowerValid = 0u;
  DiagSectionFromSnap(&Snap, 1u, &Sec);
  Check(Sec.MonitorState == 2u && Sec.SubStatus == 0x10u,
        "the DDI path (live DPCD 0x600 read failed) keeps ERROR_HARDWARE 0x10 in the same field");
  // 目标号越界：两个映射函数都只写子状态 VIDPNTARGETID_NOT_FOUND（0x40）。
  DiagSnapHdmi(&Snap, 3u);
  DiagSectionFromSnap(&Snap, 1u, &Sec);
  Check(Sec.Connectivity == 0u && Sec.Topology == 0u && Sec.Bandwidth == 0u && Sec.SubStatus == 0x40u,
        "0xE04 v2 section of target 3 (out of range): only substatus 0x40");
  // 硬件不能读（0xE04 的 Regs = FALSE）：段里只取非侵入的四项与子状态，侵入的六项留 0。
  DiagSnapHdmi(&Snap, 1u);
  Snap.CharRateKhz = 594000u;
  Snap.LinkMaxKhz = 600000u;
  Snap.LinkWhy = (uint32_t)RKG_DISP_EDID_LINK_WHY_FORUM;
  DiagSectionFromSnap(&Snap, 0u, &Sec);
  Check(Sec.Connectivity == 2u && Sec.Topology == 1u && Sec.LinkState == 1u && Sec.ModeSet == 2u &&
            Sec.MonitorState == 0u && Sec.ScanoutState == 0u && Sec.ErrorState == 0u && Sec.Bandwidth == 0u &&
            Sec.BufferCrc == 0u && Sec.SubStatus == 0u,
        "0xE04 v2 section with registers unreadable: only the four nonintrusive fields and the substatus");
}

// =====================================================================================================================
// 连接变化队列、两个接口的判定与上报汇口（WDDM 2.2 起的连接变化模型；
// docs/display/monitors/connector-change/ 的 design.md 与 testing.md）
// 输入除设想值之外按开发板实测喂：PortMask 0x7（三个目标都报过），目标 0 接 Pixio、目标 1 接 Linkr、目标 2 没接
// （连接态 1、1、0）；模拟拔掉的次序是目标 0 断开、系统取走、约 19 s 后接上（开发板实测）。
// =====================================================================================================================
void
TestConnChange (void)
{
  RKG_DISP_CCHG_QUEUE Q;
  RKG_DISP_CCHG_ENTRY E;
  uint64_t            Id;
  uint64_t            LastId;
  uint32_t            LastStatus;
  uint32_t            Action;
  uint32_t            Walk;
  uint32_t            Why;
  uint32_t            Have;
  uint32_t            Picked;
  uint32_t            Popped;
  uint32_t            Count0;
  uint64_t            NextId0;
  uint32_t            Ok;
  uint32_t            i;
  uint32_t            Round;
  uint32_t            NoRecord;
  uint32_t            Plat[3];
  uint32_t            PendingMask;
  uint32_t            PendingStatus[RKG_DISP_TGT_COUNT];
  uint32_t            GivenOn;
  uint32_t            Differ;

  Section("DSP-MON connector change queue");

  // ---- 1. 开关与 SetTimings 的挂接结论：只有开关非 0 且 SetTimings 挂着才挂 ---- //
  Check(RkgDispCalcConnChangeHook(0u, 0u) == 0u && RkgDispCalcConnChangeHook(0u, 1u) == 0u &&
            RkgDispCalcConnChangeHook(1u, 0u) == 0u && RkgDispCalcConnChangeHook(1u, 1u) == 1u &&
            RkgDispCalcConnChangeHook(0xFFFFFFFFu, 0u) == 0u && RkgDispCalcConnChangeHook(0xFFFFFFFFu, 1u) == 1u,
        "ConnChange switch 0, 1 and 0xFFFFFFFF against SetTimings hooked or not: only a non-zero switch with "
        "SetTimings hooked hooks the two slots");

  // ---- 2. 空队列：编号从 1 起，出队按编号最小 ---- //
  RkgDispCalcCchgInit(&Q);
  Ok = (Q.Count == 0u && Q.NextId == 1u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgPush(&Q, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id) ==
                 RKG_DISP_CCHG_OK &&
         Id == 1u)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id) ==
                 RKG_DISP_CCHG_OK &&
         Id == 2u)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgPush(&Q, 2u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_DP_EXTERNAL, &Id) ==
                 RKG_DISP_CCHG_OK &&
         Id == 3u)
            ? 1u
            : 0u;
  Check(Ok != 0u && Q.Count == 3u, "empty queue: target 1 connected, target 0 disconnected and target 2 connected "
                                   "get ids 1, 2, 3");
  Ok = (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 1u && E.Target == 1u &&
        E.Status == RKG_DISP_CCHG_ST_MON_CONNECTED && E.LinkTargetType == RKG_DISP_CCHG_VOT_HDMI)
           ? 1u
           : 0u;
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 2u && E.Target == 0u &&
         E.Status == RKG_DISP_CCHG_ST_MON_DISCONNECTED)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 3u && E.Target == 2u &&
         E.LinkTargetType == RKG_DISP_CCHG_VOT_DP_EXTERNAL)
            ? 1u
            : 0u;
  Check(Ok != 0u && RkgDispCalcCchgPop(&Q, &E) == 0u && Q.Count == 0u,
        "the three entries come out as 1, 2, 3 and the next pop reports an empty queue");

  // ---- 3. 合并：同一目标同一类只留最新一条，新的排到队尾 ---- //
  // 目标 0 连续入队 8、10、8（都未取走），中间夹一条目标 1 的 10。
  RkgDispCalcCchgInit(&Q);
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);   // 编号 1
  (VOID)RkgDispCalcCchgPush(&Q, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);      // 编号 2
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);      // 3，替掉 1
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);   // 4，替掉 3
  Ok = (Q.Count == 2u && RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 2u && E.Target == 1u &&
        RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 4u && E.Target == 0u &&
        E.Status == RKG_DISP_CCHG_ST_MON_DISCONNECTED)
           ? 1u
           : 0u;
  Have = (uint32_t)RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId);
  Check(Ok != 0u && Q.Count == 0u && Have != 0u && LastStatus == RKG_DISP_CCHG_ST_MON_DISCONNECTED && LastId == 4u,
        "merging: 2 of 4 pushes are pending (target 1 id 2 first, target 0 id 4 second); target 0's last display "
        "state is disconnected(8) with id 4");

  // ---- 4. 两类分开：显示器类与链路配置类各留一条，不跨类合并 ---- //
  RkgDispCalcCchgInit(&Q);
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_LINK_SUCCEEDED, RKG_DISP_CCHG_VOT_HDMI, &Id);
  Ok = (Q.Count == 2u && RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId) != 0u &&
        LastStatus == RKG_DISP_CCHG_ST_MON_CONNECTED && LastId == 1u)
           ? 1u
           : 0u;
  Ok &= (RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId) != 0u &&
         LastStatus == RKG_DISP_CCHG_ST_LINK_SUCCEEDED && LastId == 2u)
            ? 1u
            : 0u;
  Check(Ok != 0u, "target 0 with a display state then a link state keeps both: the two classes are not merged and "
                  "each has its own last entry");

  // ---- 5. 最坏顺序：3 个目标 × 两类交替入队 100 次不取 ---- //
  RkgDispCalcCchgInit(&Q);
  Ok = 1u;
  for (Round = 0u; Round < 100u; Round++) {
    Ok &= (RkgDispCalcCchgPush(&Q, Round % 3u,
                               ((Round % 2u) == 0u) ? RKG_DISP_CCHG_ST_MON_CONNECTED : RKG_DISP_CCHG_ST_LINK_STARTED,
                               RKG_DISP_CCHG_VOT_HDMI, &Id) == RKG_DISP_CCHG_OK)
              ? 1u
              : 0u;
    Ok &= (Id == (uint64_t)Round + 1u) ? 1u : 0u;                 // 编号 1～100 单调
    Ok &= (Q.Count <= 6u) ? 1u : 0u;                               // 从不回"满"，待取不超过 6 条
  }
  Check(Ok != 0u && Q.Count == 6u && Q.NextId == 101u,
        "worst order (3 targets, 2 classes, 100 pushes without a pop): never full, at most 6 pending, ids 1 to 100 "
        "in order");

  // ---- 6. 非法输入：拒绝码、队列不变、编号不增 ---- //
  RkgDispCalcCchgInit(&Q);
  (VOID)RkgDispCalcCchgPush(&Q, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);
  Count0 = Q.Count;
  NextId0 = Q.NextId;
  Ok = (RkgDispCalcCchgPush(&Q, 3u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id) ==
        RKG_DISP_CCHG_REJ_TARGET)
           ? 1u
           : 0u;
  Ok &= (RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_UNINITIALIZED, RKG_DISP_CCHG_VOT_HDMI, &Id) ==
         RKG_DISP_CCHG_REJ_STATUS)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgPush(&Q, 0u, 5u, RKG_DISP_CCHG_VOT_HDMI, &Id) == RKG_DISP_CCHG_REJ_STATUS) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgPush(&Q, 0u, 15u, RKG_DISP_CCHG_VOT_HDMI, &Id) == RKG_DISP_CCHG_REJ_STATUS) ? 1u : 0u;
  Ok &= (Q.Count == Count0 && Q.NextId == NextId0) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgPush(&Q, 2u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RKG_DISP_CCHG_VOT_DP_EXTERNAL, &Id) ==
                 RKG_DISP_CCHG_OK &&
         Id == NextId0)
            ? 1u
            : 0u;
  Check(Ok != 0u, "rejected: target 3 (out of range), status 0 (uninitialized), 5 (TargetStatusConnected) and 15 "
                  "(outside the enum) leave the queue and the counter alone; the next valid push gets the same id");

  // ---- 7. 探测控制的判定次序 ---- //
  // 类型 0（未初始化）、5（枚举外，SDK 的 DXGK_DISPLAYDETECTCONTROLTYPE 只有 0～4）与 0xF 都被拒；1～4 按通知开关与
  // 目标号判。
  Ok = 1u;
  for (i = 0u; i < 3u; i++) {
    uint32_t T = (i == 0u) ? 0u : ((i == 1u) ? 5u : 0xFu);

    Ok &= (RkgDispCalcCchgDetect(T, 0u, 1u, 0x7u, &Action, &Walk, &Why) != 0u &&
           Action == RKG_DISP_CCHG_DETECT_NONE && Why == RKG_DISP_CCHG_WHY_TYPE)
              ? 1u
              : 0u;
  }
  Check(Ok != 0u, "detect control types 0 (uninitialized), 5 (outside the enum) and 0xF are rejected as a bad type");

  Ok = (RkgDispCalcCchgDetect(RKG_DISP_CCHG_DDCT_ENABLEHPD, 0xFFFFFFu, 0u, 0x7u, &Action, &Walk, &Why) == 0u &&
        Action == RKG_DISP_CCHG_DETECT_ENABLE && Walk == 1u)
           ? 1u
           : 0u;
  Ok &= (RkgDispCalcCchgDetect(RKG_DISP_CCHG_DDCT_DISABLEHPD, 0xFFFFFFu, 1u, 0x7u, &Action, &Walk, &Why) == 0u &&
         Action == RKG_DISP_CCHG_DETECT_DISABLE && Walk == 0u)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgDetect(RKG_DISP_CCHG_DDCT_POLLALL, 0u, 0u, 0x7u, &Action, &Walk, &Why) != 0u &&
         Why == RKG_DISP_CCHG_WHY_POLL_OFF)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgDetect(RKG_DISP_CCHG_DDCT_POLLONE, 1u, 0u, 0x7u, &Action, &Walk, &Why) != 0u &&
         Why == RKG_DISP_CCHG_WHY_POLL_OFF)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgDetect(RKG_DISP_CCHG_DDCT_POLLONE, 1u, 1u, 0x7u, &Action, &Walk, &Why) == 0u &&
         Action == RKG_DISP_CCHG_DETECT_POLL)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgDetect(RKG_DISP_CCHG_DDCT_POLLONE, 3u, 1u, 0x7u, &Action, &Walk, &Why) != 0u &&
         Why == RKG_DISP_CCHG_WHY_POLL_TARGET)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgDetect(RKG_DISP_CCHG_DDCT_POLLALL, 0u, 1u, 0x7u, &Action, &Walk, &Why) == 0u &&
         Action == RKG_DISP_CCHG_DETECT_POLL)
            ? 1u
            : 0u;
  Check(Ok != 0u, "detect control: ENABLEHPD opens and walks, DISABLEHPD closes, a poll while the notifications are "
                  "off is rejected, POLLONE target 1 polls and target 3 is rejected");

  // ---- 8. 首次 ENABLEHPD：三个目标按开发板实测的连接态各入队一条 ---- //
  // 开发板实测：目标 0 接 Pixio（1）、目标 1 接 Linkr（1）、目标 2 没接（0），PortMask 0x7。
  Plat[0] = 1u;
  Plat[1] = 1u;
  Plat[2] = 0u;
  RkgDispCalcCchgInit(&Q);
  Ok = 1u;
  for (i = 0u; i < RKG_DISP_TGT_COUNT; i++) {
    uint32_t Status = RkgDispCalcCchgMonStatus(Plat[i]);

    Have = (uint32_t)RkgDispCalcCchgLast(&Q, i, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId);
    Ok &= (RkgDispCalcCchgNeedsQueue(Have, LastStatus, Status) != 0u) ? 1u : 0u;
    Ok &= (RkgDispCalcCchgPush(&Q, i, Status, RkgDispCalcCchgLinkType(i), &Id) == RKG_DISP_CCHG_OK) ? 1u : 0u;
    Ok &= (Id == (uint64_t)i + 1u) ? 1u : 0u;
  }
  Ok &= (Q.Count == 3u && Q.Entry[0].Status == RKG_DISP_CCHG_ST_MON_CONNECTED &&
         Q.Entry[1].Status == RKG_DISP_CCHG_ST_MON_CONNECTED &&
         Q.Entry[2].Status == RKG_DISP_CCHG_ST_MON_DISCONNECTED &&
         Q.Entry[2].LinkTargetType == RKG_DISP_CCHG_VOT_DP_EXTERNAL)
            ? 1u
            : 0u;
  Check(Ok != 0u, "first ENABLEHPD with the board states (1, 1, 0): 3 changes queued as 10, 10, 8 with ids 1 to 3, "
                  "so one notification is due");

  // ---- 9. 关闭期间的上报不入队，下一次 ENABLEHPD 只补报变了的 ---- //
  // 开发板实测的次序：关闭通知之后目标 1 断开再接上（最终仍是接上）、目标 0 断开。
  Ok = (RkgDispCalcCchgIndicate(1u, 0u, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RkgDispCalcCchgMonStatus(0u)) ==
        RKG_DISP_CCHG_ACT_PENDING)
           ? 1u
           : 0u;
  Ok &= (RkgDispCalcCchgIndicate(1u, 0u, 1u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RkgDispCalcCchgMonStatus(1u)) ==
         RKG_DISP_CCHG_ACT_PENDING)
            ? 1u
            : 0u;
  Ok &= (Q.Count == 3u) ? 1u : 0u;                                // 关闭期间一条都不入队
  Ok &= (RkgDispCalcCchgIndicate(1u, 1u, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RkgDispCalcCchgMonStatus(Plat[1])) ==
         RKG_DISP_CCHG_ACT_SAME)
            ? 1u
            : 0u;                                                 // 目标 1 最终仍接上：与最后给出的一样，不报
  Ok &= (RkgDispCalcCchgIndicate(1u, 1u, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RkgDispCalcCchgMonStatus(0u)) ==
         RKG_DISP_CCHG_ACT_QUEUE)
            ? 1u
            : 0u;
  // 目标 0 还有一条待取的 10（首次启用时入队的那条），新的一条把它替掉：待取仍是 3 条，编号前进到 4。
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RkgDispCalcCchgMonStatus(0u), RkgDispCalcCchgLinkType(0u), &Id);
  Ok &= (Id == 4u && Q.Count == 3u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 2u && E.Target == 1u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 3u && E.Target == 2u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 4u && E.Target == 0u &&
         E.Status == RKG_DISP_CCHG_ST_MON_DISCONNECTED)
            ? 1u
            : 0u;
  Check(Ok != 0u, "reports while the notifications are off are kept as pending (nothing queued); the next ENABLEHPD "
                  "queues only target 0's disconnected(8), target 1 ends where it was");

  // ---- 10. 待报状态优先于锁外采样：ENABLEHPD 采样之后、取锁之前的一次翻转不丢 ---- //
  // 竞态：ENABLEHPD 在锁外读完目标 0 的连接态（仍是 10）之后、取到 CchgLock 之前，热插拔线程完成一次翻转（目标 0
  // 断开）；通知还关着，那一路只置了待报位并把状态记成 8。启用时按待报位取 8，这次翻转才不会丢到下一次插拔。
  Ok = (RkgDispCalcCchgEnablePick(1u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RKG_DISP_CCHG_ST_MON_CONNECTED) ==
        RKG_DISP_CCHG_ST_MON_DISCONNECTED)
           ? 1u
           : 0u;                                                   // 待报位已置、待报状态 8、采样值 10 → 8
  Ok &= (RkgDispCalcCchgEnablePick(0u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RKG_DISP_CCHG_ST_MON_CONNECTED) ==
         RKG_DISP_CCHG_ST_MON_CONNECTED)
            ? 1u
            : 0u;                                                  // 没有待报位：用采样值 10
  Ok &= (RkgDispCalcCchgEnablePick(0x2u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_ST_MON_DISCONNECTED) ==
         RKG_DISP_CCHG_ST_MON_CONNECTED)
            ? 1u
            : 0u;                                                  // 待报位只看是否非 0：传 2 也算已置，取待报的 10
  Check(Ok != 0u, "ENABLEHPD status pick: a set pending bit (status 8) wins over a stale sample of 10, an unset bit "
                  "takes the sample, and the bit's value is not the status");

  // 同一条竞态走完整一段：目标 0 最后给出的显示器状态是 10（编号 1），关闭期间的一次断开只置了待报位，启用时采样
  // 仍是 10。按待报状态入队 8（编号 2），该目标的待报位在处理之后清掉。
  RkgDispCalcCchgInit(&Q);
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);   // 编号 1
  PendingMask = 0u;
  PendingStatus[0] = RKG_DISP_CCHG_ST_MON_CONNECTED;
  Ok = (RkgDispCalcCchgIndicate(1u, 0u, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_ST_MON_DISCONNECTED) ==
        RKG_DISP_CCHG_ACT_PENDING)
           ? 1u
           : 0u;
  PendingMask |= 1u;                                               // 关闭期间那一路只置待报位、记状态，不入队
  PendingStatus[0] = RKG_DISP_CCHG_ST_MON_DISCONNECTED;
  Ok &= (Q.Count == 1u) ? 1u : 0u;
  Picked = RkgDispCalcCchgEnablePick(((PendingMask & 1u) != 0u) ? 1u : 0u, PendingStatus[0],
                                     RkgDispCalcCchgMonStatus(Plat[0]));   // 采样值是过期的 10
  PendingMask &= ~1u;
  Have = (uint32_t)RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId);
  Ok &= (Picked == RKG_DISP_CCHG_ST_MON_DISCONNECTED && Have != 0u &&
         LastStatus == RKG_DISP_CCHG_ST_MON_CONNECTED &&
         RkgDispCalcCchgNeedsQueue(Have, LastStatus, Picked) != 0u)
            ? 1u
            : 0u;
  // 目标 0 的那条 10（编号 1）还没被取走：新的一条按合并规则把它替掉，待取仍是 1 条。
  Ok &= (RkgDispCalcCchgPush(&Q, 0u, Picked, RkgDispCalcCchgLinkType(0u), &Id) == RKG_DISP_CCHG_OK && Id == 2u &&
         Q.Count == 1u && PendingMask == 0u)
            ? 1u
            : 0u;
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 2u && E.Target == 0u &&
         E.Status == RKG_DISP_CCHG_ST_MON_DISCONNECTED && RkgDispCalcCchgPop(&Q, &E) == 0u)
            ? 1u
            : 0u;
  Check(Ok != 0u, "a flip between the sample and the lock (pending 8, sample still 10) is queued as 8 with id 2 and "
                  "replaces the earlier 10 (id 1) that was still pending; the pending bit is cleared afterwards");

  // ---- 11. 开发板实测的模拟拔掉次序：断开、取走、约 19 s 后接上 ---- //
  RkgDispCalcCchgInit(&Q);
  Ok = 1u;
  Ok &= (RkgDispCalcCchgIndicate(1u, 1u, 0u, 0u, RkgDispCalcCchgMonStatus(0u)) == RKG_DISP_CCHG_ACT_QUEUE) ? 1u : 0u;
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RkgDispCalcCchgMonStatus(0u), RkgDispCalcCchgLinkType(0u), &Id);
  Ok &= (Id == 1u && Q.Count == 1u) ? 1u : 0u;                    // 取走之前队列里只有它一条
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 1u && E.Status == RKG_DISP_CCHG_ST_MON_DISCONNECTED) ? 1u : 0u;
  Ok &= (Q.Count == 0u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgIndicate(1u, 1u, 1u, RKG_DISP_CCHG_ST_MON_DISCONNECTED, RkgDispCalcCchgMonStatus(1u)) ==
         RKG_DISP_CCHG_ACT_QUEUE)
            ? 1u
            : 0u;
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RkgDispCalcCchgMonStatus(1u), RkgDispCalcCchgLinkType(0u), &Id);
  Ok &= (Id == 2u && Q.Count == 1u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 2u && E.Status == RKG_DISP_CCHG_ST_MON_CONNECTED) ? 1u : 0u;
  Check(Ok != 0u, "board unplug order (target 0 down, taken by the OS, up again later): disconnected(8) id 1 then "
                  "connected(10) id 2, each the only entry before it is taken");

  // ---- 12. 接口没挂（开关 0）：汇口走子设备状态回调，队列不动 ---- //
  RkgDispCalcCchgInit(&Q);
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &Id);
  Count0 = Q.Count;
  Ok = (RkgDispCalcCchgIndicate(0u, 1u, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_ST_MON_DISCONNECTED) ==
        RKG_DISP_CCHG_ACT_CHILD)
           ? 1u
           : 0u;
  Ok &= (RkgDispCalcCchgIndicate(0u, 0u, 0u, 0u, RKG_DISP_CCHG_ST_MON_CONNECTED) == RKG_DISP_CCHG_ACT_CHILD) ? 1u : 0u;
  Ok &= (Q.Count == Count0) ? 1u : 0u;
  Check(Ok != 0u, "interface not hooked (ConnChange 0 or SetTimings 0): the hub takes the child status callback path "
                  "and the queue is untouched");

  // ---- 13. 接口类型与状态名 ---- //
  Ok = (RkgDispCalcCchgLinkType(0u) == RKG_DISP_CCHG_VOT_HDMI &&
        RkgDispCalcCchgLinkType(1u) == RKG_DISP_CCHG_VOT_HDMI &&
        RkgDispCalcCchgLinkType(2u) == RKG_DISP_CCHG_VOT_DP_EXTERNAL && RkgDispCalcCchgLinkType(3u) == 0u) ? 1u : 0u;
  Check(Ok != 0u, "interface types follow QueryChildRelations: uid 0 and 1 are VOT_HDMI(5), uid 2 is "
                  "VOT_DISPLAYPORT_EXTERNAL(10)");

  Ok = (strcmp(RkgDispCalcCchgStatusName(RKG_DISP_CCHG_ST_MON_DISCONNECTED), "MonitorStatusDisconnected") == 0 &&
        strcmp(RkgDispCalcCchgStatusName(RKG_DISP_CCHG_ST_MON_CONNECTED), "MonitorStatusConnected") == 0 &&
        strcmp(RkgDispCalcCchgStatusName(RKG_DISP_CCHG_ST_LINK_FAILED), "LinkConfigurationFailed") == 0 &&
        strcmp(RkgDispCalcCchgStatusName(5u), "TargetStatusConnected") == 0 &&
        strcmp(RkgDispCalcCchgStatusName(RKG_DISP_CCHG_ST_UNINITIALIZED), "ConnectionStatusUninitialized") == 0 &&
        strcmp(RkgDispCalcCchgStatusName(15u), "unknown") == 0)
           ? 1u
           : 0u;
  Check(Ok != 0u, "status names follow the SDK enum: 8, 10, 13, 5, 0 and 15");

  Ok = (RkgDispCalcCchgNeedsQueue(0u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_ST_MON_CONNECTED) == 1u &&
        RkgDispCalcCchgNeedsQueue(1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_ST_MON_CONNECTED) == 0u &&
        RkgDispCalcCchgNeedsQueue(1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_ST_MON_DISCONNECTED) == 1u)
           ? 1u
           : 0u;
  Check(Ok != 0u, "needs-queue: a target never queued always goes in, a repeated state does not");

  // 出队不改每目标的记录：设置时序的输出（T3）要按它复用链路状态的编号。
  RkgDispCalcCchgInit(&Q);
  (VOID)RkgDispCalcCchgPush(&Q, 0u, RKG_DISP_CCHG_ST_LINK_FAILED, RKG_DISP_CCHG_VOT_HDMI, &Id);
  Popped = RkgDispCalcCchgPop(&Q, &E);
  NoRecord = (uint32_t)RkgDispCalcCchgLast(&Q, 1u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId);
  Have = (uint32_t)RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId);
  Check(Popped == 1u && Q.Count == 0u && Have != 0u && LastStatus == RKG_DISP_CCHG_ST_LINK_FAILED && LastId == 1u &&
            NoRecord == 0u,
        "a popped link state stays in the per-target record (target 0 keeps link 13 with id 1); target 1 has no "
        "record");

  // ---- 14. 系统要求轮询之后那一拍的核对（显示设置里的"检测"落到 POLLALL）：采样后的连接态与最后给出的显示器状态 ---- //
  // 开发板实测的首次启用：PortMask 0x7，连接态 1、1、0，入队 10、10、8 并被系统取走。之后一次检测、连接态没变：
  // 三个目标都与最后给出的相同，给出的"接上"是目标 0 与 1。
  RkgDispCalcCchgInit(&Q);
  for (i = 0u; i < RKG_DISP_TGT_COUNT; i++) {
    (VOID)RkgDispCalcCchgPush(&Q, i, RkgDispCalcCchgMonStatus((0x3u >> i) & 1u), RkgDispCalcCchgLinkType(i), &Id);
  }
  while (RkgDispCalcCchgPop(&Q, &E) != 0u) {
  }
  GivenOn = 0xFFu;
  Differ = RkgDispCalcCchgPollDiff(&Q, 0x7u, 0x3u, &GivenOn);
  Ok = (Differ == 0u && GivenOn == 0x3u) ? 1u : 0u;
  // 目标 0 断开且去抖已满、还没有给出（采样 0x2）：只有目标 0 不同。链路配置类的记录（目标 1 的 0xE）不改判定。
  (VOID)RkgDispCalcCchgLinkId(&Q, 1u, RKG_DISP_CCHG_ST_LINK_SUCCEEDED);
  Differ = RkgDispCalcCchgPollDiff(&Q, 0x7u, 0x2u, &GivenOn);
  Ok &= (Differ == 0x1u && GivenOn == 0x3u) ? 1u : 0u;
  // 采样里有没报过的位（目标 2 不在 PortMask 里时的 0x4）：只看报过的目标。
  Differ = RkgDispCalcCchgPollDiff(&Q, 0x3u, 0x7u, &GivenOn);
  Ok &= (Differ == 0u && GivenOn == 0x3u) ? 1u : 0u;
  Check(Ok != 0u, "poll check after the board's first enable (PortMask 0x7, states 1, 1, 0 given as 10, 10, 8): the "
                  "same sample differs nowhere and reports targets 0 and 1 given as connected; target 0 sampled "
                  "down differs alone; a link record does not count; unreported bits are ignored");

  // 从没给出过显示器状态的目标算不同：空队列（只有一条链路记录）时报过的目标全不同；队列为 NULL 时同样，出参清 0。
  RkgDispCalcCchgInit(&Q);
  (VOID)RkgDispCalcCchgLinkId(&Q, 0u, RKG_DISP_CCHG_ST_LINK_SUCCEEDED);
  GivenOn = 0xFFu;
  Differ = RkgDispCalcCchgPollDiff(&Q, 0x7u, 0x3u, &GivenOn);
  Ok = (Differ == 0x7u && GivenOn == 0u) ? 1u : 0u;
  GivenOn = 0xFFu;
  Differ = RkgDispCalcCchgPollDiff(NULL, 0x3u, 0x3u, &GivenOn);
  Ok &= (Differ == 0x3u && GivenOn == 0u && RkgDispCalcCchgPollDiff(&Q, 0x7u, 0x0u, NULL) == 0x7u) ? 1u : 0u;
  Check(Ok != 0u, "poll check: targets never given a monitor state differ (empty queue with only a link record: "
                  "0x7, none given as connected); a NULL queue makes every reported target differ; the out "
                  "parameter may be NULL");
}

// =====================================================================================================================
// 设置时序的输出借用连接变化的编号（链路状态不入队；docs/display/topology/set-timings/ 的 design.md 与
// docs/display/monitors/connector-change/design.md 的"设置时序的目标状态"）
//
// 输入按开发板实测：两个口都 RGB 8 位、输出色彩空间 0；扩展模式下系统送来两条路径，[0] 目标 1 update 0 active 1、
// [1] 目标 0 update 2 active 1（开发板实测的 `set timings` 行）；提交失败那一次两条路径
// 都报 0xd（开发板实测的 `set timings` 行，`DispTestCommitFail` = 32 即 bit5）。
// =====================================================================================================================

// 一次设置时序调用的输出回填里与编号有关的一段，与 dispout_vidpn.c 的回填循环同一组调用：先按每条路径的更新类型、
// 色彩空间与提交结果算出回填状态，再逐条取号——接口挂着时按 RkgDispCalcCchgLinkId 取（同一目标状态相同的抄编号，
// 不同的取新号），没挂时给常量（`driver/dispout_scan_k.h` 的 RKG_DISP_SET_TIMING_CONN_ID；主机单测不含内核头，按同一个值
// 写）。单测不模拟 CchgLock，两次调用之间不插别的入队。
static void
SetTimingLinkFill (RKG_DISP_CCHG_QUEUE *Q, uint32_t Hooked, const uint32_t *Target, const uint32_t *Update,
                   const uint32_t *Unsup, uint32_t CommitOk, uint32_t N, uint32_t *Status, uint64_t *Id)
{
  uint32_t i;

  for (i = 0; i < N; i++) {
    Status[i] = RkgDispCalcSetTimingLinkStatus(Update[i], Unsup[i], CommitOk);
  }
  for (i = 0; i < N; i++) {
    Id[i] = (Hooked != 0u) ? RkgDispCalcCchgLinkId(Q, Target[i], Status[i]) : 1u;
  }
}

void
TestSetTimingConnId (void)
{
  RKG_DISP_CCHG_QUEUE Q;
  RKG_DISP_CCHG_ENTRY E;
  uint64_t            LastId;
  uint64_t            Id[2];
  uint64_t            Id2[2];
  uint32_t            LastStatus;
  uint32_t            Status[2];
  uint32_t            Status2[2];
  uint32_t            NewStat;
  uint32_t            Ok;
  // 接口没挂时 TargetState.ConnectionChangeId 的常量（`driver/dispout_scan_k.h` 的 RKG_DISP_SET_TIMING_CONN_ID；主机单测
  // 不含内核头，按同一个值写）。
  const uint64_t      ConnId = 1u;
  // 开发板实测的设置时序输入：目标 1 在前（源 1 接目标 1），目标 0 的更新类型是 2（新增它的路径）。
  const uint32_t      Tg[2] = { 1u, 0u };
  const uint32_t      Up[2] = { 0u, 2u };
  const uint32_t      Unsup0[2] = { 0u, 0u };

  Section("DSP-MON set timings connection change id");

  // ---- 1. 开发板实测的输入，接口挂着，两个目标此前没有链路状态：各取一个新编号，不入队 ---- //
  RkgDispCalcCchgInit(&Q);
  SetTimingLinkFill(&Q, 1u, Tg, Up, Unsup0, 1u, 2u, Status, Id);
  Ok = (Status[0] == RKG_DISP_SET_TIMING_LINK_OK && Status[1] == RKG_DISP_SET_TIMING_LINK_OK) ? 1u : 0u;
  Ok &= (Id[0] == 1u && Id[1] == 2u) ? 1u : 0u;              // 编号按路径顺序取：路径 0 是目标 1
  Ok &= (Q.Count == 0u && Q.NextId == 3u) ? 1u : 0u;          // 一条都没入队，计数器走到 3
  Check(Ok != 0u, "board input (2 paths, targets 1 then 0, both 0xE), nothing recorded before: ids 1 and 2 in path "
                  "order, nothing queued, the counter is at 3");

  // ---- 2. 同一输入再调一次：两条路径抄上一次的编号，不取新号 ---- //
  RtlZeroMemory(Id2, sizeof(Id2));
  SetTimingLinkFill(&Q, 1u, Tg, Up, Unsup0, 1u, 2u, Status2, Id2);
  Ok = (Id2[0] == 1u && Id2[1] == 2u && Q.NextId == 3u && Q.Count == 0u) ? 1u : 0u;
  Check(Ok != 0u, "the same call again: both paths reuse ids 1 and 2, no new id is taken, nothing is queued");

  // ---- 3. 提交失败那一次（开发板实测，两条路径都报 0xd）：状态变了的两条都取新号 ---- //
  SetTimingLinkFill(&Q, 1u, Tg, Up, Unsup0, 0u, 2u, Status, Id);
  Ok = (Status[0] == RKG_DISP_SET_TIMING_LINK_FAILED && Status[1] == RKG_DISP_SET_TIMING_LINK_FAILED) ? 1u : 0u;
  Ok &= (Id[0] == 3u && Id[1] == 4u && Q.NextId == 5u && Q.Count == 0u) ? 1u : 0u;
  Check(Ok != 0u, "board commit-failure call (both paths 0xD after two 0xE): both take new ids 3 and 4, the counter "
                  "moves to 5, nothing is queued");

  SetTimingLinkFill(&Q, 1u, Tg, Up, Unsup0, 0u, 2u, Status2, Id2);
  Ok = (Id2[0] == 3u && Id2[1] == 4u && Q.NextId == 5u) ? 1u : 0u;
  Check(Ok != 0u, "the same failure again: both paths reuse ids 3 and 4");

  // ---- 4. 第一个口上电两次失败那次调用（DispTestCommitFail 0x20，目标 0 报 0xD）：目标 0 取新编号、目标 1 抄 ---- //
  RkgDispCalcCchgInit(&Q);
  SetTimingLinkFill(&Q, 1u, Tg, Up, Unsup0, 1u, 2u, Status, Id);        // 先有一次成功：目标 1 得 1、目标 0 得 2
  Ok = (Id[0] == 1u && Id[1] == 2u) ? 1u : 0u;
  SetTimingLinkFill(&Q, 1u, Tg, Up, Unsup0, 1u, 2u, Status2, Id2);      // 回填时两条都是 0xE，都抄上一次
  Ok &= (Id2[0] == 1u && Id2[1] == 2u) ? 1u : 0u;
  // 端口 0 的唤醒两次都失败：回填之后把这条路径的状态置为 0xD，记录跟着写成本次给出的状态与本路径的编号。
  NewStat = RkgDispCalcSetTimingPathStatus(Up[1], 0u, 1u, 1u);
  Ok &= (NewStat == RKG_DISP_SET_TIMING_LINK_FAILED) ? 1u : 0u;
  RkgDispCalcCchgLinkSet(&Q, Tg[1], NewStat, Id2[1]);
  Ok &= (RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId) != 0u &&
         LastStatus == RKG_DISP_SET_TIMING_LINK_FAILED && LastId == 2u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgLast(&Q, 1u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId) != 0u &&
         LastStatus == RKG_DISP_SET_TIMING_LINK_OK && LastId == 1u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId) == 0u &&
         RkgDispCalcCchgLast(&Q, 1u, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId) == 0u) ? 1u : 0u;
  Ok &= (Q.Count == 0u && Q.NextId == 3u) ? 1u : 0u;
  Check(Ok != 0u, "port 0 wake-up failure (DispTestCommitFail bit5): the path's status becomes 0xD in the output and "
                  "in the target's record with the id that path used (2), the other target keeps 0xE with id 1, no "
                  "monitor record is written, nothing is queued");

  // 下一次同一输入：目标 0 的记录是 0xD，回填的 0xE 与它不同，取新号；目标 1 抄编号。
  SetTimingLinkFill(&Q, 1u, Tg, Up, Unsup0, 1u, 2u, Status, Id);
  Ok = (Id[0] == 1u && Id[1] == 3u && Q.NextId == 4u) ? 1u : 0u;
  Check(Ok != 0u, "the next successful call: target 1 still copies id 1, target 0 takes id 3 because its record "
                  "says 0xD");

  // ---- 5. 路径被移除（更新类型 3）：只能报 0xE，与上一次相同时抄编号 ---- //
  RkgDispCalcCchgInit(&Q);
  {
    const uint32_t Up0[1] = { 0u };
    const uint32_t Up3[1] = { 3u };
    const uint32_t Tg0[1] = { 0u };
    const uint32_t Un0[1] = { 0u };
    uint32_t       S1[1];
    uint64_t       I1[1];

    SetTimingLinkFill(&Q, 1u, Tg0, Up0, Un0, 1u, 1u, S1, I1);
    Ok = (S1[0] == RKG_DISP_SET_TIMING_LINK_OK && I1[0] == 1u) ? 1u : 0u;
    SetTimingLinkFill(&Q, 1u, Tg0, Up3, Un0, 0u, 1u, S1, I1);   // 移除：提交失败也报 0xE
    Ok &= (S1[0] == RKG_DISP_SET_TIMING_LINK_OK && I1[0] == 1u) ? 1u : 0u;
    SetTimingLinkFill(&Q, 1u, Tg0, Up3, Un0, 0u, 1u, S1, I1);
    Ok &= (S1[0] == RKG_DISP_SET_TIMING_LINK_OK && I1[0] == 1u && Q.NextId == 2u && Q.Count == 0u) ? 1u : 0u;
  }
  Check(Ok != 0u, "a removed path (update 3) reports 0xE even when the commit failed and copies the id of the "
                  "earlier 0xE; a second removal copies it again");

  // ---- 6. 接口没挂：编号恒为常量 1，队列一次都不用 ---- //
  RkgDispCalcCchgInit(&Q);
  SetTimingLinkFill(&Q, 0u, Tg, Up, Unsup0, 1u, 2u, Status, Id);
  Ok = (Id[0] == ConnId && Id[1] == ConnId) ? 1u : 0u;
  SetTimingLinkFill(&Q, 0u, Tg, Up, Unsup0, 0u, 2u, Status2, Id2);
  Ok &= (Id2[0] == ConnId && Id2[1] == ConnId) ? 1u : 0u;
  Ok &= (Q.Count == 0u && Q.NextId == 1u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId) == 0u &&
         RkgDispCalcCchgLast(&Q, 1u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId) == 0u) ? 1u : 0u;
  Check(Ok != 0u, "interface not hooked: both paths get the constant id 1 for 0xE and 0xD alike, no record is "
                  "written and the queue is untouched");

  // ---- 7. 与显示器类共用同一个计数器，链路状态不入队 ---- //
  RkgDispCalcCchgInit(&Q);
  {
    const uint32_t Tg0[1] = { 0u };
    const uint32_t Un0[1] = { 0u };
    const uint32_t Up0[1] = { 0u };
    uint32_t       S1[1];
    uint64_t       I1[1];

    (VOID)RkgDispCalcCchgPush(&Q, 1u, RKG_DISP_CCHG_ST_MON_CONNECTED, RKG_DISP_CCHG_VOT_HDMI, &LastId);
    Ok = (LastId == 1u && Q.Count == 1u) ? 1u : 0u;
    SetTimingLinkFill(&Q, 1u, Tg0, Up0, Un0, 1u, 1u, S1, I1);
    Ok &= (I1[0] == 2u && Q.Count == 1u && Q.NextId == 3u) ? 1u : 0u;
    Ok &= (RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId) != 0u &&
           LastStatus == RKG_DISP_CCHG_ST_LINK_SUCCEEDED && LastId == 2u) ? 1u : 0u;
    Ok &= (RkgDispCalcCchgPop(&Q, &E) != 0u && E.Id == 1u && E.Target == 1u &&
           E.Status == RKG_DISP_CCHG_ST_MON_CONNECTED && RkgDispCalcCchgPop(&Q, &E) == 0u) ? 1u : 0u;
  }
  Check(Ok != 0u, "the link id comes from the same counter as the display changes (a queued display change took 1, "
                  "the link state takes 2) and the link state itself is not queued: only the display change is "
                  "taken out");

  // ---- 8. 非法输入：目标号越界、状态不在链路配置类、编号为 0 ---- //
  RkgDispCalcCchgInit(&Q);
  Ok = (RkgDispCalcCchgLinkId(&Q, 3u, RKG_DISP_CCHG_ST_LINK_SUCCEEDED) == 0u && Q.NextId == 1u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgLinkId(&Q, 0u, RKG_DISP_CCHG_ST_MON_CONNECTED) == 0u && Q.NextId == 1u) ? 1u : 0u;
  Ok &= (RkgDispCalcCchgLinkId(NULL, 0u, RKG_DISP_CCHG_ST_LINK_SUCCEEDED) == 0u) ? 1u : 0u;
  RkgDispCalcCchgLinkSet(&Q, 0u, RKG_DISP_CCHG_ST_LINK_FAILED, 0u);
  RkgDispCalcCchgLinkSet(&Q, 3u, RKG_DISP_CCHG_ST_LINK_FAILED, 5u);
  Ok &= (RkgDispCalcCchgLast(&Q, 0u, RKG_DISP_CCHG_CLASS_LINK, &LastStatus, &LastId) == 0u) ? 1u : 0u;
  Check(Ok != 0u, "out-of-range target, a display-class status and a NULL queue give 0 without moving the counter; "
                  "a record update with id 0 or a bad target writes nothing");
}
