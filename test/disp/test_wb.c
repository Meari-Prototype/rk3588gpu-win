// test_wb.c：hosttest_disp 的用例之一，覆盖画面回读的纯函数——出图尺寸与行距、x 缩放因子、WB_CTRL0 与
//   WB_XSPD_FACTOR 的写值、LUT_PORT_SEL 的读改写、校准结论、尾段区间、每个拒绝原因码的英文名，装填写表
//   （两个地址、CbCr 停放处与预装填），与厂商逐条对照的提交值与写序（打开靠本口提交、关闭只写 bit14），
//   取帧寄存器序列在假寄存器上的安全次序（没装上不打开、缺省不试备用写法、打开没生效就关闭、超时走关闭、写回关上
//   才改回 vp_id、三个读改写寄存器复原），以及取帧之后的判定（全哨兵帧不判 OK、不记极性）与等帧开始的预算。
// 输入取开发板实测的两种时序（Pixio 3840×2160、Linkr 1920×1080），另有厂商规则的边界值（2560×1440、
//   1280×720、1366×768、4096×2160 与高 2200）。因子按厂商的 vop2_scale_factor 手算核对。
// 各节的说明见 test/hosttest_disp.c 开头。本文件单独编译，与 test/hosttest_disp.c、其余 test/disp/test_*.c 与
//   driver 下的显示纯函数源文件链接成 hosttest_disp.exe（test/run-disp.ps1）与 hosttest_wb.exe。
// 文档：TST-HOST-DISP、DSP-SCAN-WB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_disp.h"

// 取一个计划并核对成功，返回 0 表示调用被拒（调用方自己核对原因码的用例不用这个）。
static int
WbPlanOk (uint32_t Vp, uint32_t W, uint32_t H, uint32_t Pol, uint32_t Calib, RKG_DISP_WB_PLAN *Plan)
{
  return RkgDispCalcWbPlan(Vp, W, H, Pol, Calib, Plan) == RKG_DISP_WB_OK;
}

// 装填写表里某个偏移第一次出现的下标；没有回 RKG_DISP_WB_ARM_WRITES。
static uint32_t
WbArmAt (const RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Off)
{
  uint32_t I;

  for (I = 0u; I < N; I++) {
    if (W[I].Off == Off) {
      return I;
    }
  }
  return RKG_DISP_WB_ARM_WRITES;
}

// 装填写表。[board] DSP-MPO-YUV:wb-nv12 的校准都在取缓冲
//   之后 10～15 ms 报 `W vopmmu: grp0 fault: 1 page fault(s) ... last iova 0x00000000 (write access), inside the
//   driver-managed range`，随后 `disp.wb: port 0 step 9 refused: the writeback FIFO was full ... (vp raw 0x0 -> 0x10)`。
//   驱动从不写 WB_CBR_MST，复位值 0 落在 vop_mmu 的保护区 [0, 4 MiB)；写使能与地址又在同一个帧开始装。
static void
TestWbArm (void)
{
  RKG_DISP_WB_PLAN   P;
  RKG_DISP_WB_TAIL   T;
  RKG_DISP_WIN_WRITE W[RKG_DISP_WB_ARM_WRITES];
  RKG_DISP_WIN_WRITE Q[RKG_DISP_WB_ARM_WRITES];
  uint32_t           N;
  uint32_t           M;
  uint32_t           I;
  uint32_t           Cbr;
  uint32_t           Whole = 1u;
  uint32_t           Same = 1u;

  Section("DSP-SCAN-WB arm writes");

  // ---- CbCr 停放处的几何 ------------------------------------------------------------------------------------------
  Check(RKG_DISP_WB_UV_GUARD_OFF == 8294400u && (RKG_DISP_WB_UV_GUARD_OFF & 0xFFFu) == 0u &&
        RKG_VOPMMU_WB_SIZE - RKG_DISP_WB_UV_GUARD_OFF == 94208u,
        "the CbCr parking range starts at 8,294,400 (the largest 1920x1080x4 frame), page aligned, 94,208 bytes "
        "(23 pages) to the end of the 8 MiB buffer");
  Check(WbPlanOk(RKG_DISP_VP2, 3840u, 2160u, RKG_DISP_WB_POL_VENDOR, 0u, &P) && P.Bytes == RKG_DISP_WB_UV_GUARD_OFF,
        "the largest plan (3840x2160 -> 1920x1080) ends exactly where the parking range starts: no YRGB frame reaches it");

  // ---- 校准请求（开发板出错的那一笔：VP2、1920x1080、半宽） ----------------------------------------------------------
  Check(WbPlanOk(RKG_DISP_VP2, 1920u, 1080u, RKG_DISP_WB_POL_VENDOR, 1u, &P) && P.WbCtrl0 == 0x70680081u,
        "[board wb-nv12] calibration plan on VP2 1920x1080: WB_CTRL0 0x70680081");
  N = RkgDispCalcWbArmWrites(&P, 0x80003000u, 0x00000001u, 1u, RKG_DISP_WB_COMMIT_PORT, W, RKG_DISP_WB_ARM_WRITES);
  Check(N == RKG_DISP_WB_ARM_WRITES && N == 7u, "the arm table has 7 writes");
  for (I = 0u; I < N; I++) {
    if (W[I].Mask != RKG_DISP_LAYER_ANY) {
      Whole = 0u;
    }
  }
  Check(Whole == 1u, "every arm write is a whole-word write");
  Check(WbArmAt(W, N, RKG_DISP_VOP2_WB_CBR_MST) < N,
        "[board wb-nv12] the arm table writes WB_CBR_MST: the reset value 0 is never left in place");
  Cbr = (WbArmAt(W, N, RKG_DISP_VOP2_WB_CBR_MST) < N) ? W[WbArmAt(W, N, RKG_DISP_VOP2_WB_CBR_MST)].Val : 0u;
  Check(Cbr == 0x00FE9000u && Cbr >= RKG_VOPMMU_RESV_SIZE &&
        Cbr >= (uint32_t)RKG_VOPMMU_WB_BASE + RKG_DISP_WB_UV_GUARD_OFF &&
        Cbr + 4096u <= (uint32_t)RKG_VOPMMU_WB_BASE + RKG_VOPMMU_WB_SIZE,
        "[board wb-nv12] WB_CBR_MST is 0x00fe9000: inside the mapped writeback buffer, past every YRGB frame, outside "
        "the vop_mmu guard range [0, 4 MiB) where iova 0 faulted");
  Check(WbArmAt(W, N, RKG_DISP_VOP2_WB_YRGB_MST) < N && W[WbArmAt(W, N, RKG_DISP_VOP2_WB_YRGB_MST)].Val == 0x00800000u,
        "WB_YRGB_MST is the buffer iova 0x00800000");
  Check(WbArmAt(W, N, RKG_DISP_VOP2_WB_YRGB_MST) < WbArmAt(W, N, RKG_DISP_VOP2_WB_CTRL0) &&
        WbArmAt(W, N, RKG_DISP_VOP2_WB_CBR_MST) < WbArmAt(W, N, RKG_DISP_VOP2_WB_CTRL0) &&
        WbArmAt(W, N, RKG_DISP_VOP2_WB_CTRL0) < N && W[N - 1u].Off == RKG_DISP_VOP2_CFG_DONE &&
        W[N - 1u].Val == 0x4004C004u,
        "both addresses come before WB_CTRL0, and the commit value 0x4004c004 (bit14 plus the VP2 commit) is the last "
        "write");
  Check(W[WbArmAt(W, N, RKG_DISP_VOP2_WB_CTRL0)].Val == 0x70680081u &&
        W[WbArmAt(W, N, RKG_DISP_VOP2_WB_XSPD_FACTOR)].Val == 0x200400F0u &&
        W[WbArmAt(W, N, RKG_DISP_VOP2_LUT_PORT_SEL)].Val == 0x80003200u &&
        W[WbArmAt(W, N, RKG_DISP_VOP2_VAR_FREQ_CTRL)].Val == 0x00000009u,
        "enable: WB_CTRL0 0x70680081, factor 0x200400f0, LUT_PORT_SEL 0x80003000 -> 0x80003200, VAR_FREQ_CTRL 0x1 -> 0x9");

  // ---- 预装填：同一组地址，不带使能、不动 VAR_FREQ_CTRL ---------------------------------------------------------
  M = RkgDispCalcWbArmWrites(&P, 0x80003000u, 0x00000001u, 0u, RKG_DISP_WB_COMMIT_PORT, Q, RKG_DISP_WB_ARM_WRITES);
  for (I = 0u; I < M && I < N; I++) {
    if (Q[I].Off != W[I].Off) {
      Same = 0u;
    }
  }
  Check(M == N && Same == 1u, "the prime table writes the same registers in the same order");
  Check(M == N && (Q[WbArmAt(Q, M, RKG_DISP_VOP2_WB_CTRL0)].Val & RKG_DISP_VOP2_WB_CTRL0_EN) == 0u &&
        Q[WbArmAt(Q, M, RKG_DISP_VOP2_WB_CTRL0)].Val == 0x70680080u &&
        Q[WbArmAt(Q, M, RKG_DISP_VOP2_VAR_FREQ_CTRL)].Val == 0x00000001u,
        "prime: WB_CTRL0 0x70680080 (bit0 clear), VAR_FREQ_CTRL keeps 0x1: the addresses load one frame start before "
        "the writeback is enabled");
  Check(M == N && Q[WbArmAt(Q, M, RKG_DISP_VOP2_WB_CBR_MST)].Val == Cbr &&
        Q[WbArmAt(Q, M, RKG_DISP_VOP2_WB_YRGB_MST)].Val == 0x00800000u && Q[M - 1u].Val == W[N - 1u].Val,
        "prime: the same two addresses and the same commit value");

  // ---- 拒绝 ------------------------------------------------------------------------------------------------------
  Check(RkgDispCalcWbArmWrites(NULL, 0u, 0u, 1u, RKG_DISP_WB_COMMIT_PORT, W, RKG_DISP_WB_ARM_WRITES) == 0u &&
        RkgDispCalcWbArmWrites(&P, 0u, 0u, 1u, RKG_DISP_WB_COMMIT_PORT, NULL, RKG_DISP_WB_ARM_WRITES) == 0u &&
        RkgDispCalcWbArmWrites(&P, 0u, 0u, 1u, RKG_DISP_WB_COMMIT_PORT, W, RKG_DISP_WB_ARM_WRITES - 1u) == 0u &&
        RkgDispCalcWbArmWrites(&P, 0u, 0u, 1u, RKG_DISP_WB_COMMIT_MODES, W, RKG_DISP_WB_ARM_WRITES) == 0u,
        "a null plan, a null table, a table one entry short and an unknown commit mode: no writes");
  Check(RkgDispCalcWbPlan(RKG_DISP_VP1, 1920u, 1080u, RKG_DISP_WB_POL_UNKNOWN, 0u, &P) == RKG_DISP_WB_POLARITY &&
        RkgDispCalcWbArmWrites(&P, 0u, 0u, 1u, RKG_DISP_WB_COMMIT_PORT, W, RKG_DISP_WB_ARM_WRITES) == 0u,
        "a rejected (empty) plan gives no writes");

  // ---- 常规取帧的尾段止于停放处 ------------------------------------------------------------------------------------
  Check(RkgDispCalcWbTailCheck(8294400u, RKG_DISP_WB_UV_GUARD_OFF, &T) == 1u && T.Bytes == 0u &&
        RkgDispCalcWbTailCheck(4177920u, RKG_DISP_WB_UV_GUARD_OFF, &T) == 1u && T.Offset == 4177920u &&
        T.Bytes == 4116480u,
        "capture tail: a 1080p frame has none left before the parking range; 1360x768 checks 4,116,480 bytes");
}

// 地址核对与写回 aclk 的门控。[board] 三片的逐步回读一致：
//   `trace port=0 vp=2 ... regs (WB_CTRL0/YRGB_MST/CBR_MST/LUT_PORT_SEL): start 68600000/00000000/00000000/00000000
//   prime 68600000/00000000/00000000/00000200 fs1 68600000/00000000/00000000/00000200 ... fs2 68600001/00000000/...`，
//   wb-nv12 随后 `grp0 last iova 0x00000000 write STATUS 0x0000032b bus_id 0x0c`。只有 WB_CTRL0 的 bit0 随写回提交生效，
//   两个地址一直是 0，读回的 wb_yrgb_id（0xC）就是那一笔写缺页的主设备号。
static void
TestWbLatch (void)
{
  RKG_DISP_WB_PLAN   P;
  RKG_DISP_WIN_WRITE Q[RKG_DISP_WB_ARM_WRITES];
  uint32_t           M;

  Section("DSP-SCAN-WB latch and gating");

  // ---- 读回是生效值：WB_CTRL0 上电值的 yrgb id 与缺页的 bus id 相同，驱动写进影子的 id 不同 -------------------------
  Check(((0x68600000u >> 19) & 0xFu) == 0xCu &&
        ((0x0000032Bu >> RKG_VOPMMU_ST_BUS_ID_SHIFT) & RKG_VOPMMU_ST_BUS_ID_MASK) == 0xCu &&
        ((RKG_DISP_VOP2_WB_CTRL0_AXI_IDS >> 19) & 0xFu) == 0xDu,
        "[board] WB_CTRL0 reads 0x68600000 (wb_yrgb_id 0xC) and the iova-0 write fault STATUS 0x32b carries bus id 0xc; "
        "the driver writes id 0xd: the trace reads the effective registers, not the shadow");

  // ---- 预装填写表：拒绝行与装载记录按偏移取写值，不按下标 -----------------------------------------------------------
  Check(WbPlanOk(RKG_DISP_VP2, 1920u, 1080u, RKG_DISP_WB_POL_VENDOR, 1u, &P), "calibration plan on VP2 1920x1080");
  M = RkgDispCalcWbArmWrites(&P, 0u, 0u, 0u, RKG_DISP_WB_COMMIT_PORT, Q, RKG_DISP_WB_ARM_WRITES);
  Check(M == RKG_DISP_WB_ARM_WRITES && Q[WbArmAt(Q, M, RKG_DISP_VOP2_WB_CTRL0)].Val == 0x70680080u &&
        Q[WbArmAt(Q, M, RKG_DISP_VOP2_WB_XSPD_FACTOR)].Val == 0x200400F0u,
        "prime table: WB_CTRL0 0x70680080, WB_XSPD_FACTOR 0x200400f0");

  // ---- 核对：两个地址、因子与 WB_CTRL0 的 [9:1] ------------------------------------------------------------------
  // [board] 三片的拒绝行：`WB_YRGB_MST reads 0x00000000 (wrote 0x00800000), WB_CBR_MST 0x00000000
  //   (wrote 0x00fe9000), WB_CTRL0 0x68600000 (wrote 0x70680080)`。
  Check(RkgDispCalcWbLatched(Q, M, 0x00000000u, 0x00000000u, 0x68600000u, 0x00000000u) == RKG_DISP_WB_NOT_LATCHED,
        "[board 1243] fs1 reads YRGB_MST 0, CBR_MST 0, WB_CTRL0 0x68600000: not latched, the writeback is not enabled");
  Check(RkgDispCalcWbLatched(Q, M, 0x00800000u, 0x00000000u, 0x68600080u, 0x200400F0u) == RKG_DISP_WB_NOT_LATCHED &&
        RkgDispCalcWbLatched(Q, M, 0x00000000u, 0x00FE9000u, 0x68600080u, 0x200400F0u) == RKG_DISP_WB_NOT_LATCHED,
        "only one of the two addresses latched: still refused");
  Check(RkgDispCalcWbLatched(Q, M, 0x00800000u, 0x00FE9000u, 0x70680080u, 0x200400F0u) == RKG_DISP_WB_OK,
        "YRGB_MST 0x00800000, CBR_MST 0x00fe9000, WB_CTRL0 0x70680080 and the factor read back: the writeback may be "
        "enabled");
  Check(RkgDispCalcWbLatched(Q, M, 0x00800000u, 0x00FE9000u, 0x68600080u, 0x200400F0u) == RKG_DISP_WB_OK,
        "the AXI ids still read the power-up 0xc/0xd: not part of the check, the geometry bits [9:1] match");
  Check(RkgDispCalcWbLatched(Q, M, 0x00800000u, 0x00FE9000u, 0x68600000u, 0x200400F0u) == RKG_DISP_WB_NOT_LATCHED &&
        RkgDispCalcWbLatched(Q, M, 0x00800000u, 0x00FE9000u, 0x70680080u, 0x00000000u) == RKG_DISP_WB_NOT_LATCHED,
        "addresses latched but WB_CTRL0 bit7 (x scale) or the factor did not: refused, a 4K source would overrun the "
        "8 MiB buffer");
  Check(RkgDispCalcWbLatched(NULL, M, 0x00800000u, 0x00FE9000u, 0x70680080u, 0x200400F0u) == RKG_DISP_WB_NOT_LATCHED &&
        RkgDispCalcWbLatched(Q, M - 1u, 0x00800000u, 0x00FE9000u, 0x70680080u, 0x200400F0u) == RKG_DISP_WB_NOT_LATCHED,
        "a null or short prime table: refused");
  Check(strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_NOT_LATCHED),
               "the writeback address registers did not take the written values") == 0,
        "the new reason code has its fixed English name");

  // ---- AUTO_GATING_CTRL_IMD：取帧期间清 bit31 与 bit11，结束后只换回这两位 ------------------------------------------
  Check(RKG_DISP_VOP2_AUTO_GATING_CTRL == 0x008u && RKG_DISP_WB_GATING_MASK == 0x80000800u,
        "AUTO_GATING_CTRL_IMD is 0x008; the capture clears bit31 auto_gating_en and bit11 wb_aclk_gating_en");
  Check(RkgDispCalcWbAutoGating(0x9FFF7DFFu, 0x9FFF7DFFu, 1u) == 0x1FFF75FFu &&
        RkgDispCalcWbAutoGating(0x1FFF75FFu, 0x9FFF7DFFu, 0u) == 0x9FFF7DFFu,
        "reset value 0x9fff7dff: held 0x1fff75ff, restored 0x9fff7dff");
  Check(RkgDispCalcWbAutoGating(0x1FFF75FEu, 0x9FFF7DFFu, 0u) == 0x9FFF7DFEu,
        "a pixel-clock bit changed during the capture is kept; only bit31 and bit11 take the old value");
  Check(RkgDispCalcWbAutoGating(0x1FFF7DFFu, 0x1FFF7DFFu, 1u) == 0x1FFF75FFu &&
        RkgDispCalcWbAutoGating(0x1FFF75FFu, 0x1FFF7DFFu, 0u) == 0x1FFF7DFFu,
        "vendor-like 0x1fff7dff (bit31 already 0): only bit11 is cleared and set back");
  // [board]：`AUTO_GATING_CTRL 0xffffffff -> 0x7ffff7ff -> 0xffffffff (before/held/restored)`。
  Check(RkgDispCalcWbAutoGating(0xFFFFFFFFu, 0xFFFFFFFFu, 1u) == 0x7FFFF7FFu &&
        RkgDispCalcWbAutoGating(0x7FFFF7FFu, 0xFFFFFFFFu, 0u) == 0xFFFFFFFFu,
        "[board 1243] 0xffffffff: held 0x7ffff7ff, restored 0xffffffff (the gating was off and the addresses still "
        "did not latch)");
}

// 写回的提交值与写序，逐条对照厂商 rockchip_drm_vop2.c 的写回提交函数：
//   打开：vop2_crtc_atomic_flush 里 vop2_wb_commit（字段顺序：vp_id、format、yrgb_mst、uv_mst、fifo_throd、
//   scale_x_factor、scale_x_en、scale_y_en、r2y_en、enable、FIFO 满中断、wb_dma_finish_and_en）之后紧接 vop2_cfg_done
//   ，RK3588 常规分支写 GLB_CFG_DONE_EN | BIT(vp) | BIT(vp) << 16，保留面分支写 GLB | bit14 |
//   bit30 | BIT(sys) | BIT(sys) << 16；bit14 单独一笔（vop2_wb_cfg_done）只在开机与
//   关闭（vop2_wb_disable：enable = 0、wb_dma_finish_and_en = 0、wb_cfg_done）。
//   [board]：本驱动此前预装填与打开只写 0x4000C000，地址、因子与 WB_CTRL0 除 bit0 外从未生效。
static void
TestWbCommit (void)
{
  static const uint32_t Order[RKG_DISP_WB_ARM_WRITES] = {
    RKG_DISP_VOP2_LUT_PORT_SEL, RKG_DISP_VOP2_WB_YRGB_MST, RKG_DISP_VOP2_WB_CBR_MST, RKG_DISP_VOP2_WB_XSPD_FACTOR,
    RKG_DISP_VOP2_WB_CTRL0, RKG_DISP_VOP2_VAR_FREQ_CTRL, RKG_DISP_VOP2_CFG_DONE,
  };
  RKG_DISP_WB_PLAN   P;
  RKG_DISP_WIN_WRITE A[RKG_DISP_WB_ARM_WRITES];
  RKG_DISP_WIN_WRITE B[RKG_DISP_WB_ARM_WRITES];
  RKG_DISP_WIN_WRITE O[RKG_DISP_WB_OFF_WRITES];
  uint32_t           Na;
  uint32_t           Nb;
  uint32_t           No;
  uint32_t           I;
  uint32_t           Ordered = 1u;
  uint32_t           Port;
  uint32_t           Table = 1u;

  Section("DSP-SCAN-WB commit and order (vendor)");

  // ---- 提交值 ----------------------------------------------------------------------------------------------------
  Check(RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_PORT) == 0x4004C004u &&
        RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_PORT_SYS) == 0x4044C044u,
        "VP2: bit14 plus the VP2 commit 0x4004c004; with the VP2 sys commit (bit6) 0x4044c044");
  Check(RkgDispCalcWbCommit(RKG_DISP_VP0, RKG_DISP_WB_COMMIT_PORT) == 0x4001C001u &&
        RkgDispCalcWbCommit(RKG_DISP_VP1, RKG_DISP_WB_COMMIT_PORT) == 0x4002C002u &&
        RkgDispCalcWbCommit(RKG_DISP_VP3, RKG_DISP_WB_COMMIT_PORT) == 0x4008C008u &&
        RkgDispCalcWbCommit(RKG_DISP_VP0, RKG_DISP_WB_COMMIT_PORT_SYS) == 0x4011C011u &&
        RkgDispCalcWbCommit(RKG_DISP_VP1, RKG_DISP_WB_COMMIT_PORT_SYS) == 0x4022C022u &&
        RkgDispCalcWbCommit(RKG_DISP_VP3, RKG_DISP_WB_COMMIT_PORT_SYS) == 0x4088C088u,
        "VP0/VP1/VP3: commit bit n with mask bit n+16, sys bit n+4 with mask bit n+20");
  Check(RkgDispCalcWbCommit(RKG_DISP_VP3 + 1u, RKG_DISP_WB_COMMIT_PORT) == 0u &&
        RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_MODES) == 0u,
        "video port 4 and an unknown mode: 0 (nothing is written)");
  // 厂商的三种写法都是本驱动提交值的子集。
  Check((RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_PORT) & 0x00048004u) == 0x00048004u &&
        (RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_PORT) & 0x4000C000u) == 0x4000C000u,
        "PORT holds the vendor VP2 commit 0x00048004 (rk3588_vop2_cfg_done) and the vendor wb commit 0x4000c000 "
        "(vop2_wb_cfg_done)");
  // 厂商的保留面分支先写 SYS_WIN_REG_CFG_DONE，再写 GLB | bit14 | sys 位、不带端口位（VP2 是 0x4040C040）；PORT_SYS 带着
  //   端口位，不是厂商写法，只供诊断开关打开时试。
  Check((RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_PORT_SYS) & RKG_DISP_VOP2_CFG_DONE_PORT(RKG_DISP_VP2)) ==
            RKG_DISP_VOP2_CFG_DONE_PORT(RKG_DISP_VP2) &&
        (0x4040C040u & RKG_DISP_VOP2_CFG_DONE_PORT(RKG_DISP_VP2)) == 0u,
        "PORT_SYS is not a vendor value: it carries the VP2 port bit, the vendor reserved-plane write 0x4040c040 "
        "(after SYS_WIN_REG_CFG_DONE) does not");
  Check((RKG_DISP_VOP2_CFG_DONE_WB & RKG_DISP_VOP2_CFG_DONE_PORT(RKG_DISP_VP2)) == 0u &&
        (RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_PORT) & RKG_DISP_VOP2_CFG_DONE_PORT(RKG_DISP_VP2)) ==
            RKG_DISP_VOP2_CFG_DONE_PORT(RKG_DISP_VP2),
        "[board 1129/1243] the old prime/arm commit 0x4000c000 carried no VP2 commit bit; the new one carries bit2 and "
        "its mask bit18");
  // 本口提交位与翻页用的提交值同源：两个口的端口表 CfgDone 加 bit14 就是 PORT 的提交值。
  for (Port = 0u; Port < RKG_DISP_PORT_COUNT; Port++) {
    if (RkgDispCalcWbCommit(RkgDispPortHw[Port].Vp, RKG_DISP_WB_COMMIT_PORT) !=
        (RkgDispPortHw[Port].CfgDone | RKG_DISP_VOP2_CFG_DONE_WB)) {
      Table = 0u;
    }
  }
  Check(Table == 1u && RkgDispCalcWbCommit(RKG_DISP_VP0, RKG_DISP_WB_COMMIT_PORT) ==
                           (RKG_DISP_CFG_DONE_VP0 | RKG_DISP_VOP2_CFG_DONE_WB),
        "for both ports (and the DP target on VP0) the PORT commit is the flip commit value plus 0x4000c000");

  // ---- 预装填与打开的写序：照厂商 vop2_wb_commit，提交值最后 ------------------------------------------------------
  Check(WbPlanOk(RKG_DISP_VP2, 3840u, 2160u, RKG_DISP_WB_POL_VENDOR, 0u, &P), "[board Pixio] 3840x2160 capture plan");
  Na = RkgDispCalcWbArmWrites(&P, 0x80003000u, 0x00000000u, 0u, RKG_DISP_WB_COMMIT_PORT, A, RKG_DISP_WB_ARM_WRITES);
  Nb = RkgDispCalcWbArmWrites(&P, 0x80003000u, 0x00000000u, 1u, RKG_DISP_WB_COMMIT_PORT_SYS, B, RKG_DISP_WB_ARM_WRITES);
  for (I = 0u; I < RKG_DISP_WB_ARM_WRITES; I++) {
    if (Na != RKG_DISP_WB_ARM_WRITES || Nb != RKG_DISP_WB_ARM_WRITES || A[I].Off != Order[I] || B[I].Off != Order[I]) {
      Ordered = 0u;
    }
  }
  Check(Ordered == 1u,
        "prime and arm write LUT_PORT_SEL (vp_id, immediate), WB_YRGB_MST, WB_CBR_MST, WB_XSPD_FACTOR, WB_CTRL0, "
        "VAR_FREQ_CTRL, then CFG_DONE: the vendor vop2_wb_commit order followed by the port commit");
  Check(Na == RKG_DISP_WB_ARM_WRITES && A[0].Val == 0x80003200u && A[1].Val == 0x00800000u &&
        A[2].Val == 0x00FE9000u && A[3].Val == 0x200201E0u && A[4].Val == 0x70680180u && A[5].Val == 0x00000000u &&
        A[6].Val == 0x4004C004u,
        "[board Pixio] prime values: 0x80003200, 0x00800000, 0x00fe9000, 0x200201e0, 0x70680180 (no bit0), "
        "VAR_FREQ_CTRL unchanged, 0x4004c004");
  Check(Nb == RKG_DISP_WB_ARM_WRITES && B[4].Val == 0x70680181u && B[5].Val == 0x00000008u && B[6].Val == 0x4044C044u,
        "arm with the sys fallback: WB_CTRL0 0x70680181 (bit0), wb_dma_finish_and_en set, 0x4044c044");

  // ---- 关闭：照厂商 vop2_wb_disable，只写 bit14 ------------------------------------------------------------------
  No = RkgDispCalcWbOffWrites(&P, 0x0000000Fu, 0x00000001u, O, RKG_DISP_WB_OFF_WRITES);
  Check(No == RKG_DISP_WB_OFF_WRITES && O[0].Off == RKG_DISP_VOP2_WB_CTRL0 && O[0].Val == 0x70680180u &&
        O[1].Off == RKG_DISP_VOP2_VAR_FREQ_CTRL && O[1].Val == 0x00000007u && O[2].Off == RKG_DISP_VOP2_CFG_DONE &&
        O[2].Val == RKG_DISP_VOP2_CFG_DONE_WB && O[0].Mask == RKG_DISP_LAYER_ANY && O[2].Mask == RKG_DISP_LAYER_ANY,
        "off: WB_CTRL0 0x70680180 (bit0 clear), VAR_FREQ_CTRL 0xf -> 0x7 (bit3 back to the old 0, other bits kept), "
        "then only 0x4000c000 (bit14 latched bit0 on the board)");
  No = RkgDispCalcWbOffWrites(&P, 0x00000001u, 0x00000009u, O, RKG_DISP_WB_OFF_WRITES);
  Check(No == RKG_DISP_WB_OFF_WRITES && O[1].Val == 0x00000009u,
        "off: an old wb_dma_finish_and_en of 1 is put back");
  Check(RkgDispCalcWbOffWrites(NULL, 0u, 0u, O, RKG_DISP_WB_OFF_WRITES) == 0u &&
        RkgDispCalcWbOffWrites(&P, 0u, 0u, NULL, RKG_DISP_WB_OFF_WRITES) == 0u &&
        RkgDispCalcWbOffWrites(&P, 0u, 0u, O, RKG_DISP_WB_OFF_WRITES - 1u) == 0u,
        "off: a null plan, a null table and a short table give no writes");
  Check(RKG_DISP_WB_LATCH_FS == 2u && RKG_DISP_WB_COMMIT_MODES == 2u,
        "each write table waits up to 2 frame starts; 2 commit modes exist, PORT_SYS only behind the diagnostic switch");
}

// ---- 取帧序列的假寄存器 -------------------------------------------------------------------------------------------
// 四个写回寄存器分影子与生效值；CFG_DONE 的写记下带写掩码的提交位，帧开始时按装载行为取走：
//   WB_FAKE_LATCH_NONE = [board 1243] 什么提交值都只装 WB_CTRL0 的 bit0（bit14），地址、因子与 [9:1] 不装；
//   WB_FAKE_LATCH_PORT = 本口提交位装上全部写回寄存器（厂商做法成立时）；
//   WB_FAKE_LATCH_SYS  = 只有本口 sys 提交位才装上全部。
//   bit0 另有三种异常：打开从不生效、打开晚几个帧开始、关闭从不生效。等帧开始按主预算与失败收尾预算各自计数，
//   用完回超时。每一笔写都记下，用例按次序核对。
#define WB_FAKE_WORDS       0x100u            // 0x000～0x3FC：提交、门控、写回、选口、中断与 SYS_CTRL_STATUS 都在这一段
#define WB_FAKE_LOG         64u
#define WB_FAKE_LATCH_NONE  0u
#define WB_FAKE_LATCH_PORT  1u
#define WB_FAKE_LATCH_SYS   2u
#define WB_FAKE_SEL_OLD     0x80003000u
#define WB_FAKE_FREQ_OLD    0x00000001u
#define WB_FAKE_GATE_OLD    0xFFFFFFFFu
#define WB_FAKE_CTRL0_PWRON 0x68600000u       // [board] 开发板上电读回

typedef struct _WB_FAKE {
  uint32_t Eff[WB_FAKE_WORDS];
  uint32_t Shadow[4];          // WB_CTRL0 / XSPD_FACTOR / YRGB_MST / CBR_MST 的影子
  uint32_t Pending;            // 还没被帧开始取走的提交位（bit0～15）
  uint32_t Vp;
  uint32_t Latch;
  uint32_t EnableNever;
  uint32_t EnableLate;
  uint32_t OffNever;
  int      MainLeft;           // 主预算还能等到几个帧开始；小于 0 = 不限
  int      FailLeft;           // 失败收尾的预算还能等到几个帧开始；小于 0 = 不限
  uint32_t Fs;
  uint32_t FramesOn;           // 帧开始时 bit0 生效的次数（写回在写的帧数）
  uint32_t SelMovedWhileOn;    // 写回开着时 LUT_PORT_SEL 的 [9:8] 被改走
  uint32_t SyncTables;         // 经 WriteSync 写的表数
  uint32_t N;
  uint32_t LogOff[WB_FAKE_LOG];
  uint32_t LogVal[WB_FAKE_LOG];
} WB_FAKE;

static void
WbFakeInit (WB_FAKE *F, uint32_t Vp, uint32_t Latch)
{
  memset(F, 0, sizeof(*F));
  F->Vp = Vp;
  F->Latch = Latch;
  F->MainLeft = -1;
  F->FailLeft = -1;
  F->Eff[RKG_DISP_VOP2_WB_CTRL0 / 4u] = WB_FAKE_CTRL0_PWRON;
  F->Shadow[0] = WB_FAKE_CTRL0_PWRON;
  F->Eff[RKG_DISP_VOP2_LUT_PORT_SEL / 4u] = WB_FAKE_SEL_OLD;
  F->Eff[RKG_DISP_VOP2_VAR_FREQ_CTRL / 4u] = WB_FAKE_FREQ_OLD;
  F->Eff[RKG_DISP_VOP2_AUTO_GATING_CTRL / 4u] = WB_FAKE_GATE_OLD;
}

static uint32_t
WbFakeRead (void *Ctx, uint32_t Off)
{
  WB_FAKE *F = (WB_FAKE *)Ctx;

  if (Off == RKG_DISP_VOP2_CFG_DONE) {
    return F->Pending;
  }
  return (Off / 4u < WB_FAKE_WORDS) ? F->Eff[Off / 4u] : 0u;
}

static void
WbFakeWrite (void *Ctx, uint32_t Off, uint32_t Val)
{
  WB_FAKE *F = (WB_FAKE *)Ctx;

  if (F->N < WB_FAKE_LOG) {
    F->LogOff[F->N] = Off;
    F->LogVal[F->N] = Val;
    F->N++;
  }
  if (Off >= RKG_DISP_VOP2_WB_CTRL0 && Off <= RKG_DISP_VOP2_WB_CBR_MST) {
    F->Shadow[(Off - RKG_DISP_VOP2_WB_CTRL0) / 4u] = Val;
  } else if (Off == RKG_DISP_VOP2_CFG_DONE) {
    F->Pending |= Val & (Val >> 16) & 0xFFFFu;
  } else if (Off == RKG_DISP_VOP2_INTR_CLR0) {
    F->Eff[RKG_DISP_VOP2_INTR_RAW_STATUS0 / 4u] &= ~(Val & (Val >> 16) & 0xFFFFu);
  } else if (Off / 4u < WB_FAKE_WORDS) {
    if (Off == RKG_DISP_VOP2_LUT_PORT_SEL && (F->Eff[RKG_DISP_VOP2_WB_CTRL0 / 4u] & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u &&
        ((F->Eff[Off / 4u] ^ Val) & RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK) != 0u) {
      F->SelMovedWhileOn = 1u;               // vp_id 立即生效：写回会转去别的口
    }
    F->Eff[Off / 4u] = Val;
  }
}

static uint32_t
WbFakeWriteSync (void *Ctx, const RKG_DISP_WIN_WRITE *W, uint32_t N)
{
  WB_FAKE *F = (WB_FAKE *)Ctx;
  uint32_t I;

  F->SyncTables++;
  for (I = 0u; I < N; I++) {
    WbFakeWrite(Ctx, W[I].Off, W[I].Val);
  }
  return F->Pending;
}

// 一个帧开始：按装载行为取走提交位。
static void
WbFakeFrameStart (WB_FAKE *F)
{
  uint32_t *Ctrl0 = &F->Eff[RKG_DISP_VOP2_WB_CTRL0 / 4u];
  uint32_t  All = ((F->Latch == WB_FAKE_LATCH_PORT && (F->Pending & (1u << F->Vp)) != 0u) ||
                   (F->Latch == WB_FAKE_LATCH_SYS && (F->Pending & (1u << (4u + F->Vp))) != 0u)) ? 1u : 0u;
  uint32_t  Keep = 0u;

  if (All != 0u) {
    F->Eff[RKG_DISP_VOP2_WB_XSPD_FACTOR / 4u] = F->Shadow[1];
    F->Eff[RKG_DISP_VOP2_WB_YRGB_MST / 4u] = F->Shadow[2];
    F->Eff[RKG_DISP_VOP2_WB_CBR_MST / 4u] = F->Shadow[3];
    *Ctrl0 = (F->Shadow[0] & ~RKG_DISP_VOP2_WB_CTRL0_EN) | (*Ctrl0 & RKG_DISP_VOP2_WB_CTRL0_EN);
  }
  if (All != 0u || (F->Pending & 0x4000u) != 0u) {
    if ((F->Shadow[0] & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u && (*Ctrl0 & RKG_DISP_VOP2_WB_CTRL0_EN) == 0u) {
      if (F->EnableLate != 0u) {
        F->EnableLate--;
        Keep = 1u;                           // 这一笔留到下一个帧开始
      } else if (F->EnableNever == 0u) {
        *Ctrl0 |= RKG_DISP_VOP2_WB_CTRL0_EN;
      }
    } else if ((F->Shadow[0] & RKG_DISP_VOP2_WB_CTRL0_EN) == 0u && (*Ctrl0 & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u &&
               F->OffNever == 0u) {
      *Ctrl0 &= ~RKG_DISP_VOP2_WB_CTRL0_EN;
    }
  }
  if (Keep == 0u) {
    F->Pending = 0u;
  }
  F->Fs++;
  F->Eff[RKG_DISP_VOP2_SYS_CTRL_STATUS(F->Vp) / 4u] = (F->Fs & RKG_DISP_VOP2_VCNT_MASK) << RKG_DISP_VOP2_VCNT_SHIFT;
  if ((*Ctrl0 & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u) {
    F->FramesOn++;
  }
}

static uint32_t
WbFakeWaitFs (void *Ctx, uint32_t Failsafe)
{
  WB_FAKE *F = (WB_FAKE *)Ctx;
  int     *Left = (Failsafe != 0u) ? &F->FailLeft : &F->MainLeft;

  if (*Left == 0) {
    return 0u;
  }
  if (*Left > 0) {
    (*Left)--;
  }
  WbFakeFrameStart(F);
  return 1u;
}

static const RKG_DISP_WB_HOOKS kWbFakeHooks = { WbFakeRead, WbFakeWrite, WbFakeWriteSync, WbFakeWaitFs, NULL };

// 写过 bit0 = 1 的 WB_CTRL0（打开表）没有。
static uint32_t
WbFakeWroteEnable (const WB_FAKE *F)
{
  uint32_t I;

  for (I = 0u; I < F->N; I++) {
    if (F->LogOff[I] == RKG_DISP_VOP2_WB_CTRL0 && (F->LogVal[I] & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u) {
      return 1u;
    }
  }
  return 0u;
}

// 写过带本口 sys 提交位的 CFG_DONE 没有。
static uint32_t
WbFakeWroteSys (const WB_FAKE *F)
{
  uint32_t I;

  for (I = 0u; I < F->N; I++) {
    if (F->LogOff[I] == RKG_DISP_VOP2_CFG_DONE && (F->LogVal[I] & (1u << (4u + F->Vp))) != 0u) {
      return 1u;
    }
  }
  return 0u;
}

// 某一笔（偏移与写值都相同）最后一次出现的下标；没有回 WB_FAKE_LOG。
static uint32_t
WbFakeLast (const WB_FAKE *F, uint32_t Off, uint32_t Val)
{
  uint32_t I;
  uint32_t At = WB_FAKE_LOG;

  for (I = 0u; I < F->N; I++) {
    if (F->LogOff[I] == Off && F->LogVal[I] == Val) {
      At = I;
    }
  }
  return At;
}

// 某个偏移最后一次写的值；没写过回 0xDEADBEEF。
static uint32_t
WbFakeLastVal (const WB_FAKE *F, uint32_t Off)
{
  uint32_t I;
  uint32_t Val = 0xDEADBEEFu;

  for (I = 0u; I < F->N; I++) {
    if (F->LogOff[I] == Off) {
      Val = F->LogVal[I];
    }
  }
  return Val;
}

// 三个读改写寄存器都回到取帧之前：门控两位、LUT_PORT_SEL 整字、VAR_FREQ_CTRL 的 bit3。
static uint32_t
WbFakeRestored (const WB_FAKE *F)
{
  return (F->Eff[RKG_DISP_VOP2_AUTO_GATING_CTRL / 4u] == WB_FAKE_GATE_OLD &&
          F->Eff[RKG_DISP_VOP2_LUT_PORT_SEL / 4u] == WB_FAKE_SEL_OLD &&
          (F->Eff[RKG_DISP_VOP2_VAR_FREQ_CTRL / 4u] & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) ==
              (WB_FAKE_FREQ_OLD & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH)) ? 1u : 0u;
}

// 取帧序列（RkgDispCalcWbRun）在假寄存器上跑。计划取开发板出错的那一笔：VP2 1920x1080 校准（WB_CTRL0 0x70680081）。
static void
TestWbRun (void)
{
  RKG_DISP_WB_PLAN P;
  RKG_DISP_WB_RUN  R;
  WB_FAKE          F;
  uint32_t         Why;
  uint32_t         Commit;
  uint32_t         Enable;

  Section("DSP-SCAN-WB run sequence");
  Check(WbPlanOk(RKG_DISP_VP2, 1920u, 1080u, RKG_DISP_WB_POL_VENDOR, 1u, &P) && P.WbCtrl0 == 0x70680081u,
        "plan: VP2 1920x1080 calibration, WB_CTRL0 0x70680081");
  Commit = RkgDispCalcWbCommit(RKG_DISP_VP2, RKG_DISP_WB_COMMIT_PORT);

  // ---- 1. 没装上就不写打开表 ------------------------------------------------------------------------------------
  // [board 1243] 只有 bit0 随 bit14 装载：地址一直是 0。
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_NONE);
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_NOT_LATCHED && R.Why == Why && R.Step == RKGPU_DISP_WB_STEP_WRITE && R.Tries == 1u &&
        R.Try[0].Seen == RKG_DISP_WB_LATCH_FS && R.Try[0].Latched == 0u && R.Try[0].Fs[1].Yrgb == 0u,
        "[board 1243] the addresses never latch: NOT_LATCHED at step WRITE after 2 frame starts, YRGB_MST still 0");
  Check(WbFakeWroteEnable(&F) == 0u && R.ArmWritten == 0u && F.FramesOn == 0u &&
        (WbFakeLastVal(&F, RKG_DISP_VOP2_VAR_FREQ_CTRL) & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) == 0u,
        "not latched: no WB_CTRL0 write with bit0, no wb_dma_finish_and_en, the writeback never writes a frame");
  Check(R.OffWritten == 0u && R.Closed == 1u && R.SelRestored == 1u && WbFakeRestored(&F) == 1u &&
        F.Eff[RKG_DISP_VOP2_AUTO_GATING_CTRL / 4u] == WB_FAKE_GATE_OLD && R.GateHeld == 0x7FFFF7FFu,
        "not latched: gating held at 0x7ffff7ff during the run, then AUTO_GATING_CTRL 0xffffffff, LUT_PORT_SEL "
        "0x80003000 and VAR_FREQ_CTRL bit3 are back");

  // ---- 2. 缺省不试备用写法 --------------------------------------------------------------------------------------
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_SYS);
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_NOT_LATCHED && R.Tries == 1u && WbFakeWroteSys(&F) == 0u && WbFakeWroteEnable(&F) == 0u,
        "default flags, hardware that only latches on the sys bit: one try, no CFG_DONE write carries the VP2 sys bit "
        "(bit6) on the scanning port, refused NOT_LATCHED");
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_SYS);
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, RKG_DISP_WB_RUN_TRY_SYS, &R);
  Check(Why == RKG_DISP_WB_OK && R.Tries == 2u && R.Mode == RKG_DISP_WB_COMMIT_PORT_SYS && R.Try[1].Latched == 1u &&
        R.On.Commit == 0x4044C044u && WbFakeWroteSys(&F) == 1u && F.FramesOn == 1u,
        "with DiagWbCommitSys (RKG_DISP_WB_RUN_TRY_SYS) the second try 0x4044c044 latches and the enable uses it");

  // ---- 正常一次：每张表都在第一个帧开始生效 ----------------------------------------------------------------------
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Enable = WbFakeLast(&F, RKG_DISP_VOP2_WB_CTRL0, P.WbCtrl0);
  Check(Why == RKG_DISP_WB_OK && R.Step == RKGPU_DISP_WB_STEP_RESTORE && R.Tries == 1u && R.Try[0].Seen == 1u &&
        R.On.Seen == 1u && R.On.Latched == 1u && R.OffSeen == 1u && R.Waited == 3u && F.SyncTables == 2u,
        "port commit latches: prime, enable and off each take effect at the first frame start (3 in all); prime and "
        "enable go through the synchronized writer");
  Check(Enable < WB_FAKE_LOG && WbFakeLast(&F, RKG_DISP_VOP2_CFG_DONE, Commit) < Enable + 3u &&
        WbFakeLast(&F, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_VOP2_CFG_DONE_WB) > Enable && F.FramesOn == 1u &&
        R.Closed == 1u && WbFakeRestored(&F) == 1u,
        "the off commit 0x4000c000 comes after the enable, exactly one frame is written, then all three registers are "
        "restored");

  // ---- 3. 打开后使能没生效就关闭并拒绝 --------------------------------------------------------------------------
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  F.EnableNever = 1u;
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_NOT_LATCHED && R.Step == RKGPU_DISP_WB_STEP_WAIT_ON && R.ArmWritten == 1u &&
        R.On.Seen == RKG_DISP_WB_LATCH_FS && R.On.Latched == 0u,
        "WB_CTRL0 bit0 never reads 1 after the enable commit: NOT_LATCHED at step WAIT_ON after 2 frame starts");
  Check(R.OffWritten == 1u && WbFakeLastVal(&F, RKG_DISP_VOP2_WB_CTRL0) == (P.WbCtrl0 & ~RKG_DISP_VOP2_WB_CTRL0_EN) &&
        WbFakeLast(&F, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_VOP2_CFG_DONE_WB) >
            WbFakeLast(&F, RKG_DISP_VOP2_WB_CTRL0, P.WbCtrl0) &&
        R.Closed == 1u && F.FramesOn == 0u && WbFakeRestored(&F) == 1u,
        "enable not taken: the off table (bit0 0, then 0x4000c000) is written, the writeback reads off and the "
        "registers are restored");
  // 打开晚一帧：旧序列只等一个帧开始就写关闭表，影子里的 bit0 先被盖成 0，写回一帧都没写。
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  F.EnableLate = 1u;
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_OK && R.On.Seen == 2u && R.On.Latched == 1u && F.FramesOn >= 1u && R.Closed == 1u &&
        R.Waited == 4u,
        "enable one frame late: seen at fs#2, the off table only after that, at least one frame is written");

  // ---- 4. 超时走关闭；写回关上之后才改回 vp_id --------------------------------------------------------------------
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  F.MainLeft = 1;                            // 预装填等到一个帧开始，打开之后超时
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_FS_TIMEOUT && R.Step == RKGPU_DISP_WB_STEP_WAIT_ON && R.ArmWritten == 1u &&
        R.OffWritten == 1u && WbFakeLastVal(&F, RKG_DISP_VOP2_WB_CTRL0) == (P.WbCtrl0 & ~RKG_DISP_VOP2_WB_CTRL0_EN) &&
        WbFakeLast(&F, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_VOP2_CFG_DONE_WB) >
            WbFakeLast(&F, RKG_DISP_VOP2_WB_CTRL0, P.WbCtrl0),
        "timeout after the enable: the off table is still written (bit0 0 in the shadow, then 0x4000c000)");
  Check(R.Closed == 1u && R.SelRestored == 1u && F.FramesOn == 0u && WbFakeRestored(&F) == 1u,
        "timeout after the enable: bit0 never took effect, the writeback reads off, all three registers restored");
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_NONE);
  F.MainLeft = 1;                            // 预装填的第二个帧开始超时
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_FS_TIMEOUT && R.ArmWritten == 0u && WbFakeWroteEnable(&F) == 0u && R.OffWritten == 1u &&
        R.Closed == 1u && WbFakeRestored(&F) == 1u,
        "timeout during the prime: no enable, the off table is written anyway, registers restored");
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  F.MainLeft = 2;                            // 预装填与打开各一个帧开始，关闭时主预算用完
  F.FailLeft = 0;                            // 失败收尾的预算也等不到
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_FS_TIMEOUT && R.On.Latched == 1u && R.Closed == 0u && R.SelRestored == 0u &&
        F.SelMovedWhileOn == 0u &&
        F.Eff[RKG_DISP_VOP2_LUT_PORT_SEL / 4u] == RkgDispCalcWbLutPortSel(WB_FAKE_SEL_OLD, RKG_DISP_VP2),
        "timeout while the writeback still reads enabled: LUT_PORT_SEL keeps vp_id 2 (switching it would move the "
        "running writeback to another port)");
  Check(F.Eff[RKG_DISP_VOP2_AUTO_GATING_CTRL / 4u] == WB_FAKE_GATE_OLD &&
        (F.Eff[RKG_DISP_VOP2_VAR_FREQ_CTRL / 4u] & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) == 0u,
        "timeout while enabled: AUTO_GATING_CTRL and VAR_FREQ_CTRL bit3 are still put back");
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  F.MainLeft = 2;
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_FS_TIMEOUT && R.Closed == 1u && R.SelRestored == 1u && R.OffSeen == 1u &&
        F.SelMovedWhileOn == 0u && WbFakeRestored(&F) == 1u,
        "main budget out at the off wait: the failsafe budget sees the writeback off, then vp_id is restored");
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  F.OffNever = 1u;
  Why = RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R);
  Check(Why == RKG_DISP_WB_NOT_LATCHED && R.Step == RKGPU_DISP_WB_STEP_WAIT_OFF && R.OffSeen == RKG_DISP_WB_LATCH_FS &&
        R.Closed == 0u && R.SelRestored == 0u && F.SelMovedWhileOn == 0u,
        "the off commit never takes effect: NOT_LATCHED at step WAIT_OFF, LUT_PORT_SEL left at the writeback port");

  // ---- 参数 ------------------------------------------------------------------------------------------------------
  WbFakeInit(&F, RKG_DISP_VP2, WB_FAKE_LATCH_PORT);
  Check(RkgDispCalcWbRun(NULL, &F, &P, 0u, &R) == RKG_DISP_WB_BAD_ARG &&
        RkgDispCalcWbRun(&kWbFakeHooks, &F, NULL, 0u, &R) == RKG_DISP_WB_BAD_ARG &&
        RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, NULL) == RKG_DISP_WB_BAD_ARG && F.N == 0u,
        "null hooks, a null plan or a null result: BAD_ARG and no register write");
  Check(RkgDispCalcWbPlan(RKG_DISP_VP2, 1920u, 1080u, RKG_DISP_WB_POL_UNKNOWN, 0u, &P) == RKG_DISP_WB_POLARITY &&
        RkgDispCalcWbRun(&kWbFakeHooks, &F, &P, 0u, &R) == RKG_DISP_WB_BAD_ARG && F.N == 0u,
        "an empty (refused) plan: BAD_ARG and no register write");
}

// 取帧之后的判定与等帧开始的预算。
static void
TestWbJudge (void)
{
  uint32_t Pol;

  Section("DSP-SCAN-WB judge and budget");

  // ---- 6. 全哨兵帧不判 OK、不记极性 --------------------------------------------------------------------------------
  // 写回没写时尾段同样全是哨兵：旧判定按"尾段全是哨兵 = 厂商读法"记下极性，之后 4K 取帧会按 3840 宽写，越出 8 MiB 缓冲。
  Pol = RKG_DISP_WB_POL_VENDOR;
  Check(RkgDispCalcWbJudge(1u, 0u, 1036800u, 0u, 0u, &Pol) == RKG_DISP_WB_NO_WRITE && Pol == RKG_DISP_WB_POL_UNKNOWN,
        "calibration with the frame range all sentinel (tail all sentinel too): NO_WRITE, no polarity to record");
  Pol = RKG_DISP_WB_POL_VENDOR;
  Check(RkgDispCalcWbJudge(0u, 0u, 0u, 0u, 0u, &Pol) == RKG_DISP_WB_NO_WRITE && Pol == RKG_DISP_WB_POL_UNKNOWN,
        "capture with the frame range all sentinel: NO_WRITE, not OK");
  Check(RkgDispCalcWbJudge(1u, 1u, 1036800u, 0u, 0u, &Pol) == RKG_DISP_WB_OK && Pol == RKG_DISP_WB_POL_VENDOR &&
        RkgDispCalcWbJudge(1u, 1u, 1036800u, 1036800u, 0u, &Pol) == RKG_DISP_WB_OK && Pol == RKG_DISP_WB_POL_TRM,
        "calibration with the frame written: tail all sentinel records vendor, tail all written records trm");
  Check(RkgDispCalcWbJudge(1u, 1u, 1036800u, 5u, 0u, &Pol) == RKG_DISP_WB_CALIB_BAD && Pol == RKG_DISP_WB_POL_UNKNOWN &&
        RkgDispCalcWbJudge(1u, 1u, 1036800u, 0u, RKG_DISP_VOP2_INT_POST_BUF_EMPTY, &Pol) == RKG_DISP_WB_FIFO_FULL &&
        Pol == RKG_DISP_WB_POL_UNKNOWN,
        "calibration: a partly written tail is CALIB_BAD, a new POST_BUF_EMPTY is FIFO_FULL; neither records a polarity");
  Check(RkgDispCalcWbJudge(0u, 1u, 23552u, 0u, 0u, &Pol) == RKG_DISP_WB_OK &&
        RkgDispCalcWbJudge(0u, 1u, 23552u, 1u, 0u, &Pol) == RKG_DISP_WB_TAIL_DIRTY &&
        RkgDispCalcWbJudge(0u, 1u, 23552u, 0u, 0u, NULL) == RKG_DISP_WB_OK,
        "capture: a clean tail is OK, a written tail is TAIL_DIRTY; a null polarity output is allowed");
  Check(strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_NO_WRITE), "the writeback wrote nothing into the frame") == 0,
        "NO_WRITE has its fixed English name");

  // ---- 等帧开始的预算：2 × 等待次数 × (帧长 + 睡眠粒度) ------------------------------------------------------------
  Check(RKG_DISP_WB_RUN_WAITS(0u) == 6u && RKG_DISP_WB_RUN_WAITS(RKG_DISP_WB_RUN_TRY_SYS) == 8u,
        "waits: prime 2, enable 2, off 2 by default; 2 more with the PORT_SYS fallback");
  Check(RkgDispCalcWbBudget(166667u, 156250u, 6u) == 3875004ull &&
        RkgDispCalcWbBudget(0u, 0u, 6u) == RkgDispCalcWbBudget(RKG_DISP_WB_PERIOD_100NS_DEFAULT,
                                                               RKG_DISP_WB_TICK_100NS_DEFAULT, 6u),
        "60 Hz with the 15.625 ms tick: 6 waits get 387.5 ms; zero inputs fall back to 60 Hz and 15.625 ms");
  // 144 Hz：1 ms 的睡眠取整到 15.625 ms，每次等待至少一个睡眠粒度；预算至少是 2 倍的 6 × 15.625 ms。
  Check(RkgDispCalcWbBudget(69444u, 156250u, 6u) >= 2ull * 6ull * 156250ull &&
        RkgDispCalcWbBudget(41667u, 156250u, 6u) >= 2ull * 6ull * 156250ull &&
        RkgDispCalcWbBudget(166667u, 156250u, 6u) >= 2ull * 6ull * 166667ull,
        "144 Hz and 240 Hz: at least twice 6 sleep ticks; 60 Hz: at least twice 6 frame periods");
}

void
TestWbPlan (void)
{
  RKG_DISP_WB_PLAN P;
  RKG_DISP_WB_TAIL T;

  Section("DSP-SCAN-WB plan");

  // ---- 写回常量 --------------------------------------------------------------------------------------------------
  Check(RKG_DISP_VOP2_WB_CTRL0 == 0x040u && RKG_DISP_VOP2_WB_XSPD_FACTOR == 0x044u &&
        RKG_DISP_VOP2_WB_YRGB_MST == 0x048u && RKG_DISP_VOP2_WB_CBR_MST == 0x04Cu,
        "the SYS_CTRL offsets are WB_CTRL0 0x040, WB_XSPD_FACTOR 0x044, WB_YRGB_MST 0x048, WB_CBR_MST 0x04c");
  Check((RKG_DISP_VOP2_CFG_DONE_WB & ~0x4000C000u) == 0u &&
        (RKG_DISP_VOP2_CFG_DONE_WB & 0x00004000u) != 0u &&
        (RKG_DISP_VOP2_CFG_DONE_WB & 0x00008000u) != 0u &&
        (RKG_DISP_VOP2_CFG_DONE_WB & 0x40000000u) != 0u,
        "the writeback commit value is bit14 (reg_load_wb_en), its write mask bit30 and bit15, and no port commit bit");
  Check(RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK == 0x00000300u &&
        RKG_DISP_VOP2_LUT_PORT_SEL_WB_SHIFT == 8u &&
        RKG_DISP_VOP2_WB_FIFO_MAX == 480u,
        "wb_port_sel at [9:8], the FIFO threshold stops at 480 (1920 * 4 / 16)");

  // ---- 开发板实测的两种时序 ---------------------------------------------------------------------------------------
  // [board] Pixio 的 4K60 时序与写回取帧：厂商读法。因子 8194（0x2002）、阈值 480（0x1e0）与 WB_CTRL0 的写值
  // 由厂商的 vop2_scale_factor 与写回位表算出。
  Check(WbPlanOk(RKG_DISP_VP2, 3840u, 2160u, RKG_DISP_WB_POL_VENDOR, 0u, &P) &&
        P.Vp == RKG_DISP_VP2 && P.OutW == 1920u && P.OutH == 1080u && P.Stride == 7680u &&
        P.Bytes == 8294400u && P.ScaleX == 1u && P.ThrowY == 1u && P.ThrowMode == 0u && P.Factor == 8194u &&
        P.FifoThold == 480u && P.WbCtrl0 == 0x70680181u && P.XspdFactor == 0x200201E0u &&
        P.LutPortSel == RKG_DISP_VP2 && P.LutPortSelMask == 0x00000300u,
        "[board Pixio 3840x2160] vendor reading: 1920x1080, stride 7680, 8,294,400 bytes, x-scale 1, y throw 1, "
        "factor 8194, WB_CTRL0 0x70680181, factor register 0x200201e0, wb_port_sel VP2");
  Check(WbPlanOk(RKG_DISP_VP2, 3840u, 2160u, RKG_DISP_WB_POL_TRM, 0u, &P) &&
        P.OutW == 1920u && P.OutH == 1080u && P.Factor == 8194u && P.XspdFactor == 0x200201E0u &&
        P.WbCtrl0 == 0x70680101u,
        "[board Pixio 3840x2160] TRM reading: same geometry, WB_CTRL0 0x70680101 (bit7 0)");
  // [board] Linkr 的 1080p60 时序：不缩放、不丢行，因子 0。
  Check(WbPlanOk(RKG_DISP_VP1, 1920u, 1080u, RKG_DISP_WB_POL_VENDOR, 0u, &P) &&
        P.OutW == 1920u && P.OutH == 1080u && P.Stride == 7680u && P.Bytes == 8294400u &&
        P.ScaleX == 0u && P.ThrowY == 0u && P.Factor == 0u && P.FifoThold == 480u &&
        P.WbCtrl0 == 0x70680001u && P.XspdFactor == 0x000001E0u && P.LutPortSel == RKG_DISP_VP1,
        "[board Linkr 1920x1080] vendor reading: 1:1, no throw, factor 0, WB_CTRL0 0x70680001, factor register "
        "0x1e0, wb_port_sel VP1");
  Check(WbPlanOk(RKG_DISP_VP1, 1920u, 1080u, RKG_DISP_WB_POL_TRM, 0u, &P) &&
        P.WbCtrl0 == 0x70680081u && P.XspdFactor == 0x000001E0u && P.ScaleX == 0u,
        "[board Linkr 1920x1080] TRM reading: identical but WB_CTRL0 0x70680081 (bit7 1 for no scaling)");

  // ---- 校准：输出一半宽、bit7 按厂商写 1 ---------------------------------------------------------------
  Check(WbPlanOk(RKG_DISP_VP1, 1920u, 1080u, RKG_DISP_WB_POL_VENDOR, 1u, &P) &&
        P.OutW == 960u && P.OutH == 1080u && P.Stride == 3840u && P.Bytes == 4147200u &&
        P.ScaleX == 1u && P.ThrowY == 0u && P.Factor == 8196u && P.FifoThold == 240u &&
        P.WbCtrl0 == 0x70680081u && P.XspdFactor == 0x200400F0u,
        "[board Linkr 1920x1080] calibration request: 960x1080, 4,147,200 bytes, factor 8196, threshold 240, "
        "WB_CTRL0 0x70680081 (bit7 1 under the vendor reading)");
  Check(RkgDispCalcWbPlan(RKG_DISP_VP2, 3840u, 2160u, RKG_DISP_WB_POL_VENDOR, 1u, &P) ==
        RKG_DISP_WB_CALIB_WIDE && P.OutW == 0u && P.Bytes == 0u,
        "a calibration on the 3840-wide port is rejected: the request is only for ports no wider than 1920");

  // ---- 厂商的宽度与丢行规则 ---------------------------------------------------------------------------------------
  // 2560 -> 1920：因子 ((2559 << 12) / 1919) = 5462（0x1556）；1440 -> 720 丢行。
  Check(WbPlanOk(RKG_DISP_VP2, 2560u, 1440u, RKG_DISP_WB_POL_VENDOR, 0u, &P) &&
        P.OutW == 1920u && P.OutH == 720u && P.Stride == 7680u && P.Bytes == 5529600u &&
        P.ScaleX == 1u && P.ThrowY == 1u && P.Factor == 5462u && P.WbCtrl0 == 0x70680181u &&
        P.XspdFactor == 0x155601E0u,
        "2560x1440 -> 1920x720 with y throw, factor 5462 (0x1556), 5,529,600 bytes");
  Check(WbPlanOk(RKG_DISP_VP2, 1280u, 720u, RKG_DISP_WB_POL_VENDOR, 0u, &P) &&
        P.OutW == 1280u && P.OutH == 720u && P.ScaleX == 0u && P.ThrowY == 0u && P.Factor == 0u &&
        P.FifoThold == 320u && P.WbCtrl0 == 0x70680001u && P.XspdFactor == 0x00000140u,
        "1280x720 stays 1:1, factor 0, threshold 320");
  // 1366 的宽度向下取 16 的倍数得 1360，于是要按 1366 -> 1360 缩小：因子 ((1365 << 12) / 1359) = 4114。
  Check(WbPlanOk(RKG_DISP_VP2, 1366u, 768u, RKG_DISP_WB_POL_VENDOR, 0u, &P) &&
        P.OutW == 1360u && P.OutH == 768u && P.Stride == 5440u && P.Bytes == 4177920u &&
        P.ScaleX == 1u && P.ThrowY == 0u && P.Factor == 4114u && P.FifoThold == 340u &&
        P.WbCtrl0 == 0x70680081u && P.XspdFactor == 0x10120154u,
        "1366x768: the width is aligned down to 1360, factor 4114 (0x1012), threshold 340");
  // 4096 宽同样按 1920 输出：因子 ((4095 << 12) / 1919) = 8740（0x2224）。
  Check(WbPlanOk(RKG_DISP_VP2, 4096u, 2160u, RKG_DISP_WB_POL_VENDOR, 0u, &P) &&
        P.OutW == 1920u && P.OutH == 1080u && P.Factor == 8740u && P.WbCtrl0 == 0x70680181u &&
        P.XspdFactor == 0x222401E0u,
        "4096x2160 -> 1920x1080, factor 8740 (0x2224)");
  Check(RkgDispCalcWbPlan(RKG_DISP_VP2, 4096u, 2200u, RKG_DISP_WB_POL_VENDOR, 0u, &P) == RKG_DISP_WB_SIZE &&
        P.OutW == 0u && P.OutH == 0u,
        "height 2200 loses every other line to 1100, still over 1080: rejected");
  Check(RkgDispCalcWbPlan(RKG_DISP_VP1, 8u, 1080u, RKG_DISP_WB_POL_VENDOR, 0u, &P) == RKG_DISP_WB_SIZE &&
        RkgDispCalcWbPlan(RKG_DISP_VP1, 1920u, 0u, RKG_DISP_WB_POL_VENDOR, 0u, &P) == RKG_DISP_WB_SIZE,
        "a width below 16 aligns to 0 and a height of 0: both rejected as unusable sizes");

  // ---- 拒绝原因码 -------------------------------------------------------------------------------------------------
  Check(RkgDispCalcWbPlan(RKG_DISP_VP3 + 1u, 1920u, 1080u, RKG_DISP_WB_POL_VENDOR, 0u, &P) ==
        RKG_DISP_WB_BAD_PORT, "video port 4 is outside the port table");
  Check(RkgDispCalcWbPlan(RKG_DISP_VP1, 1920u, 1080u, RKG_DISP_WB_POL_UNKNOWN, 0u, &P) ==
        RKG_DISP_WB_POLARITY && P.WbCtrl0 == 0u && P.Bytes == 0u,
        "an uncalibrated x-scale polarity rejects every frame, including 1:1");
  Check(RkgDispCalcWbPlan(RKG_DISP_VP1, 1920u, 1080u, RKG_DISP_WB_POL_VENDOR, 0u, NULL) ==
        RKG_DISP_WB_BAD_ARG, "a null plan output is rejected");

  // 每个原因码都有固定英文名，不认识的码回 unknown。
  Check(strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_OK), "ok") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_BAD_ARG), "the plan output is null") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_BAD_PORT),
               "the video port number is outside the port table") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_POLARITY), "x-scale polarity is not calibrated") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_CALIB_WIDE),
               "the calibration port is wider than 1920") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_SIZE),
               "the writeback output size is not usable") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_PORT_OFF), "the port is not lit") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_NO_LAYER), "the port has no open layer") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_NOT_D0), "the adapter is not in D0") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_MMU_NOT_READY), "vop_mmu paging is not ready") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_PHYS_ACCESS_OFF), "DiagPhysAccess is not 1") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_FS_TIMEOUT), "waiting for the frame start timed out") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_FIFO_FULL), "the writeback FIFO was full") == 0 &&
        strcmp(RkgDispCalcWbWhyName(RKG_DISP_WB_TAIL_DIRTY),
               "the buffer tail was written past the expected size") == 0 &&
        strcmp(RkgDispCalcWbWhyName(0xFFFFu), "unknown") == 0,
        "every reason code has one fixed English name; an unknown code reads unknown");

  // ---- LUT_PORT_SEL 只改 [9:8] ----------------------------------------------------------------------------------
  Check(RkgDispCalcWbLutPortSel(0x80003000u, RKG_DISP_VP2) == 0x80003200u,
        "LUT_PORT_SEL 0x80003000 for VP2: 0x80003200, bit31 (VP2 clock source) and [13:12] unchanged");
  Check(RkgDispCalcWbLutPortSel(0xFFFFFFFFu, RKG_DISP_VP0) == 0xFFFFFCFFu,
        "LUT_PORT_SEL all ones for VP0: 0xfffffcff, only [9:8] cleared");
  Check(RkgDispCalcWbLutPortSel(0u, RKG_DISP_VP1) == 0x00000100u &&
        RkgDispCalcWbLutPortSel(0x80003200u, RKG_DISP_VP3 + 1u) == 0x80003200u,
        "VP1 writes 0x100; a video port number over 3 leaves the register unchanged");

  // ---- 校准结论与尾段区间 -------------------------------------------------------------------------------------------------
  Check(RkgDispCalcWbCalibVerdict(0u, 0u) == RKG_DISP_WB_CALIB_NEITHER &&
        RkgDispCalcWbCalibVerdict(100u, 0u) == RKG_DISP_WB_CALIB_VENDOR &&
        RkgDispCalcWbCalibVerdict(100u, 100u) == RKG_DISP_WB_CALIB_TRM &&
        RkgDispCalcWbCalibVerdict(100u, 50u) == RKG_DISP_WB_CALIB_NEITHER &&
        RkgDispCalcWbCalibVerdict(100u, 101u) == RKG_DISP_WB_CALIB_NEITHER,
        "calibration verdict: all sentinel is the vendor reading, all written is the TRM reading, half written and "
        "no words are neither");
  // 校准请求的期望字节数 960 * 1080 * 4 = 4,147,200；未缩放的整帧是 1920 * 1080 * 4 = 8,294,400。
  // 尾段核到整帧末尾而不是 8 MiB 缓冲末尾：TRM 读法写出整帧，尾段全被写；厂商读法只写一半，尾段全为哨兵。
  Check(RkgDispCalcWbTailCheck(4147200u, 8294400u, &T) == 1u &&
        T.Offset == 4147200u && T.Bytes == 4147200u && (T.Bytes / 4u) == 1036800u,
        "calibration tail: from 4,147,200 to the full-width frame end 8,294,400, 1,036,800 words");
  Check(RkgDispCalcWbCalibVerdict(T.Bytes / 4u, 0u) == RKG_DISP_WB_CALIB_VENDOR &&
        RkgDispCalcWbCalibVerdict(T.Bytes / 4u, T.Bytes / 4u) == RKG_DISP_WB_CALIB_TRM,
        "with that range both readings are reachable: all sentinel is vendor, all written is TRM");
  // 1080p 一帧之后到 8 MiB 缓冲末尾：1920 x 1080 x 4 = 8,294,400，余 94,208 字节 = 23,552 字。这一段是 CbCr 的
  //   停放处，常规取帧的尾段改为核到它的起点，见 TestWbArm。
  Check(RkgDispCalcWbTailCheck(8294400u, 8388608u, &T) == 1u &&
        T.Offset == 8294400u && T.Bytes == 94208u && (T.Bytes / 4u) == 23552u,
        "a 1080p frame leaves 94,208 bytes (23,552 words) of tail in the 8 MiB buffer");
  Check(RkgDispCalcWbTailCheck(8388608u, 8388608u, &T) == 1u && T.Offset == 8388608u && T.Bytes == 0u,
        "a frame that fills the whole buffer has an empty tail");
  Check(RkgDispCalcWbTailCheck(8388609u, 8388608u, &T) == 0u && T.Offset == 0u && T.Bytes == 0u &&
        RkgDispCalcWbTailCheck(4147201u, 8388608u, &T) == 0u &&
        RkgDispCalcWbTailCheck(4147200u, 8388608u, NULL) == 0u,
        "an expected size over the buffer end, a size not on a word boundary, and a null output: rejected");

  TestWbArm();
  TestWbLatch();
  TestWbCommit();
  TestWbRun();
  TestWbJudge();
}
