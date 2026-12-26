// mpo_flip.c：hosttest_mpo 的用例之一，覆盖翻页与完成上报——两平面写清单、关平面、完成上报与等待、关层编号、
//   DDI 计数与层号归位、拒绝后报完成、桌面层、复位、全关与板上 YUV（DSP-MPO-FLIP 八节，DSP-MPO-VSYNC 四节，
//   DSP-MPO-CHECK ddi count/layers，DSP-MPO-YUV yuv board）。
// 各节的说明见 test/hosttest_mpo.c 开头。本文件单独编译，同 test/hosttest_mpo.c、其余 test/disp/mpo_*.c 与
//   driver\dispout_mpo_calc.c、driver\dispout_calc.c 链接成 hosttest_mpo.exe（test/run-disp.ps1 第 4 节）；节的先后由
//   hosttest_mpo.c 的 main 决定。跨文件共用的板上读数宏、影子寄存器夹具与各节入口在 hosttest_mpo.h 声明；只在本文件
//   用到的辅助保持 static。
// 文档：DSP-MPO
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_mpo.h"

// =====================================================================================================================
// DSP-MPO-FLIP flip：两个平面一笔提交的写清单
// =====================================================================================================================
// 输入取开发板实际收到的值：第二个口的桌面是 1920×1080、行距 7680，第 3 版翻页那一次写的是段 2 的 0xdf409000；
// 叠加窗口 ESMART1 的读通道号是开发板的 0x0C/0x01
// （CTRL1 = 0x000010C0）；层序与归属是状态 A。第一个口按 HwCursor = 0 的池：桌面 ESMART2、
// 叠加 ESMART3、两个读通道号 0x0A/0x0B。
// 叠加平面的地址还没在板上出现过（第 1 段探查从没调到两个平面）：取段 2 内的一个页对齐值，标 [推断]。
// 核对的是驱动真正写下去的那张清单：RkgDispCalcMpoFlipTable 是排表的纯函数，RkgDispMpoFlipEmit 从第 1 笔起照抄。
void
FlipBase (RKG_DISP_MPO_POOL_IN *PoolIn, RKG_DISP_MPO_FLIP_IN *In, uint32_t Port, uint32_t HwCursor, uint64_t DeskPa)
{
  RKG_DISP_MPO_POOL Pool;

  // 第二个口取 DeskCluster bit1 的布局（层序 0x76543120）：层 1 是 Esmart 窗口 ESMART0，Esmart 写表的各条用例都按它；
  // 第一个口取缺省布局（状态 A）：层 1 是 CLUSTER3。
  memset(PoolIn, 0, sizeof(*PoolIn));
  PoolIn->LayerSel = (Port == RKG_DISP_PORT1) ? MPO_LS_P1_CL1 : MPO_LS_A;
  PoolIn->PortSel = MPO_PS_A;
  PoolIn->Port = Port;
  PoolIn->HwCursor = HwCursor;
  PoolIn->Mpo = 1u;
  PoolIn->DeskCluster = (Port == RKG_DISP_PORT1) ? RKG_DISP_DESK_CL_VP1 : 0u;
  RkgDispCalcMpoPool(PoolIn, &Pool);

  memset(In, 0, sizeof(*In));
  In->Port = Port;
  In->Planes = 2u;
  In->MaxPlanes = 2u;
  In->PoolPlanes = Pool.Planes;
  In->Layer = 1u;
  In->DeskWin = Pool.Desktop.Win;
  In->OverWin = Pool.Overlay.Win;
  In->OverMixerOff = Pool.Overlay.MixerOff;
  In->OverBlend = 0u;                       // 不透明
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->DeskPa = DeskPa;
  In->SysStatus0 = 0x00001002u;             // Cluster 电源位全 0
  In->Over.Window = Pool.Overlay.Win;
  In->Over.Format = RKG_DISP_FMT_A8R8G8B8;
  In->Over.FlipVertical = 0u;
  In->Over.YrgbId = Pool.Overlay.YrgbId;
  In->Over.UvId = Pool.Overlay.UvId;
  In->Over.Bus = Pool.Overlay.Bus;
  In->Over.Pitch = 7680u;
  In->Over.ScreenW = 1920u;
  In->Over.ScreenH = 1080u;
  In->Over.SrcRight = 1920;
  In->Over.SrcBottom = 1080;
  In->Over.DstRight = 1920;
  In->Over.DstBottom = 1080;
  In->Over.Pa = 0xe0000000ull;               // [推断] 叠加平面还没在板上出现过，取段 2 内一个页对齐值
  In->Over.BufW = 1920u;                      // 分配整幅 1920×1080
  In->Over.BufH = 1080u;
}

// 排表之前就判出来的八条原因（池、平面字段、分配记录、段地址、探测档与口）与写清单装不下的一条也要有名字：日志行用的是同一个
// RkgDispCalcMpoFlipName，缺一条那一行就写成 "reason unknown"，等于没写原因。
static uint32_t
FlipReasonNamed (void)
{
  static const uint32_t Codes[] = { RKG_DISP_MPO_FL_SOURCE, RKG_DISP_MPO_FL_CONTEXT, RKG_DISP_MPO_FL_DISABLED,
                                    RKG_DISP_MPO_FL_SWITCH, RKG_DISP_MPO_FL_RECORD, RKG_DISP_MPO_FL_RANGE,
                                    RKG_DISP_MPO_FL_PROBE, RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_FL_FULL };
  uint32_t I;

  for (I = 0u; I < (uint32_t)(sizeof(Codes) / sizeof(Codes[0])); I++) {
    if (strcmp(RkgDispCalcMpoFlipName(Codes[I]), "unknown") == 0) {
      return 0u;
    }
  }
  return 1u;
}

void
TestMpoFlip (void)
{
  RKG_DISP_MPO_POOL_IN PoolIn;
  RKG_DISP_MPO_POOL    Pool2;
  RKG_DISP_MPO_FLIP_IN In;
  RKG_DISP_MPO_FLIP    Table;
  RKG_DISP_MPO_WIN_IN  Win;
  uint32_t             Field;
  int32_t              Value;
  uint32_t             R;
  uint32_t             I;

  Section("DSP-MPO-FLIP flip");

  // ---- 第二个口（CLUSTER1 桌面）：两平面一笔提交，层 1 是 ESMART0，16 笔逐笔核对（桌面混合器另见下面一组） ----
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 17u && Table.Plane == 1u,
        "port 1 two planes: ok, %u writes in one commit (1 desktop address + 12 window + 4 mixer)", Table.Count);
  Check(Table.W[0].Off == 0x1210u && Table.W[0].Mask == 0xFFFFFFFFu && Table.W[0].Val == 0xdf409000u,
        "write 0 is the desktop address at 0x%04X (cluster1 yrgb_mst) = 0x%08X, the register the flip writes",
        Table.W[0].Off, Table.W[0].Val);
  Check(Table.W[1].Off == 0x1834u && Table.W[2].Off == 0x1830u && Table.W[3].Off == 0x1804u && Table.W[4].Off == 0x1810u &&
            Table.W[5].Off == 0x181Cu && Table.W[6].Off == 0x1814u && Table.W[7].Off == 0x1820u &&
            Table.W[8].Off == 0x1824u && Table.W[9].Off == 0x1828u && Table.W[10].Off == 0x1810u &&
            Table.W[11].Off == 0x1800u && Table.W[12].Off == 0x1808u,
        "writes 1..12 are the overlay window: scl_factor, scl_ctrl, ctrl1, fmt, vir, mst, act, dsp_info, dsp_st, "
        "win_en, ctrl0, axi_ctrl");
  Check(Table.W[3].Val == 0x0000B0A0u && Table.W[3].Mask == 0x8001F1F0u && Table.W[1].Val == 0u &&
            Table.W[2].Val == 0x44u,
        "overlay 1:1: scl_factor 0x%08X, scl_ctrl 0x%02X, ctrl1 0x%08X = the board reading 0x0000B0A0 (0x0A/0x0B)",
        Table.W[1].Val, Table.W[2].Val, Table.W[3].Val);
  Check(Table.W[6].Val == 0xe0000000u && Table.OvPlan[0].E.Mst == 0xe0000000u, "overlay mst 0x%08X (no clipping)",
        Table.W[6].Val);
  Check(Table.W[10].Mask == RKG_DISP_LAYER_WIN_EN && Table.W[10].Val == RKG_DISP_LAYER_WIN_EN,
        "the overlay window is opened last (win_en written after the geometry)");
  Check(Table.W[13].Off == 0x650u && Table.W[14].Off == 0x654u && Table.W[15].Off == 0x658u && Table.W[16].Off == 0x65Cu,
        "writes 13..16 are mixer 0x650 (esmart0 at slot 1 under the cluster1 desktop)");
  Check(Table.W[13].Val == 0x00FF01A0u && Table.W[14].Val == 0x00FF0060u && Table.W[15].Val == 0x20u &&
            Table.W[16].Val == 0x74u,
        "opaque blend writes the vop2_parse_alpha opaque values");
  // 预乘 Alpha：与光标绑定写的四个值相同
  In.OverBlend = RKG_DISP_MPO_BLEND_ALPHA;
  RkgDispCalcMpoFlipTable(&In, &Table);
  Check(Table.W[13].Val == 0x00FF0124u && Table.W[14].Val == 0x00FF0060u && Table.W[15].Val == 0x00000024u &&
            Table.W[16].Val == 0x00000074u,
        "alpha blend writes 0x%08X 0x%08X 0x%08X 0x%08X (the values the cursor bind writes)",
        Table.W[13].Val, Table.W[14].Val, Table.W[15].Val, Table.W[16].Val);
  In.OverBlend = 0u;
  Check(RkgDispCalcMpoFlipTable(NULL, &Table) == RKG_DISP_MPO_FL_PARAM &&
            RkgDispCalcMpoFlipTable(&In, NULL) == RKG_DISP_MPO_FL_PARAM,
        "null input or output: rejected");

  // ---- 第一个口缺省布局：桌面 ESMART2、层 1 CLUSTER3（线性 13 笔、混合器 0x690、Cluster 混合级 0x640 四笔） ----
  FlipBase(&PoolIn, &In, RKG_DISP_PORT0, 0u, 0xdf409000ull);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.W[0].Off == 0x1C14u && Table.W[0].Val == 0xdf409000u &&
            Table.Count == 1u + 13u + 4u + 4u,
        "port 0 two planes: write 0 is the desktop address at 0x%04X (esmart2 region0_yrgb_mst), %u writes "
        "(1 + cluster 13 + mixer 4 + cluster mix 4)", Table.W[0].Off, Table.Count);
  Check(Table.OvIsCl[0] == 1u && Table.W[14].Off == 0x690u && Table.W[18].Off == 0x640u &&
            Table.W[18].Val == 0x000001A1u && Table.W[21].Off == 0x64Cu && Table.W[21].Val == 0x74u,
        "port 0 layer 1 cluster3: mixer 0x%03X, then its cluster mix 0x%03X = 0x%08X .. 0x%03X = 0x%08X",
        Table.W[14].Off, Table.W[18].Off, Table.W[18].Val, Table.W[21].Off, Table.W[21].Val);

  // ---- 第一个口 CLUSTER2 桌面的三平面清单。层 1 CLUSTER3 用 Cluster 的 13 笔（电源核对用
  // 入参里的 SYS_STATUS0 板上实值 0x00001002），层 2 ESMART2 用 Esmart 的 11 笔，各接混合器四笔；桌面那一笔的
  // 偏移按类别（Cluster 的 MST 在块内 +0x10），整张清单 1 + 17 + 15 = 33 笔、同一笔 CFG_DONE 提交。 ----
  FlipBase(&PoolIn, &In, RKG_DISP_PORT0, 0u, 0xdf409000ull);
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  RkgDispCalcMpoPool(&PoolIn, &Pool2);          // 覆盖 FlipBase 算的缺省池：CLUSTER2 桌面的三平面布局
  In.PoolPlanes = Pool2.Planes;
  In.DeskWin = Pool2.Desktop.Win;
  In.OverWin = Pool2.Overlay.Win;
  In.OverMixerOff = Pool2.Overlay.MixerOff;
  In.Layer2 = 2u;
  In.Over2Win = Pool2.Overlay2.Win;
  In.Over2MixerOff = Pool2.Overlay2.MixerOff;
  In.Over2Blend = RKG_DISP_MPO_BLEND_ALPHA;
  In.Over.Window = Pool2.Overlay.Win;
  In.Over.YrgbId = Pool2.Overlay.YrgbId;
  In.Over.UvId = Pool2.Overlay.UvId;
  In.Over2 = In.Over;                           // 同样的几何与格式，窗口与读通道号在下面改
  In.Over2.Window = Pool2.Overlay2.Win;
  In.Over2.YrgbId = Pool2.Overlay2.YrgbId;
  In.Over2.UvId = Pool2.Overlay2.UvId;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 1u + (13u + 4u + 4u) + 12u,
        "port 0 cluster2 desktop, three planes: ok, %u writes (1 + cluster 13 + mixer 4 + cluster mix 4 + esmart 12; "
        "esmart2 at slot 4 needs no mixer)", Table.Count);
  Check(Table.W[0].Off == 0x1410u && Table.W[0].Val == 0xdf409000u,
        "write 0 is the desktop address at 0x%04X (cluster2 yrgb_mst sits at block +0x10, not the esmart +0x14)",
        Table.W[0].Off);
  Check(Table.OvIsCl[0] == 1u && Table.OvMst[0] == 0xe0000000u && Table.OvIsCl[1] == 0u &&
            Table.OvMst[1] == 0xe0000000u && Table.OvPresent[0] == 1u && Table.OvPresent[1] == 1u &&
            Table.OvWin[0] == RKG_DISP_WIN_CLUSTER3 && Table.OvWin[1] == RKG_DISP_WIN_ESMART2,
        "layer 1 is the cluster table (mst 0x%08X), layer 2 the esmart table (mst 0x%08X)", Table.OvMst[0],
        Table.OvMst[1]);
  // CLUSTER3 的 13 笔抽六笔核：CTRL0 的格式位、CTRL2 的读通道号 6/7、MST 在 +0x10、AFBCD_CTRL 的行缓冲半块位、
  // CLUSTER_CTRL 的使能加总线位、使能笔放最后（WIN_CTRL0 的 bit0）
  // 叠加窗口的 WIN_CTRL0 第一笔连 R2Y（bit9）与 CSC（[11:10]）一起写：RGB 输出时两者为 0
  Check(Table.W[1].Off == 0x1600u && Table.W[1].Mask == 0x00000E3Eu && Table.W[1].Val == 0u,
        "the cluster table starts with win_ctrl0's format, r2y and csc bits at 0x%04X (mask 0x%08X)", Table.W[1].Off,
        Table.W[1].Mask);
  Check(Table.W[3].Off == 0x1608u && Table.W[3].Val == 0x000000E6u,
        "cluster ctrl2 @0x%04X carries the read ids 6/7 (0x%08X)", Table.W[3].Off, Table.W[3].Val);
  Check(Table.W[4].Off == 0x1610u && Table.W[4].Val == 0xe0000000u,
        "the cluster mst is at block +0x10 (0x%04X)", Table.W[4].Off);
  Check(Table.W[11].Off == 0x166Cu && Table.W[11].Mask == 0x00000080u && Table.W[11].Val == 0x00000080u,
        "the half block pen rides along at 0x%04X (mask/value 0x%08X): a cluster overlay keeps 8 line tails too",
        Table.W[11].Off, Table.W[11].Val);
  Check(Table.W[12].Off == 0x1700u && Table.W[12].Val == 0x00002001u,
        "cluster_ctrl @0x%04X = enable bit0 + bus 1 in bit13 (0x%08X)", Table.W[12].Off, Table.W[12].Val);
  Check(Table.W[13].Off == 0x1600u && Table.W[13].Mask == 0x00004001u && Table.W[13].Val == 0x00000001u,
        "the cluster window is opened last (win_ctrl0 bit0, rb swap clear)");
  Check(Table.W[14].Off == 0x690u && Table.W[17].Off == 0x69Cu && Table.W[14].Val == 0x00FF01A0u,
        "layer 1 mixer writes the opaque values at 0x%04X.. (cluster3 sits on mixer 4)", Table.W[14].Off);
  Check(Table.W[18].Off == 0x640u && Table.W[21].Off == 0x64Cu, "layer 1 cluster mix at 0x%04X..", Table.W[18].Off);
  // 层 2 的 Esmart 表接在 Cluster 混合级之后：CTRL1 的读通道号是 ESMART2 留下的 0x0C/0x0D；ESMART2 在本口首槽，没有混合器
  Check(Table.W[22].Off == 0x1C34u && Table.W[24].Off == 0x1C04u && Table.W[24].Val == 0x0000D0C0u &&
            Table.W[33].Off == 0x1C08u,
        "layer 2 esmart2 table: scl_factor @0x%04X, ctrl1 @0x%04X = 0x%08X (0x0C/0x0D), the last write is axi_ctrl",
        Table.W[22].Off, Table.W[24].Off, Table.W[24].Val);
  // Cluster 平面带翻转：拒，字段 WF_FLIP、平面 1（几何先收到 Cluster 的 4 倍内，翻转这条才不会被倍率先命中）
  In.Over.DstRight = 960 + 400;
  In.Over.DstBottom = 400;
  In.Over.FlipVertical = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Count == 0u && Table.Field == RKG_DISP_MPO_WF_FLIP &&
            Table.Value == 1 && Table.Plane == 1u,
        "a cluster plane with a vertical flip: rejected on field %s, %u writes",
        RkgDispCalcMpoWinFieldName(Table.Field), Table.Count);
  In.Over.FlipVertical = 0u;
  In.Over.DstRight = 1920;
  In.Over.DstBottom = 1080;
  // SYS_STATUS0 的 CLUSTER3 电源位（bit11）不是 0：拒，字段 WF_POWER、值是电源子结论 SELF
  In.SysStatus0 = 0x00001802u;                  // 板上 0x00001002 的变体，只把 bit11 置上 [推断]
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_POWER &&
            Table.Value == RKG_DISP_MPO_CL_PD_SELF,
        "the cluster3 power bit set in sys_status0: rejected on field %s, power sub-result %d",
        RkgDispCalcMpoWinFieldName(Table.Field), Table.Value);
  In.SysStatus0 = 0x00001002u;
  // 层 2 提了而池只有两个平面：拒（清单 0 笔）
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Layer2 = 2u;
  In.Over2 = In.Over;
  In.Over2Win = RKG_DISP_WIN_CLUSTER0;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINDOW && Table.Count == 0u && Table.Plane == 2u,
        "layer 2 submitted while the pool has two planes: rejected, %u writes", Table.Count);

  // ---- 没有要写也没有要关的叠加层：不走本表（只换桌面的翻页只写桌面窗口的 MST 与那一笔 CFG_DONE） ----
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Planes = 1u;
  In.Layer = 0u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_NO_PLANE && Table.Count == 0u,
        "desktop only (no overlay layer to write or close): no write list (%u writes)", Table.Count);
  // 只换叠加平面（WDK：一次翻页只提要换的平面）：平面数 1、层 1、桌面地址传 0，第 0 笔留空、叠加窗口照写
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0u);
  In.Planes = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 17u && Table.Desk == 0u && Table.W[0].Off == 0u &&
            Table.W[0].Mask == 0u && Table.W[0].Val == 0u && Table.OvPresent[0] == 1u && Table.W[6].Val == 0xe0000000u,
        "overlay only (one plane, layer 1, no desktop address): ok, %u writes, write 0 left empty, overlay mst 0x%08X",
        Table.Count, Table.W[6].Val);
  // 两平面的那一份里，第 0 笔就是单平面翻页写的那一笔：同一个寄存器（桌面窗口 +0x14）与同一个值。
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  RkgDispCalcMpoFlipTable(&In, &Table);
  Check(Table.W[0].Off == 0x1210u && Table.W[0].Mask == RKG_DISP_LAYER_ANY && Table.W[0].Val == 0xdf409000u &&
            Table.W[0].Val == (uint32_t)In.DeskPa,
        "the desktop write in both commits is the same register and value (0x%04X, 0x%08X)", Table.W[0].Off,
        Table.W[0].Val);

  // ---- 放行的平面数：开关 0 与探测档只放 1 个；池只有一个平面（硬件光标占着 ESMART3）也拒 ----
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.MaxPlanes = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_COUNT && Table.Count == 0u,
        "Mpo 0 or probe mode allows one plane: two planes rejected, %u writes", Table.Count);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);      // 池只有桌面：表里没有层 1 的窗口
  In.PoolPlanes = 1u;
  In.OverWin = 0u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINDOW && Table.Count == 0u,
        "a desktop-only pool: no overlay window, %u writes", Table.Count);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Layer = 2u;
  Check(RkgDispCalcMpoFlipTable(&In, &Table) == RKG_DISP_MPO_FL_LAYER && Table.Count == 0u,
        "layer 2: rejected, no write");
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.Window = RKG_DISP_WIN_ESMART3;
  Check(RkgDispCalcMpoFlipTable(&In, &Table) == RKG_DISP_MPO_FL_WINDOW && Table.Count == 0u,
        "the plane asks for another window than the pool gives: rejected, no write");
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.OverMixerOff = 0x661u;
  Check(RkgDispCalcMpoFlipTable(&In, &Table) == RKG_DISP_MPO_FL_MIXER && Table.Count == 0u,
        "mixer offset 0x%03X is not one of the seven mixers: rejected, no write", In.OverMixerOff);
  // 混合值只有 0（不透明）与 1（预乘 Alpha）：别的值单判一条原因、字段取混合值，不落到混合器的偏移上。
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.OverBlend = 2u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_MIXER && Table.Field == RKG_DISP_MPO_WF_BLEND && Table.Value == 2 && Table.Count == 0u &&
            strcmp(RkgDispCalcMpoWinFieldName(Table.Field), "the blender value (0x0 opaque, 0x1 premultiplied alpha)") == 0,
        "blend value %d: field %s value %d, %u writes", (int)In.OverBlend, RkgDispCalcMpoWinFieldName(Table.Field),
        Table.Value, Table.Count);

  // ---- 叠加平面被拒时写清单为空：逐条核对字段与取值（RKG_DISP_MPO_WIN_REJ_RECT 一个码盖四种字段错） ----
  // 每一组只改一个字段，其余取板上的值。
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcLeft = -4;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Count == 0u && Table.Field == RKG_DISP_MPO_WF_SRC_LEFT &&
            Table.Value == -4 && strcmp(RkgDispCalcMpoWinFieldName(Table.Field), "SrcRect.left") == 0,
        "source left -4: rejected on field %s value %d, %u writes", RkgDispCalcMpoWinFieldName(Table.Field),
        Table.Value, Table.Count);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcTop = -1;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_SRC_TOP && Table.Value == -1,
        "source top -1: field %s value %d", RkgDispCalcMpoWinFieldName(Table.Field), Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcRight = 0;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_SRC_W && Table.Value == 0,
        "source width 0: field %s value %d", RkgDispCalcMpoWinFieldName(Table.Field), Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcBottom = 0;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_SRC_H,
        "source height 0: field %s", RkgDispCalcMpoWinFieldName(Table.Field));
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcRight = 4097;
  In.Over.SrcBottom = 1080;
  In.ScreenW = 8192u;                       // 屏幕放到源之外，只让"超过 4096"这一条命中
  In.Over.ScreenW = 8192u;
  In.Over.DstRight = 4097;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_SRC_MAX && Table.Value == 4097,
        "source 4097 wide: field %s value %d", RkgDispCalcMpoWinFieldName(Table.Field), Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.ScreenW = 0u;
  In.Over.ScreenW = 0u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_SCREEN,
        "no mode (screen width 0): field %s", RkgDispCalcMpoWinFieldName(Table.Field));
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.Format = RKG_DISP_MPO_FMT_A8B8G8R8;     // 32：内存里是 R、G、B、A，要置 REGION0_CTRL 的 RB 交换位
  In.Over.SrcRight = 100;
  In.Over.SrcBottom = 100;
  In.Over.DstRight = 100;
  In.Over.DstBottom = 100;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 17u && Table.OvPlan[0].E.RbSwap == 1u &&
            Table.W[4].Val == 0x00004000u && Table.W[11].Val == RKG_DISP_LAYER_CTRL0_CSC709L,
        "A8B8G8R8 (%u) is one of the three formats: region0_ctrl 0x%08X carries the rb swap, ctrl0 0x%08X",
        In.Over.Format, Table.W[4].Val, Table.W[11].Val);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.Format = 88u;                     // NV12：不是 32 位 RGB
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_FORMAT && Table.Count == 0u,
        "format 88: field %s value %d, no write", RkgDispCalcMpoWinFieldName(Table.Field), Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.Pitch = 0u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_PITCH, "pitch 0: field %s",
        RkgDispCalcMpoWinFieldName(Table.Field));
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.Pa = 0xe0000800ull;               // 没页对齐
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_PA && Table.Value == (int32_t)0xe0000800u,
        "address 0x%08X is not page aligned: field %s value 0x%08X", (uint32_t)In.Over.Pa,
        RkgDispCalcMpoWinFieldName(Table.Field), (uint32_t)Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.UvId = In.Over.YrgbId;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_IDS_SAME,
        "both read ids 0x%02X: field %s", In.Over.YrgbId, RkgDispCalcMpoWinFieldName(Table.Field));
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.YrgbId = 0u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_IDS, "yrgb id 0: field %s",
        RkgDispCalcMpoWinFieldName(Table.Field));
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcRight = 90;
  In.Over.SrcBottom = 90;
  In.Over.DstRight = 1800;                  // 20 倍放大，超出 8 倍
  In.Over.DstBottom = 1800;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_SCALE,
        "source 90 into 1800 (20x): field %s value 0x%X", RkgDispCalcMpoWinFieldName(Table.Field),
        (uint32_t)Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcRight = 901;                   // 奇宽降采样
  In.Over.SrcBottom = 900;
  In.Over.DstRight = 450;
  In.Over.DstBottom = 450;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_ODD,
        "odd source width 901 in a downscale: field %s value %d", RkgDispCalcMpoWinFieldName(Table.Field),
        Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.DstLeft = 2000;
  In.Over.DstRight = 2100;                  // 整块在 1920 之外
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_DST,
        "the destination is entirely outside the mode: field %s value %d", RkgDispCalcMpoWinFieldName(Table.Field),
        Table.Value);
  FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
  In.Over.SrcRight = 100;
  In.Over.SrcBottom = 100;
  In.Over.DstLeft = 1900;
  In.Over.DstRight = 1920;                  // 裁完只剩 20 像素宽，不到 4×4 里的那一条不比高度窄
  In.Over.DstTop = 0;
  In.Over.DstBottom = 2;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_WINPLAN && Table.Field == RKG_DISP_MPO_WF_CLIP && Table.Count == 0u,
        "clipped to 20x2: field %s, no write", RkgDispCalcMpoWinFieldName(Table.Field));

  // ---- 字段名的英文串与原因名的英文串（日志用） ----
  Check(strcmp(RkgDispCalcMpoFlipName(RKG_DISP_MPO_FL_WINPLAN), "the overlay window write table rejected the plane") ==
                0 &&
            strcmp(RkgDispCalcMpoFlipName(0xEEu), "unknown") == 0 && FlipReasonNamed() != 0u,
        "reason names for the log");
  Check(strcmp(RkgDispCalcMpoWinFieldName(RKG_DISP_MPO_WF_SRC_MAX), "SrcRect size against 4096x4320") == 0 &&
            strcmp(RkgDispCalcMpoWinFieldName(0xEEu), "unknown") == 0,
        "field names for the log");
  // 写表直接喂给分辨函数：同一个拒绝码按入参分成四种字段错
  memset(&Win, 0, sizeof(Win));
  Win.Window = RKG_DISP_WIN_ESMART1;
  Win.Format = RKG_DISP_FMT_A8R8G8B8;
  Win.YrgbId = 0x0Cu;
  Win.UvId = 0x01u;
  Win.Pitch = 7680u;
  Win.ScreenW = 1920u;
  Win.ScreenH = 1080u;
  Win.SrcRight = 1920;
  Win.SrcBottom = 1080;
  Win.DstRight = 1920;
  Win.DstBottom = 1080;
  Win.Pa = 0xe0000000ull;
  Win.SrcTop = -7;
  Field = RkgDispCalcMpoWinRejectField(&Win, RKG_DISP_MPO_WIN_REJ_RECT, NULL, &Value);
  Check(Field == RKG_DISP_MPO_WF_SRC_TOP && Value == -7, "the same rect code names the source top (%d)", Value);
  I = RkgDispCalcMpoWinRejectField(&Win, RKG_DISP_MPO_WIN_OK, &Field, &Value);
  Check(I == RKG_DISP_MPO_WF_NONE && Field == RKG_DISP_MPO_WF_NONE && Value == 0,
        "no rejection: no field named");
  Check(RkgDispCalcMpoWinRejectField(NULL, RKG_DISP_MPO_WIN_REJ_RECT, &Field, &Value) == RKG_DISP_MPO_WF_NONE,
        "null input: no field named");
  // 板上那一份 1:1 的窗口写表过一遍分辨函数：没有拒绝就不出字段
  {
    RKG_DISP_MPO_WIN_PLAN Plan1;

    memset(&Plan1, 0, sizeof(Plan1));
    FlipBase(&PoolIn, &In, RKG_DISP_PORT1, 0u, 0xdf409000ull);
    if (RkgDispCalcMpoWindowWrites(&In.Over, &Plan1) == RKG_DISP_MPO_WIN_OK) {
      Check(RkgDispCalcMpoWinRejectField(&In.Over, Plan1.Result, &Field, &Value) == RKG_DISP_MPO_WF_NONE,
            "the board 1:1 window table passes: no field named");
    } else {
      Check(0, "the board 1:1 window table passes: rejected");
    }
  }
}

// =====================================================================================================================
// DSP-MPO-FLIP close：关平面与平面数变化
// =====================================================================================================================
// 三件事各核一遍：
//   1. 平面数变少时关窗口的写清单：叠加窗口 ESMART1（第二个口）与 ESMART3（第一个口，HwCursor = 0）各一组；
//      已经关着、没有叠加窗口、窗口不是 Esmart 时一笔不排；
//   2. 一帧放行的平面数：Mpo = 1 按池放行两个平面，Mpo = 2 仍只放行单平面并回 "probe mode"，Mpo = 0 只放行一个；
//   3. 第 1 版与第 3 版的核对都回"没有开着的平面"（平面数 0 与平面没开两种）：所以关窗口只有一处。
// REGION0_CTRL 的现值取 WIN_EN = 1、格式码 0（0x00000001）[推断]：第 1 段探查从没关过叠加平面，板上还没有
// 关窗口那一刻的读数。掩码只有 WIN_EN 这一点与板上无关，读改写保留格式位。
#define MPO_CHECK_OFF  1u   // dispout_calc.c 的 RKG_DISP_MPO_OFF（本文件不包含那里，照同一处写一份）

void
TestMpoClose (void)
{
  RKG_DISP_MPO_CLOSE_IN  Close;
  RKG_DISP_MPO_ALLOW_IN  Allow;
  RKG_DISP_MPO_FLIP      Table;
  uint32_t               Allowed;
  uint32_t               N;

  Section("DSP-MPO-FLIP close");

  // ---- 平面数变少时关窗口的写清单 ----
  memset(&Close, 0, sizeof(Close));
  Close.OverWin = RKG_DISP_WIN_ESMART1;
  Close.OverOn = 1u;                             // 有窗口（编号 0 是 CLUSTER0，所以"有没有"看这一位）
  Close.Port = 1u;                               // 第二个口（ESMART1 是它的叠加窗口）
  Close.Ctrl = 0x00000001u;                      // WIN_EN = 1，格式码 0，其它位 0
  N = RkgDispCalcMpoCloseTable(&Close, &Table);
  Check(N == 3u && Table.Count == 3u && Table.Result == RKG_DISP_MPO_FL_OK,
        "plane count drops on port 1: %u write(s) in the list (slot 0 plus two close writes; the cluster close needs "
        "the same three slots, see RKG_DISP_MPO_CLOSE_WRITES)", N);
  Check(Table.Port == 1u, "the list carries the port the caller gave (%u): port 1 is written with its own table",
        Table.Port);
  Check(Table.W[1].Off == 0x1A10u && Table.W[1].Mask == 0x00010001u && Table.W[1].Val == 0u,
        "the close clears win_en and uv swap at 0x%04X (esmart1 region0_ctrl), mask 0x%08X", Table.W[1].Off,
        Table.W[1].Mask);
  Check(Table.W[2].Off == 0x1A00u && Table.W[2].Mask == 0x00000001u && Table.W[2].Val == 0u,
        "the second write clears y2r at 0x%04X (esmart1 ctrl0), mask 0x%08X: the next plane on this window starts "
        "from rgb", Table.W[2].Off, Table.W[2].Mask);
  Check((Table.W[1].Mask & ~(RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_UV_SWAP)) == 0u,
        "the close touches win_en and uv swap only: the format bits keep their value");
  Check(Table.Layer == RKG_DISP_MPO_LAYER_NONE && Table.OvPresent[0] == 0u && Table.OvPresent[1] == 0u &&
            Table.OvPresentId[0] == 0u && Table.OvPresentId[1] == 0u,
        "the close list carries no plane: no pending present id and address are recorded (both overlay slots empty)");
  // 第一个口按 HwCursor = 0 的池是 ESMART3：同一份清单，偏移 0x1E10
  Close.OverWin = RKG_DISP_WIN_ESMART3;
  Close.Port = 0u;
  N = RkgDispCalcMpoCloseTable(&Close, &Table);
  Check(N == 3u && Table.W[1].Off == 0x1E10u && Table.W[2].Off == 0x1E00u,
        "port 0 overlay esmart3 closes at 0x%04X and 0x%04X", Table.W[1].Off, Table.W[2].Off);
  Check(Table.Port == 0u, "the list carries the first port (%u) for the esmart3 window", Table.Port);
  // Cluster 叠加窗口的关窗是两笔（WIN_CTRL0 与 CLUSTER_CTRL 的使能位），清单 1 + 2 = 3 笔
  Close.OverWin = RKG_DISP_WIN_CLUSTER3;
  Close.Port = 0u;
  Close.Ctrl = 0x00000001u;
  N = RkgDispCalcMpoCloseTable(&Close, &Table);
  Check(N == 3u && Table.Count == 3u && Table.W[1].Off == 0x1600u && Table.W[2].Off == 0x1700u &&
            Table.W[1].Mask == RKG_DISP_MPO_CL_ENABLE && Table.W[2].Val == 0u,
        "a cluster overlay closes with two writes: win_ctrl0 @0x%04X then cluster_ctrl @0x%04X", Table.W[1].Off,
        Table.W[2].Off);
  // 格式位留在现值里：现值 0x00000241 关完之后是 0x00000240（现值本身是设想的：板上还没有关窗口那一刻的读数）
  Close.OverWin = RKG_DISP_WIN_ESMART1;
  Close.Port = 1u;
  Close.Ctrl = 0x00000241u;                      // [推断] 现值，板上未读到
  N = RkgDispCalcMpoCloseTable(&Close, &Table);
  Check(N == 3u && ((Close.Ctrl & ~Table.W[1].Mask) | (Table.W[1].Val & Table.W[1].Mask)) == 0x00000240u &&
            Table.Count == 3u,
        "0x%08X read back becomes 0x00000240 (win_en 0 and uv swap 0, the format bits of the presumed reading kept; "
        "%u writes)", Close.Ctrl, Table.Count);
  // 已经关着、没有叠加窗口、窗口不是 Esmart、入参为空：一笔不排，也不算失败
  Close.Ctrl = 0x00000240u;
  Check(RkgDispCalcMpoCloseTable(&Close, &Table) == 0u && Table.Count == 0u && Table.Result == RKG_DISP_MPO_FL_OK,
        "already closed: no write and not a rejection");
  // 没有窗口：OverOn 为 0（编号留着 0 也不关——0 就是 CLUSTER0）
  Close.OverOn = 0u;
  Close.OverWin = 0u;
  Close.Ctrl = 0x00000001u;
  Check(RkgDispCalcMpoCloseTable(&Close, &Table) == 0u && Table.Count == 0u && Table.CloseOn == 0u,
        "no overlay window for this port (over on 0, number 0): no write");
  // CLUSTER0 是池认识的窗口（第二个口的第二个叠加窗口），编号 0 照关：两笔清使能
  Close.OverOn = 1u;
  Close.OverWin = RKG_DISP_WIN_CLUSTER0;
  Close.Port = 1u;
  Close.Ctrl = 0x00000001u;
  Check(RkgDispCalcMpoCloseTable(&Close, &Table) == 3u && Table.Count == 3u &&
            Table.CloseWin[0] == RKG_DISP_WIN_CLUSTER0 && Table.CloseOn == 1u && Table.W[1].Off == 0x1000u &&
            Table.W[2].Off == 0x1100u && (Table.W[1].Mask & RKG_DISP_MPO_CL_ENABLE) != 0u,
        "cluster0 (window 0) as an overlay window closes too: %u writes at 0x%04X and 0x%04X, close on 0x%x", Table.Count,
        Table.W[1].Off, Table.W[2].Off, Table.CloseOn);
  Check(RkgDispCalcMpoCloseTable(NULL, &Table) == 0u && RkgDispCalcMpoCloseTable(&Close, NULL) == 0u,
        "null input or output: no write");

  // ---- 一帧放行的平面数：Mpo = 1 按池放行两个平面 ----
  memset(&Allow, 0, sizeof(Allow));
  Allow.Planes = 2u;
  Allow.Mode = RKG_DISP_MPO_MODE_POOL;
  Allow.PoolPlanes = 2u;
  Check(RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_OK && Allowed == 2u,
        "Mpo 1, two planes in the pool: two planes allowed (%u)", Allowed);
  Allow.PoolPlanes = 1u;
  Check(RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_COUNT && Allowed == 1u,
        "Mpo 1, one plane in the pool: two planes rejected (the port allows %u)", Allowed);
  Allow.PoolPlanes = 0u;
  Check(RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_COUNT && Allowed == 1u,
        "Mpo 1, pool unusable: still one plane allowed, the desktop layer always has to flip");
  // Mpo = 2（探测档）：只放行单平面，原因写 "probe mode"
  Allow.Mode = RKG_DISP_MPO_MODE_PROBE;
  Allow.PoolPlanes = 2u;
  N = RkgDispCalcMpoPlaneAllow(&Allow, &Allowed);
  Check(N == RKG_DISP_MPO_ALLOW_PROBE && Allowed == 1u && strcmp(RkgDispCalcMpoAllowName(N), "probe mode") == 0,
        "Mpo 2: two planes rejected, one plane allowed, the reason is \"%s\"", RkgDispCalcMpoAllowName(N));
  Allow.Planes = 1u;
  Check(RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_OK,
        "Mpo 2: one plane is allowed (the probe only rejects two or more)");
  // Mpo = 0：只放行单平面，原因不是 probe mode
  Allow.Planes = 2u;
  Allow.Mode = RKG_DISP_MPO_MODE_OFF;
  N = RkgDispCalcMpoPlaneAllow(&Allow, &Allowed);
  Check(N == RKG_DISP_MPO_ALLOW_COUNT && Allowed == 1u &&
            strcmp(RkgDispCalcMpoAllowName(N), "more planes than this port allows") == 0,
        "Mpo 0: two planes rejected with \"%s\"", RkgDispCalcMpoAllowName(N));
  // 其它非 0 值按 1 处理（与 RkgDispCalcMpoMode 同一条口径）
  Allow.Mode = 3u;
  Check(RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_OK && Allowed == 2u,
        "Mpo 3 is handled as Mpo 1: two planes allowed (%u)", Allowed);
  Allow.Planes = 0u;
  Check(RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_OK,
        "no plane at all: nothing to reject, the close path takes it");
  Allow.Mode = RKG_DISP_MPO_MODE_POOL;
  Check(RkgDispCalcMpoPlaneAllow(NULL, NULL) == RKG_DISP_MPO_ALLOW_PARAM && RkgDispCalcMpoPlaneAllow(&Allow, NULL) ==
            RKG_DISP_MPO_ALLOW_OK,
        "null input: bad parameter; null output: only the conclusion");
  Check(strcmp(RkgDispCalcMpoAllowName(0xEEu), "unknown") == 0, "unknown allow reason: \"unknown\"");

  // ---- 第 1 版的核对回"没有开着的平面"：关窗口只有一处（第 3 版那一路见 D19） ----
  Check(RkgDispCalcMpoCheck(0u, 0u, 0u, 0u) == MPO_CHECK_OFF,
        "zero planes: the version 1 check returns the \"no open plane\" result (%u) that the close path takes",
        MPO_CHECK_OFF);
  Check(RkgDispCalcMpoCheck(0u, 1u, 0u, 0u) == MPO_CHECK_OFF,
        "the plane is not enabled: the same result, the close path takes it too");
  Check(RkgDispCalcMpoCheck(0u, 1u, 0u, 1u) == 0u,
        "an enabled layer 0 plane: allowed, the close path is not taken");
}

// =====================================================================================================================
// DSP-MPO-VSYNC vsync：多平面完成上报扩到叠加平面
// =====================================================================================================================
// 三件事各核一遍：
//   1. 一笔提交的记账：平面数 1（没有叠加平面）时待生效的一笔只有层 0；平面数 2 时两层同一笔生效；同一缓冲连续两次
//      呈现、关掉的平面；
//   2. 通知的平面项：层号与 PresentId 与翻页记下的编号一致；关掉或没生效过的层不占一项；项数与层号不越过
//      适配器报的 MaxOverlayPlanes（报 1 时只有桌面那一层）；
//   3. 适配器没报多平面叠加（CapsOn = 0）时没有平面项，调用方照旧按地址报——与改动前逐位相同。
// 真实输入取自开发板图层 0 的编号流：三个缓冲轮转，编号 1、2、3 与三个段 2 地址 0xd7409000、0xd7bf2000、0xd6c20000。
// 叠加平面的 MST 还没有开发板读数，这里用同一批地址的低
// 32 位当窗口 MST [推断]。
#define MPO_ID_1   1u
#define MPO_ID_2   2u
#define MPO_ID_3   3u
#define MPO_MST_1  0xD7409000u
#define MPO_MST_2  0xD7BF2000u
#define MPO_MST_3  0xD6C20000u

void
TestMpoVsync (void)
{
  RKG_DISP_MPO_SET       Pend;
  RKG_DISP_MPO_SET       Scan;
  RKG_DISP_MPO_VSYNC_IN  Vs;
  RKG_DISP_MPO_VSYNC_ITEM Item[RKG_DISP_MPO_MAX_PLANES];
  uint32_t               N;

  Section("DSP-MPO-VSYNC vsync");

  // ---- 平面数 1：待生效的一笔只有层 0，叠加层没有记录 ----
  memset(&Pend, 0, sizeof(Pend));
  memset(&Scan, 0, sizeof(Scan));
  RkgDispCalcMpoSetPut(&Pend, 0u, MPO_ID_1, 0u, 0u);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Pend.Layers == 0x1u && Scan.Id[0] == MPO_ID_1 && Scan.Id[1] == 0u && Scan.Mst[1] == 0u,
        "one plane only: layer 0 = %llu latched, no overlay record", (unsigned long long)Scan.Id[0]);
  // ---- 平面数 1 的通知：只有桌面那一层 ----
  memset(&Vs, 0, sizeof(Vs));
  Vs.CapsOn = 1u;
  Vs.MaxPlanes = RKG_DISP_MPO_MAX_PLANES;
  Vs.Id[0] = MPO_ID_1;
  N = RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 1u && Item[0].Layer == 0u && Item[0].PresentId == MPO_ID_1,
        "one plane only: %u item, layer %u present id %llu (the desktop layer)", N, Item[0].Layer, Item[0].PresentId);

  // ---- 平面数 2：两层记进同一笔，整笔生效（板上三个缓冲轮转的编号与地址） ----
  memset(&Pend, 0, sizeof(Pend));
  RkgDispCalcMpoSetPut(&Pend, 0u, MPO_ID_2, 0u, 0u);
  RkgDispCalcMpoSetPut(&Pend, 1u, MPO_ID_1, MPO_MST_1, 0u);
  Check(Pend.Layers == 0x3u && Pend.Closed == 0u && Pend.Id[1] == MPO_ID_1 && Pend.Mst[1] == MPO_MST_1,
        "two planes: layers 0x%x in one commit, layer 1 present id %llu at %08llX", Pend.Layers,
        (unsigned long long)Pend.Id[1], (unsigned long long)Pend.Mst[1]);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[0] == MPO_ID_2 && Scan.Id[1] == MPO_ID_1 && Scan.Mst[1] == MPO_MST_1,
        "the commit latched: both layers move together (layer 0 %llu, layer 1 %llu)", (unsigned long long)Scan.Id[0],
        (unsigned long long)Scan.Id[1]);
  // 下一笔只提层 1：层 0 保持上一笔的编号
  memset(&Pend, 0, sizeof(Pend));
  RkgDispCalcMpoSetPut(&Pend, 1u, MPO_ID_3, MPO_MST_2, 0u);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[0] == MPO_ID_2 && Scan.Id[1] == MPO_ID_3 && Scan.Mst[1] == MPO_MST_2,
        "an overlay-only commit: layer 1 = %llu, layer 0 keeps %llu", (unsigned long long)Scan.Id[1],
        (unsigned long long)Scan.Id[0]);
  // 同一层在一笔里写两次：后一次盖掉前一次
  memset(&Pend, 0, sizeof(Pend));
  RkgDispCalcMpoSetPut(&Pend, 1u, MPO_ID_1, MPO_MST_1, 0u);
  RkgDispCalcMpoSetPut(&Pend, 1u, MPO_ID_2, MPO_MST_3, 0u);
  Check(Pend.Id[1] == MPO_ID_2 && Pend.Mst[1] == MPO_MST_3, "the same layer twice in one commit: the later one wins");
  // 同一层在一笔生效之前被提两次的判定（RkgDispCalcMpoSetOverwrite，驱动在这时写一行层与两个编号）。系统报
  // MaxQueuedMultiPlaneOverlayFlipVSync = 0 时不应送来这种输入，这里按板上的编号流造：层 1 先提编号 1、再提编号 2。
  {
    uint64_t Old = 0xEEu;

    memset(&Pend, 0, sizeof(Pend));
    RkgDispCalcMpoSetPut(&Pend, 1u, MPO_ID_1, MPO_MST_1, 0u);
    Check(RkgDispCalcMpoSetOverwrite(&Pend, 1u, MPO_ID_2, &Old) == 1u && Old == MPO_ID_1,
          "layer 1 pending with present id 1, a second submit with id 2: overwrite, old id %llu",
          (unsigned long long)Old);
    Check(RkgDispCalcMpoSetOverwrite(&Pend, 1u, MPO_ID_1, &Old) == 0u && Old == 0u,
          "the same id again (one call records the layer twice): not an overwrite");
    Check(RkgDispCalcMpoSetOverwrite(&Pend, 1u, 0u, &Old) == 0u,
          "closing the layer without an id: not an overwrite (nothing to report for the later submit)");
    Check(RkgDispCalcMpoSetOverwrite(&Pend, 2u, MPO_ID_2, &Old) == 0u && RkgDispCalcMpoSetOverwrite(&Pend, 0u, MPO_ID_2,
                                                                                                    &Old) == 0u,
          "another layer that is not pending (WDK: two calls in one vsync flip different planes): not an overwrite");
    RkgDispCalcMpoSetPut(&Pend, 2u, 0u, 0u, 1u);
    Check(RkgDispCalcMpoSetOverwrite(&Pend, 2u, MPO_ID_3, &Old) == 0u,
          "layer 2 pending as closed without an id, then opened with id 3: not an overwrite");
    Check(RkgDispCalcMpoSetOverwrite(NULL, 1u, MPO_ID_2, &Old) == 0u &&
              RkgDispCalcMpoSetOverwrite(&Pend, RKG_DISP_MPO_MAX_PLANES, MPO_ID_2, &Old) == 0u &&
              RkgDispCalcMpoSetOverwrite(&Pend, 1u, MPO_ID_2, NULL) == 1u,
          "null set and a layer out of range: 0; a null old output still gives the result");
  }
  // 没有提到的层不动
  memset(&Pend, 0, sizeof(Pend));
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[0] == MPO_ID_2 && Scan.Id[1] == MPO_ID_3, "an empty commit changes nothing");

  // ---- 关掉的平面：关窗那一笔编号 0，生效后这一层去掉 ----
  RkgDispCalcMpoSetPut(&Pend, 1u, 0u, 0u, 1u);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[1] == 0u && Scan.Mst[1] == 0u && Scan.Closed == 0u,
        "closing the plane latched: the layer 1 record is dropped");

  // ---- 平面数 2 的通知：层号与 PresentId 跟翻页记下的一致 ----
  memset(&Vs, 0, sizeof(Vs));
  Vs.CapsOn = 1u;
  Vs.MaxPlanes = RKG_DISP_MPO_MAX_PLANES;
  Vs.Id[0] = MPO_ID_1;                           // 翻页交来的桌面编号
  Vs.Id[1] = MPO_ID_2;                           // 叠加平面确认过的编号
  N = RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 2u && Item[0].Layer == 0u && Item[0].PresentId == MPO_ID_1 && Item[1].Layer == 1u &&
            Item[1].PresentId == MPO_ID_2,
        "two planes: %u items, layer 0 present id %llu and layer 1 present id %llu", N, Item[0].PresentId,
        Item[1].PresentId);
  // 关掉（或还没确认过）的层不占一项
  Vs.Id[1] = 0u;
  N = RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 1u && Item[0].Layer == 0u, "the overlay plane was closed (scanned id 0): %u item only", N);
  Vs.Id[1] = MPO_ID_3;
  N = RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 2u && Item[1].PresentId == MPO_ID_3, "after the next two-plane commit: layer 1 present id %llu",
        Item[1].PresentId);
  // 三个平面各一项（层 0、1、2）
  Vs.Id[2] = MPO_ID_2;
  N = RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 3u && Item[1].Layer == 1u && Item[2].Layer == 2u && Item[2].PresentId == MPO_ID_2,
        "three planes: %u items, layer 2 present id %llu", N, Item[2].PresentId);
  Vs.Id[2] = 0u;

  // ---- 项数与层号不越过 MaxOverlayPlanes ----
  Vs.MaxPlanes = 1u;                             // 适配器只报了一个平面（例如第一个口在 HwCursor = 1 时）
  N = RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 1u && Item[0].Layer == 0u, "the adapter reports one plane: %u item, no layer 1 (%u < %u)", N,
        Item[0].Layer, Vs.MaxPlanes);
  Vs.MaxPlanes = 0u;
  Check(RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES) == 0u,
        "the adapter reports no plane: no item at all");
  Vs.MaxPlanes = RKG_DISP_MPO_MAX_PLANES;
  Check(RkgDispCalcMpoVsyncPlanes(&Vs, Item, 1u) == 1u, "room for one item: the count stops at the room given");
  Check(RkgDispCalcMpoVsyncPlanes(&Vs, Item, 0u) == 0u, "no room at all: no item");
  // 桌面那一层还没有编号时只剩叠加平面（层号仍是 1，小于 MaxOverlayPlanes）
  Vs.Id[0] = 0u;
  N = RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 1u && Item[0].Layer == 1u && Item[0].PresentId == MPO_ID_3,
        "no id for the desktop layer: the overlay layer alone, layer %u", Item[0].Layer);

  // ---- 适配器没报多平面叠加：一项都没有，上报与改动前逐位相同 ----
  Vs.Id[0] = MPO_ID_1;
  Vs.CapsOn = 0u;
  Check(RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES) == 0u,
        "multi-plane overlay not reported: no item, the caller keeps reporting CRTC_VSYNC");
  Check(RkgDispCalcMpoVsyncPlanes(NULL, Item, RKG_DISP_MPO_MAX_PLANES) == 0u &&
            RkgDispCalcMpoVsyncPlanes(&Vs, NULL, RKG_DISP_MPO_MAX_PLANES) == 0u,
        "null input or output: no item");
}

// =====================================================================================================================
// DSP-MPO-CHECK ddi count：两个多平面 DDI 的计数归属与日志限频
// =====================================================================================================================
// 开发板的三种核对调用：
//   扩展模式一次给两个源：平面 0 源 0、平面 1 源 1，都是层 0；
//   源 0 单平面 1920×1080 被拒（拉伸质量 2）；
//   源 1 单平面的每帧翻页（核对与翻页同一张平面表）。
// 能力取开发板的读数：两个源都是 3 个平面、rgb 3、yuv 0、能力位 0x54。
// 源号另喂 SDK 的未定值 D3DDDI_ID_UNINITIALIZED（全 1）[SDK: shared/d3dukmdt.h D3DDDI_ID_UNINITIALIZED]。
void
TestMpoDdiCount (void)
{
  RKG_DISP_MPO_TALLY T;
  RKG_DISP_MPO_CAPS  A;
  RKG_DISP_MPO_CAPS  B;
  uint32_t           Due;
  uint32_t           Nth;
  uint32_t           Mask;
  uint32_t           Planes;
  uint32_t           Sup;
  uint32_t           Bad;
  uint32_t           s;

  Section("DSP-MPO-CHECK ddi count");

  // ---- 限频：前 8 次、之后每 256 次；变了也写 ----
  Due = 0u;
  for (Nth = 1u; Nth <= 1024u; Nth++) {
    Due += RkgDispCalcMpoLogDue(Nth, 0u);
  }
  Check(Due == 8u + 4u, "calls 1..1024 without a change log %u times (the first 8, then 256, 512, 768, 1024)", Due);
  Check(RkgDispCalcMpoLogDue(8u, 0u) == 1u && RkgDispCalcMpoLogDue(9u, 0u) == 0u &&
            RkgDispCalcMpoLogDue(255u, 0u) == 0u && RkgDispCalcMpoLogDue(256u, 0u) == 1u &&
            RkgDispCalcMpoLogDue(257u, 0u) == 0u,
        "the edges: 8 logs, 9 does not, 255 does not, 256 logs, 257 does not");
  Check(RkgDispCalcMpoLogDue(9u, 1u) == 1u && RkgDispCalcMpoLogDue(1000u, 1u) == 1u,
        "a changed result logs between the 256 steps (call 9 and call 1000)");
  Check(RkgDispCalcMpoLogDue(0u, 0u) == 0u && RkgDispCalcMpoLogDue(0u, 1u) == 0u,
        "call 0 (not counted) never logs, changed or not");

  // ---- 放行的配置键：平面数不变、窗口/格式/颜色空间变了也算变化 ----
  // 取开发板的一次实测：源 0 先是桌面 CLUSTER1 加一个 RGB 叠加
  // （层 1 在 CLUSTER0，格式 21 = A8R8G8B8，颜色空间 0），之后 nv12-port2 的探针换成层 1 在 ESMART0 上的 NV12、颜色
  // 空间 8，同为两个平面。这一次放行是源 0 的第 10～14 次之间（wb-nv12 时第 9 次，DSP-CLR-DEEP 读数第 14 次），
  // 只比平面数时既不在前 8 次也不是 256 的倍数，nv12-port2.check 要的放行行一行都没写。
  {
    static const RKG_DISP_MPO_PASS_PLANE Rgb[2] = {
      { 0u, RKG_DISP_WIN_CLUSTER1, 21u, 0u },
      { 1u, RKG_DISP_WIN_CLUSTER0, 21u, 0u },
    };
    static const RKG_DISP_MPO_PASS_PLANE Nv12[2] = {
      { 0u, RKG_DISP_WIN_CLUSTER1, 21u, 0u },
      { 1u, RKG_DISP_WIN_ESMART0, RKG_DISP_MPO_FMT_NV12, 8u },
    };
    RKG_DISP_MPO_PASS_PLANE Alt[2];
    uint32_t                KeyRgb = RkgDispCalcMpoPassKey(Rgb, 2u);
    uint32_t                KeyNv12 = RkgDispCalcMpoPassKey(Nv12, 2u);
    uint32_t                Last;
    uint32_t                Old;
    uint32_t                New;
    uint32_t                Pass;
    uint32_t                Key;

    Check(KeyRgb != 0u && KeyNv12 != 0u && KeyRgb == RkgDispCalcMpoPassKey(Rgb, 2u),
          "pass key: never 0 (0 means no pass yet) and the same planes give the same key (0x%08x)", KeyRgb);
    Check(KeyRgb != KeyNv12, "pass key: CLUSTER0 RGB cs0 -> ESMART0 NV12 cs8 with 2 planes each changes the key");
    memcpy(Alt, Nv12, sizeof(Alt));
    Alt[1].Window = RKG_DISP_WIN_ESMART2;
    Check(RkgDispCalcMpoPassKey(Alt, 2u) != KeyNv12, "pass key: only the window changes (ESMART0 -> ESMART2)");
    memcpy(Alt, Nv12, sizeof(Alt));
    Alt[1].Window = RKG_DISP_MPO_PASS_NO_WIN;
    Check(RkgDispCalcMpoPassKey(Alt, 2u) != KeyNv12, "pass key: a layer without a window differs from one on a window");
    memcpy(Alt, Nv12, sizeof(Alt));
    Alt[1].Format = 0x32595559u;                                       // YUY2
    Check(RkgDispCalcMpoPassKey(Alt, 2u) != KeyNv12, "pass key: only the format changes (NV12 -> YUY2)");
    memcpy(Alt, Nv12, sizeof(Alt));
    Alt[1].ColorSpace = 7u;
    Check(RkgDispCalcMpoPassKey(Alt, 2u) != KeyNv12, "pass key: only ColorSpaceType changes (8 -> 7)");
    memcpy(Alt, Nv12, sizeof(Alt));
    Alt[1].Layer = 2u;
    Check(RkgDispCalcMpoPassKey(Alt, 2u) != KeyNv12, "pass key: only the layer index changes (1 -> 2)");
    Check(RkgDispCalcMpoPassKey(Nv12, 1u) != KeyNv12 && RkgDispCalcMpoPassKey(NULL, 0u) != 0u &&
              RkgDispCalcMpoPassKey(NULL, 2u) == RkgDispCalcMpoPassKey(NULL, 0u),
          "pass key: the plane count is part of the key; a null table counts as 0 planes and still gives a non-zero key");

    // 按驱动的写法重放板上那段：第 1～9 次是 RGB 配置，第 10～14 次是 NV12 配置，平面数一直是 2。
    Old = 0u;
    New = 0u;
    Last = 0u;
    for (Pass = 1u; Pass <= 14u; Pass++) {
      Key = (Pass <= 9u) ? KeyRgb : KeyNv12;
      if (Pass >= 10u) {
        Old += RkgDispCalcMpoLogDue(Pass, 0u);                           // 只比平面数：平面数一直是 2
        New += RkgDispCalcMpoLogDue(Pass, (Last != Key && Pass > 1u) ? 1u : 0u);
      }
      Last = Key;
    }
    Check(Old == 0u && New == 1u,
          "board replay: passes 10..14 switch CLUSTER0 RGB -> ESMART0 NV12 cs8 with the same plane count; comparing "
          "the plane count only logs %u line(s), comparing the pass key logs %u (want 0 and exactly 1)", Old, New);
  }

  // ---- 源号的计数位 ----
  Check(RkgDispCalcMpoSourceBit(0u) == 1u && RkgDispCalcMpoSourceBit(1u) == 2u && RkgDispCalcMpoSourceBit(2u) == 0u &&
            RkgDispCalcMpoSourceBit(0xFFFFFFFFu) == 0u,
        "source bits: 0 -> 0x1, 1 -> 0x2; 2 and D3DDDI_ID_UNINITIALIZED (0xffffffff) have no counter");

  // ---- 计数归属：板上的三种调用 ----
  Mask = RkgDispCalcMpoSourceBit(0u) | RkgDispCalcMpoSourceBit(1u);
  RkgDispCalcMpoTally(Mask, 2u, 1u, &T);
  Check(Mask == 3u && T.Calls[0] == 1u && T.Calls[1] == 1u && T.Pass[0] == 1u && T.Pass[1] == 1u &&
            T.Reject[0] == 0u && T.Reject[1] == 0u && T.Empty == 0u && T.NoSource == 0u,
        "the board's cross-source call (plane 0 source 0, plane 1 source 1) passed: each source counts one call and "
        "one pass");
  RkgDispCalcMpoTally(Mask, 2u, 0u, &T);
  Check(T.Calls[0] == 1u && T.Calls[1] == 1u && T.Pass[0] == 0u && T.Pass[1] == 0u && T.Reject[0] == 1u &&
            T.Reject[1] == 1u,
        "the same call refused as a whole: both sources count a reject (the verdict covers the whole call)");
  RkgDispCalcMpoTally(RkgDispCalcMpoSourceBit(0u), 1u, 0u, &T);
  Check(T.Calls[0] == 1u && T.Reject[0] == 1u && T.Pass[0] == 0u && T.Calls[1] == 0u && T.Reject[1] == 0u,
        "the board's source 0 single plane refused for StretchQuality 2: source 0 one call one reject, source 1 nothing");
  RkgDispCalcMpoTally(RkgDispCalcMpoSourceBit(1u), 1u, 1u, &T);
  Check(T.Calls[1] == 1u && T.Pass[1] == 1u && T.Calls[0] == 0u && T.Empty == 0u && T.NoSource == 0u,
        "the board's source 1 single plane passed: only source 1 counts");

  // ---- 整次调用因一个源被拒时，别的源要有一行归属 ----
  // 板上两屏那次：源 0 的组因白点 0 被拒，源 1 的组本身合格，但整次拒绝让它也记了一次拒绝。
  // 归属由纯函数定：失败源之外、这次调用里出现过的源都要写一行。
  Check(RkgDispCalcMpoOtherSources(3u, 0u) == 2u && RkgDispCalcMpoOtherSources(3u, 1u) == 1u &&
            RkgDispCalcMpoOtherSources(2u, 0u) == 2u && RkgDispCalcMpoOtherSources(1u, 0u) == 0u &&
            RkgDispCalcMpoOtherSources(0u, 0u) == 0u && RkgDispCalcMpoOtherSources(0xFCu, 0u) == 0u,
        "other sources: mask 3 with the failure on source 0 leaves source 1 (and the other way round); a source "
        "that did not take part and mask bits above the two sources leave nothing");
  Check(RkgDispCalcMpoOtherSources(3u, RKG_DISP_MPO_SRC_COUNT) == 3u &&
            RkgDispCalcMpoOtherSources(3u, 0xFFFFFFFFu) == 3u,
        "a failing source out of range (it has no counter of its own) leaves both sources");

  // ---- 没有合法源的调用 ----
  RkgDispCalcMpoTally(0u, 0u, 1u, &T);
  Check(T.Empty == 1u && T.NoSource == 0u && T.Calls[0] == 0u && T.Calls[1] == 0u,
        "plane count 0 (plane off) passes with no source: counted as empty");
  RkgDispCalcMpoTally(RkgDispCalcMpoSourceBit(0xFFFFFFFFu), 1u, 0u, &T);
  Check(T.NoSource == 1u && T.Empty == 0u && T.Calls[0] == 0u && T.Calls[1] == 0u,
        "one plane with source D3DDDI_ID_UNINITIALIZED (refused): counted as no source");
  RkgDispCalcMpoTally(0u, 2u, 0u, &T);
  Check(T.NoSource == 1u && T.Empty == 0u, "two null planes (refused): counted as no source");
  RkgDispCalcMpoTally(0xFCu, 1u, 0u, &T);
  Check(T.NoSource == 1u && T.Calls[0] == 0u && T.Calls[1] == 0u,
        "mask bits above the two sources are ignored (0xfc counts as no source)");
  RkgDispCalcMpoTally(3u, 2u, 1u, NULL);
  Check(1, "a null output is ignored without a crash");

  // ---- 不变式：每源调用 = 放行 + 拒绝；没有源时空调用与无源二选一 ----
  Bad = 0u;
  for (Mask = 0u; Mask < 4u; Mask++) {
    for (Planes = 0u; Planes < 3u; Planes++) {
      for (Sup = 0u; Sup < 2u; Sup++) {
        RkgDispCalcMpoTally(Mask, Planes, Sup, &T);
        for (s = 0u; s < RKG_DISP_MPO_SRC_COUNT; s++) {
          Bad += (T.Calls[s] != T.Pass[s] + T.Reject[s]) ? 1u : 0u;
          Bad += (T.Calls[s] != ((Mask >> s) & 1u)) ? 1u : 0u;
        }
        Bad += (Mask == 0u && T.Empty + T.NoSource != 1u) ? 1u : 0u;
        Bad += (Mask != 0u && T.Empty + T.NoSource != 0u) ? 1u : 0u;
      }
    }
  }
  Check(Bad == 0u, "over masks 0..3 x plane counts 0..2 x verdicts: calls = pass + reject per source, and a call with "
                   "no source is exactly one of empty / no source (%u bad)", Bad);

  // ---- 能力的变化判断：板上的读数 ----
  (void)RkgDispCalcMpoCaps(3u, 0u, 0u, &A);
  B = A;
  Check(A.MaxPlanes == 3u && A.MaxRgbPlanes == 3u && A.MaxYuvPlanes == 0u && A.Caps == 0xD4u &&
            RkgDispCalcMpoCapsDiffer(&A, &B) == 0u,
        "the board's caps (3 planes, rgb 3, yuv 0, caps 0xD4) compared with itself: not changed");
  Bad = 0u;
  B = A; B.MaxPlanes = 1u;                     Bad += (RkgDispCalcMpoCapsDiffer(&A, &B) == 1u) ? 0u : 1u;
  B = A; B.MaxRgbPlanes = 2u;                  Bad += (RkgDispCalcMpoCapsDiffer(&A, &B) == 1u) ? 0u : 1u;
  B = A; B.MaxYuvPlanes = 1u;                  Bad += (RkgDispCalcMpoCapsDiffer(&A, &B) == 1u) ? 0u : 1u;
  B = A; B.Caps = 0x50u;                       Bad += (RkgDispCalcMpoCapsDiffer(&A, &B) == 1u) ? 0u : 1u;
  B = A; B.MaxStretchBits = 0x40800000u;       Bad += (RkgDispCalcMpoCapsDiffer(&A, &B) == 1u) ? 0u : 1u;
  B = A; B.MaxShrinkBits = 0x3E000000u;        Bad += (RkgDispCalcMpoCapsDiffer(&A, &B) == 1u) ? 0u : 1u;
  Check(Bad == 0u, "each of the six fields alone counts as a change (%u missed)", Bad);
  (void)RkgDispCalcMpoCaps(0u, 0u, 0u, &B);
  Check(RkgDispCalcMpoCapsDiffer(&A, &B) == 1u && RkgDispCalcMpoCapsDiffer(&A, NULL) == 1u &&
            RkgDispCalcMpoCapsDiffer(NULL, &A) == 1u,
        "3 planes vs the no-pool answer (all 0) is a change; a null side counts as a change");

  // ---- 倍率位型换千分之一 ----
  Check(RkgDispCalcMpoFactorMilli(RKG_DISP_MPO_STRETCH_8_BITS) == 8000u &&
            RkgDispCalcMpoFactorMilli(RKG_DISP_MPO_SHRINK_1_BITS) == 1000u &&
            RkgDispCalcMpoFactorMilli(RKG_DISP_MPO_STRETCH_4_BITS) == 4000u,
        "the reported factors: 0x41000000 -> 8000, 0x3f800000 -> 1000, 0x40800000 -> 4000");
  Check(RkgDispCalcMpoFactorMilli(0x3E000000u) == 125u && RkgDispCalcMpoFactorMilli(0x3DCCCCCDu) == 100u &&
            RkgDispCalcMpoFactorMilli(0x3F8CCCCDu) == 1100u,
        "a 1/8 shrink 0x3e000000 -> 125; 0.1 (0x3dcccccd) -> %u; 1.1 (0x3f8ccccd) -> %u (rounded down)",
        RkgDispCalcMpoFactorMilli(0x3DCCCCCDu), RkgDispCalcMpoFactorMilli(0x3F8CCCCDu));
  Check(RkgDispCalcMpoFactorMilli(0u) == 0u && RkgDispCalcMpoFactorMilli(0xBF800000u) == 0xFFFFFFFFu &&
            RkgDispCalcMpoFactorMilli(0x7F800000u) == 0xFFFFFFFFu &&
            RkgDispCalcMpoFactorMilli(0x7FC00000u) == 0xFFFFFFFFu &&
            RkgDispCalcMpoFactorMilli(0x00000001u) == 0xFFFFFFFFu &&
            RkgDispCalcMpoFactorMilli(0x7F7FFFFFu) == 0xFFFFFFFEu,
        "0 -> 0 (no-pool caps); -1.0, +inf, nan and a denormal -> 0xffffffff; the largest float saturates to 0xfffffffe");
}

// =====================================================================================================================
// DSP-MPO-CHECK layers：核对与翻页共用的层号归位，与多平面翻页拒绝行、通过行的限频
// =====================================================================================================================
// 板上的输入（开发板实测，DeskCluster = 3、Mpo = 1，第一个口单屏）：核对放行的两个平面
//   plane 0 layer 0 format 21 src 0,0,1920,1080 dst 0,0,1920,1080 rot 1 StretchQuality 2 ColorSpaceType 0
//     SDRWhiteLevel 0 Blend 0x1 Flags 0x0；
//   plane 1 layer 1 format 21 src 0,0,960,540 dst 480,270,1440,810 rot 1 StretchQuality 2 ColorSpaceType 0
//     SDRWhiteLevel 0 Blend 0x0 Flags 0x0；
// 第一个口的池：CLUSTER2 桌面、CLUSTER3 叠加（槽 5、混合器 0x690）、ESMART2 第二叠加；叠加平面的缓冲是探针交换链的
// 960×540 缓冲之一，段地址 0xd87d1000（等于物理地址）、行距 3840。同一组输入翻页必须收下：层号的规则只有一份。
// 这组输入之后的第 3 版翻页被拒了 48 次（开发板实测，原因没有日志）：按 WDK，系统可以只提要换的那一层（平面数 1、
// 层 1），也可以不按层号排；旧的翻页只认"第 0 项是层 0"，这里把这几种排法都喂一遍。
static void
LsBoard (RKG_DISP_MPO_PLANE_IN *Planes, const RKG_DISP_MPO_POOL *Pool)
{
  PlaneDefault(&Planes[0], 0u, Pool->Desktop.Win);
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Planes[0].SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
  Planes[0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
  PlaneDefault(&Planes[1], 1u, Pool->Overlay.Win);
  Planes[1].SrcRight = 960;
  Planes[1].SrcBottom = 540;
  Planes[1].DstLeft = 480;
  Planes[1].DstTop = 270;
  Planes[1].DstRight = 1440;
  Planes[1].DstBottom = 810;
  Planes[1].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Planes[1].SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
}

void
TestMpoLayers (void)
{
  RKG_DISP_MPO_POOL_IN   PoolIn;
  RKG_DISP_MPO_POOL      Pool;
  RKG_DISP_MPO_CHECK3_IN In;
  RKG_DISP_MPO_CHECK3    Out;
  RKG_DISP_MPO_PLANE_IN  Planes[3];
  RKG_DISP_MPO_LS_PLANE  Ls[4];
  RKG_DISP_MPO_LAYER_SET Set;
  RKG_DISP_MPO_FLIP_IN   Fin;
  RKG_DISP_MPO_FLIP      Table;
  uint32_t               R;
  uint32_t               Due;
  uint32_t               Nth;

  Section("DSP-MPO-CHECK layers");

  // 第一个口 CLUSTER2 桌面的三平面池（换窗写定的层序 0x74563210，DeskCluster 两位都开）
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.PortSel = 0xa5a47738u;
  PoolIn.Mpo = 1u;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP1;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  RkgDispCalcMpoPool(&PoolIn, &Pool);
  Check(Pool.Planes == 3u && Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER2 && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3 &&
            Pool.Overlay.MixerOff == 0x690u,
        "port 0 pool as on the board: %u planes, cluster2 desktop, cluster3 overlay on mixer 0x%03X", Pool.Planes,
        Pool.Overlay.MixerOff);

  // ---- 核对：板上那一次放行（层号经共用的归位） ----
  memset(&In, 0, sizeof(In));
  In.Source = 0u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 2u;
  In.Planes = Planes;
  In.Pool = &Pool;
  LsBoard(Planes, &Pool);
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "board check (layer 0 cluster2 + layer 1 cluster3 960x540 at "
        "480,270): ok, %u plane(s)", Out.Planes);
  // 同一组平面倒过来排：核对照样放行，归位看层号不看次序
  {
    RKG_DISP_MPO_PLANE_IN Swap[2];

    Swap[0] = Planes[1];
    Swap[1] = Planes[0];
    In.Planes = Swap;
    R = RkgDispCalcMpoCheck3(&In, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "board check with the overlay listed first: ok");
    // 同层两次：核对拒，字段 LayerIndex (used by two planes)，平面 1
    Swap[1].LayerIndex = 1u;
    Swap[1].Window = Pool.Overlay.Win;
    RkgDispCalcMpoCheck3(&In, &Out);
    CheckReject(&Out, 1u, RKG_DISP_MPO_F_LAYER_TWICE, 1u, "two planes on layer 1");
    In.Planes = Planes;
  }

  // ---- 归位：板上那一组，以及系统可能的几种翻页排法 ----
  Ls[0].LayerIndex = 0u;
  Ls[0].Enabled = 1u;
  Ls[1].LayerIndex = 1u;
  Ls[1].Enabled = 1u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, Pool.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OK && Set.Listed == 0x3u && Set.On == 0x3u && Set.Index[0] == 0u && Set.Index[1] == 1u &&
            Set.Index[2] == RKG_DISP_MPO_LS_NONE,
        "board planes: layers 0 and 1 listed and on, layer 2 not listed (it keeps what it shows)");
  // 只提层 1（应用换了叠加平面的缓冲，桌面没变）：放行，层 0 没提
  Ls[0].LayerIndex = 1u;
  R = RkgDispCalcMpoLayerSet(Ls, 1u, Pool.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OK && Set.Listed == 0x2u && Set.On == 0x2u && Set.Index[0] == RKG_DISP_MPO_LS_NONE &&
            Set.Index[1] == 0u,
        "one plane on layer 1 (overlay only): ok, layer 0 not listed (the desktop address is left alone)");
  // 层 1 排在第 0 项、层 0 排在第 1 项
  Ls[1].LayerIndex = 0u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, Pool.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OK && Set.Index[0] == 1u && Set.Index[1] == 0u,
        "layer 1 first, layer 0 second: ok, layer 0 is plane %u", Set.Index[0]);
  // 叠加层提了而关着：放行，Listed 有它、On 没有（写点关它的窗口）
  Ls[0].LayerIndex = 0u;
  Ls[1].LayerIndex = 1u;
  Ls[1].Enabled = 0u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, Pool.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OK && Set.Listed == 0x3u && Set.On == 0x1u,
        "layer 1 listed but off: ok, listed 0x%x on 0x%x (its window is closed)", Set.Listed, Set.On);
  Ls[0].Enabled = 0u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, Pool.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OFF && Set.Listed == 0x3u && Set.On == 0u, "both planes off: plane off");
  // 开关 0 与探测档只放行层 0：层 1 开着就拒，字段 LayerIndex、平面 0、取值 1
  Ls[0].LayerIndex = 1u;
  Ls[0].Enabled = 1u;
  R = RkgDispCalcMpoLayerSet(Ls, 1u, 1u, &Set);
  Check(R == RKG_DISP_MPO_CHK_REJECT && Set.Field == RKG_DISP_MPO_F_LAYER && Set.Plane == 0u && Set.Value == 1u,
        "layer 1 while the port allows one plane: rejected on %s value %u", RkgDispCalcMpoFieldName(Set.Field), Set.Value);
  R = RkgDispCalcMpoLayerSet(Ls, 1u, 0u, &Set);
  Check(R == RKG_DISP_MPO_CHK_REJECT && Set.Field == RKG_DISP_MPO_F_LAYER,
        "a limit of 0 counts as 1 (the desktop layer is always allowed): layer 1 rejected");
  // 同层两次、层号越过三平面的上限
  Ls[0].LayerIndex = 1u;
  Ls[1].LayerIndex = 1u;
  Ls[1].Enabled = 1u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, 3u, &Set);
  Check(R == RKG_DISP_MPO_CHK_REJECT && Set.Field == RKG_DISP_MPO_F_LAYER_TWICE && Set.Plane == 1u && Set.Value == 1u,
        "layer 1 twice: rejected at plane %u on %s", Set.Plane, RkgDispCalcMpoFieldName(Set.Field));
  Ls[1].LayerIndex = 3u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, 3u, &Set);
  Check(R == RKG_DISP_MPO_CHK_REJECT && Set.Field == RKG_DISP_MPO_F_LAYER && Set.Value == 3u,
        "layer 3 on a three plane port: rejected");
  Ls[1].Enabled = 0u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, 3u, &Set);
  Check(R == RKG_DISP_MPO_CHK_OK && Set.Listed == 0x2u,
        "layer 3 but off: not listed (no window to close), layer 1 still on");
  // 平面数 0、空表、平面数超过每口上限
  R = RkgDispCalcMpoLayerSet(Ls, 0u, 3u, &Set);
  Check(R == RKG_DISP_MPO_CHK_OFF && Set.Listed == 0u && Set.Index[0] == RKG_DISP_MPO_LS_NONE, "plane count 0: plane off");
  R = RkgDispCalcMpoLayerSet(NULL, 2u, 3u, &Set);
  Check(R == RKG_DISP_MPO_CHK_REJECT && Set.Field == RKG_DISP_MPO_F_PARAM, "null plane list: rejected");
  memset(Ls, 0, sizeof(Ls));
  R = RkgDispCalcMpoLayerSet(Ls, 4u, 3u, &Set);
  Check(R == RKG_DISP_MPO_CHK_REJECT && Set.Field == RKG_DISP_MPO_F_COUNT && Set.Value == 4u,
        "four planes: rejected on PlaneCount");
  Check(RkgDispCalcMpoLayerSet(Ls, 1u, 3u, NULL) == RKG_DISP_MPO_CHK_REJECT, "null output: rejected");
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_LAYER_TWICE), "LayerIndex (used by two planes)") == 0,
        "field name for a layer used twice");

  // ---- 翻页的写清单：板上那一组的叠加平面（层 1 落在 CLUSTER3，Cluster 的 13 笔加混合器四笔） ----
  memset(&Fin, 0, sizeof(Fin));
  Fin.Port = RKG_DISP_PORT0;
  Fin.Planes = 2u;
  Fin.MaxPlanes = Pool.Planes;
  Fin.PoolPlanes = Pool.Planes;
  Fin.Layer = 1u;
  Fin.DeskWin = Pool.Desktop.Win;
  Fin.OverWin = Pool.Overlay.Win;
  Fin.Over2Win = Pool.Overlay2.Win;
  Fin.OverMixerOff = Pool.Overlay.MixerOff;
  Fin.Over2MixerOff = Pool.Overlay2.MixerOff;
  Fin.OverBlend = 0u;
  Fin.ScreenW = 1920u;
  Fin.ScreenH = 1080u;
  Fin.DeskPa = 0xd7409000ull;                       // 桌面主表面的段地址（开发板实测 scan pa 0xd7409000）
  Fin.SysStatus0 = 0x00001002u;                    // 开发板实测（Cluster 电源位全 0）
  Fin.Over.Window = Pool.Overlay.Win;
  Fin.Over.Format = Planes[1].Format;
  Fin.Over.YrgbId = Pool.Overlay.YrgbId;
  Fin.Over.UvId = Pool.Overlay.UvId;
  Fin.Over.Pitch = 3840u;                          // 960 × 4（开发板实测 pitch 3840）
  Fin.Over.ScreenW = 1920u;
  Fin.Over.ScreenH = 1080u;
  Fin.Over.SrcRight = Planes[1].SrcRight;
  Fin.Over.SrcBottom = Planes[1].SrcBottom;
  Fin.Over.DstLeft = Planes[1].DstLeft;
  Fin.Over.DstTop = Planes[1].DstTop;
  Fin.Over.DstRight = Planes[1].DstRight;
  Fin.Over.DstBottom = Planes[1].DstBottom;
  Fin.Over.Pa = 0xd87d1000ull;                     // 开发板实测：探针缓冲的段地址，gpudiag 的 window pa
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 1u + 13u + 4u + 4u && Table.Desk == 1u &&
            Table.OvWin[0] == RKG_DISP_WIN_CLUSTER3 && Table.OvIsCl[0] == 1u && Table.OvMst[0] == 0xd87d1000u &&
            Table.OvClose[0] == 0u && Table.OvClose[1] == 0u,
        "board two planes: ok, %u writes (desktop + cluster3 13 + mixer 4 + cluster mix 4), overlay mst 0x%08X, "
        "nothing closed", Table.Count, Table.OvMst[0]);
  // ---- 开发板原文（Chrome 播放视频，遮挡窗口出现之前）的两平面形状：层 0 CLUSTER2 Blend 0x1 src/dst 0,0,1920,1080、
  // 层 1 CLUSTER3 Blend 0x0 src 0,0,640,360 dst 8,160,648,520、格式 21。桌面在叠加层之上：桌面混合器 0x6A0 写预乘
  // Alpha，排在清单最后；层 1 的混合器 0x690 不透明 ----
  {
    RKG_DISP_MPO_FLIP_IN Bd = Fin;

    Bd.Planes = 2u;
    Bd.DeskPa = 0xd7a40000ull;                     // 开发板实测：层 0 的 pa
    Bd.Over.Format = 21u;
    Bd.Over.SrcLeft = 0;
    Bd.Over.SrcTop = 0;
    Bd.Over.SrcRight = 640;
    Bd.Over.SrcBottom = 360;
    Bd.Over.DstLeft = 8;
    Bd.Over.DstTop = 160;
    Bd.Over.DstRight = 648;
    Bd.Over.DstBottom = 520;
    Bd.Over.Pitch = 2560u;
    Bd.Over.BufW = 640u;
    Bd.Over.BufH = 360u;
    Bd.Over.Pa = 0xd8b5c000ull;                    // 开发板实测：层 1 的 pa
    Bd.OverBlend = 0u;
    Bd.DeskMixerOff = Pool.Desktop.MixerOff;
    Bd.DeskBlend = RkgDispCalcMpoDeskBlend(RKG_DISP_MPO_BLEND_ALPHA, 1u);
    R = RkgDispCalcMpoFlipTable(&Bd, &Table);
    Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 26u && Pool.Desktop.MixerOff == 0x6A0u &&
              Table.W[14].Off == 0x690u && Table.W[14].Val == 0x00FF01A0u && Table.W[18].Off == 0x640u &&
              Table.W[22].Off == 0x6A0u && Table.W[22].Val == 0x00FF0124u && Table.W[23].Val == 0x00FF0060u &&
              Table.W[24].Val == 0x24u && Table.W[25].Off == 0x6ACu && Table.W[25].Val == 0x74u,
          "board video shape (layer 0 blend 1, layer 1 blend 0 at 8,160,648,520): %u writes, layer 1 mixer 0x%03X "
          "opaque, desktop mixer 0x%03X premultiplied 0x%08X last", Table.Count, Table.W[14].Off, Table.W[22].Off,
          Table.W[22].Val);
    Check(Table.OvMst[0] == 0xd8b5c000u, "board video shape: overlay mst 0x%08X (the board pa)", Table.OvMst[0]);
    // 层 0 Blend 0x0：桌面混合器不透明
    Bd.DeskBlend = RkgDispCalcMpoDeskBlend(0u, 1u);
    R = RkgDispCalcMpoFlipTable(&Bd, &Table);
    Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 26u && Table.W[22].Val == 0x00FF01A0u && Table.W[24].Val == 0x20u,
          "layer 0 blend 0: the desktop mixer is opaque (0x%08X)", Table.W[22].Val);
    // 层 0 列在表里而关着：桌面混合器隐藏（源全局 Alpha 0）
    Bd.DeskBlend = RkgDispCalcMpoDeskBlend(RKG_DISP_MPO_DESK_HIDDEN, 1u);
    Bd.DeskPa = 0u;
    R = RkgDispCalcMpoFlipTable(&Bd, &Table);
    Check(R == RKG_DISP_MPO_FL_OK && Table.W[22].Val == 0x000001A0u && Table.Desk == 0u,
          "layer 0 off: the desktop mixer hides the desktop window (0x%08X), the desktop address is not written",
          Table.W[22].Val);
    // 桌面在本口首槽（层序没写定）：混合器偏移 0，一笔不写
    Bd.DeskMixerOff = 0u;
    R = RkgDispCalcMpoFlipTable(&Bd, &Table);
    Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 22u, "desktop mixer offset 0: %u writes, no desktop mixer",
          Table.Count);
    Bd.DeskMixerOff = 0x6A0u;
    Bd.DeskBlend = 3u;
    R = RkgDispCalcMpoFlipTable(&Bd, &Table);
    Check(R == RKG_DISP_MPO_FL_MIXER && Table.Count == 0u && Table.Field == RKG_DISP_MPO_WF_BLEND && Table.Value == 3,
          "desktop blend 3: rejected on field %s, no write", RkgDispCalcMpoWinFieldName(Table.Field));
  }
  // 只换叠加平面（平面数 1、层 1、桌面地址 0）：同一张叠加写表，第 0 笔留空
  Fin.Planes = 1u;
  Fin.DeskPa = 0u;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 22u && Table.Desk == 0u && Table.W[0].Off == 0u &&
            Table.OvMst[0] == 0xd87d1000u,
        "board overlay only: ok, %u writes, the desktop write left empty", Table.Count);
  // 叠加层提了而关着：清单只有留空的第 0 笔，层 1 记成要关
  Fin.Layer = 0u;
  Fin.CloseMask = 0x1u;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 1u && Table.OvClose[0] == 1u && Table.OvPresent[0] == 0u &&
            Table.OvClose[1] == 0u,
        "layer 1 listed but off: ok, %u write(s), layer 1 closed, layer 2 left alone", Table.Count);
  // 同一层既写又关：拒，原因 FL_LAYER
  Fin.Layer = 1u;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Check(R == RKG_DISP_MPO_FL_LAYER && Table.Count == 0u, "layer 1 both written and closed: rejected, no write");

  // ---- 拒绝行与通过行的限频：前 16 次、之后每 256 次 ----
  Due = 0u;
  for (Nth = 1u; Nth <= 48u; Nth++) {
    Due += RkgDispCalcMpoFlipLogDue(Nth);
  }
  Check(Due == 16u, "the board's 48 rejects write %u lines (the first 16)", Due);
  Due = 0u;
  for (Nth = 1u; Nth <= 1024u; Nth++) {
    Due += RkgDispCalcMpoFlipLogDue(Nth);
  }
  Check(Due == 16u + 4u, "1024 rejects write %u lines (16, then 256, 512, 768, 1024)", Due);
  Check(RkgDispCalcMpoFlipLogDue(0u) == 0u && RkgDispCalcMpoFlipLogDue(16u) == 1u && RkgDispCalcMpoFlipLogDue(17u) == 0u &&
            RkgDispCalcMpoFlipLogDue(255u) == 0u && RkgDispCalcMpoFlipLogDue(256u) == 1u &&
            RkgDispCalcMpoFlipLogDue(257u) == 0u,
        "the edges: 0 never, 16 logs, 17 does not, 255 does not, 256 logs, 257 does not");
}

#define M14_SRC0_L0_ID   237u
#define M14_SRC1_L0_ID   445u
#define M14_SRC1_L1_ID   3u
#define M14_SRC1_L1_MST  0xD9F8C000u
#define M14_ID_A         19968u
#define M14_MST_A        0xD9B96000u
#define M14_ID_B         19969u
#define M14_MST_B        0xD9D91000u

typedef struct {
  uint32_t         Feed[2];        // Tgt[端口].Feed
  uint32_t         Needed[2];      // 每个源需要确认的口（位图）
  RKG_DISP_MPO_SET Pend[2];        // 每个源待生效的一笔
  RKG_DISP_MPO_SET Scan[2];        // 每个源已生效的一笔
  int32_t          Tag[2];         // 待生效那一笔的写组序号（0 = 没有）
  int32_t          Commit[2];      // 发布序号
  int32_t          Latch[2][2];    // [源][口] 锁存序号
  uint32_t         CfgDone;        // 模拟的 CFG_DONE 本口位（bit 口）：写了、还没被帧起点消费
  uint32_t         Latches;        // 整笔生效的次数
} M14_SIM;

// 写点把（源，层）记进待生效的一笔（照 RkgDispMpoPend）。
static void
M14Pend (M14_SIM *S, uint32_t Src, uint32_t Layer, uint64_t Id, uint64_t Mst, uint32_t Closed)
{
  if (S->Tag[Src] == 0) {
    S->Tag[Src] = S->Commit[Src] + 1;
    if (S->Tag[Src] == 0) {
      S->Tag[Src] = 1;
    }
  }
  RkgDispCalcMpoSetPut(&S->Pend[Src], Layer, Id, Mst, Closed);
}

// 一次 DDI 调用的收尾：寄存器与本口 CFG_DONE 写完（Port 为 2 时一个寄存器都没写），再发布写组。
static void
M14Commit (M14_SIM *S, uint32_t Src, uint32_t Port)
{
  if (Port < 2u) {
    S->CfgDone |= 1u << Port;
  }
  S->Commit[Src]++;
}

// 一个口的中断（照 RkgDispIsrSource、RkgDispIsrConfirm 与 RkgDispMpoLatch）：CFG_DONE 本口位已清时记本口喂的源的
// 锁存序号，再判两个源待生效的一笔。
static void
M14IsrOnly (M14_SIM *S, uint32_t Port)
{
  uint32_t Src = S->Feed[Port];

  if ((S->CfgDone & (1u << Port)) == 0u) {
    S->Latch[Src][Port] = S->Commit[Src];
  }
  for (Src = 0u; Src < 2u; Src++) {
    if (S->Tag[Src] != 0 && RkgDispCalcFlipConfirmed(S->Needed[Src], S->Tag[Src], S->Commit[Src], S->Latch[Src][0],
                                                     S->Latch[Src][1]) != 0u) {
      RkgDispCalcMpoSetLatch(&S->Pend[Src], &S->Scan[Src]);
      memset(&S->Pend[Src], 0, sizeof(S->Pend[Src]));
      S->Tag[Src] = 0;
      S->Latches++;
    }
  }
}

// 一个口的帧起点：硬件消费本口 CFG_DONE，然后中断。
static void
M14Frame (M14_SIM *S, uint32_t Port)
{
  S->CfgDone &= ~(1u << Port);
  M14IsrOnly(S, Port);
}

// 一个源的 DPC（照 RkgDispVsyncFill）：按已生效的一笔排平面项，回项数。
static uint32_t
M14Dpc (const M14_SIM *S, uint32_t Src, RKG_DISP_MPO_VSYNC_ITEM *Item)
{
  RKG_DISP_MPO_VSYNC_IN Vs;
  uint32_t              i;

  memset(&Vs, 0, sizeof(Vs));
  Vs.CapsOn = 1u;
  Vs.MaxPlanes = RKG_DISP_MPO_MAX_PLANES;
  for (i = 0; i < RKG_DISP_MPO_MAX_PLANES; i++) {
    Vs.Id[i] = S->Scan[Src].Id[i];
  }
  return RkgDispCalcMpoVsyncPlanes(&Vs, Item, RKG_DISP_MPO_MAX_PLANES);
}

// 板上的扩展拓扑：源 0 → 端口 1、源 1 → 端口 0。
static void
M14Board (M14_SIM *S)
{
  memset(S, 0, sizeof(*S));
  S->Feed[0] = 1u;
  S->Feed[1] = 0u;
  S->Needed[0] = 0x2u;
  S->Needed[1] = 0x1u;
}

void
TestMpoCommit (void)
{
  RKG_DISP_MPO_VSYNC_ITEM Item[RKG_DISP_MPO_MAX_PLANES];
  M14_SIM                 S;
  uint32_t                N;

  Section("DSP-MPO-VSYNC commit");

  // ---- 写入 → CFG_DONE 未清 → 不完成；清 → 完成 ----
  M14Board(&S);
  M14Pend(&S, 0u, 0u, M14_SRC0_L0_ID, 0u, 0u);
  M14Pend(&S, 0u, 1u, M14_ID_A, M14_MST_A, 0u);
  Check(S.Tag[0] == 1 && S.Pend[0].Layers == 0x3u, "two layers in one call: one commit, tag %d, layers 0x%x", S.Tag[0],
        S.Pend[0].Layers);
  M14IsrOnly(&S, 1u);
  Check(S.Latches == 0u && S.Scan[0].Id[1] == 0u, "written but not published yet: not latched");
  M14Commit(&S, 0u, 1u);
  M14IsrOnly(&S, 1u);
  N = M14Dpc(&S, 0u, Item);
  Check(S.Latches == 0u && N == 0u, "published, CFG_DONE of port 1 still set (written after the frame start): not "
        "latched, nothing reported (%u item)", N);
  M14Frame(&S, 1u);
  N = M14Dpc(&S, 0u, Item);
  Check(S.Latches == 1u && N == 2u && Item[0].PresentId == M14_SRC0_L0_ID && Item[1].Layer == 1u &&
            Item[1].PresentId == M14_ID_A && S.Scan[0].Mst[1] == M14_MST_A,
        "port 1 CFG_DONE cleared after the commit: layer 0 = %llu and layer 1 = %llu latched together", Item[0].PresentId,
        Item[1].PresentId);
  // 端口 0 的帧起点读的是源 1 的记录，不碰源 0
  M14Frame(&S, 0u);
  Check(S.Scan[1].Id[0] == 0u && S.Scan[1].Id[1] == 0u && S.Latches == 1u,
        "the port 0 frame start reads source 1's record, not source 0's");

  // ---- 同一缓冲连续两次呈现：地址相同、编号 A → B；只在 B 那一笔生效之后才报 B ----
  M14Pend(&S, 0u, 1u, M14_ID_B, M14_MST_A, 0u);
  M14Commit(&S, 0u, 1u);
  M14IsrOnly(&S, 1u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[1].PresentId == M14_ID_A, "the same buffer presented again, its commit not latched: still "
        "reports %llu (an address compare would have confirmed %u early)", Item[1].PresentId, M14_ID_B);
  M14Frame(&S, 1u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[1].PresentId == M14_ID_B && Item[0].PresentId == M14_SRC0_L0_ID,
        "after its CFG_DONE clears: %llu reported, layer 0 kept (not listed in that call)", Item[1].PresentId);

  // ---- 另一个源的叠加平面不受影响 ----
  M14Pend(&S, 1u, 0u, M14_SRC1_L0_ID, 0u, 0u);
  M14Pend(&S, 1u, 1u, M14_SRC1_L1_ID, M14_SRC1_L1_MST, 0u);
  M14Commit(&S, 1u, 0u);
  M14Frame(&S, 0u);
  N = M14Dpc(&S, 1u, Item);
  Check(N == 2u && Item[0].PresentId == M14_SRC1_L0_ID && Item[1].PresentId == M14_SRC1_L1_ID,
        "source 1 on port 0: layer 0 = %llu, layer 1 = %llu", Item[0].PresentId, Item[1].PresentId);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[1].PresentId == M14_ID_B, "source 0 unchanged by source 1's commit");

  // ---- 平常的关窗：关窗那一笔编号 0，生效之后这一层不再报 ----
  M14Pend(&S, 0u, 1u, 0u, 0u, 1u);
  M14Commit(&S, 0u, 1u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[1].PresentId == M14_ID_B, "close written, not latched: layer 1 still %llu", Item[1].PresentId);
  M14Frame(&S, 1u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 1u && Item[0].Layer == 0u && S.Scan[0].Closed == 0u && S.Scan[0].Mst[1] == 0u,
        "close without a present id latched: layer 1 dropped, %u item (layer 0 only)", N);

  // ---- 同一帧里两次调用各翻一层：合成一笔，同一个帧起点生效、在同一张通知里 ----
  M14Pend(&S, 0u, 1u, M14_ID_A, M14_MST_A, 0u);
  M14Commit(&S, 0u, 1u);
  M14Pend(&S, 0u, 2u, M14_ID_B, M14_MST_B, 0u);
  M14Commit(&S, 0u, 1u);
  Check(S.Tag[0] == S.Commit[0] - 1, "the second call in the same frame keeps the first call's tag %d (published %d)",
        S.Tag[0], S.Commit[0]);
  M14Frame(&S, 1u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 3u && Item[1].PresentId == M14_ID_A && Item[2].Layer == 2u && Item[2].PresentId == M14_ID_B,
        "two calls, one frame: layers 1 and 2 latched together (%u items)", N);

  // ---- 复制：两个口都要在这一笔之后自清 ----
  memset(&S, 0, sizeof(S));
  S.Feed[0] = 0u;
  S.Feed[1] = 0u;
  S.Needed[0] = 0x3u;
  M14Pend(&S, 0u, 0u, M14_SRC0_L0_ID, 0u, 0u);
  M14Commit(&S, 0u, 0u);
  S.CfgDone |= 0x2u;                               // 同一笔也写了端口 1 与它的 CFG_DONE
  M14Frame(&S, 0u);
  Check(S.Latches == 0u && S.Scan[0].Id[0] == 0u, "clone: port 0 latched, port 1 not yet: not confirmed");
  M14Frame(&S, 1u);
  Check(S.Latches == 1u && S.Scan[0].Id[0] == M14_SRC0_L0_ID, "clone: both ports latched: confirmed (%llu)",
        S.Scan[0].Id[0]);

  // ---- 板上三个缓冲轮转（层 1 每帧一笔，编号 19968 起、地址三块轮转）：每一笔都在它自己的帧起点之后才报，
  //      写在帧起点与中断之间的那一笔晚一帧 ----
  {
    static const uint64_t Mst3[3] = { M14_MST_A, M14_MST_B, M14_SRC1_L1_MST };
    uint64_t              Id;
    uint32_t              k;

    M14Board(&S);
    for (k = 0u; k < 8u; k++) {
      Id = M14_ID_A + k;
      M14Pend(&S, 0u, 1u, Id, Mst3[k % 3u], 0u);
      M14Commit(&S, 0u, 1u);
      if ((k % 4u) == 3u) {
        M14IsrOnly(&S, 1u);                        // 这一笔写在帧起点之后：本帧中断不锁存
        N = M14Dpc(&S, 0u, Item);
        Check(N == 1u && Item[0].Layer == 1u && Item[0].PresentId == Id - 1u,
              "rotation frame %u: written after the frame start, still reports %llu", k, Item[0].PresentId);
      }
      M14Frame(&S, 1u);
      N = M14Dpc(&S, 0u, Item);
      Check(N == 1u && Item[0].Layer == 1u && Item[0].PresentId == Id && S.Scan[0].Mst[1] == Mst3[k % 3u],
            "rotation frame %u: present id %llu reported after its frame start (mst %08llX)", k, Item[0].PresentId,
            (unsigned long long)S.Scan[0].Mst[1]);
    }
    Check(S.Latches == 8u && S.Tag[0] == 0, "rotation: 8 commits, 8 latches, nothing left pending (%u)", S.Latches);
  }

  // ---- 口关着：需要确认的口为 0。写组已发布时，另一个还在出帧的口的中断把这一笔整笔搬成已生效，层 0 与叠加层
  //      同一笔；还没发布时不搬 ----
  M14Board(&S);
  S.Needed[0] = 0u;                                // 源 0 喂的端口 1 关了；端口 0（源 1）还在出帧
  M14Pend(&S, 0u, 0u, M14_SRC0_L0_ID, 0u, 0u);
  M14Pend(&S, 0u, 1u, M14_ID_A, M14_MST_A, 0u);
  M14Frame(&S, 0u);
  Check(S.Latches == 0u && S.Tag[0] != 0, "port 1 powered off, the commit not published yet: the port 0 interrupt does "
        "not latch it");
  M14Commit(&S, 0u, 2u);
  M14Frame(&S, 0u);
  N = M14Dpc(&S, 0u, Item);
  Check(S.Latches == 1u && S.Tag[0] == 0 && N == 2u && Item[0].PresentId == M14_SRC0_L0_ID &&
            Item[1].PresentId == M14_ID_A,
        "port 1 powered off, published: the port 0 interrupt latches source 0's commit whole, layer 0 = %llu and "
        "layer 1 = %llu in one report", Item[0].PresentId, Item[1].PresentId);
  S.Needed[0] = 0x2u;
  M14Pend(&S, 0u, 1u, M14_ID_B, M14_MST_B, 0u);
  M14Commit(&S, 0u, 1u);
  M14Frame(&S, 1u);
  Check(S.Latches == 2u && S.Scan[0].Id[1] == M14_ID_B, "the port is back: the next commit latches at its frame start");
  // 口刚进需要确认的集合、锁存序号还是很久以前的：等它自己的帧起点
  S.Needed[0] = 0x3u;
  S.Latch[0][0] = -5;
  M14Pend(&S, 0u, 1u, M14_ID_B, M14_MST_B, 0u);
  M14Commit(&S, 0u, 1u);
  S.CfgDone |= 0x1u;
  M14Frame(&S, 1u);
  Check(S.Latches == 2u, "clone just entered, port 0 still holds a stale latch: not latched yet");
  S.Feed[0] = 0u;
  M14Frame(&S, 0u);
  Check(S.Latches == 3u && S.Scan[0].Id[1] == M14_ID_B, "port 0 latched as well: latched");

  // ---- 写组序号回绕：发布序号 -1 时下一笔打标 0 改取 1 ----
  M14Board(&S);
  S.Commit[0] = -1;
  M14Pend(&S, 0u, 1u, M14_ID_A, M14_MST_A, 0u);
  Check(S.Tag[0] == 1, "published -1: the tag skips 0 and takes 1 (%d)", S.Tag[0]);
  M14Commit(&S, 0u, 1u);
  M14Frame(&S, 1u);
  Check(S.Latches == 0u, "after one publish (0) the tag 1 is not latched yet");
  M14Pend(&S, 0u, 2u, M14_ID_B, M14_MST_B, 0u);
  M14Commit(&S, 0u, 1u);
  M14Frame(&S, 1u);
  Check(S.Latches == 1u && S.Scan[0].Id[1] == M14_ID_A && S.Scan[0].Id[2] == M14_ID_B,
        "after the next publish: both layers latched");

  // ---- 口关着或源不可见：叠加层一笔不写，编号直接记成已生效（照 RkgDispMpoRecordScanned，判据 RkgDispCalcMpoRecordDirect，
  //      翻页本体、只换叠加平面那一路与关掉的层的记账共用）。板上扩展拓扑：源 0 → 端口 1 ----
  Check(RkgDispCalcMpoRecordDirect(1u, 0u, 0u, 0u) == 0u, "port 1 lit, source visible: the overlay is written, not direct");
  Check(RkgDispCalcMpoRecordDirect(1u, 0u, 0u, 1u) == 1u && RkgDispCalcMpoRecordDirect(0u, 0u, 0u, 1u) == 1u,
        "source not visible: direct on either port");
  Check(RkgDispCalcMpoRecordDirect(1u, 0u, 1u, 0u) == 1u && RkgDispCalcMpoRecordDirect(1u, 1u, 0u, 0u) == 0u &&
            RkgDispCalcMpoRecordDirect(0u, 1u, 0u, 0u) == 1u,
        "only the port's own power-off state counts (port 1 off: direct; port 0 off: port 1 still written)");
  Check(RkgDispCalcMpoRecordDirect(2u, 0u, 0u, 0u) == 1u && RkgDispCalcMpoRecordDirect(0xFFFFFFFFu, 0u, 0u, 0u) == 1u,
        "the source feeds no port (port 2, 0xffffffff): direct");
  {
    M14_SIM H;

    M14Board(&H);
    if (RkgDispCalcMpoRecordDirect(1u, 0u, 0u, 1u) != 0u) {
      RKG_DISP_MPO_SET Hid;

      memset(&Hid, 0, sizeof(Hid));
      RkgDispCalcMpoSetPut(&Hid, 1u, M14_ID_A, 0u, 0u);
      RkgDispCalcMpoSetLatch(&Hid, &H.Scan[0]);
    }
    N = M14Dpc(&H, 0u, Item);
    Check(H.Tag[0] == 0 && H.Latches == 0u && N == 1u && Item[0].PresentId == M14_ID_A && H.Scan[0].Mst[1] == 0u,
          "source 0 hidden: layer 1 = %llu recorded as latched without a frame start (nothing pending, address 0)",
          Item[0].PresentId);
  }

  // ---- 被拒（零写入）：不等帧起点直接合进已生效的一笔（照 RkgDispMpoScanPut） ----
  {
    RKG_DISP_MPO_SET Ref;

    memset(&Ref, 0, sizeof(Ref));
    RkgDispCalcMpoSetPut(&Ref, 1u, M14_ID_B, 0u, 0u);
    RkgDispCalcMpoSetLatch(&Ref, &S.Scan[0]);
    N = M14Dpc(&S, 0u, Item);
    Check(N == 2u && Item[1].PresentId == M14_ID_B && S.Scan[0].Mst[1] == 0u,
          "refused flip: recorded straight as latched, layer 1 = %llu reported at the next vsync (address 0, nothing "
          "was written)", Item[1].PresentId);
  }
}

// =====================================================================================================================
// DSP-MPO-VSYNC wait：平面集合与 500 ms 等待行的判据
// =====================================================================================================================
// 时刻取板上那一次的日志（100 ns 单位，与日志行首同一个钟）：开发板实测，探针设备销毁在 2329.927528 s，超时恢复之前的
// CollectDbgInfo 在 2332.911645 s，编号 19968 那一条通过行在 2328.518754 s。最后一次叠加翻页的收下时刻取 2329.920000 s、
// 编号 19969 [推断: 板上通过行限频，那一次没有行]；上一次报出的是 19968。
#define M15_T(s, us)   ((uint64_t)(s) * 10000000ull + (uint64_t)(us) * 10ull)

void
TestMpoWait (void)
{
  RKG_DISP_MPO_WAIT_IN W;
  RKG_DISP_MPO_SET     Pend;
  RKG_DISP_MPO_SET     Scan;
  uint32_t             Ms;

  Section("DSP-MPO-VSYNC wait");

  // ---- 开着的叠加层（位 0 = 层 1） ----
  memset(&Pend, 0, sizeof(Pend));
  memset(&Scan, 0, sizeof(Scan));
  Scan.Id[1] = M14_ID_A;
  Scan.Mst[1] = M14_MST_A;
  Check(RkgDispCalcMpoSetOpen(&Pend, &Scan) == 0x1u, "a latched overlay flip: open");
  RkgDispCalcMpoSetPut(&Pend, 1u, M14_ID_B, M14_MST_B, 0u);
  Check(RkgDispCalcMpoSetOpen(&Pend, &Scan) == 0x1u, "a newer flip pending: open");
  memset(&Scan, 0, sizeof(Scan));
  Check(RkgDispCalcMpoSetOpen(&Pend, &Scan) == 0x1u, "the first flip, not latched yet: open");
  RkgDispCalcMpoSetPut(&Pend, 1u, 0u, 0u, 1u);
  Scan.Id[1] = M14_ID_B;
  Check(RkgDispCalcMpoSetOpen(&Pend, &Scan) == 0x0u, "close pending: closed");
  memset(&Pend, 0, sizeof(Pend));
  Scan.Closed = 0x2u;
  Check(RkgDispCalcMpoSetOpen(&Pend, &Scan) == 0x0u, "close latched (its present id still reported): closed");
  Scan.Closed = 0u;
  Scan.Id[2] = M14_ID_A;
  Check(RkgDispCalcMpoSetOpen(&Pend, &Scan) == 0x3u, "layers 1 and 2 latched open: 0x3");
  memset(&Scan, 0, sizeof(Scan));
  Check(RkgDispCalcMpoSetOpen(&Pend, &Scan) == 0x0u, "no record (withdrawn or never opened): closed");
  Check(RkgDispCalcMpoSetOpen(NULL, &Scan) == 0u && RkgDispCalcMpoSetOpen(&Pend, NULL) == 0u, "null input: 0");

  // ---- 500 ms 等待行 ----
  memset(&W, 0, sizeof(W));
  W.AccId = M14_ID_B;
  W.AccT = M15_T(2329, 920000);
  W.DoneId = M14_ID_A;
  W.Now = M15_T(2330, 419000);
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u && Ms == 499u, "%u handed over 499 ms ago: no line yet (%u ms)",
        M14_ID_B, Ms);
  W.Now = M15_T(2330, 420000);
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 1u && Ms == 500u, "500 ms and still not reported: one line (%u ms)", Ms);
  W.Now = M15_T(2332, 911645);                   // CollectDbgInfo 那一刻
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 1u && Ms == 2991u,
        "at the board's CollectDbgInfo time the wait is %u ms (the system times out at about 2 s)", Ms);
  W.WarnedId = M14_ID_B;
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u, "the same id is written once only");
  W.WarnedId = 0u;
  W.DoneId = M14_ID_B;
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u, "reported: no line");
  // 平常的每一帧：收下之后下一个垂直同步就报出，再久也不写
  W.DoneId = M14_ID_A;
  W.AccId = M14_ID_A;
  W.AccT = M15_T(2328, 518754);                  // 板上 19968 那一条通过行的时刻
  W.Now = M15_T(2338, 518754);
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u, "a reported id never makes a line, even 10 s later");
  // 同一源两行至少隔 1 秒
  W.AccId = M14_ID_B;
  W.AccT = M15_T(2329, 920000);
  W.Now = M15_T(2330, 900000);
  W.LastLogT = M15_T(2330, 0);
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u, "another line on this source 0.9 s ago: held back");
  W.LastLogT = M15_T(2329, 900000);
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 1u, "the last line on this source was 1.0 s ago: written");
  // 入参
  W.LastLogT = 0u;
  W.AccT = 0u;
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u, "no time recorded yet: no line");
  W.AccT = M15_T(2331, 0);
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u, "the clock reads earlier than the hand-over: no line");
  W.AccId = 0u;
  W.AccT = M15_T(2329, 920000);
  Check(RkgDispCalcMpoWaitLate(&W, &Ms) == 0u, "nothing handed over on this layer: no line");
  Check(RkgDispCalcMpoWaitLate(NULL, &Ms) == 0u && Ms == 0u, "null input: no line");
  W.AccId = M14_ID_B;
  W.Now = M15_T(2330, 420000);
  Check(RkgDispCalcMpoWaitLate(&W, NULL) == 1u, "null WaitMs: the conclusion alone");
}

// =====================================================================================================================
// DSP-MPO-VSYNC close id：关层那一笔给关掉的平面带的 PresentId
// =====================================================================================================================
// 板上那两次（开发板实测，两屏扩展、DeskCluster = 3、Mpo = 1）：
//   源 0 接端口 1（叠加窗口 ESMART0）：层 1 最后交出并报完成的是 20012；关层那一笔 2 个平面，层 0 编号 625、地址
//   0xd8bc4000，层 1 enabled 0、present id 20013；约 3 秒后超时恢复。
//   源 1 接端口 0（叠加窗口 CLUSTER3）：层 1 最后是 1333；关层那一笔层 0 编号 808、地址 0xd7409000，层 1 present id 1334。
// 关层之前层 0 正在扫的编号没有行（静止时 dwm 不翻层 0）：取 624、807 [推断]。
// 关层那一笔的写法照驱动：窗口开着时关窗那一处先把这一层记成关掉、编号 0（RkgDispMpoClosePort），DDI 入口再把这一笔
// 给它的编号补进同一笔（RkgDispMpoCallRecord）；层 0 由翻页本体记。模型与纯函数同 M14。
#define M16_S0_L0_OLD    624u
#define M16_S0_L0_ID     625u
#define M16_S0_L1_LAST   20012u
#define M16_S0_CLOSE     20013u
#define M16_S1_L0_OLD    807u
#define M16_S1_L0_ID     808u
#define M16_S1_L1_LAST   1333u
#define M16_S1_CLOSE     1334u

// 一个源层 1 开着、已生效在 Last，层 0 已生效在 L0Old。
static void
M16Open (M14_SIM *S, uint32_t Src, uint64_t Last, uint64_t L0Old)
{
  memset(&S->Scan[Src], 0, sizeof(S->Scan[Src]));
  S->Scan[Src].Id[0] = L0Old;
  S->Scan[Src].Id[1] = Last;
  S->Scan[Src].Mst[1] = M14_MST_A;
}

// 一整笔关层：写、发布，帧起点之前一张通知、帧起点之后三张。
static void
M16CloseRun (M14_SIM *S, uint32_t Src, uint32_t Port, uint64_t L0Id, uint64_t CloseId, uint64_t Last)
{
  RKG_DISP_MPO_VSYNC_ITEM Item[RKG_DISP_MPO_MAX_PLANES];
  uint32_t                N;

  M14Pend(S, Src, 0u, L0Id, 0u, 0u);               // 翻页本体：层 0 的新一帧
  M14Pend(S, Src, 1u, 0u, 0u, 1u);                 // 关窗那一处：关掉、编号 0
  M14Pend(S, Src, 1u, CloseId, 0u, 1u);            // DDI 入口：补上这一笔给关掉的层的编号
  M14Commit(S, Src, Port);
  M14IsrOnly(S, Port);
  N = M14Dpc(S, Src, Item);
  Check(N == 2u && Item[0].PresentId != L0Id && Item[1].PresentId == Last,
        "source %u before the frame start: layer 1 still reports %llu, the close id is not reported early", Src,
        Item[1].PresentId);
  M14Frame(S, Port);
  N = M14Dpc(S, Src, Item);
  Check(N == 2u && Item[0].PresentId == L0Id && Item[1].Layer == 1u && Item[1].PresentId == CloseId,
        "source %u, the vsync the close takes effect: layer 0 = %llu and layer 1 = %llu in one report", Src,
        Item[0].PresentId, Item[1].PresentId);
  M14Frame(S, Port);
  N = M14Dpc(S, Src, Item);
  Check(N == 2u && Item[1].PresentId == CloseId,
        "source %u, the next vsync without a new commit: the same commit is reported again (%llu)", Src,
        Item[1].PresentId);
  // 下一笔只提层 0：关掉的层不在这一笔里，生效后去掉
  M14Pend(S, Src, 0u, L0Id + 1u, 0u, 0u);
  M14Commit(S, Src, Port);
  M14Frame(S, Port);
  N = M14Dpc(S, Src, Item);
  Check(N == 1u && Item[0].Layer == 0u && Item[0].PresentId == L0Id + 1u,
        "source %u, the next commit (layer 0 only) latched: layer 1 is no longer reported (%u item)", Src, N);
}

void
TestMpoCloseId (void)
{
  RKG_DISP_MPO_VSYNC_ITEM Item[RKG_DISP_MPO_MAX_PLANES];
  RKG_DISP_MPO_SET        Pend;
  RKG_DISP_MPO_SET        Scan;
  M14_SIM                 S;
  uint32_t                N;

  Section("DSP-MPO-VSYNC close id");

  // ---- 纯函数：关掉的层带编号时照报，下一笔没提它时去掉；没有编号时生效即去掉 ----
  memset(&Pend, 0, sizeof(Pend));
  memset(&Scan, 0, sizeof(Scan));
  Scan.Id[1] = M16_S0_L1_LAST;
  Scan.Mst[1] = M14_MST_A;
  RkgDispCalcMpoSetPut(&Pend, 0u, M16_S0_L0_ID, 0u, 0u);
  RkgDispCalcMpoSetPut(&Pend, 1u, M16_S0_CLOSE, M14_MST_B, 1u);
  Check(Pend.Layers == 0x3u && Pend.Closed == 0x2u && Pend.Mst[1] == 0u,
        "a closed layer: listed, marked closed, no address (mst 0x%llx)", (unsigned long long)Pend.Mst[1]);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[0] == M16_S0_L0_ID && Scan.Id[1] == M16_S0_CLOSE && Scan.Closed == 0x2u && Scan.Mst[1] == 0u,
        "latched: layer 0 = %llu, layer 1 = %llu (closed)", (unsigned long long)Scan.Id[0],
        (unsigned long long)Scan.Id[1]);
  memset(&Pend, 0, sizeof(Pend));
  RkgDispCalcMpoSetPut(&Pend, 0u, M16_S0_L0_ID + 1u, 0u, 0u);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[1] == 0u && Scan.Closed == 0u && Scan.Id[0] == M16_S0_L0_ID + 1u,
        "the next commit without layer 1 latched: the closed layer is dropped");
  memset(&Pend, 0, sizeof(Pend));
  Scan.Id[1] = M16_S0_L1_LAST;
  RkgDispCalcMpoSetPut(&Pend, 1u, 0u, 0u, 1u);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[1] == 0u && Scan.Closed == 0u, "a close without a present id latched: dropped at once");
  memset(&Pend, 0, sizeof(Pend));
  RkgDispCalcMpoSetPut(&Pend, 1u, M16_S0_CLOSE, 0u, 1u);
  RkgDispCalcMpoSetPut(&Pend, 1u, M16_S0_CLOSE + 1u, M14_MST_A, 0u);
  Check(Pend.Closed == 0u && Pend.Mst[1] == M14_MST_A && Pend.Id[1] == M16_S0_CLOSE + 1u,
        "reopened in the same commit: the open record replaces the close");
  RkgDispCalcMpoSetPut(&Pend, 0u, M16_S0_L0_ID, 0u, 1u);
  Check((Pend.Closed & 1u) == 0u, "layer 0 is never marked closed (its id decides the notification type)");
  RkgDispCalcMpoSetPut(&Pend, RKG_DISP_MPO_MAX_PLANES, 1u, 1u, 0u);
  RkgDispCalcMpoSetPut(NULL, 1u, 1u, 1u, 0u);
  RkgDispCalcMpoSetLatch(NULL, &Scan);
  RkgDispCalcMpoSetLatch(&Pend, NULL);
  Check(Pend.Layers == 0x3u, "layer out of range or null input: nothing changes");

  // ---- 板上两次：源 0 接端口 1、源 1 接端口 0 ----
  M14Board(&S);
  M16Open(&S, 0u, M16_S0_L1_LAST, M16_S0_L0_OLD);
  M16Open(&S, 1u, M16_S1_L1_LAST, M16_S1_L0_OLD);
  M16CloseRun(&S, 0u, 1u, M16_S0_L0_ID, M16_S0_CLOSE, M16_S0_L1_LAST);
  N = M14Dpc(&S, 1u, Item);
  Check(N == 2u && Item[0].PresentId == M16_S1_L0_OLD && Item[1].PresentId == M16_S1_L1_LAST,
        "source 1 on port 0 is untouched by source 0's close: layer 1 = %llu", Item[1].PresentId);
  M16CloseRun(&S, 1u, 0u, M16_S1_L0_ID, M16_S1_CLOSE, M16_S1_L1_LAST);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 1u && Item[0].PresentId == M16_S0_L0_ID + 1u, "source 0 is untouched by source 1's close");

  // ---- 层已经关着又来一笔关层（不写关窗，只有 DDI 入口记编号）：同一判据，与同一笔的层 0 一起报 ----
  // 编号接着板上源 1 那一次往下取 [推断: 这一种板上没出现过]
  M14Pend(&S, 1u, 0u, M16_S1_L0_ID + 2u, 0u, 0u);
  M14Pend(&S, 1u, 1u, M16_S1_CLOSE + 1u, 0u, 1u);
  M14Commit(&S, 1u, 0u);
  M14Frame(&S, 0u);
  N = M14Dpc(&S, 1u, Item);
  Check(N == 2u && Item[0].PresentId == M16_S1_L0_ID + 2u && Item[1].PresentId == M16_S1_CLOSE + 1u,
        "already closed, closed again: %llu reported with its own layer 0 (%llu)", Item[1].PresentId, Item[0].PresentId);

  // ---- 探针进出的整段（第一个口，源 0 → 端口 0；编号接着 M19 板上那一次 [推断: 退出那几笔板上没有行]）：
  //      层 0 关、层 1 开 → 层 0 开、层 1 关（带编号）→ 只有层 0 → 层 1 再开 ----
  {
    static const struct { uint64_t L0; uint32_t L0Off; uint64_t L1; uint32_t L1Op; uint32_t Items; uint64_t Rep1; } Step[] = {
      { 984u, 1u, 19970u, 1u, 2u, 19970u },   // 只显示叠加层（-dflip）
      { 985u, 1u, 19971u, 1u, 2u, 19971u },
      { 986u, 0u, 19972u, 2u, 2u, 19972u },   // 退出：层 0 开、层 1 关掉并带编号
      { 987u, 0u, 0u, 0u, 1u, 0u },           // 之后只有层 0：关掉的层去掉
      { 988u, 0u, 19973u, 1u, 2u, 19973u },   // 层 1 再开
      { 989u, 0u, 0u, 3u, 1u, 0u },           // 普通翻页关掉叠加窗口（编号 0）
    };
    uint32_t k;

    memset(&S, 0, sizeof(S));
    S.Needed[0] = 0x1u;
    for (k = 0u; k < sizeof(Step) / sizeof(Step[0]); k++) {
      M14Pend(&S, 0u, 0u, Step[k].L0, 0u, Step[k].L0Off);
      if (Step[k].L1Op == 1u) {
        M14Pend(&S, 0u, 1u, Step[k].L1, M14_MST_A, 0u);
      } else if (Step[k].L1Op == 2u) {
        M14Pend(&S, 0u, 1u, 0u, 0u, 1u);           // 关窗那一处
        M14Pend(&S, 0u, 1u, Step[k].L1, 0u, 1u);   // DDI 入口补编号
      } else if (Step[k].L1Op == 3u) {
        M14Pend(&S, 0u, 1u, 0u, 0u, 1u);
      }
      M14Commit(&S, 0u, 0u);
      M14Frame(&S, 0u);
      N = M14Dpc(&S, 0u, Item);
      Check(N == Step[k].Items && Item[0].Layer == 0u && Item[0].PresentId == Step[k].L0,
            "probe step %u: %u item(s), layer 0 = %llu", k, N, Item[0].PresentId);
      Check(N < 2u || (Item[1].Layer == 1u && Item[1].PresentId == Step[k].Rep1),
            "probe step %u: layer 1 = %llu (want %llu)", k, (N >= 2u) ? Item[1].PresentId : 0ull,
            (unsigned long long)Step[k].Rep1);
    }
    Check(S.Scan[0].Closed == 0u && S.Scan[0].Id[1] == 0u && S.Latches == 6u,
          "probe run: 6 commits latched, layer 1 has no record at the end");
  }

  // ---- 关层那一笔被拒（零写入）：平面表里的编号直接记成已生效，层 0 与关掉的层在同一张通知里 ----
  M14Board(&S);
  M16Open(&S, 0u, M16_S0_L1_LAST, M16_S0_L0_OLD);
  memset(&Pend, 0, sizeof(Pend));
  RkgDispCalcMpoSetPut(&Pend, 0u, M16_S0_L0_ID, 0u, 0u);
  RkgDispCalcMpoSetPut(&Pend, 1u, M16_S0_CLOSE, 0u, 1u);
  RkgDispCalcMpoSetLatch(&Pend, &S.Scan[0]);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[0].PresentId == M16_S0_L0_ID && Item[1].PresentId == M16_S0_CLOSE,
        "refused close call: layer 0 = %llu and layer 1 = %llu reported at the next vsync", Item[0].PresentId,
        Item[1].PresentId);
}

// =====================================================================================================================
// DSP-MPO-FLIP refuse：多平面入口的拒绝之后照常报完成
// =====================================================================================================================
// 板的输入（开发板实测）：
//   * 第一个口那次两平面提交：层 0 present id 625、地址 0xd8bc4000（段 2）；层 1 提了而关着，present id 20013；
//     源 1 接端口 0 的那一笔：层 0 808、地址 0xd7409000，层 1 1334（docs/display/mpo/plane-vsync/design.md
//     的"关层编号"）；
//   * 被拒的那一笔：源 1、1 个平面、层 0、InputFlags 0x5、present id 1、段 0、地址 0（23-wf3-klog.txt）。
// 被拒时一笔寄存器都不写，但要把平面表里每一层的编号记成已扫：层 0 的那份让类型 10 的通知带上层 0 的编号，
// 叠加层记进 MpoScanId。这里核四样：
//   1. 从平面表算出记哪些层、记哪个编号（RkgDispCalcMpoRefusePlan，输入是板上那几张表的原值）；
//   2. 平面表读不读得出来（RkgDispCalcMpoCallReadable）：读不出来时保留 STATUS_INVALID_PARAMETER；
//   3. 每一支多平面拒绝的记账与通知：返回值、层 0 的编号、源记录（RkgDispCalcFlipRefuseApply）、两个图层出现在
//      同一张通知里；
//   4. 完成报一次：同一份记录第二次算出的通知与第一次逐项相同，某一层的编号在通知里只占一项。
#define M17_VSYNC_MPO2  10u   // DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2（dispout_calc.c 的同值）

// 板上的三张平面表（段与地址取日志与 gpudiag 的原值；InputFlags 的原值 0x5 = 开着加两个未用位）。
static void
M17BoardCloseTable (RKG_DISP_MPO_REFUSE_TABLE *T)
{
  memset(T, 0, sizeof(*T));
  T->Count = 2u;
  T->P[0].Layer = 0u; T->P[0].InFlags = 0x5u; T->P[0].PresentId = 625u; T->P[0].Contexts = 1u;
  T->P[0].Segment = 2u; T->P[0].Addr = 0xd8bc4000ull;
  T->P[1].Layer = 1u; T->P[1].InFlags = 0x0u; T->P[1].PresentId = 20013u; T->P[1].Contexts = 0u;
}

static void
M17BoardSource1Table (RKG_DISP_MPO_REFUSE_TABLE *T)
{
  memset(T, 0, sizeof(*T));
  T->Count = 2u;
  T->P[0].Layer = 0u; T->P[0].InFlags = 0x5u; T->P[0].PresentId = 808u; T->P[0].Contexts = 1u;
  T->P[0].Segment = 2u; T->P[0].Addr = 0xd7409000ull;
  T->P[1].Layer = 1u; T->P[1].InFlags = 0x0u; T->P[1].PresentId = 1334u; T->P[1].Contexts = 0u;
}

// 被拒的那一笔（开发板实测）：1 个平面、层 0、InputFlags 0x5、present id 1、段 0、地址 0。
static void
M17BoardRefusedTable (RKG_DISP_MPO_REFUSE_TABLE *T)
{
  memset(T, 0, sizeof(*T));
  T->Count = 1u;
  T->P[0].Layer = 0u; T->P[0].InFlags = 0x5u; T->P[0].PresentId = 1u; T->P[0].Contexts = 1u;
  T->P[0].Segment = 0u; T->P[0].Addr = 0u;
}

void
TestMpoRefuse (void)
{
  RKG_DISP_MPO_REFUSE_TABLE T;
  RKG_DISP_MPO_ALLOW_IN     Allow;
  RKG_DISP_MPO_LS_PLANE     Ls[3];
  RKG_DISP_MPO_LAYER_SET    Set;
  RKG_DISP_MPO_VSYNC_IN     VIn;
  RKG_DISP_MPO_VSYNC_ITEM   VItem[RKG_DISP_MPO_MAX_PLANES];
  RKG_DISP_FLIP_REFUSE      Plan;
  RKG_DISP_FLIP_REFUSE_IN   In;
  RKG_DISP_FLIP_BRANCH      Br;
  RKG_DISP_FLIP_BRANCH_IN   BIn;
  RKG_DISP_FLIP_RECORD      Rec;
  RKG_DISP_MPO_WIN_IN       Win;
  RKG_DISP_MPO_WIN_PLAN     WinPlan;
  uint64_t                  Id[RKG_DISP_MPO_MAX_PLANES];
  uint64_t                  IdAgain[RKG_DISP_MPO_MAX_PLANES];
  uint64_t                  DeskAddr;
  uint64_t                  DeskPresentId;
  uint32_t                  DeskSegment;
  uint32_t                  Allowed;
  uint32_t                  N;
  uint32_t                  Matches;
  uint32_t                  R;
  uint32_t                  Bad;
  uint32_t                  i;

  Section("DSP-MPO-FLIP refuse");

  // ---- 1. 板上那几张平面表：记哪些层、记哪个编号 ----
  M17BoardCloseTable(&T);
  RkgDispCalcMpoRefusePlan(&T, Id, &DeskSegment, &DeskAddr, &DeskPresentId);
  Check(Id[0] == 625u && Id[1] == 20013u && Id[2] == 0u && DeskSegment == 2u && DeskAddr == 0xd8bc4000ull &&
            DeskPresentId == 625u,
        "board call on port 1 (layer 0 id 625 at 0xd8bc4000, layer 1 closed with id 20013): both ids, desk layer 0 "
        "kept");
  M17BoardSource1Table(&T);
  RkgDispCalcMpoRefusePlan(&T, Id, &DeskSegment, &DeskAddr, &DeskPresentId);
  Check(Id[0] == 808u && Id[1] == 1334u && DeskSegment == 2u && DeskAddr == 0xd7409000ull && DeskPresentId == 808u,
        "board call on port 0 (layer 0 id 808 at 0xd7409000, layer 1 id 1334): both ids, desk layer 0 kept");
  M17BoardRefusedTable(&T);
  RkgDispCalcMpoRefusePlan(&T, Id, &DeskSegment, &DeskAddr, &DeskPresentId);
  Check(Id[0] == 1u && Id[1] == 0u && DeskSegment == 0u && DeskAddr == 0u && DeskPresentId == 1u,
        "the refused board call (InputFlags 0x5, present id 1, segment 0, address 0): id 1 recorded, address 0 kept");
  // 只提叠加层：层 0 不在表里，三项都是 0（层 0 的已扫记录不能被清掉）。
  M17BoardCloseTable(&T);
  T.Count = 1u;
  T.P[0] = T.P[1];
  RkgDispCalcMpoRefusePlan(&T, Id, &DeskSegment, &DeskAddr, &DeskPresentId);
  Check(Id[0] == 0u && Id[1] == 20013u && DeskSegment == 0u && DeskAddr == 0u && DeskPresentId == 0u,
        "an overlay-only call: layer 1 recorded, layer 0's three fields are 0");
  // 层 0 提了而关着：编号照记（翻页项的位图里有它），但段与地址不取它。
  M17BoardCloseTable(&T);
  T.P[0].InFlags = 0x4u;
  RkgDispCalcMpoRefusePlan(&T, Id, &DeskSegment, &DeskAddr, &DeskPresentId);
  Check(Id[0] == 625u && DeskSegment == 0u && DeskAddr == 0u && DeskPresentId == 0u,
        "a closed layer 0: its id is recorded but its address is not used as the desk address");
  // 层号越界不占一层；同一层两次时后面的覆盖前面的；空表全 0；项数超过三层时只读三层。
  M17BoardCloseTable(&T);
  T.P[0].Layer = 3u;
  T.Count = 1u;
  RkgDispCalcMpoRefusePlan(&T, Id, NULL, NULL, NULL);
  Check(Id[0] == 0u && Id[1] == 0u && Id[2] == 0u, "layer 3 is out of range: nothing recorded");
  M17BoardCloseTable(&T);
  T.P[1].Layer = 0u; T.P[1].PresentId = 626u;
  RkgDispCalcMpoRefusePlan(&T, Id, NULL, NULL, NULL);
  Check(Id[0] == 626u, "the same layer twice: the later entry wins (%llu)", (unsigned long long)Id[0]);
  RkgDispCalcMpoRefusePlan(NULL, Id, &DeskSegment, &DeskAddr, &DeskPresentId);
  Check(Id[0] == 0u && Id[1] == 0u && Id[2] == 0u && DeskSegment == 0u && DeskAddr == 0u && DeskPresentId == 0u,
        "a null table: nothing recorded");
  M17BoardSource1Table(&T);
  RkgDispCalcMpoRefusePlan(&T, NULL, NULL, NULL, NULL);
  Check(1, "a null output set is ignored without a crash");

  // ---- 2. 平面表读不读得出来 ----
  Check(RkgDispCalcMpoCallReadable(3u, 2u, 0u, 0xFFFFFFFFu, 0u) == 1u, "version 3, two planes, none null: readable");
  Check(RkgDispCalcMpoCallReadable(3u, 0u, 1u, 0xFFFFFFFFu, 0u) == 1u,
        "version 3, plane count 0 (plane off): readable, there is nothing to read");
  Check(RkgDispCalcMpoCallReadable(1u, 1u, 1u, 0xFFFFFFFFu, 1u) == 1u,
        "version 1 has no plane table: readable (segment and address come in the argument)");
  Check(RkgDispCalcMpoCallReadable(3u, 1u, 1u, 0xFFFFFFFFu, 0u) == 0u, "a null plane table: not readable");
  Check(RkgDispCalcMpoCallReadable(3u, 4u, 0u, 0xFFFFFFFFu, 0u) == 0u, "more planes than a port has (3): not readable");
  Check(RkgDispCalcMpoCallReadable(3u, 2u, 0u, 1u, 0u) == 0u, "plane 1 is null: not readable");
  Check(RkgDispCalcMpoCallReadable(3u, 2u, 0u, 2u, 0u) == 1u,
        "a null index beyond the plane count: the table itself is readable");
  Check(RkgDispCalcMpoCallReadable(3u, 1u, 0u, 0xFFFFFFFFu, RKG_DISP_MPO_SRC_COUNT) == 0u &&
            RkgDispCalcMpoCallReadable(3u, 1u, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu) == 0u,
        "a source out of range (including D3DDDI_ID_UNINITIALIZED) has no record: not readable");

  // ---- 3. 各支多平面拒绝的记账与通知 ----
  // 每一支先用真核对得出拒绝，再核记账：返回 0（STATUS_SUCCESS）、层 0 编号入已扫、源记录的待确认项清 0。
  Bad = 0u;
  for (i = 0u; i < 5u; i++) {
    uint32_t Reject = 0u;
    uint64_t DeskId = 0u;

    M17BoardCloseTable(&T);
    memset(&In, 0, sizeof(In));
    memset(&Plan, 0, sizeof(Plan));
    memset(&Rec, 0xEE, sizeof(Rec));
    Rec.PendingPa = 0xd8bc4000ull;
    Rec.PendingPresentId = 20012u;
    In.Addr = 0xd8bc4000ull;
    In.Pa = 0xd8bc4000ull;
    In.PresentId = 625u;
    In.Targets = 0x1u;
    In.ReadyMask = 0x1u;
    switch (i) {
      case 0u:
        // 放行数：探测档（Mpo = 2）拒绝三个平面，原因 "probe mode"。
        memset(&Allow, 0, sizeof(Allow));
        Allow.Planes = 3u;
        Allow.Mode = 2u;
        Reject = (RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_PROBE) ? 1u : 0u;
        break;
      case 1u:
        // 放行数：开关 0 只放行一个平面。
        memset(&Allow, 0, sizeof(Allow));
        Allow.Planes = 2u;
        Allow.Mode = 0u;
        Reject = (RkgDispCalcMpoPlaneAllow(&Allow, &Allowed) == RKG_DISP_MPO_ALLOW_COUNT) ? 1u : 0u;
        break;
      case 2u:
        // 层号：两层都在层 1（同一个层号出现两次）。
        memset(Ls, 0, sizeof(Ls));
        Ls[0].LayerIndex = 1u; Ls[0].Enabled = 1u;
        Ls[1].LayerIndex = 1u; Ls[1].Enabled = 1u;
        Reject = (RkgDispCalcMpoLayerSet(Ls, 2u, 3u, &Set) == RKG_DISP_MPO_CHK_REJECT) ? 1u : 0u;
        break;
      case 3u:
        // 层号：层 2 越过本口放行两个平面的上限。
        memset(Ls, 0, sizeof(Ls));
        Ls[0].LayerIndex = 0u; Ls[0].Enabled = 1u;
        Ls[1].LayerIndex = 2u; Ls[1].Enabled = 1u;
        Reject = (RkgDispCalcMpoLayerSet(Ls, 2u, 2u, &Set) == RKG_DISP_MPO_CHK_REJECT) ? 1u : 0u;
        break;
      default:
        // 窗口写表：4 倍缩小时源宽 401 是奇数（板上探针的 960×540 那块不会走到这里，这一支只核"写表 0 笔"）。
        WinBase(&Win);
        Win.SrcRight = 401;
        Win.SrcBottom = 300;
        Win.DstRight = 100;
        Win.DstBottom = 100;
        R = RkgDispCalcMpoWindowWrites(&Win, &WinPlan);
        Reject = (R == RKG_DISP_MPO_WIN_REJ_ODD && WinPlan.Writes == 0u) ? 1u : 0u;
        break;
    }
    RkgDispCalcMpoRefusePlan(&T, Id, NULL, NULL, &DeskId);
    if (Reject == 0u || RkgDispCalcFlipRefuse(&In, &Plan) == 0u ||
        Plan.Status != RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS || Plan.ScanPresentId != 625u ||
        Plan.Report != RKG_DISP_FLIP_REFUSE_NOW || DeskId != 625u ||
        RkgDispCalcFlipRefuseApply(&Plan, 9, &Rec) == 0u || Rec.PendingPa != 0u || Rec.PendingPresentId != 0u ||
        Rec.ScanPresentId != 625u || Rec.ScanPa != 0xd8bc4000ull || Rec.ScanSeq != 9) {
      Bad++;
      printf("        refuse case %u: reject reached %u, plan id %llu report %u, record pending %llx/%llu scan %llx/%llu\n",
             i, Reject, (unsigned long long)Plan.ScanPresentId, Plan.Report, (unsigned long long)Rec.PendingPa,
             (unsigned long long)Rec.PendingPresentId, (unsigned long long)Rec.ScanPa,
             (unsigned long long)Rec.ScanPresentId);
    }
  }
  Check(Bad == 0u, "five multi-plane reject branches (probe, plane count, layer twice, layer range, window table): "
        "status success, layer 0 id 625 recorded, pending cleared, reported on the next vertical sync (%u wrong)", Bad);

  // ---- 4. 通知：两个图层在同一张类型 10 的通知里；同一份记录再算一次内容不变；某一层的编号只占一项 ----
  M17BoardCloseTable(&T);
  RkgDispCalcMpoRefusePlan(&T, Id, NULL, NULL, NULL);
  VIn.CapsOn = 1u;
  VIn.MaxPlanes = RKG_DISP_MPO_MAX_PLANES;
  for (i = 0u; i < RKG_DISP_MPO_MAX_PLANES; i++) {
    VIn.Id[i] = Id[i];
  }
  VIn.Id[0] = 625u;
  N = RkgDispCalcMpoVsyncPlanes(&VIn, VItem, RKG_DISP_MPO_MAX_PLANES);
  Matches = 0u;
  for (i = 0u; i < N; i++) {
    Matches += (VItem[i].Layer == 0u && VItem[i].PresentId == 625u) ? 1u : 0u;
  }
  Check(N == 2u && Matches == 1u && VItem[1].Layer == 1u && VItem[1].PresentId == 20013u &&
            RkgDispCalcVsyncKind(1u, 625u, 0u, 0u) == M17_VSYNC_MPO2,
        "the refused two-plane call: type 10 with layer 0 id 625 (one item) and layer 1 id 20013 in the same report");
  // 第二张通知：同一份记录算出来的输入不变，项数与各层编号逐项相同（没有新的编号，系统不会再完成新翻页）。
  RkgDispCalcMpoRefusePlan(&T, IdAgain, NULL, NULL, NULL);
  VIn.Id[0] = 625u;
  VIn.Id[1] = IdAgain[1];
  VIn.Id[2] = IdAgain[2];
  N = RkgDispCalcMpoVsyncPlanes(&VIn, VItem, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 2u && VItem[0].PresentId == 625u && VItem[1].PresentId == 20013u,
        "the same record on the next vertical sync: the same two ids, so no new flip completes");

  // 被拒的那一笔（单平面、段 0、地址 0、编号 1）：通知只带层 0 的编号 1，地址不参与类型 10 的比对。
  M17BoardRefusedTable(&T);
  RkgDispCalcMpoRefusePlan(&T, Id, NULL, NULL, NULL);
  memset(&VIn, 0, sizeof(VIn));
  VIn.CapsOn = 1u;
  VIn.MaxPlanes = RKG_DISP_MPO_MAX_PLANES;
  VIn.Id[0] = Id[0];
  N = RkgDispCalcMpoVsyncPlanes(&VIn, VItem, RKG_DISP_MPO_MAX_PLANES);
  Check(N == 1u && VItem[0].Layer == 0u && VItem[0].PresentId == 1u &&
            RkgDispCalcVsyncKind(1u, 1u, 0u, 0u) == M17_VSYNC_MPO2,
        "the board's refused call (id 1, address 0): one item, layer 0 id 1, type 10");

  // 影子集那一类对应真实的窗口写表：写点拒绝、Wrote = SHADOW 时，叠加窗口的写表有笔数（影子寄存器），本口的
  // 桌面地址不写（写点预核在填充之前）。RkgDispCalcFlipBranch 给出的 Wrote 因此不是凭空写的字。
  WinBase(&Win);
  R = RkgDispCalcMpoWindowWrites(&Win, &WinPlan);
  memset(&BIn, 0, sizeof(BIn));
  BIn.PortReady = 1u; BIn.SegmentIsScanout = 1u; BIn.SegPresent = 1u; BIn.Span = 1u; BIn.ModeOk = 1u;
  BIn.ConvertOk = 1u; BIn.Check = RKG_DISP_FLIP_OK; BIn.WriteOk = 0u;
  BIn.Wrote = RKG_DISP_FLIP_WROTE_SHADOW;
  BIn.Addr = 0xd8bc4000ull; BIn.Pa = 0xd8bc4000ull; BIn.PresentId = 625u; BIn.Targets = 0x1u; BIn.ReadyMask = 0x1u;
  Check(R == RKG_DISP_MPO_WIN_OK && WinPlan.Writes > 0u && RkgDispCalcFlipBranch(&BIn, &Br) == 1u &&
            Br.Branch == RKG_DISP_FLIP_BRANCH_ROW12 && Br.Wrote == RKG_DISP_FLIP_WROTE_SHADOW,
        "the shadow class of a write-point reject matches a window table with %u write(s), the desktop address is not "
        "written", WinPlan.Writes);

  // 只换叠加层的调用被拒（口没就绪）：层 0 不记，叠加层的编号照记；报的路与本体第 5 条相同。
  memset(&In, 0, sizeof(In));
  In.Targets = 0x2u;                              // 源 1 喂第二个口
  In.ReadyMask = 0x1u;                            // 第二个口没点亮：只有第一个口在出帧
  Check(RkgDispCalcFlipRefuse(&In, &Plan) == 1u && Plan.ScanPresentId == 0u && Plan.Report == RKG_DISP_FLIP_REFUSE_WAIT,
        "an overlay-only call to an unlit port: no layer 0 id, the overlay id is recorded, the report waits for the "
        "port to light up");
  M17BoardCloseTable(&T);
  T.Count = 1u;
  T.P[0] = T.P[1];
  RkgDispCalcMpoRefusePlan(&T, Id, NULL, NULL, NULL);
  Check(Id[1] == 20013u && RkgDispCalcVsyncKind(1u, 625u, 0u, 0u) == M17_VSYNC_MPO2,
        "layer 1's 20013 is recorded; with layer 0 still at 625 the next report is type 10 and carries both");
}

// =====================================================================================================================
// M19 桌面层关掉、只有叠加层的那一笔：第 3 版翻页把层 0 列在表里而 Enabled = 0，层 1 开着。系统也给层 0 一个编号，
// 不报它这次翻页就等不到完成，约 2 秒后超时恢复。
// 板上原文（缺省接口、Mpo 缺省 1、DeskCluster 3，只接第一个口，d3d11probe -dflip）：
//   第 644 行：flip3 source 0 set #5 (Mpo 1): overlay layers 0x0 -> 0x1, 2 plane(s) in the call, port 0, status 0x00000000
//   第 645 行：plane 0: layer 0 enabled 0 (InputFlags 0x0) window CLUSTER2, ctx 0 seg 0 addr 0, src 0,0,0,0 dst 0,0,0,0, present id 984
//   第 646 行：plane 1: layer 1 enabled 1 (InputFlags 0x5) window CLUSTER3, ctx 1 seg 2 addr d95bd000 pa d95bd000,
//            src 0,0,1920,1080 dst 0,0,1920,1080, present id 19970
// 随后 2.35 秒没有一条显示日志，1047.63 秒超时恢复；之后 gpudiag 报层 1 的 19970 已经报过（24-disp.txt）。
// 层 0 上一笔的编号板上日志没有写出，取 983。
#define M19_L0_PREV   983u
#define M19_L0_ID     984u
#define M19_L1_ID     19970u
#define M19_L1_PA     0xd95bd000u

void
TestMpoDeskOff (void)
{
  RKG_DISP_MPO_POOL_IN      PoolIn;
  RKG_DISP_MPO_POOL         Pool;
  RKG_DISP_MPO_LS_PLANE     Ls[2];
  RKG_DISP_MPO_LAYER_SET    Set;
  RKG_DISP_MPO_FLIP_IN      Fin;
  RKG_DISP_MPO_FLIP         Table;
  M14_SIM                   S;
  RKG_DISP_MPO_SET          Ref;
  RKG_DISP_MPO_VSYNC_ITEM   Item[RKG_DISP_MPO_MAX_PLANES];
  RKG_DISP_MPO_REFUSE_TABLE T;
  uint64_t                  Id[RKG_DISP_MPO_MAX_PLANES];
  uint64_t                  DeskAddr;
  uint64_t                  DeskId;
  uint32_t                  DeskSeg;
  uint32_t                  Bad;
  uint32_t                  N;
  uint32_t                  R;
  uint32_t                  i;

  Section("DSP-MPO-FLIP desk off");

  // 第一个口的三平面池（缺省配置：HwCursor 1、DeskCluster 3、桌面已换到 CLUSTER2）
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;                 // 换窗写定的层序：CLUSTER2 在槽 6
  PoolIn.PortSel = 0xa5a47738u;
  PoolIn.HwCursor = 1u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP0 | RKG_DISP_DESK_CL_VP1;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);
  Check(Pool.Planes == 3u && Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER2 && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3,
        "port 0 pool as on the board: %u planes, cluster2 desktop, cluster3 on layer 1", Pool.Planes);

  // ---- 1. 归位：层 0 列着而关、层 1 开着 → 只写叠加层那一支（不是关平面，也不交翻页本体） ----
  Ls[0].LayerIndex = 0u;
  Ls[0].Enabled = 0u;
  Ls[1].LayerIndex = 1u;
  Ls[1].Enabled = 1u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, Pool.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OK && Set.Listed == 0x3u && Set.On == 0x2u && Set.Index[0] == 0u && Set.Index[1] == 1u,
        "board set #5: ok, listed 0x%x on 0x%x, layer 0 is plane %u (listed but off), layer 1 is plane %u", Set.Listed,
        Set.On, Set.Index[0], Set.Index[1]);
  Check((Set.Listed & 1u) != 0u && Set.On != 0u && (Set.On & 1u) == 0u,
        "branch: not the plane-off branch (an overlay is on), not the flip body (layer 0 off): the overlay-only branch, "
        "which now also records layer 0's present id");

  // ---- 2. 写清单：只写 CLUSTER3 与它的混合器，桌面窗口 CLUSTER2 与光标的 ESMART3 一笔不写 ----
  memset(&Fin, 0, sizeof(Fin));
  Fin.Port = RKG_DISP_PORT0;
  Fin.Planes = 2u;
  Fin.MaxPlanes = Pool.Planes;
  Fin.PoolPlanes = Pool.Planes;
  Fin.Layer = 1u;
  Fin.DeskWin = Pool.Desktop.Win;
  Fin.OverWin = Pool.Overlay.Win;
  Fin.Over2Win = Pool.Overlay2.Win;
  Fin.OverMixerOff = Pool.Overlay.MixerOff;
  Fin.Over2MixerOff = Pool.Overlay2.MixerOff;
  Fin.ScreenW = 1920u;
  Fin.ScreenH = 1080u;
  Fin.DeskPa = 0u;                                  // 层 0 关着：没有桌面地址
  Fin.SysStatus0 = 0x00001002u;                    // 开发板实测（Cluster 电源位全 0），与 M13 同值
  Fin.Over.Window = Pool.Overlay.Win;
  Fin.Over.Format = 21u;                           // 板上 format 21（A8R8G8B8）
  Fin.Over.YrgbId = Pool.Overlay.YrgbId;
  Fin.Over.UvId = Pool.Overlay.UvId;
  Fin.Over.Pitch = 7680u;                          // 1920 × 4（板上的 surf alloc 行 pitch 7680）
  Fin.Over.ScreenW = 1920u;
  Fin.Over.ScreenH = 1080u;
  Fin.Over.SrcRight = 1920;
  Fin.Over.SrcBottom = 1080;
  Fin.Over.DstRight = 1920;
  Fin.Over.DstBottom = 1080;
  Fin.Over.Pa = M19_L1_PA;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Bad = 0u;
  for (i = 1u; i < Table.Count; i++) {
    if ((Table.W[i].Off >= 0x1400u && Table.W[i].Off < 0x1600u) || (Table.W[i].Off >= 0x1E00u && Table.W[i].Off < 0x2000u)) {
      Bad++;
    }
  }
  Check(R == RKG_DISP_MPO_FL_OK && Table.Desk == 0u && Table.W[0].Off == 0u && Table.OvWin[0] == RKG_DISP_WIN_CLUSTER3 &&
            Table.OvPresent[0] == 1u && Table.OvMst[0] == M19_L1_PA && Table.OvClose[0] == 0u && Table.OvClose[1] == 0u,
        "board set #5 write list: ok, %u writes, no desktop write, cluster3 mst 0x%08X, nothing closed", Table.Count,
        Table.OvMst[0]);
  Check(Bad == 0u, "board set #5 write list: %u write(s) in the cluster2 block (0x1400..0x15ff) or the cursor's esmart3 "
        "block (0x1e00..0x1fff)", Bad);

  // ---- 3. 记账：层 0 关着只记编号、层 1 开着记编号与 MST，同一笔（第一个口，源 0 → 端口 0） ----
  memset(&S, 0, sizeof(S));
  S.Needed[0] = 0x1u;
  S.Scan[0].Id[0] = M19_L0_PREV;                   // 上一笔层 0 已经生效
  M14Pend(&S, 0u, 1u, M19_L1_ID, Table.OvMst[0], 0u);   // 写点（RkgDispMpoFlipEmit）
  M14Pend(&S, 0u, 0u, M19_L0_ID, 0u, 1u);          // DDI 入口：层 0 列着而关着（RkgDispMpoCallRecord）
  M14Commit(&S, 0u, 0u);
  Check(S.Pend[0].Layers == 0x3u && (S.Pend[0].Closed & 1u) == 0u && S.Pend[0].Id[0] == M19_L0_ID,
        "board set #5: layer 0's %u and layer 1's %u in one commit (layer 0 has no address, never marked closed)",
        M19_L0_ID, M19_L1_ID);

  // ---- 4. 完成上报：生效之前与之后的两张通知 ----
  M14IsrOnly(&S, 0u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 1u && Item[0].PresentId == M19_L0_PREV,
        "before the commit latches: the report keeps layer 0 at %llu, nothing early", Item[0].PresentId);
  M14Frame(&S, 0u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[0].Layer == 0u && Item[0].PresentId == M19_L0_ID && Item[1].Layer == 1u &&
            Item[1].PresentId == M19_L1_ID && RkgDispCalcVsyncKind(1u, S.Scan[0].Id[0], 0u, 0u) == M17_VSYNC_MPO2,
        "after the latch: layer 0 %llu and layer 1 %llu in one report, type 10, both layers of the flip match",
        Item[0].PresentId, Item[1].PresentId);
  // 之后一笔只提叠加层（层 0 没提）：层 0 的编号不去掉，类型仍是 10
  M14Pend(&S, 0u, 1u, M19_L1_ID + 1u, Table.OvMst[0], 0u);
  M14Commit(&S, 0u, 0u);
  M14Frame(&S, 0u);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[0].PresentId == M19_L0_ID && Item[1].PresentId == M19_L1_ID + 1u,
        "an overlay-only commit after it: layer 0 keeps %llu, layer 1 = %llu", Item[0].PresentId, Item[1].PresentId);

  // ---- 5. 层 0 关着而这一笔一个寄存器都没写（叠加层也没开）：下一个帧起点照样生效 ----
  M14Pend(&S, 0u, 0u, M19_L0_ID + 1u, 0u, 1u);
  M14Commit(&S, 0u, 2u);
  M14Frame(&S, 0u);
  Check(S.Scan[0].Id[0] == M19_L0_ID + 1u, "layer 0 off, no register written: latched at the next frame start (%llu)",
        (unsigned long long)S.Scan[0].Id[0]);

  // ---- 6. 同一笔被拒（零写入）时：平面表算出层 0 的 984 而没有开着的层 0，拒绝路径照样把 984 记成层 0 已生效 ----
  memset(&T, 0, sizeof(T));
  T.Count = 2u;
  T.P[0].Layer = 0u;
  T.P[0].InFlags = 0x0u;
  T.P[0].PresentId = M19_L0_ID;
  T.P[1].Layer = 1u;
  T.P[1].InFlags = 0x5u;
  T.P[1].PresentId = M19_L1_ID;
  T.P[1].Contexts = 1u;
  T.P[1].Segment = 2u;
  T.P[1].Addr = M19_L1_PA;
  RkgDispCalcMpoRefusePlan(&T, Id, &DeskSeg, &DeskAddr, &DeskId);
  Check(Id[0] == M19_L0_ID && Id[1] == M19_L1_ID && DeskSeg == 0u && DeskAddr == 0u && DeskId == 0u,
        "refused set #5: ids %llu/%llu, no enabled layer 0 (desk address and id 0), so layer 0 goes with the overlay "
        "layers", (unsigned long long)Id[0], (unsigned long long)Id[1]);
  // 照 RkgDispMpoFlipRefusePages：关着的层 0 与各叠加层进同一笔，直接合进已生效的一笔
  memset(&S, 0, sizeof(S));
  S.Scan[0].Id[0] = M19_L0_PREV;
  memset(&Ref, 0, sizeof(Ref));
  for (i = 0u; i < T.Count; i++) {
    if (T.P[i].Layer == 0u && (T.P[i].InFlags & 1u) != 0u) {
      continue;
    }
    RkgDispCalcMpoSetPut(&Ref, T.P[i].Layer, T.P[i].PresentId, 0u, ((T.P[i].InFlags & 1u) == 0u) ? 1u : 0u);
  }
  RkgDispCalcMpoSetLatch(&Ref, &S.Scan[0]);
  N = M14Dpc(&S, 0u, Item);
  Check(N == 2u && Item[0].PresentId == M19_L0_ID && Item[1].PresentId == M19_L1_ID,
        "refused set #5: layer 0 %llu and layer 1 %llu reported at the next vsync", Item[0].PresentId,
        Item[1].PresentId);
}

// =====================================================================================================================
// DSP-MPO-FLIP desk only：只提层 0 的翻页（层 0 的状态与桌面混合器）
// =====================================================================================================================
// 开发板实测：系统把桌面放在层 0 时 Blend = 0x1。只提层 0 的翻页原先不经过写清单，层 0 由关着变回开着而叠加层没有
// 列时桌面混合器停在隐藏，直到下一次列出叠加层的翻页。四组混合器的取值与 DSP-MPO-FLIP flip 的断言同一组；第一个口缺省的
// 桌面窗口是 ESMART2（混合器 0x6A0）。
void
TestMpoDeskOnly (void)
{
  RKG_DISP_MPO_FLIP F;
  uint32_t          Next;
  uint32_t          N;

  Section("DSP-MPO-FLIP desk only");

  // ---- 1～4. 层 0 的状态：列出叠加层的翻页与只提层 0 的翻页共用这一个纯函数 ----
  Next = 0xFFFFFFFFu;
  Check(RkgDispCalcMpoLayer0Plan(1u, 1u, 1u, RKG_DISP_MPO_DESK_HIDDEN, &Next) == RKG_DISP_MPO_BLEND_ALPHA &&
            Next == RKG_DISP_MPO_BLEND_ALPHA,
        "board layer 0 (Blend 0x1) listed and on, hidden before -> premultiplied (%u)", Next);
  Next = 0xFFFFFFFFu;
  Check(RkgDispCalcMpoLayer0Plan(1u, 1u, 0u, RKG_DISP_MPO_BLEND_ALPHA, &Next) == 0u && Next == 0u,
        "layer 0 listed and on with Blend 0, premultiplied before -> opaque (%u)", Next);
  Next = 0xFFFFFFFFu;
  Check(RkgDispCalcMpoLayer0Plan(1u, 0u, 1u, RKG_DISP_MPO_BLEND_ALPHA, &Next) == RKG_DISP_MPO_DESK_HIDDEN &&
            Next == RKG_DISP_MPO_DESK_HIDDEN,
        "layer 0 listed and off, premultiplied before -> hidden (%u)", Next);
  Next = RKG_DISP_MPO_BLEND_ALPHA;
  Check(RkgDispCalcMpoLayer0Plan(0u, 0u, 0u, RKG_DISP_MPO_BLEND_ALPHA, &Next) == RKG_DISP_MPO_BLEND_ALPHA &&
            Next == RKG_DISP_MPO_BLEND_ALPHA &&
            RkgDispCalcMpoLayer0Plan(0u, 0u, 0u, RKG_DISP_MPO_DESK_HIDDEN, NULL) ==
                RKG_DISP_MPO_DESK_HIDDEN,
        "layer 0 not listed: the state is kept (premultiplied stays %u, hidden stays hidden, a null output is "
        "accepted)", Next);

  // ---- 5～7. 桌面混合器的四笔：第一个口缺省的桌面窗口 ESMART2 在混合器 0x6A0 ----
  N = RkgDispCalcMpoDeskOnlyTable(RKG_DISP_PORT0, 0x6A0u, RKG_DISP_MPO_BLEND_ALPHA, &F);
  Check(N == 5u && F.Count == 5u && F.Port == RKG_DISP_PORT0 && F.Layer != RKG_DISP_MPO_LAYER_NONE &&
            F.Desk == 0u && F.OvPresent[0] == 0u && F.OvPresent[1] == 0u && F.W[1].Off == 0x6A0u &&
            F.W[2].Off == 0x6A4u && F.W[3].Off == 0x6A8u && F.W[4].Off == 0x6ACu && F.W[1].Val == 0x00FF0124u &&
            F.W[2].Val == 0x00FF0060u && F.W[3].Val == 0x24u && F.W[4].Val == 0x74u,
        "desk only, premultiplied: %u writes at 0x%03X..0x%03X (the board desktop mixer), layer %u, the first "
        "write left for the flip body", N, F.W[1].Off, F.W[4].Off, F.Layer);
  N = RkgDispCalcMpoDeskOnlyTable(RKG_DISP_PORT0, 0x6A0u, 0u, &F);
  Check(N == 5u && F.W[1].Val == 0x00FF01A0u && F.W[2].Val == 0x00FF0060u && F.W[3].Val == 0x20u &&
            F.W[4].Val == 0x74u,
        "desk only, opaque: %08X %08X %08X %08X", F.W[1].Val, F.W[2].Val, F.W[3].Val, F.W[4].Val);
  N = RkgDispCalcMpoDeskOnlyTable(RKG_DISP_PORT0, 0x6A0u, RKG_DISP_MPO_DESK_HIDDEN, &F);
  Check(N == 5u && F.W[1].Val == 0x000001A0u && F.W[2].Val == 0x00FF0060u && F.W[3].Val == 0x20u &&
            F.W[4].Val == 0x74u,
        "desk only, hidden: %08X %08X %08X %08X", F.W[1].Val, F.W[2].Val, F.W[3].Val, F.W[4].Val);

  // ---- 8. 混合器偏移为 0（桌面在本口首槽，不经混合器）与混合值越界：空清单，一笔不写 ----
  N = RkgDispCalcMpoDeskOnlyTable(RKG_DISP_PORT0, 0u, 0u, &F);
  Check(N == 0u && F.Count == 0u && F.Port == RKG_DISP_PORT_COUNT,
        "desktop mixer offset 0: %u writes, port %u (nothing to write)", N, F.Port);
  N = RkgDispCalcMpoDeskOnlyTable(RKG_DISP_PORT0, 0x6A0u, 3u, &F);
  Check(N == 0u && F.Count == 0u && F.Port == RKG_DISP_PORT_COUNT,
        "blend 3: %u writes, port %u (nothing to write)", N, F.Port);

  // ---- 9. 组合：层 1 开着（叠加层 0x1）、上一次层 0 隐藏，再来一次只提层 0 且开着、Blend 1 的翻页 ----
  Next = RkgDispCalcMpoLayer0Plan(1u, 1u, 1u, RKG_DISP_MPO_DESK_HIDDEN, NULL);
  N = RkgDispCalcMpoDeskOnlyTable(RKG_DISP_PORT0, 0x6A0u, RkgDispCalcMpoDeskBlend(Next, 1u), &F);
  Check(Next == RKG_DISP_MPO_BLEND_ALPHA && N == 5u && F.W[1].Val == 0x00FF0124u && F.W[3].Val == 0x24u,
        "layer 1 open (0x1), layer 0 hidden before, then a layer 0 only flip with Blend 1: the desktop mixer is "
        "premultiplied (%08X), not left hidden", F.W[1].Val);
  // ---- 10. 同上，本口没有开着的叠加层：混合值 0（不透明），调用方因此不出清单 ----
  N = RkgDispCalcMpoDeskOnlyTable(RKG_DISP_PORT0, 0x6A0u, RkgDispCalcMpoDeskBlend(Next, 0u), &F);
  Check(RkgDispCalcMpoDeskBlend(Next, 0u) == 0u && N == 5u && F.W[1].Val == 0x00FF01A0u,
        "no overlay open: the blend is 0 and a table would be opaque (%08X); the caller writes nothing", F.W[1].Val);

  // ---- 11. 原有各项不改即过：三种混合的取值另见 DSP-MPO-POOL order 与 DSP-MPO-FLIP flip 的断言 ----
}

// ---- M20：复位时关掉全部叠加窗口（超时恢复、停止设备、蓝屏共用的写清单） ----------------------------------------------
// 开发板实收：1589.700 第 3 版翻页 set #1，源 0、口 0，
// 层 0 列着而关（窗口 CLUSTER2，present id 717），层 1 开着（窗口 CLUSTER3，format 21，src/dst 0,0,1920,1080，
// pa 0xd81cb000，present id 1）；1592.253 超时恢复，1592.388 模式切换把第一个口换到 0xd6a10000。
// 之后 CLUSTER3 一直开着盖在 CLUSTER2 桌面上，整屏黑。这里按同一组参数走一遍：翻页写表 → 复位清单 → 层 0 的翻页。
#define M20_L1_PA    0xd81cb000u
#define M20_DESK_PA  0xd6a10000u
#define M20_REGS     (0x2000u / 4u)   // 模拟的寄存器窗：0x0000..0x1fff（CFG_DONE、混合器、全部窗口块）

static uint32_t gM20Reg[M20_REGS];

// 按写清单的口径写模拟寄存器：Mask 是整字时直接写，否则读改写。偏移越界的笔计数回给调用方。
static uint32_t
M20Apply (const RKG_DISP_WIN_WRITE *W, uint32_t Count)
{
  uint32_t i;
  uint32_t Out = 0u;

  for (i = 0u; i < Count; i++) {
    if (W[i].Off / 4u >= M20_REGS) {
      Out++;
      continue;
    }
    gM20Reg[W[i].Off / 4u] = (W[i].Mask == RKG_DISP_LAYER_ANY)
                                 ? W[i].Val
                                 : ((gM20Reg[W[i].Off / 4u] & ~W[i].Mask) | (W[i].Val & W[i].Mask));
  }
  return Out;
}

// 写清单里落在 [Lo, Hi) 的笔数
static uint32_t
M20InBlock (const RKG_DISP_WIN_WRITE *W, uint32_t Count, uint32_t Lo, uint32_t Hi)
{
  uint32_t i;
  uint32_t N = 0u;

  for (i = 0u; i < Count; i++) {
    if (W[i].Off >= Lo && W[i].Off < Hi) {
      N++;
    }
  }
  return N;
}

void
TestMpoReset (void)
{
  RKG_DISP_MPO_POOL_IN   PoolIn;
  RKG_DISP_MPO_POOL      Pool;
  RKG_DISP_MPO_POOL      Pool1;
  RKG_DISP_MPO_FLIP_IN   Fin;
  RKG_DISP_MPO_FLIP      Table;
  RKG_DISP_MPO_RESET_IN  In;
  RKG_DISP_MPO_RESET     Out;
  RKG_DISP_MPO_LS_PLANE  Ls[1];
  RKG_DISP_MPO_LAYER_SET Set;
  RKG_DISP_BASE_WRITE    Bw[RKG_DISP_BASE_WRITE_COUNT];
  const uint32_t         Cl3 = 0x1600u;      // CLUSTER3 的寄存器块
  const uint32_t         Cl2 = 0x1400u;      // CLUSTER2 的寄存器块（第一个口的桌面）
  uint32_t               Cl2Ctrl0;
  uint32_t               Cl3Ctrl0;
  uint32_t               Cl3ClCtrl;
  uint32_t               R;
  uint32_t               N;

  Section("DSP-MPO-FLIP reset");

  // 第一个口的三平面池（缺省配置：HwCursor 1、DeskCluster 3、桌面已换到 CLUSTER2，两个口的层序都已写定）
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = (MPO_LS_P0_CL2 & 0xFFFF0000u) | (MPO_LS_P1_CL1 & 0xFFFFu);
  PoolIn.PortSel = 0xa5a47738u;
  PoolIn.HwCursor = 1u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP0 | RKG_DISP_DESK_CL_VP1;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);
  Check(Pool.Planes == 3u && Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER2 && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3 &&
            Pool.Overlay2.Win == RKG_DISP_WIN_ESMART2,
        "port 0 pool as on the board: cluster2 desktop, cluster3 on layer 1, esmart2 on layer 2");
  // 第二个口的池：CLUSTER1 桌面，层 1 是 ESMART0
  PoolIn.Port = RKG_DISP_PORT1;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER1;
  PoolIn.HwCursor = 0u;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool1);

  // ---- 1. 翻页前：桌面 CLUSTER2 开着（标记值），CLUSTER3 关着 ----
  memset(gM20Reg, 0, sizeof(gM20Reg));
  gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u] = 0x0000000bu;   // 标记值：WIN_EN 1，其余位只看复位前后不变
  gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL_OFF) / 4u] = 0x00000001u;
  Cl2Ctrl0 = gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u];

  // ---- 2. 板上 set #1：层 0 关、层 1 是 CLUSTER3（实收参数），写表落到模拟寄存器 ----
  memset(&Fin, 0, sizeof(Fin));
  Fin.Port = RKG_DISP_PORT0;
  Fin.Planes = 2u;
  Fin.MaxPlanes = Pool.Planes;
  Fin.PoolPlanes = Pool.Planes;
  Fin.Layer = 1u;
  Fin.DeskWin = Pool.Desktop.Win;
  Fin.OverWin = Pool.Overlay.Win;
  Fin.Over2Win = Pool.Overlay2.Win;
  Fin.OverMixerOff = Pool.Overlay.MixerOff;
  Fin.Over2MixerOff = Pool.Overlay2.MixerOff;
  Fin.ScreenW = 1920u;
  Fin.ScreenH = 1080u;
  Fin.DeskPa = 0u;                                  // 层 0 关着：没有桌面地址
  Fin.SysStatus0 = 0x00001002u;                    // 与 M13、M19 同值
  Fin.Over.Window = Pool.Overlay.Win;
  Fin.Over.Format = 21u;
  Fin.Over.YrgbId = Pool.Overlay.YrgbId;
  Fin.Over.UvId = Pool.Overlay.UvId;
  Fin.Over.Pitch = 7680u;
  Fin.Over.ScreenW = 1920u;
  Fin.Over.ScreenH = 1080u;
  Fin.Over.SrcRight = 1920;
  Fin.Over.SrcBottom = 1080;
  Fin.Over.DstRight = 1920;
  Fin.Over.DstBottom = 1080;
  Fin.Over.Pa = M20_L1_PA;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  N = M20Apply(&Table.W[1], Table.Count - 1u);      // 第 0 笔是桌面地址的留位（层 0 关着，不写）
  Cl3Ctrl0 = gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u];
  Cl3ClCtrl = gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL_OFF) / 4u];
  Check(R == RKG_DISP_MPO_FL_OK && N == 0u && Table.OvWin[0] == RKG_DISP_WIN_CLUSTER3 && Table.OvMst[0] == M20_L1_PA &&
            (Cl3Ctrl0 & RKG_DISP_MPO_CL_ENABLE) != 0u && (Cl3ClCtrl & RKG_DISP_MPO_CL_ENABLE) != 0u &&
            gM20Reg[(Cl3 + RKG_DISP_MPO_CL_YRGB_MST_OFF) / 4u] == M20_L1_PA,
        "board set #1 applied: cluster3 win_ctrl0 0x%08X cluster_ctrl 0x%08X mst 0x%08X (both enables on)", Cl3Ctrl0,
        Cl3ClCtrl, gM20Reg[(Cl3 + RKG_DISP_MPO_CL_YRGB_MST_OFF) / 4u]);
  Check(gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u] == Cl2Ctrl0,
        "board set #1 applied: desktop cluster2 win_ctrl0 untouched (0x%08X), it stays on under cluster3",
        gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u]);

  // ---- 3. 超时恢复：驱动按记录收集候选。HwCursor 1 时第一个口没有池启用记录，CLUSTER3 只在源 0 层 1 的翻页记录里 ----
  memset(&In, 0, sizeof(In));
  In.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  In.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_CLUSTER1;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  In.DeskMixOff[RKG_DISP_PORT0] = Pool.Desktop.MixerOff;     // 0x6A0：CLUSTER2 桌面在槽 6
  In.DeskMixOff[RKG_DISP_PORT1] = Pool1.Desktop.MixerOff;    // 0x660：CLUSTER1 桌面在槽 2
  In.Win[RKG_DISP_PORT0][2] = RKG_DISP_WIN_CLUSTER3;        // 2 + 源 0 × 2 + (层 1 − 1)
  In.WinOn[RKG_DISP_PORT0] |= 1u << 2;
  In.Ctrl[RKG_DISP_PORT0][2] = Cl3Ctrl0;
  R = RkgDispCalcMpoResetWrites(&In, &Out);
  Check(R == 7u && Out.Count == 7u && Out.PortMask == RKG_DISP_PORT_BIT(RKG_DISP_PORT0) &&
            Out.Closed[RKG_DISP_PORT0][2] == RKG_DISP_WIN_CLUSTER3 && Out.DeskSkip == 0u,
        "tdr with cluster3 open: %u writes (2 close + 4 desktop mixer + cfg_done), port mask 0x%x, closed cluster3, "
        "desk skip %u", Out.Count, Out.PortMask, Out.DeskSkip);
  Check(Out.W[0].Off == Cl3 + RKG_DISP_MPO_CL_CTRL0_OFF && Out.W[0].Mask == RKG_DISP_MPO_CL_ENABLE && Out.W[0].Val == 0u &&
            Out.W[1].Off == Cl3 + RKG_DISP_MPO_CL_CTRL_OFF && Out.W[1].Mask == RKG_DISP_MPO_CL_ENABLE &&
            Out.W[1].Val == 0u && Out.W[6].Off == RKG_DISP_VOP2_CFG_DONE && Out.W[6].Mask == RKG_DISP_LAYER_ANY &&
            Out.W[6].Val == RkgDispPortHw[RKG_DISP_PORT0].CfgDone,
        "write list: 0x%04X &~0x%X, 0x%04X &~0x%X, cfg_done 0x%04X = 0x%08X (port 0)", Out.W[0].Off, Out.W[0].Mask,
        Out.W[1].Off, Out.W[1].Mask, Out.W[6].Off, Out.W[6].Val);
  Check(Pool.Desktop.MixerOff == 0x6A0u && Out.W[2].Off == 0x6A0u && Out.W[2].Val == 0x00FF01A0u &&
            Out.W[5].Off == 0x6ACu && Out.W[5].Val == 0x74u,
        "the desktop mixer 0x%03X goes back to opaque with the close (0x%08X): no overlay is left below the desktop",
        Out.W[2].Off, Out.W[2].Val);
  Check(M20InBlock(Out.W, Out.Count, 0x1400u, 0x1600u) == 0u && M20InBlock(Out.W, Out.Count, 0x1c00u, 0x1e00u) == 0u &&
            M20InBlock(Out.W, Out.Count, 0x1e00u, 0x2000u) == 0u,
        "write list: nothing in the cluster2 desktop block, the esmart2 block or the cursor's esmart3 block");
  N = M20Apply(Out.W, Out.Count);
  Check(N == 0u && gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u] == (Cl3Ctrl0 & ~RKG_DISP_MPO_CL_ENABLE) &&
            gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL_OFF) / 4u] == (Cl3ClCtrl & ~RKG_DISP_MPO_CL_ENABLE) &&
            gM20Reg[RKG_DISP_VOP2_CFG_DONE / 4u] == RkgDispPortHw[RKG_DISP_PORT0].CfgDone,
        "after the reset: cluster3 win_ctrl0 0x%08X cluster_ctrl 0x%08X (only bit0 cleared), cfg_done 0x%08X",
        gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u], gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL_OFF) / 4u],
        gM20Reg[RKG_DISP_VOP2_CFG_DONE / 4u]);
  Check(gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u] == Cl2Ctrl0,
        "after the reset: desktop cluster2 still on (win_ctrl0 0x%08X)", gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u]);

  // ---- 4. 第二阶段再跑一遍：使能位已经是 0，一笔不写 ----
  In.Ctrl[RKG_DISP_PORT0][2] = gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u];
  R = RkgDispCalcMpoResetWrites(&In, &Out);
  Check(R == 0u && Out.Count == 0u && Out.PortMask == 0u && Out.Closed[RKG_DISP_PORT0][2] == 0u,
        "restart stage: cluster3 already off, %u writes, no cfg_done", Out.Count);

  // ---- 5. 系统随后只送层 0（模式切换与只列层 0 的第 3 版翻页）：只换 CLUSTER2 的地址，桌面出来 ----
  Ls[0].LayerIndex = 0u;
  Ls[0].Enabled = 1u;
  R = RkgDispCalcMpoLayerSet(Ls, 1u, Pool.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OK && Set.Listed == 0x1u && Set.On == 0x1u,
        "layer-0-only flip: listed 0x%x on 0x%x, the flip body with an empty overlay list", Set.Listed, Set.On);
  N = RkgDispCalcBaseWriteTable(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2, M20_DESK_PA, Bw, RKG_DISP_BASE_WRITE_COUNT);
  Check(N == 2u && Bw[0].Off == Cl2 + RKG_DISP_MPO_CL_YRGB_MST_OFF && Bw[0].Val == M20_DESK_PA &&
            Bw[1].Off == RKG_DISP_VOP2_CFG_DONE && Bw[1].Val == RkgDispPortHw[RKG_DISP_PORT0].CfgDone,
        "layer 0 to 0x%08X: %u writes, mst @0x%04X, cfg_done 0x%08X; win_ctrl0 of cluster2 is not written", M20_DESK_PA,
        N, Bw[0].Off, Bw[1].Val);
  gM20Reg[Bw[0].Off / 4u] = Bw[0].Val;
  gM20Reg[Bw[1].Off / 4u] = Bw[1].Val;
  Check(gM20Reg[(Cl2 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u] == Cl2Ctrl0 &&
            gM20Reg[(Cl2 + RKG_DISP_MPO_CL_YRGB_MST_OFF) / 4u] == M20_DESK_PA &&
            (gM20Reg[(Cl3 + RKG_DISP_MPO_CL_CTRL0_OFF) / 4u] & RKG_DISP_MPO_CL_ENABLE) == 0u,
        "desktop back: cluster2 on at 0x%08X, cluster3 off", gM20Reg[(Cl2 + RKG_DISP_MPO_CL_YRGB_MST_OFF) / 4u]);
  // 对照：没有复位时同一笔层 0 的翻页不碰 CLUSTER3，CLUSTER3 照旧盖在桌面上（WDK：没列的平面照旧显示）
  Check(Bw[0].Off < Cl3 || Bw[0].Off >= Cl3 + 0x200u,
        "without the reset the same layer 0 flip leaves cluster3 as it is (unlisted planes keep showing)");

  // ---- 6. 两份记录记的是同一个窗口：第二个口池启用 ESMART0、源 1 层 1 也是 ESMART0，只关一次 ----
  Check(Pool1.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "port 1 pool: esmart0 is the overlay window (overlay %u, overlay2 %u)", Pool1.Overlay.Win, Pool1.Overlay2.Win);
  memset(&In, 0, sizeof(In));
  In.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  In.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_CLUSTER1;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  In.Win[RKG_DISP_PORT1][0] = RKG_DISP_WIN_ESMART0;
  In.WinOn[RKG_DISP_PORT1] |= 1u << 0;
  In.WinOn[RKG_DISP_PORT1] |= 1u << 0;
  In.Ctrl[RKG_DISP_PORT1][0] = 0x00000029u;                  // WIN_EN 1 加格式位（格式位只看不被改）
  In.Win[RKG_DISP_PORT1][4] = RKG_DISP_WIN_ESMART0;          // 2 + 源 1 × 2 + (层 1 − 1)
  In.WinOn[RKG_DISP_PORT1] |= 1u << 4;
  In.Ctrl[RKG_DISP_PORT1][4] = 0x00000029u;
  R = RkgDispCalcMpoResetWrites(&In, &Out);
  Check(R == 3u && Out.W[0].Off == 0x1800u + RKG_DISP_WIN_REGION0_CTRL_OFF && Out.W[0].Mask == 0x00010001u &&
            Out.W[0].Val == 0u && Out.W[1].Off == 0x1800u + RKG_DISP_WIN_CTRL0_OFF &&
            Out.W[1].Mask == 0x00000001u && Out.W[2].Off == RKG_DISP_VOP2_CFG_DONE &&
            Out.W[2].Val == RkgDispPortHw[RKG_DISP_PORT1].CfgDone && Out.PortMask == RKG_DISP_PORT_BIT(RKG_DISP_PORT1) &&
            Out.Closed[RKG_DISP_PORT1][0] == RKG_DISP_WIN_ESMART0 && Out.Closed[RKG_DISP_PORT1][4] == 0u,
        "same window in the pool record and the flip record: closed once (%u writes, region0_ctrl @0x%04X, ctrl0 "
        "@0x%04X, port 1 cfg_done)", Out.Count, Out.W[0].Off, Out.W[1].Off);

  // ---- 7. 记录等于桌面窗口：不关（本口与另一个口的桌面都算） ----
  memset(&In, 0, sizeof(In));
  In.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  In.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_CLUSTER1;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  In.Win[RKG_DISP_PORT0][2] = RKG_DISP_WIN_CLUSTER2;
  In.WinOn[RKG_DISP_PORT0] |= 1u << 2;
  In.WinOn[RKG_DISP_PORT0] |= 1u << 2;
  In.Ctrl[RKG_DISP_PORT0][2] = Cl2Ctrl0;
  In.Win[RKG_DISP_PORT1][0] = RKG_DISP_WIN_CLUSTER1;
  In.WinOn[RKG_DISP_PORT1] |= 1u << 0;
  In.WinOn[RKG_DISP_PORT1] |= 1u << 0;
  In.Ctrl[RKG_DISP_PORT1][0] = 0x00000001u;
  R = RkgDispCalcMpoResetWrites(&In, &Out);
  Check(R == 0u && Out.Count == 0u && Out.DeskSkip == 2u && Out.PortMask == 0u,
        "records equal to a desktop window (cluster2 on port 0, cluster1 on port 1): %u writes, desk skip %u", Out.Count,
        Out.DeskSkip);

  // ---- 8. 已经关着的一笔不写；两个口都有开着的：按口排、各发本口的 CFG_DONE ----
  memset(&In, 0, sizeof(In));
  In.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  In.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_CLUSTER1;
  In.DeskOn |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  In.Win[RKG_DISP_PORT0][3] = RKG_DISP_WIN_ESMART2;          // 源 0 层 2：关着
  In.WinOn[RKG_DISP_PORT0] |= 1u << 3;
  In.Ctrl[RKG_DISP_PORT0][3] = 0x00000028u;
  R = RkgDispCalcMpoResetWrites(&In, &Out);
  Check(R == 0u && Out.PortMask == 0u, "esmart2 already off: %u writes, no cfg_done", Out.Count);
  In.Win[RKG_DISP_PORT0][2] = RKG_DISP_WIN_CLUSTER3;
  In.WinOn[RKG_DISP_PORT0] |= 1u << 2;
  In.WinOn[RKG_DISP_PORT0] |= 1u << 2;
  In.Ctrl[RKG_DISP_PORT0][2] = Cl3Ctrl0;
  In.Ctrl[RKG_DISP_PORT0][3] = 0x00000029u;                  // ESMART2 也开着
  In.Win[RKG_DISP_PORT1][0] = RKG_DISP_WIN_ESMART0;
  In.WinOn[RKG_DISP_PORT1] |= 1u << 0;
  In.WinOn[RKG_DISP_PORT1] |= 1u << 0;
  In.Ctrl[RKG_DISP_PORT1][0] = 0x00000029u;
  R = RkgDispCalcMpoResetWrites(&In, &Out);
  Check(R == 8u && Out.W[2].Off == 0x1c00u + RKG_DISP_WIN_REGION0_CTRL_OFF &&
            Out.W[3].Off == 0x1c00u + RKG_DISP_WIN_CTRL0_OFF && Out.W[4].Val == RkgDispPortHw[RKG_DISP_PORT0].CfgDone &&
            Out.W[5].Off == 0x1800u + RKG_DISP_WIN_REGION0_CTRL_OFF &&
            Out.W[6].Off == 0x1800u + RKG_DISP_WIN_CTRL0_OFF && Out.W[7].Val == RkgDispPortHw[RKG_DISP_PORT1].CfgDone &&
            Out.PortMask == 0x3u &&
            M20InBlock(Out.W, Out.Count, 0x1400u, 0x1600u) == 0u && M20InBlock(Out.W, Out.Count, 0x1200u, 0x1400u) == 0u,
        "both ports: %u writes (cluster3 x2, esmart2 x2, cfg_done port 0, esmart0 x2, cfg_done port 1), desktops "
        "untouched", Out.Count);

  // ---- 9. 空指针 ----
  Out.Count = 99u;
  Check(RkgDispCalcMpoResetWrites(NULL, &Out) == 0u && Out.Count == 0u && RkgDispCalcMpoResetWrites(&In, NULL) == 0u,
        "null input or output: 0 writes, output cleared");
}

// =====================================================================================================================
// M21 第 3 版调用的分类与原始参数行的限次（RkgDispCalcMpoRawKind / RkgDispCalcMpoRawDue）
// 输入取自开发板：
//   接口 3.2 开机：内核日志每两秒一对 "mpo3 source 0 planes 1: plane off"（1 个平面，层 0 关着），
//     gpudiag disp 写 "handed over: none"（层 0 没有收下过非 0 的编号）、"v3 count 0 / off 33"；
//   接口 3.0：gpudiag disp 写 "handed over: layer 0 4999 ... reported"（层 0 开着、编号 4999）；
//   接口 3.0 的一笔叠加翻页：层 0 关着、编号 717，层 1 开着（InputFlags 0x5）、编号 1。
// =====================================================================================================================
void
TestMpoRawKind (void)
{
  RKG_DISP_MPO_RAW_PLANE Raw[3];
  RKG_DISP_MPO_LS_PLANE  Ls[3];
  RKG_DISP_MPO_LAYER_SET Set;
  uint32_t               Kind;
  uint32_t               R;
  uint32_t               Nth;
  uint32_t               OffNth;
  uint32_t               Due;

  Section("DSP-MPO-FLIP raw kind");

  // ---- 1. 接口 3.2 的关平面：1 个平面，层 0 关着，编号 0 → 系统关平面；翻页按层号归位后走关平面那一支 ----
  memset(Raw, 0, sizeof(Raw));
  Kind = RkgDispCalcMpoRawKind(Raw, 1u);
  Ls[0].LayerIndex = 0u;
  Ls[0].Enabled = 0u;
  R = RkgDispCalcMpoLayerSet(Ls, 1u, 3u, &Set);
  Check(Kind == RKG_DISP_MPO_RAW_KIND_OFF_SYS && Set.Listed == 0x1u && Set.On == 0x0u,
        "3.2 board call (1 plane, layer 0 disabled, present id 0): kind %u (%s), layer set result %u listed 0x%x on 0x%x",
        Kind, RkgDispCalcMpoRawKindName(Kind), R, Set.Listed, Set.On);

  // ---- 2. 接口 3.0 的桌面呈现：层 0 开着、编号 4999 → 呈现；层 0 开着 ----
  Raw[0].Enabled = 1u;
  Raw[0].PresentId = 4999u;
  Kind = RkgDispCalcMpoRawKind(Raw, 1u);
  Ls[0].Enabled = 1u;
  R = RkgDispCalcMpoLayerSet(Ls, 1u, 3u, &Set);
  Check(Kind == RKG_DISP_MPO_RAW_KIND_PRESENT && R == RKG_DISP_MPO_CHK_OK && Set.On == 0x1u,
        "3.0 board desktop present (layer 0 enabled, present id 4999): kind %u (%s), on 0x%x", Kind,
        RkgDispCalcMpoRawKindName(Kind), Set.On);

  // ---- 3. 接口 3.0 的叠加翻页：层 0 关（717）、层 1 开（1）→ 呈现；只看层 0 那一项 → 呈现把平面关掉 ----
  Raw[0].Enabled = 0u;
  Raw[0].PresentId = 717u;
  Raw[1].Enabled = 1u;
  Raw[1].PresentId = 1u;
  Kind = RkgDispCalcMpoRawKind(Raw, 2u);
  Check(Kind == RKG_DISP_MPO_RAW_KIND_PRESENT, "3.0 board overlay flip (layer 0 off id 717, layer 1 on id 1): kind %u (%s)",
        Kind, RkgDispCalcMpoRawKindName(Kind));
  Kind = RkgDispCalcMpoRawKind(Raw, 1u);
  Check(Kind == RKG_DISP_MPO_RAW_KIND_OFF_ID, "layer 0 off with present id 717 alone: kind %u (%s)", Kind,
        RkgDispCalcMpoRawKindName(Kind));
  // 两个都关、编号只在第二项：仍是呈现把平面关掉（任一项带编号即可）
  Raw[0].PresentId = 0u;
  Raw[1].Enabled = 0u;
  Raw[1].PresentId = 9u;
  Kind = RkgDispCalcMpoRawKind(Raw, 2u);
  Check(Kind == RKG_DISP_MPO_RAW_KIND_OFF_ID, "two planes off, id only on plane 1: kind %u", Kind);

  // ---- 4. 平面数 0 与空表 → 系统关平面；名字都有、不认识的值回 unknown ----
  Check(RkgDispCalcMpoRawKind(Raw, 0u) == RKG_DISP_MPO_RAW_KIND_OFF_SYS &&
            RkgDispCalcMpoRawKind(NULL, 2u) == RKG_DISP_MPO_RAW_KIND_OFF_SYS,
        "0 planes or a null plane list: system plane off");
  Check(strcmp(RkgDispCalcMpoRawKindName(RKG_DISP_MPO_RAW_KIND_PRESENT), "unknown") != 0 &&
            strcmp(RkgDispCalcMpoRawKindName(RKG_DISP_MPO_RAW_KIND_OFF_ID), "unknown") != 0 &&
            strcmp(RkgDispCalcMpoRawKindName(RKG_DISP_MPO_RAW_KIND_OFF_SYS), "unknown") != 0 &&
            strcmp(RkgDispCalcMpoRawKindName(7u), "unknown") == 0,
        "every kind has a name, kind 7 is unknown");

  // ---- 5. 限次的边界 ----
  Check(RkgDispCalcMpoRawDue(0u, 0u) == 0u && RkgDispCalcMpoRawDue(0u, 1u) == 0u, "nth 0: not written");
  Check(RkgDispCalcMpoRawDue(1u, 0u) == 1u && RkgDispCalcMpoRawDue(6u, 0u) == 1u && RkgDispCalcMpoRawDue(7u, 0u) == 0u,
        "first 6 calls written, call 7 with a plane on is not");
  Check(RkgDispCalcMpoRawDue(7u, 1u) == 1u && RkgDispCalcMpoRawDue(100u, 4u) == 1u &&
            RkgDispCalcMpoRawDue(101u, 5u) == 0u,
        "after the first 6: plane-off calls 1..4 written, the 5th is not");

  // ---- 6. 按板上的调用序列数行数 ----
  // 接口 3.2：33 次调用全是系统关平面（v3 count 0 / off 33），写前 6 次
  Due = 0u;
  for (Nth = 1u; Nth <= 33u; Nth++) {
    Due += RkgDispCalcMpoRawDue(Nth, Nth);
  }
  Check(Due == 6u, "3.2 board sequence (33 system plane-offs): %u raw records", Due);
  // 接口 3.0：5955 次呈现，每 1000 次夹一次关平面，写前 6 次加前 4 次关平面
  Due = 0u;
  OffNth = 0u;
  for (Nth = 1u; Nth <= 5955u + 5u; Nth++) {
    uint32_t Off = ((Nth % 1000u) == 0u) ? 1u : 0u;
    OffNth += Off;
    Due += RkgDispCalcMpoRawDue(Nth, (Off != 0u) ? OffNth : 0u);
  }
  Check(Due == 10u, "3.0-like sequence (5955 presents, 5 plane-offs): %u raw records", Due);
}

// =====================================================================================================================
// 多平面全部平面关闭：桌面窗口按扫描地址所在区间关闭或保持开启、关窗一类等锁存，以及下一笔翻页重开
// =====================================================================================================================
void
TestMpoAllOff (void)
{
  RKG_DISP_MPO_ALLOFF_IN   In;
  RKG_DISP_MPO_ALLOFF_PLAN Plan;
  RKG_DISP_MPO_SET         Pend;
  RKG_DISP_MPO_SET         Scan;
  RKG_DISP_MPO_L0_REC      L0Rec;
  RKG_DISP_MPO_CL_AFBC_IN  AfIn;
  RKG_DISP_MPO_CL_AFBC_PLAN AfPlan;
  RKG_DISP_WIN_GEOM        Geom;
  uint32_t                 How;

  Section("DSP-MPO-FLIP all planes off");

  // 1. 开发板实测 raw #634：第 3 版 PlaneCount == 1、层 0 Enabled == 0、PresentId == 0（系统关平面，PASSIVE）：
  //    关叠加窗口 + 关 CLUSTER1 桌面窗口（0x1200 与 0x1300 清 bit0）+ 发 VP1 CFG_DONE 0x00008006 + 等自清。
  memset(&In, 0, sizeof(In));
  In.Version = 3u;
  In.PlaneCount = 1u;
  In.Layer0Listed = 1u;
  In.Layer0On = 0u;
  In.RawKind = RKG_DISP_MPO_RAW_KIND_OFF_SYS;
  In.Port = RKG_DISP_PORT1;
  In.DeskWin = RKG_DISP_WIN_CLUSTER1;
  In.PortReady = 1u;
  In.VpStandby = 0u;
  In.Passive = 1u;
  In.Layer0PresentId = 0ull;
  In.DeskWinOn = 1u;                      // 开发板实测：CLUSTER1 开着，扫描光圈地址 0x41030000（AFBC）
  In.MmuReady = 1u;
  In.DeskScanAddr = 0x41030000ull;
  In.ApertureBase = 0x40000000ull;        // 开发板实测光圈 [0x40000000, 0x80000000)
  In.ApertureSize = 0x40000000ull;
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_SYS && Plan.Desk == RKG_DISP_ALLOFF_DESK_CLOSE &&
            Plan.CloseOverlays == 1u && Plan.CloseDesktop == 1u && Plan.SendCfgDone == 1u &&
            Plan.WaitCfgDone == 1u && Plan.CfgDone == RKG_DISP_CFG_DONE_VP1 &&
            Plan.DeskWriteCount == 2u && Plan.DeskWrites[0].Off == 0x1200u && Plan.DeskWrites[0].Val == 0u &&
            Plan.DeskWrites[1].Off == 0x1300u && Plan.DeskWrites[1].Val == 0u,
        "[board e680 raw #634] flip3 PlaneCount 1 layer 0 disabled PresentId 0 (PASSIVE): close overlays + close "
        "CLUSTER1 + VP1 CFG_DONE + wait");

  // 2. 开发板实测 raw #630：第 3 版 PlaneCount == 1、层 0 Enabled == 0、PresentId == 628（呈现关平面，DIRQL）：
  //    同样关叠加窗口 + 关 CLUSTER1 + 发 VP1 CFG_DONE（DIRQL 不睡眠等待），且编号 628 按既有规则合进完成集上报。
  In.RawKind = RKG_DISP_MPO_RAW_KIND_OFF_ID;
  In.Passive = 0u;
  In.Layer0PresentId = 628ull;
  memset(&Pend, 0, sizeof(Pend));
  memset(&Scan, 0, sizeof(Scan));
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_PRESENT &&
            Plan.CloseOverlays == 1u && Plan.CloseDesktop == 1u && Plan.SendCfgDone == 1u &&
            Plan.WaitCfgDone == 0u && Plan.RecordPresentId == 1u && Plan.PresentId == 628ull,
        "[board e680 raw #630] flip3 layer 0 disabled PresentId 628 (DIRQL): close overlays + close CLUSTER1 + "
        "CFG_DONE without DIRQL wait, PresentId 628 recorded");
  RkgDispCalcMpoSetPut(&Pend, 0u, Plan.PresentId, 0ull, 1u);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  Check(Scan.Id[0] == 628ull && (Scan.Closed & 1u) == 0u,
        "[board e680 raw #630] PresentId 628 latches into Scan.Id[0] with the same commit");

  // 3. 第 3 版 PlaneCount == 0 与第 1 版 Enabled == 0：同上；第 3 版仅关层 0 但未列出的叠加层仍开着时不判全关。
  In.PlaneCount = 0u;
  In.Layer0Listed = 0u;
  In.RawKind = RKG_DISP_MPO_RAW_KIND_OFF_SYS;
  In.Passive = 1u;
  In.Layer0PresentId = 0ull;
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_ZERO &&
            Plan.CloseOverlays == 1u && Plan.CloseDesktop == 1u && Plan.SendCfgDone == 1u && Plan.WaitCfgDone == 1u,
        "flip3 PlaneCount 0: close overlays + close desktop + CFG_DONE + wait");
  In.Version = 1u;
  In.PlaneCount = 1u;
  In.Layer0Listed = 1u;
  In.Layer0On = 0u;
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_V1 &&
            Plan.CloseOverlays == 1u && Plan.CloseDesktop == 1u && Plan.SendCfgDone == 1u && Plan.WaitCfgDone == 1u,
        "flip1 Enabled 0: close overlays + close desktop + CFG_DONE + wait");
  In.Version = 3u;
  In.UnlistedOpenMask = 1u;
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_NONE && Plan.CloseDesktop == 0u &&
            Plan.Desk == RKG_DISP_ALLOFF_DESK_NONE,
        "flip3 layer 0 disabled while unlisted overlay stays open: not all-planes-off");

  // 3a. 桌面窗口按地址所在区间判定（RkgDispCalcMpoAllOffDesk 的次序）。基准：系统关平面、端口 1 CLUSTER1、PASSIVE、
  //     IOMMU 就绪、光圈 [0x40000000, 0x80000000)。
  In.UnlistedOpenMask = 0u;
  In.RawKind = RKG_DISP_MPO_RAW_KIND_OFF_SYS;
  In.Passive = 1u;
  In.DeskScanAddr = 0xE5D10000ull;        // 固件画面经恒等窗口
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_SYS && Plan.Desk == RKG_DISP_ALLOFF_DESK_KEEP &&
            Plan.CloseOverlays == 1u && Plan.CloseDesktop == 0u && Plan.SendCfgDone == 0u &&
            Plan.WaitCfgDone == 0u && Plan.DeskWriteCount == 0u,
        "system plane-off, vop_mmu ready, desktop scanning identity 0xE5D10000: desktop stays enabled, overlays closed");
  In.MmuReady = 0u;
  In.DeskScanAddr = 0x41030000ull;        // 未就绪：光圈不可用，桌面保持启用
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_SYS && Plan.Desk == RKG_DISP_ALLOFF_DESK_KEEP &&
            Plan.CloseDesktop == 0u && Plan.WaitCfgDone == 0u,
        "vop_mmu not ready (aperture unavailable): desktop stays enabled");
  In.MmuReady = 1u;
  In.DeskWinOn = 0u;
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_SYS && Plan.Desk == RKG_DISP_ALLOFF_DESK_IDLE &&
            Plan.CloseOverlays == 1u && Plan.CloseDesktop == 0u && Plan.SendCfgDone == 0u,
        "desktop window not open: only open overlay windows are closed");
  In.DeskWinOn = 1u;
  In.PortReady = 0u;
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_SYS && Plan.Desk == RKG_DISP_ALLOFF_DESK_KEEP &&
            Plan.CloseDesktop == 0u,
        "port not ready with an aperture address: no window write (it would not self-clear), counted as kept");
  In.PortReady = 1u;
  In.VpStandby = 1u;
  Check(RkgDispCalcMpoAllOffPlan(&In, &Plan) == RKG_DISP_ALLOFF_SYS && Plan.Desk == RKG_DISP_ALLOFF_DESK_CLOSE &&
            Plan.CloseDesktop == 1u && Plan.SendCfgDone == 1u && Plan.WaitCfgDone == 0u,
        "vp in standby with an aperture address: close written, no wait (cfg_done does not self-clear in standby)");
  In.VpStandby = 0u;

  // 3b. 光圈边界：起点与最后一页在内，终点 0x80000000 与起点之前一字节不在内；没有页表规划（长度 0）时都不在内。
  Check(RkgDispCalcMpoAllOffDesk(1u, 1u, 1u, 0x40000000ull, 0x40000000ull, 0x40000000ull) ==
                RKG_DISP_ALLOFF_DESK_CLOSE &&
            RkgDispCalcMpoAllOffDesk(1u, 1u, 1u, 0x7FFFF000ull, 0x40000000ull, 0x40000000ull) ==
                RKG_DISP_ALLOFF_DESK_CLOSE &&
            RkgDispCalcMpoAllOffDesk(1u, 1u, 1u, 0x80000000ull, 0x40000000ull, 0x40000000ull) ==
                RKG_DISP_ALLOFF_DESK_KEEP &&
            RkgDispCalcMpoAllOffDesk(1u, 1u, 1u, 0x3FFFFFFFull, 0x40000000ull, 0x40000000ull) ==
                RKG_DISP_ALLOFF_DESK_KEEP &&
            RkgDispCalcMpoAllOffDesk(1u, 1u, 1u, 0x41030000ull, 0ull, 0ull) == RKG_DISP_ALLOFF_DESK_KEEP,
        "aperture bounds: 0x40000000 and 0x7FFFF000 close; 0x80000000, 0x3FFFFFFF and no plan keep");

  // 3c. 处置行的汇总类别：有目标关了桌面为关窗一类；否则有目标保持开启为保持一类；都没开着为未开一类。
  Check(RkgDispCalcMpoAllOffClass(0x2u, 0x1u, 0u) == RKG_DISP_ALLOFF_DESK_CLOSE &&
            RkgDispCalcMpoAllOffClass(0u, 0x1u, 0x2u) == RKG_DISP_ALLOFF_DESK_KEEP &&
            RkgDispCalcMpoAllOffClass(0u, 0u, 0x3u) == RKG_DISP_ALLOFF_DESK_IDLE &&
            RkgDispCalcMpoAllOffClass(0u, 0u, 0u) == RKG_DISP_ALLOFF_DESK_NONE,
        "all-planes-off note class: close > keep > idle > none");
  Check(strcmp(RkgDispCalcMpoAllOffDeskName(RKG_DISP_ALLOFF_DESK_CLOSE), "aperture address, desktop window closed") ==
                0 &&
            strcmp(RkgDispCalcMpoAllOffDeskName(RKG_DISP_ALLOFF_DESK_KEEP),
                   "not an aperture address, desktop window stays enabled") == 0,
        "all-planes-off note names the class");

  // 4. 平面全关清掉 DeskL0.Valid = 0 之后收到一笔层 0 Enabled == 1 的翻页（开发板实测 0x41030000 AFBC 1920x1080）：
  //    必按整张表写入（不走只换地址），源可见时写表含桌面窗口使能位 = 1，SrcHidden 置位时经 RkgDispCalcWinTableHide 置为 0。
  memset(&L0Rec, 0, sizeof(L0Rec));
  L0Rec.Valid = 0u;
  How = RkgDispCalcMpoLayer0How(&L0Rec, 1u, 4, RKG_DISP_LAYOUT_AFBC, RKG_DISP_MPO_FMT_A8B8G8R8, 7680u, 1u, NULL);
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Geom);
  memset(&AfIn, 0, sizeof(AfIn));
  memset(&AfPlan, 0, sizeof(AfPlan));
  AfIn.Window = RKG_DISP_WIN_CLUSTER1;
  AfIn.Format = RKG_DISP_MPO_FMT_A8B8G8R8;
  AfIn.YrgbId = 6u;
  AfIn.UvId = 7u;
  (void)RkgDispCalcDeskAfbcGeom(&Geom, 1920u, 1080u, &AfIn);
  AfIn.Pa = 0x41030000ull;
  AfIn.SysStatus0 = 0x00001000u;
  Check(How == RKG_DISP_MPO_L0_RECORD && RkgDispCalcMpoClusterAfbcWrites(&AfIn, &AfPlan) == RKG_DISP_MPO_CL_OK &&
            AfPlan.W[AfPlan.Writes - 2u].Off == 0x1300u && (AfPlan.W[AfPlan.Writes - 2u].Val & 1u) == 1u &&
            AfPlan.W[AfPlan.Writes - 1u].Off == 0x1200u && (AfPlan.W[AfPlan.Writes - 1u].Val & 1u) == 1u,
        "first flip after all-planes-off (visible): writes whole AFBC table with CLUSTER1 enable bits = 1");
  Check(RkgDispCalcWinTableHide(AfPlan.W, AfPlan.Writes, RKG_DISP_WIN_CLUSTER1) == 2u &&
            (AfPlan.W[AfPlan.Writes - 2u].Val & 1u) == 0u && (AfPlan.W[AfPlan.Writes - 1u].Val & 1u) == 0u,
        "first flip after all-planes-off (SrcHidden = 1): RkgDispCalcWinTableHide sets both enable bits = 0");
}

// 开发板实测的 YUV 叠加翻页序列（第二个口 960×540 1:1、第一个口全部平面关闭、第一个口 960×540 放大至 1920×1080、
// 双缓冲翻页时亮度与色度地址同一次生效、RGB 两口与第二个口 AFBC 拒绝保持不变）。
void
TestMpoYuvBoard (void)
{
  static RKG_DISP_MPO_FLIP    Table;
  static RKG_DISP_MPO_FLIP    CloseTbl;
  static RKG_DISP_MPO_FLIP_IN Fin;
  static RKG_DISP_MPO_CHECK3  ChkOut;
  static M14_SIM              Sim;
  RKG_DISP_MPO_POOL_IN    PoolIn;
  RKG_DISP_MPO_POOL       PoolP1;
  RKG_DISP_MPO_POOL       PoolP0;
  RKG_DISP_MPO_CHECK3_IN  ChkIn;
  RKG_DISP_MPO_PLANE_IN   Planes[2];
  RKG_DISP_MPO_PLANE_IN   Mapped;
  RKG_DISP_MPO_CLOSE_IN   CloseIn;
  RKG_DISP_MPO_LS_PLANE   Ls[2];
  RKG_DISP_MPO_LAYER_SET  Set;
  RKG_DISP_MPO_RAW_PLANE  Raw[2];
  RKG_DISP_WIN_GEOM       GeomP0;
  RKG_DISP_MPO_VSYNC_ITEM Items[3];
  RKG_DISP_MPO_ALLOFF_IN  OffIn;
  RKG_DISP_MPO_ALLOFF_PLAN OffPlan;
  uint64_t                Span = 0u;
  uint32_t                ScreenW = 0u;
  uint32_t                ScreenH = 0u;
  uint32_t                R;
  uint32_t                N;
  uint32_t                Bad;
  uint32_t                i;

  Section("DSP-MPO-YUV yuv board");

  // 第二个口与第一个口在开发板实测层序 0x74563120、归属 0xA5A47730 下的池
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = 0x74563120u;
  PoolIn.PortSel = 0xA5A47730u;
  PoolIn.Port = RKG_DISP_PORT1;
  PoolIn.HwCursor = 1u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP0 | RKG_DISP_DESK_CL_VP1;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER1;
  (void)RkgDispCalcMpoPool(&PoolIn, &PoolP1);
  Check(PoolP1.Planes == 2u && PoolP1.Desktop.Win == RKG_DISP_WIN_CLUSTER1 &&
            PoolP1.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "board port 1 pool: %u planes, cluster1 desktop, esmart0 overlay", PoolP1.Planes);

  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, &PoolP0);
  Check(PoolP0.Planes == 3u && PoolP0.Desktop.Win == RKG_DISP_WIN_CLUSTER2 &&
            PoolP0.Overlay.Win == RKG_DISP_WIN_CLUSTER3 && PoolP0.Overlay2.Win == RKG_DISP_WIN_ESMART2,
        "board port 0 pool: %u planes, cluster2 desktop, cluster3 + esmart2 overlays", PoolP0.Planes);

  // ---- 1. 开发板实测：第二个口 NV12 960×540、行距 1024、色度起点 552960（0x87000）、ColorSpaceType 8、
  //         目标 (480,270,1440,810)、缓冲 A 首地址 0xD8F14000（UV 0xD8F9B000） ----
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 1024u, 540u, 552960ull, &Span) == 1u &&
            Span == 829440ull && Span <= 831488ull,
        "board port 1 nv12 span: %llu bytes within the 831488-byte allocation", (unsigned long long)Span);

  PlaneDefault(&Planes[0], 0u, PoolP1.Desktop.Win);
  Planes[0].Blend = 1u;
  PlaneDefault(&Planes[1], 1u, PoolP1.Overlay.Win);
  Planes[1].Format = RKG_DISP_MPO_FMT_NV12;
  Planes[1].Pitch = 1024u;
  Planes[1].AllocWidth = 960u;
  Planes[1].AllocHeight = 540u;
  Planes[1].ChromaOffset = 552960ull;
  Planes[1].SegScannable = 1u;
  Planes[1].SegSet = 1u << 2;
  Planes[1].SrcLeft = 0;
  Planes[1].SrcTop = 0;
  Planes[1].SrcRight = 960;
  Planes[1].SrcBottom = 540;
  Planes[1].DstLeft = 480;
  Planes[1].DstTop = 270;
  Planes[1].DstRight = 1440;
  Planes[1].DstBottom = 810;
  Planes[1].ClipRight = 1440;
  Planes[1].ClipBottom = 810;
  Planes[1].ColorSpace = 8u;
  Planes[1].Blend = 0u;

  memset(&ChkIn, 0, sizeof(ChkIn));
  ChkIn.Source = 0u;
  ChkIn.ModeWidth = 1920u;
  ChkIn.ModeHeight = 1080u;
  ChkIn.PlaneCount = 2u;
  ChkIn.Planes = Planes;
  ChkIn.Pool = &PoolP1;
  ChkIn.OutputColorSpace = 0u;
  ChkIn.Encoding = RKG_DISP_MPO_WIRE_RGB;
  R = RkgDispCalcMpoCheck3(&ChkIn, &ChkOut);
  Check(R == RKG_DISP_MPO_CHK_OK && ChkOut.Planes == 2u,
        "board port 1 nv12 960x540 cs 8 check: accepted (%u planes)", ChkOut.Planes);

  memset(&Fin, 0, sizeof(Fin));
  Fin.Port = RKG_DISP_PORT1;
  Fin.Planes = 2u;
  Fin.MaxPlanes = PoolP1.Planes;
  Fin.PoolPlanes = PoolP1.Planes;
  Fin.Layer = 1u;
  Fin.DeskWin = PoolP1.Desktop.Win;
  Fin.OverWin = PoolP1.Overlay.Win;
  Fin.OverMixerOff = PoolP1.Overlay.MixerOff;
  Fin.DeskMixerOff = PoolP1.Desktop.MixerOff;
  Fin.DeskBlend = RKG_DISP_MPO_BLEND_ALPHA;
  Fin.ScreenW = 1920u;
  Fin.ScreenH = 1080u;
  Fin.DeskPa = 0xD7AD8000ull;
  Fin.SysStatus0 = 0x00001002u;
  RkgDispCalcMpoPlaneWinIn(&Planes[1], &PoolP1.Overlay, 1920u, 1080u, 0xD8F14000ull, RKG_DISP_MPO_WIRE_RGB, 0u,
                           &Fin.Over);
  Fin.Over.ChromaOffset = 552960ull;
  Fin.Over.Y2r = 1u;
  Fin.Over.YuvCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 19u && Table.OvWin[0] == RKG_DISP_WIN_ESMART0,
        "board port 1 nv12 flip table: ok, %u writes on esmart0", Table.Count);
  Check(Table.W[7].Off == 0x1814u && Table.W[7].Val == 0xD8F14000u &&
            Table.W[8].Off == 0x1818u && Table.W[8].Val == 0xD8F9B000u &&
            Table.W[8].Val - Table.W[7].Val == 552960u,
        "esmart0 luma 0x%08X and chroma 0x%08X differ by 552960 (0x87000)", Table.W[7].Val, Table.W[8].Val);
  Check(Table.W[6].Off == 0x181Cu && Table.W[6].Val == 0x01000100u &&
            Table.W[5].Off == 0x1810u && Table.W[5].Val == 0x00010008u &&
            Table.W[13].Off == 0x1800u && Table.W[13].Val == 0x00000005u,
        "esmart0 vir 0x%08X (256 dwords luma + 256 dwords uv), region0_ctrl 0x%08X (fmt 4, uv_swap 1), ctrl0 0x%08X "
        "(y2r 1, bt709l)", Table.W[6].Val, Table.W[5].Val, Table.W[13].Val);

  // ---- 2. 一次翻页同时更新亮度与色度地址：缓冲 A (0xD8F14000 / 0xD8F9B000) -> 缓冲 B (0xD8FDF000 / 0xD9066000) ----
  ShadowReset();
  ShadowApply(&Table.W[1], Table.Count - 1u, 1, NULL);
  ShadowFrame();
  Check(ShadowRead(0x1814u) == 0xD8F14000u && ShadowRead(0x1818u) == 0xD8F9B000u,
        "frame 1 latched: active luma 0x%08X and chroma 0x%08X both on buffer A", ShadowRead(0x1814u),
        ShadowRead(0x1818u));

  Fin.Over.Pa = 0xD8FDF000ull;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.W[7].Val == 0xD8FDF000u && Table.W[8].Val == 0xD9066000u,
        "frame 2 write list: luma 0x%08X, chroma 0x%08X", Table.W[7].Val, Table.W[8].Val);
  ShadowApply(&Table.W[1], Table.Count - 1u, 1, NULL);
  // CFG_DONE 生效前硬件活动寄存器仍同时指向缓冲 A，绝不会一平面对 A、一平面对 B
  Check(ShadowRead(0x1814u) == 0xD8F14000u && ShadowRead(0x1818u) == 0xD8F9B000u,
        "before cfg_done latches: active luma 0x%08X and chroma 0x%08X both remain on buffer A",
        ShadowRead(0x1814u), ShadowRead(0x1818u));
  ShadowFrame();
  Check(ShadowRead(0x1814u) == 0xD8FDF000u && ShadowRead(0x1818u) == 0xD9066000u,
        "single cfg_done latch: active luma 0x%08X and chroma 0x%08X update together to buffer B",
        ShadowRead(0x1814u), ShadowRead(0x1818u));

  // ---- 3. 开发板实测：第一个口 NV12 960×540 -> 1920×1080 放大（源 1920×1080 拉伸到 3840×2160，scale 0x7fee 0x7fe1） ----
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 7680u,
                           3840u, 2160u, &GeomP0);
  Check(R == 1u, "port 0 path geometry 1920x1080 -> 3840x2160");

  {
    RKG_DISP_MPO_ASSIGN Asg;

    Planes[0].Window = PoolP0.Desktop.Win;
    Planes[1].Window = PoolP0.Overlay.Win;
    Planes[1].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
    Check(RkgDispCalcMpoAssignPlanes(&PoolP0, Planes, 2u, &Asg) == RKG_DISP_MPO_AS_OK &&
              Asg.Win[0] == RKG_DISP_WIN_ESMART2,
          "board port 0 nv12 assigns layer 1 to esmart2");
    Planes[1].Window = Asg.Win[0];
    ChkIn.Source = 1u;
    ChkIn.Pool = &PoolP0;
    ChkIn.DeskGeom = &GeomP0;
    R = RkgDispCalcMpoCheck3(&ChkIn, &ChkOut);
    Check(R == RKG_DISP_MPO_CHK_OK && ChkOut.Planes == 2u,
          "board port 0 nv12 960x540 -> 1920x1080 check: accepted (%u planes)", ChkOut.Planes);
  }

  R = RkgDispCalcMpoOverlayPath(&Planes[1], &GeomP0, 1920u, 1080u, &Mapped, &ScreenW, &ScreenH);
  Check(R == RKG_DISP_MPO_PATH_OK && ScreenW == 3840u && ScreenH == 2160u &&
            Mapped.DstLeft == 960 && Mapped.DstTop == 540 && Mapped.DstRight == 2880 && Mapped.DstBottom == 1620,
        "board port 0 path map: dst %d,%d,%d,%d on %ux%u", Mapped.DstLeft, Mapped.DstTop, Mapped.DstRight,
        Mapped.DstBottom, ScreenW, ScreenH);

  memset(&Fin, 0, sizeof(Fin));
  Fin.Port = RKG_DISP_PORT0;
  Fin.Planes = 2u;
  Fin.MaxPlanes = PoolP0.Planes;
  Fin.PoolPlanes = PoolP0.Planes;
  Fin.Layer = 1u;
  Fin.DeskWin = PoolP0.Desktop.Win;
  Fin.OverWin = RKG_DISP_WIN_ESMART2;
  Fin.OverMixerOff = PoolP0.Overlay2.MixerOff;
  Fin.DeskMixerOff = PoolP0.Desktop.MixerOff;
  Fin.DeskBlend = RKG_DISP_MPO_BLEND_ALPHA;
  Fin.ScreenW = ScreenW;
  Fin.ScreenH = ScreenH;
  Fin.DeskPa = 0xD5A78000ull;
  Fin.SysStatus0 = 0x00001002u;
  Mapped.Window = RKG_DISP_WIN_ESMART2;
  RkgDispCalcMpoPlaneWinIn(&Mapped, &PoolP0.Overlay2, ScreenW, ScreenH, 0xD93D6000ull, RKG_DISP_MPO_WIRE_RGB, 0u,
                           &Fin.Over);
  Fin.Over.ChromaOffset = 552960ull;
  Fin.Over.Y2r = 1u;
  Fin.Over.YuvCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoFlipTable(&Fin, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 19u && Table.OvWin[0] == RKG_DISP_WIN_ESMART2,
        "board port 0 nv12 2x upscale flip table: ok, %u writes on esmart2", Table.Count);
  Check(Table.W[1].Off == 0x1C34u && Table.W[1].Val == 0x7FE17FEEu &&
            Table.W[3].Off == 0x1C30u && Table.W[3].Val == 0x00005959u &&
            Table.W[7].Off == 0x1C14u && Table.W[7].Val == 0xD93D6000u &&
            Table.W[8].Off == 0x1C18u && Table.W[8].Val == 0xD945D000u &&
            Table.W[10].Off == 0x1C24u && Table.W[10].Val == 0x0437077Fu &&
            Table.W[11].Off == 0x1C28u && Table.W[11].Val == 0x021C03C0u,
        "esmart2 scale_yrgb 0x%08X (x 0x7FEE, y 0x7FE1), dsp_info 0x%08X (1920x1080), dsp_st 0x%08X (960,540), "
        "uv 0x%08X", Table.W[1].Val, Table.W[10].Val, Table.W[11].Val, Table.W[8].Val);

  // ---- 4. 开发板实测：第一个口"全部平面关闭"一笔（两个平面 InputFlags 0x0，present id 973 与 922） ----
  // DDI 文档（DXGK_MULTIPLANE_OVERLAY_PLANE3 / DXGK_PLANE_SPECIFIC_INPUT_FLAGS）只定义各叠加平面的开关位，未规定
  // 全部平面 Enabled=0 时关闭显示源（源可见性归 DxgkDdiSetVidPnSourceVisibility）。桌面窗口 CLUSTER2 扫描的
  // 0xD5260000 不在光圈之内（不会因报完成被撤下），因此保持开启并继续扫描上一帧，只关闭已开的叠加窗口 ESMART2，
  // 两个平面的 PresentId 在同一笔上报。同一笔若桌面扫描的是光圈地址，则桌面窗口随同关闭（见本节末尾的对照）。
  Raw[0].Enabled = 0u;
  Raw[0].PresentId = 973ull;
  Raw[1].Enabled = 0u;
  Raw[1].PresentId = 922ull;
  Check(RkgDispCalcMpoRawKind(Raw, 2u) == RKG_DISP_MPO_RAW_KIND_OFF_ID,
        "board raw #5324 (present id 973 and 922, both disabled): classified as present that turns planes off");

  Ls[0].LayerIndex = 0u;
  Ls[0].Enabled = 0u;
  Ls[1].LayerIndex = 1u;
  Ls[1].Enabled = 0u;
  R = RkgDispCalcMpoLayerSet(Ls, 2u, PoolP0.Planes, &Set);
  Check(R == RKG_DISP_MPO_CHK_OFF && Set.Listed == 0x3u && Set.On == 0x0u,
        "board all-planes-off layer set: listed 0x%X, on 0x%X -> RKG_DISP_MPO_OFF branch", Set.Listed, Set.On);

  // 先把第一个口 CLUSTER2 桌面与 ESMART2 叠加窗口置为正在扫描上一帧，再执行关叠加窗口清单
  ShadowReset();
  ShadowSet(0x1400u, 0x00000001u);               // CLUSTER2 WIN_CTRL0 bit0 = 1（开着）
  ShadowSet(0x1500u, 0x00000003u);               // CLUSTER2 CLUSTER_CTRL bit0 = 1（开着）
  ShadowSet(0x1410u, 0xD5260000u);               // CLUSTER2 上一帧桌面地址
  ShadowApply(&Table.W[1], Table.Count - 1u, 1, NULL);
  ShadowFrame();
  Check((ShadowRead(0x1C10u) & RKG_DISP_LAYER_WIN_EN) != 0u, "before all-planes-off: esmart2 is enabled");

  memset(&CloseIn, 0, sizeof(CloseIn));
  CloseIn.Port = RKG_DISP_PORT0;
  CloseIn.OverWin = RKG_DISP_WIN_ESMART2;
  CloseIn.OverOn = 1u;                           // 有窗口：编号 0 是 CLUSTER0，所以"有没有"看这一位
  CloseIn.Ctrl = ShadowRead(0x1C10u);
  N = RkgDispCalcMpoCloseTable(&CloseIn, &CloseTbl);
  Bad = 0u;
  for (i = 1u; i < CloseTbl.Count; i++) {
    if (CloseTbl.W[i].Off >= 0x1400u && CloseTbl.W[i].Off < 0x1600u) {
      Bad++;
    }
  }
  Check(N == 3u && CloseTbl.CloseWin[0] == RKG_DISP_WIN_ESMART2 && Bad == 0u,
        "all-planes-off close table: closes esmart2 (%u entries), 0 writes to desktop cluster2 block", N);
  ShadowApply(&CloseTbl.W[1], CloseTbl.Count - 1u, 1, NULL);
  ShadowFrame();
  Check((ShadowRead(0x1400u) & 1u) == 1u && (ShadowRead(0x1500u) & 1u) == 1u && ShadowRead(0x1410u) == 0xD5260000u &&
            (ShadowRead(0x1C10u) & RKG_DISP_LAYER_WIN_EN) == 0u && (ShadowRead(0x1C00u) & 1u) == 0u,
        "after all-planes-off commit: cluster2 stays enabled scanning 0x%08X, esmart2 win_en=0 and y2r=0",
        ShadowRead(0x1410u));

  memset(&Sim, 0, sizeof(Sim));
  Sim.Feed[0] = 1u;                              // 端口 0 由源 1 输入（开发板实测扩展拓扑）
  Sim.Feed[1] = 0u;
  Sim.Needed[1] = 0x1u;
  Sim.Scan[1].Id[0] = 930ull;
  Sim.Scan[1].Id[1] = 768ull;
  Sim.Scan[1].Mst[1] = 0xD93D6000ull;
  M14Pend(&Sim, 1u, 1u, 0u, 0u, 1u);             // RkgDispMpoClosePort 记层 1 关掉
  M14Pend(&Sim, 1u, 0u, 973ull, 0u, 1u);         // RkgDispMpoCallRecord 补层 0 的 973 与层 1 的 922
  M14Pend(&Sim, 1u, 1u, 922ull, 0u, 1u);
  M14Commit(&Sim, 1u, 0u);
  M14Frame(&Sim, 0u);
  N = M14Dpc(&Sim, 1u, Items);
  Check(N == 2u && Items[0].Layer == 0u && Items[0].PresentId == 973ull &&
            Items[1].Layer == 1u && Items[1].PresentId == 922ull,
        "all-planes-off vsync report: layer 0 id %llu and closed layer 1 id %llu reported together",
        (unsigned long long)Items[0].PresentId, (unsigned long long)Items[1].PresentId);

  // 桌面层的处置按扫描地址所在区间：退役前板上读数 0xD5260000（IOMMU 未就绪时的物理地址口径）与恒等窗口地址
  // 0xE5D10000（IOMMU 就绪）都保持开启；光圈地址 0x41030000 关闭 CLUSTER2（0x1400 与 0x1500 清 bit0）并发 VP2 CFG_DONE。
  memset(&OffIn, 0, sizeof(OffIn));
  OffIn.Version = 3u;
  OffIn.PlaneCount = 2u;
  OffIn.Layer0Listed = 1u;
  OffIn.RawKind = RKG_DISP_MPO_RAW_KIND_OFF_ID;
  OffIn.Layer0PresentId = 973ull;
  OffIn.Port = RKG_DISP_PORT0;
  OffIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  OffIn.PortReady = 1u;
  OffIn.Passive = 0u;                     // 开发板实测这一笔在 DIRQL 进入
  OffIn.DeskWinOn = 1u;
  OffIn.MmuReady = 0u;
  OffIn.DeskScanAddr = 0xD5260000ull;
  Check(RkgDispCalcMpoAllOffPlan(&OffIn, &OffPlan) == RKG_DISP_ALLOFF_PRESENT &&
            OffPlan.Desk == RKG_DISP_ALLOFF_DESK_KEEP && OffPlan.CloseDesktop == 0u && OffPlan.CloseOverlays == 1u &&
            OffPlan.RecordPresentId == 1u && OffPlan.PresentId == 973ull,
        "board raw #5324 desktop 0xD5260000 with vop_mmu not ready: cluster2 stays enabled, overlays closed");
  OffIn.MmuReady = 1u;
  OffIn.ApertureBase = 0x40000000ull;
  OffIn.ApertureSize = 0x40000000ull;
  OffIn.DeskScanAddr = 0xE5D10000ull;
  Check(RkgDispCalcMpoAllOffPlan(&OffIn, &OffPlan) == RKG_DISP_ALLOFF_PRESENT &&
            OffPlan.Desk == RKG_DISP_ALLOFF_DESK_KEEP && OffPlan.CloseDesktop == 0u,
        "same call, vop_mmu ready, desktop on identity 0xE5D10000: cluster2 stays enabled");
  OffIn.DeskScanAddr = 0x41030000ull;
  Check(RkgDispCalcMpoAllOffPlan(&OffIn, &OffPlan) == RKG_DISP_ALLOFF_PRESENT &&
            OffPlan.Desk == RKG_DISP_ALLOFF_DESK_CLOSE && OffPlan.CloseDesktop == 1u && OffPlan.SendCfgDone == 1u &&
            OffPlan.CfgDone == RKG_DISP_CFG_DONE_VP2 && OffPlan.WaitCfgDone == 0u && OffPlan.DeskWriteCount == 2u &&
            OffPlan.DeskWrites[0].Off == 0x1400u && OffPlan.DeskWrites[0].Val == 0u &&
            OffPlan.DeskWrites[1].Off == 0x1500u && OffPlan.DeskWrites[1].Val == 0u,
        "same call, desktop on aperture 0x41030000: cluster2 closed (0x1400, 0x1500) with VP2 CFG_DONE, no DIRQL wait");

  // ---- 5. 对照：RGB 叠加平面在第一个口走 CLUSTER3 通过，第二个口 AFBC 叠加平面在 ESMART0 被拒（行为不变） ----
  PlaneDefault(&Planes[0], 0u, PoolP0.Desktop.Win);
  Planes[0].Blend = 1u;
  PlaneDefault(&Planes[1], 1u, PoolP0.Overlay.Win);
  Planes[1].Format = RKG_DISP_FMT_A8R8G8B8;
  Planes[1].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[1].Pitch = 3840u;
  Planes[1].AllocWidth = 960u;
  Planes[1].AllocHeight = 540u;
  Planes[1].SrcRight = 960;
  Planes[1].SrcBottom = 540;
  Planes[1].DstLeft = 480;
  Planes[1].DstTop = 270;
  Planes[1].DstRight = 1440;
  Planes[1].DstBottom = 810;
  Planes[1].ClipRight = 1440;
  Planes[1].ClipBottom = 810;
  Planes[1].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  ChkIn.Source = 1u;
  ChkIn.Pool = &PoolP0;
  ChkIn.DeskGeom = &GeomP0;
  R = RkgDispCalcMpoCheck3(&ChkIn, &ChkOut);
  Check(R == RKG_DISP_MPO_CHK_OK && ChkOut.Planes == 2u,
        "port 0 afbc rgb overlay still accepted on cluster3");

  Planes[0].Window = PoolP1.Desktop.Win;
  Planes[1].Window = PoolP1.Overlay.Win;
  ChkIn.Source = 0u;
  ChkIn.Pool = &PoolP1;
  ChkIn.DeskGeom = NULL;
  R = RkgDispCalcMpoCheck3(&ChkIn, &ChkOut);
  Check(R == RKG_DISP_MPO_CHK_REJECT && ChkOut.Plane == 1u &&
            (ChkOut.Field == RKG_DISP_MPO_F_WINDOW || ChkOut.Field == RKG_DISP_MPO_F_LAYOUT),
        "port 1 afbc rgb overlay still rejected on esmart0 (field %u)", ChkOut.Field);
}
