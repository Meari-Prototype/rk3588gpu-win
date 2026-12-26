// mpo_pool.c：hosttest_mpo 的用例之一，覆盖图层池——池规划与层序、目标 2 进出拓扑时的混合槽划分与两笔怎么
//   生效、每源能力与缺省值、池按哪两笔算（DSP-MPO-POOL pool/order/slots/apply/pool regs，DSP-MPO-CHECK
//   caps/defaults）。
// 各节的说明见 test/hosttest_mpo.c 开头。本文件单独编译，同 test/hosttest_mpo.c、其余 test/disp/mpo_*.c 与
//   driver\dispout_mpo_calc.c、driver\dispout_calc.c 链接成 hosttest_mpo.exe（test/run-disp.ps1 第 4 节）；节的先后由
//   hosttest_mpo.c 的 main 决定。跨文件共用的板上读数宏、影子寄存器夹具与各节入口在 hosttest_mpo.h 声明；只在本文件
//   用到的辅助保持 static。
// 文档：DSP-MPO
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_mpo.h"

// =====================================================================================================================
// DSP-MPO-POOL pool：图层池规划
// =====================================================================================================================

// 一格的逐项核对：窗口、块偏移、槽、混合器、总线与两个读通道号。
static void
CheckPoolWin (const char *What, const RKG_DISP_MPO_WIN *W, uint32_t Win, uint32_t Off, uint32_t Slot, uint32_t Mixer,
              uint32_t Bus, uint32_t Y, uint32_t U)
{
  Check(W->Win == Win && W->Off == Off && W->Slot == Slot && W->MixerOff == Mixer && W->Bus == Bus &&
            W->YrgbId == Y && W->UvId == U,
        "%s: window %u at 0x%04X, slot %u, mixer 0x%03X, bus %u, ids 0x%02X/0x%02X (want window %u at 0x%04X, slot %u, "
        "mixer 0x%03X, bus %u, ids 0x%02X/0x%02X)", What, W->Win, W->Off, W->Slot, W->MixerOff, W->Bus, W->YrgbId,
        W->UvId, Win, Off, Slot, Mixer, Bus, Y, U);
}

void
TestMpoPool (void)
{
  RKG_DISP_MPO_POOL_IN In;
  RKG_DISP_MPO_POOL    Pool;
  uint32_t             State;

  Section("DSP-MPO-POOL pool");

  // ---- 配置 1：第一个口缺省（状态 A）：桌面 ESMART2，层 1 CLUSTER3，层 2 CLUSTER2（本口首槽，不经混合器） ----
  memset(&In, 0, sizeof(In));
  In.LayerSel = MPO_LS_A;
  In.PortSel = MPO_PS_A;
  In.Port = RKG_DISP_PORT0;
  In.Mpo = 1u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Reason == RKG_DISP_MPO_R_OK && Pool.Planes == 3u,
        "port 0 default: three planes (%u plane(s), reason %s)", Pool.Planes, RkgDispCalcMpoPoolName(Pool.Reason));
  Check(Pool.Vp == RKG_DISP_VP2 && Pool.FirstSlot == 4u && Pool.LastSlot == 7u,
        "port 0 default: vp %u, slots %u..%u", Pool.Vp, Pool.FirstSlot, Pool.LastSlot);
  CheckPoolWin("port 0 default desktop", &Pool.Desktop, RKG_DISP_WIN_ESMART2, 0x1C00u, 6u, 0x6A0u, 1u, 0x0Cu, 0x0Du);
  CheckPoolWin("port 0 default layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER3, 0x1600u, 5u, 0x690u, 1u, 0x06u, 0x07u);
  CheckPoolWin("port 0 default layer 2", &Pool.Overlay2, RKG_DISP_WIN_CLUSTER2, 0x1400u, 4u, 0u, 1u, 0x02u, 0x03u);
  // 光标在最上面一格（ESMART3），不在任何一张布局里：光标开关不影响平面数
  In.HwCursor = 1u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3,
        "port 0 default with the hardware cursor: still three planes (esmart3 stays the cursor's top slot)");
  In.HwCursor = 0u;

  // ---- 配置 2：第一个口 DeskCluster bit0 换窗之后（记录在 CLUSTER2，层序 0x74563210）：桌面 CLUSTER2 槽 6，
  // 层 1 CLUSTER3 槽 5，层 2 ESMART2 槽 4 ----
  In.DeskCluster = RKG_DISP_DESK_CL_VP0;
  In.DeskWin = RKG_DISP_WIN_CLUSTER2;
  In.LayerSel = MPO_LS_P0_CL2;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Reason == RKG_DISP_MPO_R_OK && Pool.Planes == 3u,
        "port 0 cluster2 desktop: three planes (%u)", Pool.Planes);
  CheckPoolWin("port 0 cluster2 desktop", &Pool.Desktop, RKG_DISP_WIN_CLUSTER2, 0x1400u, 6u, 0x6A0u, 1u, 0x02u, 0x03u);
  CheckPoolWin("port 0 cluster2 layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER3, 0x1600u, 5u, 0x690u, 1u, 0x06u, 0x07u);
  CheckPoolWin("port 0 cluster2 layer 2", &Pool.Overlay2, RKG_DISP_WIN_ESMART2, 0x1C00u, 4u, 0u, 1u, 0x0Cu, 0x0Du);
  In.HwCursor = 1u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u,
        "port 0 cluster2 desktop with the hardware cursor: still three planes");
  In.HwCursor = 0u;
  // 记录在 CLUSTER2 而层序还是状态 A（换窗没写层序）：CLUSTER2 在槽 4、CLUSTER3 在槽 5 高于桌面，整口不可用
  In.LayerSel = MPO_LS_A;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_OVER_ORDER,
        "port 0 cluster2 desktop on the state A layer order: off, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  In.DeskWin = 0u;
  In.DeskCluster = 0u;

  // ---- 配置 3：第二个口缺省（状态 A）：桌面 ESMART0 槽 2，层 1 CLUSTER1 槽 1；没有层 2（槽 0 是 VP0 的 CLUSTER0） ----
  In.LayerSel = MPO_LS_A;
  In.Port = RKG_DISP_PORT1;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Reason == RKG_DISP_MPO_R_NO_OVER2 && Pool.Planes == 2u,
        "port 1 default: two planes, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  Check(Pool.Vp == RKG_DISP_VP1 && Pool.FirstSlot == 0u && Pool.LastSlot == 3u,
        "port 1 default: vp %u, slots %u..%u", Pool.Vp, Pool.FirstSlot, Pool.LastSlot);
  CheckPoolWin("port 1 default desktop", &Pool.Desktop, RKG_DISP_WIN_ESMART0, 0x1800u, 2u, 0x660u, 0u, 0x0Au, 0x0Bu);
  CheckPoolWin("port 1 default layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER1, 0x1200u, 1u, 0x650u, 0u, 0x06u, 0x07u);
  Check(Pool.Overlay2.Win == 0u && Pool.Overlay2.MixerOff == 0u, "port 1 default: no layer 2 window");
  In.HwCursor = 1u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 2u && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER1,
        "port 1 default with the hardware cursor: still two planes (esmart1 stays the cursor's top slot)");
  In.HwCursor = 0u;

  // ---- 配置 4：第二个口 DeskCluster bit1 = 1（层序 0x76543120）：桌面 CLUSTER1 槽 2，层 1 ESMART0 槽 1 ----
  In.DeskCluster = RKG_DISP_DESK_CL_VP1;
  In.LayerSel = MPO_LS_P1_CL1;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Reason == RKG_DISP_MPO_R_NO_OVER2 && Pool.Planes == 2u,
        "port 1 cluster1 desktop: two planes, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  CheckPoolWin("port 1 cluster1 desktop", &Pool.Desktop, RKG_DISP_WIN_CLUSTER1, 0x1200u, 2u, 0x660u, 0u, 0x06u, 0x07u);
  CheckPoolWin("port 1 cluster1 layer 1", &Pool.Overlay, RKG_DISP_WIN_ESMART0, 0x1800u, 1u, 0x650u, 0u, 0x0Au, 0x0Bu);
  // 层序还是状态 A（绑定还没写层序）：CLUSTER1 在槽 1、ESMART0 在槽 2 高于桌面，整口不可用
  In.LayerSel = MPO_LS_A;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_OVER_ORDER,
        "port 1 cluster1 desktop on the state A layer order: off, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  // 第一个口不吃 bit1：桌面仍是 ESMART2
  In.Port = RKG_DISP_PORT0;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Desktop.Win == RKG_DISP_WIN_ESMART2 &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3,
        "port 0 with DeskCluster bit1: unchanged (bit1 is the second port's bit)");
  // 只有 bit0 时第二个口照旧：ESMART0 桌面
  In.DeskCluster = RKG_DISP_DESK_CL_VP0;
  In.Port = RKG_DISP_PORT1;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Desktop.Win == RKG_DISP_WIN_ESMART0 &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER1,
        "port 1 with DeskCluster bit0 only: the esmart desktop stays (bit0 is the first port's bit)");
  // 记录优先于开关位：记录在 ESMART0 时第二个口照缺省布局算（bit1 只在没有记录时才用）
  In.DeskCluster = RKG_DISP_DESK_CL_VP1;
  In.DeskWin = RKG_DISP_WIN_ESMART0;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Desktop.Win == RKG_DISP_WIN_ESMART0 && Pool.Planes == 2u &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER1 && Pool.Overlay2.Win == 0u,
        "the desktop record wins over the switch bit: esmart0 desktop, %u plane(s), no second overlay", Pool.Planes);
  In.DeskWin = 0u;

  // ---- 配置 5：CLUSTER0 归第二个口（OVL_PORT_SEL 0xA5A57738），第二个口 CLUSTER1 桌面：四格、三个平面 ----
  // 期望值由开发板实测的状态 A 的归属值算出：CLUSTER0 的归属字段是 1（VP1），其余位与状态 A 相同。槽 0 的 CLUSTER0
  // 是本口首槽、不经混合器；层 1 CLUSTER0 在槽 1、混合器 0x650；桌面 CLUSTER1 在槽 2、混合器 0x660。
  In.PortSel = MPO_PS_P1_CL0;
  In.DeskCluster = 0u;
  In.DeskWin = RKG_DISP_WIN_CLUSTER1;
  In.LayerSel = MPO_LS_P1_4SL;
  In.Port = RKG_DISP_PORT1;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Reason == RKG_DISP_MPO_R_OK && Pool.Planes == 3u,
        "port 1 with cluster0 on vp1, cluster1 desktop: three planes (%u plane(s), reason %s)", Pool.Planes,
        RkgDispCalcMpoPoolName(Pool.Reason));
  Check(Pool.Vp == RKG_DISP_VP1 && Pool.FirstSlot == 0u && Pool.LastSlot == 3u && Pool.Owner == 1u,
        "port 1 with cluster0 on vp1: vp %u, slots %u..%u, owner %u (want 1, 0..3, 1)", Pool.Vp, Pool.FirstSlot,
        Pool.LastSlot, Pool.Owner);
  CheckPoolWin("port 1 cluster0 layout desktop", &Pool.Desktop, RKG_DISP_WIN_CLUSTER1, 0x1200u, 2u, 0x660u, 0u, 0x06u,
               0x07u);
  CheckPoolWin("port 1 cluster0 layout layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER0, 0x1000u, 1u, 0x650u, 0u, 0x02u,
               0x03u);
  CheckPoolWin("port 1 cluster0 layout layer 2", &Pool.Overlay2, RKG_DISP_WIN_ESMART0, 0x1800u, 0u, 0u, 0u, 0x0Au, 0x0Bu);
  In.HwCursor = 1u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER0,
        "port 1 with cluster0 on vp1 and the hardware cursor: still three planes (esmart1 stays the cursor's top slot)");
  In.HwCursor = 0u;
  // 第一个口不吃这一位：CLUSTER0 不在它的两张布局里，桌面 ESMART2、层 1 CLUSTER3、层 2 CLUSTER2 照旧
  In.Port = RKG_DISP_PORT0;
  In.DeskWin = 0u;
  In.LayerSel = MPO_LS_A;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u && Pool.Desktop.Win == RKG_DISP_WIN_ESMART2 &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3 && Pool.Overlay2.Win == RKG_DISP_WIN_CLUSTER2,
        "port 0 with cluster0 on vp1: unchanged (cluster0 is not in either layout of the first port)");

  // ---- 配置 6：CLUSTER0 归第二个口，第二个口 ESMART0 桌面：四格、三个平面，两个叠加窗口都是 Cluster ----
  In.Port = RKG_DISP_PORT1;
  In.DeskWin = RKG_DISP_WIN_ESMART0;
  In.LayerSel = MPO_LS_P1_4SL_E0;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Reason == RKG_DISP_MPO_R_OK && Pool.Planes == 3u,
        "port 1 with cluster0 on vp1, esmart0 desktop: three planes (%u plane(s), reason %s)", Pool.Planes,
        RkgDispCalcMpoPoolName(Pool.Reason));
  CheckPoolWin("port 1 esmart0 four-slot desktop", &Pool.Desktop, RKG_DISP_WIN_ESMART0, 0x1800u, 2u, 0x660u, 0u, 0x0Au,
               0x0Bu);
  CheckPoolWin("port 1 esmart0 four-slot layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER1, 0x1200u, 1u, 0x650u, 0u, 0x06u,
               0x07u);
  CheckPoolWin("port 1 esmart0 four-slot layer 2", &Pool.Overlay2, RKG_DISP_WIN_CLUSTER0, 0x1000u, 0u, 0u, 0u, 0x02u,
               0x03u);
  In.DeskWin = 0u;
  In.PortSel = MPO_PS_A;
  In.LayerSel = MPO_LS_A;
  In.Port = RKG_DISP_PORT0;

  // ---- 源接两个目标（复制，TargetMask 0x3）：第一个口照常，第二个口只报桌面一个平面 ----
  In.DeskCluster = 0u;
  In.DualTarget = 1u;
  In.Port = RKG_DISP_PORT0;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3,
        "one source on both targets, port 0: the first port keeps its planes");
  In.Port = RKG_DISP_PORT1;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_DESKTOP && Pool.Planes == 1u && Pool.Reason == RKG_DISP_MPO_R_DUAL_TARGET &&
        Pool.Desktop.Win == RKG_DISP_WIN_ESMART0 && Pool.Overlay.Win == 0u && Pool.Overlay2.Win == 0u,
        "one source on both targets, port 1: desktop only (target mask 0x3), reason %s",
        RkgDispCalcMpoPoolName(Pool.Reason));
  In.DualTarget = 0u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER1,
        "target mask 0x2 again, port 1: the overlay is back (cluster1)");

  // 状态 B + bit1：CLUSTER1 归 VP1、在槽 2（区间 2..3），桌面对得上；叠加 ESMART0 归 VP0，按叠加归属拒绝
  In.DeskCluster = RKG_DISP_DESK_CL_VP1;
  In.LayerSel = 0x75643120u;
  In.PortSel = 0xE4E47531u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_OVER_OWNER && Pool.Desktop.Win != 0u,
        "state B with DeskCluster bit1: the cluster desktop passes (owned by vp1, slot 2) but esmart0 is owned by "
        "vp0, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  In.LayerSel = MPO_LS_A;
  In.PortSel = MPO_PS_A;
  In.DeskCluster = 0u;

  // ---- 端口越界 ----
  In.Port = RKG_DISP_PORT_COUNT;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Planes == 0u && Pool.Reason == RKG_DISP_MPO_R_PORT,
        "port %u (== RKG_DISP_PORT_COUNT): off, reason %s", In.Port, RkgDispCalcMpoPoolName(Pool.Reason));
  In.Port = 0xFFFFFFFFu;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_PORT, "port 0xFFFFFFFF: off");
  In.Port = RKG_DISP_PORT0;

  // ---- 开关 Mpo 为 0：能力与核对都不看池 ----
  In.Mpo = 0u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_SWITCH && Pool.Planes == 0u,
        "Mpo 0, port 0: off, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  In.Port = RKG_DISP_PORT1;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_SWITCH, "Mpo 0, port 1: off");
  In.Mpo = 1u;
  In.Port = RKG_DISP_PORT0;

  // ---- 状态 B：两口都回不可用 ----
  // VP0、VP1 各占两个槽（mux 1、3），VP2 占槽 4～5（槽值是 4 与 6）：桌面 ESMART2 在槽 5、归 VP2；层 1 CLUSTER3 归 VP3。
  In.LayerSel = 0x75643120u;
  In.PortSel = 0xE4E47531u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_OVER_OWNER,
        "state B, port 0: off, cluster3 is owned by vp3, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  Check(Pool.FirstSlot == 4u && Pool.LastSlot == 5u && Pool.Owner == 3u,
        "state B, port 0: the range read from the registers is slots %u..%u and the owner is %u", Pool.FirstSlot,
        Pool.LastSlot, Pool.Owner);
  In.Port = RKG_DISP_PORT1;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_DESK_OWNER,
        "state B, port 1: off, esmart0 is owned by vp0 not vp1, reason %s",
        RkgDispCalcMpoPoolName(Pool.Reason));
  Check(Pool.Owner == 0u && Pool.Vp == RKG_DISP_VP1, "state B, port 1: owner %u, want vp %u", Pool.Owner, Pool.Vp);

  // ---- 布局改坏的几种（第一个口缺省布局）：叠加窗口的归属不是本口、叠加窗口不在桌面之下、层 2 不在层 1 之下、
  // 层 2 的归属不是本口、桌面窗口不在本口的槽区间 ----
  In.LayerSel = MPO_LS_A;
  In.PortSel = 0xa5e47738u;   // CLUSTER3 的归属字段（[23:22]）取 3，其余与状态 A 相同
  In.Port = RKG_DISP_PORT0;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_OVER_OWNER,
        "cluster3 owned by vp3 while everything else is state A: off, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  In.PortSel = 0xa5b47738u;   // CLUSTER2 的归属字段（[21:20]）取 3，其余与状态 A 相同：层 1 照报
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 2u && Pool.Reason == RKG_DISP_MPO_R_OVER2_OWNER &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3,
        "cluster2 owned by vp3: two planes, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  In.PortSel = MPO_PS_A;
  In.LayerSel = 0x75643210u;  // 只把槽 5 与槽 6 的值对调：CLUSTER3 在桌面之上
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_OVER_ORDER,
        "cluster3 at slot 6 above the desktop at slot 5: off, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  In.LayerSel = 0x76453210u;  // 只把槽 4 与槽 5 的值对调：CLUSTER2 在 CLUSTER3 之上
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.Planes == 2u && Pool.Reason == RKG_DISP_MPO_R_OVER2_ORDER &&
            Pool.Overlay.Slot == 4u && Pool.Overlay.MixerOff == 0u,
        "cluster2 at slot 5 above cluster3 at slot 4: two planes, reason %s, layer 1 at slot %u mixer 0x%03X",
        RkgDispCalcMpoPoolName(Pool.Reason), Pool.Overlay.Slot, Pool.Overlay.MixerOff);
  In.LayerSel = 0x75543210u;  // 只把槽 6 的值换成 CLUSTER3 的 5：ESMART2 不在本口的槽区间里
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_DESK_SLOT,
        "esmart2 missing from slot 6: off, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  In.LayerSel = MPO_LS_A;

  // ---- 空指针 ----
  State = RkgDispCalcMpoPool(NULL, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.Reason == RKG_DISP_MPO_R_PARAM, "null input: off, reason bad parameter");
  State = RkgDispCalcMpoPool(&In, NULL);
  Check(State == RKG_DISP_MPO_POOL_OFF, "null output: off");

  // ---- 原因码的英文名 ----
  Check(strcmp(RkgDispCalcMpoPoolName(RKG_DISP_MPO_R_OK), "ok") == 0 &&
            strcmp(RkgDispCalcMpoPoolName(RKG_DISP_MPO_R_OVER_ORDER),
                   "the overlay window is not below the desktop window (layer 0 is the top plane)") == 0 &&
            strcmp(RkgDispCalcMpoPoolName(RKG_DISP_MPO_R_OVER2_OWNER),
                   "the second overlay window is not owned by this port") == 0 &&
            strcmp(RkgDispCalcMpoPoolName(RKG_DISP_MPO_R_NO_OVER2),
                   "this layout has no second overlay window: the slot below the first overlay holds cluster0, which "
                   "belongs to vp0") == 0 &&
            strcmp(RkgDispCalcMpoPoolName(0xFFu), "unknown") == 0,
        "reason names for the log: ok / order / second overlay / no second overlay / unknown");
}

// =====================================================================================================================
// DSP-MPO-POOL order：层序计划与混合器取值
// =====================================================================================================================
// 层序：每口自上而下光标、桌面、层 1、层 2；只改本口槽区间的格，另一个口的格保持原值（两个口各一组）。
// 混合器：照 Linux vop2_parse_alpha 算，期望值由 tmp 下的脚本按同一算式算出（预乘 Alpha、不透明、桌面隐藏、Cluster 混合级）。
void
TestMpoOrder (void)
{
  RKG_DISP_MPO_ORDER_IN Oi;
  RKG_DISP_MPO_ORDER    O;
  RKG_DISP_WIN_WRITE    Mx[8];
  uint32_t              V[4];
  uint32_t              R;
  uint32_t              N;

  Section("DSP-MPO-POOL order");

  // ---- 第一个口换到 CLUSTER2：状态 A 的槽 4 与槽 6 对调，第二个口的低 16 位不动 ----
  memset(&Oi, 0, sizeof(Oi));
  Oi.LayerSel = MPO_LS_A;
  Oi.PortSel = MPO_PS_A;
  Oi.Port = RKG_DISP_PORT0;
  Oi.DeskWin = RKG_DISP_WIN_CLUSTER2;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_P0_CL2 && O.Changed == 1u &&
            (O.NewLayerSel & 0xFFFFu) == (MPO_LS_A & 0xFFFFu),
        "port 0 cluster2: ovl_layer_sel 0x%08X -> 0x%08X (want 0x%08X), port 1's slots 0..3 keep 0x%04X", MPO_LS_A,
        O.NewLayerSel, MPO_LS_P0_CL2, O.NewLayerSel & 0xFFFFu);
  Check(O.Count == 4u && O.Win[0] == RKG_DISP_WIN_ESMART3 && O.Slot[0] == 7u && O.Win[1] == RKG_DISP_WIN_CLUSTER2 &&
            O.Slot[1] == 6u && O.Win[2] == RKG_DISP_WIN_CLUSTER3 && O.Slot[2] == 5u &&
            O.Win[3] == RKG_DISP_WIN_ESMART2 && O.Slot[3] == 4u,
        "port 0 cluster2: top to bottom esmart3 7, cluster2 6, cluster3 5, esmart2 4");
  // 再算一次是幂等的：层序已对，不再写
  Oi.LayerSel = MPO_LS_P0_CL2;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_P0_CL2 && O.Changed == 0u,
        "port 0 cluster2 again: unchanged");
  // 换回 ESMART2：对调回状态 A
  Oi.DeskWin = RKG_DISP_WIN_ESMART2;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_A && O.Changed == 1u,
        "port 0 back to esmart2: 0x%08X -> 0x%08X", MPO_LS_P0_CL2, O.NewLayerSel);
  // 缺省布局在状态 A 下不用改
  Oi.LayerSel = MPO_LS_A;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.Changed == 0u && O.Win[3] == RKG_DISP_WIN_CLUSTER2 && O.Slot[3] == 4u,
        "port 0 default on state A: unchanged, layer 2 cluster2 at slot 4");
  // 第二个口的格不是状态 A 时（另一个口刚换过）：第一个口只动高 16 位
  Oi.LayerSel = (MPO_LS_A & 0xFFFF0000u) | (MPO_LS_P1_CL1 & 0xFFFFu);
  Oi.DeskWin = RKG_DISP_WIN_CLUSTER2;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == ((MPO_LS_P0_CL2 & 0xFFFF0000u) | (MPO_LS_P1_CL1 & 0xFFFFu)),
        "port 0 cluster2 over port 1's swapped slots: 0x%08X, the low 16 bits stay 0x%04X", O.NewLayerSel,
        MPO_LS_P1_CL1 & 0xFFFFu);

  // ---- 第二个口 CLUSTER1 桌面：槽 1 与槽 2 对调，第一个口的高 16 位不动 ----
  Oi.LayerSel = MPO_LS_A;
  Oi.Port = RKG_DISP_PORT1;
  Oi.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_P1_CL1 && O.Changed == 1u &&
            (O.NewLayerSel & 0xFFFF0000u) == (MPO_LS_A & 0xFFFF0000u),
        "port 1 cluster1: ovl_layer_sel 0x%08X -> 0x%08X (want 0x%08X), port 0's slots 4..7 keep", MPO_LS_A,
        O.NewLayerSel, MPO_LS_P1_CL1);
  Check(O.Count == 3u && O.Win[0] == RKG_DISP_WIN_ESMART1 && O.Slot[0] == 3u && O.Win[1] == RKG_DISP_WIN_CLUSTER1 &&
            O.Slot[1] == 2u && O.Win[2] == RKG_DISP_WIN_ESMART0 && O.Slot[2] == 1u,
        "port 1 cluster1: top to bottom esmart1 3, cluster1 2, esmart0 1 (slot 0 stays cluster0)");
  Oi.LayerSel = MPO_LS_P0_CL2;                    // 第一个口换过之后再绑第二个口
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == ((MPO_LS_P0_CL2 & 0xFFFF0000u) | (MPO_LS_P1_CL1 & 0xFFFFu)),
        "port 1 cluster1 after port 0 swapped: 0x%08X, the high 16 bits stay 0x%04X", O.NewLayerSel,
        MPO_LS_P0_CL2 >> 16);
  // 第二个口缺省（ESMART0）在状态 A 下不用改；DeskWin 为 0 时按 DeskCluster bit1 推出 CLUSTER1
  Oi.LayerSel = MPO_LS_A;
  Oi.DeskWin = RKG_DISP_WIN_ESMART0;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.Changed == 0u && O.Win[2] == RKG_DISP_WIN_CLUSTER1 && O.Slot[2] == 1u,
        "port 1 default on state A: unchanged, layer 1 cluster1 at slot 1");
  Oi.DeskWin = 0u;
  Oi.DeskCluster = RKG_DISP_DESK_CL_VP1;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.DeskWin == RKG_DISP_WIN_CLUSTER1 && O.NewLayerSel == MPO_LS_P1_CL1,
        "port 1 without a record, DeskCluster bit1: cluster1 desktop, 0x%08X", O.NewLayerSel);

  // ---- CLUSTER0 归第二个口（OVL_PORT_SEL 0xA5A57738）：第二个口四格，槽 0 也归本口 ----
  // 目标 2 在拓扑时的层序 0x74563120（槽 0 CLUSTER0、槽 1 ESMART0、槽 2 CLUSTER1、槽 3 ESMART1）在四格布局下把
  // CLUSTER1 桌面放回槽 2、CLUSTER0 放到槽 1、ESMART0 放到槽 0：期望 0x74563102，由开发板实测的状态 A 的归属值
  // 按设计算出。
  Oi.DeskCluster = 0u;
  Oi.PortSel = MPO_PS_P1_CL0;
  Oi.LayerSel = MPO_LS_P1_3SL;
  Oi.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_P1_4SL && O.Changed == 1u && O.Count == 4u &&
            O.Win[0] == RKG_DISP_WIN_ESMART1 && O.Slot[0] == 3u && O.Win[1] == RKG_DISP_WIN_CLUSTER1 &&
            O.Slot[1] == 2u && O.Win[2] == RKG_DISP_WIN_CLUSTER0 && O.Slot[2] == 1u &&
            O.Win[3] == RKG_DISP_WIN_ESMART0 && O.Slot[3] == 0u,
        "port 1 with cluster0 on vp1, cluster1 desktop: 0x%08X -> 0x%08X (want 0x%08X), four slots", MPO_LS_P1_3SL,
        O.NewLayerSel, MPO_LS_P1_4SL);
  Oi.LayerSel = MPO_LS_P1_4SL;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_P1_4SL && O.Changed == 0u,
        "port 1 with cluster0 on vp1 again: unchanged");
  // 换成 ESMART0 桌面：桌面占槽 2，CLUSTER1 降到槽 1、CLUSTER0 降到槽 0
  Oi.DeskWin = RKG_DISP_WIN_ESMART0;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_P1_4SL_E0 && O.Changed == 1u && O.Slot[3] == 0u &&
            O.Win[3] == RKG_DISP_WIN_CLUSTER0,
        "port 1 with cluster0 on vp1, esmart0 desktop: 0x%08X -> 0x%08X (want 0x%08X)", MPO_LS_P1_4SL, O.NewLayerSel,
        MPO_LS_P1_4SL_E0);
  // 同一个层序换成 0xA5A47730（CLUSTER0 归 VP0）：布局按三格算，槽 0 的 ESMART0 不在区间 1～3 里，层序一格不改
  Oi.PortSel = MPO_PS_SPLIT;
  Oi.LayerSel = MPO_LS_P1_4SL;
  Oi.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_NOT_IN_RANGE && O.NewLayerSel == MPO_LS_P1_4SL && O.BadWin == RKG_DISP_WIN_ESMART0,
        "port 1 on 0xA5A47730 (cluster0 on vp0) with the four-slot layer order: %s, the layer order stays",
        RkgDispCalcMpoLayerOrderName(R));
  Oi.PortSel = MPO_PS_A;
  Oi.LayerSel = MPO_LS_A;
  Oi.DeskWin = 0u;
  Oi.DeskCluster = RKG_DISP_DESK_CL_VP1;

  // 状态 B：第二个口只有两个槽，排不下光标、桌面与层 1
  Oi.LayerSel = 0x75643120u;
  Oi.PortSel = 0xE4E47531u;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_FULL && O.NewLayerSel == 0x75643120u,
        "state B, port 1: %s, the layer order stays", RkgDispCalcMpoLayerOrderName(R));
  // 状态 B 的第一个口：ESMART3 在槽 7、不在 VP2 的区间 4..5 里
  Oi.Port = RKG_DISP_PORT0;
  Oi.DeskWin = RKG_DISP_WIN_ESMART2;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_FULL, "state B, port 0: %s", RkgDispCalcMpoLayerOrderName(R));
  R = RkgDispCalcMpoLayerOrder(NULL, &O);
  Check(R == RKG_DISP_MPO_ORD_PARAM, "null input: bad parameter");

  // ---- 混合器取值 ----
  R = RkgDispCalcMpoBlendAlpha(1u, V);
  Check(R == 4u && V[0] == 0x00FF0124u && V[1] == 0x00FF0060u && V[2] == 0x24u && V[3] == 0x74u,
        "premultiplied alpha: %08X %08X %08X %08X (the cursor bind values)", V[0], V[1], V[2], V[3]);
  R = RkgDispCalcMpoBlendAlpha(0u, V);
  Check(R == 4u && V[0] == 0x00FF01A0u && V[1] == 0x00FF0060u && V[2] == 0x20u && V[3] == 0x74u,
        "opaque: %08X %08X %08X %08X (global alpha 0xff, no pixel alpha)", V[0], V[1], V[2], V[3]);
  R = RkgDispCalcMpoBlendAlpha(RKG_DISP_MPO_DESK_HIDDEN, V);
  Check(R == 4u && V[0] == 0x000001A0u && V[1] == 0x00FF0060u && V[2] == 0x20u && V[3] == 0x74u,
        "desktop hidden: %08X %08X %08X %08X (global alpha 0)", V[0], V[1], V[2], V[3]);
  Check(RkgDispCalcMpoBlendAlpha(3u, V) == 0u && RkgDispCalcMpoBlendAlpha(0u, NULL) == 0u,
        "blend 3 or a null output: no values");
  N = RkgDispCalcMpoClusterMixWrites(RKG_DISP_WIN_CLUSTER3, Mx, 8u);
  Check(N == 4u && Mx[0].Off == 0x640u && Mx[3].Off == 0x64Cu && Mx[0].Val == 0x000001A1u &&
            Mx[1].Val == 0x00FF0061u && Mx[2].Val == 0x20u && Mx[3].Val == 0x74u,
        "cluster3 mix at 0x%03X: %08X %08X %08X %08X", Mx[0].Off, Mx[0].Val, Mx[1].Val, Mx[2].Val, Mx[3].Val);
  N = RkgDispCalcMpoClusterMixWrites(RKG_DISP_WIN_CLUSTER2, Mx, 8u);
  Check(N == 4u && Mx[0].Off == 0x630u, "cluster2 mix at 0x%03X", Mx[0].Off);
  N = RkgDispCalcMpoClusterMixWrites(RKG_DISP_WIN_CLUSTER1, Mx, 8u);
  Check(N == 4u && Mx[0].Off == 0x620u, "cluster1 mix at 0x%03X", Mx[0].Off);
  Check(RkgDispCalcMpoClusterMixWrites(RKG_DISP_WIN_ESMART2, Mx, 8u) == 0u &&
            RkgDispCalcMpoClusterMixWrites(RKG_DISP_WIN_CLUSTER3, Mx, 3u) == 0u,
        "an esmart window or a short buffer: no cluster mix writes");
  // 桌面窗口的混合：开发板原文的两平面形状（层 0 Blend 0x1、层 1 Blend 0x0 开着）→ 预乘 Alpha；层 0 Blend 0x0 → 不透明；
  // 没有开着的叠加层（单平面的普通设扫描地址、叠加层全关）→ 不透明；层 0 列在表里而关着 → 隐藏
  Check(RkgDispCalcMpoDeskBlend(1u, 1u) == 1u, "desktop blend: layer 0 Blend 1 with layer 1 open -> premultiplied");
  Check(RkgDispCalcMpoDeskBlend(0u, 1u) == 0u, "desktop blend: layer 0 Blend 0 with layer 1 open -> opaque");
  Check(RkgDispCalcMpoDeskBlend(1u, 0u) == 0u, "desktop blend: no overlay open (single plane) -> opaque");
  Check(RkgDispCalcMpoDeskBlend(RKG_DISP_MPO_DESK_HIDDEN, 2u) == RKG_DISP_MPO_DESK_HIDDEN &&
            RkgDispCalcMpoDeskBlend(RKG_DISP_MPO_DESK_HIDDEN, 0u) == 0u,
        "desktop blend: layer 0 off with layer 2 open -> hidden; nothing open -> opaque");
}

// DSP-MPO-CHECK caps 一节的建池与能力算式在下面定义，M28 的几行要按布局算能力，这里先声明。
static uint32_t M2Caps(uint32_t Port, uint32_t PortSel, uint32_t LayerSel, uint32_t DeskWin,
                       RKG_DISP_MPO_CAPS *Caps);

// =====================================================================================================================
// DSP-MPO-POOL slots：目标 2 进出已提交拓扑时的混合槽划分（两个方向由同一个纯函数给出）
// =====================================================================================================================
// 期望值由开发板实测的状态 A 的归属值按设计算出（算式与两张布局见 docs/display/mpo/layer-pool/platform.md）：
//   port mux = 到本 VP 为止累计的层数 − 1（VP0 0；目标 2 不在拓扑时 VP0 没有槽、写 8；VP1 3、VP2 7，VP3 固定 7）；
//   目标 2 在拓扑时 CLUSTER0 归 VP0、层序里放到槽 0；不在时 CLUSTER0 归第二个口，层序按第二个口的四格布局排。
// 划分前的输入是开发板实测的两个层序（0x74563210 见 docs/usbc-dp/output/target/platform.md，0x76543210 是另一次
// 读数）与 OVL_PORT_SEL 0xA5A47738（开发板实测的状态 A）。第二个口的桌面记录与 DeskCluster 按用例各给一遍。
// 池、层序与背景延迟换了区间之后各算一遍：目标 2 在拓扑时第二个口的槽区间是 1～3，不在时是 0～3，第一个口总是 4～7。

// 组一次划分的入参：两个寄存器现值、目标 2 在不在已提交拓扑（0 = 在）、开关 DpPort、第二个口的桌面记录与 DeskCluster。
static void
M28SplitIn (RKG_DISP_MPO_SPLIT_IN *Si, uint32_t LayerSel, uint32_t PortSel, uint32_t NoTopology, uint32_t DpPort,
            uint32_t DeskWin, uint32_t DeskCluster)
{
  memset(Si, 0, sizeof(*Si));
  Si->LayerSel = LayerSel;
  Si->PortSel = PortSel;
  Si->NoTopology = NoTopology;
  Si->DpPort = DpPort;
  Si->DeskWin = DeskWin;
  Si->DeskCluster = DeskCluster;
}

void
TestMpoSlotSplit (void)
{
  RKG_DISP_MPO_SPLIT_IN   Si;
  RKG_DISP_MPO_SLOT_SPLIT S;
  RKG_DISP_MPO_POOL_IN    In;
  RKG_DISP_MPO_POOL       Pool;
  RKG_DISP_MPO_ORDER_IN   Oi;
  RKG_DISP_MPO_ORDER      O;
  RKG_DISP_MPO_CAPS       Caps;
  RKG_DISP_LAYER_WIN      W;
  uint32_t                R;
  uint32_t                Mux;
  uint32_t                Yuv;

  Section("DSP-MPO-POOL slots");

  // ---- 目标 2 在已提交拓扑：port mux 写 0、3、7、7，CLUSTER0 归 VP0 并放到槽 0 ----
  // 输入 0x74563102 / 0xA5A57738：第一个口 CLUSTER2 桌面、第二个口四格布局下 CLUSTER0 在槽 1。CLUSTER0 与槽 0 的
  // ESMART0 对调之后是 0x74563120。
  M28SplitIn(&Si, MPO_LS_P1_4SL, MPO_PS_P1_CL0, 0u, 1u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NoTopology == 0u && S.NewLayerSel == MPO_LS_P1_3SL && S.NewPortSel == MPO_PS_SPLIT &&
            S.Changed == 1u && S.OrderResult == RKG_DISP_MPO_ORD_OK && S.OrderMissing == 0u,
        "target 2 in the topology on 0x%08X: layer_sel -> 0x%08X (want 0x%08X), port_sel 0x%08X -> 0x%08X (want 0x%08X)",
        MPO_LS_P1_4SL, S.NewLayerSel, MPO_LS_P1_3SL, MPO_PS_P1_CL0, S.NewPortSel, MPO_PS_SPLIT);
  Check((((S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK) == 0u) &&
            (((S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP1)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK) == 3u) &&
            (((S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP2)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK) == 7u) &&
            (((S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP3)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK) == 7u) &&
            (RkgDispCalcLayerOwner(S.NewPortSel, 0u) == 0u),
        "target 2 in the topology: port mux vp0 %u, vp1 %u, vp2 %u, vp3 %u; cluster0 belongs to vp %u (want 0, 3, 7, 7 "
        "and vp0)",
        (S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK,
        (S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP1)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK,
        (S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP2)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK,
        (S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP3)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK,
        RkgDispCalcLayerOwner(S.NewPortSel, 0u));
  // 已是这个划分：两笔都不变（Changed = 0），层序仍是 0x74563120
  M28SplitIn(&Si, MPO_LS_P1_3SL, MPO_PS_SPLIT, 0u, 1u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NewLayerSel == MPO_LS_P1_3SL && S.NewPortSel == MPO_PS_SPLIT && S.Changed == 0u,
        "already the target 2 partition 0x%08X / 0x%08X: nothing to write", S.NewLayerSel, S.NewPortSel);
  // 状态 A（开发板实测）：CLUSTER0 已在槽 0，层序不变；两个口的结论与改前相同
  M28SplitIn(&Si, MPO_LS_A, MPO_PS_A, 0u, 1u, 0u, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NewLayerSel == MPO_LS_A && S.NewPortSel == MPO_PS_SPLIT && S.Changed == 1u,
        "state A on the target 2 partition: layer_sel stays 0x%08X, port_sel 0x%08X -> 0x%08X", S.NewLayerSel, MPO_PS_A,
        S.NewPortSel);
  // CLUSTER0 不在槽 0（槽 0 与槽 1 对调）：把它放到槽 0，槽 0 上的窗口换到 CLUSTER0 所在的槽
  M28SplitIn(&Si, 0x76543201u, MPO_PS_A, 0u, 1u, 0u, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NewLayerSel == MPO_LS_A && S.Changed == 1u,
        "cluster0 in slot 1: 0x%08X -> 0x%08X (want 0x%08X)", 0x76543201u, S.NewLayerSel, MPO_LS_A);
  // 层序里没有 CLUSTER0（八个槽都不带它的窗口号）：层序不动、不清槽 0，port mux 与归属按原样写
  M28SplitIn(&Si, 0x76543211u, MPO_PS_A, 0u, 1u, 0u, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NewLayerSel == 0x76543211u && S.NewPortSel == MPO_PS_SPLIT && S.OrderMissing == 1u &&
            S.Changed == 1u,
        "no cluster0 in the layer order of 0x%08X: layer_sel stays 0x%08X, port_sel 0x%08X, the order is not rearranged",
        0x76543211u, S.NewLayerSel, S.NewPortSel);
  // VP0 的 mux：板上是 8（固件没把层放在 VP0 上）；输入 0xA5A47731（VP0 上已有两层）时是 1，划分仍写 VP0 一层、占槽 0，
  // 调用方按 Vp0Mux 写一行 W：原先排在 VP0 第二层以下的层会落进 VP1 的 1～3，与第二个口抢槽。
  M28SplitIn(&Si, MPO_LS_P0_CL2, MPO_PS_A, 0u, 1u, 0u, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.OrderMissing == 0u && S.Vp0Mux == 8u,
        "cluster0 in slot 0: vp0 port mux %u (8 = the firmware puts no layer on vp0)", S.Vp0Mux);
  M28SplitIn(&Si, MPO_LS_P0_CL2, 0xa5a47731u, 0u, 1u, 0u, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.Vp0Mux == 1u && S.NewPortSel == MPO_PS_SPLIT && S.Changed == 1u,
        "vp0 port mux %u on 0xa5a47731: port_sel 0x%08X, the layer above vp0's first moves into vp1 slots 1..3",
        S.Vp0Mux, S.NewPortSel);

  // ---- 目标 2 不在已提交拓扑：VP0 没有槽（mux 8），CLUSTER0 归第二个口，层序按第二个口的四格布局排 ----
  // 输入是目标 2 在拓扑时的两笔 0x74563120 / 0xA5A47730（第二个口 CLUSTER1 桌面、三格），第二个口记录 CLUSTER1。
  M28SplitIn(&Si, MPO_LS_P1_3SL, MPO_PS_SPLIT, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NoTopology == 1u && S.NewLayerSel == MPO_LS_P1_4SL && S.NewPortSel == MPO_PS_P1_CL0 &&
            S.Changed == 1u && S.OrderResult == RKG_DISP_MPO_ORD_OK,
        "target 2 out of the topology on 0x%08X / 0x%08X: layer_sel -> 0x%08X (want 0x%08X), port_sel -> 0x%08X "
        "(want 0x%08X)", MPO_LS_P1_3SL, MPO_PS_SPLIT, S.NewLayerSel, MPO_LS_P1_4SL, S.NewPortSel, MPO_PS_P1_CL0);
  Check((((S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK) ==
         RKG_DISP_LAYER_MUX_NONE) && (RkgDispCalcLayerOwner(S.NewPortSel, 0u) == RKG_DISP_VP1),
        "target 2 out of the topology: vp0 has no slot (port mux %u), cluster0 belongs to vp %u (want 8 and vp1)",
        (S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK,
        RkgDispCalcLayerOwner(S.NewPortSel, 0u));
  Check((S.NewPortSel ^ MPO_PS_SPLIT) == 0x00010008u && (S.NewLayerSel & 0xFFFF0000u) == (MPO_LS_P1_3SL & 0xFFFF0000u),
        "target 2 out of the topology: the two values differ from 0x%08X in vp0's port mux and cluster0's owner only "
        "(port_sel 0x%08X xor 0x%08X = 0x%08X), the first port's slots keep 0x%04X", MPO_PS_SPLIT, S.NewPortSel,
        MPO_PS_SPLIT, S.NewPortSel ^ MPO_PS_SPLIT, S.NewLayerSel >> 16);
  // 状态 A（开发板实测）与 DeskCluster bit1（第二个口的桌面记录由开关推出 CLUSTER1）：第一个口的高 16 位是 0x7654，
  // 第二个口按四格排成 3102
  M28SplitIn(&Si, MPO_LS_A, MPO_PS_A, 1u, 1u, 0u, RKG_DISP_DESK_CL_VP1);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NewLayerSel == 0x76543102u && S.NewPortSel == MPO_PS_P1_CL0 && S.Changed == 1u,
        "state A out of the topology: layer_sel 0x%08X -> 0x%08X (want 0x76543102), port_sel -> 0x%08X (want 0x%08X)",
        MPO_LS_A, S.NewLayerSel, S.NewPortSel, MPO_PS_P1_CL0);
  // 开关 DpPort 为 0（目标 2 永不进拓扑）：与"不在"相同
  M28SplitIn(&Si, MPO_LS_A, MPO_PS_A, 0u, 0u, 0u, RKG_DISP_DESK_CL_VP1);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.NoTopology == 1u && S.NewLayerSel == 0x76543102u && S.NewPortSel == MPO_PS_P1_CL0,
        "DpPort 0 on state A: the same two values as target 2 out of the topology (layer_sel 0x%08X, port_sel 0x%08X)",
        S.NewLayerSel, S.NewPortSel);
  // 第一个口的格与另外两个口逐位不变：层序高 16 位不变，CLUSTER2/3 与 ESMART2/3 的归属仍是 VP2
  Check(RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER2, &W) != 0u &&
            RkgDispCalcLayerOwner(S.NewPortSel, W.PortOffset) == RKG_DISP_VP2 &&
            RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER3, &W) != 0u &&
            RkgDispCalcLayerOwner(S.NewPortSel, W.PortOffset) == RKG_DISP_VP2 &&
            RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &W) != 0u &&
            RkgDispCalcLayerOwner(S.NewPortSel, W.PortOffset) == RKG_DISP_VP2 &&
            RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART3, &W) != 0u &&
            RkgDispCalcLayerOwner(S.NewPortSel, W.PortOffset) == RKG_DISP_VP2,
        "the first port's windows keep vp2 and its slots keep 0x%04X (vp2 port mux %u)", S.NewLayerSel >> 16,
        (S.NewPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP2)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK);
  // 桌面记录是表外的窗口（第二个口记成了 ESMART2）：层序排不出来，一格不改；port mux 与归属照写，由调用方写一行 W
  M28SplitIn(&Si, MPO_LS_A, MPO_PS_A, 1u, 1u, RKG_DISP_WIN_ESMART2, 0u);
  R = RkgDispCalcMpoSlotSplit(&Si, &S);
  Check(R == 1u && S.OrderResult == RKG_DISP_MPO_ORD_NOT_IN_RANGE && S.NewLayerSel == MPO_LS_A &&
            S.NewPortSel == MPO_PS_P1_CL0 && S.Changed == 1u,
        "a desktop record outside the layout (esmart2) with target 2 out: %s, the layer order stays 0x%08X",
        RkgDispCalcMpoLayerOrderName(S.OrderResult), S.NewLayerSel);
  // 空指针：入参或输出为空时一笔不写
  Check(RkgDispCalcMpoSlotSplit(NULL, &S) == 0u, "null input: no write");
  M28SplitIn(&Si, MPO_LS_A, MPO_PS_A, 1u, 1u, 0u, 0u);
  Check(RkgDispCalcMpoSlotSplit(&Si, NULL) == 0u, "null output: no write");

  // ---- 第二个口的池按新区间 1～3 算：桌面 ESMART0 槽 2、层 1 CLUSTER1 槽 1（本口首槽），仍没有层 2 ----
  memset(&In, 0, sizeof(In));
  In.LayerSel = MPO_LS_A;
  In.PortSel = MPO_PS_SPLIT;
  In.Port = RKG_DISP_PORT1;
  In.Mpo = 1u;
  R = RkgDispCalcMpoPool(&In, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.Reason == RKG_DISP_MPO_R_NO_OVER2 && Pool.Planes == 2u,
        "port 1 on the split: two planes, reason %s", RkgDispCalcMpoPoolName(Pool.Reason));
  Check(Pool.Vp == RKG_DISP_VP1 && Pool.FirstSlot == 1u && Pool.LastSlot == 3u,
        "port 1 on the split: vp %u, slots %u..%u (want 1..3)", Pool.Vp, Pool.FirstSlot, Pool.LastSlot);
  CheckPoolWin("port 1 split desktop", &Pool.Desktop, RKG_DISP_WIN_ESMART0, 0x1800u, 2u, 0x660u, 0u, 0x0Au, 0x0Bu);
  CheckPoolWin("port 1 split layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER1, 0x1200u, 1u, 0u, 0u, 0x06u, 0x07u);
  Check(Pool.Overlay2.Win == 0u, "port 1 on the split: still no layer 2 window");
  // 同一个层序与归属在新旧区间下算出的混合器：桌面都是 0x660；层 1 在固件区间里用混合器 0（0x650），
  // 在新区间里是本口首槽、不经混合器，混合器记 0
  In.PortSel = MPO_PS_A;
  R = RkgDispCalcMpoPool(&In, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.FirstSlot == 0u && Pool.LastSlot == 3u &&
            Pool.Desktop.MixerOff == 0x660u && Pool.Overlay.MixerOff == 0x650u,
        "port 1 on the firmware slots 0..3: desktop mixer 0x%03X (want 0x660), layer 1 mixer 0x%03X (want 0x650)",
        Pool.Desktop.MixerOff, Pool.Overlay.MixerOff);

  // ---- 第二个口 CLUSTER1 桌面在新区间下（层序 0x76543120）：桌面 CLUSTER1 槽 2、层 1 ESMART0 槽 1 ----
  In.DeskCluster = RKG_DISP_DESK_CL_VP1;
  In.DeskWin = RKG_DISP_WIN_CLUSTER1;
  In.LayerSel = MPO_LS_P1_CL1;
  In.PortSel = MPO_PS_SPLIT;
  R = RkgDispCalcMpoPool(&In, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.Planes == 2u && Pool.FirstSlot == 1u && Pool.LastSlot == 3u,
        "port 1 cluster1 desktop on the split: two planes, slots %u..%u", Pool.FirstSlot, Pool.LastSlot);
  CheckPoolWin("port 1 split cluster1 desktop", &Pool.Desktop, RKG_DISP_WIN_CLUSTER1, 0x1200u, 2u, 0x660u, 0u, 0x06u,
               0x07u);
  CheckPoolWin("port 1 split cluster1 layer 1", &Pool.Overlay, RKG_DISP_WIN_ESMART0, 0x1800u, 1u, 0u, 0u, 0x0Au, 0x0Bu);
  In.DeskCluster = 0u;
  In.DeskWin = 0u;

  // ---- 层序计划在新区间下：第二个口三格排得下，两个布局各算一遍 ----
  memset(&Oi, 0, sizeof(Oi));
  Oi.LayerSel = MPO_LS_A;
  Oi.PortSel = MPO_PS_SPLIT;
  Oi.Port = RKG_DISP_PORT1;
  Oi.DeskWin = RKG_DISP_WIN_ESMART0;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_A && O.Changed == 0u && O.FirstSlot == 1u &&
            O.LastSlot == 3u,
        "port 1 default on the split: unchanged, slots %u..%u", O.FirstSlot, O.LastSlot);
  Oi.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoLayerOrder(&Oi, &O);
  Check(R == RKG_DISP_MPO_ORD_OK && O.NewLayerSel == MPO_LS_P1_CL1 && O.Slot[2] == 1u,
        "port 1 cluster1 on the split: 0x%08X (want 0x%08X)", O.NewLayerSel, MPO_LS_P1_CL1);

  // ---- 第一个口在新划分下不动：区间仍是 4～7 ----
  In.DeskCluster = 0u;
  In.LayerSel = MPO_LS_A;
  In.Port = RKG_DISP_PORT0;
  R = RkgDispCalcMpoPool(&In, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.FirstSlot == 4u && Pool.LastSlot == 7u && Pool.Planes == 3u &&
            Pool.Desktop.MixerOff == 0x6A0u,
        "port 0 on the split: slots %u..%u, three planes, desktop mixer 0x%03X", Pool.FirstSlot, Pool.LastSlot,
        Pool.Desktop.MixerOff);

  // ---- 目标 2 离开拓扑之后第二个口的池回到三个平面（两笔 0x76543102 / 0xA5A57738，第二个口记录 CLUSTER1）----
  memset(&In, 0, sizeof(In));
  In.LayerSel = 0x76543102u;
  In.PortSel = MPO_PS_P1_CL0;
  In.Port = RKG_DISP_PORT1;
  In.Mpo = 1u;
  In.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoPool(&In, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u && Pool.Reason == RKG_DISP_MPO_R_OK && Pool.FirstSlot == 0u &&
            Pool.LastSlot == 3u,
        "port 1 after target 2 left the topology: three planes on slots %u..%u (reason %s)", Pool.FirstSlot,
        Pool.LastSlot, RkgDispCalcMpoPoolName(Pool.Reason));
  CheckPoolWin("port 1 after the move back layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER0, 0x1000u, 1u, 0x650u, 0u, 0x02u,
               0x03u);

  // ---- 能力按池报：第二个口 CLUSTER1 桌面时三个平面、一个 YUV 平面（ESMART0）；ESMART0 桌面时叠加窗口全是 Cluster ----
  Yuv = M2Caps(RKG_DISP_PORT1, MPO_PS_P1_CL0, MPO_LS_P1_4SL, RKG_DISP_WIN_CLUSTER1, &Caps);
  Check(Yuv == 1u && Caps.MaxPlanes == 3u && Caps.MaxRgbPlanes == 3u && Caps.MaxYuvPlanes == 1u && Caps.Caps == 0x00F4u,
        "port 1 with cluster0 on vp1, cluster1 desktop: %u esmart overlay(s), %u plane(s), %u rgb, %u yuv, caps 0x%04X "
        "(want 1, 3, 3, 1, 0x00F4)", Yuv, Caps.MaxPlanes, Caps.MaxRgbPlanes, Caps.MaxYuvPlanes, Caps.Caps);
  Yuv = M2Caps(RKG_DISP_PORT1, MPO_PS_P1_CL0, MPO_LS_P1_4SL_E0, RKG_DISP_WIN_ESMART0, &Caps);
  Check(Yuv == 0u && Caps.MaxPlanes == 3u && Caps.MaxRgbPlanes == 3u && Caps.MaxYuvPlanes == 0u && Caps.Caps == 0x00D4u,
        "port 1 with cluster0 on vp1, esmart0 desktop: %u esmart overlay(s), %u plane(s), %u rgb, %u yuv, caps 0x%04X "
        "(want 0, 3, 3, 0, 0x00D4)", Yuv, Caps.MaxPlanes, Caps.MaxRgbPlanes, Caps.MaxYuvPlanes, Caps.Caps);

  // ---- 背景延迟按新 port mux 算：第二个口仍是 3、算 8；VP0 由 8 变 0，算 14（目标 2 点亮时按它算） ----
  Mux = (MPO_PS_A >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP1)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  Check(RkgDispCalcBgOvlDly(Mux, RKG_DISP_VOP2_NR_MIXERS) == 8u,
        "port 1 port mux %u: bg_ovl_dly %u (want 8)", Mux, RkgDispCalcBgOvlDly(Mux, RKG_DISP_VOP2_NR_MIXERS));
  Mux = (MPO_PS_SPLIT >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP1)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  Check(Mux == 3u && RkgDispCalcBgOvlDly(Mux, RKG_DISP_VOP2_NR_MIXERS) == 8u,
        "port 1 on the split: port mux %u, bg_ovl_dly %u (the vp0 slot moves the first slot, not the cumulative "
        "count)", Mux, RkgDispCalcBgOvlDly(Mux, RKG_DISP_VOP2_NR_MIXERS));
  Mux = (MPO_PS_SPLIT >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  Check(Mux == 0u && RkgDispCalcBgOvlDly(Mux, RKG_DISP_VOP2_NR_MIXERS) == 14u,
        "vp0 (the dp port) on the split: port mux %u, bg_ovl_dly %u (want 14)", Mux,
        RkgDispCalcBgOvlDly(Mux, RKG_DISP_VOP2_NR_MIXERS));
  Check(RkgDispCalcBgOvlDly(2u, RKG_DISP_VOP2_NR_MIXERS) == 10u, "one slot more below vp1 (mux 2): bg_ovl_dly 10");
}

// =====================================================================================================================
// DSP-MPO-CHECK caps：每源的能力
// =====================================================================================================================
// 能力里的两个倍率是 float 出参，内核不用浮点，按 IEEE 754 单精度位型写常量。逐位核对：
//   8.0：符号 0、指数 0x82（= 127 + 3，即 2^3）、尾数 0；
//   1.0：符号 0、指数 0x7F（= 127 + 0，即 2^0）、尾数 0。

// 按一张布局建池并算能力：平面数、桌面窗口与 YUV 平面数的取法与 RkgDispMpoCapsOut 相同（YUV 平面数取
// RkgDispCalcMpoYuvPlanes）。回池里 Esmart 叠加窗口的个数，能力填进 Caps。
static uint32_t
M2Caps (uint32_t Port, uint32_t PortSel, uint32_t LayerSel, uint32_t DeskWin, RKG_DISP_MPO_CAPS *Caps)
{
  RKG_DISP_MPO_POOL_IN In;
  RKG_DISP_MPO_POOL    Pool;
  uint32_t             Yuv;

  memset(&In, 0, sizeof(In));
  In.LayerSel = LayerSel;
  In.PortSel = PortSel;
  In.Port = Port;
  In.Mpo = 1u;
  In.DeskWin = DeskWin;
  (void)RkgDispCalcMpoPool(&In, &Pool);
  Yuv = RkgDispCalcMpoYuvPlanes(&Pool);
  (void)RkgDispCalcMpoCaps(Pool.Planes, Pool.Desktop.Win, Yuv, Caps);
  return Yuv;
}

void
TestMpoCaps (void)
{
  RKG_DISP_MPO_CAPS Caps;
  uint32_t          R;
  uint32_t          Yuv;

  Section("DSP-MPO-CHECK caps");

  Check(RKG_DISP_MPO_STRETCH_8_BITS == 0x41000000u, "stretch 8.0 bits are 0x%08X (want 0x41000000)",
        RKG_DISP_MPO_STRETCH_8_BITS);
  Check((RKG_DISP_MPO_STRETCH_8_BITS >> 31) == 0u && ((RKG_DISP_MPO_STRETCH_8_BITS >> 23) & 0xFFu) == 0x82u &&
            (RKG_DISP_MPO_STRETCH_8_BITS & 0x7FFFFFu) == 0u,
        "stretch 8.0: sign 0, exponent 0x%02X (= 2^3), mantissa 0",
        (RKG_DISP_MPO_STRETCH_8_BITS >> 23) & 0xFFu);
  Check(RKG_DISP_MPO_SHRINK_1_BITS == 0x3F800000u, "shrink 1.0 bits are 0x%08X (want 0x3F800000)",
        RKG_DISP_MPO_SHRINK_1_BITS);
  Check((RKG_DISP_MPO_SHRINK_1_BITS >> 31) == 0u && ((RKG_DISP_MPO_SHRINK_1_BITS >> 23) & 0xFFu) == 0x7Fu &&
            (RKG_DISP_MPO_SHRINK_1_BITS & 0x7FFFFFu) == 0u,
        "shrink 1.0: sign 0, exponent 0x%02X (= 2^0), mantissa 0",
        (RKG_DISP_MPO_SHRINK_1_BITS >> 23) & 0xFFu);

  // 池算出两个平面（第二个口，状态 A）：能力报两个平面，RGB 两个、YUV 0（倍率与平面数 1 的类别无关，桌面窗口传 0）
  R = RkgDispCalcMpoCaps(2u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 2u && Caps.MaxRgbPlanes == 2u && Caps.MaxYuvPlanes == 0u,
        "caps for 2 planes: %u plane(s), %u rgb, %u yuv", Caps.MaxPlanes, Caps.MaxRgbPlanes, Caps.MaxYuvPlanes);
  Check(Caps.Caps ==
            (RKG_DISP_MPO_CAP_VFLIP | RKG_DISP_MPO_CAP_STRETCH_RGB | RKG_DISP_MPO_CAP_BILINEAR |
             RKG_DISP_MPO_CAP_HIGH_FILTER) &&
            Caps.Caps == 0x00D4u,
        "caps bits 0x%04X: vertical flip, stretch rgb, bilinear and better than bilinear filter (no rotation, no h flip, "
        "no yuv)",
        Caps.Caps);
  Check(Caps.MaxStretchBits == 0x41000000u && Caps.MaxShrinkBits == 0x3F800000u,
        "caps multipliers: stretch 0x%08X, shrink 0x%08X", Caps.MaxStretchBits, Caps.MaxShrinkBits);

  // YUV 平面数取池里 Esmart 叠加窗口的个数（RkgDispCalcMpoYuvPlanes）：第一个口 CLUSTER2 桌面的两个叠加窗口是
  // CLUSTER3 与 ESMART2、第二个口 CLUSTER1 桌面只有 ESMART0，两种布局都报一个 YUV 平面并加拉伸 YUV（能力位 0xF4）；
  // 两种 Esmart 桌面布局的叠加窗口全在 Cluster 上，报 0 个 YUV 平面，能力位 0xD4。倍率都是 8.0 放大、1.0 缩小。
  Yuv = M2Caps(RKG_DISP_PORT0, MPO_PS_A, MPO_LS_P0_CL2, RKG_DISP_WIN_CLUSTER2, &Caps);
  Check(Yuv == 1u && Caps.MaxPlanes == 3u && Caps.MaxRgbPlanes == 3u && Caps.MaxYuvPlanes == 1u &&
            Caps.Caps == 0x00F4u && Caps.MaxStretchBits == 0x41000000u && Caps.MaxShrinkBits == 0x3F800000u,
        "port 0 cluster2 desktop: %u esmart overlay(s), caps 0x%04X (stretch yuv added), stretch bits 0x%08X", Yuv,
        Caps.Caps, Caps.MaxStretchBits);
  Yuv = M2Caps(RKG_DISP_PORT1, MPO_PS_A, MPO_LS_P1_CL1, RKG_DISP_WIN_CLUSTER1, &Caps);
  Check(Yuv == 1u && Caps.MaxPlanes == 2u && Caps.MaxRgbPlanes == 2u && Caps.MaxYuvPlanes == 1u &&
            Caps.Caps == 0x00F4u,
        "port 1 cluster1 desktop: %u esmart overlay(s), caps 0x%04X", Yuv, Caps.Caps);
  Yuv = M2Caps(RKG_DISP_PORT0, MPO_PS_A, MPO_LS_A, 0u, &Caps);
  Check(Yuv == 0u && Caps.MaxPlanes == 3u && Caps.MaxRgbPlanes == 3u && Caps.MaxYuvPlanes == 0u &&
            Caps.Caps == 0x00D4u,
        "port 0 esmart2 desktop: %u esmart overlay(s), caps 0x%04X", Yuv, Caps.Caps);
  Yuv = M2Caps(RKG_DISP_PORT1, MPO_PS_A, MPO_LS_A, 0u, &Caps);
  Check(Yuv == 0u && Caps.MaxPlanes == 2u && Caps.MaxYuvPlanes == 0u && Caps.Caps == 0x00D4u,
        "port 1 esmart0 desktop: %u esmart overlay(s), caps 0x%04X", Yuv, Caps.Caps);
  // 池报三个平面（三平面布局）时能力报三个；有 Esmart 叠加窗口时报一个 YUV 平面，倍率不变
  R = RkgDispCalcMpoCaps(3u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 3u && Caps.MaxRgbPlanes == 3u && Caps.MaxYuvPlanes == 0u &&
            Caps.Caps == 0x00D4u && Caps.MaxStretchBits == 0x41000000u,
        "caps for 3 planes: %u plane(s), caps 0x%04X, stretch bits 0x%08X", Caps.MaxPlanes, Caps.Caps,
        Caps.MaxStretchBits);
  // 池不可用（开关 Mpo 为 0，池不排）：平面数与 YUV 平面数都是 0，能力与改前一样全 0，一个叠加平面都不报
  // 平面数 1 时只有层 0：YUV 平面数报 0（没有叠加层可放）
  // 拉伸 RGB、双线性与高于双线性的滤波（不报垂直翻转），倍率按本口桌面窗口的类别——Cluster 4.0、Esmart 8.0
  R = RkgDispCalcMpoCaps(1u, RKG_DISP_WIN_CLUSTER1, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 1u && Caps.MaxRgbPlanes == 1u && Caps.Caps == 0x00D0u &&
            Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_4_BITS && Caps.MaxShrinkBits == RKG_DISP_MPO_SHRINK_1_BITS,
        "caps for 1 plane on a cluster desktop: %u plane(s), caps 0x%04X (stretch rgb, bilinear, high filter), "
        "stretch bits 0x%08X (4.0)", Caps.MaxPlanes, Caps.Caps, Caps.MaxStretchBits);
  R = RkgDispCalcMpoCaps(1u, RKG_DISP_WIN_ESMART0, 0u, &Caps);
  Check(R == 1u && Caps.Caps == 0x00D0u && Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_8_BITS &&
            Caps.MaxShrinkBits == RKG_DISP_MPO_SHRINK_1_BITS,
        "caps for 1 plane on an esmart desktop: caps 0x%04X, stretch bits 0x%08X (8.0)", Caps.Caps,
        Caps.MaxStretchBits);
  // 端口未知（桌面窗口传 0）：没有类别可按，照旧报 1.0（与能力行 unknown 的口径相同）
  R = RkgDispCalcMpoCaps(1u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.Caps == 0x00D0u && Caps.MaxStretchBits == RKG_DISP_MPO_SHRINK_1_BITS,
        "caps for 1 plane with the port unknown: caps 0x%04X, stretch bits 0x%08X (1.0)", Caps.Caps,
        Caps.MaxStretchBits);

  // 池不可用：全 0，一个叠加平面都不报
  R = RkgDispCalcMpoCaps(0u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 0u && Caps.MaxRgbPlanes == 0u && Caps.MaxYuvPlanes == 0u &&
            Caps.Caps == 0u && Caps.MaxStretchBits == 0u && Caps.MaxShrinkBits == 0u,
        "caps for 0 planes (pool off): every field 0");
  // 超过每口上限：回 0 并全 0
  R = RkgDispCalcMpoCaps(RKG_DISP_MPO_MAX_PLANES + 1u, 0u, 0u, &Caps);
  Check(R == 0u && Caps.MaxPlanes == 0u && Caps.Caps == 0u, "caps for %u planes: rejected, every field 0",
        RKG_DISP_MPO_MAX_PLANES + 1u);
  Check(RkgDispCalcMpoCaps(2u, 0u, 0u, NULL) == 0u, "caps with a null output: rejected");
}

void
TestMpoDefaults (void)
{
  RKG_DISP_MPO_DRVCAPS     Dc;
  RKG_DISP_MPO_POOL_IN     PoolIn;
  RKG_DISP_MPO_POOL        P0;
  RKG_DISP_MPO_POOL        P1;
  RKG_DISP_MPO_POSTCOMP_IN Pc;
  uint32_t                 Desk;
  uint32_t                 R;

  Section("DSP-MPO-CHECK defaults");

  // ---- 1. DeskCluster 没写在注册表里时跟着 Mpo ----
  Check(RkgDispCalcDeskClusterDefault(1u) == (RKG_DISP_DESK_CL_VP0 | RKG_DISP_DESK_CL_VP1),
        "Mpo 1 (the new default): DeskCluster defaults to 3, both desktops on cluster windows");
  Check(RkgDispCalcDeskClusterDefault(0u) == 0u, "Mpo 0: DeskCluster defaults to 0, the esmart desktops stay (fallback)");
  Check(RkgDispCalcDeskClusterDefault(2u) == 0u,
        "Mpo 2 (probe, check allows one plane): DeskCluster defaults to 0, no window switch for a third plane");
  Check(RkgDispCalcDeskClusterDefault(7u) == 3u, "Mpo 7 (an undefined non-zero value is the pool mode): DeskCluster 3");

  // ---- 2. DRIVERCAPS 的两项 ----
  // 接口 3.2 包的板上输入：Mpo 0，池都按 0 算（开关 0 时 RkgDispMpoPoolPlanes 回 0）
  R = RkgDispCalcMpoDriverCaps(32u, 0u, 0u, 0u, &Dc);
  Check(R == 1u && Dc.Support == 1u && Dc.MaxPlanes == 1u && Dc.Reason == RKG_DISP_MPO_DC_PRIMARY,
        "WDDM 3.2, Mpo 0: support %u, max %u plane(s), reason %u (primary only, so dxgkrnl calls the driver's check)",
        Dc.Support, Dc.MaxPlanes, Dc.Reason);
  R = RkgDispCalcMpoDriverCaps(30u, 0u, 0u, 0u, &Dc);
  Check(R == 0u && Dc.Support == 0u && Dc.MaxPlanes == 0u && Dc.Reason == RKG_DISP_MPO_DC_OFF,
        "WDDM 3.0, Mpo 0: not reported (unchanged)");
  R = RkgDispCalcMpoDriverCaps(30u, 1u, 1u, 2u, &Dc);
  Check(R == 1u && Dc.MaxPlanes == 2u && Dc.Reason == RKG_DISP_MPO_DC_POOL,
        "WDDM 3.0, Mpo 1 with the esmart desktops (port 0 pool 1, port 1 pool 2): max %u plane(s) by the pool",
        Dc.MaxPlanes);
  R = RkgDispCalcMpoDriverCaps(30u, 1u, 3u, 3u, &Dc);
  Check(R == 1u && Dc.MaxPlanes == 3u && Dc.Reason == RKG_DISP_MPO_DC_POOL,
        "WDDM 3.0, Mpo 1 with the cluster desktops (3 and 3): max %u plane(s), as on the board", Dc.MaxPlanes);
  R = RkgDispCalcMpoDriverCaps(32u, 1u, 3u, 3u, &Dc);
  Check(R == 1u && Dc.MaxPlanes == 3u && Dc.Reason == RKG_DISP_MPO_DC_POOL,
        "WDDM 3.2, Mpo 1 with the cluster desktops: max %u plane(s) by the pool", Dc.MaxPlanes);
  R = RkgDispCalcMpoDriverCaps(30u, 1u, 1u, 1u, &Dc);
  Check(R == 0u && Dc.Reason == RKG_DISP_MPO_DC_OFF, "WDDM 3.0, Mpo 1 but both pools at 1 plane: not reported");
  R = RkgDispCalcMpoDriverCaps(32u, 1u, 1u, 1u, &Dc);
  Check(R == 1u && Dc.MaxPlanes == 1u && Dc.Reason == RKG_DISP_MPO_DC_PRIMARY,
        "WDDM 3.2, Mpo 1 but both pools at 1 plane: primary only");
  R = RkgDispCalcMpoDriverCaps(30u, 2u, 2u, 2u, &Dc);
  Check(R == 1u && Dc.MaxPlanes == 2u && Dc.Reason == RKG_DISP_MPO_DC_POOL,
        "WDDM 3.0, Mpo 2 (probe): caps follow the pool, max %u", Dc.MaxPlanes);
  R = RkgDispCalcMpoDriverCaps(30u, 1u, 0u, 9u, &Dc);
  Check(R == 1u && Dc.MaxPlanes == RKG_DISP_MPO_MAX_PLANES, "a pool count above the per-port limit is clamped to %u",
        Dc.MaxPlanes);
  Check(RkgDispCalcMpoDriverCaps(32u, 0u, 0u, 0u, NULL) == 0u, "no output: 0");

  // ---- 3. 缺省配置（Mpo 1、DeskCluster 跟着取 3、HwCursor 1）下两个口的池 ----
  Desk = RkgDispCalcDeskClusterDefault(1u);
  memset(&PoolIn, 0, sizeof(PoolIn));
  // 两个口都换到 Cluster 桌面、各自写定层序之后：第一个口的高 16 位 0x7456，第二个口的低 16 位 0x3120
  PoolIn.LayerSel = (MPO_LS_P0_CL2 & 0xFFFF0000u) | (MPO_LS_P1_CL1 & 0xFFFFu);
  PoolIn.PortSel = 0xa5a47738u;
  PoolIn.HwCursor = 1u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskCluster = Desk;
  PoolIn.Port = RKG_DISP_PORT1;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER1;
  (void)RkgDispCalcMpoPool(&PoolIn, &P1);
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;          // 接管之后换窗确认才换到 CLUSTER2
  (void)RkgDispCalcMpoPool(&PoolIn, &P0);
  Check(P1.Planes == 2u && P1.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && P1.Overlay.Win == RKG_DISP_WIN_ESMART0 &&
            P1.Overlay2.Win == 0u,
        "default, port 1: %u planes, cluster1 desktop, overlay esmart0 (esmart1 is the cursor window)", P1.Planes);
  Check(P0.Planes == 3u && P0.Desktop.Win == RKG_DISP_WIN_CLUSTER2 && P0.Overlay.Win == RKG_DISP_WIN_CLUSTER3 &&
            P0.Overlay2.Win == RKG_DISP_WIN_ESMART2,
        "default, port 0 with the hardware cursor: %u planes, cluster2 desktop, overlays cluster3 and esmart2 (esmart3 "
        "stays with the cursor)", P0.Planes);
  Check(P0.Desktop.Win != RKG_DISP_WIN_ESMART3 && P0.Overlay.Win != RKG_DISP_WIN_ESMART3 &&
            P0.Overlay2.Win != RKG_DISP_WIN_ESMART3,
        "default, port 0: the pool never takes esmart3 (the cursor layer is not written by the overlay path)");
  R = RkgDispCalcMpoDriverCaps(30u, 1u, P0.Planes, P1.Planes, &Dc);
  Check(R == 1u && Dc.MaxPlanes == 3u, "default on WDDM 3.0: max %u plane(s), the three planes the system needs for "
        "windowed overlays", Dc.MaxPlanes);
  // 第一个口还在 ESMART2（换窗之前或换窗没成功，层序是状态 A）时池按 ESMART2 桌面的缺省布局算：层 1 CLUSTER3、
  // 层 2 CLUSTER2，光标开着也是三个平面
  PoolIn.DeskWin = RKG_DISP_WIN_ESMART2;
  PoolIn.LayerSel = MPO_LS_A;
  (void)RkgDispCalcMpoPool(&PoolIn, &P0);
  Check(P0.Planes == 3u && P0.Desktop.Win == RKG_DISP_WIN_ESMART2 && P0.Overlay.Win == RKG_DISP_WIN_CLUSTER3 &&
            P0.Overlay2.Win == RKG_DISP_WIN_CLUSTER2,
        "port 0 before the switch (or when it did not take): esmart2 desktop, cluster3 and cluster2 below it, %u plane(s)",
        P0.Planes);

  // ---- 4. 第一个口换窗的前置：缺省 Mpo 1 时换，Mpo 0 时不写第一个口 ----
  Check(RkgDispCalcPort0DeskFwdPlan(1u, 0u, 1u, 1u, RkgDispCalcDeskClusterDefault(1u), RKG_DISP_WIN_ESMART2, NULL) ==
            RKG_DISP_DESK_R_OK,
        "default Mpo 1: port 0's desktop switch to cluster2 goes ahead (taken over, vp2 on, snapshot complete)");
  Check(RkgDispCalcPort0DeskFwdPlan(1u, 0u, 1u, 1u, RkgDispCalcDeskClusterDefault(0u), RKG_DISP_WIN_ESMART2, NULL) ==
            RKG_DISP_DESK_R_OFF,
        "Mpo 0: switch off, no port 0 write (the fallback keeps the firmware's esmart2)");
  Check(RkgDispCalcPort0DeskFwdPlan(1u, 1u, 1u, 1u, RkgDispCalcDeskClusterDefault(1u), RKG_DISP_WIN_ESMART2, NULL) ==
            RKG_DISP_DESK_R_STANDBY,
        "default Mpo 1 with vp2 in standby (the clone entry): no switch, the same preconditions as with the registry "
        "value");

  // ---- 5. 恒等的合成后参数 ----
  memset(&Pc, 0, sizeof(Pc));
  Pc.SrcRight = 1920;
  Pc.SrcBottom = 1080;
  Pc.DstRight = 1920;
  Pc.DstBottom = 1080;
  Pc.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Pc.ModeWidth = 1920u;
  Pc.ModeHeight = 1080u;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 1u, "post composition 0,0,1920,1080 -> same, identity: accepted");
  Pc.Rotation = 0u;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 1u, "rotation 0 (unset) with equal rects: accepted");
  Pc.ModeWidth = 0u;
  Pc.ModeHeight = 0u;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 1u, "mode not committed yet: the size is not compared");
  Pc.ModeWidth = 1920u;
  Pc.ModeHeight = 1080u;
  Pc.Rotation = 2u;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 0u, "rotation 90: rejected");
  Pc.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Pc.Flags = 1u;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 0u, "vertical flip: rejected");
  Pc.Flags = 0u;
  Pc.SrcRight = 1280;
  Pc.SrcBottom = 720;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 0u, "1280x720 composed onto 1920x1080 (scaling): rejected");
  Pc.DstRight = 1280;
  Pc.DstBottom = 720;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 0u, "1280x720 -> 1280x720 on a 1920x1080 mode (only a part): rejected");
  Pc.SrcLeft = 10;
  Pc.SrcRight = 1930;
  Pc.SrcBottom = 1080;
  Pc.DstLeft = 10;
  Pc.DstRight = 1930;
  Pc.DstBottom = 1080;
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 0u, "equal rects that do not start at 0,0: rejected");
  memset(&Pc, 0, sizeof(Pc));
  Check(RkgDispCalcMpoPostCompIdentity(&Pc) == 0u, "all-zero entry (empty rect): rejected");
  Check(RkgDispCalcMpoPostCompIdentity(NULL) == 0u, "no input: rejected");
}

// =====================================================================================================================
// DSP-MPO-POOL apply：混合槽划分的两笔怎么生效（置不置 OVL_CTRL bit28 两条路径）
// =====================================================================================================================
// 上下文建立时第一个口（VP2）可能没有被固件点亮（固件的接管跳过是正常路径），两个共享寄存器按 OVL_CTRL [31:30]
// 选定的那个 VP 的帧同步生效，那个 VP 不出帧时写进去的值留在影子寄存器里，本口 CFG_DONE 也不自清；软件却已经把
// 新值记进 OvlPortSel，池与混合器会按 1～3 算而硬件仍是 0～3。驱动的写法是置 OVL_CTRL 的 bit28（立即生效）、
// 把两笔一笔写完，再把 bit28 恢复成写前的值（恢复是本驱动的选择，后续的帧同步写组依赖它为 0；参考只置位、不恢复
// [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:857-880]）；读回不是
// 新值时丢掉两格的记录，下一次从硬件取。驱动文件带内核头，主机单测链不进来，这里用同一组常量与影子寄存器的模型
// 核对：两条路径做同一个提交，差别只在 OVL_CTRL 的 bit28 置没置起。
void
TestMpoSlotSplitApply (void)
{
  RKG_DISP_WIN_WRITE Pen;
  uint32_t           OvlCtrl = 0x00000002u;     // 写前读到的 OVL_CTRL：bit1 是第二个口的 YUV 合成位（固件残留）
  uint32_t           OvlImd = OvlCtrl | RKG_DISP_VOP2_OVL_CTRL_REGDONE_IMD;
  uint32_t           PortSel;

  Section("DSP-MPO-POOL apply");
  Check(OvlImd == 0x10000002u && (OvlImd & RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(RKG_DISP_VP1)) != 0u,
        "ovl_ctrl with bit28: 0x%08X (the yuv bits of the vps are kept), then restored to 0x%08X", OvlImd, OvlCtrl);

  Pen.Off = RKG_DISP_VOP2_OVL_PORT_SEL;
  Pen.Mask = RKG_DISP_LAYER_ANY;
  Pen.Val = MPO_PS_SPLIT;

  // 置起 bit28：OVL_CTRL 这一笔先落地（ShadowSet 表示读回已带 bit28），写完整组立即生效，读回是新值，待生效值也是
  // 新值（驱动的两格记录保留）。
  ShadowReset();
  ShadowSet(RKG_DISP_VOP2_OVL_PORT_SEL, MPO_PS_A);
  ShadowSet(RKG_DISP_VOP2_OVL_CTRL, OvlImd);
  ShadowApply(&Pen, 1u, 0, NULL);
  ShadowCommit();
  PortSel = ShadowRead(RKG_DISP_VOP2_OVL_PORT_SEL);
  Check(PortSel == MPO_PS_SPLIT && gShadowPend[RKG_DISP_VOP2_OVL_PORT_SEL / 4u] == MPO_PS_SPLIT,
        "bit28 set: ovl_port_sel reads back 0x%08X, the record holds 0x%08X", PortSel,
        gShadowPend[RKG_DISP_VOP2_OVL_PORT_SEL / 4u]);

  // 不置 bit28（第一个口没点亮、没有帧同步）：同一个提交不取走待生效值，读回还是旧值；新值留在影子里，驱动丢掉
  // 两格记录，下一次从硬件取，池与混合器按硬件值算（第二个口仍是 0～3）。
  ShadowReset();
  ShadowSet(RKG_DISP_VOP2_OVL_PORT_SEL, MPO_PS_A);
  ShadowSet(RKG_DISP_VOP2_OVL_CTRL, OvlCtrl);
  ShadowApply(&Pen, 1u, 0, NULL);
  ShadowCommit();
  PortSel = ShadowRead(RKG_DISP_VOP2_OVL_PORT_SEL);
  Check(PortSel == MPO_PS_A && gShadowPend[RKG_DISP_VOP2_OVL_PORT_SEL / 4u] == MPO_PS_SPLIT,
        "bit28 clear: ovl_port_sel reads back 0x%08X, the record still holds 0x%08X and the pool takes the hardware "
        "value (vp1 slots 0..3)", PortSel, gShadowPend[RKG_DISP_VOP2_OVL_PORT_SEL / 4u]);
}

// =====================================================================================================================
// DSP-MPO-POOL pool regs：池按哪两笔算（qai 的回答按"目标 2 不在已提交拓扑"）
// =====================================================================================================================
// 三组输入：目标 2 在已提交拓扑的两笔（0x74563120 / 0xA5A47730）与不在拓扑的两笔（0x74563102 / 0xA5A57738），
// 第二个口的桌面记录都是 CLUSTER1（`DeskCluster` 缺省 3 时它换过窗）。两组值都是开发板实测的状态 A（0x76543210 /
// 0xA5A47738）按 docs/display/mpo/layer-pool/platform.md 的算式算出来的。
// 回答行的六位与 qai.c 的 VERSION 应答同一套：VALID 0x1、LUID 0x2、AFBC_KNOWN 0x4、AFBC_SCANOUT 0x8、
// AFBC_OVL_KNOWN 0x10、AFBC_OVL_SCANOUT 0x20；没有 OVL_SCANOUT 时 bit 7..6 是第一个不满足的口号、bit 11..8 是它的
// 第一层叠加窗口编号。开发板实测的旧读数 0x25f 由第三组重算出来：低六位 0x1f + 口号 1（<< 6）+ 窗口 ESMART0 2
// （<< 8），见 docs/d3d-umd/present/afbc-primary/README.md 的"按资源种类分两位"一节；改后按"目标 2 不在"回答，同一块
// 板上是 0x3f。
static uint32_t
M40AnswerFlags (uint32_t Scanout, uint32_t Overlay, uint32_t BadPort, uint32_t BadWin)
{
  uint32_t Flags = RKGPU_ADAPTER_HW_F_VALID | RKGPU_ADAPTER_HW_F_LUID | RKGPU_ADAPTER_HW_F_AFBC_KNOWN |
                   RKGPU_ADAPTER_HW_F_AFBC_OVL_KNOWN;

  if (Scanout != 0u) {
    Flags |= RKGPU_ADAPTER_HW_F_AFBC_SCANOUT;
  }
  if (Overlay != 0u) {
    Flags |= RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT;
  } else {
    Flags |= ((BadPort & RKGPU_ADAPTER_HW_AFBC_OVL_PORT_MASK) << RKGPU_ADAPTER_HW_AFBC_OVL_PORT_SHIFT) |
             ((BadWin & RKGPU_ADAPTER_HW_AFBC_OVL_WIN_MASK) << RKGPU_ADAPTER_HW_AFBC_OVL_WIN_SHIFT);
  }
  return Flags;
}

// 两个口的池与回答行按同一组两笔算一遍，回 hw.flags 的低六位。DeskWin0/DeskWin1 是两个口"当前桌面窗口"的记录。
static uint32_t
M40Answer (uint32_t LayerSel, uint32_t PortSel, uint32_t NoTopology, uint32_t DeskWin0, uint32_t DeskWin1,
           uint32_t *BadPortOut, uint32_t *LayerSelOut, uint32_t *PortSelOut)
{
  RKG_DISP_MPO_SPLIT_IN  Si;
  RKG_DISP_MPO_POOL_REGS Regs;
  RKG_DISP_MPO_POOL_IN   In;
  RKG_DISP_MPO_POOL      Pool0;
  RKG_DISP_MPO_POOL      Pool1;
  uint32_t               Scanout;
  uint32_t               Ovl;
  uint32_t               BadPort = 0u;
  uint32_t               BadWin = 0u;

  M28SplitIn(&Si, LayerSel, PortSel, NoTopology, 1u, DeskWin1, 0u);
  (void)RkgDispCalcMpoPoolRegs(&Si, &Regs);
  *LayerSelOut = Regs.LayerSel;
  *PortSelOut = Regs.PortSel;
  memset(&In, 0, sizeof(In));
  In.LayerSel = Regs.LayerSel;
  In.PortSel = Regs.PortSel;
  In.Port = RKG_DISP_PORT0;
  In.Mpo = 1u;
  In.DeskWin = DeskWin0;
  (void)RkgDispCalcMpoPool(&In, &Pool0);
  In.Port = RKG_DISP_PORT1;
  In.DeskWin = DeskWin1;
  (void)RkgDispCalcMpoPool(&In, &Pool1);
  Scanout = RkgDispCalcAfbcScanout(Pool0.Desktop.Win, Pool1.Desktop.Win, &BadPort);
  Ovl = RkgDispCalcAfbcOverlayScanout(1u, Pool0.Overlay.Win, 1u, Pool1.Overlay.Win, &BadPort, &BadWin);
  *BadPortOut = BadPort;
  return M40AnswerFlags(Scanout, Ovl, BadPort, BadWin) & 0x3Fu;
}

void
TestMpoPoolRegs (void)
{
  RKG_DISP_MPO_SPLIT_IN  Si;
  RKG_DISP_MPO_POOL_REGS Regs;
  RKG_DISP_MPO_POOL_IN   In;
  RKG_DISP_MPO_POOL      Pool;
  uint32_t               R;
  uint32_t               F;
  uint32_t               BadPort = 0u;
  uint32_t               Ls = 0u;
  uint32_t               Ps = 0u;

  Section("DSP-MPO-POOL pool regs");

  // ---- 第一组：现值是"目标 2 在已提交拓扑"的两笔，按"不在"算 → 0x74563102 / 0xA5A57738 ----
  M28SplitIn(&Si, MPO_LS_P1_3SL, MPO_PS_SPLIT, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoPoolRegs(&Si, &Regs);
  Check(R == 1u && Regs.NoTopology == 1u && Regs.LayerSel == MPO_LS_P1_4SL && Regs.PortSel == MPO_PS_P1_CL0 &&
            Regs.OrderResult == RKG_DISP_MPO_ORD_OK,
        "target 2 in the topology on 0x%08X / 0x%08X: the pool reads 0x%08X / 0x%08X (want 0x%08X / 0x%08X, no "
        "topology %u, order %s)",
        MPO_LS_P1_3SL, MPO_PS_SPLIT, Regs.LayerSel, Regs.PortSel, MPO_LS_P1_4SL, MPO_PS_P1_CL0, Regs.NoTopology,
        RkgDispCalcMpoLayerOrderName(Regs.OrderResult));
  // 第二个口的池按这两笔算：三个平面，第一层叠加 CLUSTER0（桌面 CLUSTER1 槽 2、层 2 ESMART0 槽 0）
  memset(&In, 0, sizeof(In));
  In.LayerSel = Regs.LayerSel;
  In.PortSel = Regs.PortSel;
  In.Port = RKG_DISP_PORT1;
  In.Mpo = 1u;
  In.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoPool(&In, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u && Pool.Reason == RKG_DISP_MPO_R_OK &&
            Pool.FirstSlot == 0u && Pool.LastSlot == 3u,
        "port 1 on those values: %u plane(s) on slots %u..%u (reason %s)", Pool.Planes, Pool.FirstSlot,
        Pool.LastSlot, RkgDispCalcMpoPoolName(Pool.Reason));
  CheckPoolWin("port 1 on those values layer 1", &Pool.Overlay, RKG_DISP_WIN_CLUSTER0, 0x1000u, 1u, 0x650u, 0u, 0x02u,
               0x03u);
  // 回答行的六位：两个口的桌面记录 CLUSTER2、CLUSTER1 都是 Cluster（0x8），第一层叠加 CLUSTER3 与 CLUSTER0 也都是
  // Cluster（0x20）→ 低六位 0x3f
  F = M40Answer(MPO_LS_P1_3SL, MPO_PS_SPLIT, 1u, RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_CLUSTER1, &BadPort, &Ls, &Ps);
  Check(F == 0x3Fu && Ls == MPO_LS_P1_4SL && Ps == MPO_PS_P1_CL0,
        "the answer line on 0x%08X / 0x%08X: the pool takes 0x%08X / 0x%08X, hw.flags low six bits 0x%02X (want "
        "0x3F: both ports' desktop window and the first overlay window (cluster3, cluster0) are cluster windows)",
        MPO_LS_P1_3SL, MPO_PS_SPLIT, Ls, Ps, F);

  // ---- 第二组：现值已经是"不在"的两笔，按"不在"算 → 两笔不变，回答行同上 ----
  M28SplitIn(&Si, MPO_LS_P1_4SL, MPO_PS_P1_CL0, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoPoolRegs(&Si, &Regs);
  Check(R == 1u && Regs.NoTopology == 1u && Regs.LayerSel == MPO_LS_P1_4SL && Regs.PortSel == MPO_PS_P1_CL0,
        "target 2 out of the topology on 0x%08X / 0x%08X: the pool reads the same two values (0x%08X / 0x%08X)",
        MPO_LS_P1_4SL, MPO_PS_P1_CL0, Regs.LayerSel, Regs.PortSel);
  F = M40Answer(MPO_LS_P1_4SL, MPO_PS_P1_CL0, 1u, RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_CLUSTER1, &BadPort, &Ls, &Ps);
  Check(F == 0x3Fu && Ls == MPO_LS_P1_4SL && Ps == MPO_PS_P1_CL0,
        "the answer line on 0x%08X / 0x%08X: hw.flags low six bits 0x%02X (want 0x3F)", MPO_LS_P1_4SL, MPO_PS_P1_CL0, F);
  // 开关 DpPort 为 0（目标 2 永不进拓扑）：调用方也传 1，划分里的 DpPort 结论相同
  M28SplitIn(&Si, MPO_LS_P1_3SL, MPO_PS_SPLIT, 1u, 0u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoPoolRegs(&Si, &Regs);
  Check(R == 1u && Regs.NoTopology == 1u && Regs.LayerSel == MPO_LS_P1_4SL && Regs.PortSel == MPO_PS_P1_CL0,
        "DpPort 0 with the flag: the pool still takes 0x%08X / 0x%08X (no topology %u)", Regs.LayerSel, Regs.PortSel,
        Regs.NoTopology);
  // NoTopology 为 0 时 DpPort 不参与：两笔原样。DpPort 0 时启动写的就是"不在"的两笔，按现值算得到同一个池
  M28SplitIn(&Si, MPO_LS_P1_3SL, MPO_PS_SPLIT, 0u, 0u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoPoolRegs(&Si, &Regs);
  Check(R == 1u && Regs.NoTopology == 0u && Regs.LayerSel == MPO_LS_P1_3SL && Regs.PortSel == MPO_PS_SPLIT,
        "DpPort 0 without the flag: the two values stay as they are (0x%08X / 0x%08X, no topology %u)",
        Regs.LayerSel, Regs.PortSel, Regs.NoTopology);

  // ---- 第三组：现值是"目标 2 在已提交拓扑"的两笔，按现值算（NoTopology 0）→ 第二个口两个平面、第一层叠加
  // ESMART0，回答行是开发板实测的旧读数 0x25f ----
  M28SplitIn(&Si, MPO_LS_P1_3SL, MPO_PS_SPLIT, 0u, 1u, RKG_DISP_WIN_CLUSTER1, 0u);
  R = RkgDispCalcMpoPoolRegs(&Si, &Regs);
  Check(R == 1u && Regs.NoTopology == 0u && Regs.LayerSel == MPO_LS_P1_3SL && Regs.PortSel == MPO_PS_SPLIT &&
            Regs.OrderResult == RKG_DISP_MPO_ORD_OK,
        "no topology flag on 0x%08X / 0x%08X: the pool keeps the present two values (0x%08X / 0x%08X, no topology %u)",
        MPO_LS_P1_3SL, MPO_PS_SPLIT, Regs.LayerSel, Regs.PortSel, Regs.NoTopology);
  memset(&In, 0, sizeof(In));
  In.LayerSel = Regs.LayerSel;
  In.PortSel = Regs.PortSel;
  In.Port = RKG_DISP_PORT1;
  In.Mpo = 1u;
  In.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoPool(&In, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.Planes == 2u && Pool.Reason == RKG_DISP_MPO_R_NO_OVER2 &&
            Pool.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "port 1 on the present values: %u plane(s), layer 1 %s (reason %s)", Pool.Planes,
        RkgDispCalcMpoWinLabel(Pool.Overlay.Win), RkgDispCalcMpoPoolName(Pool.Reason));
  // 回答行的旧读数：低六位 0x1f（没有 OVL_SCANOUT），口号 1 与窗口 ESMART0（2）写进 bit 7..6 与 bit 11..8 → 0x25f
  F = M40Answer(MPO_LS_P1_3SL, MPO_PS_SPLIT, 0u, RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIN_CLUSTER1, &BadPort, &Ls, &Ps);
  Check(F == 0x1Fu && BadPort == RKG_DISP_PORT1,
        "the answer line on the present values: hw.flags low six bits 0x%02X (want 0x1F), port %u in bit 7..6, so the "
        "whole word is 0x%03X (the board reading on the firmware layout before cluster0 moved into the second port's "
        "pool)", F, BadPort, M40AnswerFlags(1u, 0u, BadPort, RKG_DISP_WIN_ESMART0));
  // 空指针：两笔按入参原样，不去猜
  Check(RkgDispCalcMpoPoolRegs(NULL, &Regs) == 0u && Regs.NoTopology == 0u && Regs.LayerSel == 0u,
        "null input: nothing computed, the two values are 0");
  M28SplitIn(&Si, MPO_LS_P1_3SL, MPO_PS_SPLIT, 1u, 1u, RKG_DISP_WIN_CLUSTER1, 0u);
  Check(RkgDispCalcMpoPoolRegs(&Si, NULL) == 0u, "null output: no write");
}
