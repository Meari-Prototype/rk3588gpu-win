// mpo_cluster.c：hosttest_mpo 的用例之一，覆盖 Cluster 窗口——写表、AFBC 写表与影子寄存器回读、叠加平面按
//   布局选写表、桌面窗口读通道号、CLUSTER0 当叠加窗口、DP 桌面的 HDR 写表（DSP-MPO-AFBC 四节，DSP-MPO-POOL
//   cl0 window，DPA-OUT-HDR dp desk table）。
// 各节的说明见 test/hosttest_mpo.c 开头。本文件单独编译，同 test/hosttest_mpo.c、其余 test/disp/mpo_*.c 与
//   driver\dispout_mpo_calc.c、driver\dispout_calc.c 链接成 hosttest_mpo.exe（test/run-disp.ps1 第 4 节）；节的先后由
//   hosttest_mpo.c 的 main 决定。跨文件共用的板上读数宏、影子寄存器夹具与各节入口在 hosttest_mpo.h 声明；只在本文件
//   用到的辅助保持 static。
// 文档：DSP-MPO
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_mpo.h"

// =====================================================================================================================
// DSP-MPO-AFBC cluster：Cluster 窗口的写表（含行缓冲半块那一笔）
// =====================================================================================================================
// 真实输入：
//   SYS_STATUS0 = 0x00001002，bit8～11 全 0，电源核对放行；
//   开发板换到 CLUSTER2 之后每 16 行只有前 8 行有内容，
//   换窗那 13 笔里没有 AFBCD_CTRL（+0x6C），该位停在复位值 0 = 全块 16 行一条尾；
//   三个 Cluster 的读通道号与总线取 Linux 给 RK3588 的分配表（见 docs/external/vop2-hdmi/README.md）；
//   几何都是 1920×1080、行距 7680，与两个口的桌面模式一致。
void
ClBase (RKG_DISP_MPO_CL_IN *In, uint32_t Win)
{
  memset(In, 0, sizeof(*In));
  In->Window = Win;
  In->Format = RKG_DISP_FMT_A8R8G8B8;
  In->Pitch = 7680u;                               // 1920 × 4 字节
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->SrcRight = 1920;
  In->SrcBottom = 1080;
  In->DstRight = 1920;
  In->DstBottom = 1080;
  In->Pa = 0xdf409000ull;                          // 段 2 的地址（与 Esmart 表用同一处）
  In->SysStatus0 = 0x00001002u;                    // 板上读数：bit8～11 全 0，电源放行
}

void
TestMpoCluster (void)
{
  RKG_DISP_MPO_CL_IN  In;
  RKG_DISP_MPO_CL_PLAN Plan;
  RKG_DISP_MPO_CL_AFBC_IN Af;                     // 拒绝字段那一段：同一块缓冲按 AFBC 表
  RKG_DISP_MPO_CL_AFBC_PLAN AfPlan;
  RKG_DISP_WRITE_WHY  Why;
  RKG_DISP_WIN_WRITE  Close[2];
  uint32_t            R;
  uint32_t            Bus = 0u;      // RkgDispCalcMpoWinIds 与 DeskMstOff 的核对用
  uint32_t            Id0 = 0u;
  uint32_t            Id1 = 0u;

  Section("DSP-MPO-AFBC cluster");

  // ---- CLUSTER1 1:1：13 笔的偏移、掩码与值逐笔核对 ----
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.Writes == RKG_DISP_MPO_CL_WRITES,
        "1:1 cluster1 1920x1080: ok, %u writes", Plan.Writes);
  Check(Plan.W[0].Off == 0x1200u && Plan.W[1].Off == 0x1204u && Plan.W[2].Off == 0x1208u &&
            Plan.W[3].Off == 0x1210u && Plan.W[4].Off == 0x1218u && Plan.W[5].Off == 0x1220u &&
            Plan.W[6].Off == 0x1224u && Plan.W[7].Off == 0x1228u && Plan.W[8].Off == 0x1230u &&
            Plan.W[9].Off == 0x123Cu && Plan.W[10].Off == 0x126Cu && Plan.W[11].Off == 0x1300u &&
            Plan.W[12].Off == 0x1200u,
        "write order: ctrl0 fmt, ctrl1, ctrl2, mst, vir, act, dsp_info, dsp_st, scl_factor, transform, "
        "afbcd_ctrl half block, cluster_ctrl, ctrl0 en");
  // WIN_CTRL1 一笔每次都盖两个缩放模式位与隔行取位 GT2/GT4：1:1 不隔行取时值为 0，把旧的 GT 位清掉；
  // 2560×1440 缩到 720×404 隔 1 行取（开发板实测的那次缩小）时值是 0x1000A000，掩码相同。
  Check(Plan.W[1].Mask == 0x3000F00Cu && Plan.W[1].Val == 0u,
        "ctrl1 1:1: mask 0x%08X value 0x%08X (gt2/gt4 always covered, written 0)", Plan.W[1].Mask, Plan.W[1].Val);
  {
    RKG_DISP_MPO_CL_IN   Sk;
    RKG_DISP_MPO_CL_PLAN SkPlan;

    ClBase(&Sk, RKG_DISP_WIN_CLUSTER1);
    Sk.YrgbId = 6u;
    Sk.UvId = 7u;
    Sk.Pitch = 10240u;
    Sk.SrcRight = 2560;
    Sk.SrcBottom = 1440;
    Sk.BufW = 2560u;
    Sk.BufH = 1440u;
    Sk.ScreenW = 720u;
    Sk.ScreenH = 480u;
    Sk.DstTop = 38;
    Sk.DstRight = 720;
    Sk.DstBottom = 442;
    Sk.Skip = RKG_DISP_SCALE_SKIP_2;
    R = RkgDispCalcMpoClusterOpenWrites(&Sk, &SkPlan);
    Check(R == RKG_DISP_MPO_CL_OK && SkPlan.W[1].Mask == 0x3000F00Cu && SkPlan.W[1].Val == 0x1000A000u,
          "ctrl1 2560x1440 -> 720x404 with line skip 2: mask 0x%08X value 0x%08X (result %u)", SkPlan.W[1].Mask,
          SkPlan.W[1].Val, R);
    Sk.Skip = 0u;
    Sk.SrcBottom = 1080;
    Sk.DstTop = 0;
    Sk.DstBottom = 480;
    R = RkgDispCalcMpoClusterOpenWrites(&Sk, &SkPlan);
    Check(R == RKG_DISP_MPO_CL_OK && SkPlan.W[1].Mask == 0x3000F00Cu && (SkPlan.W[1].Val & 0x30000000u) == 0u,
          "ctrl1 without line skip: mask 0x%08X value 0x%08X, gt2/gt4 written 0 (result %u)", SkPlan.W[1].Mask,
          SkPlan.W[1].Val, R);
  }
  // 行缓冲半块位。AFBCD_CTRL 的块内偏移是 +0x6C（CLUSTER1 → 0x126C），掩码只盖 bit7。
  Check(Plan.W[10].Mask == 0x80u && Plan.W[10].Val == 0x80u,
        "afbcd_ctrl @0x126C: mask 0x%02X value 0x%02X (half block mode, one tail of 8 lines)", Plan.W[10].Mask,
        Plan.W[10].Val);
  // 最后两笔仍是使能笔：DeskCloseWrites 靠"最后两笔"清使能位，新增的这一笔必须排在它们之前。
  Check(Plan.Writes == 13u && Plan.W[Plan.Writes - 2u].Off == 0x1300u &&
            Plan.W[Plan.Writes - 2u].Mask == RKG_DISP_MPO_CL_CTRL_MASK &&
            Plan.W[Plan.Writes - 1u].Off == 0x1200u &&
            Plan.W[Plan.Writes - 1u].Mask == (RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_RB_SWAP_MASK),
        "the last two pens are still the enables: cluster_ctrl @0x%04X then ctrl0 win_en @0x%04X (%u writes)",
        Plan.W[Plan.Writes - 2u].Off, Plan.W[Plan.Writes - 1u].Off, Plan.Writes);
  Check(Plan.W[0].Mask == 0x3Eu && Plan.W[0].Val == 0u && Plan.FormatCode == 0u,
        "win_ctrl0 format write: mask 0x%04X, value 0x%08X (argb8888)", Plan.W[0].Mask, Plan.W[0].Val);
  Check(Plan.W[1].Val == 0u && Plan.Ctrl1 == 0u, "1:1 scale: ctrl1 0x%08X (no mode bits)", Plan.W[1].Val);
  Check(Plan.W[2].Mask == 0x1EFu && Plan.W[2].Val == 0xE6u,
        "ctrl2 write 0x%02X (mask 0x%02X): yrgb 6, uv 7, the table values for cluster1", Plan.W[2].Val, Plan.W[2].Mask);
  Check(Plan.W[3].Val == 0xdf409000u && Plan.Mst == 0xdf409000u, "yrgb_mst 0x%08X", Plan.W[3].Val);
  Check(Plan.W[4].Val == 0x780u && Plan.Vir == 0x780u, "vir 0x%X = 7680 pitch / 4", Plan.W[4].Val);
  Check(Plan.W[5].Val == 0x0437077Fu && Plan.W[6].Val == 0x0437077Fu && Plan.W[7].Val == 0u,
        "act_info and dsp_info 0x%08X = (1080-1) << 16 | (1920-1), dsp_st 0", Plan.W[5].Val);
  Check(Plan.W[8].Val == 0u && Plan.SclFactor == 0u, "scl_factor_yrgb 0 (1:1)");
  Check(Plan.W[9].Mask == 0xFFFFFFFFu && Plan.W[9].Val == 0u,
        "transform_offset 0 written as a whole word (linear, afbc off)");
  Check(Plan.W[11].Mask == 0x20F3u && Plan.W[11].Val == 0x0001u,
        "cluster_ctrl write 0x%04X (mask 0x%04X): enable 1, afbc 0, line buffer 0, bus bit13 0 (cluster1 on bus 0)",
        Plan.W[11].Val, Plan.W[11].Mask);
  Check(Plan.W[12].Mask == 0x4001u && Plan.W[12].Val == 0x0001u,
        "win_ctrl0 enable written last, mask 0x%04X value 0x%04X (no rb swap)", Plan.W[12].Mask, Plan.W[12].Val);

  // ---- CLUSTER2 与 CLUSTER3：总线位与各自的读通道号，新增的 +0x6C 落在各自的块里 ----
  ClBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.YrgbId = 2u;
  In.UvId = 3u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.W[0].Off == 0x1400u && Plan.W[2].Val == 0x62u &&
            Plan.W[10].Off == 0x146Cu && Plan.W[10].Mask == 0x80u && Plan.W[10].Val == 0x80u &&
            Plan.W[11].Off == 0x1500u && Plan.W[11].Val == 0x2001u,
        "cluster2: ctrl0 0x1400, ctrl2 0x%02X (yrgb 2, uv 3), afbcd_ctrl 0x%08X at 0x146C, cluster_ctrl 0x%04X at 0x1500 "
        "(bus bit13 set)", Plan.W[2].Val, Plan.W[10].Val, Plan.W[11].Val);
  ClBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.W[0].Off == 0x1600u && Plan.W[2].Val == 0xE6u &&
            Plan.W[10].Off == 0x166Cu && Plan.W[10].Mask == 0x80u && Plan.W[10].Val == 0x80u &&
            Plan.W[11].Off == 0x1700u && Plan.W[11].Val == 0x2001u,
        "cluster3: ctrl0 0x1600, ctrl2 0x%02X (yrgb 6, uv 7), afbcd_ctrl 0x%08X at 0x166C, cluster_ctrl 0x%04X at 0x1700 "
        "(bus bit13 set)", Plan.W[2].Val, Plan.W[10].Val, Plan.W[11].Val);

  // ---- CLUSTER0（目标 2 的桌面窗口）：与 CLUSTER1 同参数逐笔比，只有窗口块的偏移差 0x200 ----
  // 真实输入：SYS_STATUS0 = 0x00001002（板上读数，bit8 = 0 表示父域上电）；读通道号取表的 2/3，几何与地址同上面。
  {
    RKG_DISP_MPO_CL_IN   C0;
    RKG_DISP_MPO_CL_IN   C1;
    RKG_DISP_MPO_CL_PLAN P0;
    RKG_DISP_MPO_CL_PLAN P1;
    uint32_t             I;
    uint32_t             Shift = 0u;
    uint32_t             Diff = 0u;

    ClBase(&C0, RKG_DISP_WIN_CLUSTER0);
    C0.YrgbId = 2u;
    C0.UvId = 3u;
    R = RkgDispCalcMpoClusterOpenWrites(&C0, &P0);
    Check(R == RKG_DISP_MPO_CL_OK && P0.Writes == RKG_DISP_MPO_CL_WRITES && P0.W[0].Off == 0x1000u &&
              P0.W[10].Off == 0x106Cu && P0.W[11].Off == 0x1100u && P0.W[12].Off == 0x1000u &&
              P0.W[2].Val == 0x62u && P0.W[11].Val == 0x0001u,
          "cluster0 linear 1920x1080: %u pens, ctrl0 0x1000, ctrl2 0x%02X (yrgb 2, uv 3), cluster_ctrl 0x%04X at "
          "0x1100 (enable, no afbc, bus bit13 0)", P0.Writes, P0.W[2].Val, P0.W[11].Val);
    ClBase(&C1, RKG_DISP_WIN_CLUSTER1);
    C1.YrgbId = 2u;
    C1.UvId = 3u;
    R = RkgDispCalcMpoClusterOpenWrites(&C1, &P1);
    Check(R == RKG_DISP_MPO_CL_OK && P0.Writes == P1.Writes, "cluster0 and cluster1 linear: %u pens each",
          P0.Writes);
    for (I = 0u; I < P0.Writes && I < P1.Writes; I++) {
      if (P0.W[I].Off + 0x200u != P1.W[I].Off) {
        Shift++;
      }
      if (P0.W[I].Mask != P1.W[I].Mask || P0.W[I].Val != P1.W[I].Val) {
        Diff++;
      }
    }
    Check(Shift == 0u && Diff == 0u,
          "cluster0 linear is pen-for-pen the cluster1 table: masks and values all equal (%u differ), every offset "
          "0x200 lower (%u off)", Diff, Shift);
  }

  // ---- 电源：板上读数放行，bit10 置 1 拒 CLUSTER2（本域），bit8 置 1 拒 CLUSTER1（父域） ----
  Check(RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER1, 0x00001002u) == RKG_DISP_MPO_CL_PD_OK &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER2, 0x00001002u) == RKG_DISP_MPO_CL_PD_OK &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER3, 0x00001002u) == RKG_DISP_MPO_CL_PD_OK,
        "board sys_status0 0x00001002: all three cluster power checks pass");
  // 停机路径与快照写回（RkgDispPwrClusterDown）按同一个判定跳过关着的域：开发板 F1 实测 0x0000FE02（Cluster1～3 已关、
  // 父域 CLUSTER0 开着）时 CLUSTER2、CLUSTER3 的块不读不写，CLUSTER0 照常；0x00007002（第一次 F1，没关成）全部照常。
  Check(RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER2, 0x0000FE02u) == RKG_DISP_MPO_CL_PD_SELF &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER3, 0x0000FE02u) == RKG_DISP_MPO_CL_PD_SELF &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER1, 0x0000FE02u) == RKG_DISP_MPO_CL_PD_SELF &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER0, 0x0000FE02u) == RKG_DISP_MPO_CL_PD_OK &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER2, 0x00007002u) == RKG_DISP_MPO_CL_PD_OK &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER3, 0x00007002u) == RKG_DISP_MPO_CL_PD_OK &&
            RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER2, 0x00000F00u) == RKG_DISP_MPO_CL_PD_PARENT,
        "board f1 readings: 0x0000FE02 skips cluster1..3 and keeps cluster0; 0x00007002 keeps all; 0x00000F00 (all four "
        "off) reports the parent cluster0");
  ClBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.YrgbId = 2u;
  In.UvId = 3u;
  In.SysStatus0 = 0x00001402u;                     // bit10 置 1：CLUSTER2 的域关着
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_POWER && Plan.Writes == 0u && Plan.Power == RKG_DISP_MPO_CL_PD_SELF,
        "cluster2 with bit10 set (0x%08X): rejected with 0 writes, reason %s", In.SysStatus0,
        RkgDispCalcMpoClPowerName(Plan.Power));
  In.Window = RKG_DISP_WIN_CLUSTER1;
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.SysStatus0 = 0x00001102u;                     // bit8 置 1：父域 CLUSTER0 关着
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_POWER && Plan.Writes == 0u && Plan.Power == RKG_DISP_MPO_CL_PD_PARENT,
        "cluster1 with bit8 set (0x%08X): rejected, reason %s", In.SysStatus0,
        RkgDispCalcMpoClPowerName(Plan.Power));
  Check(RkgDispCalcMpoClusterPower(RKG_DISP_WIN_ESMART1, 0x00001002u) == RKG_DISP_MPO_CL_PD_PARAM,
        "power check on a non-cluster window: bad parameter");

  // ---- 缩放：4 倍放大、4 倍缩小、4.01 倍拒 ----
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.SrcRight = 480;
  In.SrcBottom = 270;
  In.DstRight = 1920;
  In.DstBottom = 1080;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  // 放大 x 480→1920 是 ((479) << 16) / 1919 = 0x3FE6，y 270→1080 是 ((269) << 16) / 1079 = 0x3FD2，
  // 两个轴的尺寸不同，因子各算各的
  Check(R == RKG_DISP_MPO_CL_OK && Plan.SclFactor == 0x3FD23FE6u && Plan.Ctrl1 == 0x5000u,
        "4x stretch 480x270 to 1920x1080: scl_factor 0x%08X (x 0x3FE6, y 0x3FD2), ctrl1 0x%04X (up)",
        Plan.SclFactor, Plan.Ctrl1);
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.DstRight = 480;
  In.DstBottom = 270;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  // 双线性缩小——x ((1919) << 12) / 479 = 0x4019（初值 0x401A 校验不过，减 1）、
  // y ((1079) << 12) / 269 = 0x402D
  Check(R == RKG_DISP_MPO_CL_OK && Plan.SclFactor == 0x402D4019u && Plan.Ctrl1 == 0xA000u,
        "4x shrink 1920x1080 to 480x270: scl_factor 0x%08X (x 0x4019, y 0x402D), ctrl1 0x%04X (down)",
        Plan.SclFactor, Plan.Ctrl1);
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.SrcRight = 100;
  In.SrcBottom = 100;
  In.DstRight = 401;
  In.DstBottom = 401;                              // 4.01 倍，超出 4 倍上限
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_SCALE && Plan.Writes == 0u, "4.01x stretch (401 from 100): rejected (%s), 0 writes",
        RkgDispCalcMpoClName(R));

  // ---- 其余拒绝：窗口、目标出屏、行距、读通道号 ----
  ClBase(&In, RKG_DISP_WIN_ESMART1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_WINDOW, "esmart1: this table only takes cluster1..3 (%s)", RkgDispCalcMpoClName(R));
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.DstRight = 2000;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_OUT, "destination 2000 wide on a 1920 mode: rejected (%s)", RkgDispCalcMpoClName(R));
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.Pitch = 7682u;                                // 不是 4 的倍数
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_PITCH, "pitch 7682: rejected (%s)", RkgDispCalcMpoClName(R));
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.UvId = 6u;                                    // 两个号相同
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_IDS, "yrgb and uv both 6: rejected (%s)", RkgDispCalcMpoClName(R));
  Check(RkgDispCalcMpoClusterOpenWrites(&In, NULL) == RKG_DISP_MPO_CL_REJ_PARAM &&
            RkgDispCalcMpoClusterOpenWrites(NULL, &Plan) == RKG_DISP_MPO_CL_REJ_PARAM,
        "null input or output: bad parameter");

  // ---- 关窗口：两笔，WIN_CTRL0 bit0 与 CLUSTER_CTRL bit0 ----
  R = RkgDispCalcMpoClusterCloseWrites(RKG_DISP_WIN_CLUSTER2, Close, 2u);
  Check(R == 2u && Close[0].Off == 0x1400u && Close[0].Mask == 0x1u && Close[0].Val == 0u &&
            Close[1].Off == 0x1500u && Close[1].Mask == 0x1u && Close[1].Val == 0u,
        "close cluster2: two bit0 clears at 0x1400 and 0x1500, masks 0x%04X", Close[0].Mask);
  Check(RkgDispCalcMpoClusterCloseWrites(RKG_DISP_WIN_ESMART0, Close, 2u) == 0u,
        "close on esmart0: no writes (not a cluster window)");
  Check(RkgDispCalcMpoClusterCloseWrites(RKG_DISP_WIN_CLUSTER0, Close, 2u) == 2u && Close[0].Off == 0x1000u &&
            Close[0].Mask == 0x1u && Close[1].Off == 0x1100u && Close[1].Mask == 0x1u,
        "close cluster0 (target 2 desktop): the same two bit0 clears at 0x1000 and 0x1100");

  // ---- 读通道号表与桌面 MST 偏移的交叉核对 ----
  // RkgDispCalcMpoWinIds 与池共用同一张表（CLUSTER1 6/7 加进来）；RkgDispCalcDeskMstOff 换算用的块内偏移
  // 与本表的 +0x10 同值，两处各写了一份，这里钉住。
  Check(RkgDispCalcMpoWinIds(RKG_DISP_WIN_CLUSTER1, &Bus, &Id0, &Id1) == 1u && Bus == 0u && Id0 == 6u && Id1 == 7u &&
            RkgDispCalcMpoWinIds(RKG_DISP_WIN_ESMART2, &Bus, &Id0, &Id1) == 1u && Bus == 1u && Id0 == 0x0Cu &&
            Id1 == 0x0Du && RkgDispCalcMpoWinIds(RKG_DISP_WIN_CLUSTER0, &Bus, &Id0, &Id1) == 1u && Bus == 0u &&
            Id0 == 2u && Id1 == 3u && RkgDispCalcMpoWinIds(0xFFFFFFFFu, &Bus, &Id0, &Id1) == 0u && Bus == 0u,
        "the id table: cluster1 6/7 on bus 0, esmart2 0x0C/0x0D on bus 1, cluster0 2/3 on bus 0 (target 2 desktop), "
        "an unknown window not in the table");
  Check(RkgDispCalcDeskMstOff(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1) == RkgDispLayerWin[1].Offset +
                                                                              RKG_DISP_MPO_CL_YRGB_MST_OFF,
        "the desk mst offset for cluster1 equals the block base + 0x10 (0x%04X), the same constant this table uses",
        RkgDispCalcDeskMstOff(RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER1));

  // ---- 拒绝时写出的字段：开发板开机那一笔模式切换 ----
  // 窗口几何还是第一次提交的 3840×2160（屏 3840×2160、1:1），缓冲是第二次提交的 1920×1080、行距 7680、地址 0xd6a10000，
  // SYS_STATUS0 0x00001002（开发板实测）。整张线性表按行距拒绝，字段是 pitch、取值 7680、界限 3840 × 4 = 15360。
  memset(&In, 0, sizeof(In));
  In.Window = RKG_DISP_WIN_CLUSTER1;
  In.Format = RKG_DISP_FMT_A8R8G8B8;
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.Pitch = 7680u;
  In.ScreenW = 3840u;
  In.ScreenH = 2160u;
  In.SrcRight = 3840;
  In.SrcBottom = 2160;
  In.DstRight = 3840;
  In.DstBottom = 2160;
  In.Pa = 0xd6a10000ull;
  In.SysStatus0 = 0x00001002u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, &In, NULL, &Why);
  Check(R == RKG_DISP_MPO_CL_REJ_PITCH && Why.Field != NULL && strcmp(Why.Field, "pitch") == 0 && Why.Value == 7680u &&
            Why.HasLimit == 1u && Why.Limit == 15360u,
        "board boot: the stale 3840x2160 window with the 1920x1080 buffer: %s, field %s value %llu, needs %s %llu",
        RkgDispCalcMpoClName(R), (Why.Field != NULL) ? Why.Field : "-", (unsigned long long)Why.Value,
        (Why.Need != NULL) ? Why.Need : "-", (unsigned long long)Why.Limit);
  // 重绑之后的几何（源 1920×1080 行距 7680，缩放到 3840×2160）：同一块缓冲排得出表
  In.SrcRight = 1920;
  In.SrcBottom = 1080;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, &In, NULL, &Why);
  Check(R == RKG_DISP_MPO_CL_OK && Why.Field == NULL && Plan.Writes == 13u,
        "after the rebind (source 1920x1080 scaled to 3840x2160): ok, %u pens, no reason", Plan.Writes);
  // 其余拒绝码各一条：字段名与取值
  ClBase(&In, RKG_DISP_WIN_ESMART1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, &In, NULL, &Why);
  Check(Why.Field != NULL && strcmp(Why.Field, "window") == 0 && Why.Value == RKG_DISP_WIN_ESMART1,
        "esmart1: field window value %llu", (unsigned long long)Why.Value);
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.DstRight = 2000;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, &In, NULL, &Why);
  Check(Why.Field != NULL && strcmp(Why.Field, "destination right") == 0 && Why.Value == 2000u && Why.Limit == 1920u,
        "destination 2000 on 1920: field %s value %llu limit %llu", (Why.Field != NULL) ? Why.Field : "-",
        (unsigned long long)Why.Value, (unsigned long long)Why.Limit);
  ClBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 6u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, &In, NULL, &Why);
  Check(Why.Field != NULL && Why.Value == 0x606u, "ids 6/6: field %s value 0x%llx", (Why.Field != NULL) ? Why.Field : "-",
        (unsigned long long)Why.Value);
  ClBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.YrgbId = 2u;
  In.UvId = 3u;
  In.SysStatus0 = 0x00001402u;
  R = RkgDispCalcMpoClusterOpenWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, &In, NULL, &Why);
  Check(Why.Field != NULL && strcmp(Why.Field, "sys_status0") == 0 && Why.Value == 0x1402u,
        "cluster2 power bit set: field %s value 0x%llx", (Why.Field != NULL) ? Why.Field : "-",
        (unsigned long long)Why.Value);
  memset(&Af, 0, sizeof(Af));
  Af.Window = RKG_DISP_WIN_CLUSTER1;
  Af.Format = RKG_DISP_FMT_A8R8G8B8;
  Af.YrgbId = 6u;
  Af.UvId = 7u;
  Af.BufW = 1920u;
  Af.BufH = 1080u;
  Af.SrcW = 3840u;
  Af.SrcH = 2160u;
  Af.ScreenW = 3840u;
  Af.ScreenH = 2160u;
  Af.DstRight = 3840;
  Af.DstBottom = 2160;
  Af.Pa = 0xd6a10000ull;
  Af.SysStatus0 = 0x00001002u;
  R = RkgDispCalcMpoClusterAfbcWrites(&Af, &AfPlan);
  RkgDispCalcMpoClWhy(R, NULL, &Af, &Why);
  Check(R == RKG_DISP_MPO_CL_REJ_LAYOUT && Why.Field != NULL && strcmp(Why.Field, "afbc source right") == 0 &&
            Why.Value == 3840u && Why.Limit == 1920u,
        "the same stale window with an afbc buffer: %s, field %s value %llu, allocation edge %llu",
        RkgDispCalcMpoClName(R), (Why.Field != NULL) ? Why.Field : "-", (unsigned long long)Why.Value,
        (unsigned long long)Why.Limit);
  RkgDispCalcMpoClWhy(RKG_DISP_MPO_CL_OK, &In, NULL, &Why);
  Check(Why.Field == NULL, "result ok: no field");
  RkgDispCalcMpoClWhy(RKG_DISP_MPO_CL_REJ_PITCH, NULL, NULL, &Why);
  Check(Why.Field == NULL, "no table input: no field");
  RkgDispCalcMpoClWhy(RKG_DISP_MPO_CL_REJ_PITCH, &In, NULL, NULL);
}

// =====================================================================================================================
// DSP-MPO-AFBC cluster afbc：Cluster 窗口的 AFBC 写表
// =====================================================================================================================
// 真实输入：
//   SYS_STATUS0 = 0x00001002，bit8～11 全 0，电源核对放行；
//   两个口的桌面模式 1920×1080，缓冲基址取段 2 的 0xDF409000 与下一块的 0xDEC20000（翻页实测的两处地址）
//   [板上: docs/display/mpo/caps-check/testing.md 的单平面翻页一条]；
//   修饰符固定 16×16|YTR|SPARSE，AFBC 格式码因此恒带 YTR（bit4）、行距恒为 Wb × 64 字节（与分配时的核对同一个式子）；
//   10 位的两种格式（31 只能配 AFBC，35 只来自内核自建的线性分配）按 SDK 的编号输入。
static void
ClAfbcBase (RKG_DISP_MPO_CL_AFBC_IN *In, uint32_t Win)
{
  memset(In, 0, sizeof(*In));
  In->Window = Win;
  In->Format = RKG_DISP_FMT_A8R8G8B8;
  In->BufW = 1920u;
  In->BufH = 1080u;
  In->SrcW = 1920u;
  In->SrcH = 1080u;
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->DstRight = 1920;
  In->DstBottom = 1080;
  In->Pa = 0xdf409000ull;
  In->SysStatus0 = 0x00001002u;                    // 板上读数：bit8～11 全 0，电源放行
}

// 两张 AFBC 写表逐笔比对，SkipMask 的第 i 位为 1 时跳过第 i 笔（与格式有关的那几笔另外逐值核对）。
// 回不同的笔数；笔数不同时回 0xFF（不是合法笔数）。
static uint32_t
ClAfbcPensDiffer (const RKG_DISP_MPO_CL_AFBC_PLAN *A, const RKG_DISP_MPO_CL_AFBC_PLAN *B, uint32_t SkipMask)
{
  uint32_t I;
  uint32_t N = 0u;

  if (A->Writes != B->Writes) {
    return 0xFFu;
  }
  for (I = 0u; I < A->Writes; I++) {
    if ((SkipMask & (1u << I)) != 0u) {
      continue;
    }
    if (A->W[I].Off != B->W[I].Off || A->W[I].Mask != B->W[I].Mask || A->W[I].Val != B->W[I].Val) {
      N++;
    }
  }
  return N;
}

// 开发板上的第二个口 10 位 AFBC 桌面：CLUSTER1，1920×1080，格式 31，修饰符 0x0800000000000051（布局 AFBC），
// 行距 7680（= 120 × 64）。进入之前是 8 位 AFBC 桌面：WIN_CTRL0 = 0x00000001、AFBCD_CTRL = 0x000000D4（开发板实测）。
static void
TestMpoClusterAfbcShadow (void)
{
  RKG_DISP_MPO_CL_AFBC_IN   In;
  RKG_DISP_MPO_CL_AFBC_PLAN Plan;
  RKG_DISP_MPO_CL_AFBC_PLAN Sdr;
  RKG_DISP_MPO_CL_IN        Lin;
  RKG_DISP_MPO_CL_PLAN      LPlan;
  RKG_DISP_WIN_WRITE        One[3];
  uint32_t                  Wrote[RKG_DISP_MPO_CL_AFBC_WRITES];
  uint32_t                  WroteOld[RKG_DISP_MPO_CL_AFBC_WRITES];
  uint32_t                  Bad;
  uint32_t                  First;
  uint32_t                  R;
  uint32_t                  I;
  uint32_t                  Same;

  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.Format = RKG_DISP_MPO_FMT_A2B10G10R10;
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.Writes == 20u && Plan.Vir * 4u == 7680u && Plan.TileW == 120u,
        "board input 1920x1080 format 31 afbc on cluster1: ok, %u pens, row stride %u (= 120 superblocks x 64)",
        Plan.Writes, Plan.Vir * 4u);
  Check(Plan.W[0].Off == 0x1200u && Plan.W[0].Mask == 0x3Eu && Plan.W[0].Val == 0x06u &&
            Plan.W[19].Off == 0x1200u && Plan.W[19].Mask == 0x4001u && Plan.W[19].Val == 0x4001u,
        "win_ctrl0 is written twice: pen 0 format (mask 0x%02X value 0x%02X = 3 << 1), pen 19 enable and rb swap "
        "(mask 0x%04X value 0x%04X)", Plan.W[0].Mask, Plan.W[0].Val, Plan.W[19].Mask, Plan.W[19].Val);

  // ---- 旧写法：后一笔按读到的旧值读改写，复现开发板读数 0x00004001 / 0x000000C8 ----
  ShadowReset();
  ShadowSet(0x1200u, 0x00000001u);
  ShadowSet(0x126Cu, 0x000000D4u);
  ShadowApply(Plan.W, Plan.Writes, 0, WroteOld);
  ShadowFrame();
  Bad = ShadowAfbcMismatch(&Plan, &First);
  Check(ShadowRead(0x1200u) == 0x00004001u && ShadowRead(0x126Cu) == 0x000000C8u && Bad == 1u && First == 0u,
        "per-pen read-modify-write on the live value: win_ctrl0 0x%08X, afbcd_ctrl 0x%08X (the board reading), "
        "%u read-back mismatch at pen %u", ShadowRead(0x1200u), ShadowRead(0x126Cu), Bad, First);

  // ---- 缓存写法：20 笔各自写进去的整字与提交之后的 19 项读回 ----
  ShadowReset();
  ShadowSet(0x1200u, 0x00000001u);
  ShadowSet(0x126Cu, 0x000000D4u);
  ShadowApply(Plan.W, Plan.Writes, 1, Wrote);
  ShadowFrame();
  Check(Wrote[0] == 0x00000007u && Wrote[19] == 0x00004007u,
        "cached: pen 0 writes 0x%08X (format 3 on the live enable), pen 19 writes 0x%08X (format kept, rb swap set)",
        Wrote[0], Wrote[19]);
  Same = 0u;
  for (I = 0u; I < 19u; I++) {
    if (Wrote[I] == WroteOld[I]) {
      Same++;
    }
  }
  Check(Same == 19u && WroteOld[19] == 0x00004001u,
        "cached: pens 0..18 write the same words as the old write (%u of 19), only pen 19 differs (0x%08X before)",
        Same, WroteOld[19]);
  Bad = ShadowAfbcMismatch(&Plan, &First);
  Check(ShadowRead(0x1200u) == 0x00004007u && ((ShadowRead(0x1200u) >> 1) & 0x1Fu) == 3u &&
            (ShadowRead(0x1200u) & 0x4000u) != 0u && ShadowRead(0x126Cu) == 0x000000C8u && Bad == 0u,
        "cached, after cfg_done: win_ctrl0 0x%08X ([5:1] = 3 xrgb101010, bit14 = 1), afbcd_ctrl 0x%08X, "
        "%u read-back mismatches", ShadowRead(0x1200u), ShadowRead(0x126Cu), Bad);

  // ---- 回到 8 位 AFBC（格式 21）：缓存写法回到开发板 8 位桌面的读数 0x00000001 / 0x000000D4 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Sdr);
  ShadowApply(Sdr.W, Sdr.Writes, 0, NULL);
  Check(R == RKG_DISP_MPO_CL_OK && gShadowPend[0x1200u / 4u] == 0x00000007u,
        "back to format 21 with the old write: win_ctrl0 would be 0x%08X (format code 3 left behind)",
        gShadowPend[0x1200u / 4u]);
  memcpy(gShadowPend, gShadowLive, sizeof(gShadowPend));
  ShadowApply(Sdr.W, Sdr.Writes, 1, NULL);
  ShadowFrame();
  Bad = ShadowAfbcMismatch(&Sdr, &First);
  Check(ShadowRead(0x1200u) == 0x00000001u && ShadowRead(0x126Cu) == 0x000000D4u && Bad == 0u,
        "back to format 21 cached: win_ctrl0 0x%08X, afbcd_ctrl 0x%08X (the 8-bit board reading), %u mismatches",
        ShadowRead(0x1200u), ShadowRead(0x126Cu), Bad);

  // ---- 从 10 位 AFBC 退回线性 13 笔（格式 21）：格式码与红蓝交换一起清 ----
  ShadowReset();
  ShadowSet(0x1200u, 0x00004007u);
  memset(&Lin, 0, sizeof(Lin));
  Lin.Window = RKG_DISP_WIN_CLUSTER1;
  Lin.Format = RKG_DISP_FMT_A8R8G8B8;
  Lin.YrgbId = 6u;
  Lin.UvId = 7u;
  Lin.Pitch = 7680u;
  Lin.ScreenW = 1920u;
  Lin.ScreenH = 1080u;
  Lin.SrcRight = 1920;
  Lin.SrcBottom = 1080;
  Lin.DstRight = 1920;
  Lin.DstBottom = 1080;
  Lin.Pa = 0xdf409000ull;
  Lin.SysStatus0 = 0x00001002u;
  R = RkgDispCalcMpoClusterOpenWrites(&Lin, &LPlan);
  ShadowApply(LPlan.W, LPlan.Writes, 1, NULL);
  ShadowFrame();
  Check(R == RKG_DISP_MPO_CL_OK && LPlan.Writes == 13u && ShadowRead(0x1200u) == 0x00000001u,
        "10-bit afbc to the 13-pen linear table cached: win_ctrl0 0x%08X", ShadowRead(0x1200u));

  // ---- 缓存的读改写本身：写后、提交之前读改写取到新值；区间外（易失）的寄存器不进缓存 ----
  ShadowReset();
  ShadowSet(0x1200u, 0x00000001u);
  One[0].Off = 0x1200u;
  One[0].Mask = 0x3Eu;
  One[0].Val = 0x06u;
  One[1].Off = 0x1210u;
  One[1].Mask = RKG_DISP_LAYER_ANY;
  One[1].Val = 0xdf409000u;
  One[2].Off = 0x1200u;
  One[2].Mask = 0u;                                // 掩码 0：写回底值
  One[2].Val = 0xFFFFFFFFu;
  ShadowApply(One, 3u, 1, Wrote);
  Check(ShadowRead(0x1200u) == 0x00000001u && Wrote[0] == 0x00000007u && Wrote[1] == 0xdf409000u &&
            Wrote[2] == 0x00000007u,
        "cache: before cfg_done the live win_ctrl0 is still 0x%08X, a mask-0 pen after the format pen writes 0x%08X",
        ShadowRead(0x1200u), Wrote[2]);
  Check(RkgDispCalcVop2CacheSlot(0x0000u) == RKG_DISP_VOP2_CACHE_NONE &&
            RkgDispCalcVop2CacheSlot(0x0600u) == RKG_DISP_VOP2_CACHE_NONE &&
            RkgDispCalcVop2CacheSlot(0x0BFCu) == RKG_DISP_VOP2_CACHE_NONE &&
            RkgDispCalcVop2CacheSlot(0x2400u) == RKG_DISP_VOP2_CACHE_NONE &&
            RkgDispCalcVop2CacheSlot(0x1202u) == RKG_DISP_VOP2_CACHE_NONE &&
            RkgDispCalcVop2CacheSlot(0x0C00u) == 0u && RkgDispCalcVop2CacheSlot(0x23FCu) == 0x5FFu,
        "cache range: cfg_done 0x000, ovl_ctrl 0x600, 0xbfc, 0x2400 and an unaligned offset stay uncached; 0xc00 is "
        "slot 0, 0x23fc is slot 0x5ff");
  Check(RkgDispCalcVop2CacheHit(0u, &First) == 0u && RkgDispCalcVop2CacheHit(RkgDispCalcVop2CacheEntry(0u), &First) == 1u &&
            First == 0u && RkgDispCalcVop2Masked(0x12345678u, RKG_DISP_LAYER_ANY, 0xABCDu) == 0xABCDu,
        "cache entry: an empty slot misses, a recorded 0 hits with value 0; a full-word pen ignores the base");
}

void
TestMpoClusterAfbc (void)
{
  RKG_DISP_MPO_CL_IN       Lin;
  RKG_DISP_MPO_CL_PLAN     LPlan;
  RKG_DISP_MPO_CL_AFBC_IN  In;
  RKG_DISP_MPO_CL_AFBC_PLAN Plan;
  RKG_DISP_MPO_CL_AFBC_PLAN Ref21;                 // 格式 21 那一张（逐笔核对过），其余格式只比有差异的三笔
  RKG_DISP_WRITE_WHY       Why;
  uint32_t                 R;
  // 与格式有关的三笔：格式码（0）、AFBCD_CTRL（17）、使能笔上的 RB 交换（19）
  const uint32_t           FmtPens = (1u << 0) | (1u << 17) | (1u << 19);

  Section("DSP-MPO-AFBC cluster afbc");

  // ---- CLUSTER1 格式 21（A8R8G8B8）1:1：20 笔的偏移逐笔核对 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.Writes == RKG_DISP_MPO_CL_AFBC_WRITES,
        "afbc cluster1 1920x1080: ok, %u writes", Plan.Writes);
  Check(Plan.W[0].Off == 0x1200u && Plan.W[1].Off == 0x1204u && Plan.W[2].Off == 0x1208u &&
            Plan.W[3].Off == 0x1210u && Plan.W[4].Off == 0x1218u && Plan.W[5].Off == 0x1220u &&
            Plan.W[6].Off == 0x1224u && Plan.W[7].Off == 0x1228u && Plan.W[8].Off == 0x1230u &&
            Plan.W[9].Off == 0x123Cu && Plan.W[10].Off == 0x1250u && Plan.W[11].Off == 0x1254u &&
            Plan.W[12].Off == 0x1258u && Plan.W[13].Off == 0x125Cu && Plan.W[14].Off == 0x1260u &&
            Plan.W[15].Off == 0x1264u && Plan.W[16].Off == 0x1268u && Plan.W[17].Off == 0x126Cu &&
            Plan.W[18].Off == 0x1300u && Plan.W[19].Off == 0x1200u,
        "write order: ctrl0 fmt, ctrl1, ctrl2, mst, vir, act, dsp_info, dsp_st, scl_factor, transform, "
        "output_ctrl, rotate, hdr_ptr, vir_width, pic_size, pic_offset, dsp_offset, afbcd_ctrl, cluster_ctrl, "
        "ctrl0 en");
  // 最后两笔仍是使能笔（CLUSTER_CTRL 再 WIN_CTRL0 的 bit0），与线性表同一套做法
  Check(Plan.W[Plan.Writes - 2u].Off == 0x1300u && Plan.W[Plan.Writes - 2u].Mask == RKG_DISP_MPO_CL_CTRL_MASK &&
            Plan.W[Plan.Writes - 1u].Off == 0x1200u &&
            Plan.W[Plan.Writes - 1u].Mask == (RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_RB_SWAP_MASK),
        "the last two pens are the enables: cluster_ctrl @0x%04X then ctrl0 win_en @0x%04X",
        Plan.W[Plan.Writes - 2u].Off, Plan.W[Plan.Writes - 1u].Off);
  Check(Plan.W[0].Mask == RKG_DISP_MPO_CL_FMT_MASK && Plan.W[0].Val == 0u && Plan.FormatCode == 0u,
        "win_ctrl0 format write: mask 0x%04X value 0x%08X (argb8888)", Plan.W[0].Mask, Plan.W[0].Val);
  Check(Plan.W[3].Val == 0xdf409000u && Plan.W[12].Val == 0xdf409000u && Plan.Mst == 0xdf409000u,
        "yrgb_mst and afbcd_hdr_ptr both 0x%08X (the superblock header and the data start at the same place)",
        Plan.W[12].Val);
  Check(Plan.W[4].Mask == RKG_DISP_MPO_CL_VIR_MASK && Plan.W[4].Val == 0x780u,
        "win_vir (mask 0x%04X) 0x%X = Wb 120 x 16, the afbc header row stride in 32-bit words", Plan.W[4].Mask,
        Plan.W[4].Val);
  Check(Plan.W[10].Mask == 0x10u && Plan.W[10].Val == 0x10u,
        "afbcd_output_ctrl @0x1250: bit4 set (gating disabled on rk3588)");
  Check(Plan.W[11].Mask == 0xFu && Plan.W[11].Val == 0u, "afbcd_rotate_mode @0x1254: 0 (no rotation, no flip)");
  Check(Plan.W[13].Mask == 0xFFFFFFFFu && Plan.VirWidth == 0x00780780u,
        "afbcd_vir_width 0x%08X: [31:16] Wb 0x%X, [15:0] 1920", Plan.VirWidth, Plan.TileW);
  Check(Plan.W[14].Val == 0x0437077Fu && Plan.W[14].Val == Plan.W[5].Val,
        "afbcd_pic_size 0x%08X = (1080-1) << 16 | (1920-1), the same word as act_info", Plan.W[14].Val);
  Check(Plan.W[15].Val == 0u && Plan.W[15].Mask == RKG_DISP_LAYER_ANY,
        "afbcd_pic_offset 0 (the source rect starts at (0,0))");
  Check(Plan.W[16].Val == 0u, "afbcd_dsp_offset 0 (the destination starts at (0,0))");
  Check(Plan.W[17].Mask == RKG_DISP_MPO_CL_AFBC_CTRL_MASK && Plan.W[17].Val == 0xD4u,
        "afbcd_ctrl @0x126C: mask 0x%04X value 0x%02X (format 5 | ytr 0x10, shifted, half block bit7)",
        Plan.W[17].Mask, Plan.W[17].Val);
  Check(Plan.W[18].Val == 0x0003u, "cluster_ctrl 0x%04X: enable 1, afbc 1, bus bit13 0 (cluster1 on bus 0)",
        Plan.W[18].Val);
  Check(Plan.W[19].Mask == 0x4001u && Plan.W[19].Val == 0x0001u,
        "win_ctrl0 enable last: mask 0x%04X value 0x%04X (no rb swap for 21)", Plan.W[19].Mask, Plan.W[19].Val);
  Ref21 = Plan;                                    // 后面几种格式与这一张逐笔比，只允许格式相关的三笔不同

  // ---- CLUSTER0（目标 2 的桌面窗口）：同一张表、同一组入参，只有窗口块的偏移差一个块 ----
  // 真实输入：SYS_STATUS0 = 0x00001002（板上读数，bit8 = 0 表示 CLUSTER0 的父域上电）；读通道号取表的
  // 2/3（与 CLUSTER1 取同一对，隔离出簇相关的差别）；几何与地址与上面 CLUSTER1 那一张相同。
  {
    RKG_DISP_MPO_CL_AFBC_IN   C0;
    RKG_DISP_MPO_CL_AFBC_IN   C1;
    RKG_DISP_MPO_CL_AFBC_PLAN P0;
    RKG_DISP_MPO_CL_AFBC_PLAN P1;
    uint32_t                  I;
    uint32_t                  Shift = 0u;
    uint32_t                  Diff = 0u;

    ClAfbcBase(&C0, RKG_DISP_WIN_CLUSTER0);
    C0.YrgbId = 2u;
    C0.UvId = 3u;
    R = RkgDispCalcMpoClusterAfbcWrites(&C0, &P0);
    Check(R == RKG_DISP_MPO_CL_OK && P0.Writes == RKG_DISP_MPO_CL_AFBC_WRITES && P0.W[0].Off == 0x1000u &&
              P0.W[17].Off == 0x106Cu && P0.W[18].Off == 0x1100u && P0.W[19].Off == 0x1000u &&
              P0.W[2].Val == 0x62u && P0.W[17].Val == 0xD4u && P0.W[18].Val == 0x0003u,
          "cluster0 afbc 1920x1080: %u pens, ctrl2 0x%02X (yrgb 2, uv 3), afbcd_ctrl 0x%02X at 0x106C, "
          "cluster_ctrl 0x%04X at 0x1100 (bus bit13 0)", P0.Writes, P0.W[2].Val, P0.W[17].Val, P0.W[18].Val);
    // 与 CLUSTER1 同参数逐笔比：掩码与值逐笔相同，偏移每笔差 0x200（0x1200 块 → 0x1000 块）。
    ClAfbcBase(&C1, RKG_DISP_WIN_CLUSTER1);
    C1.YrgbId = 2u;
    C1.UvId = 3u;
    R = RkgDispCalcMpoClusterAfbcWrites(&C1, &P1);
    Check(R == RKG_DISP_MPO_CL_OK && P0.Writes == P1.Writes, "cluster0 and cluster1 afbc: %u pens each", P0.Writes);
    for (I = 0u; I < P0.Writes && I < P1.Writes; I++) {
      if (P0.W[I].Off + 0x200u != P1.W[I].Off) {
        Shift++;
      }
      if (P0.W[I].Mask != P1.W[I].Mask || P0.W[I].Val != P1.W[I].Val) {
        Diff++;
      }
    }
    Check(Shift == 0u && Diff == 0u,
          "cluster0 afbc is pen-for-pen the cluster1 table: masks and values all equal (%u differ), every offset "
          "0x200 lower (%u off)", Diff, Shift);
    // 父域：SYS_STATUS0 的 bit8 置 1（板上读数 0x00001102 再加 CLUSTER1 的域位）时不写，原因是本域。
    C0.SysStatus0 = 0x00001102u;
    R = RkgDispCalcMpoClusterAfbcWrites(&C0, &P0);
    Check(R == RKG_DISP_MPO_CL_REJ_POWER && P0.Writes == 0u && P0.Power == RKG_DISP_MPO_CL_PD_SELF,
          "cluster0 with sys_status0 0x%08X (bit8 set): rejected with no writes, reason %s", C0.SysStatus0,
          RkgDispCalcMpoClPowerName(P0.Power));
  }

  // ---- 分配 1920×1080、源 (0,0)-(1280,720)、目标整幅：按裁剪后的源尺寸与 1.5 倍缩放写表 ----
  // 超块列数按源宽算（1280 ÷ 16 = 80），头表行距与 WIN_VIR 仍按分配宽算（1920）。
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.YrgbId = 2u;
  In.UvId = 3u;
  In.SrcW = 1280u;
  In.SrcH = 720u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.PicOffset == 0u && Plan.W[15].Val == 0u &&
            Plan.PicSize == 0x02CF04FFu && Plan.ActInfo == 0x02CF04FFu && Plan.W[14].Val == 0x02CF04FFu,
        "AFBC 1280x720 crop in a 1920x1080 allocation: pic_offset 0, pic_size and act_info 0x%08X",
        Plan.PicSize);
  Check(Plan.VirWidth == 0x00500780u && Plan.TileW == 80u && Plan.W[13].Val == 0x00500780u &&
            Plan.Vir == 0x780u && Plan.Mst == 0xdf409000u && Plan.W[12].Val == 0xdf409000u,
        "the cropped scan keeps the allocation header stride: vir_width 0x%08X (80 tiles of the source, 1920 pixels "
        "of the allocation), header 0x%08X", Plan.VirWidth, Plan.W[12].Val);
  Check(Plan.SclFactor == 0xAA96AA9Fu && Plan.Ctrl1 == 0x5000u && Plan.W[8].Val == 0xAA96AA9Fu,
        "1280x720 to 1920x1080 is 1.5x on both axes: scl_factor 0x%08X, ctrl1 0x%04X",
        Plan.SclFactor, Plan.Ctrl1);

  // ---- 非零起点 (64,32)-(1344,752)，1:1：PIC_OFFSET = x | (y << 16)，块内偏移为 0，超块列数按源宽 ----
  In.SrcLeft = 64;
  In.SrcTop = 32;
  In.SrcW = 1280u;
  In.SrcH = 720u;
  In.DstRight = 1280;
  In.DstBottom = 720;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.PicOffset == 0x00200040u && Plan.W[15].Val == 0x00200040u &&
            Plan.W[15].Off == 0x1464u && Plan.PicSize == 0x02CF04FFu && Plan.ActInfo == 0x02CF04FFu &&
            Plan.SclFactor == 0u && Plan.Ctrl1 == 0u,
        "AFBC source (64,32)-(1344,752): pic_offset 0x%08X, pic_size 0x%08X, no scaling",
        Plan.PicOffset, Plan.PicSize);
  Check(Plan.VirWidth == 0x00500780u && Plan.TileW == 80u && Plan.Mst == 0xdf409000u &&
            Plan.W[12].Val == 0xdf409000u && Plan.W[9].Val == 0u && Plan.TransformOffset == 0u,
        "the aligned non-zero origin needs no transform offset and keeps the allocation header stride");

  // ---- 源矩形只要求在分配之内：右下不落在超块边界也放行，超块列数按源宽加块内偏移算 ----
  // 第一组的源矩形取自开发板实测：第一个口层 0、窗口 CLUSTER2 的源是 1920×1080；分配高没有实测值，按超块 16 对齐
  // 推定为 1088。
  // 其余几组的取值按厂商内核的算式（AFBCD_VIR_WIDTH 的超块列数与两个块内偏移）代入算出。
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.YrgbId = 2u;
  In.UvId = 3u;
  In.BufH = 1088u;                                 // 源 1080 行（开发板实测），分配高按超块 16 对齐推定为 1088
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.PicSize == 0x0437077Fu && Plan.PicOffset == 0u &&
            Plan.TransformOffset == 0u && Plan.TileW == 120u && Plan.VirWidth == 0x00780780u,
        "board: source 1920x1080 in a 1920x1088 allocation: ok (%s), pic_size 0x%08X, %u tiles, vir_width 0x%08X",
        RkgDispCalcMpoClName(R), Plan.PicSize, Plan.TileW, Plan.VirWidth);
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.YrgbId = 2u;
  In.UvId = 3u;
  In.BufH = 1088u;
  In.SrcLeft = 8;
  In.SrcTop = 4;
  In.SrcW = 1000u;
  In.SrcH = 500u;
  In.DstRight = 1000;
  In.DstBottom = 500;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.PicSize == 0x01F303E7u && Plan.PicOffset == 0x00040008u &&
            Plan.TransformOffset == 0x00040008u && Plan.W[15].Val == 0x00040008u && Plan.W[9].Val == 0x00040008u &&
            Plan.TileW == 63u && Plan.VirWidth == 0x003F0780u && Plan.Vir == 0x780u,
        "source (8,4)-(1008,504) of a 1920x1088 allocation: pic_offset 0x%08X, transform 0x%08X, %u tiles, "
        "vir_width 0x%08X (header stride still 1920)", Plan.PicOffset, Plan.TransformOffset, Plan.TileW,
        Plan.VirWidth);
  In.SrcLeft = 24;
  In.SrcTop = 20;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.PicOffset == 0x00140018u && Plan.TransformOffset == 0x00040008u &&
            Plan.TileW == 63u && Plan.VirWidth == 0x003F0780u,
        "source (24,20)-(1024,520) of the same allocation: pic_offset 0x%08X, transform 0x%08X (block offsets "
        "8 and 4), %u tiles", Plan.PicOffset, Plan.TransformOffset, Plan.TileW);
  // 叠加缓冲的源取自开发板实测的 -mpo 窗口 960×540，分配高按超块 16 对齐推定为 544
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.BufW = 960u;
  In.BufH = 544u;
  In.SrcW = 960u;
  In.SrcH = 540u;
  In.ScreenW = 960u;
  In.ScreenH = 544u;
  In.DstRight = 960;
  In.DstBottom = 540;
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.PicSize == 0x021B03BFu && Plan.TileW == 60u &&
            Plan.VirWidth == 0x003C03C0u && Plan.Vir == 0x3C0u && Plan.TransformOffset == 0u,
        "source 960x540 in a 960x544 allocation: ok (%s), pic_size 0x%08X, %u tiles, vir_width 0x%08X",
        RkgDispCalcMpoClName(R), Plan.PicSize, Plan.TileW, Plan.VirWidth);
  // 隔行取时顶边按取行步长对齐（TRM 的 Cluster 约束第 9、10 条）：隔 3 行取要 4 的倍数、隔 1 行取要 2 的倍数
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.BufW = 960u;
  In.BufH = 544u;
  In.SrcTop = 6;
  In.SrcW = 960u;
  In.SrcH = 520u;
  In.ScreenW = 960u;
  In.ScreenH = 544u;
  In.DstRight = 960;
  In.DstBottom = 130;
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.Skip = RKG_DISP_SCALE_SKIP_4;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, NULL, &In, &Why);
  Check(R == RKG_DISP_MPO_CL_REJ_LAYOUT && Plan.Writes == 0u && Why.Field != NULL &&
            strcmp(Why.Field, "afbc source top") == 0 && Why.Value == 6u,
        "every fourth line skipped with the source top at 6: rejected (%s), field %s value %llu",
        RkgDispCalcMpoClName(R), (Why.Field != NULL) ? Why.Field : "-", (unsigned long long)Why.Value);
  In.Skip = RKG_DISP_SCALE_SKIP_2;
  In.DstBottom = 260;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.TileW == 60u && Plan.PicOffset == 0x00060000u &&
            Plan.TransformOffset == 0x00060000u && Plan.Ctrl1 == RKG_DISP_MPO_CL_CTRL1_GT2,
        "every second line skipped with the source top at 6 (a multiple of 2): ok (%s), pic_offset 0x%08X, "
        "transform 0x%08X, ctrl1 0x%08X", RkgDispCalcMpoClName(R), Plan.PicOffset, Plan.TransformOffset,
        Plan.Ctrl1);

  // ---- 再回到整幅：包括保留位与读回表在内，与改动前逐项核过的整幅计划逐字相同 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && memcmp(&Plan, &Ref21, sizeof(Plan)) == 0 &&
            ClAfbcPensDiffer(&Plan, &Ref21, 0u) == 0u,
        "whole-allocation AFBC input reproduces the original plan byte for byte");

  // ---- 格式 32（A8B8G8R8）：同一张表，RB 交换位置 1 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.Format = RKG_DISP_MPO_FMT_A8B8G8R8;
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.W[0].Val == 0u && Plan.W[19].Val == 0x4001u &&
            Plan.W[17].Val == 0xD4u &&
            ClAfbcPensDiffer(&Plan, &Ref21, FmtPens) == 0u,
        "format 32: format code 0 with rb swap (ctrl0 enable pen 0x%04X, afbcd_ctrl 0x%02X), the other 17 pens "
        "are pen-for-pen the same as format 21", Plan.W[19].Val, Plan.W[17].Val);
  // ---- 格式 31（A2B10G10R10）：线性格式码 3、RB 交换 1、AFBC 格式码 ARGB2101010 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.Format = RKG_DISP_MPO_FMT_A2B10G10R10;
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.W[0].Val == 0x6u && Plan.FormatCode == 3u && Plan.W[19].Val == 0x4001u &&
            Plan.W[17].Val == 0xC8u && Plan.AfbcCode == 0x12u &&
            ClAfbcPensDiffer(&Plan, &Ref21, FmtPens) == 0u,
        "format 31: format code 3 (xrgb101010), rb swap set, afbcd_ctrl 0x%02X (10-bit argb2101010 | ytr), "
        "the other 17 pens are pen-for-pen the same as format 21", Plan.W[17].Val);
  // ---- 格式 35（A2R10G10B10）：10 位但不交换红蓝；只来自内核自建的线性分配，本表算得出、放行与否归翻页与核对的判据 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.Format = RKG_DISP_MPO_FMT_A2R10G10B10;
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.W[0].Val == 0x6u && Plan.FormatCode == 3u && Plan.W[19].Val == 0x0001u &&
            Plan.W[17].Val == 0xC8u &&
            ClAfbcPensDiffer(&Plan, &Ref21, FmtPens) == 0u,
        "format 35: format code 3 without rb swap (pen 0x%04X), afbcd_ctrl 0x%02X, the other 17 pens are "
        "pen-for-pen the same as format 21", Plan.W[19].Val, Plan.W[17].Val);

  // ---- 3840×2160：超块列数 240，VIR_WIDTH 与 PIC_SIZE 跟着变 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.BufW = 3840u;
  In.BufH = 2160u;
  In.SrcW = 3840u;
  In.SrcH = 2160u;
  In.ScreenW = 3840u;
  In.ScreenH = 2160u;
  In.DstRight = 3840;
  In.DstBottom = 2160;
  In.YrgbId = 2u;
  In.UvId = 3u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.TileW == 240u && Plan.W[13].Val == 0x00F00F00u &&
            Plan.W[14].Val == 0x086F0EFFu && Plan.W[4].Val == 0xF00u && Plan.W[18].Val == 0x2003u,
        "3840x2160 on cluster2: vir_width 0x%08X, pic_size 0x%08X, vir 0x%X, cluster_ctrl 0x%04X",
        Plan.W[13].Val, Plan.W[14].Val, Plan.W[4].Val, Plan.W[18].Val);

  // ---- 目标矩形不在原点：DSP_ST 与 AFBCD_DSP_OFFSET 同值 ----
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.BufW = 320u;
  In.BufH = 240u;
  In.SrcW = 320u;
  In.SrcH = 240u;
  In.DstLeft = 100;
  In.DstTop = 50;
  In.DstRight = 420;
  In.DstBottom = 290;
  In.Pa = 0xdec20000ull;
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.W[7].Val == 0x00320064u && Plan.W[16].Val == 0x00320064u &&
            Plan.W[5].Val == 0x00EF013Fu && Plan.TileW == 20u && Plan.W[13].Val == 0x00140140u,
        "320x240 at (100,50) on cluster3: dsp_st and dsp_offset 0x%08X, act_info 0x%08X, vir_width 0x%08X",
        Plan.W[7].Val, Plan.W[5].Val, Plan.W[13].Val);

  // ---- 与线性表的共同字段逐项相同：同一几何、同一个地址，两张表算出来的几何与地址一致 ----
  memset(&Lin, 0, sizeof(Lin));
  Lin.Window = RKG_DISP_WIN_CLUSTER1;
  Lin.Format = RKG_DISP_FMT_A8R8G8B8;
  Lin.YrgbId = 6u;
  Lin.UvId = 7u;
  Lin.Pitch = 7680u;                               // AFBC 的行距 = Wb × 64 = 120 × 64
  Lin.ScreenW = 1920u;
  Lin.ScreenH = 1080u;
  Lin.SrcRight = 1920;
  Lin.SrcBottom = 1080;
  Lin.DstRight = 1920;
  Lin.DstBottom = 1080;
  Lin.Pa = 0xdf409000ull;
  Lin.SysStatus0 = 0x00001002u;
  R = RkgDispCalcMpoClusterOpenWrites(&Lin, &LPlan);
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = (R == RKG_DISP_MPO_CL_OK) ? RkgDispCalcMpoClusterAfbcWrites(&In, &Plan) : R;
  Check(R == RKG_DISP_MPO_CL_OK && Plan.Mst == LPlan.Mst && Plan.Vir == LPlan.Vir &&
            Plan.ActInfo == LPlan.ActInfo && Plan.DspInfo == LPlan.DspInfo && Plan.DspSt == LPlan.DspSt &&
            Plan.SclFactor == LPlan.SclFactor && Plan.Ctrl1 == LPlan.Ctrl1 && Plan.Ctrl2 == LPlan.Ctrl2 &&
            Plan.FormatCode == LPlan.FormatCode,
        "the two tables agree on geometry, address and read channel ids: vir 0x%X, act_info 0x%08X, ctrl2 0x%02X",
        Plan.Vir, Plan.ActInfo, Plan.Ctrl2);
  // 只有两类字段被换写：CLUSTER_CTRL 的 AFBC 位与 AFBCD_CTRL 的格式码（线性是 0x80、AFBC 是 0xD4）
  Check((LPlan.W[11].Val & RKG_DISP_MPO_CL_AFBC_ENABLE) == 0u &&
            (Plan.W[18].Val & RKG_DISP_MPO_CL_AFBC_ENABLE) != 0u && LPlan.W[10].Val == 0x80u &&
            Plan.W[17].Val == 0xD4u,
        "linear to afbc: cluster_ctrl gains bit1 (0x%04X to 0x%04X), afbcd_ctrl gains the format code (0x%02X to 0x%02X)",
        LPlan.W[11].Val, Plan.W[18].Val, LPlan.W[10].Val, Plan.W[17].Val);

  // ---- 拒绝：源矩形越出分配、格式、窗口、电源、目标出屏、缩放、地址、隔行取的顶边、空指针 ----
  // 源右 1912 落在分配之内、右边界不在超块边界：按参考实现放行，超块列数按源宽算（⌈1912 ÷ 16⌉ = 120）
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.SrcW = 1912u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.TileW == 120u && Plan.VirWidth == 0x00780780u && Plan.Writes == 20u,
        "cropped source right 1912 inside the allocation: ok (%s), %u tiles, vir_width 0x%08X",
        RkgDispCalcMpoClName(R), Plan.TileW, Plan.VirWidth);
  // 源右越出分配：拒，原因写出源右与分配右
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.SrcLeft = 16;                                 // 右边界 1936 越过分配的 1920
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  RkgDispCalcMpoClWhy(R, NULL, &In, &Why);
  Check(R == RKG_DISP_MPO_CL_REJ_LAYOUT && Plan.Writes == 0u && Why.Field != NULL &&
            strcmp(Why.Field, "afbc source right") == 0 && Why.Value == 1936u && Why.Limit == 1920u,
        "source right 1936 past a 1920 allocation: rejected (%s), field %s value %llu, edge %llu",
        RkgDispCalcMpoClName(R), (Why.Field != NULL) ? Why.Field : "-", (unsigned long long)Why.Value,
        (unsigned long long)Why.Limit);
  // 源左 60 不在超块边界：放行，块内横向偏移由 TRANSFORM_OFFSET 表达（60 ÷ 16 的余数 12），
  // 超块列数 = ⌈(960 + 12) ÷ 16⌉ = 61
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.SrcLeft = 60;
  In.SrcW = 960u;
  In.SrcH = 540u;
  In.DstRight = 960;
  In.DstBottom = 540;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_OK && Plan.PicOffset == 0x0000003Cu && Plan.TransformOffset == 0x0000000Cu &&
            Plan.W[9].Val == 0x0000000Cu && Plan.TileW == 61u && Plan.VirWidth == 0x003D0780u &&
            Plan.Writes == 20u,
        "AFBC source left 60: ok (%s), pic_offset 0x%08X, transform offset 0x%08X (block offset 12), %u tiles, "
        "vir_width 0x%08X", RkgDispCalcMpoClName(R), Plan.PicOffset, Plan.TransformOffset, Plan.TileW,
        Plan.VirWidth);
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER3);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.Format = 0u;                                  // D3DDDIFMT_UNKNOWN
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_FORMAT, "format 0: rejected (%s)", RkgDispCalcMpoClName(R));
  ClAfbcBase(&In, RKG_DISP_WIN_ESMART2);
  In.YrgbId = 6u;
  In.UvId = 7u;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_WINDOW, "esmart2 has no afbc decoder: rejected (%s)", RkgDispCalcMpoClName(R));
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER2);
  In.YrgbId = 2u;
  In.UvId = 3u;
  In.SysStatus0 = 0x00001402u;                     // bit10 置 1：CLUSTER2 的域关着
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_POWER && Plan.Power == RKG_DISP_MPO_CL_PD_SELF,
        "cluster2 with bit10 set: rejected (%s)", RkgDispCalcMpoClPowerName(Plan.Power));
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.DstRight = 2000;
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_OUT, "destination 2000 wide on a 1920 mode: rejected (%s)",
        RkgDispCalcMpoClName(R));
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.SrcW = 100u;
  In.BufW = 100u;
  In.BufH = 100u;
  In.SrcH = 100u;
  In.DstRight = 401;
  In.DstBottom = 401;                              // 4.01 倍，超出 4 倍上限
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_SCALE, "4.01x stretch: rejected (%s)", RkgDispCalcMpoClName(R));
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.YrgbId = 6u;
  In.UvId = 7u;
  In.Pa = 0xdf409800ull;                           // 不是页对齐
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_PA, "address not 4 KiB aligned: rejected (%s)", RkgDispCalcMpoClName(R));
  ClAfbcBase(&In, RKG_DISP_WIN_CLUSTER1);
  In.UvId = 6u;                                    // 两个读通道号相同
  R = RkgDispCalcMpoClusterAfbcWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_CL_REJ_IDS, "yrgb and uv both 6: rejected (%s)", RkgDispCalcMpoClName(R));
  Check(RkgDispCalcMpoClusterAfbcWrites(NULL, &Plan) == RKG_DISP_MPO_CL_REJ_PARAM &&
            RkgDispCalcMpoClusterAfbcWrites(&In, NULL) == RKG_DISP_MPO_CL_REJ_PARAM,
        "null input or output: bad parameter");

  // ---- 一次提交的容量：桌面 1 + 桌面混合器 4 + 两个 AFBC 的 Cluster 各（20 + 混合器 4 + Cluster 混合级 4）= 61 ----
  Check(RKG_DISP_MPO_FLIP_WRITES == 1u + RKG_DISP_MPO_MIX_COUNT +
                                        2u * (RKG_DISP_MPO_CL_AFBC_WRITES + 2u * RKG_DISP_MPO_MIX_COUNT),
        "one submit holds a desktop pen, the desktop mixer and two afbc cluster overlays: %u pens",
        (unsigned)RKG_DISP_MPO_FLIP_WRITES);

  // ---- 写表的执行：影子寄存器下同一寄存器写两笔 ----
  TestMpoClusterAfbcShadow();
}

// =====================================================================================================================
// DSP-MPO-AFBC flip afbc overlay：叠加平面按分配的布局选写表
// =====================================================================================================================
// 输入取板上实测的叠加平面：CLUSTER3 窗口、格式 21、源 0,0,960,540、目标 480,270,1440,810、读通道号 6/7、段 2 的
// 0xd87d1000、行距 3840（= 960 × 4 = 60 × 64，线性与 AFBC 两种布局同值）；桌面 1920×1080、SYS_STATUS0 的板上读数
// 0x00001002 [板上: docs/display/mpo/caps-check/testing.md 的扩展桌面那两次核对；M13 的同一组读数]。
// 基准输入按整幅分配填写；裁剪用例只改源矩形、目标矩形与分配宽高，核对翻页清单是否跟着变。
static void
FlipAfbcBase (RKG_DISP_MPO_POOL_IN *PoolIn, RKG_DISP_MPO_FLIP_IN *In)
{
  RKG_DISP_MPO_POOL Pool;

  FlipBase(PoolIn, In, RKG_DISP_PORT0, 0u, 0xdf409000ull);
  PoolIn->DeskWin = RKG_DISP_WIN_CLUSTER2;       // 第一个口接管之后的桌面窗口记录
  PoolIn->LayerSel = MPO_LS_P0_CL2;              // 换窗写定的层序：CLUSTER2 在槽 6
  RkgDispCalcMpoPool(PoolIn, &Pool);
  In->PoolPlanes = Pool.Planes;
  In->DeskWin = Pool.Desktop.Win;
  In->OverWin = Pool.Overlay.Win;                // CLUSTER3
  In->OverMixerOff = Pool.Overlay.MixerOff;      // 0x690
  In->Over.Window = Pool.Overlay.Win;
  In->Over.YrgbId = Pool.Overlay.YrgbId;         // 6/7
  In->Over.UvId = Pool.Overlay.UvId;
  In->Over.Pitch = 3840u;
  In->Over.SrcRight = 960;
  In->Over.SrcBottom = 540;
  In->Over.DstLeft = 480;
  In->Over.DstTop = 270;
  In->Over.DstRight = 1440;
  In->Over.DstBottom = 810;
  In->Over.Pa = 0xd87d1000ull;
  In->Over.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  In->Over.BufW = 960u;
  In->Over.BufH = 540u;
}

void
TestMpoFlipAfbc (void)
{
  RKG_DISP_MPO_POOL_IN PoolIn;
  RKG_DISP_MPO_FLIP_IN In;
  RKG_DISP_MPO_FLIP    Table;
  uint32_t             R;

  Section("DSP-MPO-AFBC flip afbc overlay");

  // ---- CLUSTER3 的 AFBC 表进清清单：20 笔窗口 + 4 笔混合器，桌面那一笔在最前 ----
  FlipAfbcBase(&PoolIn, &In);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK &&
            Table.Count == 1u + (RKG_DISP_MPO_CL_AFBC_WRITES + RKG_DISP_MPO_MIX_COUNT + RKG_DISP_MPO_MIX_COUNT) &&
            Table.OvIsCl[0] == 1u && Table.OvAfbc[0] == 1u && Table.OvMst[0] == 0xd87d1000u,
        "port 0 cluster3 overlay on an afbc allocation: ok, %u writes (1 + afbc 20 + mixer 4 + cluster mix 4), "
        "mst 0x%08X", Table.Count, Table.OvMst[0]);
  Check(Table.W[0].Off == 0x1410u && Table.W[1].Off == 0x1600u && Table.W[4].Off == 0x1610u &&
            Table.W[5].Off == 0x1618u && Table.W[14].Off == 0x165CU && Table.W[18].Off == 0x166Cu &&
            Table.W[19].Off == 0x1700u && Table.W[20].Off == 0x1600u,
        "the afbc pens ride in the same list: ctrl0 0x%04X, mst 0x%04X, vir 0x%04X, vir_width 0x%04X, "
        "afbcd_ctrl 0x%04X, cluster_ctrl 0x%04X", Table.W[1].Off, Table.W[4].Off, Table.W[5].Off, Table.W[14].Off,
        Table.W[18].Off, Table.W[19].Off);
  Check(Table.W[5].Mask == RKG_DISP_MPO_CL_VIR_MASK && Table.W[5].Val == 0x3C0u && Table.W[14].Val == 0x003C03C0u,
        "win_vir 0x%X and afbcd_vir_width 0x%08X: 960 wide is 60 superblocks (0x3C0 in 32-bit words)", Table.W[5].Val,
        Table.W[14].Val);
  Check(Table.W[6].Val == 0x021B03BFu && Table.W[15].Val == 0x021B03BFu,
        "act_info 0x%08X and afbcd_pic_size 0x%08X = (540-1) << 16 | (960-1)", Table.W[6].Val, Table.W[15].Val);
  Check(Table.W[8].Val == 0x010E01E0u && Table.W[17].Val == 0x010E01E0u,
        "dsp_st 0x%08X and afbcd_dsp_offset 0x%08X = the destination origin (480,270)", Table.W[8].Val,
        Table.W[17].Val);
  Check(Table.W[18].Mask == RKG_DISP_MPO_CL_AFBC_CTRL_MASK && Table.W[18].Val == 0xD4u && Table.W[19].Val == 0x2003u,
        "afbcd_ctrl 0x%02X (argb8888 | ytr, half block bit7), cluster_ctrl 0x%04X (enable, afbc, bus 1)",
        Table.W[18].Val, Table.W[19].Val);
  Check(Table.W[21].Off == 0x690u && Table.W[24].Off == 0x69Cu,
        "the mixer follows the window at 0x%04X..: the four pens are where the 13-pen table put them", Table.W[21].Off);

  // ---- Esmart 的叠加窗口遇到 AFBC 的分配：按现有的拒绝路径拒（零写入、整次拒绝），写清布局 ----
  FlipAfbcBase(&PoolIn, &In);
  In.OverWin = RKG_DISP_WIN_ESMART2;             // 池里层 2 的窗口，本表只按层 1 的窗口判
  In.Over2Win = 0u;
  In.Over.Window = RKG_DISP_WIN_ESMART2;         // 与池给的窗口一致，让布局这一条成为唯一的原因
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_AFBC && Table.Count == 0u && Table.Field == RKG_DISP_MPO_WF_LAYOUT &&
            Table.Value == (int32_t)RKG_DISP_MPO_LAYOUT_AFBC && Table.Plane == 1u &&
            strcmp(RkgDispCalcMpoFlipName(RKG_DISP_MPO_FL_AFBC), "unknown") != 0,
        "an afbc allocation on an esmart overlay window: rejected (%s), field %s value %d, %u writes",
        RkgDispCalcMpoFlipName(R), RkgDispCalcMpoWinFieldName(Table.Field), Table.Value, Table.Count);

  // ---- AFBC 的非零源左上进同一张翻页清单：PIC_OFFSET 写源起点，1:1 时缩放因子仍为 0 ----
  FlipAfbcBase(&PoolIn, &In);
  In.Over.SrcLeft = 192;
  In.Over.DstRight = 1248;                         // 源宽 768，目标也改为 768，保持 1:1
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 29u && Table.W[16].Val == 0x000000C0u &&
            Table.W[15].Val == 0x021B02FFu && Table.W[9].Val == 0u,
        "afbc source left 192: pic_offset 0x%08X, pic_size 0x%08X, no scaling", Table.W[16].Val,
        Table.W[15].Val);
  FlipAfbcBase(&PoolIn, &In);
  In.Over.SrcTop = 16;
  In.Over.DstBottom = 794;                         // 源高 524，目标也改为 524，保持 1:1
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.W[16].Val == 0x00100000u && Table.W[15].Val == 0x020B03BFu,
        "afbc source top 16: pic_offset 0x%08X, pic_size 0x%08X", Table.W[16].Val, Table.W[15].Val);
  // 分配大于源矩形：头表行距仍按分配算，超块列数按源矩形算，PIC_SIZE 按源矩形算。
  FlipAfbcBase(&PoolIn, &In);
  In.Over.BufW = 1920u;
  In.Over.BufH = 1080u;
  In.Over.SrcBottom = 512;
  In.Over.DstBottom = 782;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.W[14].Val == 0x003C0780u && Table.W[15].Val == 0x01FF03BFu &&
            Table.W[16].Val == 0u,
        "960x512 source in a 1920x1080 afbc allocation: 60 tiles of the source with the 1920 header stride 0x%08X, "
        "pic_size 0x%08X", Table.W[14].Val, Table.W[15].Val);
  // 非对齐起点放行：块内偏移写进 TRANSFORM_OFFSET（60 ÷ 16 的余数 12），超块列数按源宽加块内偏移算
  FlipAfbcBase(&PoolIn, &In);
  In.Over.SrcLeft = 60;
  In.Over.SrcRight = 960;
  In.Over.DstRight = 480 + 900;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.W[10].Val == 0x0000000Cu && Table.W[16].Val == 0x0000003Cu &&
            Table.W[14].Val == 0x003903C0u,
        "afbc source left 60: transform offset 0x%08X (block offset 12), pic_offset 0x%08X, 57 tiles with the "
        "960 header stride 0x%08X", Table.W[10].Val, Table.W[16].Val, Table.W[14].Val);

  // ---- AFBC 也不收翻转位（解码寄存器的旋转与翻转本表写 0）；电源位不过时拒 ----
  FlipAfbcBase(&PoolIn, &In);
  In.Over.FlipVertical = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_FLIP && Table.Count == 0u,
        "afbc plane with a vertical flip: field %s, no write", RkgDispCalcMpoWinFieldName(Table.Field));
  FlipAfbcBase(&PoolIn, &In);
  In.SysStatus0 = 0x00001802u;                   // 板上 0x00001002 的变体，只把 CLUSTER3 的电源位 bit11 置上
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_POWER &&
            Table.Value == RKG_DISP_MPO_CL_PD_SELF,
        "afbc plane with the cluster3 power bit set: field %s, power sub-result %d",
        RkgDispCalcMpoWinFieldName(Table.Field), Table.Value);

  // ---- 同一个窗口、线性布局仍走 13 笔那一张：布局是选表的唯一依据 ----
  FlipAfbcBase(&PoolIn, &In);
  In.Over.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 1u + (RKG_DISP_MPO_CL_WRITES + 2u * RKG_DISP_MPO_MIX_COUNT) &&
            Table.OvIsCl[0] == 1u && Table.OvAfbc[0] == 0u && Table.W[14].Off == 0x690u,
        "the same plane with a linear allocation: %u writes (1 + linear cluster 13 + mixer 4 + cluster mix 4), no afbc "
        "flag",
        Table.Count);

  // ---- 叠加窗口的 WIN_CTRL1 一笔总盖隔行取位 GT2/GT4：寄存器现值带着桌面一次缩小时置的 GT2（开发板实测 CLUSTER1 的
  //      读回 0x10000000），叠加写表读改写之后 GT 位清零。AFBC 与线性两张表各算一遍。 ----
  {
    static const uint32_t Layouts[2] = { RKG_DISP_MPO_LAYOUT_AFBC, RKG_DISP_MPO_LAYOUT_LINEAR };
    uint32_t              L;
    uint32_t              I;

    for (L = 0u; L < 2u; L++) {
      uint32_t Reg = 0x10000000u;                // CLUSTER3 WIN_CTRL1 的现值：GT2 留着
      uint32_t Pens = 0u;
      uint32_t Mask = 0u;

      FlipAfbcBase(&PoolIn, &In);
      In.Over.Layout = Layouts[L];
      R = RkgDispCalcMpoFlipTable(&In, &Table);
      for (I = 0u; I < Table.Count; I++) {
        if (Table.W[I].Off == 0x1604u) {
          Reg = (Reg & ~Table.W[I].Mask) | (Table.W[I].Val & Table.W[I].Mask);
          Mask |= Table.W[I].Mask;
          Pens++;
        }
      }
      Check(R == RKG_DISP_MPO_FL_OK && Pens == 1u && Mask == 0x3000F00Cu && Reg == 0u,
            "%s cluster3 overlay 1:1 over ctrl1 0x10000000 (gt2 left by the desktop): mask 0x%08X, ctrl1 after the "
            "write 0x%08X (gt2/gt4 cleared)",
            (L == 0u) ? "afbc" : "linear", Mask, Reg);
      // 带缩放的同一平面：缩放模式位照写，GT 位仍清零（叠加窗口不隔行取）。
      FlipAfbcBase(&PoolIn, &In);
      In.Over.Layout = Layouts[L];
      In.Over.DstLeft = 0;
      In.Over.DstTop = 0;
      In.Over.DstRight = 1920;
      In.Over.DstBottom = 1080;
      Reg = 0x10000000u;
      R = RkgDispCalcMpoFlipTable(&In, &Table);
      for (I = 0u; I < Table.Count; I++) {
        if (Table.W[I].Off == 0x1604u) {
          Reg = (Reg & ~Table.W[I].Mask) | (Table.W[I].Val & Table.W[I].Mask);
        }
      }
      Check(R == RKG_DISP_MPO_FL_OK && Reg == 0x00005000u,
            "%s cluster3 overlay 960x540 -> 1920x1080 over ctrl1 0x10000000: ctrl1 0x%08X (both axes up, gt2/gt4 0)",
            (L == 0u) ? "afbc" : "linear", Reg);
    }
  }

  // ---- CLUSTER2 桌面的三平面：层 1 是 AFBC 的 CLUSTER3、层 2 是线性的 ESMART2（本口首槽，没有混合器），桌面混合器
  // 预乘 Alpha 排在最后：1 + (20 + 4 + 4) + 12 + 4 = 45 笔 ----
  FlipAfbcBase(&PoolIn, &In);
  In.Layer2 = 2u;
  In.Over2Win = RKG_DISP_WIN_ESMART2;
  In.Over2MixerOff = 0u;
  In.Over2 = In.Over;
  In.Over2.Window = RKG_DISP_WIN_ESMART2;
  In.Over2.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  In.Over2.YrgbId = 0x0Cu;                       // ESMART2 在池里的那一对号 0x0C/0x0D
  In.Over2.UvId = 0x0Du;
  In.Over2.Pitch = 3840u;
  In.PoolPlanes = 3u;
  In.MaxPlanes = 3u;
  In.DeskMixerOff = 0x6A0u;
  In.DeskBlend = RKG_DISP_MPO_BLEND_ALPHA;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 45u && Table.OvAfbc[0] == 1u && Table.OvAfbc[1] == 0u &&
            Table.W[29].Off == 0x1C34u && Table.W[41].Off == 0x6A0u && Table.W[41].Val == 0x00FF0124u,
        "layer 1 afbc cluster3, layer 2 linear esmart2, desktop mixer 0x6a0 last: %u writes", Table.Count);
  // 写清单的容量：两层都是 AFBC 的 Cluster 且都经混合器（层 2 的混合器偏移是设想值），加桌面混合器，正好装满
  In.Over2 = In.Over;
  In.Over2Win = RKG_DISP_WIN_CLUSTER2;
  In.Over2.Window = RKG_DISP_WIN_CLUSTER2;
  In.Over2.YrgbId = 0x02u;
  In.Over2.UvId = 0x03u;
  In.Over2MixerOff = 0x680u;                     // [设想] 让层 2 也经混合器，凑出最坏的笔数
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == RKG_DISP_MPO_FLIP_WRITES && Table.W[57].Off == 0x6A0u,
        "two afbc cluster overlays with mixers and the desktop mixer: %u writes, the whole table capacity",
        Table.Count);
  // 同一张满载清单再给一个要关的窗口（[设想] 池里只有两个叠加窗口，按池分派不会出现第三个）：关窗两笔占掉余量，
  // 桌面混合器之前装不下，整次拒绝、写清单 0 笔，不写出数组。Value 是需要的笔数 1 + 2 + 2 × 28 + 4 = 63。
  In.CloseWin[0] = RKG_DISP_WIN_ESMART3;
  In.CloseOn = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_FULL && Table.Result == RKG_DISP_MPO_FL_FULL && Table.Count == 0u &&
            Table.Value == 63 && Table.Layer == 0u && Table.Field == RKG_DISP_MPO_WF_NONE,
        "full table plus one window to close: rejected (%s), %u writes, %d writes needed",
        RkgDispCalcMpoFlipName(R), Table.Count, (int)Table.Value);
  // 两个要关的窗口：关窗四笔，同样停在桌面混合器之前，需要 1 + 4 + 2 × 28 + 4 = 65 笔。
  In.CloseWin[1] = RKG_DISP_WIN_ESMART1;
  In.CloseOn = 3u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_FULL && Table.Count == 0u && Table.Value == 65,
        "full table plus two windows to close: rejected (%s), %d writes needed", RkgDispCalcMpoFlipName(R),
        (int)Table.Value);

  // ---- 10 位（31）的 AFBC 分配：线性格式码 3、RB 交换置上、AFBC 格式码 ARGB2101010 ----
  FlipAfbcBase(&PoolIn, &In);
  In.Over.Format = RKG_DISP_MPO_FMT_A2B10G10R10;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.W[1].Val == 0x6u && Table.W[18].Val == 0xC8u && Table.W[20].Val == 0x4001u,
        "10-bit afbc overlay: ctrl0 format 0x%02X, afbcd_ctrl 0x%02X, enable pen 0x%04X (rb swap)", Table.W[1].Val,
        Table.W[18].Val, Table.W[20].Val);
  // 同一张清单在影子寄存器下执行（叠加窗口关着时 WIN_CTRL0 是 0）：只按读到的值读改写时使能笔把格式码改回 0，
  // 合并写法提交之后是 0x4007。
  ShadowReset();
  ShadowApply(Table.W, Table.Count, 0, NULL);
  ShadowFrame();
  R = ShadowRead(0x1600u);
  ShadowReset();
  ShadowApply(Table.W, Table.Count, 1, NULL);
  ShadowFrame();
  Check(R == 0x00004001u && ShadowRead(0x1600u) == 0x00004007u && ShadowRead(0x166Cu) == 0xC8u,
        "10-bit afbc overlay executed on shadow registers: cluster3 win_ctrl0 0x%08X with the old write, 0x%08X "
        "merged, afbcd_ctrl 0x%02X", R, ShadowRead(0x1600u), ShadowRead(0x166Cu));
}

// =====================================================================================================================
// DSP-MPO-AFBC desk layer：Cluster 桌面窗口的读通道号取同一张表
// =====================================================================================================================
// 两个口的 Cluster 桌面整张表、换窗与光标核对都从 RkgDispCalcMpoWinIds 取读通道号；表里的值取池表 [推断]。
void
TestMpoDeskLayer (void)
{
  Section("DSP-MPO-AFBC desk layer");

  // ---- 读通道号表：CLUSTER2/3 进表（换窗写表从这里取 CLUSTER2 的 2/3）----
  {
    uint32_t Bus = 9u;
    uint32_t Id0 = 9u;
    uint32_t Id1 = 9u;

    Check(RkgDispCalcMpoWinIds(RKG_DISP_WIN_CLUSTER2, &Bus, &Id0, &Id1) == 1u && Bus == 1u && Id0 == 2u && Id1 == 3u &&
              RkgDispCalcMpoWinIds(RKG_DISP_WIN_CLUSTER3, &Bus, &Id0, &Id1) == 1u && Bus == 1u && Id0 == 6u && Id1 == 7u,
          "the id table now covers cluster2 (bus 1, 2/3) and cluster3 (bus 1, 6/7): the desk tables and the T10 switch "
          "take their read ids from this one table");
  }

}

// =====================================================================================================================
// DSP-MPO-POOL cl0 window：窗口编号 0（CLUSTER0）当第一个口的第二个叠加窗口时，按层关窗、翻页的关窗清单与复位/蓝屏的清单
// 都关得到它；没有窗口的那一层（有效位为 0）不关任何窗口。
// 输入用开发板实测的状态 A（OVL_LAYER_SEL 0x76543210、OVL_PORT_SEL 0xA5A47738：CLUSTER0 归 VP0，第二个口只有
// ESMART0 一个叠加窗口）与由它算出的 0xA5A57738 + 层序 0x74563102 / 0x74563210（CLUSTER0 归 VP1，第二个口三平面、
// 层 1 的窗口就是 CLUSTER0）。口径：窗口编号 0 是 CLUSTER0，"没有窗口"由有效位（WasOn / CloseOn / OverOn /
// WinOn / DeskOn）说，不看编号。
// =====================================================================================================================
void
TestMpoCl0 (void)
{
  RKG_DISP_MPO_POOL_IN   PoolIn;
  RKG_DISP_MPO_POOL      Pool;
  RKG_DISP_MPO_ASSIGN_IN AsgIn;
  RKG_DISP_MPO_ASSIGN    Asg;
  RKG_DISP_MPO_CLOSE_IN  Close;
  RKG_DISP_MPO_RESET_IN  ResetIn;
  RKG_DISP_MPO_RESET     ResetOut;
  RKG_DISP_MPO_FLIP_IN   FlipIn;
  RKG_DISP_MPO_FLIP      Flip;
  uint32_t               R;

  Section("DSP-MPO-POOL cl0 window");

  // ---- 组一：开发板实测状态 A（0x76543210 / 0xA5A47738）。CLUSTER0 归 VP0，第二个口的叠加窗口只有 ESMART0 ----
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_A;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Port = RKG_DISP_PORT1;
  PoolIn.Mpo = 1u;
  PoolIn.DeskWin = RKG_DISP_WIN_ESMART0;
  R = RkgDispCalcMpoPool(&PoolIn, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.Planes == 2u && Pool.Desktop.Win == RKG_DISP_WIN_ESMART0 &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER1 && Pool.Overlay2.Win == 0u,
        "state A: port 1 desktop %s with one overlay window (%s), cluster0 stays with vp0 (result %u, %u plane(s))",
        RkgDispCalcMpoWinLabel(Pool.Desktop.Win), RkgDispCalcMpoWinLabel(Pool.Overlay.Win), R, Pool.Planes);

  // 没有窗口的那一层：开着而没有窗口记录（WasOn 为 0）、列出而关着而记录也是空的。两种都不排关窗
  memset(&AsgIn, 0, sizeof(AsgIn));
  AsgIn.Pool = &Pool;
  M32LayerOn(&AsgIn, 1u, RKG_DISP_MPO_AS_OPEN, RKG_DISP_MPO_NEED_ANY, 0u, 0u);
  M32LayerOn(&AsgIn, 2u, RKG_DISP_MPO_AS_OFF, RKG_DISP_MPO_NEED_ANY, 0u, 0u);
  R = RkgDispCalcMpoAssign(&AsgIn, &Asg);
  Check(R == RKG_DISP_MPO_AS_OK && Asg.CloseOn == 0u && Asg.Close[0] == 0u && Asg.Close[1] == 0u,
        "state A: a layer with no window in its record (was on 0) closes nothing (result %u, close on 0x%x)", R,
        Asg.CloseOn);

  // 同一件事走关窗表：没有窗口时 OverOn 为 0，一笔不写（编号留着 0 也不会去关 CLUSTER0）
  memset(&Close, 0, sizeof(Close));
  Close.OverWin = RKG_DISP_WIN_CLUSTER0;
  Close.OverOn = 0u;
  Close.Port = RKG_DISP_PORT1;
  Close.Ctrl = RKG_DISP_LAYER_WIN_EN;
  Check(RkgDispCalcMpoCloseTable(&Close, &Flip) == 0u && Flip.Count == 0u && Flip.CloseOn == 0u,
        "state A: no window (over on 0) writes nothing, even with the number 0 in the record");

  // ---- 组二：CLUSTER0 归第二个口（0xA5A57738 与层序 0x74563102 / 0x74563210）----
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P1_4SL;
  PoolIn.PortSel = MPO_PS_P1_CL0;
  PoolIn.Port = RKG_DISP_PORT1;
  PoolIn.Mpo = 1u;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER1;
  R = RkgDispCalcMpoPool(&PoolIn, &Pool);
  Check(R == RKG_DISP_MPO_POOL_OK && Pool.Planes == 3u && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER0 &&
            Pool.Overlay2.Win == RKG_DISP_WIN_ESMART0,
        "cluster0 on vp1 (0x%08X / 0x%08X): %u plane(s), layer 1's window is %s (result %u)", MPO_LS_P1_4SL,
        MPO_PS_P1_CL0, Pool.Planes, RkgDispCalcMpoWinLabel(Pool.Overlay.Win), R);

  // 编号 0 也能分到窗口：层 1 AFBC 分到 CLUSTER0
  memset(&AsgIn, 0, sizeof(AsgIn));
  AsgIn.Pool = &Pool;
  M32LayerOn(&AsgIn, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_CLUSTER, 0u, 0u);
  R = RkgDispCalcMpoAssign(&AsgIn, &Asg);
  Check(R == RKG_DISP_MPO_AS_OK && Asg.Win[0] == RKG_DISP_WIN_CLUSTER0 &&
            Asg.Item[0].Win == RKG_DISP_WIN_CLUSTER0 && Asg.Item[0].Slot == Pool.Overlay.Slot,
        "layer 1 afbc on the cluster0 pool: window %s (slot %u, result %u)", RkgDispCalcMpoWinLabel(Asg.Win[0]),
        Asg.Item[0].Slot, R);

  // 按层关窗：层 1 列出而关着、记录里是 CLUSTER0（编号 0，WasOn 为 1）。这一笔没有层落在 CLUSTER0 上 → 排进关窗
  memset(&AsgIn, 0, sizeof(AsgIn));
  AsgIn.Pool = &Pool;
  M32LayerOn(&AsgIn, 1u, RKG_DISP_MPO_AS_OFF, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_CLUSTER0, 1u);
  R = RkgDispCalcMpoAssign(&AsgIn, &Asg);
  Check(R == RKG_DISP_MPO_AS_OK && Asg.CloseOn == 1u && Asg.Close[0] == RKG_DISP_WIN_CLUSTER0,
        "layer 1 was on cluster0 (window 0) and is off now: it is queued for closing (result %u, close on 0x%x, "
        "window %s)", R, Asg.CloseOn, RkgDispCalcMpoWinLabel(Asg.Close[0]));

  // 排进翻页的写清单：CLUSTER0 的两笔关窗排在各个平面之前
  memset(&FlipIn, 0, sizeof(FlipIn));
  FlipIn.Port = RKG_DISP_PORT1;
  FlipIn.Planes = 1u;
  FlipIn.MaxPlanes = 1u;
  FlipIn.PoolPlanes = Pool.Planes;
  FlipIn.DeskWin = Pool.Desktop.Win;
  FlipIn.CloseWin[0] = Asg.Close[0];
  FlipIn.CloseOn = Asg.CloseOn;
  R = RkgDispCalcMpoFlipTable(&FlipIn, &Flip);
  Check(R == RKG_DISP_MPO_FL_OK && Flip.Count == 3u && Flip.CloseWin[0] == RKG_DISP_WIN_CLUSTER0 &&
            Flip.CloseOn == 1u && Flip.W[1].Off == 0x1000u && Flip.W[2].Off == 0x1100u,
        "the flip write list closes cluster0 first: %u writes at 0x%04X and 0x%04X, close on 0x%x (result %u)",
        Flip.Count, Flip.W[1].Off, Flip.W[2].Off, Flip.CloseOn, R);

  // 按层关窗的那一条路（RkgDispMpoCloseWin 交给关窗表）：编号 0 加有效位 → 两笔清 CLUSTER0 的使能位
  memset(&Close, 0, sizeof(Close));
  Close.OverWin = RKG_DISP_WIN_CLUSTER0;
  Close.OverOn = 1u;
  Close.Port = RKG_DISP_PORT1;
  Close.Ctrl = RKG_DISP_LAYER_WIN_EN;
  R = RkgDispCalcMpoCloseTable(&Close, &Flip);
  Check(R == 3u && Flip.Count == 3u && Flip.CloseWin[0] == RKG_DISP_WIN_CLUSTER0 && Flip.CloseOn == 1u &&
            Flip.W[1].Off == 0x1000u && Flip.W[2].Off == 0x1100u,
        "closing the layer on cluster0: %u writes at 0x%04X and 0x%04X (close on 0x%x)", R, Flip.W[1].Off,
        Flip.W[2].Off, Flip.CloseOn);

  // 复位清单：翻页记录里层 1 在 CLUSTER0（号 0、有效位 1）→ 进清单并关掉；CLUSTER0 归 VP1，不是任何口的桌面
  memset(&ResetIn, 0, sizeof(ResetIn));
  ResetIn.DeskWin[RKG_DISP_PORT1] = Pool.Desktop.Win;          // CLUSTER1：第二个口的桌面
  ResetIn.DeskOn = RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  ResetIn.Win[RKG_DISP_PORT1][4] = RKG_DISP_WIN_CLUSTER0;      // 2 + 源 1 × 2 + (层 1 − 1)
  ResetIn.WinOn[RKG_DISP_PORT1] = 1u << 4;
  ResetIn.Ctrl[RKG_DISP_PORT1][4] = RKG_DISP_LAYER_WIN_EN;
  R = RkgDispCalcMpoResetWrites(&ResetIn, &ResetOut);
  Check(R == 3u && ResetOut.Closed[RKG_DISP_PORT1][4] == RKG_DISP_WIN_CLUSTER0 &&
            (ResetOut.ClosedOn[RKG_DISP_PORT1] & (1u << 4)) != 0u && ResetOut.DeskSkip == 0u &&
            ResetOut.W[0].Off == 0x1000u && ResetOut.W[2].Off == RKG_DISP_VOP2_CFG_DONE,
        "reset list: cluster0 in the flip record closes too (%u writes at 0x%04X, closed on 0x%x, desk skip %u)", R,
        ResetOut.W[0].Off, ResetOut.ClosedOn[RKG_DISP_PORT1], ResetOut.DeskSkip);

  // 同一个清单里"没有窗口"的那一格：编号留着 0，有效位为 0 → 一笔不写，也不算成桌面窗口跳过
  memset(&ResetIn, 0, sizeof(ResetIn));
  ResetIn.DeskWin[RKG_DISP_PORT1] = Pool.Desktop.Win;
  ResetIn.DeskOn = RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  ResetIn.Win[RKG_DISP_PORT1][4] = RKG_DISP_WIN_CLUSTER0;
  ResetIn.Ctrl[RKG_DISP_PORT1][4] = RKG_DISP_LAYER_WIN_EN;
  R = RkgDispCalcMpoResetWrites(&ResetIn, &ResetOut);
  Check(R == 0u && ResetOut.Count == 0u && ResetOut.ClosedOn[RKG_DISP_PORT1] == 0u && ResetOut.DeskSkip == 0u,
        "reset list: a slot with no window (win on bit clear, number 0) closes nothing (%u writes, desk skip %u)", R,
        ResetOut.DeskSkip);

  // 没列出而开着、又没有窗口记录，同时还有一层开着：层序判不了，拒并写出原因（不拿编号 0 顶替 CLUSTER0）
  memset(&AsgIn, 0, sizeof(AsgIn));
  AsgIn.Pool = &Pool;
  M32LayerOn(&AsgIn, 1u, RKG_DISP_MPO_AS_OPEN, RKG_DISP_MPO_NEED_ANY, 0u, 0u);
  M32LayerOn(&AsgIn, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u, 0u);
  R = RkgDispCalcMpoAssign(&AsgIn, &Asg);
  Check(R == RKG_DISP_MPO_AS_ORDER && Asg.Layer == 1u && Asg.Field == RKG_DISP_MPO_F_WINDOW &&
            strcmp(Asg.Why,
                   "layer 1 is open and no window is recorded for it; the layer order needs it on CLUSTER0") == 0,
        "layer 1 open with no window record, layer 2 listed: rejected at layer 1, reason \"%s\"", Asg.Why);
}


// =====================================================================================================================
// DPA-OUT-HDR 目标 2 的 CLUSTER0 转换位与两个 HDMI 口的写表
// =====================================================================================================================
// 1) 目标 2 的桌面窗口表（点亮与每帧翻页都写的那两张：线性 13 笔、AFBC 20 笔）按本次的线路格式并入 R2Y（bit9）与
//    CSC（[11:10]）：4:2:0 + G22_P709 时两位是 BT709L（1），RGB 时都清 0。两处都并：点亮写窗口时并一次，每帧翻页写
//    同一张表时按目标 2 记录的编码再并一次，所以点亮没送过扫描地址（窗口一笔没写）时首帧翻页已经写对。
// 2) 两个 HDMI 口的写表与改前逐笔相同：每口 线性 13 笔 + AFBC 20 笔 + 混合级 4 笔 = 37 笔，两口 74 笔，逐笔核对
//    (偏移, 掩码, 值)。74 笔 = 每口 37 笔 × 2 口，期望值按驱动同一组调用（mpo_calc 的两张表 + RkgDispCalcWinTableYuv
//    并入本口记录 + 混合级）打出：口 0 = CLUSTER2、RGB 8 与 BT709L（第一个口由固件点亮，只出 RGB），
//    口 1 = CLUSTER1、4:4:4 8 与 BT709L。输入与 M10、M22 两组同源（SYS_STATUS0 = 0x00001002、1920x1080、行距 7680）。
static uint32_t
DpDeskRows (uint32_t Win, uint32_t Afbc, uint32_t Enc, uint32_t Csc, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  uint32_t Bus = 0u;
  uint32_t Yrgb = 0u;
  uint32_t Uv = 0u;
  uint32_t N;

  if (Out == NULL || RkgDispCalcMpoWinIds(Win, &Bus, &Yrgb, &Uv) == 0u) {
    return 0u;
  }
  if (Afbc == 0u) {
    RKG_DISP_MPO_CL_IN   In;
    RKG_DISP_MPO_CL_PLAN P;

    ClBase(&In, Win);
    In.YrgbId = Yrgb;
    In.UvId = Uv;
    if (RkgDispCalcMpoClusterOpenWrites(&In, &P) != RKG_DISP_MPO_CL_OK || P.Writes > Max) {
      return 0u;
    }
    memcpy(Out, P.W, P.Writes * sizeof(P.W[0]));
    N = P.Writes;
  } else {
    RKG_DISP_MPO_CL_AFBC_IN   In;
    RKG_DISP_MPO_CL_AFBC_PLAN P;

    ClAfbcBase(&In, Win);
    In.YrgbId = Yrgb;
    In.UvId = Uv;
    if (RkgDispCalcMpoClusterAfbcWrites(&In, &P) != RKG_DISP_MPO_CL_OK || P.Writes > Max) {
      return 0u;
    }
    memcpy(Out, P.W, P.Writes * sizeof(P.W[0]));
    N = P.Writes;
  }
  (void)RkgDispCalcWinTableYuv(Out, N, Win, Enc, Csc);
  return N;
}

void
TestDpHdrDesk (void)
{
  // 两个 HDMI 口的 74 笔（口 0 线性 13 + AFBC 20 + 混合级 4，口 1 同），期望值见上面的来源注释。
  static const struct {
    uint32_t Off;
    uint32_t Mask;
    uint32_t Val;
  } Ref[74] = {
    /* port 0 rgb 8 (firmware lit, bt709l), linear window: 13 write(s) */
    { 0x1400u, 0x0000003Eu, 0x00000000u },
    { 0x1404u, 0x3000F00Cu, 0x00000000u },
    { 0x1408u, 0x000001EFu, 0x00000062u },
    { 0x1410u, 0xFFFFFFFFu, 0xDF409000u },
    { 0x1418u, 0xFFFFFFFFu, 0x00000780u },
    { 0x1420u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1424u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1428u, 0xFFFFFFFFu, 0x00000000u },
    { 0x1430u, 0xFFFFFFFFu, 0x00000000u },
    { 0x143Cu, 0xFFFFFFFFu, 0x00000000u },
    { 0x146Cu, 0x00000080u, 0x00000080u },
    { 0x1500u, 0x000020F3u, 0x00002001u },
    { 0x1400u, 0x00004E01u, 0x00000001u },
    /* port 0 rgb 8 (firmware lit, bt709l), afbc window: 20 write(s) */
    { 0x1400u, 0x0000003Eu, 0x00000000u },
    { 0x1404u, 0x3000F00Cu, 0x00000000u },
    { 0x1408u, 0x000001EFu, 0x00000062u },
    { 0x1410u, 0xFFFFFFFFu, 0xDF409000u },
    { 0x1418u, 0x0000FFFFu, 0x00000780u },
    { 0x1420u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1424u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1428u, 0xFFFFFFFFu, 0x00000000u },
    { 0x1430u, 0xFFFFFFFFu, 0x00000000u },
    { 0x143Cu, 0xFFFFFFFFu, 0x00000000u },
    { 0x1450u, 0x00000010u, 0x00000010u },
    { 0x1454u, 0x0000000Fu, 0x00000000u },
    { 0x1458u, 0xFFFFFFFFu, 0xDF409000u },
    { 0x145Cu, 0xFFFFFFFFu, 0x00780780u },
    { 0x1460u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1464u, 0xFFFFFFFFu, 0x00000000u },
    { 0x1468u, 0xFFFFFFFFu, 0x00000000u },
    { 0x146Cu, 0x000007FCu, 0x000000D4u },
    { 0x1500u, 0x000020F3u, 0x00002003u },
    { 0x1400u, 0x00004E01u, 0x00000001u },
    /* port 0 rgb 8 (firmware lit, bt709l), cluster mixer */
    { 0x0630u, 0xFFFFFFFFu, 0x000001A1u },
    { 0x0634u, 0xFFFFFFFFu, 0x00FF0061u },
    { 0x0638u, 0xFFFFFFFFu, 0x00000020u },
    { 0x063Cu, 0xFFFFFFFFu, 0x00000074u },
    /* port 1 yuv444 8 (bt709l), linear window: 13 write(s) */
    { 0x1200u, 0x0000003Eu, 0x00000000u },
    { 0x1204u, 0x3000F00Cu, 0x00000000u },
    { 0x1208u, 0x000001EFu, 0x000000E6u },
    { 0x1210u, 0xFFFFFFFFu, 0xDF409000u },
    { 0x1218u, 0xFFFFFFFFu, 0x00000780u },
    { 0x1220u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1224u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1228u, 0xFFFFFFFFu, 0x00000000u },
    { 0x1230u, 0xFFFFFFFFu, 0x00000000u },
    { 0x123Cu, 0xFFFFFFFFu, 0x00000000u },
    { 0x126Cu, 0x00000080u, 0x00000080u },
    { 0x1300u, 0x000020F3u, 0x00000001u },
    { 0x1200u, 0x00004E01u, 0x00000601u },
    /* port 1 yuv444 8 (bt709l), afbc window: 20 write(s) */
    { 0x1200u, 0x0000003Eu, 0x00000000u },
    { 0x1204u, 0x3000F00Cu, 0x00000000u },
    { 0x1208u, 0x000001EFu, 0x000000E6u },
    { 0x1210u, 0xFFFFFFFFu, 0xDF409000u },
    { 0x1218u, 0x0000FFFFu, 0x00000780u },
    { 0x1220u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1224u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1228u, 0xFFFFFFFFu, 0x00000000u },
    { 0x1230u, 0xFFFFFFFFu, 0x00000000u },
    { 0x123Cu, 0xFFFFFFFFu, 0x00000000u },
    { 0x1250u, 0x00000010u, 0x00000010u },
    { 0x1254u, 0x0000000Fu, 0x00000000u },
    { 0x1258u, 0xFFFFFFFFu, 0xDF409000u },
    { 0x125Cu, 0xFFFFFFFFu, 0x00780780u },
    { 0x1260u, 0xFFFFFFFFu, 0x0437077Fu },
    { 0x1264u, 0xFFFFFFFFu, 0x00000000u },
    { 0x1268u, 0xFFFFFFFFu, 0x00000000u },
    { 0x126Cu, 0x000007FCu, 0x000000D4u },
    { 0x1300u, 0x000020F3u, 0x00000003u },
    { 0x1200u, 0x00004E01u, 0x00000601u },
    /* port 1 yuv444 8 (bt709l), cluster mixer */
    { 0x0620u, 0xFFFFFFFFu, 0x000001A1u },
    { 0x0624u, 0xFFFFFFFFu, 0x00FF0061u },
    { 0x0628u, 0xFFFFFFFFu, 0x00000020u },
    { 0x062Cu, 0xFFFFFFFFu, 0x00000074u },
  };
  RKG_DISP_MPO_CL_IN   In;
  RKG_DISP_MPO_CL_PLAN Plan;
  RKG_DISP_MPO_CL_AFBC_IN   AfIn;
  RKG_DISP_MPO_CL_AFBC_PLAN AfPlan;
  RKG_DISP_WIN_WRITE   W[24];
  RKG_DISP_WIN_WRITE   Before[24];
  uint32_t             Yrgb = 0u;
  uint32_t             Uv = 0u;
  uint32_t             Bus = 0u;
  uint32_t             N;
  uint32_t             I;
  uint32_t             Total = 0u;
  uint32_t             Wrong = 0u;
  uint32_t             Changed = 0u;
  uint32_t             p;
  uint32_t             Afbc;

  Section("DPA-OUT-HDR dp desk table");

  // ---- 两个 HDMI 口的 74 笔：与改前逐笔相同 ------------------------------------------------------------------------
  for (p = 0u; p < 2u; p++) {
    uint32_t Win = (p == 0u) ? RKG_DISP_WIN_CLUSTER2 : RKG_DISP_WIN_CLUSTER1;
    uint32_t Enc = (p == 0u) ? RKG_DISP_WIRE_RGB : RKG_DISP_WIRE_YUV444;

    for (Afbc = 0u; Afbc < 2u; Afbc++) {
      N = DpDeskRows(Win, Afbc, Enc, RKG_DISP_CSC_BT709L, W, 24u);
      Check(N == ((Afbc == 0u) ? RKG_DISP_MPO_CL_WRITES : RKG_DISP_MPO_CL_AFBC_WRITES),
            "port %u %s window: %u write(s)", p, (Afbc == 0u) ? "linear" : "afbc", N);
      for (I = 0u; I < N && Total + I < 74u; I++) {
        if (W[I].Off != Ref[Total + I].Off || W[I].Mask != Ref[Total + I].Mask || W[I].Val != Ref[Total + I].Val) {
          Wrong++;
          printf("    dp desk: port %u %s pen %u: got 0x%04x/0x%08x/0x%08x want 0x%04x/0x%08x/0x%08x\n", (unsigned)p,
                 (Afbc == 0u) ? "linear" : "afbc", (unsigned)I, (unsigned)W[I].Off, (unsigned)W[I].Mask,
                 (unsigned)W[I].Val, (unsigned)Ref[Total + I].Off, (unsigned)Ref[Total + I].Mask,
                 (unsigned)Ref[Total + I].Val);
        }
      }
      Total += N;
    }
    N = RkgDispCalcMpoClusterMixWrites(Win, W, 8u);
    Check(N == RKG_DISP_MPO_MIX_COUNT, "port %u cluster mixer: %u write(s)", p, N);
    for (I = 0u; I < N && Total + I < 74u; I++) {
      if (W[I].Off != Ref[Total + I].Off || W[I].Mask != Ref[Total + I].Mask || W[I].Val != Ref[Total + I].Val) {
        Wrong++;
        printf("    dp desk: port %u mixer pen %u: got 0x%04x/0x%08x/0x%08x want 0x%04x/0x%08x/0x%08x\n", (unsigned)p,
               (unsigned)I, (unsigned)W[I].Off, (unsigned)W[I].Mask, (unsigned)W[I].Val,
               (unsigned)Ref[Total + I].Off, (unsigned)Ref[Total + I].Mask, (unsigned)Ref[Total + I].Val);
      }
    }
    Total += N;
  }
  Check(Total == 74u && Wrong == 0u,
        "two hdmi ports: %u write(s) pen for pen the same as before this change (%u differ)", Total, Wrong);

  // ---- 目标 2 的 CLUSTER0：4:2:0 + G22_P709 并入 R2Y 与 CSC=[11:10]=1，RGB 时两位清 0 ---------------------------
  ClBase(&In, RKG_DISP_WIN_CLUSTER0);
  (void)RkgDispCalcMpoWinIds(RKG_DISP_WIN_CLUSTER0, &Bus, &Yrgb, &Uv);
  In.YrgbId = Yrgb;
  In.UvId = Uv;
  Check(RkgDispCalcMpoClusterOpenWrites(&In, &Plan) == RKG_DISP_MPO_CL_OK && Plan.Writes == RKG_DISP_MPO_CL_WRITES,
        "cluster0 linear: %u write(s)", Plan.Writes);
  memcpy(Before, Plan.W, Plan.Writes * sizeof(Plan.W[0]));
  N = Plan.Writes;
  Check(RkgDispCalcWinTableYuv(W, 0u, RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIRE_YUV420, RKG_DISP_CSC_BT709L) == 0u,
        "merge into an empty table: not merged");
  // W 按整组表（窗口 20 笔 + 混合级 4 笔）留 24 项，比写表大：只拷写表本身，并入只看前 N 笔
  memcpy(W, Plan.W, sizeof(Plan.W));
  Check(RkgDispCalcWinTableYuv(W, N, RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIRE_YUV420, RKG_DISP_CSC_BT709L) == 1u,
        "cluster0 linear, yuv420 bt709: merged into the last win_ctrl0 pen");
  Changed = 0u;
  for (I = 0u; I < N; I++) {
    if (W[I].Off != Before[I].Off || W[I].Mask != Before[I].Mask || W[I].Val != Before[I].Val) {
      Changed += (I == N - 1u) ? 1u : 100u;       // 只该有最后一笔（使能笔）变
    }
  }
  Check(Changed == 1u && (W[N - 1u].Val & RKG_DISP_CL_CTRL0_R2Y) != 0u &&
            ((W[N - 1u].Val & RKG_DISP_CL_CTRL0_CSC_MASK) >> RKG_DISP_CL_CTRL0_CSC_SHIFT) ==
                (RKG_DISP_CSC_BT709L & 3u) &&
            W[N - 1u].Mask == (Before[N - 1u].Mask | RKG_DISP_CL_CTRL0_R2Y | RKG_DISP_CL_CTRL0_CSC_MASK),
        "cluster0 linear, yuv420 bt709: only the enable pen changes (val 0x%08x, mask 0x%08x): bit9 r2y and "
        "[11:10] = 1", W[N - 1u].Val, W[N - 1u].Mask);
  memcpy(W, Plan.W, sizeof(Plan.W));
  (void)RkgDispCalcWinTableYuv(W, N, RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIRE_RGB, RKG_DISP_CSC_BT709L);
  Check((W[N - 1u].Val & RKG_DISP_CL_CTRL0_R2Y) == 0u &&
            (W[N - 1u].Val & RKG_DISP_CL_CTRL0_CSC_MASK) == 0u &&
            (W[N - 1u].Val & RKG_DISP_MPO_CL_ENABLE) != 0u,
        "cluster0 linear, rgb: r2y and [11:10] cleared, the window stays enabled");

  // AFBC 那一张同一处：最后的使能笔同样是 WIN_CTRL0，并入之后的两位一致。
  ClAfbcBase(&AfIn, RKG_DISP_WIN_CLUSTER0);
  AfIn.YrgbId = Yrgb;
  AfIn.UvId = Uv;
  Check(RkgDispCalcMpoClusterAfbcWrites(&AfIn, &AfPlan) == RKG_DISP_MPO_CL_OK &&
            AfPlan.Writes == RKG_DISP_MPO_CL_AFBC_WRITES,
        "cluster0 afbc: %u write(s)", AfPlan.Writes);
  memcpy(W, AfPlan.W, sizeof(AfPlan.W));   // 同上只拷写表：按 sizeof(W) 会把写表之后的 BufW 等字段拷进 W[20..23]
  Check(RkgDispCalcWinTableYuv(W, AfPlan.Writes, RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIRE_YUV420,
                               RKG_DISP_CSC_BT709L) == 1u &&
            (W[AfPlan.Writes - 1u].Val & RKG_DISP_CL_CTRL0_R2Y) != 0u &&
            ((W[AfPlan.Writes - 1u].Val & RKG_DISP_CL_CTRL0_CSC_MASK) >> RKG_DISP_CL_CTRL0_CSC_SHIFT) == 1u,
        "cluster0 afbc, yuv420 bt709: the enable pen carries r2y and [11:10] = 1 (val 0x%08x)",
        W[AfPlan.Writes - 1u].Val);
  // 整张表里 WIN_CTRL0 有两笔：格式笔只盖格式字段（RKG_DISP_MPO_CL_FMT_MASK，转换位不在它的掩码里），转换位由后面
  // 的使能笔写（RkgDispCalcWinTableYuv 并进去）。点亮与每帧翻页都并按本口/本目标的编码并一次，两笔一起写。
  Check((RKG_DISP_MPO_CL_FMT_MASK & (RKG_DISP_CL_CTRL0_R2Y | RKG_DISP_CL_CTRL0_CSC_MASK)) == 0u &&
            (AfPlan.W[0].Mask & (RKG_DISP_CL_CTRL0_R2Y | RKG_DISP_CL_CTRL0_CSC_MASK)) == 0u,
        "the win_ctrl0 format pen (mask 0x%04x) writes the format fields only", AfPlan.W[0].Mask);

  // ---- 点亮没送过扫描地址（窗口与混合级一笔都没写）时，首帧翻页的整组表就是 CLUSTER0 第一次写成的地方：窗口 13 / 20
  // 笔之后并入转换位（4:2:0 与 G22_P709 → BT709L），再接混合级 4 笔；使能笔带 bit9 与 [11:10] = 1，RGB 时两位清 0 而
  // 窗口仍使能 ---
  for (Afbc = 0u; Afbc < 2u; Afbc++) {
    uint32_t Rows = (Afbc == 0u) ? RKG_DISP_MPO_CL_WRITES : RKG_DISP_MPO_CL_AFBC_WRITES;
    RKG_DISP_MPO_ALPHA_CFG Cfg = { 0u, 0u, 0u, 1u, 0u, 0xFFFFu };   // 目标 2 混合级的六项，与翻页排表同一份
    uint32_t MV[RKG_DISP_MPO_MIX_COUNT];
    uint32_t Mix;

    N = DpDeskRows(RKG_DISP_WIN_CLUSTER0, Afbc, RKG_DISP_WIRE_YUV420, RKG_DISP_CSC_BT709L, W, 20u);
    Mix = RkgDispCalcMpoAlpha(&Cfg, MV);
    for (I = 0u; I < Mix && N + I < 24u; I++) {                     // 混合级四笔接在窗口之后（RkgDispFlipDpTable）
      W[N + I].Off = RKG_DISP_MPO_CLMIX_BASE + I * 4u;
      W[N + I].Mask = RKG_DISP_LAYER_ANY;
      W[N + I].Val = MV[I];
    }
    Check(N == Rows && Mix == RKG_DISP_MPO_MIX_COUNT,
          "first flip after a light-up without a scan address, %s: %u window write(s) and %u mixer write(s)",
          (Afbc == 0u) ? "linear" : "afbc", N, Mix);
    Check((W[Rows - 1u].Val & RKG_DISP_CL_CTRL0_R2Y) != 0u &&
              ((W[Rows - 1u].Val & RKG_DISP_CL_CTRL0_CSC_MASK) >> RKG_DISP_CL_CTRL0_CSC_SHIFT) ==
                  (RKG_DISP_CSC_BT709L & 3u) &&
              (W[Rows - 1u].Val & RKG_DISP_MPO_CL_ENABLE) != 0u &&
              (W[Rows - 1u].Mask & (RKG_DISP_CL_CTRL0_R2Y | RKG_DISP_CL_CTRL0_CSC_MASK)) ==
                  (RKG_DISP_CL_CTRL0_R2Y | RKG_DISP_CL_CTRL0_CSC_MASK),
          "first flip, %s, yuv420 bt709: the win_ctrl0 enable pen carries bit9 and [11:10] = 1 (val 0x%08x, "
          "mask 0x%08x)", (Afbc == 0u) ? "linear" : "afbc", W[Rows - 1u].Val, W[Rows - 1u].Mask);
    N = DpDeskRows(RKG_DISP_WIN_CLUSTER0, Afbc, RKG_DISP_WIRE_RGB, RKG_DISP_CSC_BT709L, W, 20u);
    Check((W[Rows - 1u].Val & (RKG_DISP_CL_CTRL0_R2Y | RKG_DISP_CL_CTRL0_CSC_MASK)) == 0u &&
              (W[Rows - 1u].Val & RKG_DISP_MPO_CL_ENABLE) != 0u,
          "first flip, %s, rgb: bit9 and [11:10] cleared, the window stays enabled (val 0x%08x)",
          (Afbc == 0u) ? "linear" : "afbc", W[Rows - 1u].Val);
  }
}
