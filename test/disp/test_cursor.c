// test_cursor.c：hosttest_disp 的用例之一，覆盖硬件光标——图层绑定与写表、形状、位置裁剪、IOVA、写回之后的重绑、
//   开关门、两个口，以及开关与光标的读 ID。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，同 test/hosttest_disp.c、其余 test/disp/test_*.c 与 driver 下的
//   显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）；节的先后由 hosttest_disp.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_disp.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-DISP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// =====================================================================================================================
// DSP-SCAN-CURS cursor layer：硬件光标图层的绑定计划、写表与撤回
// =====================================================================================================================
// 驱动的走法（dispout_vop2.c 的光标图层一段，两个口同一条路径）：按两个共享寄存器最后写入的值算计划
// （RkgDispCalcCursorPlan：光标是本口最上层的普通平面）；写前读出撤回值（混合器的四个 Alpha、CTRL1）；写组是混合器的四个
// Alpha 与关着的窗口 11 笔（读通道号按表并进 CTRL1，RkgDispCalcWinTableIds），一笔 CFG_DONE。撤回：关窗口、提交，四个
// Alpha 与两个读通道号写回绑定前的值、再提交；层序、bg_dly、预扫描不写。这里用一组假寄存器照这个顺序走。
// 板上值：
//   * 状态 A：OVL_LAYER_SEL 0x76543210、OVL_PORT_SEL 0xa5a47738、PRE_SCAN_HTIMING 0x03F3002C、BG_MIX_CTRL 0x34000000；
//     同一组按项表掩码取的快照值 76540000、a0000700、03f3002c、34000000。
//   * 状态 B：OVL_LAYER_SEL 0x75643120、OVL_PORT_SEL 0xE4E47531，ESMART3 的 REGION0_CTRL 0（WIN_EN 0）；这份转储取自 Linux（Armbian）会话。
//   * 同一转储里 0x650、0x660、0x670 三个混合器都是 00FF0124 00FF0060 00000024 00000074，0x680～0x6BC 全 0，由 Linux 驱动写入；
//     当时 VP0、VP1 各开 CLUSTER（zpos 0）与 ESMART 光标（zpos 1）。
//   * 第 2 段的块 pa 0xDEC20000、128 MB，光标缓冲在块尾 0xE6C10000。
//   * 开发板 10-24 第一次绑定写的是 0x660（VP1 的混合器 1，VP1 在待机），四个 Alpha 读不回。
//   状态 A 下 0x6A0、0x6B0 与 ESMART3 的 CTRL0 都没有读数：假寄存器的 0x6B0～0x6BC 与 CTRL0 取 0（Windows 开机时 0x660～0x66C
//   读 0），桌面的 0x6A0、0x6A4 取 Linux 的值，只为核对撤回不碰它，都是设想值 [推断]。
#define D41_LAYER_A   0x76543210u
#define D41_PORT_A    0xa5a47738u
#define D41_PRESCAN   0x03F3002Cu
// 光标 6 项不是表尾（后面还有 Cluster 2×10 项与混合器 8 项），正向下标按各块项数倒推。
#define D41_SNAP_CURSOR_BASE (RKG_DISP_SNAP_ITEM_COUNT - RKG_DISP_SNAP_GRF_COUNT - RKG_DISP_SNAP_WIN_MIXER_COUNT - \
                              2u * RKG_DISP_SNAP_WIN_CLUSTER_COUNT - RKG_DISP_SNAP_WIN_CURSOR_COUNT)
#define D41_BGMIX     0x34000000u
#define D41_LAYER_B   0x75643120u
#define D41_PORT_B    0xE4E47531u
#define D41_CURSOR_PA 0xE6C10000ull

// 一组假的 VOP2 寄存器：光标改到与比对的那几个。
#define D41_REGS 26u
typedef struct {
  uint32_t Off[D41_REGS];
  uint32_t Val[D41_REGS];
} D41_VOP2;

static uint32_t *
D41Reg (D41_VOP2 *V, uint32_t Off)
{
  uint32_t i;

  for (i = 0u; i < D41_REGS; i++) {
    if (V->Off[i] == Off) {
      return &V->Val[i];
    }
  }
  return NULL;
}

// 状态 A 的固件值：四个共享与 VP 级寄存器取板上读数；桌面混合器 5 的 0x6A0、0x6A4 与光标混合器 6 的 0x6B0～0x6BC 是设想值
// （见节首），ESMART3 整块（0x1E00..0x1E3C）全 0。
static void
D41Firmware (D41_VOP2 *V)
{
  static const uint32_t kOff[10] = { 0x604u, 0x608u, 0xE30u, 0x6E8u, 0x6A0u, 0x6A4u, 0x6B0u, 0x6B4u, 0x6B8u, 0x6BCu };
  static const uint32_t kVal[10] = { D41_LAYER_A, D41_PORT_A, D41_PRESCAN, D41_BGMIX, 0x00FF0124u, 0x00FF0060u,
                                     0u, 0u, 0u, 0u };
  uint32_t i;

  memset(V, 0, sizeof(*V));
  for (i = 0u; i < 10u; i++) {
    V->Off[i] = kOff[i];
    V->Val[i] = kVal[i];
  }
  for (i = 0u; i < 16u; i++) {
    V->Off[10u + i] = 0x1E00u + 4u * i;
  }
}

// 绑定之后的读回比对（RkgDispCalcReadbackMismatch），三组按驱动的顺序排：先光标混合器的四个 Alpha，再 ESMART3 的 11 笔。
// 窗口的写入值与读回值取板上一次绑定，读回里只有 REGION0_CTRL 的格式那一笔不同（写 0、读回最终值 1）。
// 那一版写的是 0x660、没打出 Alpha 的读回；同一次开机的
// 快照里这四个寄存器是 0，"读回仍是 0"是设想值 [推断]。比对只看下标，与偏移是 0x660 还是 0x6B0 无关。
static void
D41Readback (void)
{
  static const uint32_t kWrote[RKG_DISP_LAYER_WRITES] = { 0x00000000u, 0x00000044u, 0x0000D0C0u, 0x00000000u, 0x00000040u,
                                                          0xE6C10000u, 0x003F003Fu, 0x003F003Fu, 0x00000000u, 0x00000001u,
                                                          0x00000004u };
  static const uint32_t kRb[RKG_DISP_LAYER_WRITES] = { 0x00000000u, 0x00000044u, 0x0000D0C0u, 0x00000001u, 0x00000040u,
                                                       0xE6C10000u, 0x003F003Fu, 0x003F003Fu, 0x00000000u, 0x00000001u,
                                                       0x00000004u };
  RKG_DISP_CURSOR_PLAN Plan;
  RKG_DISP_WIN_WRITE   Wr[RKG_DISP_LAYER_WRITES];
  uint32_t             Off[RKG_DISP_CURSOR_CHECKS];
  uint32_t             Wrote[RKG_DISP_CURSOR_CHECKS];
  uint32_t             Rb[RKG_DISP_CURSOR_CHECKS];
  uint32_t             Three[3] = { 0x1E10u, 0x1E10u, 0x1E10u };
  uint32_t             Bits;
  uint32_t             N;
  uint32_t             i;

  (void)RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan);
  {
    RKG_DISP_WIN_GEOM GeomId;                    // 1:1 的窗口几何（64×64、行距 256）

    RkgDispCalcGeomIdentity(RKG_DISP_CURSOR_SIZE, RKG_DISP_CURSOR_SIZE, RKG_DISP_CURSOR_PITCH, &GeomId);
    N = RkgDispCalcLayerWindowWrites(RKG_DISP_CURSOR_WINDOW, D41_CURSOR_PA, &GeomId, Wr, RKG_DISP_LAYER_WRITES);
  }
  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    Off[i] = Plan.AlphaOff + 4u * i;
    Wrote[i] = RkgDispCursorAlphaVal[i];
    Rb[i] = RkgDispCursorAlphaVal[i];
  }
  for (i = 0u; i < RKG_DISP_LAYER_WRITES; i++) {
    Off[RKG_DISP_MIX_ALPHA_REGS + i] = Wr[i].Off;
    Wrote[RKG_DISP_MIX_ALPHA_REGS + i] = kWrote[i];
    Rb[RKG_DISP_MIX_ALPHA_REGS + i] = kRb[i];
  }
  Check(RKG_DISP_CURSOR_CHECKS == 15u && N == RKG_DISP_LAYER_WRITES && Off[0] == 0x6B0u && Off[3] == 0x6BCu &&
        Off[7] == 0x1E10u && Off[13] == 0x1E10u,
        "readback list: 4 alpha at 0x6b0..0x6bc (mixer 6) then the 11 esmart3 writes, region0_ctrl at items 7 and 13");
  Bits = RkgDispCalcReadbackMismatch(Off, Wrote, Rb, RKG_DISP_CURSOR_CHECKS);
  Check(Bits == 0u, "board bind, alpha read back as written: region0_ctrl written 0 then 1, read 1 -> no mismatch "
        "(bits 0x%04x)", Bits);

  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    Rb[i] = 0u;
  }
  Bits = RkgDispCalcReadbackMismatch(Off, Wrote, Rb, RKG_DISP_CURSOR_CHECKS);
  Check(Bits == 0x000Fu, "board bind, alpha still reading the boot value 0: exactly the 4 alpha items mismatch, as in the "
        "board's \"4 mismatch(es)\" (bits 0x%04x)", Bits);
  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    Rb[i] = RkgDispCursorAlphaVal[i];
  }
  Rb[2] = 0x00000020u;                         // src_alpha_ctrl 少了 blend_mode 一位
  Bits = RkgDispCalcReadbackMismatch(Off, Wrote, Rb, RKG_DISP_CURSOR_CHECKS);
  Check(Bits == 0x0004u, "one alpha word off by a defined bit: that item only, no mask (bits 0x%04x)", Bits);
  Rb[2] = RkgDispCursorAlphaVal[2];

  Rb[13] = 0u;                                 // 最终的 WIN_EN 没留住
  Bits = RkgDispCalcReadbackMismatch(Off, Wrote, Rb, RKG_DISP_CURSOR_CHECKS);
  Check(Bits == (1u << 13), "region0_ctrl reads 0 after win_en 1: the last write mismatches (bits 0x%04x)", Bits);
  Rb[13] = 1u;
  Rb[7] = 0u;                                  // 格式那一笔被覆盖，读回不论是几都不比
  Bits = RkgDispCalcReadbackMismatch(Off, Wrote, Rb, RKG_DISP_CURSOR_CHECKS);
  Check(Bits == 0u, "the overwritten region0_ctrl format write is never compared (bits 0x%04x)", Bits);
  Rb[5] = 0x00000040u;                         // scl_ctrl 只写一次，读回不等
  Bits = RkgDispCalcReadbackMismatch(Off, Wrote, Rb, RKG_DISP_CURSOR_CHECKS);
  Check(Bits == (1u << 5), "scl_ctrl written once, read 0x40 instead of 0x44: mismatch (bits 0x%04x)", Bits);

  // 同一寄存器写三笔：只比第三笔
  Wrote[0] = 0x0u;
  Wrote[1] = 0x1u;
  Wrote[2] = 0x3u;
  Rb[0] = 0x3u;
  Rb[1] = 0x3u;
  Rb[2] = 0x3u;
  Check(RkgDispCalcReadbackMismatch(Three, Wrote, Rb, 3u) == 0u, "three writes to one register: only the last is compared");
  Rb[2] = 0x1u;
  Check(RkgDispCalcReadbackMismatch(Three, Wrote, Rb, 3u) == 0x4u,
        "three writes to one register, read back the middle value: the last item mismatches");
  Check(RkgDispCalcReadbackMismatch(NULL, Wrote, Rb, 3u) == 0xFFFFFFFFu &&
        RkgDispCalcReadbackMismatch(Three, NULL, Rb, 3u) == 0xFFFFFFFFu &&
        RkgDispCalcReadbackMismatch(Three, Wrote, NULL, 3u) == 0xFFFFFFFFu &&
        RkgDispCalcReadbackMismatch(Three, Wrote, Rb, 0u) == 0xFFFFFFFFu &&
        RkgDispCalcReadbackMismatch(Off, Wrote, Rb, 33u) == 0xFFFFFFFFu,
        "NULL arrays, 0 items or more than 32: all bits set (treated as a mismatch)");
}

// 混合器编号（RkgDispCalcMixer），开发板状态 A 与 Linux 会话两种布局各输入一遍。Linux 转储里 7 个混合器的 src_color_ctrl：
// 0x650、0x660、0x670 是 00FF0124，0x680～0x6B0 是 0。
// 当时开着 VP0 的 CLUSTER0 + ESMART0 光标、VP1 的 CLUSTER1 + ESMART1 光标，VP2、VP3 没有窗口。
// 0x660（混合器 1，VP1 首槽的位置）当时的状态推不出，不作断言。
static void
D41Mixer (void)
{
  static const uint32_t kLinuxSrcColor[RKG_DISP_VOP2_NR_MIXERS] = { 0x00FF0124u, 0x00FF0124u, 0x00FF0124u, 0u, 0u, 0u, 0u };
  RKG_DISP_MIXER M;
  RKG_DISP_MIXER Untouched;
  uint32_t       Bad;
  uint32_t       i;

  // ---- 开发板状态 A：VP0 没有槽（mux 8），VP1 占槽 0～3，VP2 占槽 4～7 ----
  memset(&M, 0xEE, sizeof(M));
  Check(RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP2, 7u, &M) == RKG_DISP_MIXER_OK && M.Slot == 7u &&
        M.StartMixer == 4u && M.Zpos == 3u && M.Mixer == 6u && M.AlphaOff == 0x6B0u,
        "board 0xa5a47738 / 0x76543210, esmart3 on vp2: slot %u, start mixer %u (vp1 holds slots 0..3), zpos %u, "
        "mixer %u at 0x%03x", M.Slot, M.StartMixer, M.Zpos, M.Mixer, M.AlphaOff);
  Check(RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP2, 6u, &M) == RKG_DISP_MIXER_OK && M.Slot == 6u &&
        M.Zpos == 2u && M.Mixer == 5u && M.AlphaOff == 0x6A0u,
        "board, desktop esmart2 on vp2: slot 6, zpos 2, mixer 5 at 0x6a0 (the cursor never writes it)");
  Check(RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP1, 2u, &M) == RKG_DISP_MIXER_OK && M.StartMixer == 0u &&
        M.Slot == 2u && M.Mixer == 1u && M.AlphaOff == 0x660u,
        "board, esmart0 on vp1: slot 2, mixer 1 at 0x660 -- the offset the 10-24 build wrote for the cursor is vp1's");
  memset(&M, 0xEE, sizeof(M));
  memset(&Untouched, 0xEE, sizeof(Untouched));
  Check(RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP2, 4u, &M) == RKG_DISP_MIXER_REJ_BOTTOM &&
        memcmp(&M, &Untouched, sizeof(M)) == 0, "board, cluster2 in vp2's first slot 4: zpos 0, no mixer, Out not written");
  Check(RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP0, 0u, &M) == RKG_DISP_MIXER_REJ_MUX &&
        RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP3, 7u, &M) == RKG_DISP_MIXER_REJ_MUX,
        "board, vp0 (mux 8) and vp3 (mux 7, the same last slot as vp2) have no slot of their own: rejected");
  Check(RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP1, 7u, &M) == RKG_DISP_MIXER_REJ_SLOT,
        "board, esmart3 is not in vp1's slots 0..3: rejected");

  // ---- Linux 会话：四个 VP 各占两个槽（mux 1、3、5、7） ----
  Check(RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP0, 2u, &M) == RKG_DISP_MIXER_OK && M.Slot == 1u &&
        M.StartMixer == 0u && M.Zpos == 1u && M.Mixer == 0u && M.AlphaOff == 0x650u,
        "linux 0xE4E47531 / 0x75643120, vp0 cursor esmart0: slot 1, zpos 1, mixer 0 at 0x650");
  Check(RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP1, 3u, &M) == RKG_DISP_MIXER_OK && M.Slot == 3u &&
        M.StartMixer == 2u && M.Zpos == 1u && M.Mixer == 2u && M.AlphaOff == 0x670u,
        "linux, vp1 cursor esmart1: slot 3, start mixer 2 (vp0 holds 2 slots), zpos 1, mixer 2 at 0x670");
  Check(RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP0, 0u, &M) == RKG_DISP_MIXER_REJ_BOTTOM &&
        RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP1, 1u, &M) == RKG_DISP_MIXER_REJ_BOTTOM,
        "linux, cluster0 and cluster1 are the lowest layer of their vp: no mixer");
  // 与转储对照：两个开着的光标的混合器里是光标那四个值；VP2 的 ESMART2（槽 5）、VP3 的 ESMART3（槽 7）没开，它们的混合器是 0
  Bad = 0u;
  Bad += (RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP0, 2u, &M) != RKG_DISP_MIXER_OK ||
          kLinuxSrcColor[M.Mixer] != RkgDispCursorAlphaVal[0]) ? 1u : 0u;
  Bad += (RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP1, 3u, &M) != RKG_DISP_MIXER_OK ||
          kLinuxSrcColor[M.Mixer] != RkgDispCursorAlphaVal[0]) ? 1u : 0u;
  Bad += (RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP2, 6u, &M) != RKG_DISP_MIXER_OK || M.Mixer != 4u ||
          kLinuxSrcColor[M.Mixer] != 0u) ? 1u : 0u;
  Bad += (RkgDispCalcMixer(D41_PORT_B, D41_LAYER_B, RKG_DISP_VP3, 7u, &M) != RKG_DISP_MIXER_OK || M.Mixer != 6u ||
          kLinuxSrcColor[M.Mixer] != 0u) ? 1u : 0u;
  Check(Bad == 0u, "linux dump agrees: mixers 0 and 2 of the two lit cursors hold 00ff0124, mixers 4 and 6 of the unlit "
        "vp2 / vp3 layers read 0 (wrong %u)", Bad);

  // ---- 参数与槽表矛盾 ----
  Check(RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_VP2, 7u, NULL) == RKG_DISP_MIXER_REJ_PARAM &&
        RkgDispCalcMixer(D41_PORT_A, D41_LAYER_A, RKG_DISP_MIX_VP_COUNT, 7u, &M) == RKG_DISP_MIXER_REJ_PARAM,
        "NULL output or vp 4: bad parameter");
  Check(RkgDispCalcMixer(0xa5a47735u, D41_LAYER_A, RKG_DISP_VP2, 7u, &M) == RKG_DISP_MIXER_REJ_MUX &&
        RkgDispCalcMixer(0xa5a479F8u, D41_LAYER_A, RKG_DISP_VP2, 7u, &M) == RKG_DISP_MIXER_REJ_MUX,
        "vp0 mux 5 after which vp1 mux 3 goes back, or a mux past slot 7: the slot table is not trusted");
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_MIXER_REASONS; i++) {
    Bad += (strcmp(RkgDispCalcMixerName(i), "unknown") == 0) ? 1u : 0u;
  }
  Check(Bad == 0u && strcmp(RkgDispCalcMixerName(RKG_DISP_MIXER_REASONS), "unknown") == 0,
        "every mixer result has its own english name, others are \"unknown\" (missing %u)", Bad);
}

void
TestCursorLayer (void)
{
  static const uint32_t kWinOff[RKG_DISP_LAYER_WRITES] = { 0x1E34u, 0x1E30u, 0x1E04u, 0x1E10u, 0x1E1Cu, 0x1E14u,
                                                           0x1E20u, 0x1E24u, 0x1E28u, 0x1E10u, 0x1E00u };
  static const uint32_t kCurOff[6] = { 0x6B0u, 0x6B4u, 0x6B8u, 0x6BCu, 0x1E10u, 0x1E00u };
  static const uint32_t kCurMask[6] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x0000033Fu, 0x0000000Eu };
  RKG_DISP_CURSOR_PLAN Plan;
  RKG_DISP_CURSOR_PLAN Untouched;
  RKG_DISP_LAYER_BIND  LBind;
  RKG_DISP_LAYER_PLAN  LPlan;
  RKG_DISP_LAYER_WIN   Win;
  RKG_DISP_WIN_WRITE   Wr[RKG_DISP_LAYER_WRITES];
  RKG_DISP_SNAP_ITEM   It;
  D41_VOP2             V;
  D41_VOP2             Fw;
  uint32_t             AlphaOld[RKG_DISP_MIX_ALPHA_REGS];
  uint32_t             Ctrl1Old;
  uint32_t             NSnap = 0u;
  uint32_t             N;
  uint32_t             i;
  uint32_t             j;
  uint32_t             Bad;
  uint32_t             Pre720;

  Section("DSP-SCAN-CURS cursor layer");
  D41Mixer();

  // ---- 绑定计划（两个口同一个函数）：板上状态 A（0x76543210 / 0xa5a47738），VP1 占槽 0～3，VP2 占槽 4～7 ----
  memset(&Plan, 0xEE, sizeof(Plan));
  Check(RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) == RKG_DISP_CURSOR_OK &&
            Plan.Window == RKG_DISP_WIN_ESMART3 && Plan.Layer.Slot == 7u && Plan.Layer.NewMux == 7u &&
            Plan.DeskSlot == 6u && Plan.Mixer == 6u && Plan.AlphaOff == 0x6B0u && Plan.OrderChange == 0u &&
            Plan.Layer.NewPortSel == D41_PORT_A && Plan.Layer.NewLayerSel == D41_LAYER_A,
        "board state A, port 0: esmart3 at slot %u (the top of vp2) above the esmart2 desktop at slot %u, mixer %u at "
        "0x%03x, layer order unchanged", Plan.Layer.Slot, Plan.DeskSlot, Plan.Mixer, Plan.AlphaOff);
  Check(Plan.AlphaOff == RKG_DISP_CURSOR_ALPHA_OFF && RKG_DISP_CURSOR_MIXER == 6u,
        "on state A the computed mixer is the one the port 0 snapshot items hold (0x6b0)");
  Check(RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, &Plan) == RKG_DISP_CURSOR_OK &&
            Plan.DeskSlot == 4u && Plan.AlphaOff == 0x6B0u,
        "state A, port 0 with the cluster2 desktop (slot 4): the same cursor slot and mixer");
  Check(RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, &Plan) == RKG_DISP_CURSOR_OK &&
            Plan.Window == RKG_DISP_WIN_ESMART1 && Plan.Layer.Slot == 3u && Plan.DeskSlot == 2u && Plan.Mixer == 2u &&
            Plan.AlphaOff == 0x670u && Plan.OrderChange == 0u,
        "state A, port 1: esmart1 at slot %u above the esmart0 desktop at slot %u, mixer %u at 0x%03x", Plan.Layer.Slot,
        Plan.DeskSlot, Plan.Mixer, Plan.AlphaOff);
  Check(RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1, &Plan) == RKG_DISP_CURSOR_OK &&
            Plan.DeskSlot == 1u && Plan.AlphaOff == 0x670u,
        "state A, port 1 with the cluster1 desktop (slot 1): the same cursor slot and mixer");
  // 第二个口绑上 ESMART0 之后的层序（D17 同一组值）就是计划的输入：混合器不随它变
  LBind.PortSel = D41_PORT_A;
  LBind.LayerSel = D41_LAYER_A;
  LBind.Port = RKG_DISP_PORT1;
  LBind.Window = RKG_DISP_WIN_ESMART0;
  LBind.HDisplay = RKG_DISP_LAYER_WIDTH;
  LBind.HSyncLen = RKG_DISP_VP1_HSYNC_LEN;
  Check(RkgDispCalcLayerPlan(&LBind, &LPlan) == RKG_DISP_LAYER_OK && LPlan.NewMux == LPlan.PortMux &&
            RkgDispCalcCursorPlan(LPlan.NewPortSel, LPlan.NewLayerSel, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) ==
                RKG_DISP_CURSOR_OK && Plan.AlphaOff == 0x6B0u,
        "port 1 binds esmart0 on state A: the port 0 cursor stays at mixer 6 (0x%03x)", Plan.AlphaOff);

  // ---- 不在最上面的槽、在别的 VP 的槽里、槽表不合格：拒绝 ----
  Check(RkgDispCalcCursorPlan(D41_PORT_A, 0x67543210u, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) ==
            RKG_DISP_CURSOR_REJ_BELOW && Plan.Layer.Slot == 6u && Plan.OrderChange == 0u,
        "esmart3 in slot 6 under esmart2: not the top slot, rejected (other windows' slots are not moved) (%s)",
        RkgDispCalcCursorPlanName(RKG_DISP_CURSOR_REJ_BELOW));
  Check(RkgDispCalcCursorPlan(D41_PORT_A, 0x46573210u, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) ==
            RKG_DISP_CURSOR_REJ_BELOW,
        "esmart3 in vp2's first slot 4: not the top slot, rejected");
  Check(RkgDispCalcCursorPlan(D41_PORT_A, 0x76542310u, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, &Plan) ==
            RKG_DISP_CURSOR_REJ_BELOW && Plan.Layer.Slot == 2u,
        "port 1 with esmart1 and esmart0 swapped (esmart1 in slot 2): rejected");
  Check(RkgDispCalcCursorPlan(D41_PORT_B, D41_LAYER_B, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) ==
            RKG_DISP_CURSOR_REJ_OWNER,
        "board state B (0x75643120 / 0xE4E47531): esmart3 sits in vp3's slot 7, rejected (%s)",
        RkgDispCalcCursorPlanName(RKG_DISP_CURSOR_REJ_OWNER));
  Check(RkgDispCalcCursorPlan(0xa5a47783u, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) ==
            RKG_DISP_CURSOR_REJ_MUX,
        "vp0 owns slots 0..3 and vp1 mux 8 (8 after a vp with layers): the port mux encoding is broken, rejected");
  Check(RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART2, &Plan) ==
            RKG_DISP_CURSOR_REJ_SLOT && Plan.AlphaOff == 0u,
        "port 1 with a desktop window outside its slots (esmart2 belongs to vp2): rejected, no mixer");
  memset(&Untouched, 0, sizeof(Untouched));
  Check(RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART3, &Plan) ==
            RKG_DISP_CURSOR_REJ_PARAM &&
            RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT1, 0xFFu, &Plan) == RKG_DISP_CURSOR_REJ_PARAM &&
            RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, 2u, RKG_DISP_WIN_ESMART2, &Plan) == RKG_DISP_CURSOR_REJ_PARAM &&
            RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, NULL) ==
                RKG_DISP_CURSOR_REJ_PARAM,
        "desktop window = the cursor window or unknown, port 2, NULL output: bad parameter");

  // ---- 层序要改：光标窗口不在本口槽里时排到区间末尾、port mux 加 1，混合器按新层序取 ----
  // VP1 只占槽 0～2（mux 2），槽 3 放的不是 ESMART1，VP2 没有层（mux 8，下一口不设上限）。设想值 [推断]。
  memset(&Plan, 0xEE, sizeof(Plan));
  Check(RkgDispCalcCursorPlan(0xa5a48828u, 0x76547210u, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, &Plan) ==
            RKG_DISP_CURSOR_OK && Plan.OrderChange == 1u && Plan.Layer.Slot == 3u && Plan.Layer.NewMux == 3u &&
            Plan.Layer.NewLayerSel == 0x76543210u && (Plan.Layer.NewPortSel & 0xFFFFu) == 0x8838u &&
            Plan.Mixer == 2u && Plan.AlphaOff == 0x670u,
        "esmart1 not in vp1's slots 0..2: added on top at slot %u, port mux 2 -> %u, ovl_layer_sel 0x%08x, ovl_port_sel "
        "0x%08x, mixer %u at 0x%03x", Plan.Layer.Slot, Plan.Layer.NewMux, Plan.Layer.NewLayerSel, Plan.Layer.NewPortSel,
        Plan.Mixer, Plan.AlphaOff);
  // 同一布局但 VP2 占着槽 3～7：本口没有可加的槽
  Check(RkgDispCalcCursorPlan(0xa5a47728u, 0x76547210u, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, &Plan) ==
            RKG_DISP_CURSOR_REJ_SLOT,
        "vp2 starts right after vp1 (slots 3..7): no slot to add on top of port 1, rejected");
  // ESMART1 的归属字段 [27:26] 指着别的 VP，但它只在 VP1 的槽里：计划把归属改回本 VP（层序要改）
  Check(RkgDispCalcCursorPlan(D41_PORT_A ^ (0x3u << 26), D41_LAYER_A, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, &Plan) ==
            RKG_DISP_CURSOR_OK && Plan.OrderChange == 1u && Plan.Layer.NewPortSel == D41_PORT_A,
        "esmart1's owner field points to another vp while it sits only in vp1's slots: the plan writes the owner back to "
        "vp1 (ovl_port_sel 0x%08x)", Plan.Layer.NewPortSel);
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_CURSOR_REASONS; i++) {
    if (strcmp(RkgDispCalcCursorPlanName(i), "unknown") == 0) {
      Bad++;
    }
  }
  Check(Bad == 0u && strcmp(RkgDispCalcCursorPlanName(RKG_DISP_CURSOR_REASONS), "unknown") == 0,
        "every result has its own english name, others are \"unknown\" (missing %u)", Bad);

  // ---- 板上状态 A 下两个口 × 四个桌面窗口逐格：桌面窗口要在本口的槽里 ----
  {
    static const uint32_t kDesk[4] = { RKG_DISP_WIN_ESMART0, RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_CLUSTER1,
                                       RKG_DISP_WIN_CLUSTER2 };
    static const uint32_t kWant[2][4] = {
      { RKG_DISP_CURSOR_REJ_SLOT, RKG_DISP_CURSOR_OK, RKG_DISP_CURSOR_REJ_SLOT, RKG_DISP_CURSOR_OK },
      { RKG_DISP_CURSOR_OK, RKG_DISP_CURSOR_REJ_SLOT, RKG_DISP_CURSOR_OK, RKG_DISP_CURSOR_REJ_SLOT },
    };
    static const uint32_t kPortSel[4] = { D41_PORT_A, D41_PORT_B, 0xa5a48828u, 0xa5a47728u };
    static const uint32_t kLayerSel[4] = { D41_LAYER_A, D41_LAYER_B, 0x76547210u, 0x67543210u };
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t q;
    uint32_t R;
    uint32_t Oks = 0u;
    uint32_t Viol = 0u;

    for (q = 0u; q < 2u; q++) {
      for (c = 0u; c < 4u; c++) {
        R = RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, q, kDesk[c], &Plan);
        Check(R == kWant[q][c], "state A, port %u, desktop window %u: %s (want %s)", q, kDesk[c],
              RkgDispCalcCursorPlanName(R), RkgDispCalcCursorPlanName(kWant[q][c]));
      }
    }
    // 计划成立时的不变量：光标在本口最上面的槽、槽里是它、归属是本 VP、混合器偏移与编号一致、OrderChange 与层序是否变了
    // 一致。输入是板上两组层序与几种设想的槽表 [推断] 的全部组合。
    for (a = 0u; a < 4u; a++) {
      for (b = 0u; b < 4u; b++) {
        for (q = 0u; q < 2u; q++) {
          for (c = 0u; c < 4u; c++) {
            RKG_DISP_LAYER_WIN CWin;

            R = RkgDispCalcCursorPlan(kPortSel[a], kLayerSel[b], q, kDesk[c], &Plan);
            if (R != RKG_DISP_CURSOR_OK) {
              Viol += (R >= RKG_DISP_CURSOR_REASONS || Plan.OrderChange != 0u) ? 1u : 0u;
              continue;
            }
            Oks++;
            (void)RkgDispCalcLayerWindow(Plan.Window, &CWin);
            Viol += (Plan.Layer.Slot != Plan.Layer.NewMux) ? 1u : 0u;
            Viol += (((Plan.Layer.NewLayerSel >> (4u * Plan.Layer.Slot)) & 0xFu) != CWin.LayerSelId) ? 1u : 0u;
            Viol += (RkgDispCalcLayerOwner(Plan.Layer.NewPortSel, CWin.PortOffset) != Plan.Layer.Vp) ? 1u : 0u;
            Viol += (Plan.AlphaOff != RKG_DISP_MIX_ALPHA_BASE + Plan.Mixer * RKG_DISP_MIX_ALPHA_STEP) ? 1u : 0u;
            Viol += (Plan.OrderChange != ((Plan.Layer.NewPortSel != kPortSel[a] || Plan.Layer.NewLayerSel != kLayerSel[b])
                                              ? 1u : 0u)) ? 1u : 0u;
            Viol += (Plan.DeskSlot >= Plan.Layer.Slot) ? 1u : 0u;
          }
        }
      }
    }
    Check(Viol == 0u && Oks >= 8u, "128 plan combinations: %u accepted, every accepted plan puts the cursor on the top slot "
          "above the desktop with its own id, owner, mixer and a consistent order-change flag; every rejection leaves the "
          "order-change flag 0 (violations %u)", Oks, Viol);
  }

  // ---- port mux 改了时 pre-scan 按 bg_dly 之差改高半字（板上 1080p 的 0x03F3002C、bg_dly 52） ----
  Check(RkgDispCalcPreScanRebase(D41_PRESCAN, 52u, 50u) == RkgDispCalcPreScanHtiming(50u, 1920u, 44u) &&
            RkgDispCalcPreScanRebase(D41_PRESCAN, 52u, 50u) == 0x03F1002Cu &&
            RkgDispCalcPreScanRebase(RkgDispCalcPreScanHtiming(52u, 1280u, 40u), 52u, 54u) ==
                RkgDispCalcPreScanHtiming(54u, 1280u, 40u) &&
            RkgDispCalcPreScanRebase(D41_PRESCAN, 52u, 52u) == D41_PRESCAN,
        "pre-scan rebase: 0x03f3002c with bg_dly 52 -> 50 gives 0x%08x, the same as recomputing from the mode; 720p "
        "52 -> 54 also matches; no change keeps the word", RkgDispCalcPreScanRebase(D41_PRESCAN, 52u, 50u));
  // 改层序时 OVL_CTRL 的生效端口：[31:30] 写本 VP、bit28 清 0，其余位（YUV 合成位 bit0～3）不动。固件留下的值未经
  // 开发板读出，这里按两种极端输入：bit28 置位、[31:30] 指向别的 VP。
  Check(RkgDispCalcOvlCtrlLayerSel(0x10000001u, RKG_DISP_VP1) == 0x40000001u &&
            RkgDispCalcOvlCtrlLayerSel(0xC0000004u, RKG_DISP_VP2) == 0x80000004u &&
            RkgDispCalcOvlCtrlLayerSel(0x00000000u, RKG_DISP_VP1) == 0x40000000u,
        "ovl_ctrl for a layer order change: [31:30] = this vp, bit28 cleared, the yuv bits kept");
  // 改层序前要等的别的 VP：开发板实测改层序时读到的提交位是 0x0（日志 "pending cfg_done 0x0"，GPU 重启三次与电源往返
  // 一次）。冷启动 VP2 不出帧时它的提交位（bit2）一直挂着：第二个口（VP1）改层序时把 VP2 列为不出帧就不等；VP2 在出帧
  // 时照等。高位（写使能位一类）与本 VP 自己的位都不算。
  Check(RkgDispCalcOvlWaitVps(0x00000000u, RKG_DISP_VP1, 0u) == 0u &&
            RkgDispCalcOvlWaitVps(0x00000004u, RKG_DISP_VP1, 1u << RKG_DISP_VP2) == 0u &&
            RkgDispCalcOvlWaitVps(0x00000004u, RKG_DISP_VP1, 0u) == 0x4u &&
            RkgDispCalcOvlWaitVps(0x00000005u, RKG_DISP_VP1, 1u << RKG_DISP_VP2) == 0x1u &&
            RkgDispCalcOvlWaitVps(0x00000006u, RKG_DISP_VP1, 1u << RKG_DISP_VP2) == 0u &&
            RkgDispCalcOvlWaitVps(0x00008004u, RKG_DISP_VP1, 0u) == 0x4u &&
            RkgDispCalcOvlWaitVps(0x00000002u, RKG_DISP_VP2, 1u << RKG_DISP_VP2) == 0x2u &&
            RkgDispCalcOvlWaitVps(0x00000004u, 7u, 0u) == 0x4u,
        "layer order wait: a pending cfg_done of a vp known not to scan out (vp2 on a cold boot) is not waited for, a "
        "scanning vp is; this vp's own bit and the bits above vp3 never count");
  // 厂商编码里空 VP 跟在有层的 VP 后面时 mux 等于前一 VP 的 mux [参考: rockchip_drm_vop2.c:14419-14452]：VP0 占槽
  // 0～3、VP1 没有层（mux 3）、VP2 占槽 4～7。两处（槽区间与混合器）都按 VP1 为空、VP2 从槽 4 起。
  {
    uint32_t F = 0xEEu;
    uint32_t L = 0xEEu;
    RKG_DISP_MIXER Mx;

    memset(&Mx, 0, sizeof(Mx));
    Check(RkgDispCalcVpSlots(0x00007733u, RKG_DISP_VP1, &F, &L) == 2u && F == 4u && L == 4u &&
              RkgDispCalcVpSlots(0x00007733u, RKG_DISP_VP2, &F, &L) == 1u && F == 4u && L == 7u &&
              RkgDispCalcMixer(0x00007733u, 0x76540000u, RKG_DISP_VP2, 6u, &Mx) == RKG_DISP_MIXER_OK &&
              Mx.StartMixer == 4u && Mx.Slot == 6u,
          "vp1 empty after vp0 with layers (mux 3, 3): vp1 has no layer (next slot 4), vp2 owns 4..7 in both the slot "
          "range and the mixer (start %u, slot %u)", Mx.StartMixer, Mx.Slot);
  }

  // ---- 光标窗口与 11 笔窗口写：ESMART3 在 0x1E00，64×64、行距 256、缓冲在块尾 ----
  Check(RkgDispCalcLayerWindow(RKG_DISP_CURSOR_WINDOW, &Win) == 1u && Win.Offset == 0x1E00u && Win.LayerSelId == 7u &&
        Win.PortOffset == 7u, "cursor window = esmart3: offset 0x%04x, layer_sel id %u, owner field %u", Win.Offset,
        Win.LayerSelId, Win.PortOffset);
  Check(RKG_DISP_CURSOR_PITCH == RKG_DISP_CURSOR_SIZE * 4u &&
        RKG_DISP_CURSOR_PITCH * RKG_DISP_CURSOR_SIZE <= RKG_DISP_CURSOR_BUF_LEN && RKG_DISP_CURSOR_BUF_LEN == 0x10000u,
        "64x64 argb, pitch 256 = 16 KiB, fits in the 64 KiB buffer");
  {
    RKG_DISP_WIN_GEOM GeomId;                    // 1:1 的窗口几何

    RkgDispCalcGeomIdentity(RKG_DISP_CURSOR_SIZE, RKG_DISP_CURSOR_SIZE, RKG_DISP_CURSOR_PITCH, &GeomId);
    N = RkgDispCalcLayerWindowWrites(RKG_DISP_CURSOR_WINDOW, D41_CURSOR_PA, &GeomId, Wr, RKG_DISP_LAYER_WRITES);
  }
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    Bad += (Wr[i].Off != kWinOff[i]) ? 1u : 0u;
  }
  Check(N == RKG_DISP_LAYER_WRITES && Bad == 0u, "11 esmart3 writes in the edk2 order at 0x1E34 .. 0x1E00 (wrong %u)", Bad);
  Check(Wr[4].Val == 64u && Wr[5].Val == 0xE6C10000u && Wr[6].Val == 0x003F003Fu && Wr[7].Val == 0x003F003Fu &&
        Wr[8].Val == 0u && Wr[3].Mask == 0x33Eu && Wr[3].Val == 0u && Wr[9].Mask == 0x1u && Wr[9].Val == 1u &&
        Wr[10].Mask == 0xEu && Wr[10].Val == 0x4u,
        "vir 64 words, mst 0x%08x (board block tail), act/dsp 0x%08x, dsp_st 0, argb8888, win_en last but one, csc bt709l",
        Wr[5].Val, Wr[6].Val);

  // ---- 快照项表里光标的 6 项：正向 50～55、窗口块槽 9～14，掩码是绑定那几笔的并集 ----
  Bad = 0u;
  for (i = 0u; i < 6u; i++) {
    if (RkgDispCalcSnapItem(50u + i, &It) != 1u || It.Block != RKG_DISP_SNAP_BLK_WIN || It.Slot != 9u + i ||
        It.Off != kCurOff[i] || It.Mask != kCurMask[i]) {
      Bad++;
    }
  }
  Check(Bad == 0u && RKG_DISP_CURSOR_ALPHA_OFF == 0x6B0u,
        "cursor items: mixer 6 alpha 0x6b0/0x6b4/0x6b8/0x6bc whole word, esmart3 region0_ctrl 0x33f, ctrl0 0xe (wrong %u)",
        Bad);
  Check(RkgDispCursorAlphaVal[0] == 0x00FF0124u && RkgDispCursorAlphaVal[1] == 0x00FF0060u &&
        RkgDispCursorAlphaVal[2] == 0x00000024u && RkgDispCursorAlphaVal[3] == 0x00000074u,
        "the four alpha words equal mixers 0..2 in the linux session dump (pixel alpha pass-through, global 0xff)");
  Bad = 0u;
  for (i = 0u; i < N; i++) {
    uint32_t Union = 0u;
    uint32_t Found = 0u;

    for (j = 0u; j < N; j++) {
      Union |= (Wr[j].Off == Wr[i].Off) ? Wr[j].Mask : 0u;
    }
    for (j = 0u; j < RkgDispCalcSnapItemCount(); j++) {
      (void)RkgDispCalcSnapItem(j, &It);
      if (It.Off == Wr[i].Off) {
        Found++;
        Bad += (It.Mask != Union) ? 1u : 0u;
      }
    }
    // 撤回要写回的只有 REGION0_CTRL 与 CTRL0；其余 9 笔在 WIN_EN 为 0 后不参与合成，不进快照
    Bad += ((Wr[i].Off == 0x1E10u || Wr[i].Off == 0x1E00u) != (Found == 1u)) ? 1u : 0u;
  }
  Check(Bad == 0u, "of the 11 esmart3 writes only region0_ctrl and ctrl0 are snapshot items, each with the union mask "
        "(violations %u)", Bad);
  // 写回先写表尾的颜色字段与极性（restore 0、1）、VP2 与接口位（2..19，第 1 笔提交）与 HDMI（20..30），再写
  // Cluster 与混合器（restore 31..58），光标的 6 项是 restore 59..64，仍是 ESMART2 之前。
  Check(RkgDispCalcSnapRestoreItem(59u, &It) == 1u && It.Off == 0x1E00u && RkgDispCalcSnapRestoreItem(64u, &It) == 1u &&
        It.Off == 0x6B0u && RkgDispCalcSnapCommitAfter(64u) == 0u && RkgDispCalcSnapCommitAfter(73u) == 1u,
        "full write back: the color field and the polarity (restore 0, 1), vp2+if (2..19), hdmi (20..30), the "
        "cluster/mixer items (31..58), then the 6 cursor items (59..64), riding on the window cfg_done (index 73)");

  Pre720 = RkgDispCalcPreScanHtiming(52u, 1280u, 40u);
  // ---- 照驱动的顺序：绑定 → 换到 720p → 撤回。两个口同一条路径：撤回值（混合器的四个 Alpha、CTRL1）在写前读出 ----
  D41Firmware(&Fw);
  V = Fw;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    uint32_t *R;

    (void)RkgDispCalcSnapItem(i, &It);
    if ((It.Block == RKG_DISP_SNAP_BLK_VP2 || It.Block == RKG_DISP_SNAP_BLK_WIN) && (R = D41Reg(&V, It.Off)) != NULL) {
      NSnap++;
    }
  }
  Check(NSnap == 12u, "snapshot of the fake vop2: 12 items found (layer_sel, port_sel, pre_scan, bg_mix, 4 cursor alphas, "
        "esmart3 region0_ctrl and ctrl0, plus the mixer5 alphas 0x6a0/0x6a4 added by dsp-mpo.t9; got %u)", NSnap);
  Check(RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) == RKG_DISP_CURSOR_OK,
        "bind: plan ok");
  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    AlphaOld[i] = *D41Reg(&V, Plan.AlphaOff + 4u * i);
  }
  Ctrl1Old = *D41Reg(&V, 0x1E04u);
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART3, D41_CURSOR_PA, NULL, RKG_DISP_CURSOR_WR_BIND, Wr,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && RkgDispCalcWinTableIds(Wr, N, RKG_DISP_WIN_ESMART3, 0x0000B0A0u) == 1u,
        "bind table: 11 writes with the window closed, the table's read ids 0x0a/0x0b merged into ctrl1");
  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    *D41Reg(&V, Plan.AlphaOff + 4u * i) = RkgDispCursorAlphaVal[i];
  }
  for (i = 0u; i < N; i++) {
    uint32_t *R = D41Reg(&V, Wr[i].Off);

    *R = (Wr[i].Mask == RKG_DISP_LAYER_ANY) ? Wr[i].Val : ((*R & ~Wr[i].Mask) | (Wr[i].Val & Wr[i].Mask));
  }
  Check((*D41Reg(&V, 0x1E10u) & 1u) == 0u && *D41Reg(&V, 0x1E14u) == 0xE6C10000u &&
            (*D41Reg(&V, 0x1E04u) & RKG_DISP_WIN_CTRL1_ID_MASK) == 0xB0A0u && *D41Reg(&V, 0x604u) == D41_LAYER_A &&
            *D41Reg(&V, 0x608u) == D41_PORT_A && *D41Reg(&V, 0xE30u) == D41_PRESCAN && *D41Reg(&V, 0x6E8u) == D41_BGMIX,
        "after the bind: esmart3 closed at slot 0 (0xE6C10000), ctrl1 ids 0x0a/0x0b; layer_sel / port_sel / pre_scan / "
        "bg_mix unchanged");
  Check(*D41Reg(&V, 0x6B0u) == 0x00FF0124u && *D41Reg(&V, 0x6BCu) == 0x00000074u && *D41Reg(&V, 0x6A0u) == 0x00FF0124u &&
        *D41Reg(&V, 0x6A4u) == 0x00FF0060u,
        "after the bind: mixer 6 (0x6b0..0x6bc) holds the cursor words, the desktop's mixer 5 (0x6a0) keeps its value");
  *D41Reg(&V, 0xE30u) = Pre720;                // 换模式按 720p 重写预扫描
  *D41Reg(&V, 0x1E10u) |= 0x1000u;             // REGION0_CTRL 掩码外的一位：撤回不该碰它
  // 撤回：关窗口（只清 WIN_EN）→ 四个 Alpha 写回绑定前的值、CTRL1 只写回两个读通道号；层序、预扫描、bg_dly 不写
  *D41Reg(&V, 0x1E10u) &= ~RKG_DISP_LAYER_WIN_EN;
  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    *D41Reg(&V, Plan.AlphaOff + 4u * i) = AlphaOld[i];
  }
  *D41Reg(&V, 0x1E04u) = (*D41Reg(&V, 0x1E04u) & ~RKG_DISP_WIN_CTRL1_ID_MASK) | (Ctrl1Old & RKG_DISP_WIN_CTRL1_ID_MASK);
  Bad = 0u;
  for (i = 0u; i < 4u; i++) {
    Bad += (*D41Reg(&V, kCurOff[i]) != *D41Reg(&Fw, kCurOff[i])) ? 1u : 0u;
  }
  Check(Bad == 0u && (*D41Reg(&V, 0x1E10u) & 1u) == 0u && *D41Reg(&V, 0x1E04u) == *D41Reg(&Fw, 0x1E04u) &&
            *D41Reg(&V, 0x604u) == D41_LAYER_A,
        "after the unbind: the 4 mixer 6 alphas and ctrl1 equal the values before the bind, win_en 0, layer_sel unchanged "
        "(differ %u)", Bad);
  Check(*D41Reg(&V, 0xE30u) == Pre720 && *D41Reg(&V, 0x608u) == D41_PORT_A && *D41Reg(&V, 0x6E8u) == D41_BGMIX &&
        *D41Reg(&V, 0x6A0u) == 0x00FF0124u && (*D41Reg(&V, 0x1E10u) & 0x1000u) != 0u,
        "the unbind leaves the 720p pre-scan 0x%08x, port_sel, bg_mix, the desktop's mixer 5 (0x6a0) and the region0 bit "
        "outside win_en alone", Pre720);

  D41Readback();
}

// =====================================================================================================================
// DSP-SCAN-CURS cursor shape：SetPointerShape 的三种形状转成预乘 ARGB
// =====================================================================================================================
// 光标 DDI 还没在 HwCursor = 1 下上过板，形状按 d3dkmddi.h 喂：DXGK_POINTERFLAGS 的三位、0 与保留位都喂一遍
// [SDK: d3dkmddi.h 的 DXGK_POINTERFLAGS]；单色是 AND 掩码后接同样大小的 XOR 掩码，每行 Pitch 字节 [SDK: d3dkmddi.h]。
// 32 像素宽的单色掩码每行 4 字节（DIB 行按 4 字节对齐）；彩色每行至少宽 × 4。
static uint32_t gD42Img[RKG_DISP_CURSOR_SIZE * RKG_DISP_CURSOR_SIZE];

// 照驱动的走法把 64 行都转一遍（驱动逐行写进槽里），回做不出来的像素总数。
static uint32_t
D42Convert (uint32_t Kind, uint32_t W, uint32_t H, uint32_t Pitch, const uint8_t *Px)
{
  uint32_t Bad = 0u;
  uint32_t r;

  for (r = 0u; r < RKG_DISP_CURSOR_SIZE; r++) {
    Bad += RkgDispCalcCursorShapeRow(Kind, W, H, Pitch, Px, r, &gD42Img[r * RKG_DISP_CURSOR_SIZE]);
  }
  return Bad;
}

// 形状框（W×H）之外的像素是否全为透明 0。
static uint32_t
D42OutsideClear (uint32_t W, uint32_t H)
{
  uint32_t x;
  uint32_t y;
  uint32_t Bad = 0u;

  for (y = 0u; y < RKG_DISP_CURSOR_SIZE; y++) {
    for (x = 0u; x < RKG_DISP_CURSOR_SIZE; x++) {
      if ((x >= W || y >= H) && gD42Img[y * RKG_DISP_CURSOR_SIZE + x] != 0u) {
        Bad++;
      }
    }
  }
  return Bad;
}

// 小端写一个 32 位像素（字节 0 是 B）。
static void
D42Put (uint8_t *P, uint32_t V)
{
  P[0] = (uint8_t)V;
  P[1] = (uint8_t)(V >> 8);
  P[2] = (uint8_t)(V >> 16);
  P[3] = (uint8_t)(V >> 24);
}

void
TestCursorShape (void)
{
  static const struct {
    uint32_t Flags;
    uint32_t Want;
    uint32_t Kind;
  } kFlags[] = {
    { 0x0u, RKG_DISP_CSHAPE_REJ_FLAGS, 0u },
    { RKG_DISP_CPTR_MONOCHROME, RKG_DISP_CSHAPE_OK, RKG_DISP_CPTR_MONOCHROME },
    { RKG_DISP_CPTR_COLOR, RKG_DISP_CSHAPE_OK, RKG_DISP_CPTR_COLOR },
    { RKG_DISP_CPTR_MASKED_COLOR, RKG_DISP_CSHAPE_OK, RKG_DISP_CPTR_MASKED_COLOR },
    { 0x3u, RKG_DISP_CSHAPE_REJ_FLAGS, 0u },     // 单色 + 彩色：矛盾
    { 0x5u, RKG_DISP_CSHAPE_REJ_FLAGS, 0u },     // 单色 + 带掩码彩色
    { 0x6u, RKG_DISP_CSHAPE_OK, RKG_DISP_CPTR_MASKED_COLOR },   // 彩色 + 带掩码彩色：按带掩码
    { 0x7u, RKG_DISP_CSHAPE_REJ_FLAGS, 0u },
    { 0x8u, RKG_DISP_CSHAPE_REJ_FLAGS, 0u },     // 保留位最低一位
    { 0x80000000u, RKG_DISP_CSHAPE_REJ_FLAGS, 0u },
    { 0xFFFFFFFFu, RKG_DISP_CSHAPE_REJ_FLAGS, 0u },
  };
  uint8_t  Mono[2u * 32u * 4u];
  uint8_t  Col[2u * 13u];
  uint8_t  Msk[16u];
  uint32_t Kind;
  uint32_t Bad;
  uint32_t Want;
  uint32_t i;
  uint32_t r;
  uint32_t x;

  Section("DSP-SCAN-CURS cursor shape");

  // 报给系统的 PointerCaps 就是这三位（qai.c 的 C->PointerCaps.Value = RKG_DISP_CPTR_CAPS），位值与 SDK 的
  // DXGK_POINTERFLAGS 同值 [SDK: shared/d3dkmddi.h]；开发板实测 `qai: DRIVERCAPS pointer caps 0x7`。
  // 三种都走下面同一条预乘 ARGB 转换，单色 AND 1 / XOR 1 的反色与带掩码彩色的异或都做不出来，3.2 档的
  // CursorDoesNotSupportXorBlendWithMultiPlaneOverlay 按这一点报 1；位值改动会让报出去的 PointerCaps 与系统
  // 认的位不一致，因此单独核一次。
  Check(RKG_DISP_CPTR_MONOCHROME == 0x1u && RKG_DISP_CPTR_COLOR == 0x2u && RKG_DISP_CPTR_MASKED_COLOR == 0x4u &&
        RKG_DISP_CPTR_CAPS == 0x7u,
        "PointerCaps: monochrome 0x1, color 0x2, masked color 0x4 (SDK bits), reported as 0x%x", RKG_DISP_CPTR_CAPS);

  // ---- 标志：三种之一才收，0、保留位、单色与彩色同时置都拒 ----
  Bad = 0u;
  for (i = 0u; i < (uint32_t)(sizeof(kFlags) / sizeof(kFlags[0])); i++) {
    Kind = 0xEEu;
    if (RkgDispCalcCursorShapeCheck(kFlags[i].Flags, 32u, 32u, 128u, 1u, &Kind) != kFlags[i].Want ||
        Kind != kFlags[i].Kind) {
      Bad++;
      printf("    flags 0x%08x: got kind %u\n", kFlags[i].Flags, Kind);
    }
  }
  Check(Bad == 0u, "pointer flags 0, 1, 2, 4, 3, 5, 6, 7, 8, 0x80000000, 0xffffffff: only mono / color / masked (and color + "
        "masked) are taken (wrong %u)", Bad);

  // ---- 尺寸、行距、像素指针 ----
  Check(RkgDispCalcCursorShapeCheck(2u, 0u, 32u, 128u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_SIZE &&
        RkgDispCalcCursorShapeCheck(2u, 32u, 0u, 128u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_SIZE &&
        RkgDispCalcCursorShapeCheck(2u, 65u, 32u, 260u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_SIZE &&
        RkgDispCalcCursorShapeCheck(2u, 32u, 65u, 128u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_SIZE,
        "width or height 0 or 65: rejected (the cursor buffer slot is 64x64)");
  Check(RkgDispCalcCursorShapeCheck(2u, 64u, 64u, 256u, 1u, NULL) == RKG_DISP_CSHAPE_OK &&
        RkgDispCalcCursorShapeCheck(2u, 1u, 1u, 4u, 1u, NULL) == RKG_DISP_CSHAPE_OK, "64x64 and 1x1 are taken");
  Check(RkgDispCalcCursorShapeCheck(1u, 32u, 32u, 3u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_PITCH &&
        RkgDispCalcCursorShapeCheck(1u, 32u, 32u, 4u, 1u, NULL) == RKG_DISP_CSHAPE_OK &&
        RkgDispCalcCursorShapeCheck(1u, 33u, 32u, 4u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_PITCH &&
        RkgDispCalcCursorShapeCheck(1u, 33u, 32u, 5u, 1u, NULL) == RKG_DISP_CSHAPE_OK,
        "monochrome pitch: 32 wide needs 4 bytes, 33 wide needs 5");
  Check(RkgDispCalcCursorShapeCheck(2u, 32u, 32u, 127u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_PITCH &&
        RkgDispCalcCursorShapeCheck(4u, 32u, 32u, 127u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_PITCH &&
        RkgDispCalcCursorShapeCheck(2u, 32u, 32u, 0u, 1u, NULL) == RKG_DISP_CSHAPE_REJ_PITCH,
        "color pitch shorter than width x 4 (127 for 32 wide, or 0): rejected");
  Check(RkgDispCalcCursorShapeCheck(2u, 32u, 32u, 128u, 0u, NULL) == RKG_DISP_CSHAPE_REJ_PIXELS,
        "no pixel pointer: rejected");

  // ---- 单色 8×5、行距 4：四种 AND/XOR 组合，最左的像素在字节最高位 ----
  memset(Mono, 0, sizeof(Mono));
  {
    static const uint8_t kAnd[5] = { 0x00u, 0x00u, 0xFFu, 0xF0u, 0x7Fu };
    static const uint8_t kXor[5] = { 0x00u, 0xFFu, 0x00u, 0x0Fu, 0x00u };

    for (r = 0u; r < 5u; r++) {
      Mono[r * 4u] = kAnd[r];
      Mono[(5u + r) * 4u] = kXor[r];
    }
  }
  Bad = D42Convert(RKG_DISP_CPTR_MONOCHROME, 8u, 5u, 4u, Mono);
  Want = 0u;
  for (x = 0u; x < 8u; x++) {
    Want += (gD42Img[x] != 0xFF000000u) ? 1u : 0u;                       // and 0 xor 0：不透明黑
    Want += (gD42Img[64u + x] != 0xFFFFFFFFu) ? 1u : 0u;                 // and 0 xor 1：不透明白
    Want += (gD42Img[128u + x] != 0u) ? 1u : 0u;                         // and 1 xor 0：透明
    Want += (gD42Img[192u + x] != ((x < 4u) ? 0u : 0xFFFFFFFFu)) ? 1u : 0u;
    Want += (gD42Img[256u + x] != ((x == 0u) ? 0xFF000000u : 0u)) ? 1u : 0u;   // and 0x7F：只有最左一列不透明
  }
  Check(Bad == 0u && Want == 0u && D42OutsideClear(8u, 5u) == 0u,
        "monochrome 8x5 pitch 4: and/xor 00 = opaque black, 01 = opaque white, 10 = transparent, msb is the leftmost pixel, "
        "outside the box transparent (wrong %u)", Want);

  // ---- 单色 32×32 的竖条反色（I 形光标那种）：AND 1、XOR 1 的 56 个像素做不出来 ----
  memset(Mono, 0xFF, 32u * 4u);                                         // AND 全 1：透明
  memset(Mono + 32u * 4u, 0, 32u * 4u);
  for (r = 2u; r < 30u; r++) {
    Mono[(32u + r) * 4u + 1u] = 0x01u;                                  // x = 15
    Mono[(32u + r) * 4u + 2u] = 0x80u;                                  // x = 16
  }
  Bad = D42Convert(RKG_DISP_CPTR_MONOCHROME, 32u, 32u, 4u, Mono);
  Want = 0u;
  for (i = 0u; i < RKG_DISP_CURSOR_SIZE * RKG_DISP_CURSOR_SIZE; i++) {
    Want += (gD42Img[i] != 0u) ? 1u : 0u;
  }
  Check(Bad == 56u && Want == 0u, "monochrome 32x32 i-beam that inverts the screen: %u xor pixels (want 56), all left "
        "transparent, the driver hands this one to the software cursor", Bad);

  // ---- 彩色 3×2、行距 13（不是 4 的倍数）：预乘 Alpha，四舍五入 ----
  memset(Col, 0, sizeof(Col));
  D42Put(Col + 0u, 0x80FF8040u);
  D42Put(Col + 4u, 0x00FFFFFFu);
  D42Put(Col + 8u, 0xFF123456u);
  D42Put(Col + 13u, 0x40000000u);
  D42Put(Col + 17u, 0xFFFFFFFFu);
  D42Put(Col + 21u, 0x01FFFFFFu);
  Bad = D42Convert(RKG_DISP_CPTR_COLOR, 3u, 2u, 13u, Col);
  Check(Bad == 0u && gD42Img[0] == 0x80804020u && gD42Img[1] == 0u && gD42Img[2] == 0xFF123456u &&
        gD42Img[64] == 0x40000000u && gD42Img[65] == 0xFFFFFFFFu && gD42Img[66] == 0x01010101u &&
        D42OutsideClear(3u, 2u) == 0u,
        "color 3x2 pitch 13: 80ff8040 -> %08x (premultiplied), alpha 0 with color -> %08x, opaque kept, alpha 1 white -> %08x",
        gD42Img[0], gD42Img[1], gD42Img[66]);

  // ---- 带掩码彩色 4×1：掩码 0 用颜色，掩码 0xFF 且颜色 0 透明，异或非 0 颜色与掩码 0x80 做不出来 ----
  memset(Msk, 0, sizeof(Msk));
  D42Put(Msk + 0u, 0x00123456u);
  D42Put(Msk + 4u, 0xFF000000u);
  D42Put(Msk + 8u, 0xFFFFFFFFu);
  D42Put(Msk + 12u, 0x80000000u);
  Bad = D42Convert(RKG_DISP_CPTR_MASKED_COLOR, 4u, 1u, 16u, Msk);
  Check(Bad == 2u && gD42Img[0] == 0xFF123456u && gD42Img[1] == 0u && gD42Img[2] == 0u && gD42Img[3] == 0u &&
        D42OutsideClear(4u, 1u) == 0u,
        "masked color 4x1: mask 0 -> opaque %08x, mask ff color 0 -> transparent, xor with white and mask 0x80 -> %u not doable",
        gD42Img[0], Bad);
  (void)RkgDispCalcCursorShapeCheck(0x6u, 4u, 1u, 16u, 1u, &Kind);
  Check(Kind == RKG_DISP_CPTR_MASKED_COLOR && D42Convert(Kind, 4u, 1u, 16u, Msk) == 2u,
        "flags 0x6 (color + masked color) converts the same way as masked color");

  // ---- 边界：行越界、不认识的种类、空指针 ----
  memset(gD42Img, 0xEE, sizeof(gD42Img));
  Check(RkgDispCalcCursorShapeRow(RKG_DISP_CPTR_COLOR, 3u, 2u, 13u, Col, 2u, gD42Img) == 0u && gD42Img[0] == 0u &&
        gD42Img[63] == 0u, "row 2 of a 2-row shape: a transparent row");
  Check(RkgDispCalcCursorShapeRow(RKG_DISP_CPTR_COLOR, 3u, 2u, 13u, Col, 64u, gD42Img) == 0u &&
        RkgDispCalcCursorShapeRow(0u, 3u, 2u, 13u, Col, 0u, gD42Img) == 0u && gD42Img[0] == 0u &&
        RkgDispCalcCursorShapeRow(RKG_DISP_CPTR_COLOR, 3u, 2u, 13u, NULL, 0u, gD42Img) == 0u &&
        RkgDispCalcCursorShapeRow(RKG_DISP_CPTR_COLOR, 3u, 2u, 13u, Col, 0u, NULL) == 0u,
        "row 64, unknown kind, NULL pixels or NULL output: nothing converted");
}

// =====================================================================================================================
// DSP-SCAN-CURS cursor place：位置的裁剪与光标窗口的写表
// =====================================================================================================================
// 屏幕取端口 0 的窗口：固件的 1920×1080（行距 7680）与换到 Linkr 的 1280×720。槽的物理地址按板上光标缓冲
// 0xE6C10000（D41_CURSOR_PA）加 16 KiB 的倍数。坐标是图的左上角（热点已由系统减过），越界与 int32 两端都喂。
void
TestCursorPlace (void)
{
  static const uint32_t kWinOff[RKG_DISP_LAYER_WRITES] = { 0x1E34u, 0x1E30u, 0x1E04u, 0x1E10u, 0x1E1Cu, 0x1E14u,
                                                           0x1E20u, 0x1E24u, 0x1E28u, 0x1E10u, 0x1E00u };
  static const struct {
    int32_t     X;
    int32_t     Y;
    uint32_t    W;
    uint32_t    H;
    uint32_t    Sw;
    uint32_t    Sh;
    uint32_t    Vis;
    uint32_t    SrcX;
    uint32_t    SrcY;
    uint32_t    Wd;
    uint32_t    Ht;
    uint32_t    DstX;
    uint32_t    DstY;
    const char *What;
  } kPlace[] = {
    { 100, 200, 32u, 32u, 1920u, 1080u, 1u, 0u, 0u, 32u, 32u, 100u, 200u, "inside" },
    { -10, 5, 32u, 32u, 1920u, 1080u, 1u, 10u, 0u, 22u, 32u, 0u, 5u, "left edge: 10 columns cut" },
    { -10, -20, 32u, 32u, 1920u, 1080u, 1u, 10u, 20u, 22u, 12u, 0u, 0u, "top-left corner" },
    { 1900, 0, 32u, 32u, 1920u, 1080u, 1u, 0u, 0u, 20u, 32u, 1900u, 0u, "right edge: width 20" },
    { 1918, 0, 32u, 32u, 1920u, 1080u, 1u, 0u, 0u, 4u, 32u, 1916u, 0u, "right edge, 2 columns left: 4 wide at 1916" },
    { 0, 1079, 32u, 32u, 1920u, 1080u, 1u, 0u, 0u, 32u, 4u, 0u, 1076u, "bottom edge, 1 row left: 4 high at 1076" },
    { -30, 0, 32u, 32u, 1920u, 1080u, 1u, 28u, 0u, 4u, 32u, 0u, 0u, "left edge, 2 columns left: last 4 columns at 0" },
    { 1919, 1079, 64u, 64u, 1920u, 1080u, 1u, 0u, 0u, 4u, 4u, 1916u, 1076u, "bottom-right pixel" },
    { 10, 10, 1u, 1u, 1920u, 1080u, 1u, 0u, 0u, 4u, 4u, 10u, 10u, "1x1 shape shown as 4x4" },
    { 1900, 1050, 64u, 64u, 1920u, 1080u, 1u, 0u, 0u, 20u, 30u, 1900u, 1050u, "64x64 past the bottom-right" },
    { 1270, 715, 32u, 32u, 1280u, 720u, 1u, 0u, 0u, 10u, 5u, 1270u, 715u, "720p screen: 10x5" },
    { 1920, 0, 32u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "right of the screen" },
    { -32, 0, 32u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "left of the screen" },
    { 0, -32, 32u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "above the screen" },
    { 0, 1080, 32u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "below the screen" },
    { INT32_MIN, INT32_MIN, 32u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "int32 min" },
    { INT32_MAX, INT32_MAX, 32u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "int32 max" },
    { 0, 0, 0u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "shape width 0" },
    { 0, 0, 65u, 32u, 1920u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "shape 65 wide" },
    { 0, 0, 32u, 32u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "screen not known (0)" },
    { 0, 0, 32u, 32u, 3u, 1080u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, "screen 3 wide" },
  };
  RKG_DISP_CURSOR_PLACE P;
  RKG_DISP_CURSOR_PLACE Q;
  RKG_DISP_CURSOR_PLACE Untouched;
  RKG_DISP_WIN_WRITE    W[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_WRITE    B[RKG_DISP_LAYER_WRITES];
  uint32_t              Bad;
  uint32_t              N;
  uint32_t              i;

  Section("DSP-SCAN-CURS cursor place");

  // ---- 放置：裁剪、贴边至少 4 像素、整个在屏外不显示 ----
  Bad = 0u;
  memset(&Untouched, 0xEE, sizeof(Untouched));
  for (i = 0u; i < (uint32_t)(sizeof(kPlace) / sizeof(kPlace[0])); i++) {
    memset(&P, 0xEE, sizeof(P));
    N = RkgDispCalcCursorPlace(kPlace[i].X, kPlace[i].Y, kPlace[i].W, kPlace[i].H, kPlace[i].Sw, kPlace[i].Sh, &P);
    if (N != kPlace[i].Vis ||
        (N == 1u && (P.SrcX != kPlace[i].SrcX || P.SrcY != kPlace[i].SrcY || P.Width != kPlace[i].Wd ||
                     P.Height != kPlace[i].Ht || P.DstX != kPlace[i].DstX || P.DstY != kPlace[i].DstY ||
                     P.MstOff != P.SrcY * 256u + P.SrcX * 4u)) ||
        (N == 0u && memcmp(&P, &Untouched, sizeof(P)) != 0)) {
      Bad++;
      printf("    %s: got %u src (%u,%u) %ux%u dst (%u,%u)\n", kPlace[i].What, N, P.SrcX, P.SrcY, P.Width, P.Height,
             P.DstX, P.DstY);
    }
  }
  Check(Bad == 0u, "%u positions (inside, four edges, under 4 pixels left, 1x1, 64x64, 720p, off screen, int32 ends, bad "
        "shape or screen): crop, dsp_st and mst offset as expected (wrong %u)",
        (uint32_t)(sizeof(kPlace) / sizeof(kPlace[0])), Bad);
  Check(RkgDispCalcCursorPlace(-10, -20, 32u, 32u, 1920u, 1080u, &P) == 1u && P.MstOff == 20u * 256u + 10u * 4u,
        "top-left corner: the scan address moves 20 rows and 10 pixels into the slot (0x%x bytes)", P.MstOff);
  Check(RkgDispCalcCursorPlace(0, 0, 32u, 32u, 1920u, 1080u, NULL) == 0u, "NULL output: 0");

  // ---- 位置更新的写表：开 5 笔、关 1 笔 ----
  Check(RKG_DISP_CURSOR_SLOT_LEN == 0x4000u && 4u * RKG_DISP_CURSOR_SLOT_LEN == RKG_DISP_CURSOR_BUF_LEN &&
        D41_CURSOR_PA + RKG_DISP_CURSOR_SLOT_A * RKG_DISP_CURSOR_SLOT_LEN == 0xE6C14000ull &&
        D41_CURSOR_PA + RKG_DISP_CURSOR_SLOT_B * RKG_DISP_CURSOR_SLOT_LEN == 0xE6C18000ull,
        "the 64 KiB buffer holds 4 slots of 16 KiB; shapes use slots 1 and 2 (board pa 0xe6c14000 / 0xe6c18000)");
  (void)RkgDispCalcCursorPlace(-10, -20, 32u, 32u, 1920u, 1080u, &P);
  memset(W, 0xEE, sizeof(W));
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &P, 0u, W, RKG_DISP_LAYER_WRITES);
  Check(N == 5u && W[0].Off == 0x1E14u && W[0].Val == 0xE6C15428u && W[1].Off == 0x1E20u && W[1].Val == 0x000B0015u &&
        W[2].Off == 0x1E24u && W[2].Val == 0x000B0015u && W[3].Off == 0x1E28u && W[3].Val == 0u &&
        W[4].Off == 0x1E10u && W[4].Mask == RKG_DISP_LAYER_WIN_EN && W[4].Val == 1u && W[0].Mask == RKG_DISP_LAYER_ANY &&
        W[3].Mask == RKG_DISP_LAYER_ANY,
        "open at the top-left corner: yrgb_mst 0x%08x, act/dsp 0x%08x, dsp_st 0, win_en 1 (5 writes)", W[0].Val, W[1].Val);
  (void)RkgDispCalcCursorPlace(100, 200, 32u, 32u, 1920u, 1080u, &Q);
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C18000ull, &Q, 0u, W, RKG_DISP_LAYER_WRITES);
  Check(N == 5u && W[0].Val == 0xE6C18000u && W[1].Val == 0x001F001Fu && W[3].Val == 0x00C80064u,
        "open at (100,200) from slot 2: mst 0xe6c18000, 32x32, dsp_st 0x%08x", W[3].Val);
  // 旧显示驱动在板上收到的第一笔位置就是 Visible 0（隐藏）
  memset(W, 0xEE, sizeof(W));
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, NULL, 0u, W, RKG_DISP_LAYER_WRITES);
  Check(N == 1u && W[0].Off == 0x1E10u && W[0].Mask == RKG_DISP_LAYER_WIN_EN && W[0].Val == 0u && W[1].Off == 0xEEEEEEEEu,
        "visible 0 (the first call the board saw on the old path): close = one write, region0_ctrl win_en 0");

  // ---- 整组写回之后的重绑：绑定的 11 笔，只换扫描地址、尺寸、位置与 WIN_EN ----
  {
    RKG_DISP_WIN_GEOM GeomId;                    // 1:1 的窗口几何

    RkgDispCalcGeomIdentity(64u, 64u, 256u, &GeomId);
    N = RkgDispCalcLayerWindowWrites(RKG_DISP_CURSOR_WINDOW, 0xE6C18000ull, &GeomId, B, RKG_DISP_LAYER_WRITES);
  }
  memset(W, 0xEE, sizeof(W));
  Check(N == RKG_DISP_LAYER_WRITES &&
        RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C18000ull, &Q, 1u, W, RKG_DISP_LAYER_WRITES) == RKG_DISP_LAYER_WRITES,
        "rebind table: 11 writes");
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_LAYER_WRITES; i++) {
    Bad += (W[i].Off != kWinOff[i] || W[i].Mask != B[i].Mask) ? 1u : 0u;
    if (i != 5u && i != 6u && i != 7u && i != 8u && i != 9u) {
      Bad += (W[i].Val != B[i].Val) ? 1u : 0u;
    }
  }
  Check(Bad == 0u && W[5].Val == 0xE6C18000u && W[6].Val == 0x001F001Fu && W[7].Val == 0x001F001Fu &&
        W[8].Val == 0x00C80064u && W[9].Val == 1u,
        "rebind open: same offsets, masks and scale/format/csc as the bind; mst, act, dsp, dsp_st and win_en from the "
        "placement (differ %u)", Bad);
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, NULL, 1u, W, RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && W[5].Val == 0xE6C14000u && W[6].Val == 0x003F003Fu && W[8].Val == 0u &&
        W[9].Mask == RKG_DISP_LAYER_WIN_EN && W[9].Val == 0u,
        "rebind closed: slot start, 64x64, dsp_st 0, win_en 0");

  // ---- 参数不合格：一个字都不写 ----
  memset(W, 0xEE, sizeof(W));
  Q.Width = 3u;
  Bad = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &Q, 0u, W, RKG_DISP_LAYER_WRITES);
  Q.Width = 32u;
  Q.SrcX = 40u;
  Q.MstOff = 160u;
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &Q, 0u, W, RKG_DISP_LAYER_WRITES);
  Q.SrcX = 0u;
  Q.MstOff = 4u;
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &Q, 0u, W, RKG_DISP_LAYER_WRITES);
  Q.MstOff = 0u;
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0u, &Q, 0u, W, RKG_DISP_LAYER_WRITES);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14010ull, &Q, 0u, W, RKG_DISP_LAYER_WRITES);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xFFFFE000ull, &Q, 0u, W, RKG_DISP_LAYER_WRITES);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &Q, 0u, W, 4u);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &Q, 1u, W, 10u);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &Q, 0u, NULL, RKG_DISP_LAYER_WRITES);
  Check(Bad == 0u && W[0].Off == 0xEEEEEEEEu,
        "width 3, crop past the slot, wrong mst offset, slot pa 0 / unaligned / crossing 4 GiB, output too short or NULL: "
        "0 writes");
}

// =====================================================================================================================
// DSP-SCAN-CURS cursor iova：vop_mmu 就绪后光标缓冲的自管区来源
// =====================================================================================================================
// 就绪时缓冲由本驱动取 64 KiB 非分页页并映射在光标区间 0x00400000，槽的扫描地址是 IOVA。
// 槽 3 的 IOVA 0x0040C000（目录项 0x1、页表下标 0xC），裁剪偏移 SrcY × 256 + SrcX × 4 不变。
// 每个用例按输入口径分：Mapped = 1 时光标缓冲映射在自管 IOVA 区间（vop_mmu 就绪）；Mapped = 0 按物理
// 地址口径核对（整槽在 4 GiB 以下，板上 0xE6C10000 起为退役前旧读数）。3D 表就绪后写自管 IOVA。
void
TestCursorIova (void)
{
  RKG_DISP_CURSOR_PLACE P;
  RKG_DISP_WIN_WRITE    W[RKG_DISP_LAYER_WRITES];
  uint64_t              Addr = 0u;
  uint64_t              Iova = 0u;
  uint32_t              Dir = 0u;
  uint32_t              Pte = 0u;
  uint32_t              Bad;
  uint32_t              N;

  Section("DSP-SCAN-CURS cursor iova");

  // ---- 就绪：槽 3 的 IOVA 0x0040C000（目录项 0x1、页表下标 0xC），四个槽依次 16 KiB ----
  Check(RkgDispCalcCursorSlotAddr(0x00400000ull, 3u, 1u, &Addr) == 1u && Addr == 0x0040C000ull,
        "[report 6.2 T8] cursor slot 3 on the mapped buffer: iova 0x0040c000 (got 0x%llx)", (unsigned long long)Addr);
  RkgVopMmuCalcIdxOf(0x0040C000ull, &Dir, &Pte);
  Check(Dir == 0x1u && Pte == 0xCu, "[report 6.2 T8] slot 3 in iova 0x0040c000: directory entry 0x1, page table index "
        "0xc (got 0x%x / 0x%x)", Dir, Pte);
  Bad = 0u;
  for (N = 0u; N < RKG_DISP_CURSOR_SLOTS; N++) {
    if (RkgDispCalcCursorSlotAddr(0x00400000ull, N, 1u, &Addr) != 1u ||
        Addr != 0x00400000ull + (uint64_t)N * RKG_DISP_CURSOR_SLOT_LEN) {
      Bad++;
    }
  }
  Check(Bad == 0u, "slots 0..3 on the mapped buffer: 0x400000 / 0x404000 / 0x408000 / 0x40c000 (wrong %u)", Bad);

  // ---- 映射的前提：基址必须是光标区间的起点；槽号越界、基址越出区间都不写照 ----
  Check(RkgDispCalcCursorSlotAddr(0x00410000ull, 1u, 1u, &Addr) == 0u &&
        RkgDispCalcCursorSlotAddr(0x003FF000ull, 1u, 1u, &Addr) == 0u &&
        RkgDispCalcCursorSlotAddr(0x00E6C14000ull, 1u, 1u, &Addr) == 0u,
        "mapped state with a base above the cursor range, below it, or a physical address: rejected");
  Check(RkgDispCalcCursorSlotAddr(0x00400000ull, RKG_DISP_CURSOR_SLOTS, 1u, &Addr) == 0u &&
        RkgDispCalcCursorSlotAddr(0x00400000ull, 0u, 1u, NULL) == 0u &&
        RkgDispCalcCursorSlotAddr(0u, 0u, 1u, &Addr) == 0u,
        "slot 4, a null output and a zero base: rejected");

  // ---- 物理地址口径：槽地址与板上退役前实测一致（0xE6C10000 起） ----
  Check(RkgDispCalcCursorSlotAddr(D41_CURSOR_PA, RKG_DISP_CURSOR_SLOT_A, 0u, &Addr) == 1u && Addr == 0xE6C14000ull &&
        RkgDispCalcCursorSlotAddr(D41_CURSOR_PA, RKG_DISP_CURSOR_SLOT_B, 0u, &Addr) == 1u && Addr == 0xE6C18000ull,
        "[board] physical-address form: slot 1 is 0xe6c14000 and slot 2 is 0xe6c18000, as before");
  Check(RkgDispCalcCursorSlotAddr(0xFFFFF000ull, 1u, 0u, &Addr) == 0u,
        "ready 0: a base whose second slot crosses 4 GiB is still rejected");

  // ---- 3d_lut_mst 的地址选择：就绪为 0 写缓冲的物理地址，就绪为 1 写自管的 IOVA ----
  Check(RkgDispCalcCtmMst(0u, 0xDE800000ull, 0x00410000ull, &Addr) == 1u && Addr == 0xDE800000ull,
        "[report 6.2 T8] 3d_lut_mst: ready 0 keeps the buffer's physical address 0xde800000 (the old behavior)");
  Check(RkgDispCalcCtmMst(1u, 0xDE800000ull, 0x00410000ull, &Addr) == 1u && Addr == 0x00410000ull,
        "3d_lut_mst: ready 1 writes port 0's self iova 0x00410000");

  // ---- 扫描地址的核对：0、非页对齐、越出所在区间的一律拒绝 ----
  Check(RkgDispCalcCursorSlotOk(0x0040C000ull) == 1u && RkgDispCalcCursorSlotOk(0xE6C1C000ull) == 1u &&
        RkgDispCalcCursorSlotOk(0x0040F000ull) == 0u && RkgDispCalcCursorSlotOk(0x0ull) == 0u &&
        RkgDispCalcCursorSlotOk(0x0040C010ull) == 0u && RkgDispCalcCursorSlotOk(0xFFFFD000ull) == 0u &&
        RkgDispCalcCursorSlotOk(0xFFFFE000ull) == 0u,
        "slot address: iova 0x40c000 and pa 0xe6c1c000 pass; one crossing the cursor interval end, 0, an unaligned one, "
        "and two crossing 4 GiB are rejected");

  // ---- 裁剪偏移 SrcY × 256 + SrcX × 4 不变：同一放置写在物理地址上与写在 IOVA 上，只差基址 ----
  Check(RkgDispCalcCursorPlace(-10, -20, 32u, 32u, 1920u, 1080u, &P) == 1u &&
        P.MstOff == 20u * 256u + 10u * 4u && P.MstOff == 0x1428u && P.SrcX == 10u && P.SrcY == 20u,
        "[report 6.2 T8] the crop offset is still SrcY x 256 + SrcX x 4 = 20 x 256 + 10 x 4 = 0x%x", P.MstOff);
  memset(W, 0xEE, sizeof(W));
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C14000ull, &P, 0u, W, RKG_DISP_LAYER_WRITES);
  Check(N == 5u && W[0].Val == 0xE6C15428u && W[1].Val == 0x000B0015u,
        "[board] ready 0: yrgb_mst 0xe6c14000 + 0x1428 = 0x%08x, act/dsp 0x%08x (the values the board saw)", W[0].Val,
        W[1].Val);
  memset(W, 0xEE, sizeof(W));
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0x0040C000ull, &P, 0u, W, RKG_DISP_LAYER_WRITES);
  Check(N == 5u && W[0].Val == 0x0040D428u && W[1].Val == 0x000B0015u && W[3].Off == 0x1E28u && W[3].Val == 0u,
        "ready 1: the same placement on slot 3's iova writes yrgb_mst 0x40c000 + 0x1428 = 0x%08x, act/dsp unchanged, "
        "dsp_st 0", W[0].Val);
  memset(W, 0xEE, sizeof(W));
  Check(RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0x0040F000ull, &P, 0u, W, RKG_DISP_LAYER_WRITES) == 0u &&
        RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0x0040C000ull, NULL, 1u, W, RKG_DISP_LAYER_WRITES) ==
          RKG_DISP_LAYER_WRITES,
        "ready 1: an iova crossing the cursor interval end writes nothing; the rebind table from slot 3 is 11 writes");

  // ---- 两口 3D 表缓冲的自管 IOVA；端口越界不写照 ----
  Check(RkgDispCalcCtmLutIova(0u, &Iova) == 1u && Iova == 0x00410000ull &&
        RkgDispCalcCtmLutIova(1u, &Iova) == 1u && Iova == 0x00420000ull,
        "[report 4.2] the 3D LUT buffers map at port 0 iova 0x00410000 and port 1 iova 0x00420000");
  Check(RkgDispCalcCtmLutIova(RKG_DISP_PORT_COUNT, &Iova) == 0u && RkgDispCalcCtmLutIova(0u, NULL) == 0u && Iova == 0x00420000ull,
        "port 2 and a null output: rejected, the output keeps its last value (ready 0 never calls this: 3d_lut_mst keeps "
        "the physical address)");
}

// =====================================================================================================================
// DSP-SCAN-CURS cursor after restore：整组写回之后的光标、指针的源核对、快照计数的分组
// =====================================================================================================================
// 源核对喂板上的拓扑：单口 0->0、/extend 候选 1->0 + 0->1、复制 0->0 + 0->1、只用第二台 0->1（D24、D25 的板上序列）。
// 旋转喂 D3DDDI_ROTATION 的 0（没记）与 1～5。整组写回照驱动的顺序在 D41 的假寄存器上走：绑定 → 换模式失败的写回（光标 6 项
// 回快照）→ 第二个口绑着 ESMART0 时按同一条绑定路径重绑、开窗口 → 停止设备撤回（Alpha 写回重绑前读出的值，即快照值）。
void
TestCursorAfterRestore (void)
{
  RKG_DISP_CURSOR_PLAN  Plan;
  RKG_DISP_CURSOR_PLACE P;
  RKG_DISP_WIN_WRITE    Wr[RKG_DISP_LAYER_WRITES];
  RKG_DISP_SNAP_ITEM    It;
  RKG_DISP_LAYER_BIND   LBind;
  RKG_DISP_LAYER_PLAN   LPlan;
  D41_VOP2              V;
  D41_VOP2              Fw;
  uint32_t              Bad;
  uint32_t              N;
  uint32_t              i;

  Section("DSP-SCAN-CURS cursor after restore");

  // ---- 写回之后重不重开：失败写回、10 秒重写回在写回那一笔自清后重绑，停止设备不重绑 ----
  Check(RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_COMMIT_FAIL, 1u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_OPEN &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_COMMIT_FAIL, 1u, 0u, 1u) == RKG_DISP_CURSOR_AFTER_CLOSED,
        "commit failure write back: rebind, and reopen the window when the cursor is visible");
  Check(RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_RETRY, 1u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_OPEN &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_RETRY, 1u, 0u, 1u) == RKG_DISP_CURSOR_AFTER_CLOSED,
        "10 s retry write back: rebind, and reopen the window when the cursor is visible");
  Check(RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_STOP, 1u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_NONE &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_STOP, 0u, 0u, 1u) == RKG_DISP_CURSOR_AFTER_NONE,
        "stop write back: never rebound (the stop unbinds the cursor first)");
  Check(RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_COMMIT_FAIL, 0u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_NONE &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_RETRY, 0u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_NONE &&
        RkgDispCalcCursorAfterRestore(3u, 1u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_NONE,
        "layer not bound, or an unknown kind: nothing");
  // 写回那一笔没自清（10 秒重写回正是没有垂直同步时触发）：绑着就不重绑、记为没绑，与可见与否无关；没绑与停止设备仍什么都不做
  Check(RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_RETRY, 1u, 1u, 0u) == RKG_DISP_CURSOR_AFTER_DROP &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_RETRY, 1u, 0u, 0u) == RKG_DISP_CURSOR_AFTER_DROP &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_COMMIT_FAIL, 1u, 1u, 0u) == RKG_DISP_CURSOR_AFTER_DROP &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_COMMIT_FAIL, 1u, 0u, 0u) == RKG_DISP_CURSOR_AFTER_DROP &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_RETRY, 0u, 1u, 0u) == RKG_DISP_CURSOR_AFTER_NONE &&
        RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_STOP, 1u, 1u, 0u) == RKG_DISP_CURSOR_AFTER_NONE,
        "write back commit not confirmed: no rebind, the cursor is marked unbound (bound layer, either visibility); "
        "unbound layer and stop: nothing");

  // ---- 指针的源由哪几个口的光标图层显示（参数：源、Tgt[0].Feed、Tgt[1].Feed、两个口的图层可不可用、旋转） ----
  {
    uint32_t Ports = 0xEEu;

    Check(RkgDispCalcCursorPorts(0u, 0u, RKG_DISP_FEED_NONE, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x1u,
          "single 0->0: source 0 on port 0");
    Check(RkgDispCalcCursorPorts(1u, 1u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x1u &&
          RkgDispCalcCursorPorts(0u, 1u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x2u,
          "board extend 1->0 + 0->1: source 1 on port 0, source 0 on port 1, each with its own cursor layer");
    Check(RkgDispCalcCursorPorts(0u, 0u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x3u &&
          RkgDispCalcCursorPorts(0u, 0u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 0u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x3u,
          "board clone 0->0 + 0->1: one source on both ports, a window on each");
    // 源接着的口里有一个没有可用的图层：整个不收（另一个口上系统不会补画软件光标），口的位图照样回
    Check(RkgDispCalcCursorPorts(0u, 0u, 0u, RKG_DISP_FEED_NONE, 1u, 0u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND && Ports == 0x3u &&
          RkgDispCalcCursorPorts(0u, 0u, 0u, RKG_DISP_FEED_NONE, 0u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND && Ports == 0x3u &&
          RkgDispCalcCursorPorts(0u, 1u, 0u, RKG_DISP_FEED_NONE, 1u, 0u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND && Ports == 0x2u &&
          RkgDispCalcCursorPorts(1u, 1u, 0u, RKG_DISP_FEED_NONE, 1u, 0u, 1u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x1u,
          "a port of the source without a usable cursor layer: the whole source is declined; the other source is not affected");
    Check(RkgDispCalcCursorPorts(0u, RKG_DISP_FEED_NONE, RKG_DISP_FEED_NONE, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) ==
              RKG_DISP_CSHAPE_REJ_SOURCE && Ports == 0u &&
          RkgDispCalcCursorPorts(0u, 1u, 1u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_SOURCE && Ports == 0u &&
          RkgDispCalcCursorPorts(2u, 2u, 2u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_SOURCE && Ports == 0u &&
          RkgDispCalcCursorPorts(0xFFFFFFFFu, 0u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_SOURCE && Ports == 0u &&
          RkgDispCalcCursorPorts(0u, 0u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, NULL) == RKG_DISP_CSHAPE_OK,
          "a source no target is fed from, source id 2 or 0xffffffff: rejected with no port; NULL port mask is allowed");
    // 目标 2（DP）没有光标图层（第三个参数是 Tgt[2].Feed）：源同时接着目标 2 的复制一律不收（REJ_UNBOUND，系统对这个
    // 源画软件光标，三台都看得到指针），口的位图照样回这个源接着的 HDMI 口；源只接目标 2 时位图为 0，同样回
    // REJ_UNBOUND。别的源不受影响（板上扩展 0->0 + 1->2 时源 0 照常开窗口）。
    Check(RkgDispCalcCursorPorts(0u, 0u, 0u, 0u, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND && Ports == 0x3u &&
          RkgDispCalcCursorPorts(0u, 0u, RKG_DISP_FEED_NONE, 0u, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND &&
          Ports == 0x1u &&
          RkgDispCalcCursorPorts(0u, RKG_DISP_FEED_NONE, 0u, 0u, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND &&
          Ports == 0x2u,
          "clone with target 2 (0->0+0->1+0->2, 0->0+0->2, 0->1+0->2): declined, the source gets a software pointer");
    Check(RkgDispCalcCursorPorts(0u, RKG_DISP_FEED_NONE, RKG_DISP_FEED_NONE, 0u, 1u, 1u, 1u, &Ports) ==
              RKG_DISP_CSHAPE_REJ_UNBOUND && Ports == 0u &&
          RkgDispCalcCursorPorts(1u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND &&
          Ports == 0x0u,
          "a source on target 2 only (0->2, or 1->2 next to 0->0): declined with no hdmi port");
    Check(RkgDispCalcCursorPorts(0u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_OK &&
          Ports == 0x1u &&
          RkgDispCalcCursorPorts(0u, 0u, 1u, 1u, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x1u &&
          RkgDispCalcCursorPorts(1u, 0u, 1u, 0u, 1u, 1u, 1u, &Ports) == RKG_DISP_CSHAPE_OK && Ports == 0x2u,
          "target 2 fed by another source: source 0 on port 0 keeps its window, source 1 on port 1 too");
    Bad = 0u;
    for (i = 2u; i <= 5u; i++) {
      Bad += (RkgDispCalcCursorPorts(0u, 0u, 1u, RKG_DISP_FEED_NONE, 1u, 1u, i, &Ports) != RKG_DISP_CSHAPE_REJ_ROTATION) ? 1u : 0u;
    }
    Check(Bad == 0u && RkgDispCalcCursorPorts(0u, 0u, 1u, RKG_DISP_FEED_NONE, 1u, 1u, 0u, &Ports) == RKG_DISP_CSHAPE_OK &&
          RkgDispCalcCursorPorts(0u, 1u, 1u, RKG_DISP_FEED_NONE, 1u, 1u, 2u, &Ports) == RKG_DISP_CSHAPE_REJ_SOURCE &&
          RkgDispCalcCursorPorts(0u, 0u, 0u, RKG_DISP_FEED_NONE, 1u, 0u, 2u, &Ports) == RKG_DISP_CSHAPE_REJ_UNBOUND,
          "d3dddi rotation 0 (not recorded) and 1 ok; 90, 180, 270 and 5 rejected; the order is source, layer, rotation "
          "(wrong %u)", Bad);
    // 新形状的槽：槽 1～3 里两个源都没在用的第一个
    Check(RkgDispCalcCursorFreeSlot(0u, 0u) == 1u && RkgDispCalcCursorFreeSlot(1u, 0u) == 2u &&
          RkgDispCalcCursorFreeSlot(0u, 1u) == 2u && RkgDispCalcCursorFreeSlot(1u, 2u) == 3u &&
          RkgDispCalcCursorFreeSlot(2u, 1u) == 3u && RkgDispCalcCursorFreeSlot(2u, 3u) == 1u &&
          RkgDispCalcCursorFreeSlot(3u, 1u) == 2u && RkgDispCalcCursorFreeSlot(2u, 2u) == 1u &&
          RkgDispCalcCursorFreeSlot(1u, 1u) == 2u,
          "free shape slot: the first of slots 1..3 that neither source uses");
    Check(RkgDispCalcCursorWindowOf(RKG_DISP_PORT0) == RKG_DISP_WIN_ESMART3 &&
          RkgDispCalcCursorWindowOf(RKG_DISP_PORT1) == RKG_DISP_WIN_ESMART1 && RkgDispCalcCursorWindowOf(2u) == 0u,
          "cursor window of a port: esmart3 on port 0, esmart1 on port 1, none beyond");
  }
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_CSHAPE_REASONS; i++) {
    Bad += (strcmp(RkgDispCalcCursorShapeName(i), "unknown") == 0) ? 1u : 0u;
  }
  Check(Bad == 0u && strcmp(RkgDispCalcCursorShapeName(RKG_DISP_CSHAPE_REASONS), "unknown") == 0,
        "every shape result has its own english name, others are \"unknown\" (missing %u)", Bad);

  // ---- 快照计数分组：窗口块槽 0～8 是 ESMART2，槽 9～14 是光标的 6 项（日志里 esmart2 9、esmart3 6），
  // ---- 槽 15～42 是 Cluster 与混合器项（cluster2 0x1400 块、cluster3 0x1600 块、混合器 0x690/0x6A0） ----
  Bad = 0u;
  for (i = 0u; i < RkgDispCalcSnapItemCount(); i++) {
    (void)RkgDispCalcSnapItem(i, &It);
    if (It.Block != RKG_DISP_SNAP_BLK_WIN) {
      continue;
    }
    if (It.Slot < RKG_DISP_SNAP_WIN_ESMART2_COUNT) {
      Bad += (It.Off < 0x1C00u || It.Off >= 0x1E00u) ? 1u : 0u;
    } else if (It.Slot < RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT) {
      Bad += ((It.Off >= 0x6B0u && It.Off <= 0x6BCu) || It.Off == 0x1E10u || It.Off == 0x1E00u) ? 0u : 1u;
    } else if (It.Slot < RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT +
                          RKG_DISP_SNAP_WIN_CLUSTER_COUNT) {
      Bad += (It.Off < 0x1400u || It.Off > 0x1500u) ? 1u : 0u;
    } else if (It.Slot < RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT +
                          2u * RKG_DISP_SNAP_WIN_CLUSTER_COUNT) {
      Bad += (It.Off < 0x1600u || It.Off > 0x1700u) ? 1u : 0u;
    } else {
      Bad += ((It.Off >= 0x690u && It.Off <= 0x69Cu) || (It.Off >= 0x6A0u && It.Off <= 0x6ACu)) ? 0u : 1u;
    }
  }
  Check(Bad == 0u && RKG_DISP_SNAP_WIN_ESMART2_COUNT == 9u && RKG_DISP_SNAP_WIN_CURSOR_COUNT == 6u &&
        RKG_DISP_SNAP_WIN_CLUSTER_COUNT == 10u && RKG_DISP_SNAP_WIN_MIXER_COUNT == 8u,
        "window block: slots 0..8 esmart2, 9..14 cursor, 15..34 cluster2/3 (0x1400/0x1600 blocks), 35..42 mixers 4/5 "
        "(0x690/0x6A0) (wrong %u)", Bad);

  // ---- 照驱动的顺序：绑定 → 换模式失败的整组写回 → 重绑开窗口 → 停止设备撤回 ----
  D41Firmware(&Fw);
  V = Fw;
  (void)RkgDispCalcCursorPlan(D41_PORT_A, D41_LAYER_A, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan);
  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    *D41Reg(&V, Plan.AlphaOff + 4u * i) = RkgDispCursorAlphaVal[i];
  }
  {
    RKG_DISP_WIN_GEOM GeomId;                    // 1:1 的窗口几何

    RkgDispCalcGeomIdentity(64u, 64u, 256u, &GeomId);
    N = RkgDispCalcLayerWindowWrites(RKG_DISP_CURSOR_WINDOW, D41_CURSOR_PA, &GeomId, Wr, RKG_DISP_LAYER_WRITES);
  }
  for (i = 0u; i < N; i++) {
    uint32_t *R = D41Reg(&V, Wr[i].Off);

    *R = (Wr[i].Mask == RKG_DISP_LAYER_ANY) ? Wr[i].Val : ((*R & ~Wr[i].Mask) | (Wr[i].Val & Wr[i].Mask));
  }
  // 整组写回：光标的 6 项按快照合入（快照 = 固件值 & 掩码）
  for (i = 0u; i < RKG_DISP_SNAP_WIN_CURSOR_COUNT; i++) {
    uint32_t *R;

    (void)RkgDispCalcSnapItem(D41_SNAP_CURSOR_BASE + i, &It);
    R = D41Reg(&V, It.Off);
    *R = (*R & ~It.Mask) | (*D41Reg(&Fw, It.Off) & It.Mask);
  }
  Check((*D41Reg(&V, 0x1E10u) & 1u) == 0u && *D41Reg(&V, 0x6B0u) == *D41Reg(&Fw, 0x6B0u) && *D41Reg(&V, 0x6B0u) == 0u,
        "after the commit-fail write back: esmart3 closed, mixer 6 (0x6b0) back to the start value 0");
  // 重绑：与绑定同一条路径。这时第二个口已绑上 ESMART0（扩展桌面），它的绑定计划给的层序与归属就是计划的输入；
  // 光标仍在混合器 6。再写 Alpha 与 11 笔（槽 1、位置 (100,200)）
  LBind.PortSel = D41_PORT_A;
  LBind.LayerSel = D41_LAYER_A;
  LBind.Port = RKG_DISP_PORT1;
  LBind.Window = RKG_DISP_WIN_ESMART0;
  LBind.HDisplay = RKG_DISP_LAYER_WIDTH;
  LBind.HSyncLen = RKG_DISP_VP1_HSYNC_LEN;
  (void)RkgDispCalcLayerPlan(&LBind, &LPlan);
  (void)RkgDispCalcCursorPlace(100, 200, 32u, 32u, 1920u, 1080u, &P);
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, D41_CURSOR_PA + RKG_DISP_CURSOR_SLOT_LEN, &P, 1u, Wr, RKG_DISP_LAYER_WRITES);
  Check(RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_COMMIT_FAIL, 1u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_OPEN &&
        RkgDispCalcCursorPlan(LPlan.NewPortSel, LPlan.NewLayerSel, RKG_DISP_PORT0, RKG_DISP_WIN_ESMART2, &Plan) ==
            RKG_DISP_CURSOR_OK && Plan.AlphaOff == 0x6B0u && N == RKG_DISP_LAYER_WRITES,
        "rebind decided with port 1's esmart0 on (ovl_port_sel 0x%08x): plan ok at mixer %u (0x%03x), 11 writes",
        LPlan.NewPortSel, Plan.Mixer, Plan.AlphaOff);
  for (i = 0u; i < RKG_DISP_MIX_ALPHA_REGS; i++) {
    *D41Reg(&V, Plan.AlphaOff + 4u * i) = RkgDispCursorAlphaVal[i];
  }
  for (i = 0u; i < N; i++) {
    uint32_t *R = D41Reg(&V, Wr[i].Off);

    *R = (Wr[i].Mask == RKG_DISP_LAYER_ANY) ? Wr[i].Val : ((*R & ~Wr[i].Mask) | (Wr[i].Val & Wr[i].Mask));
  }
  Check((*D41Reg(&V, 0x1E10u) & 1u) == 1u && *D41Reg(&V, 0x1E14u) == 0xE6C14000u && *D41Reg(&V, 0x1E28u) == 0x00C80064u &&
        *D41Reg(&V, 0x1E20u) == 0x001F001Fu && *D41Reg(&V, 0x6B0u) == 0x00FF0124u && *D41Reg(&V, 0x604u) == D41_LAYER_A,
        "after the rebind: esmart3 on at slot 1 (0xe6c14000), 32x32 at (100,200), cursor alpha back at 0x6b0, layer_sel "
        "unchanged");
  // 停止设备：先撤回（关窗口，Alpha 写回重绑前读出的值——写回之后就是快照值），再整组写回按快照合入，之后不重绑
  for (i = 0u; i < RKG_DISP_SNAP_WIN_CURSOR_COUNT; i++) {
    uint32_t *R;

    (void)RkgDispCalcSnapItem(D41_SNAP_CURSOR_BASE + i, &It);
    R = D41Reg(&V, It.Off);
    *R = (*R & ~It.Mask) | (*D41Reg(&Fw, It.Off) & It.Mask);
    if (It.Off == 0x1E10u) {
      *R &= ~RKG_DISP_LAYER_WIN_EN;
    }
  }
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_SNAP_WIN_CURSOR_COUNT; i++) {
    (void)RkgDispCalcSnapItem(D41_SNAP_CURSOR_BASE + i, &It);
    Bad += (*D41Reg(&V, It.Off) != *D41Reg(&Fw, It.Off)) ? 1u : 0u;
  }
  Check(Bad == 0u && RkgDispCalcCursorAfterRestore(RKG_DISP_RESTORE_KIND_STOP, 0u, 1u, 1u) == RKG_DISP_CURSOR_AFTER_NONE,
        "stop: after the unbind the 6 cursor items equal the snapshot and the write back does not rebind (differ %u)", Bad);
}

// =====================================================================================================================
// DSP-SCAN-CURS cursor gate：光标窗口"该不该开"的判定（RkgDispCalcCursorGate）
// =====================================================================================================================
// 真实输入取板上对调线缆一轮的实测值（Pixio 接第一个口、Linkr 接第二个口）：对调后
// Tgt[0].Feed 0、源位图 {0x1, 0x2}，平常接法 Tgt[0].Feed 1、位图 {0x2, 0x1}；位置与坐标取光标位置行的采样
// 行（(1024,428)、(1175,371)、(10,0)、(1871,224) 与隐藏时的 (0,0)），屏幕 1920×1080（第一个口切完 2560×1440@120、
// 3840×2160@50、3840×2160@60 后停在 1920×1080@60），换模式期间 Port0Win 还是旧窗口用 1280×720 与 3840×2160 两个
// 构造档补边界。SourceOk 与 PlaceOk 不手工设值，用 RkgDispCalcCursorPorts 与 RkgDispCalcCursorPlace 现算——门判
// 吃的就是这两步的结果（SourceOk 照驱动的拆法：回 REJ_SOURCE 或 REJ_UNBOUND 才算源不成立，REJ_ROTATION 时源仍算成立）。
static uint32_t
D96Expect (uint32_t Bound, uint32_t ShapeOk, uint32_t SrcValid, uint32_t ReqVisible, uint32_t SourceOk,
           uint32_t Rotated, uint32_t PlaceOk)
{
  if (Bound == 0u) {
    return RKG_DISP_CWIN_UNBOUND;
  }
  if (ShapeOk == 0u) {
    return RKG_DISP_CWIN_NOSHAPE;
  }
  if (SrcValid == 0u) {
    return RKG_DISP_CWIN_INVSRC;
  }
  if (ReqVisible == 0u) {
    return RKG_DISP_CWIN_HIDDEN;
  }
  if (SourceOk == 0u) {
    return RKG_DISP_CWIN_NOPORT;
  }
  if (Rotated != 0u) {
    return RKG_DISP_CWIN_ROTATED;
  }
  if (PlaceOk == 0u) {
    return RKG_DISP_CWIN_OFFSCREEN;
  }
  return RKG_DISP_CWIN_OK;
}

// 源核对照驱动的拆法：RkgDispCalcCursorPorts 回 REJ_SOURCE 或 REJ_UNBOUND 才算源不成立，REJ_ROTATION 时源仍算成立。
static uint32_t
D96SourceOk (uint32_t Source, uint32_t Feed0, uint32_t Feed1, uint32_t Usable0, uint32_t Usable1, uint32_t Rotation)
{
  uint32_t Res = RkgDispCalcCursorPorts(Source, Feed0, Feed1, RKG_DISP_FEED_NONE, Usable0, Usable1, Rotation, NULL);

  return (Res == RKG_DISP_CSHAPE_REJ_SOURCE || Res == RKG_DISP_CSHAPE_REJ_UNBOUND) ? 0u : 1u;
}

void
TestCursorGate (void)
{
  RKG_DISP_CURSOR_PLACE Pl;
  uint32_t Bad;
  uint32_t Ok;
  uint32_t So;
  uint32_t Po;
  uint32_t i;
  uint32_t b, s, v, r, q, w, y;               // 七个输入的全组合扫描

  Section("DSP-SCAN-CURS cursor gate");

  // ---- 128 格全组合逐格对照：回值 = 文档顺序里第一条不成立的，全成立才回 OK ----
  Bad = 0u;
  Ok = 0u;
  for (b = 0u; b < 2u; b++) {
    for (s = 0u; s < 2u; s++) {
      for (v = 0u; v < 2u; v++) {
        for (r = 0u; r < 2u; r++) {
          for (q = 0u; q < 2u; q++) {
            for (w = 0u; w < 2u; w++) {
              for (y = 0u; y < 2u; y++) {
                uint32_t Got = RkgDispCalcCursorGate(b, s, v, r, q, w, y);

                Bad += (Got != D96Expect(b, s, v, r, q, w, y)) ? 1u : 0u;
                // rotated 置 1 的格：源核对不过时报 not on port 0（源核对在前），源核对过时报 rotated；两种都不回 ok，
                // 数 ok 只数 rotated = 0 的
                Ok += ((Got == RKG_DISP_CWIN_OK) && (w == 0u)) ? 1u : 0u;
              }
            }
          }
        }
      }
    }
  }
  Check(Bad == 0u && Ok == 1u, "128 combinations: the result is the first unsatisfied condition in order, and only the "
        "all-satisfied combination says ok (mismatch %u, ok %u)", Bad, Ok);
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 1u, 1u, 1u) == RKG_DISP_CWIN_ROTATED,
        "degenerate row (source ok with rotated set, the source-0-drives-port-0-rotated case): rotated");

  // ---- 逐条钉住：从全成立的格子每次只关一条，回对应的那条原因 ----
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 1u, 0u, 1u) == RKG_DISP_CWIN_OK, "all satisfied: ok");
  Check(RkgDispCalcCursorGate(0u, 1u, 1u, 1u, 1u, 0u, 1u) == RKG_DISP_CWIN_UNBOUND, "layer unbound: unbound");
  Check(RkgDispCalcCursorGate(1u, 0u, 1u, 1u, 1u, 0u, 1u) == RKG_DISP_CWIN_NOSHAPE, "no shape installed: no shape");
  Check(RkgDispCalcCursorGate(1u, 1u, 0u, 1u, 1u, 0u, 1u) == RKG_DISP_CWIN_INVSRC, "owned source id invalid: bad source");
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 0u, 1u, 0u, 1u) == RKG_DISP_CWIN_HIDDEN, "system says hidden: hidden");
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 0u, 0u, 1u) == RKG_DISP_CWIN_NOPORT,
        "shape's source does not drive port 0: not on port 0");
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 0u, 1u, 1u) == RKG_DISP_CWIN_NOPORT,
        "source does not drive port 0 and is rotated: not on port 0 (the source check precedes the rotation)");
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 1u, 0u, 0u) == RKG_DISP_CWIN_OFFSCREEN, "fully off screen: off screen");

  // ---- 未定与越界值照"真"处理：门判只分 0 与非 0（与驱动的口径一致） ----
  Check(RkgDispCalcCursorGate(2u, 0xFFFFFFFFu, 3u, 0x80000000u, 7u, 0u, 0xFFFFu) == RKG_DISP_CWIN_OK,
        "non-zero garbage in every input behaves as true");

  // ---- 板上对调线缆的整条链：源核对与放置现算，门判照驱动的拆法拆 SourceOk / Rotated ----
  // 对调后（源 0 驱动第一个口）：指针的形状属于源 0，位置 (1024,428) 在 1920×1080 屏内 -> 该开窗口
  So = D96SourceOk(0u, 0u, 1u, 1u, 1u, 1u);
  Po = RkgDispCalcCursorPlace(1024, 428, 32u, 32u, 1920u, 1080u, &Pl);
  Check(So == 1u && Po == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 0u, Po) == RKG_DISP_CWIN_OK,
        "board after the cable swap (source 0 feeds target 0, source 1 feeds target 1): the port 0 window opens");
  // 开发板故障的那段（采样行都停在这格）：源 1 的形状被拒把已装的形状抹掉后，位置行照样
  // "source 0 … visible 1"，门判回 no shape——这就是窗口一直关着的原因；修后已装的形状保留，同一格回 ok
  Check(RkgDispCalcCursorGate(1u, 0u, 1u, 1u, So, 0u, Po) == RKG_DISP_CWIN_NOSHAPE,
        "board bug (a declined shape for source 1 had cleared the installed shape): no shape installed");
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 0u, Po) == RKG_DISP_CWIN_OK,
        "after the fix the installed shape survives a declined shape for another source: window opens again");
  // 鼠标挪去第二台：系统给源 0 的隐藏行（(0,0) visible 0）-> hidden；给源 1 的位置行驱动本来就不记（不是形状的源）
  Check(RkgDispCalcCursorGate(1u, 1u, 1u, 0u, So, 0u, Po) == RKG_DISP_CWIN_HIDDEN,
        "board, pointer moved to the second monitor (the hide row (0,0) visible 0): hidden");
  // 平常接法（源 1 驱动第一个口、源 0 驱动第二个口）：两个源的形状都可用，各自的口各开一个窗口。
  // 位置取 70-cursor-lines.txt 采样行 #6144 的实测 (1175,371)——那一轮是源 0 驱动第一个口，这里互换后作源 1 的
  // 位置，同样落在 1920×1080 屏内
  So = D96SourceOk(1u, 1u, 0u, 1u, 1u, 1u);
  Po = RkgDispCalcCursorPlace(1175, 371, 32u, 32u, 1920u, 1080u, &Pl);
  Check(So == 1u && Po == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 0u, Po) == RKG_DISP_CWIN_OK,
        "board normal cabling (source 1 feeds target 0): the port 0 window opens");
  So = D96SourceOk(0u, 1u, 0u, 1u, 1u, 1u);
  Check(So == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 0u, 1u) == RKG_DISP_CWIN_OK,
        "board normal cabling, pointer on the second monitor (source 0 feeds target 1): the port 1 window opens");
  // 第二个口的光标图层不可用（绑定被拒）时源 0 的形状不收：门判报源不成立，那一台由系统画软件光标
  So = D96SourceOk(0u, 1u, 0u, 1u, 0u, 1u);
  Check(So == 0u && RkgDispCalcCursorGate(0u, 1u, 1u, 1u, So, 0u, 1u) == RKG_DISP_CWIN_UNBOUND &&
        RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 0u, 1u) == RKG_DISP_CWIN_NOPORT,
        "port 1 cursor layer not usable: the port 1 window stays off (unbound first, then no usable layer)");
  // 复制（一个源接两个目标，两个口各自点亮）：两个口的图层都可用时两个口都开；第二个口的不可用时第一个口也不开
  // （只开一边的话第二台看不到指针）。
  So = D96SourceOk(0u, 0u, 0u, 1u, 1u, 1u);
  Check(So == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 0u, 1u) == RKG_DISP_CWIN_OK,
        "clone (source 0 feeds both targets, both layers usable): a window on each port");
  So = D96SourceOk(0u, 0u, 0u, 1u, 0u, 1u);
  Check(So == 0u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 0u, 1u) == RKG_DISP_CWIN_NOPORT,
        "clone with no usable cursor layer on port 1: the port 0 window stays off too (software cursor on both)");
  // 复制到目标 2（DP 没有光标图层）：同一个源接着的 HDMI 口的窗口也关（no usable layer），系统画的软件光标三台都有；
  // 目标 2 由另一个源喂时 HDMI 口照常开。源核对照驱动的拆法（REJ_SOURCE 或 REJ_UNBOUND 才算不成立）。
  {
    uint32_t R0 = RkgDispCalcCursorPorts(0u, 0u, 0u, 0u, 1u, 1u, 1u, NULL);
    uint32_t R1 = RkgDispCalcCursorPorts(0u, 0u, RKG_DISP_FEED_NONE, 1u, 1u, 1u, 1u, NULL);
    uint32_t S0 = (R0 == RKG_DISP_CSHAPE_REJ_SOURCE || R0 == RKG_DISP_CSHAPE_REJ_UNBOUND) ? 0u : 1u;
    uint32_t S1 = (R1 == RKG_DISP_CSHAPE_REJ_SOURCE || R1 == RKG_DISP_CSHAPE_REJ_UNBOUND) ? 0u : 1u;

    Check(S0 == 0u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, S0, 0u, 1u) == RKG_DISP_CWIN_NOPORT &&
          S1 == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, S1, 0u, 1u) == RKG_DISP_CWIN_OK,
          "clone 0->0+0->1+0->2: the hdmi windows stay off (no usable layer on target 2); 0->0 next to 1->2: opens");
  }
  // 换模式期间（采样行 (10,0)、(1871,224)）：Port0Win 还是旧窗口时坐标照样落在旧屏内的判在屏内；旧窗口比新模式小、
  // 坐标落在旧屏外的那几帧判屏外（构造档：Port0Win 1280×720 未更新），窗口等下一次位置行再开
  Po = RkgDispCalcCursorPlace(10, 0, 32u, 32u, 1920u, 1080u, &Pl);
  Check(Po == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 1u, 0u, Po) == RKG_DISP_CWIN_OK,
        "board sample (10,0): on screen");
  Po = RkgDispCalcCursorPlace(1871, 224, 32u, 32u, 1920u, 1080u, &Pl);
  Check(Po == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 1u, 0u, Po) == RKG_DISP_CWIN_OK,
        "board sample (1871,224) near the right edge (4-pixel rule): on screen");
  Po = RkgDispCalcCursorPlace(1024, 428, 48u, 48u, 3840u, 2160u, &Pl);
  Check(Po == 1u, "stale bigger window (3840x2160 mid modeset): coordinates still inside, on screen");
  Po = RkgDispCalcCursorPlace(1704, 297, 32u, 32u, 1280u, 720u, &Pl);
  Check(Po == 0u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 1u, 0u, Po) == RKG_DISP_CWIN_OFFSCREEN,
        "stale smaller window (1280x720, constructed): request beyond it stays off until the next position");
  // 换模式期间形状重装：先隐藏（hidden）、形状装好仍隐藏（no shape 不该出现，形状已装）、系统再报可见（ok）
  Check(RkgDispCalcCursorGate(1u, 0u, 1u, 0u, 1u, 0u, 1u) == RKG_DISP_CWIN_NOSHAPE &&
        RkgDispCalcCursorGate(1u, 1u, 1u, 0u, 1u, 0u, 1u) == RKG_DISP_CWIN_HIDDEN &&
        RkgDispCalcCursorGate(1u, 1u, 1u, 1u, 1u, 0u, 1u) == RKG_DISP_CWIN_OK,
        "shape reinstalled during a mode change: hide clears the shape, reinstall waits hidden, the next visible row opens");
  // 旋转（板的 Rotation 记 0 = 没记、1 = 不旋转；2 起判旋转）：源在第一个口上但带旋转，源核对函数也拒（回
  // REJ_ROTATION），SourceOk 照驱动的拆法仍算成立，门判报 rotated
  So = D96SourceOk(0u, 0u, 1u, 1u, 1u, 2u);
  Check(So == 1u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 1u, 1u) == RKG_DISP_CWIN_ROTATED,
        "rotated source (rotation 2) driving port 0: rotated");
  // 源核对不过且带旋转（源 0 接着的第二个口没有可用的图层，模式又带旋转）：源核对先回 REJ_UNBOUND，门判报源不报旋转
  So = D96SourceOk(0u, 1u, 0u, 1u, 0u, 2u);
  Check(So == 0u && RkgDispCalcCursorGate(1u, 1u, 1u, 1u, So, 1u, 1u) == RKG_DISP_CWIN_NOPORT,
        "rotated source on a port without a usable layer (rotation 2): the source check wins over rotated");

  // ---- 每条原因有自己的英文名，表外回 unknown ----
  Bad = 0u;
  for (i = 0u; i < RKG_DISP_CWIN_REASONS; i++) {
    Bad += (strcmp(RkgDispCalcCursorWinName(i), "unknown") == 0) ? 1u : 0u;
  }
  Check(Bad == 0u && strcmp(RkgDispCalcCursorWinName(RKG_DISP_CWIN_REASONS), "unknown") == 0,
        "every gate result has its own english name, others are \"unknown\" (missing %u)", Bad);
}

// =====================================================================================================================
// DSP-SCAN-CURS cursor two ports：按桌面几何的放置、第二个口的窗口写表与绑定计划
// =====================================================================================================================
// 桌面窗口的几何用缩放计划的纯函数现算（与驱动绑桌面窗口时同一个函数），尺寸取板上两台显示器的组合：源 1920×1080
// 接 3840×2160 的目标（复制到 4K 那一台，放大 2 倍）、接 1280×720 的目标（缩小到 2/3）、源 3840×2160 接 1280×720
// （缩小到 1/3，竖向隔 1 行取）、源 1280×720 居中放在 1920×1080 里。
static void
D129Geom (uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH, RKG_DISP_WIN_GEOM *G)
{
  memset(G, 0, sizeof(*G));
  G->SrcW = SrcW;
  G->SrcH = SrcH;
  G->Pitch = SrcW * 4u;
  G->DstW = DstW;
  G->DstH = DstH;
  (void)RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, Scaling, SrcW, SrcH, DstW, DstH, &G->Plan);
}

void
TestCursorTwoPorts (void)
{
  RKG_DISP_WIN_GEOM     G;
  RKG_DISP_CURSOR_PLACE P;
  RKG_DISP_CURSOR_PLACE Q;
  RKG_DISP_CURSOR_PLACE Up;
  RKG_DISP_CURSOR_PLACE Gt;
  RKG_DISP_CURSOR_PLAN  Plan;
  RKG_DISP_WIN_WRITE    W[RKG_DISP_LAYER_WRITES];
  uint32_t              N;
  uint32_t              F;
  uint32_t              Bad;

  Section("DSP-SCAN-CURS cursor two ports");

  // ---- 1:1 的桌面：与不带几何的放置逐项相同，缩放的几项取不缩放的值 ----
  D129Geom(RKG_DISP_SCALE_IDENTITY, 1920u, 1080u, 1920u, 1080u, &G);
  N = RkgDispCalcCursorPlaceGeom(1024, 428, 32u, 32u, &G, &P);
  (void)RkgDispCalcCursorPlace(1024, 428, 32u, 32u, 1920u, 1080u, &Q);
  Check(N == 1u && memcmp(&P, &Q, sizeof(P)) == 0 && P.DstX == 1024u && P.DstY == 428u && P.DstW == 32u &&
        P.DstH == 32u && P.Factor == 0u && P.SclCtrl == 0x44u && P.Gt == 0u,
        "identity desktop 1920x1080: same placement as without a geometry, no scaling (dst %ux%u, scl_ctrl 0x%02X)",
        P.DstW, P.DstH, P.SclCtrl);
  N = RkgDispCalcCursorPlaceGeom(-10, -20, 32u, 32u, &G, &P);
  Check(N == 1u && P.SrcX == 10u && P.SrcY == 20u && P.Width == 22u && P.Height == 12u && P.DstX == 0u && P.DstY == 0u &&
        P.MstOff == 20u * 256u + 10u * 4u && P.DstW == 22u && P.DstH == 12u,
        "identity desktop, top-left clip: the source rectangle moves in, the shown size equals the taken size");

  // ---- 居中（源 1280×720 放在 1920×1080 的 (320,180)）：只加目标矩形的左上角，裁剪按源的宽高 ----
  D129Geom(RKG_DISP_SCALE_CENTERED, 1280u, 720u, 1920u, 1080u, &G);
  N = RkgDispCalcCursorPlaceGeom(100, 200, 32u, 32u, &G, &P);
  Check(G.Plan.DstX == 320u && G.Plan.DstY == 180u && N == 1u && P.DstX == 420u && P.DstY == 380u && P.Width == 32u &&
        P.DstW == 32u && P.SclCtrl == 0x44u && P.Factor == 0u,
        "centered 1280x720 in 1920x1080: the window moves by the desktop rectangle origin, at (%u,%u)", P.DstX, P.DstY);
  N = RkgDispCalcCursorPlaceGeom(1270, 710, 32u, 32u, &G, &P);
  Check(N == 1u && P.Width == 10u && P.Height == 10u && P.DstX == 320u + 1270u && P.DstY == 180u + 710u,
        "centered: the pointer is clipped at the edge of the source, not of the screen (%ux%u at (%u,%u))", P.Width,
        P.Height, P.DstX, P.DstY);
  Check(RkgDispCalcCursorPlaceGeom(1280, 100, 32u, 32u, &G, &P) == 0u,
        "centered: a pointer beyond the source is off screen even though the screen is wider");

  // ---- 放大 2 倍（源 1920×1080 拉伸到 3840×2160，复制到 4K 那一台）----
  D129Geom(RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 3840u, 2160u, &G);
  N = RkgDispCalcCursorPlaceGeom(100, 200, 32u, 32u, &G, &Up);
  F = RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_UP, 32u, 64u);
  Check(N == 1u && Up.SrcX == 0u && Up.Width == 32u && Up.Height == 32u && Up.DstX == 200u && Up.DstY == 400u &&
        Up.DstW == 64u && Up.DstH == 64u && Up.Factor == ((F << 16) | F) && F != 0u && Up.SclCtrl == 0x55u && Up.Gt == 0u,
        "stretched x2: a 32x32 pointer at (100,200) is shown 64x64 at (%u,%u), factor 0x%08X, scl_ctrl 0x%02X", Up.DstX,
        Up.DstY, Up.Factor, Up.SclCtrl);
  N = RkgDispCalcCursorPlaceGeom(1910, 1075, 32u, 32u, &G, &P);
  Check(N == 1u && P.Width == 10u && P.Height == 5u && P.DstX == 3820u && P.DstY == 2150u && P.DstW == 20u &&
        P.DstH == 10u && P.DstX + P.DstW == 3840u && P.DstY + P.DstH == 2160u,
        "stretched x2, bottom-right clip: 10x5 taken, shown 20x10 ending at the screen edge");
  N = RkgDispCalcCursorPlaceGeom(-10, 0, 32u, 32u, &G, &P);
  Check(N == 1u && P.SrcX == 10u && P.Width == 22u && P.DstX == 0u && P.DstW == 44u && P.MstOff == 40u,
        "stretched x2, left clip: the source starts at column 10, 22 columns shown 44 wide at x 0");
  N = RkgDispCalcCursorPlaceGeom(1918, 100, 32u, 32u, &G, &P);
  Check(N == 1u && P.Width == 4u && P.DstW == 8u && P.DstX == 3832u,
        "stretched x2, 2 pixels left at the right edge: the 4-pixel minimum window is scaled too (4 -> 8 at x %u)", P.DstX);

  // ---- 缩小到 2/3（源 1920×1080 拉伸到 1280×720）：Esmart 横向缩小要偶数宽 ----
  D129Geom(RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 1280u, 720u, &G);
  N = RkgDispCalcCursorPlaceGeom(300, 300, 32u, 32u, &G, &P);
  F = RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, 32u, 22u);
  Check(N == 1u && P.Width == 32u && P.Height == 32u && P.DstX == 200u && P.DstY == 200u && P.DstW == 22u &&
        P.DstH == 22u && P.Factor == ((F << 16) | F) && P.SclCtrl == 0x66u && P.Gt == 0u,
        "stretched x2/3: a 32x32 pointer at (300,300) is shown 22x22 at (200,200), scl_ctrl 0x%02X", P.SclCtrl);
  N = RkgDispCalcCursorPlaceGeom(301, 300, 31u, 31u, &G, &P);
  Check(N == 1u && (P.Width & 1u) == 0u && (P.DstW & 1u) == 0u && P.Width == 32u && P.SrcX == 0u && P.Height == 31u &&
        P.DstW < P.Width,
        "stretched x2/3, odd 31-wide shape: the taken width grows to 32 into the transparent padding, both widths even "
        "(%u -> %u)", P.Width, P.DstW);
  N = RkgDispCalcCursorPlaceGeom(-1, 300, 64u, 64u, &G, &P);
  Check(N == 1u && P.SrcX + P.Width == 64u && (P.Width & 1u) == 0u && (P.DstW & 1u) == 0u && P.SrcX == 2u &&
        P.MstOff == P.SrcY * 256u + P.SrcX * 4u,
        "stretched x2/3, odd width ending at the last slot column: one column less from the left (src x %u, %u -> %u)",
        P.SrcX, P.Width, P.DstW);

  // ---- 缩小到 1/3（源 3840×2160 拉伸到 1280×720）：竖向隔 1 行取 ----
  D129Geom(RKG_DISP_SCALE_STRETCHED, 3840u, 2160u, 1280u, 720u, &G);
  N = RkgDispCalcCursorPlaceGeom(300, 300, 48u, 48u, &G, &Gt);
  Check(N == 1u && Gt.Width == 48u && Gt.Height == 48u && Gt.DstX == 100u && Gt.DstY == 100u && Gt.DstW == 16u &&
        Gt.DstH == 16u && Gt.SclCtrl == 0x66u && Gt.Gt == RKG_DISP_LAYER_GT2,
        "stretched x1/3: a 48x48 pointer is shown 16x16 at (100,100) with every other line skipped (gt 0x%03X)", Gt.Gt);

  // ---- 不可用的输入 ----
  D129Geom(RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 3840u, 2160u, &G);
  Q = Up;
  Bad = RkgDispCalcCursorPlaceGeom(5000, 100, 32u, 32u, &G, &Q);
  Bad += RkgDispCalcCursorPlaceGeom(100, 100, 32u, 32u, NULL, &Q);
  Bad += RkgDispCalcCursorPlaceGeom(100, 100, 32u, 32u, &G, NULL);
  Bad += RkgDispCalcCursorPlaceGeom(100, 100, 65u, 32u, &G, &Q);
  G.Plan.Result = RKG_DISP_SCALE_REJ_LIMIT;
  Bad += RkgDispCalcCursorPlaceGeom(100, 100, 32u, 32u, &G, &Q);
  Check(Bad == 0u && memcmp(&Q, &Up, sizeof(Q)) == 0,
        "off screen, null geometry or output, shape above 64, rejected scale plan: 0 and the output is not touched");

  // ---- 第二个口的窗口写表（ESMART1 在 0x1A00）----
  (void)RkgDispCalcCursorPlace(100, 200, 32u, 32u, 1920u, 1080u, &Q);
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &Q, RKG_DISP_CURSOR_WR_MOVE, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == 5u && W[0].Off == 0x1A14u && W[0].Val == 0xE6C18000u && W[1].Off == 0x1A20u && W[1].Val == 0x001F001Fu &&
        W[2].Off == 0x1A24u && W[2].Val == 0x001F001Fu && W[3].Off == 0x1A28u && W[3].Val == ((200u << 16) | 100u) &&
        W[4].Off == 0x1A10u && W[4].Mask == RKG_DISP_LAYER_WIN_EN && W[4].Val == RKG_DISP_LAYER_WIN_EN,
        "port 1 identity move: 5 writes on esmart1 (mst 0x%04X, act, dsp_info, dsp_st, win_en at 0x%04X)", W[0].Off,
        W[4].Off);
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, NULL, RKG_DISP_CURSOR_WR_MOVE, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == 1u && W[0].Off == 0x1A10u && W[0].Mask == RKG_DISP_LAYER_WIN_EN && W[0].Val == 0u,
        "port 1 close: one write, win_en 0 on esmart1");
  // 带缩放的放置 7 笔：前面多 SCL_FACTOR 与 SCL_CTRL，最后一笔连隔行取位一起写
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &Up, RKG_DISP_CURSOR_WR_MOVE, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == 7u && W[0].Off == 0x1A34u && W[0].Val == Up.Factor && W[1].Off == 0x1A30u && W[1].Mask == 0xFFu &&
        W[1].Val == 0x55u && W[2].Off == 0x1A14u && W[3].Off == 0x1A20u && W[3].Val == 0x001F001Fu &&
        W[4].Off == 0x1A24u && W[4].Val == 0x003F003Fu && W[5].Off == 0x1A28u && W[5].Val == ((400u << 16) | 200u) &&
        W[6].Off == 0x1A10u && W[6].Mask == (RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_GT2 | RKG_DISP_LAYER_GT4) &&
        W[6].Val == RKG_DISP_LAYER_WIN_EN,
        "port 1 scaled move: 7 writes, scl_factor and scl_ctrl first, dsp_info 64x64, the skip bits cleared with win_en");
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &Gt, RKG_DISP_CURSOR_WR_MOVE, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == 7u && W[1].Val == 0x66u && W[6].Val == (RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_GT2),
        "port 1 scaled-down move with line skipping: gt2 is written with win_en");
  // 上一次写的放置带缩放：1:1 的放置也写 7 笔，缩放的两笔与隔行取位回到不缩放的值
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &Q, RKG_DISP_CURSOR_WR_MOVE_SCL, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == 7u && W[0].Off == 0x1A34u && W[0].Val == 0u && W[1].Val == 0x44u &&
        W[6].Mask == (RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_GT2 | RKG_DISP_LAYER_GT4) && W[6].Val == RKG_DISP_LAYER_WIN_EN,
        "identity move after a scaled one: 7 writes that put the scaler back to 1:1");
  // 绑定的 11 笔：缩放与目标尺寸换成放置的值；第一个口的旧入口与按窗口的入口给同一张表
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART3, 0xE6C18000ull, &Up, RKG_DISP_CURSOR_WR_BIND, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && W[0].Off == 0x1E34u && W[0].Val == Up.Factor && W[1].Val == 0x55u &&
        W[6].Val == 0x001F001Fu && W[7].Val == 0x003F003Fu && W[8].Val == ((400u << 16) | 200u) &&
        W[9].Mask == RKG_DISP_LAYER_WIN_EN && W[9].Val == RKG_DISP_LAYER_WIN_EN,
        "bind table with a scaled placement: scl_factor, scl_ctrl and dsp_info take the placement's values");
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART3, 0xE6C18000ull, &Gt, RKG_DISP_CURSOR_WR_BIND, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && W[9].Mask == (RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_GT2) &&
        W[9].Val == (RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_GT2),
        "bind table with line skipping: gt2 joins the win_en write");
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C10000ull, NULL, RKG_DISP_CURSOR_WR_BIND, W,
                                       RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && W[0].Off == 0x1A34u && W[0].Val == 0u && W[1].Val == 0x44u && W[5].Off == 0x1A14u &&
        W[5].Val == 0xE6C10000u && W[6].Val == 0x003F003Fu && W[7].Val == 0x003F003Fu && W[8].Val == 0u &&
        W[9].Off == 0x1A10u && W[9].Val == 0u,
        "port 1 bind table with the window closed: esmart1, slot 0, 64x64 at (0,0), 1:1, win_en 0");
  {
    RKG_DISP_WIN_WRITE A[RKG_DISP_LAYER_WRITES];
    RKG_DISP_WIN_WRITE B[RKG_DISP_LAYER_WRITES];
    uint32_t           Na;
    uint32_t           Nb;

    memset(A, 0, sizeof(A));
    memset(B, 0, sizeof(B));
    Na = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, 0xE6C18000ull, &Q, RKG_DISP_CURSOR_WR_BIND, A, RKG_DISP_LAYER_WRITES);
    Nb = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART3, 0xE6C18000ull, &Q, RKG_DISP_CURSOR_WR_BIND, B,
                                          RKG_DISP_LAYER_WRITES);
    Check(Na == RKG_DISP_LAYER_WRITES && Nb == Na && memcmp(A, B, sizeof(A)) == 0,
          "the port 0 entry gives the same table as the per-window entry with esmart3");
  }
  Bad = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART2, 0xE6C18000ull, &Q, RKG_DISP_CURSOR_WR_MOVE, W,
                                         RKG_DISP_LAYER_WRITES);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART0, 0xE6C18000ull, &Q, RKG_DISP_CURSOR_WR_MOVE, W,
                                          RKG_DISP_LAYER_WRITES);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &Q, 3u, W, RKG_DISP_LAYER_WRITES);
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &Up, RKG_DISP_CURSOR_WR_MOVE, W, 6u);
  P = Q;
  P.DstW = 0u;
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &P, RKG_DISP_CURSOR_WR_MOVE, W,
                                          RKG_DISP_LAYER_WRITES);
  P = Q;
  P.SclCtrl = 0x144u;
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &P, RKG_DISP_CURSOR_WR_MOVE, W,
                                          RKG_DISP_LAYER_WRITES);
  P = Q;
  P.Gt = 0x1u;
  Bad += RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, 0xE6C18000ull, &P, RKG_DISP_CURSOR_WR_MOVE, W,
                                          RKG_DISP_LAYER_WRITES);
  Check(Bad == 0u, "a window that is not a cursor window, a bad mode, a short table, a zero shown size, bad scaler bits: 0 "
        "writes (%u)", Bad);

  // ---- 第二个口光标图层的计划：与第一个口同一个函数（RkgDispCalcCursorPlan），用例在 D41 ----
  memset(&Plan, 0xEE, sizeof(Plan));
  Check(RkgDispCalcCursorPlan(LD_PORTSEL, LD_LAYERSEL, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART0, &Plan) == RKG_DISP_CURSOR_OK &&
            Plan.Window == RKG_DISP_WIN_ESMART1 && Plan.Layer.Slot == 3u && Plan.DeskSlot == 2u && Plan.Mixer == 2u &&
            Plan.AlphaOff == 0x670u,
        "state A, esmart0 desktop: esmart1 at slot %u above the desktop at slot %u, mixer %u at 0x%03X", Plan.Layer.Slot,
        Plan.DeskSlot, Plan.Mixer, Plan.AlphaOff);
  Check(RkgDispCalcCursorPlan(LD_PORTSEL, LD_LAYERSEL, RKG_DISP_PORT1, RKG_DISP_WIN_ESMART1, &Plan) ==
            RKG_DISP_CURSOR_REJ_PARAM,
        "the desktop window cannot be esmart1");
}

// =====================================================================================================================
// D47 display switches + cursor read ids：HwCursor / FirstPortModeset 缺省打开；ESMART3 与 ESMART2 分开 AXI 读通道号
// =====================================================================================================================
void
TestDisplaySwitchAndCursorReadId (void)
{
  // HwCursor 的缺省值与 dispout.h 一致（主机单测包含不了它）；FirstPortModeset 引用 dispout_regs.h 的常量。
  static const uint32_t kDefault[2] = { 1u, RKG_DISP_DEF_FIRST_PORT_MODESET };
  static const char *const kName[2] = { "HwCursor", "FirstPortModeset" };
  RKG_DISP_WIN_WRITE W[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_WRITE W0[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_WRITE W5[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_WRITE C[3];
  RKG_DISP_CURSOR_PLACE P;
  uint32_t N;
  uint32_t Ret;
  uint32_t i;

  Section("DSP-SCAN-CURS switches + cursor read ids");
  // 未设时取缺省 1；注册表显式写 0 才关，写 1 保持打开。两个驱动读取入口都调用这一纯函数。
  for (i = 0u; i < 2u; i++) {
    Check(RkgDispCalcDisplaySwitch(kDefault[i], 0u, 0u) == 1u && RkgDispCalcDisplaySwitch(kDefault[i], 1u, 0u) == 0u &&
          RkgDispCalcDisplaySwitch(kDefault[i], 1u, 1u) == 1u,
          "%s: not set -> default 1, registry 0 -> 0, registry 1 -> 1", kName[i]);
  }

  // 读通道号只取一张表（driver/dispout_mpo_calc.c 的 RkgDispMpoChan）：光标窗口绑定时按表算 CTRL1 的两个号（图层池同一个
  // 函数 RkgDispCalcMpoEnableIds，用例在 hosttest_mpo），再并进窗口写表的 CTRL1 一笔（RkgDispCalcWinTableIds）。
  // 板上原值：绑定前 ESMART3 的 CTRL1 是 0xD0C0；表给 ESMART3 的 0x0A/0x0B（0xB0A0）经诊断确认有效。
  // 缓冲地址取板上 0xE6C10000；重绑位置取 (963,543)。
  {
    RKG_DISP_WIN_GEOM GeomId;                    // 1:1 的窗口几何

    RkgDispCalcGeomIdentity(64u, 64u, 256u, &GeomId);
    N = RkgDispCalcLayerWindowWrites(RKG_DISP_CURSOR_WINDOW, D41_CURSOR_PA, &GeomId, W0, RKG_DISP_LAYER_WRITES);
  }
  memcpy(W, W0, sizeof(W));
  Ret = RkgDispCalcWinTableIds(W, N, RKG_DISP_WIN_ESMART3, 0xB0A0u);
  {
    uint32_t Same = 1u;
    uint32_t Rmw;
    uint32_t RmwYm;
    uint32_t k;

    for (k = 0u; k < N; k++) {
      Same &= (k == 2u || memcmp(&W[k], &W0[k], sizeof(W[k])) == 0) ? 1u : 0u;
    }
    Rmw = RkgDispCalcVop2Masked(0xD0C0u, W[2].Mask, W[2].Val);
    RmwYm = RkgDispCalcVop2Masked(0x8000D0C0u, W[2].Mask, W[2].Val);
    Check(N == 11u && W0[2].Off == 0x1E04u && W0[2].Mask == 0x80000000u && Ret == 1u &&
          W[2].Mask == 0x8001F1F0u && W[2].Val == 0xB0A0u && Same == 1u && Rmw == 0xB0A0u && RmwYm == 0xB0A0u,
          "esmart3 bind table: ctrl1 mask 0x80000000 -> 0x%08x, val 0x%08x; other 10 writes unchanged; board value "
          "0xd0c0 -> 0x%08x", W[2].Mask, W[2].Val, Rmw);
  }
  memcpy(W, W0, sizeof(W));
  Ret = RkgDispCalcWinTableIds(W, N, RKG_DISP_WIN_ESMART3, 0xFFFFFFFFu);
  Check(Ret == 1u && W[2].Val == 0x0001F1F0u && W[2].Mask == 0x8001F1F0u,
        "only ctrl1 [8:4]/[16:12] come from the id word: ymirror and every other bit stay as the window table writes them");
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART1, D41_CURSOR_PA, NULL, RKG_DISP_CURSOR_WR_BIND, W,
                                       RKG_DISP_LAYER_WRITES);
  Ret = RkgDispCalcWinTableIds(W, N, RKG_DISP_WIN_ESMART1, 0x000010C0u);
  Check(N == 11u && Ret == 1u && W[2].Off == 0x1A04u && W[2].Val == 0x10C0u && W[9].Val == 0u,
        "esmart1 (port 1) bind table: ctrl1 @0x1a04 gets the table's 0x0c/0x01, the window stays closed");
  N = RkgDispCalcCursorPlace(963, 543, 32u, 32u, 1920u, 1080u, &P);
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, D41_CURSOR_PA + RKG_DISP_CURSOR_SLOT_LEN, &P, 1u, W, RKG_DISP_LAYER_WRITES);
  Ret = RkgDispCalcWinTableIds(W, N, RKG_DISP_WIN_ESMART3, 0xB0A0u);
  Check(N == 11u && Ret == 1u && W[2].Off == 0x1E04u && W[2].Mask == 0x8001F1F0u && W[2].Val == 0xB0A0u &&
        W[9].Val == 1u,
        "rebind table at (963,543): ctrl1 gets 0x0a/0x0b and win_en stays 1");
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_CURSOR_WINDOW, D41_CURSOR_PA + RKG_DISP_CURSOR_SLOT_LEN, &P, 0u, W5, RKG_DISP_LAYER_WRITES);
  memcpy(W0, W5, sizeof(W0));
  Ret = RkgDispCalcWinTableIds(W5, N, RKG_DISP_WIN_ESMART3, 0xB0A0u);
  Check(N == 5u && Ret == 0u && memcmp(W0, W5, sizeof(W0)) == 0 &&
        RkgDispCalcWinTableIds(NULL, 11u, RKG_DISP_WIN_ESMART3, 0xB0A0u) == 0u &&
        RkgDispCalcWinTableIds(W5, N, RKG_DISP_WIN_CLUSTER2, 0xB0A0u) == 0u,
        "position update without ctrl1, a NULL table and a cluster window: no merge, table untouched");
  // 撤回的写组按掩码只写回两个号（RkgDispCalcVop2Masked 与访问层的读改写同一个算式）
  Check(RkgDispCalcVop2Masked(0xB0A0u, RKG_DISP_WIN_CTRL1_ID_MASK, 0xD0C0u) == 0xD0C0u &&
        RkgDispCalcVop2Masked(0x8000B0A0u, RKG_DISP_WIN_CTRL1_ID_MASK, 0xD0C0u) == 0x8000D0C0u &&
        RkgDispCalcVop2Masked(0xFFFEBEAFu, RKG_DISP_WIN_CTRL1_ID_MASK, 0xD0C0u) == 0xFFFEDECFu,
        "unbind restores only the two id fields; all other ctrl1 bits keep their current values");

  // 线路格式的转换位并进窗口写表的 CTRL0 一笔（RkgDispCalcWinTableYuv）：整张表定下转换位，窗口重开时不记进入前的值。
  N = RkgDispCalcCursorWindowWritesWin(RKG_DISP_WIN_ESMART3, D41_CURSOR_PA, NULL, RKG_DISP_CURSOR_WR_BIND, W,
                                       RKG_DISP_LAYER_WRITES);
  memcpy(W0, W, sizeof(W0));
  Ret = RkgDispCalcWinTableYuv(W, N, RKG_DISP_WIN_ESMART3, RKG_DISP_WIRE_YUV444, RKG_DISP_CSC_BT709L);
  Check(Ret == 1u && W[10].Off == 0x1E00u && W[10].Mask == 0xEu && W[10].Val == 0x6u && memcmp(W, W0, 10u * sizeof(W[0])) == 0,
        "esmart3 table, ycbcr 4:4:4 bt.709: ctrl0 r2y + csc 1 (0x%08x), the other 10 writes unchanged", W[10].Val);
  memcpy(W, W0, sizeof(W));
  Ret = RkgDispCalcWinTableYuv(W, N, RKG_DISP_WIN_ESMART3, RKG_DISP_WIRE_RGB, RKG_DISP_CSC_BT709L);
  Check(Ret == 1u && W[10].Mask == 0xEu && W[10].Val == RKG_DISP_LAYER_CTRL0_CSC709L,
        "esmart3 table, rgb: r2y 0, csc bt709l as the table writes it");
  C[0].Off = 0x1400u;                          // CLUSTER2 的 WIN_CTRL0：格式一笔、使能一笔（同 Cluster 打开写表的两笔）
  C[0].Mask = 0x0000003Eu;
  C[0].Val = 0x00000000u;
  C[1].Off = 0x1410u;
  C[1].Mask = RKG_DISP_LAYER_ANY;
  C[1].Val = 0xE6C10000u;
  C[2].Off = 0x1400u;
  C[2].Mask = 0x00000001u;
  C[2].Val = 0x00000001u;
  Ret = RkgDispCalcWinTableYuv(C, 3u, RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIRE_YUV422, RKG_DISP_CSC_BT2020);
  Check(Ret == 1u && C[0].Mask == 0x3Eu && C[2].Mask == 0x00000E01u && C[2].Val == 0x00000E01u && C[1].Val == 0xE6C10000u,
        "cluster2 table, ycbcr 4:2:2 bt.2020: the last win_ctrl0 write gets r2y bit9 + csc [11:10] = 3 (mask 0x%08x, "
        "val 0x%08x)", C[2].Mask, C[2].Val);
  Ret = RkgDispCalcWinTableYuv(C, 3u, RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIRE_RGB, RKG_DISP_CSC_BT709L);
  Check(Ret == 1u && C[2].Mask == 0x00000E01u && C[2].Val == 0x00000001u,
        "cluster2 table, rgb: r2y and csc cleared in the same write, win_en kept");
  Check(RkgDispCalcWinTableYuv(C, 2u, RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIRE_YUV444, RKG_DISP_CSC_BT709L) == 0u &&
        RkgDispCalcWinTableYuv(NULL, 3u, RKG_DISP_WIN_CLUSTER2, RKG_DISP_WIRE_YUV444, RKG_DISP_CSC_BT709L) == 0u &&
        RkgDispCalcWinTableYuv(C, 3u, 4u, RKG_DISP_WIRE_YUV444, RKG_DISP_CSC_BT709L) == 0u,
        "no ctrl0 write for that window, a NULL table or window 4 (none on rk3588): not merged");
}
