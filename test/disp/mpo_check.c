// mpo_check.c：hosttest_mpo 的用例之一，覆盖核对——第 3 版逐平面核对、源到端口与 Mpo 档位、后合成缩放的切换
//   与折算、叠加窗口的分派、日志里一个平面写的窗口（DSP-MPO-CHECK check/ports/layer window，DSP-MPO-PSCL 两节，
//   DSP-MPO-YUV assign）。
// 各节的说明见 test/hosttest_mpo.c 开头。本文件单独编译，同 test/hosttest_mpo.c、其余 test/disp/mpo_*.c 与
//   driver\dispout_mpo_calc.c、driver\dispout_calc.c 链接成 hosttest_mpo.exe（test/run-disp.ps1 第 4 节）；节的先后由
//   hosttest_mpo.c 的 main 决定。跨文件共用的板上读数宏、影子寄存器夹具与各节入口在 hosttest_mpo.h 声明；只在本文件
//   用到的辅助保持 static。
// 文档：DSP-MPO
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_mpo.h"

// =====================================================================================================================
// DSP-MPO-CHECK check：第 3 版核对的逐平面判
// =====================================================================================================================
// 一个开着的 32 位 RGB 平面，几何按源模式 1920x1080 整面，其余字段取系统常见的缺省值。
void
PlaneDefault (RKG_DISP_MPO_PLANE_IN *P, uint32_t Layer, uint32_t Win)
{
  memset(P, 0, sizeof(*P));
  P->LayerIndex = Layer;
  P->Window = Win;
  P->Enabled = 1u;
  P->Format = RKG_DISP_FMT_A8R8G8B8;
  P->Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  P->AllocWidth = 1920u;
  P->AllocHeight = 1080u;
  P->Pitch = 7680u;                               // 1920 × 4 字节（线性分配的行距）
  P->SrcLeft = 0;
  P->SrcTop = 0;
  P->SrcRight = 1920;
  P->SrcBottom = 1080;
  P->DstLeft = 0;
  P->DstTop = 0;
  P->DstRight = 1920;
  P->DstBottom = 1080;
  P->Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  P->FlipFlags = 0u;
  P->Blend = 0u;
  P->ColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
  P->StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  P->SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_DEFAULT;
}

// 两个平面的基准请求：平面 0 是桌面整面（1920x1080），平面 1 是叠加窗口，源 100x100 放大 8 倍到 800x800。
// 源 1、模式 1920x1080、格式 21、旋转 1 取自开发板实测的那一次翻页；段与地址同一次读数。
static void
CheckBase (RKG_DISP_MPO_CHECK3_IN *In, RKG_DISP_MPO_PLANE_IN *Planes, const RKG_DISP_MPO_POOL *Pool)
{
  memset(In, 0, sizeof(*In));
  In->Source = 1u;
  In->ModeWidth = 1920u;
  In->ModeHeight = 1080u;
  In->OutputColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
  In->PlaneCount = 2u;
  In->Planes = Planes;
  In->Pool = Pool;
  PlaneDefault(&Planes[0], 0u, Pool->Desktop.Win);
  PlaneDefault(&Planes[1], 1u, Pool->Overlay.Win);
  Planes[1].Format = RKG_DISP_MPO_FMT_A8B8G8R8;   // 叠加平面常是 RGBA8
  Planes[1].Blend = RKG_DISP_MPO_BLEND_ALPHA;     // 系统的 AlphaBlend 是预乘的
  Planes[1].SrcRight = 100;
  Planes[1].SrcBottom = 100;
  Planes[1].DstLeft = 960;
  Planes[1].DstTop = 0;
  Planes[1].DstRight = 1760;                      // 宽 800 = 8 倍
  Planes[1].DstBottom = 800;
}

// 一次拒绝的断言：结果、平面序号、字段码与取值一起看，日志按字段名写原因。
void
CheckReject (const RKG_DISP_MPO_CHECK3 *Out, uint32_t Plane, uint32_t Field, uint32_t Value, const char *What)
{
  Check(Out->Result == RKG_DISP_MPO_CHK_REJECT && Out->Plane == Plane && Out->Field == Field &&
            Out->Value == Value,
        "%s: rejected at plane %u, field %s, value %u (got plane %u, field %s, value %u)", What, Plane,
        RkgDispCalcMpoFieldName(Field), Value, Out->Plane, RkgDispCalcMpoFieldName(Out->Field), Out->Value);
}

// 带原因串的拒绝：字段与取值之外，另看纯函数给的那句英文原因（日志接在行尾）。
void
CheckRejectWhy (const RKG_DISP_MPO_CHECK3 *Out, uint32_t Plane, uint32_t Field, uint32_t Value, const char *Why,
                const char *What)
{
  CheckReject(Out, Plane, Field, Value, What);
  Check(Out->Why != NULL && strcmp(Out->Why, Why) == 0, "%s: reason \"%s\" (got \"%s\")", What, Why,
        (Out->Why != NULL) ? Out->Why : "(null)");
}

// 分组核对的一次拒绝：除结果、平面序号、字段与取值，还看失败的是哪个源。
static void
CheckGroupReject (const RKG_DISP_MPO_CHECK3 *Out, uint32_t Source, uint32_t Plane, uint32_t Field, uint32_t Value,
                  const char *What)
{
  Check(Out->Result == RKG_DISP_MPO_CHK_REJECT && Out->Source == Source && Out->Plane == Plane &&
            Out->Field == Field && Out->Value == Value,
        "%s: rejected at source %u plane %u, field %s, value %u (got source %u plane %u, field %s, value %u)", What,
        Source, Plane, RkgDispCalcMpoFieldName(Field), Value, Out->Source, Out->Plane,
        RkgDispCalcMpoFieldName(Out->Field), Out->Value);
}

void
TestMpoCheck (void)
{
  RKG_DISP_MPO_POOL_IN   PoolIn;
  RKG_DISP_MPO_POOL      Pool1;
  RKG_DISP_MPO_POOL      Pool0;
  RKG_DISP_MPO_POOL      PoolCursor;
  RKG_DISP_MPO_CHECK3_IN In;
  RKG_DISP_MPO_CHECK3    Out;
  RKG_DISP_MPO_PLANE_IN  Planes[3];
  uint32_t               R;

  Section("DSP-MPO-CHECK check");

  // 状态 A 的两个口的池。层 0 在最上，叠加窗口在桌面之下：
  //   Pool0：第一个口缺省（ESMART2 桌面，层 1 CLUSTER3，层 2 CLUSTER2），PoolCursor 是同一口硬件光标开着时的池；
  //   PoolDef1：第二个口缺省（ESMART0 桌面，层 1 CLUSTER1）；
  //   Pool1：第二个口 DeskCluster bit1（层序 0x76543120，CLUSTER1 桌面，层 1 是 Esmart 窗口 ESMART0），
  //     下面 Esmart 叠加窗口的各条用例都按它；
  //   PoolBoth：第一个口记录在 CLUSTER2（层序 0x74563210，层 1 CLUSTER3，层 2 ESMART2）。
  RKG_DISP_MPO_POOL PoolDef1;
  RKG_DISP_MPO_POOL PoolP1Cl;
  RKG_DISP_MPO_POOL PoolBoth;
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_A;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Mpo = 1u;
  PoolIn.Port = RKG_DISP_PORT1;
  RkgDispCalcMpoPool(&PoolIn, &PoolDef1);
  PoolIn.Port = RKG_DISP_PORT0;
  RkgDispCalcMpoPool(&PoolIn, &Pool0);
  PoolIn.HwCursor = 1u;
  RkgDispCalcMpoPool(&PoolIn, &PoolCursor);
  Check(PoolDef1.Planes == 2u && Pool0.Planes == 3u && PoolCursor.Planes == 3u,
        "state A pools: port 1 %u plane(s), port 0 %u plane(s), port 0 with the cursor %u plane(s)", PoolDef1.Planes,
        Pool0.Planes, PoolCursor.Planes);
  PoolIn.HwCursor = 0u;
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP1;
  PoolIn.LayerSel = MPO_LS_P1_CL1;
  PoolIn.Port = RKG_DISP_PORT1;
  RkgDispCalcMpoPool(&PoolIn, &Pool1);
  PoolP1Cl = Pool1;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.Port = RKG_DISP_PORT0;
  RkgDispCalcMpoPool(&PoolIn, &PoolBoth);
  PoolIn.DeskWin = 0u;
  PoolIn.DeskCluster = 0u;
  PoolIn.LayerSel = MPO_LS_A;
  Check(PoolP1Cl.Planes == 2u && PoolP1Cl.Desktop.Win == RKG_DISP_WIN_CLUSTER1 &&
            PoolP1Cl.Overlay.Win == RKG_DISP_WIN_ESMART0 && PoolP1Cl.Overlay2.Win == 0u,
        "combo port1 cluster: %u plane(s), desktop cluster1, overlay esmart0", PoolP1Cl.Planes);
  Check(PoolBoth.Planes == 3u && PoolBoth.Desktop.Win == RKG_DISP_WIN_CLUSTER2 &&
            PoolBoth.Overlay.Win == RKG_DISP_WIN_CLUSTER3 && PoolBoth.Overlay2.Win == RKG_DISP_WIN_ESMART2,
        "combo both cluster: %u plane(s), desktop cluster2, overlays cluster3 + esmart2", PoolBoth.Planes);

  // ---- 板上那一次第 3 版的单平面翻页：源 1、平面数 1、层号 0、开着、上下文 1、段 2 地址 0xdf409000 ----
  // 段、地址与上下文由 dispout_calc.c 的 RkgDispCalcMpo3Check 判（hosttest_disp 的 D19、D35），这里判平面
  // 属性：源 1 的那一次写到端口 0（源 1 的位图 0x1），层 0 落在桌面窗口 ESMART2 上。
  memset(&In, 0, sizeof(In));
  In.Source = 1u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  In.Pool = &Pool0;
  PlaneDefault(&Planes[0], 0u, Pool0.Desktop.Win);
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u && Out.Field == RKG_DISP_MPO_F_NONE,
        "board single plane (source 1, layer 0, ctx 1, segment 2, addr 0xdf409000): ok, %u plane(s)", Out.Planes);
  Check(Planes[0].Window == RKG_DISP_WIN_ESMART2 && Planes[0].Format == 21u && Planes[0].Rotation == 1u,
        "board single plane: layer 0 -> esmart2, format %u, rotation %u (from the board log)", Planes[0].Format,
        Planes[0].Rotation);

  // ---- 两个平面：8 倍放大放行 ----
  CheckBase(&In, Planes, &Pool1);
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "two planes, 8x stretch: ok, %u plane(s)", Out.Planes);

  // ---- 8.01 倍：拒，倍率按 1/1000 报 8010 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].DstRight = 1761;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 8010u, "two planes, 8.01x stretch");

  // ---- 奇宽降采样：拒，字段是源宽 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].SrcRight = 401;
  Planes[1].SrcBottom = 300;
  Planes[1].DstLeft = 0;
  Planes[1].DstRight = 100;
  Planes[1].DstBottom = 100;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SRC_WIDTH, 401u, "odd source width in a downscale");

  // ---- 偶宽降采样：同样拒（缩小报 1.0，本批不放行），字段是倍率 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].SrcRight = 400;
  Planes[1].SrcBottom = 300;
  Planes[1].DstLeft = 0;
  Planes[1].DstRight = 100;
  Planes[1].DstBottom = 100;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 250u, "even source width in a 4x downscale (shrink 1.0)");

  // ---- 目标矩形越过源模式右、下边：Esmart 写表裁剪，核对用同一张表试算 ----
  // 8 倍放大的平面越过右边 1 列：裁到 960 列后源按比例向下取整成 99 列，倍率 9.69 超过 8，写表拒，核对同样拒
  CheckBase(&In, Planes, &Pool1);
  Planes[1].DstRight = 1921;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 9696u, "8x plane past the 1920 wide mode (clipped 960 from 99)");
  // 1:1 的平面越过右下角：写表裁剪，放行
  CheckBase(&In, Planes, &Pool1);
  Planes[1].SrcRight = 200;
  Planes[1].SrcBottom = 200;
  Planes[1].DstLeft = 1820;
  Planes[1].DstTop = 980;
  Planes[1].DstRight = 2020;
  Planes[1].DstBottom = 1180;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "1:1 plane past the bottom right corner: ok (the write table clips)");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].DstBottom = 1081;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 10909u, "plane 1081 high past the 1080 high mode (clipped 1080 from 99)");

  // ---- 目标矩形的左、上为负：裁剪归写表，核对按同一张表试算 ----
  // 8 倍放大裁掉左 100 列：屏内 700 列对源 87 列（向下取整），8.05 倍超过 8，写表拒，核对同样拒
  CheckBase(&In, Planes, &Pool1);
  Planes[1].DstLeft = -100;
  Planes[1].DstTop = -50;
  Planes[1].DstRight = 700;
  Planes[1].DstBottom = 750;   // 宽高仍是 800 = 8 倍
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 8045u, "8x plane partly off the top left corner (clipped 700 from 87)");
  // 4 倍放大裁掉左上：裁剪后仍在 8 倍内，放行
  Planes[1].DstLeft = -100;
  Planes[1].DstTop = -50;
  Planes[1].DstRight = 300;
  Planes[1].DstBottom = 350;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
        "4x plane partly off the top left corner: ok (the write table clips)");
  // 整块在左边界之外：拒
  CheckBase(&In, Planes, &Pool1);
  Planes[1].DstLeft = -1000;
  Planes[1].DstRight = -200;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_DST_RIGHT, (uint32_t)-200, "dst rect entirely left of the mode");

  // ---- 核对与写表同一结论（核对用翻页的写表试算）：每组同时调核对与写表，两者都放行或都拒 ----
  {
    RKG_DISP_MPO_WIN_IN   Wi;
    RKG_DISP_MPO_WIN_PLAN Plan;
    RKG_DISP_MPO_FLIP_IN Fi;
    RKG_DISP_MPO_FLIP    Ft;
    uint32_t             Chk;
    uint32_t             Tab;

    // 1. 线性分配 1920×1088、源取 1920×1080（系统常给的对齐分配）：Esmart 叠加放行；翻页不再要求分配宽高等于源
    CheckBase(&In, Planes, &Pool1);
    Planes[1].AllocWidth = 1920u;
    Planes[1].AllocHeight = 1088u;
    Planes[1].SrcRight = 1920;
    Planes[1].SrcBottom = 1080;
    Planes[1].DstLeft = 0;
    Planes[1].DstRight = 1920;
    Planes[1].DstBottom = 1080;
    Chk = RkgDispCalcMpoCheck3(&In, &Out);
    RkgDispCalcMpoPlaneWinIn(&Planes[1], &Pool1.Overlay, 1920u, 1080u, 0xe0000000ull, 0u, 0u, &Wi);
    Tab = RkgDispCalcMpoWindowWrites(&Wi, &Plan);
    Check(Chk == RKG_DISP_MPO_CHK_OK && Tab == RKG_DISP_MPO_WIN_OK,
          "linear 1920x1088 allocation, source 1920x1080: check %u, table %u (both pass)", Chk, Tab);
    // 2. Cluster 叠加（CLUSTER3）目标左边为负：Cluster 写表不裁剪，拒；核对同样拒
    CheckBase(&In, Planes, &PoolBoth);
    Planes[1].Format = RKG_DISP_FMT_A8R8G8B8;
    Planes[1].DstLeft = -10;
    Planes[1].DstRight = 90;
    Planes[1].DstBottom = 100;
    Chk = RkgDispCalcMpoCheck3(&In, &Out);
    memset(&Fi, 0, sizeof(Fi));
    Fi.Port = RKG_DISP_PORT0;
    Fi.Planes = 2u;
    Fi.MaxPlanes = 3u;
    Fi.PoolPlanes = PoolBoth.Planes;
    Fi.Layer = 1u;
    Fi.DeskWin = PoolBoth.Desktop.Win;
    Fi.OverWin = PoolBoth.Overlay.Win;
    Fi.OverMixerOff = PoolBoth.Overlay.MixerOff;
    Fi.ScreenW = 1920u;
    Fi.ScreenH = 1080u;
    Fi.SysStatus0 = 0x00001002u;
    RkgDispCalcMpoPlaneWinIn(&Planes[1], &PoolBoth.Overlay, 1920u, 1080u, 0xe0000000ull, 0u, 0u, &Fi.Over);
    Tab = RkgDispCalcMpoFlipTable(&Fi, &Ft);
    Check(Chk == RKG_DISP_MPO_CHK_REJECT && Out.Field == RKG_DISP_MPO_F_DST_RIGHT && Tab == RKG_DISP_MPO_FL_WINPLAN,
          "cluster3 overlay with dst left -10: check rejects on %s, flip table %s",
          RkgDispCalcMpoFieldName(Out.Field), RkgDispCalcMpoFlipName(Tab));
    // 3. 线性 Cluster 源矩形从 (64, 32) 起、1:1：两者都放行
    Planes[1].SrcLeft = 64;
    Planes[1].SrcTop = 32;
    Planes[1].SrcRight = 704;
    Planes[1].SrcBottom = 512;
    Planes[1].DstLeft = 100;
    Planes[1].DstTop = 100;
    Planes[1].DstRight = 740;
    Planes[1].DstBottom = 580;
    Chk = RkgDispCalcMpoCheck3(&In, &Out);
    RkgDispCalcMpoPlaneWinIn(&Planes[1], &PoolBoth.Overlay, 1920u, 1080u, 0xe0000000ull, 0u, 0u, &Fi.Over);
    Tab = RkgDispCalcMpoFlipTable(&Fi, &Ft);
    Check(Chk == RKG_DISP_MPO_CHK_OK && Tab == RKG_DISP_MPO_FL_OK && Ft.OvMst[0] == 0xe0000000u + 32u * 7680u + 64u * 4u,
          "linear cluster3 source from (64, 32): check %u, table %u, mst 0x%08X", Chk, Tab, Ft.OvMst[0]);
    // 4. 裁剪后不足 4×4：Esmart 叠加目标 (1918, 0)～(2018, 100)，屏内只剩 2 列，两者都拒
    CheckBase(&In, Planes, &Pool1);
    Planes[1].DstLeft = 1918;
    Planes[1].DstRight = 2018;
    Planes[1].DstBottom = 100;
    Chk = RkgDispCalcMpoCheck3(&In, &Out);
    RkgDispCalcMpoPlaneWinIn(&Planes[1], &Pool1.Overlay, 1920u, 1080u, 0xe0000000ull, 0u, 0u, &Wi);
    Tab = RkgDispCalcMpoWindowWrites(&Wi, &Plan);
    Check(Chk == RKG_DISP_MPO_CHK_REJECT && Out.Field == RKG_DISP_MPO_F_DST_RIGHT && Tab == RKG_DISP_MPO_WIN_REJ_MIN,
          "esmart overlay clipped to 2 columns: check rejects on %s, table %s", RkgDispCalcMpoFieldName(Out.Field),
          RkgDispCalcMpoWinName(Tab));
    // 5. 层 0 带垂直翻转：翻页本体不翻转，拒
    CheckBase(&In, Planes, &Pool1);
    Planes[0].FlipFlags = RKG_DISP_MPO_FLIP_VERTICAL;
    RkgDispCalcMpoCheck3(&In, &Out);
    CheckReject(&Out, 0u, RKG_DISP_MPO_F_FLIP, RKG_DISP_MPO_FLIP_VERTICAL, "layer 0 with a vertical flip");
    // 6. 层 0 目标不铺满模式：目标矩形在本源模式之内即可，之外由端口背景色填（本口 DSP_BG 点亮时按线路编码
    // 写黑）。目标比源窄是缩小，照第 11 条拒（字段 scale factor (1/1000)，按复合后的矩形判）
    CheckBase(&In, Planes, &Pool1);
    Planes[0].DstLeft = 100;
    RkgDispCalcMpoCheck3(&In, &Out);
    CheckReject(&Out, 0u, RKG_DISP_MPO_F_SCALE, 947u,
                "layer 0 destination (100,0)-(1920,1080) is narrower than the source (a shrink)");
  }

  // ---- 核对按窗口类别给倍率上限（Cluster 4、Esmart 8），Cluster 平面不许翻转 ----
  // 两个都 Cluster 的池：层 1 的窗口是 CLUSTER3（Cluster）。源 100 放大到 401 宽是 4.01 倍：Cluster 平面拒。
  CheckBase(&In, Planes, &PoolBoth);
  Planes[1].DstRight = 1361;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 4010u, "a cluster plane stretched 4.01x");
  // 同样的请求落在 Esmart 叠加窗口（第二个口的 ESMART1）就放行：上限跟窗口类别走
  CheckBase(&In, Planes, &Pool1);
  Planes[1].DstRight = 1361;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "the same 4.01x on an esmart overlay: ok");
  // Cluster 平面整 4 倍（两个轴都在 4 倍内）：放行
  CheckBase(&In, Planes, &PoolBoth);
  Planes[1].DstRight = 1360;
  Planes[1].DstBottom = 400;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "a cluster plane stretched exactly 4x on both axes: ok");
  // Cluster 平面不许翻转：垂直的一位也拒（Esmart 只拒水平与保留位）；几何先收到 4 倍内，让翻转这一条先于倍率命中之外可见
  CheckBase(&In, Planes, &PoolBoth);
  Planes[1].DstRight = 1360;
  Planes[1].DstBottom = 400;
  Planes[1].FlipFlags = RKG_DISP_MPO_FLIP_VERTICAL;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_FLIP, RKG_DISP_MPO_FLIP_VERTICAL, "a vertical flip on a cluster plane");

  // ---- 两种 Cluster 桌面组合的三平面核对各一遍（都 Esmart 的组合就是上面各条两平面的用例） ----
  // 只第二个口 Cluster：桌面 CLUSTER1 加 ESMART0，两个平面放行；第三个平面越过本口放行的平面数，拒
  memset(&In, 0, sizeof(In));
  In.Source = 1u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 2u;
  In.Planes = Planes;
  In.Pool = &PoolP1Cl;
  PlaneDefault(&Planes[0], 0u, PoolP1Cl.Desktop.Win);
  PlaneDefault(&Planes[1], 1u, PoolP1Cl.Overlay.Win);
  Planes[0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
        "combo port1 cluster, two planes (cluster1 desktop + esmart0): ok, %u plane(s)", Out.Planes);
  // 两个都 Cluster：桌面 CLUSTER2 加 CLUSTER3、ESMART2，三平面整面请求放行（开发板原文的形状：层 0 Blend 1，叠加层 Blend 0）
  In.PlaneCount = 3u;
  In.Pool = &PoolBoth;
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  PlaneDefault(&Planes[1], 1u, PoolBoth.Overlay.Win);
  PlaneDefault(&Planes[2], 2u, PoolBoth.Overlay2.Win);
  Planes[0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 3u,
        "combo both cluster, three planes (cluster2 desktop + cluster3 + esmart2): ok, %u plane(s)", Out.Planes);
  // 层 2 拿了层 1 的窗口：拒（核对按层号对池的窗口）
  Planes[2].Window = PoolBoth.Overlay.Win;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 2u, RKG_DISP_MPO_F_WINDOW, RKG_DISP_WIN_CLUSTER3, "layer 2 asking for the layer 1 window");

  // ---- 旋转只许恒等 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].Rotation = 2u;   // D3DDDI_ROTATION_90
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_ROTATION, 2u, "rotation 90 degrees");

  // ---- 翻转只许垂直 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].FlipFlags = RKG_DISP_MPO_FLIP_VERTICAL;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "vertical flip alone: ok");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].FlipFlags = 0x2u;   // HorizontalFlip
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_FLIP, 0x2u, "horizontal flip");

  // ---- 颜色空间必须等于本源的输出色彩空间（输出 0 收 0、输出 12 收 12）----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].ColorSpace = 9u;   // D3DDDI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 9u, "ycbcr color space");
  // 输出 0：平面 12（RGB_FULL_G2084_NONE_P2020）拒，原因写"平面颜色空间必须等于输出色彩空间"
  CheckBase(&In, Planes, &Pool1);
  Planes[1].ColorSpace = 12u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 12u,
                 "the plane color space must equal the output color space", "output 0 with plane 12");
  // 输出 12：平面 12 放行（HDR10 桌面与叠加平面同用 G2084_P2020）
  CheckBase(&In, Planes, &Pool1);
  In.OutputColorSpace = 12u;
  Planes[0].ColorSpace = 12u;
  Planes[1].ColorSpace = 12u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
        "output 12 with both planes at color space 12: ok, %u plane(s)", Out.Planes);
  // 输出 12：平面 0 拒（不做 SDR 与 HDR 混用）
  CheckBase(&In, Planes, &Pool1);
  In.OutputColorSpace = 12u;
  Planes[0].ColorSpace = 12u;
  Planes[1].ColorSpace = 0u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0u,
                 "the plane color space must equal the output color space", "output 12 with plane 0");
  // 输出 12：平面 14（RGB_STUDIO_G2084_NONE_P2020）与 CUSTOM 都拒
  CheckBase(&In, Planes, &Pool1);
  In.OutputColorSpace = 12u;
  Planes[0].ColorSpace = 12u;
  Planes[1].ColorSpace = 14u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 14u, "output 12 with plane 14");
  CheckBase(&In, Planes, &Pool1);
  In.OutputColorSpace = 12u;
  Planes[0].ColorSpace = 12u;
  Planes[1].ColorSpace = 0xFFFFFFFFu;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0xFFFFFFFFu, "output 12 with plane custom");

  // ---- SDRWhiteLevel 只许缺省的两个取值 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].SdrWhiteLevel = 1001u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SDR_WHITE, 1001u, "SDR white level 1001");
  // 开发板实测：dwm 对普通 SDR 窗口的桌面平面给 0，文档写明 0 = 缺省 80 尼特，必须放行
  // [SDK: d3dkmddi.h DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.SDRWhiteLevel]
  CheckBase(&In, Planes, &Pool1);
  Planes[1].SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
        "SDR white level 0 (default 80 nits): ok, %u plane(s)", Out.Planes);
  // 板上那一行拒绝是平面 0（层 0，CLUSTER1 桌面）：同一份单平面请求的 SDR 白点取 0 时放行
  // [板上: 核对拒绝行，字段 SDRWhiteLevel 取值 0]
  memset(&In, 0, sizeof(In));
  In.Source = 0u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  In.Pool = &PoolP1Cl;
  PlaneDefault(&Planes[0], 0u, PoolP1Cl.Desktop.Win);
  Planes[0].SdrWhiteLevel = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "board input with SDR white level 0 (cluster1 desktop, one plane): ok, %u plane(s)", Out.Planes);
  Planes[0].SdrWhiteLevel = 200u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_SDR_WHITE, 200u, "SDR white level 200 (a brightness boost)");

  // 开发板实测的两组原值：拒绝行只写窗口与字段，其余字段取同一台机器的核对放行行
  // （1920×1080、格式 21、旋转 1、拉伸质量 2、颜色空间 0、混合 0x1、翻转 0x0）。单屏是第一个口的
  // CLUSTER2 桌面，两屏扩展是第二个口的 CLUSTER1 桌面，两组都必须放行。
  memset(&In, 0, sizeof(In));
  In.Source = 0u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  In.Pool = &PoolBoth;
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Planes[0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
  Planes[0].SdrWhiteLevel = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(PoolBoth.Desktop.Win == RKG_DISP_WIN_CLUSTER2 && R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "board input, single screen: cluster2 desktop with SDR white level 0 -> ok, %u plane(s)", Out.Planes);
  Planes[0].SdrWhiteLevel = 1001u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_SDR_WHITE, 1001u,
              "the same cluster2 request with SDR white level 1001");
  // 两屏扩展：第二个口的 CLUSTER1 桌面，同一组取值
  In.Pool = &PoolP1Cl;
  PlaneDefault(&Planes[0], 0u, PoolP1Cl.Desktop.Win);
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Planes[0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
  Planes[0].SdrWhiteLevel = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(PoolP1Cl.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "board input, two screens: cluster1 desktop with SDR white level 0 -> ok, %u plane(s)", Out.Planes);
  Planes[0].SdrWhiteLevel = 200u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_SDR_WHITE, 200u,
              "the same cluster1 request with SDR white level 200");

  // ---- 合成后参数带垂直翻转：不能折算，整次拒绝（折算的其余用例在 M27） ----
  {
    RKG_DISP_MPO_POSTCOMP_IN PcFlip;

    memset(&PcFlip, 0, sizeof(PcFlip));
    PcFlip.Flags = 1u;
    PcFlip.SrcRight = 1920;
    PcFlip.SrcBottom = 1080;
    PcFlip.DstRight = 1920;
    PcFlip.DstBottom = 1080;
    PcFlip.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
    PcFlip.ModeWidth = 1920u;
    PcFlip.ModeHeight = 1080u;
    CheckBase(&In, Planes, &Pool1);
    In.Post = &PcFlip;
    RkgDispCalcMpoCheck3(&In, &Out);
    CheckReject(&Out, 0u, RKG_DISP_MPO_F_POST_COMP, 1u, "post composition with a vertical flip");
  }

  // ---- 每个枚举的"未定""未指定"取值各一遍 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].Rotation = 0u;   // 旋转的未定值
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_ROTATION, 0u, "rotation unspecified (0)");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].Blend = 2u;      // 混合只有 0（不透明）与 1（预乘 Alpha），2 是未定义
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_BLEND, 2u, "blend undefined value 2");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].StretchQuality = 0u;   // 拉伸质量的未定值
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_STRETCH, 0u, "stretch quality unspecified (0)");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].ColorSpace = 4u;       // D3DDDI_COLOR_SPACE_RESERVED
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 4u, "color space reserved (4)");
  // HDR 打开后系统可能送的两种 HDR 颜色空间（12 = RGB_FULL_G2084_NONE_P2020、
  // 14 = RGB_STUDIO_G2084_NONE_P2020）。输出色彩空间是 0 时两种都拒；输出 12 时只收 12（见上面的用例）。
  CheckBase(&In, Planes, &Pool1);
  Planes[1].ColorSpace = 12u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 12u, "color space RGB full G2084 P2020 (12)");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].ColorSpace = 14u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 14u, "color space RGB studio G2084 P2020 (14)");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].ColorSpace = 0xFFFFFFFFu;   // D3DDDI_COLOR_SPACE_CUSTOM
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0xFFFFFFFFu, "color space custom (0xFFFFFFFF)");
  // 拉伸质量的另一档（2 = HIGH）在缩放的叠加层上放行：DDI 原文里 HIGH 是"硬件支持的最高档滤波"，
  // 本驱动按拉伸质量选滤波：2 在 Esmart 窗口的横向放大上写双三次，竖向与缩小仍是双线性；能力位连着双线性一起报
  CheckBase(&In, Planes, &Pool1);
  Planes[1].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
        "stretch quality high (2) on a scaled overlay: ok (higher filter writes), %u plane(s)", Out.Planes);

  // ---- 拉伸质量按是否缩放判 ----
  // 开发板这次的输入：平面 0 源 0、CLUSTER1 桌面，源与目标都是 1920x1080、不缩放，StretchQuality 2 放行。
  memset(&In, 0, sizeof(In));
  In.Source = 0u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  In.Pool = &PoolP1Cl;
  PlaneDefault(&Planes[0], 0u, PoolP1Cl.Desktop.Win);
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "no scaling, stretch quality high (2) on the cluster1 desktop: ok, %u plane(s)", Out.Planes);
  // 同样不缩放，取值 0（未定）：放行
  Planes[0].StretchQuality = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "no scaling, stretch quality unspecified (0): ok, %u plane(s)", Out.Planes);
  // 层 0 缩放（分配 960x540 整幅扫到 1920x1080）：层 0 可以只扫分配中的一块并放大，这里核对按拉伸质量拒
  //（平面带的取值还是上面的 0，缩放时 0 仍拒；放大 2 倍在桌面窗口的上限之内）
  Planes[0].SrcRight = 960;
  Planes[0].SrcBottom = 540;
  Planes[0].AllocWidth = 960u;
  Planes[0].AllocHeight = 540u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_STRETCH, 0u, "layer 0 scaled 960x540 to 1920x1080 with stretch quality 0");
  // 同样的缩放，质量 2：放行（层 0 的横向放大按它写双三次）
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "layer 0 scaled 960x540 to 1920x1080 with stretch quality 2: ok (bicubic horizontal up), %u plane(s)", Out.Planes);
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "layer 0 scaled 960x540 to 1920x1080 with stretch quality 1: ok, %u plane(s)", Out.Planes);
  // 叠加层（ESMART0）源 960x540 放大到 1920x1080，取值 2：放行（横向放大按它写双三次）
  PlaneDefault(&Planes[0], 1u, PoolP1Cl.Overlay.Win);
  Planes[0].SrcRight = 960;
  Planes[0].SrcBottom = 540;
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "scaled 960x540 to 1920x1080, stretch quality high (2): ok (bicubic horizontal up), %u plane(s)", Out.Planes);
  // 任务单的形状：Esmart 叠加层源 640x360、目标 1280x720（2 倍），取值 2 放行、取值 0 拒
  Planes[0].SrcRight = 640;
  Planes[0].SrcBottom = 360;
  Planes[0].DstRight = 1280;
  Planes[0].DstBottom = 720;
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "scaled 640x360 to 1280x720, stretch quality high (2): ok, %u plane(s)", Out.Planes);
  Planes[0].StretchQuality = 0u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_STRETCH, 0u, "scaled 640x360 to 1280x720, stretch quality 0 (not in the enum)");
  Check(Out.SrcW == 640u && Out.SrcH == 360u && Out.DstW == 1280u && Out.DstH == 720u,
        "scaled stretch rejection carries src %ux%u dst %ux%u (want 640x360 -> 1280x720)", Out.SrcW, Out.SrcH,
        Out.DstW, Out.DstH);
  // 叠加层 1:1，取值 2：放行（与现行相同，1:1 下滤波档位不影响像素）
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 720;
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "no scaling (1:1), stretch quality high (2) on the overlay: ok, %u plane(s)", Out.Planes);
  // 同样缩放，取值 1（双线性）：放行
  Planes[0].SrcRight = 640;
  Planes[0].SrcBottom = 360;
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "scaled 640x360 to 1280x720, stretch quality bilinear (1): ok, %u plane(s)", Out.Planes);

  // ---- 格式：X8R8G8B8 放行，别的拒 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].Format = RKG_DISP_FMT_X8R8G8B8;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "format X8R8G8B8: ok");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].Format = 23u;   // D3DDDIFMT_R5G6B5
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_FORMAT, 23u, "format R5G6B5");

  // ---- 10 位主表面（格式 31）只在 Cluster 窗口且 AFBC 时放行 ----
  // 单平面、层 0、CLUSTER2 桌面：1920×1080、格式 31、AFBC、源矩形整幅 → 放行
  memset(&In, 0, sizeof(In));
  In.Source = 0u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  In.Pool = &PoolBoth;
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].Format = RKG_DISP_MPO_FMT_A2B10G10R10;
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "10-bit AFBC on the cluster2 desktop: ok, %u plane(s)", Out.Planes);
  // 同一个平面换成线性布局：拒，原因写 10-bit linear cannot be scanned
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_A2B10G10R10,
                 "10-bit linear cannot be scanned", "10-bit linear on the cluster2 desktop");
  // 格式 35（内核自建的线性标准分配）：拒，同一个原因
  Planes[0].Format = RKG_DISP_MPO_FMT_A2R10G10B10;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_A2R10G10B10,
                 "10-bit linear cannot be scanned", "format 35 on the cluster2 desktop");
  // 31 加 AFBC 但桌面是 ESMART2：拒，原因写 10-bit afbc needs a cluster window
  In.Pool = &Pool0;
  PlaneDefault(&Planes[0], 0u, Pool0.Desktop.Win);
  Planes[0].Format = RKG_DISP_MPO_FMT_A2B10G10R10;
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_A2B10G10R10,
                 "10-bit afbc needs a cluster window", "10-bit AFBC on the esmart2 desktop");
  // 8 位 AFBC 平面遇到 Esmart 桌面：同样拒（AFBC 只许 Cluster 窗口）
  In.Pool = &Pool0;
  PlaneDefault(&Planes[0], 0u, Pool0.Desktop.Win);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_WINDOW, RKG_DISP_WIN_ESMART2,
                 "an afbc plane needs a cluster window", "8-bit AFBC on the esmart2 desktop");
  // Cluster 桌面上的 AFBC 平面可以裁源矩形。开发板实测分配为 1920×1080，源矩形没有写出；
  // 下面第一组源与目标矩形按虚拟模式的桌面 1280×720、源模式 1920×1080 推断。
  // 层 0（桌面窗口）可以只扫分配中的一块并放大：AFBC 裁剪在超块网格上、目标铺满模式，核对放行
  //（翻页按复合几何写桌面窗口）。同一个裁剪放在叠加层 CLUSTER3 上放行。
  In.Pool = &PoolBoth;
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 720;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "inferred virtual-mode AFBC crop 1280x720 to 1920x1080 on layer 0: ok, %u plane(s)", Out.Planes);
  PlaneDefault(&Planes[0], 1u, PoolBoth.Overlay.Win);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 720;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "the same AFBC crop 1280x720 to 1920x1080 on the cluster3 overlay: ok, %u plane(s)", Out.Planes);
  // 非零起点同样放行：64、32 与右下边界都落在 16 像素超块边界上，源到目标不缩放。
  Planes[0].SrcLeft = 64;
  Planes[0].SrcTop = 32;
  Planes[0].SrcRight = 1344;
  Planes[0].SrcBottom = 752;
  Planes[0].DstRight = 1280;
  Planes[0].DstBottom = 720;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "AFBC source (64,32)-(1344,752) at 1:1: ok, %u plane(s)", Out.Planes);
  // 左上角不在超块边界：放行，块内偏移由 TRANSFORM_OFFSET 表达（M22 逐笔核对取值）。
  Planes[0].SrcLeft = 60;
  Planes[0].SrcRight = 1340;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "AFBC source left 60 (off the 16-pixel grid): ok, %u plane(s)", Out.Planes);
  Planes[0].SrcLeft = 64;
  Planes[0].SrcTop = 30;
  Planes[0].SrcBottom = 750;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "AFBC source top 30 (off the 16-pixel grid): ok, %u plane(s)", Out.Planes);
  // ---- 层 0 的几何：放大越界、缩小、AFBC 对齐、目标不铺满，与虚拟模式的两组写表因子 ----
  // 层 0 放大越界：Cluster 桌面窗口，源 (0,0)-(800,450)、目标 (0,0)-(3840,2160)（4.8 倍）：写表拒，
  // 字段码取倍率、原因串取写表的倍率字段
  memset(&In, 0, sizeof(In));
  In.Source = 0u;
  In.ModeWidth = 3840u;
  In.ModeHeight = 2160u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  In.Pool = &PoolBoth;
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].AllocWidth = 3840u;
  Planes[0].AllocHeight = 2160u;
  Planes[0].Pitch = 15360u;
  Planes[0].SrcRight = 800;
  Planes[0].SrcBottom = 450;
  Planes[0].DstRight = 3840;
  Planes[0].DstBottom = 2160;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_SCALE, 4800u,
              "layer 0 stretched 4.8x on a cluster desktop (800x450 to 3840x2160)");
  Check(Out.Why != NULL && strcmp(Out.Why, RkgDispCalcMpoWinFieldName(RKG_DISP_MPO_WF_SCALE)) == 0,
        "the over-limit layer 0 carries the write table's scale field name (\"%s\")",
        (Out.Why != NULL) ? Out.Why : "(null)");
  // 层 0 缩小：源 (0,0)-(1920,1080)、目标 (0,0)-(1280,720)，字段 scale factor (1/1000)
  Planes[0].AllocWidth = 1920u;
  Planes[0].AllocHeight = 1080u;
  Planes[0].Pitch = 7680u;
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Planes[0].SrcLeft = 0;
  Planes[0].SrcTop = 0;
  Planes[0].SrcRight = 1920;
  Planes[0].SrcBottom = 1080;
  Planes[0].DstLeft = 0;
  Planes[0].DstTop = 0;
  Planes[0].DstRight = 1280;
  Planes[0].DstBottom = 720;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_SCALE, 666u, "layer 0 shrunk (1920x1080 to 1280x720)");
  Check(Out.Field == RKG_DISP_MPO_F_SCALE && strcmp(RkgDispCalcMpoFieldName(Out.Field),
                                                    "scale factor (1/1000)") == 0,
        "the shrink rejection's field is %s (want scale factor (1/1000))", RkgDispCalcMpoFieldName(Out.Field));
  // 层 0 AFBC 源左边为 8（不在超块边界）：放行，块内偏移由 TRANSFORM_OFFSET 表达（M22 逐笔核对取值）
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].SrcLeft = 8;
  Planes[0].SrcRight = 1288;
  Planes[0].SrcTop = 0;
  Planes[0].SrcBottom = 720;
  Planes[0].DstLeft = 0;
  Planes[0].DstRight = 1280;
  Planes[0].DstBottom = 720;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "layer 0 AFBC source left 8 (off the 16-pixel grid): ok, %u plane(s)", Out.Planes);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Planes[0].SrcLeft = 0;
  // 层 0 目标不铺满：分配 1280×720 整幅 1:1 到 (100,0)-(1380,720)（不铺满也不缩小）：放行
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Planes[0].AllocWidth = 1280u;
  Planes[0].AllocHeight = 720u;
  Planes[0].Pitch = 5120u;
  Planes[0].SrcLeft = 0;
  Planes[0].SrcTop = 0;
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 720;
  Planes[0].DstLeft = 100;
  Planes[0].DstTop = 0;
  Planes[0].DstRight = 1380;
  Planes[0].DstBottom = 720;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "layer 0 destination (320,180)-(1600,900) not covering the mode: ok, %u plane(s)", Out.Planes);
  // 层 0 目标不铺满（第二种）：分配 1280×720 的 1:1 放到 (320,180)-(1600,900)：放行
  Planes[0].DstLeft = 320;
  Planes[0].DstTop = 180;
  Planes[0].DstRight = 1600;
  Planes[0].DstBottom = 900;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "layer 0 destination (320,180)-(1600,900) not covering the mode: ok, %u plane(s)", Out.Planes);
  // 虚拟模式开发板请求（第二个口 4K）：层 0、AFBC 分配 3840×2160、源 (0,0)-(1280,720)、目标 (0,0)-(3840,2160)，
  // Cluster 桌面窗口、拉伸质量 2：放行；写表水平 0x5549、竖直 0x5541（期望值由任务单的脚本算出：主线
  // vop2_scale_factor 的算式，python -I 输出 0xaa9f 0xaa96 0x5549 0x5541）
  Planes[0].AllocWidth = 3840u;
  Planes[0].AllocHeight = 2160u;
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].Pitch = 0u;
  Planes[0].SrcLeft = 0;
  Planes[0].SrcTop = 0;
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 720;
  Planes[0].DstLeft = 0;
  Planes[0].DstTop = 0;
  Planes[0].DstRight = 3840;
  Planes[0].DstBottom = 2160;
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "the 4K virtual-mode request (layer 0, afbc 3840x2160, 1280x720 -> 3840x2160, quality 2): ok, %u plane(s)",
        Out.Planes);
  {
    RKG_DISP_MPO_LAYER0_GEOM     L0;
    RKG_DISP_MPO_LAYER0_TABLE_IN Tin;
    RKG_DISP_MPO_OV_PLAN         LPlan;
    uint32_t                     LKind;
    uint32_t                     LField;
    int32_t                      LValue;

    RkgDispCalcMpoLayer0Geom(&Planes[0], NULL, 3840u, 2160u, &L0);
    Check(L0.Whole == 0u && L0.SrcW == 1280u && L0.SrcH == 720u && L0.DstLeft == 0 && L0.DstTop == 0 &&
              L0.DstRight == 3840 && L0.DstBottom == 2160 && L0.FactorX == 0x5549u && L0.FactorY == 0x5541u &&
              L0.ModeX == RKG_DISP_SCALE_MODE_UP && L0.ModeY == RKG_DISP_SCALE_MODE_UP,
          "the 4K composition: src %ux%u -> (%d,%d)-(%d,%d), factors 0x%04X/0x%04X (want 0x5549/0x5541)",
          L0.SrcW, L0.SrcH, L0.DstLeft, L0.DstTop, L0.DstRight, L0.DstBottom, L0.FactorX, L0.FactorY);
    memset(&Tin, 0, sizeof(Tin));
    Tin.Window = PoolBoth.Desktop.Win;
    Tin.Format = Planes[0].Format;
    Tin.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
    Tin.BufW = 3840u;
    Tin.BufH = 2160u;
    Tin.Pitch = 0u;
    Tin.Pa = RKG_DISP_MPO_CHECK_PA;
    Tin.SysStatus0 = 0u;
    Tin.L0 = &L0;
    R = RkgDispMpoLayer0Table(&Tin, &LPlan, &LKind, &LField, &LValue);
    Check(R == RKG_DISP_MPO_FL_OK && LKind == RKG_DISP_MPO_KIND_AFBC &&
              LPlan.A.Writes == RKG_DISP_MPO_CL_AFBC_WRITES && LPlan.A.SclFactor == 0x55415549u,
          "the 4K layer 0 afbc table: %u writes, kind %u, scl_factor 0x%08X (want 0x55415549)", LPlan.A.Writes,
          LKind, LPlan.A.SclFactor);
    // 虚拟模式开发板请求（1080p）：AFBC 分配 1920×1080、源 (0,0)-(1280,720)、目标整幅：0xAA9F/0xAA96
    Planes[0].AllocWidth = 1920u;
    Planes[0].AllocHeight = 1080u;
    Planes[0].DstRight = 1920;
    Planes[0].DstBottom = 1080;
    R = RkgDispCalcMpoCheck3(&In, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
          "the 1080p virtual-mode request (layer 0, afbc 1920x1080, 1280x720 -> 1920x1080): ok, %u plane(s)",
          Out.Planes);
    RkgDispCalcMpoLayer0Geom(&Planes[0], NULL, 1920u, 1080u, &L0);
    Check(L0.FactorX == 0xAA9Fu && L0.FactorY == 0xAA96u,
          "the 1080p composition factors 0x%04X/0x%04X (want 0xAA9F/0xAA96)", L0.FactorX, L0.FactorY);
    Tin.BufW = 1920u;
    Tin.BufH = 1080u;
    Tin.L0 = &L0;
    R = RkgDispMpoLayer0Table(&Tin, &LPlan, &LKind, &LField, &LValue);
    Check(R == RKG_DISP_MPO_FL_OK && LPlan.A.SclFactor == 0xAA96AA9Fu,
          "the 1080p layer 0 afbc table: scl_factor 0x%08X (want 0xAA96AA9F)", LPlan.A.SclFactor);

    // 窗口几何记录带缩放时的复合：记录是源模式 1280×1024 保持宽高比到 1920×1080（缩放计划的矩形 (285,0) 起、
    // 1350×1080，与 cluster-afbc/design.md 的现行例子相同）。层 0 整幅 1:1：屏上目标就是计划的矩形
    // （(285,0)-(1635,1080)），Whole = 1，翻页照现行按窗口几何记录写
    {
      RKG_DISP_WIN_GEOM Rec;

      Check(RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_ARCENTEREDMAX, 1280u, 1024u, 5120u,
                                 1920u, 1080u, &Rec) == 1u &&
                Rec.Plan.DstX == 285u && Rec.Plan.DstW == 1350u && Rec.Plan.FactorX == 0xF2B7u,
            "the window geometry record for 1280x1024 keeping the aspect on 1080p: dst (%u,%u) %ux%u, factor 0x%04X",
            Rec.Plan.DstX, Rec.Plan.DstY, Rec.Plan.DstW, Rec.Plan.DstH, Rec.Plan.FactorX);
      PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
      Planes[0].AllocWidth = 1280u;
      Planes[0].AllocHeight = 1024u;
      Planes[0].Pitch = 5120u;
      Planes[0].SrcRight = 1280;
      Planes[0].SrcBottom = 1024;
      Planes[0].DstRight = 1280;
      Planes[0].DstBottom = 1024;
      RkgDispCalcMpoLayer0Geom(&Planes[0], &Rec, 1280u, 1024u, &L0);
      Check(L0.Whole == 1u && L0.DstLeft == 285 && L0.DstTop == 0 && L0.DstRight == 1635 && L0.DstBottom == 1080 &&
                L0.FactorX == 0xF2B7u && L0.FactorY == 0xF2B6u,
            "the whole 1:1 layer 0 composed through the record: screen dst (%d,%d)-(%d,%d), factors 0x%04X/0x%04X",
            L0.DstLeft, L0.DstTop, L0.DstRight, L0.DstBottom, L0.FactorX, L0.FactorY);
      // 记录带缩放时复合也按映射缩放平面矩形：平面的左上四分之一（1:1）映射到计划矩形的左上四分之一
      Planes[0].SrcRight = 640;
      Planes[0].SrcBottom = 512;
      Planes[0].DstRight = 640;
      Planes[0].DstBottom = 512;
      RkgDispCalcMpoLayer0Geom(&Planes[0], &Rec, 1280u, 1024u, &L0);
      Check(L0.Whole == 0u && L0.DstLeft == 285 && L0.DstTop == 0 && L0.DstRight == 285 + 675 &&
                L0.DstBottom == 540,
            "the top-left quarter of the mode through the record: screen dst (%d,%d)-(%d,%d) "
            "(want (285,0)-(960,540))", L0.DstLeft, L0.DstTop, L0.DstRight, L0.DstBottom);

      // 翻页状态：同一口依次整幅 1:1 → 放大 → 放大（同几何）→ 整幅 1:1，写法依次为按窗口几何记录的整张表、
      // 只换地址、按复合几何的整张表、只换地址、按窗口几何记录的整张表（判定核心 RkgDispCalcMpoLayer0How）
      {
        RKG_DISP_MPO_L0_REC  LRec;
        RKG_DISP_MPO_PLANE_IN LP;

        memset(&LRec, 0, sizeof(LRec));
        memset(&LP, 0, sizeof(LP));
        LP.AllocWidth = 1280u;
        LP.AllocHeight = 1024u;
        LP.Pitch = 5120u;
        LP.SrcRight = 1280;
        LP.SrcBottom = 1024;
        LP.DstRight = 1280;
        LP.DstBottom = 1024;
        Check(RkgDispCalcMpoLayer0How(&LRec, 1u, 7, RKG_DISP_LAYOUT_AFBC, 21u, 5120u, 1u, &LP) ==
                  RKG_DISP_MPO_L0_RECORD,
              "flip 1 (whole 1:1, no record): the whole table per the window geometry record");
        // 记下整幅（翻页写点做的事），第二次整幅 1:1：只换地址
        LRec.WantSeq = 7;
        LRec.Valid = 1u;
        LRec.Whole = 1u;
        LRec.Layout = RKG_DISP_LAYOUT_AFBC;
        LRec.Format = 21u;
        LRec.Pitch = 5120u;
        Check(RkgDispCalcMpoLayer0How(&LRec, 1u, 7, RKG_DISP_LAYOUT_AFBC, 21u, 5120u, 1u, &LP) ==
                  RKG_DISP_MPO_L0_ADDR,
              "flip 2 (whole 1:1 again): only the scan address");
        // 放大（源与目标都是左上 640x512）：按复合几何写整张表
        LP.SrcRight = 640;
        LP.SrcBottom = 512;
        LP.DstRight = 640;
        LP.DstBottom = 512;
        Check(RkgDispCalcMpoLayer0How(&LRec, 1u, 7, RKG_DISP_LAYOUT_AFBC, 21u, 5120u, 0u, &LP) ==
                  RKG_DISP_MPO_L0_SCALE,
              "flip 3 (scaled): the whole table per the composed geometry");
        // 记下带缩放的几何，再放大（同几何）：只换地址
        LRec.Whole = 0u;
        LRec.SrcW = 640u;
        LRec.SrcH = 512u;
        LRec.DstW = 640u;
        LRec.DstH = 512u;
        Check(RkgDispCalcMpoLayer0How(&LRec, 1u, 7, RKG_DISP_LAYOUT_AFBC, 21u, 5120u, 0u, &LP) ==
                  RKG_DISP_MPO_L0_ADDR,
              "flip 4 (scaled again, same geometry): only the scan address");
        // 回到整幅 1:1：按窗口几何记录的整张表
        LP.SrcRight = 1280;
        LP.SrcBottom = 1024;
        LP.DstRight = 1280;
        LP.DstBottom = 1024;
        Check(RkgDispCalcMpoLayer0How(&LRec, 1u, 7, RKG_DISP_LAYOUT_AFBC, 21u, 5120u, 1u, &LP) ==
                  RKG_DISP_MPO_L0_RECORD,
              "flip 5 (back to whole 1:1): the whole table per the window geometry record");
        // 换过描述（提交号换了）之后的第一次翻页照现行写整张表
        Check(RkgDispCalcMpoLayer0How(&LRec, 1u, 8, RKG_DISP_LAYOUT_AFBC, 21u, 5120u, 1u, &LP) ==
                  RKG_DISP_MPO_L0_RECORD,
              "flip 6 (a new window description): the whole table as before");
        // 布局换成线性：同一张表按新布局重写
        Check(RkgDispCalcMpoLayer0How(&LRec, 1u, 8, RKG_DISP_LAYOUT_LINEAR, 21u, 5120u, 1u, &LP) ==
                  RKG_DISP_MPO_L0_RECORD,
              "flip 7 (linear buffer now): the whole table per the record again");
      }
    }
  }

  // ---- 验收小修：Cluster 线性 + 层 0 源左上非零——翻页排表的源矩形与核对的复合结论一致（宽高含偏移） ----
  // 源 (8,16) 起的 640×360 放大 2 倍到本口 1280×720：核对放行；翻页按 dispout_vop2.c 的 L0 参数同一装配
  // （复合几何经 RkgDispCalcDeskLinearGeom 之后源矩形整块照抄）排 13 笔。写表按 右下 − 左上 取宽高，
  // 左上非零时只抄左上会把宽高写少（632×344），右下必须 = 左上 + 复合几何的源宽高（与核对的
  // RkgDispCalcMpoLayer0WinIn 的 Cl 支同一填法）。
  {
    RKG_DISP_MPO_LAYER0_GEOM     L0F;
    RKG_DISP_MPO_LAYER0_TABLE_IN TF;
    RKG_DISP_MPO_CHECK3_IN       Lin;
    RKG_DISP_MPO_OV_PLAN         PF;
    RKG_DISP_WIN_GEOM            GF;
    RKG_DISP_MPO_CL_IN           Flip;
    RKG_DISP_MPO_CL_PLAN         FlipPlan;
    uint32_t                     KindF;
    uint32_t                     FField;
    int32_t                      FValue;

    memset(&Lin, 0, sizeof(Lin));
    Lin.Source = 0u;
    Lin.ModeWidth = 1280u;
    Lin.ModeHeight = 720u;
    Lin.PlaneCount = 1u;
    Lin.Planes = Planes;
    Lin.Pool = &PoolBoth;
    PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
    Planes[0].AllocWidth = 1280u;
    Planes[0].AllocHeight = 720u;
    Planes[0].Pitch = 5120u;
    Planes[0].SrcLeft = 8;
    Planes[0].SrcTop = 16;
    Planes[0].SrcRight = 8 + 640;
    Planes[0].SrcBottom = 16 + 360;
    Planes[0].DstRight = 1280;
    Planes[0].DstBottom = 720;
    R = RkgDispCalcMpoCheck3(&Lin, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
          "cluster linear layer 0 source (8,16) 640x360 -> 1280x720: ok, %u plane(s)", Out.Planes);
    RkgDispCalcMpoLayer0Geom(&Planes[0], NULL, 1280u, 720u, &L0F);
    Check(L0F.SrcW == 640u && L0F.SrcH == 360u && L0F.DstLeft == 0 && L0F.DstTop == 0 &&
              L0F.DstRight == 1280 && L0F.DstBottom == 720,
          "the composition: src %ux%u -> (%d,%d)-(%d,%d) (want 640x360 -> (0,0)-(1280,720))",
          L0F.SrcW, L0F.SrcH, L0F.DstLeft, L0F.DstTop, L0F.DstRight, L0F.DstBottom);
    memset(&TF, 0, sizeof(TF));
    TF.Window = PoolBoth.Desktop.Win;
    TF.Format = Planes[0].Format;
    TF.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
    TF.BufW = Planes[0].AllocWidth;
    TF.BufH = Planes[0].AllocHeight;
    TF.Pitch = Planes[0].Pitch;
    TF.Pa = RKG_DISP_MPO_CHECK_PA;
    TF.SysStatus0 = 0u;
    TF.L0 = &L0F;
    R = RkgDispMpoLayer0Table(&TF, &PF, &KindF, &FField, &FValue);
    Check(R == RKG_DISP_MPO_FL_OK && KindF == RKG_DISP_MPO_KIND_CL && PF.C.SrcW == 640u && PF.C.SrcH == 360u &&
              PF.C.Mst == (uint32_t)(RKG_DISP_MPO_CHECK_PA + 16u * 5120u + 8u * 4u),
          "the check trial: %u writes, src %ux%u, mst 0x%08X (want 640x360 at pa + 16*pitch + 8*4)",
          PF.C.Writes, PF.C.SrcW, PF.C.SrcH, PF.C.Mst);
    // 翻页一侧的装配（dispout_vop2.c 的 RkgDispVop2WinTable，L0 非 NULL 的线性支）：源矩形整块照抄
    RkgDispCalcMpoLayer0WinIn(&L0F, TF.Format, TF.Pitch, &GF, NULL, NULL);
    memset(&Flip, 0, sizeof(Flip));
    Flip.Window = TF.Window;
    Flip.Format = TF.Format;
    Flip.YrgbId = 2u;                             // CLUSTER2 的读通道号（RkgDispCalcMpoWinIds）
    Flip.UvId = 3u;
    (void)RkgDispCalcDeskLinearGeom(&GF, &Flip);
    Flip.SrcLeft = L0F.SrcLeft;
    Flip.SrcTop = L0F.SrcTop;
    Flip.SrcRight = L0F.SrcLeft + (int32_t)L0F.SrcW;
    Flip.SrcBottom = L0F.SrcTop + (int32_t)L0F.SrcH;
    Flip.BufW = TF.BufW;
    Flip.BufH = TF.BufH;
    Flip.Pa = TF.Pa;
    Flip.SysStatus0 = TF.SysStatus0;
    R = RkgDispCalcMpoClusterOpenWrites(&Flip, &FlipPlan);
    Check(R == RKG_DISP_MPO_CL_OK && FlipPlan.Writes == 13u && FlipPlan.SrcW == 640u && FlipPlan.SrcH == 360u &&
              FlipPlan.Mst == PF.C.Mst && FlipPlan.ActInfo == PF.C.ActInfo && FlipPlan.DspInfo == PF.C.DspInfo &&
              FlipPlan.DspSt == PF.C.DspSt && FlipPlan.SclFactor == PF.C.SclFactor,
          "the flip table: %u writes, src %ux%u (offset included), every pen as the check trial (mst 0x%08X)",
          FlipPlan.Writes, FlipPlan.SrcW, FlipPlan.SrcH, FlipPlan.Mst);
  }

  // AFBC 的源矩形只要求在分配之内：右下不落在超块边界也放行，分配尾块可以不足 16 像素。
  PlaneDefault(&Planes[0], 1u, PoolBoth.Overlay.Win);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].SrcRight = 1272;
  Planes[0].SrcBottom = 720;
  Planes[0].DstRight = 1272;
  Planes[0].DstBottom = 720;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "AFBC source 1272x720 of a 1920x1080 allocation (no superblock edge): ok, %u plane(s)", Out.Planes);
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 716;
  Planes[0].DstRight = 1280;
  Planes[0].DstBottom = 716;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "AFBC source 1280x716 of a 1920x1080 allocation: ok, %u plane(s)", Out.Planes);
  // 越过分配右、下边界各拒一次，取值是越界的源坐标，原因串与对象随拒绝写出
  PlaneDefault(&Planes[0], 1u, PoolBoth.Overlay.Win);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].SrcRight = 1936;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_SRC_RIGHT, 1936u,
                 "the afbc source rectangle exceeds the allocation", "AFBC source right beyond allocation 1920");
  Check(Out.HasAttr == 1u && Out.Attr.SrcRight == 1936 && Out.Attr.SrcBottom == 1080 &&
            Out.Attr.AllocWidth == 1920u && Out.Attr.AllocHeight == 1080u &&
            Out.Attr.Layout == RKG_DISP_MPO_LAYOUT_AFBC,
        "the AFBC rejection carries the plane rectangles, allocation 1920x1080 and layout 1");
  Planes[0].SrcRight = 1920;
  Planes[0].AllocHeight = 1088u;                  // 分配高按超块 16 对齐（1920×1088），源下 1090 越出两行
  Planes[0].SrcBottom = 1090;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_SRC_BOTTOM, 1090u,
                 "the afbc source rectangle exceeds the allocation", "AFBC source bottom beyond allocation 1088");
  Planes[0].AllocHeight = 1080u;
  Planes[0].SrcBottom = 1096;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_SRC_BOTTOM, 1096u,
                 "the afbc source rectangle exceeds the allocation", "AFBC source bottom beyond allocation 1080");
  // 布局值不是线性或 AFBC：拒
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].Layout = 2u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_LAYOUT, 2u,
                 "the allocation layout is not linear or afbc", "allocation layout 2");
  // 叠加平面（层 1，CLUSTER3）上的 10 位 AFBC：整幅 1920×1080 → 放行
  PlaneDefault(&Planes[0], 1u, PoolBoth.Overlay.Win);
  Planes[0].Format = RKG_DISP_MPO_FMT_A2B10G10R10;
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "10-bit AFBC overlay on cluster3, whole 1920x1080: ok, %u plane(s)", Out.Planes);
  // 同一个叠加平面取分配里的 128×128：两个边界都在超块网格上，1:1 放行。
  Planes[0].SrcRight = 128;
  Planes[0].SrcBottom = 128;
  Planes[0].DstRight = 128;
  Planes[0].DstBottom = 128;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "10-bit AFBC overlay taking an aligned 128x128 part: ok, %u plane(s)", Out.Planes);

  // ---- 平面数与层号 ----
  CheckBase(&In, Planes, &Pool1);
  In.PlaneCount = 3u;   // 池只有两个平面
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_POOL, 2u, "three planes on a two plane pool");
  In.PlaneCount = 4u;   // 超过每口上限（3）
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_COUNT, 4u, "four planes on a three plane port");
  CheckBase(&In, Planes, &Pool1);
  Planes[1].LayerIndex = 2u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_LAYER, 2u, "layer index 2 on a two plane pool");

  // ---- 层号与池的窗口对得上：层 1 写成桌面的窗口就拒 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].Window = Pool1.Desktop.Win;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_WINDOW, RKG_DISP_WIN_CLUSTER1, "layer 1 written to the desktop window");

  // ---- 池只报一个平面（源接两个目标时的第二个口）时，两个平面的请求拒 ----
  PoolIn.DualTarget = 1u;
  PoolIn.Port = RKG_DISP_PORT1;
  RkgDispCalcMpoPool(&PoolIn, &PoolCursor);
  PoolIn.DualTarget = 0u;
  CheckBase(&In, Planes, &PoolCursor);
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_POOL, 1u, "two planes while the pool reports one");

  // ---- 源号越界 ----
  CheckBase(&In, Planes, &Pool1);
  In.Source = RKG_DISP_MPO_SRC_COUNT;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_SOURCE, RKG_DISP_MPO_SRC_COUNT, "source out of range");

  // ---- 源号边界（VidPnSourceId）：叠加平面只有 RKG_DISP_MPO_SRC_COUNT 个源，最后一个是 ----
  CheckBase(&In, Planes, &Pool1);
  In.Source = RKG_DISP_MPO_SRC_COUNT - 1u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
        "VidPnSourceId %u (the last source with overlays): ok, %u plane(s)", In.Source, Out.Planes);
  CheckBase(&In, Planes, &Pool1);
  In.Source = RKG_DISP_MPO_SRC_COUNT;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_SOURCE, RKG_DISP_MPO_SRC_COUNT,
              "VidPnSourceId 2 (displayport, no overlays): rejected");
  Check(Out.Planes == 0u, "VidPnSourceId 2: no plane enters a per-source array (planes %u)", Out.Planes);

  // ---- 关着的平面跳过；全关着等于关平面翻页 ----
  CheckBase(&In, Planes, &Pool1);
  Planes[1].Enabled = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u, "overlay plane disabled: ok, %u plane(s)", Out.Planes);
  CheckBase(&In, Planes, &Pool1);
  Planes[0].Enabled = 0u;
  Planes[1].Enabled = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OFF && Out.Planes == 0u, "both planes disabled: off, no write");

  // ---- 池没算过（开关关着）：单平面走现有路径，两个平面拒 ----
  memset(&In, 0, sizeof(In));
  In.Source = 1u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  PlaneDefault(&Planes[0], 0u, RKG_DISP_WIN_ESMART2);
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u, "no pool (Mpo 0), one plane: ok");
  CheckBase(&In, Planes, &Pool1);
  In.Pool = NULL;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_POOL, 1u, "no pool, two planes");

  // ---- 一次调用里的平面可以分属两个源，按源分组逐组核对 ----
  // 开发板这次的输入（Mpo 1、DeskCluster 3、扩展模式）：平面 0 源 0、平面 1 源 1，两个都是层 0、1920x1080、
  // ARGB8888、1:1、无旋转与翻转、不透明或预乘 Alpha。两个口的池见上面两条 "combo" 断言：
  // 源 0 在端口 1（桌面 CLUSTER1），源 1 在端口 0（桌面 CLUSTER2）。
  {
    RKG_DISP_MPO_PLANE_IN        GP[2][2];      // 每组的平面（组 0 最多两个，用来测组内序号到全局序号的换算）
    RKG_DISP_MPO_CHECK3_GROUP_IN Gs[2];
    RKG_DISP_MPO_CHECK3_GROUPS_IN GIn;
    uint32_t                     GL[2][2];

    // 组 0 = 源 0（端口 1，CLUSTER1 桌面），组 1 = 源 1（端口 0，CLUSTER2 桌面）；Global 开始全是恒等映射
    memset(&GIn, 0, sizeof(GIn));
    memset(Gs, 0, sizeof(Gs));
    memset(GL, 0, sizeof(GL));
    PlaneDefault(&GP[0][0], 0u, PoolP1Cl.Desktop.Win);
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);
    Gs[0].Source = 0u;
    Gs[0].ModeWidth = 1920u;
    Gs[0].ModeHeight = 1080u;
    Gs[0].PlaneCount = 1u;
    Gs[0].Planes = GP[0];
    Gs[0].Global = GL[0];
    Gs[0].Pool = &PoolP1Cl;
    Gs[1].Source = 1u;
    Gs[1].ModeWidth = 1920u;
    Gs[1].ModeHeight = 1080u;
    Gs[1].PlaneCount = 1u;
    Gs[1].Planes = GP[1];
    Gs[1].Global = GL[1];
    Gs[1].Pool = &PoolBoth;
    GL[0][0] = 0u;
    GL[1][0] = 1u;

    // 两个源都合格：整次放行，两个平面
    GIn.GroupCount = 2u;
    GIn.Groups = Gs;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
          "board cross-source call (source 0 on cluster1, source 1 on cluster2): ok, %u plane(s)", Out.Planes);

    // 开发板实测两屏的原值：两个源的桌面平面都是白点 0、格式 21、旋转 1、拉伸质量 2、
    // 颜色空间 0、混合 0x1、翻转 0x0。那个包拒绝的是白点 0 这一条，取值本身合格，这里必须放行。
    GP[0][0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
    GP[0][0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
    GP[0][0].SdrWhiteLevel = 0u;
    GP[1][0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
    GP[1][0].Blend = RKG_DISP_MPO_BLEND_ALPHA;
    GP[1][0].SdrWhiteLevel = 0u;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
          "board two-screen call with SDR white level 0 on both sources: ok, %u plane(s)", Out.Planes);
    // 两个源的输出色彩空间各为 12，两个平面也换成 12：放行；源 1 的平面改回 0：失败源 1、
    // 整次调用的平面 1、字段 ColorSpaceType 取值 0。
    Gs[0].OutputColorSpace = 12u;
    Gs[1].OutputColorSpace = 12u;
    GP[0][0].ColorSpace = 12u;
    GP[1][0].ColorSpace = 12u;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
          "two-screen call with output 12 and both planes at color space 12: ok, %u plane(s)", Out.Planes);
    GP[1][0].ColorSpace = 0u;
    RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 1u, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0u,
                     "the same two-screen call with source 1 output 12 but its plane at 0");
    Gs[0].OutputColorSpace = 0u;
    Gs[1].OutputColorSpace = 0u;
    PlaneDefault(&GP[0][0], 0u, PoolP1Cl.Desktop.Win);
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);
    // 同一个调用里只坏源 0 那一组：失败源是 0，源 1 的拒绝是整次结论带出来的，归属行写给源 1
    GP[0][0].SdrWhiteLevel = 1001u;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 0u, 0u, RKG_DISP_MPO_F_SDR_WHITE, 1001u,
                     "the same two-screen call with source 0 at SDR white level 1001");
    Check(RkgDispCalcMpoOtherSources(3u, Out.Source) == 2u,
          "the call was rejected for source %u: the other source (mask 0x%X) gets the attribution line", Out.Source,
          RkgDispCalcMpoOtherSources(3u, Out.Source));
    PlaneDefault(&GP[0][0], 0u, PoolP1Cl.Desktop.Win);

    // 两屏扩展的原值把两个桌面平面换成格式 31 加 AFBC（两个都是 Cluster 桌面）→ 放行；
    // 再把源 1 的布局换成线性：失败源 1、整次调用的平面 1、字段 Format 取值 31，原因 10-bit linear cannot be scanned。
    PlaneDefault(&GP[0][0], 0u, PoolP1Cl.Desktop.Win);
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);
    GP[0][0].Format = RKG_DISP_MPO_FMT_A2B10G10R10;
    GP[0][0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
    GP[1][0].Format = RKG_DISP_MPO_FMT_A2B10G10R10;
    GP[1][0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
          "board two-screen call with 10-bit AFBC on both cluster desktops: ok, %u plane(s)", Out.Planes);
    GP[1][0].Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
    RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 1u, 1u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_A2B10G10R10,
                     "the same two-screen call with 10-bit linear on source 1");
    Check(Out.Why != NULL && strcmp(Out.Why, "10-bit linear cannot be scanned") == 0,
          "10-bit linear rejection carries the reason \"10-bit linear cannot be scanned\" (got \"%s\")",
          (Out.Why != NULL) ? Out.Why : "(null)");
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);

    // 组 1 的桌面平面缩放（100 放大到 800）：层 0 可以放大，但 Cluster 桌面窗口的上限是 4 倍，越界由写表拒，
    // 原因串取写表的倍率字段；失败平面报整次调用的序号 1、源 1
    GP[1][0].SrcRight = 100;
    GP[1][0].SrcBottom = 100;
    GP[1][0].DstRight = 800;
    GP[1][0].DstBottom = 800;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 1u, 1u, RKG_DISP_MPO_F_SCALE, 8000u,
                     "cross-source call, second plane (layer 0) stretched 8x on a cluster desktop");
    Check(Out.Why != NULL && strcmp(Out.Why, RkgDispCalcMpoWinFieldName(RKG_DISP_MPO_WF_SCALE)) == 0,
          "layer 0 over the window limit carries the write table's scale field name (\"%s\")",
          (Out.Why != NULL) ? Out.Why : "(null)");
    Check(R == RKG_DISP_MPO_CHK_REJECT, "cross-source call with one bad group: rejected");
    // 组 1 的平面格式不对：同样报全局序号 1、源 1
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);
    GP[1][0].Format = 23u;
    RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 1u, 1u, RKG_DISP_MPO_F_FORMAT, 23u, "cross-source call, second plane in R5G6B5");

    // 分组次序与整次次序不同：平面 0 源 0、平面 1 源 1、平面 2 源 0。组 0 有两个平面（全局 0 与 2），
    // 组 1 一个（全局 1）。把全局第 2 个弄坏：报的必须是整次调用里的序号 2，不是组内序号 1。
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);
    PlaneDefault(&GP[0][0], 0u, PoolP1Cl.Desktop.Win);
    PlaneDefault(&GP[0][1], 1u, PoolP1Cl.Overlay.Win);
    GP[0][1].Blend = RKG_DISP_MPO_BLEND_ALPHA;
    Gs[0].PlaneCount = 2u;
    GL[0][0] = 0u;
    GL[0][1] = 2u;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 3u,
          "cross-source call with 3 planes in the order 0, 1, 0: ok, %u plane(s)", Out.Planes);
    GP[0][1].Format = 23u;
    RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 0u, 2u, RKG_DISP_MPO_F_FORMAT, 23u,
                     "the third plane of the call (second plane of source 0) in R5G6B5");

    // 同源单组：结论与直接调 RkgDispCalcMpoCheck3 逐项相同（8.01 倍仍是平面 1、倍率 8010）
    CheckBase(&In, Planes, &Pool1);
    Planes[1].DstRight = 1761;
    Gs[0].Source = 1u;
    Gs[0].ModeWidth = 1920u;
    Gs[0].ModeHeight = 1080u;
    Gs[0].PlaneCount = 2u;
    Gs[0].Planes = Planes;
    Gs[0].Global = NULL;                        // 不换算：组内序号就是整次调用的序号
    Gs[0].Pool = &Pool1;
    GIn.GroupCount = 1u;
    GIn.Groups = Gs;
    RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 1u, 1u, RKG_DISP_MPO_F_SCALE, 8010u, "one group, one source: the 8.01x stretch");

    // 两个组全关着：与平面数 0 同一种处理，按放行
    GIn.GroupCount = 2u;
    Gs[0].Source = 0u;
    Gs[0].PlaneCount = 1u;
    Gs[0].Planes = GP[0];
    Gs[0].Global = GL[0];
    Gs[0].Pool = &PoolP1Cl;
    PlaneDefault(&GP[0][0], 0u, PoolP1Cl.Desktop.Win);
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);
    GP[0][0].Enabled = 0u;
    GP[1][0].Enabled = 0u;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 0u, "both groups all planes disabled: ok, no write");

    // 没有组、空表与空输出
    GIn.GroupCount = 0u;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_REJECT && Out.Field == RKG_DISP_MPO_F_PARAM, "no group: rejected, field %s",
          RkgDispCalcMpoFieldName(Out.Field));
    GIn.GroupCount = 2u;
    GIn.Groups = NULL;
    Check(RkgDispCalcMpoCheck3Groups(&GIn, &Out) == RKG_DISP_MPO_CHK_REJECT, "no group table: rejected");
    Check(RkgDispCalcMpoCheck3Groups(NULL, &Out) == RKG_DISP_MPO_CHK_REJECT, "null group input: rejected");
    Check(RkgDispCalcMpoCheck3Groups(&GIn, NULL) == RKG_DISP_MPO_CHK_REJECT, "null group output: rejected");
  }

  // ---- 空指针 ----
  R = RkgDispCalcMpoCheck3(NULL, &Out);
  Check(R == RKG_DISP_MPO_CHK_REJECT && Out.Field == RKG_DISP_MPO_F_PARAM,
        "null input: rejected, field %s", RkgDispCalcMpoFieldName(Out.Field));
  Check(RkgDispCalcMpoCheck3(&In, NULL) == RKG_DISP_MPO_CHK_REJECT, "null output: rejected");

  // ---- 字段名的英文原文 ----
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_FORMAT), "Format") == 0 &&
            strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_SCALE), "scale factor (1/1000)") == 0 &&
            strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_SDR_WHITE), "SDRWhiteLevel") == 0 &&
            strcmp(RkgDispCalcMpoFieldName(0xFFu), "unknown") == 0,
        "field names for the log: Format / scale factor / SDRWhiteLevel / unknown");
}

// =====================================================================================================================
// DSP-MPO-CHECK ports：源 → 端口与 Mpo 档位
// =====================================================================================================================
// 源号与端口号是两套编号，不一定相同。开发板两台扩展时第一个口（端口 0）由源 1 传入，源 1 的翻页写到端口 0；
// 另见 docs/display/mpo/plane-flip/README.md。
// 两个 Feed 来自 Tgt[].Feed，TargetMask 来自 Src[].TargetMask；没有路径时 Feed 是 RKG_DISP_FEED_NONE（0xFF）。
void
TestMpoSourcePort (void)
{
  RKG_DISP_MPO_SRC_PORT_IN  In;
  RKG_DISP_MPO_SRC_PORT     Out;
  RKG_DISP_MPO_LIMITS       Lim;
  uint32_t                  R;

  Section("DSP-MPO-CHECK ports");

  // 两台扩展：源 0 → 端口 1，源 1 → 端口 0
  memset(&In, 0, sizeof(In));
  In.Feed[0] = 1u;
  In.Feed[1] = 0u;
  In.Source = 0u;
  In.TargetMask = 0x2u;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_OK && Out.Port == RKG_DISP_PORT1 && Out.FromFeed == 1u,
        "extend: source 0 -> port %u (Tgt[1].Feed 0), reason %s", Out.Port,
        RkgDispCalcMpoSourcePortName(Out.Reason));
  In.Source = 1u;
  In.TargetMask = 0x1u;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_OK && Out.Port == RKG_DISP_PORT0 && Out.FromFeed == 1u,
        "extend: source 1 -> port %u (Tgt[0].Feed 1), reason %s", Out.Port,
        RkgDispCalcMpoSourcePortName(Out.Reason));

  // 复制：两个目标都喂源 0，取第一个口
  In.Feed[0] = 0u;
  In.Feed[1] = 0u;
  In.Source = 0u;
  In.TargetMask = 0x3u;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_OK && Out.Port == RKG_DISP_PORT0, "clone: source 0 -> port %u (first port)",
        Out.Port);

  // 目标表没跟上这次提交：Feed 全是 0xFF，用 TargetMask 兜底。这一路的端口不算拓扑说的（FromFeed 0），
  // 能力行据此写 "unknown"：设备启动时 Feed 清成"没有路径"、位图保留上一次提交的值，所以重启之后、
  // 第一次 Commit 之前只能按旧位图猜一个口。
  In.Feed[0] = RKG_DISP_FEED_NONE;
  In.Feed[1] = RKG_DISP_FEED_NONE;
  In.Source = 1u;
  In.TargetMask = 0x2u;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_OK && Out.Port == RKG_DISP_PORT1 && Out.FromFeed == 0u,
        "no feed matches, target mask 0x%X: source 1 -> port %u (fallback, not from the feed)", In.TargetMask, Out.Port);

  // 源接单个目标（TargetMask 0x1、0x2）时按本口的池回答，两例。源接两个目标（0x3）时能力与核对的处理
  // 在 dispout_mpo.c，不在本函数里，这里不测。
  In.Feed[0] = 0u;
  In.Feed[1] = RKG_DISP_FEED_NONE;
  In.Source = 0u;
  In.TargetMask = 0x1u;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_OK && Out.Port == RKG_DISP_PORT0 && Out.FromFeed == 1u,
        "target mask 0x1: source 0 -> port %u (one target, unchanged), reason %s", Out.Port,
        RkgDispCalcMpoSourcePortName(Out.Reason));
  In.Feed[0] = RKG_DISP_FEED_NONE;
  In.Feed[1] = 1u;
  In.Source = 1u;
  In.TargetMask = 0x2u;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_OK && Out.Port == RKG_DISP_PORT1 && Out.FromFeed == 1u,
        "target mask 0x2: source 1 -> port %u (one target, unchanged), reason %s", Out.Port,
        RkgDispCalcMpoSourcePortName(Out.Reason));
  // 复原两个 Feed，下面"求不到端口"的用例仍从没有路径的状态起。
  In.Feed[0] = RKG_DISP_FEED_NONE;
  In.Feed[1] = RKG_DISP_FEED_NONE;

  // 求不到端口：回 NONE 与原因，调用方按它回 0 个平面或拒绝
  In.TargetMask = 0u;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_NOPORT && Out.Port == RKG_DISP_MPO_PORT_NONE && Out.FromFeed == 0u &&
            strcmp(RkgDispCalcMpoSourcePortName(R), "no target feeds this source") == 0,
        "no feed and no target bit: port %u, reason %s", Out.Port, RkgDispCalcMpoSourcePortName(R));
  In.Source = RKG_DISP_MPO_SRC_COUNT;
  R = RkgDispCalcMpoSourcePort(&In, &Out);
  Check(R == RKG_DISP_MPO_SRC_PORT_SOURCE, "source %u out of range: reason %s", In.Source,
        RkgDispCalcMpoSourcePortName(R));
  Check(RkgDispCalcMpoSourcePort(&In, NULL) == RKG_DISP_MPO_SRC_PORT_NOPORT, "null output: no port");

  // Mpo 档位：0、1、2 原样，其它非 0 值按 1
  Check(RkgDispCalcMpoMode(0u) == RKG_DISP_MPO_MODE_OFF && RkgDispCalcMpoMode(1u) == RKG_DISP_MPO_MODE_POOL &&
            RkgDispCalcMpoMode(2u) == RKG_DISP_MPO_MODE_PROBE && RkgDispCalcMpoMode(7u) == RKG_DISP_MPO_MODE_POOL,
        "Mpo 0/1/2/7 -> mode 0/1/2/1");

  // 平面数上限：0 每源 1 个；1 按池；2 能力按池、核对 1 个并拒两个以上
  RkgDispCalcMpoLimits(RKG_DISP_MPO_MODE_OFF, 2u, &Lim);
  Check(Lim.CapsPlanes == 1u && Lim.CheckPlanes == 1u && Lim.ProbeReject == 0u,
        "Mpo 0: caps %u, check %u, probe reject %u", Lim.CapsPlanes, Lim.CheckPlanes, Lim.ProbeReject);
  RkgDispCalcMpoLimits(RKG_DISP_MPO_MODE_POOL, 2u, &Lim);
  Check(Lim.CapsPlanes == 2u && Lim.CheckPlanes == 2u && Lim.ProbeReject == 0u,
        "Mpo 1: caps %u, check %u, probe reject %u", Lim.CapsPlanes, Lim.CheckPlanes, Lim.ProbeReject);
  RkgDispCalcMpoLimits(RKG_DISP_MPO_MODE_POOL, 0u, &Lim);
  Check(Lim.CapsPlanes == 0u && Lim.CheckPlanes == 0u, "Mpo 1 with the pool off: caps %u, check %u", Lim.CapsPlanes,
        Lim.CheckPlanes);
  RkgDispCalcMpoLimits(RKG_DISP_MPO_MODE_PROBE, 2u, &Lim);
  Check(Lim.CapsPlanes == 2u && Lim.CheckPlanes == 1u && Lim.ProbeReject == 1u,
        "Mpo 2: caps %u, check %u, probe reject %u, reason \"%s\"", Lim.CapsPlanes, Lim.CheckPlanes, Lim.ProbeReject,
        RKG_DISP_MPO_PROBE_REASON);
  RkgDispCalcMpoLimits(RKG_DISP_MPO_MODE_PROBE, 2u, NULL);
}

static void
CheckPostCompOff (const RKG_DISP_MPO_POSTCOMP_SWITCH *S, uint32_t R, uint32_t Raw, uint32_t Why, const char *What)
{
  Check(R == 0u && S->Raw == Raw && S->Effective == 0u && S->VirtualMode == 0u && S->InstallDdi == 0u &&
            S->MaxStretchBits == RKG_DISP_MPO_SHRINK_1_BITS && S->MaxShrinkBits == RKG_DISP_MPO_SHRINK_1_BITS &&
            S->Why == Why,
        "%s: raw %u effective %u, VirtualModeSupport %u, ddi %u, factors %u/1000 and %u/1000, why %u (%s)", What,
        S->Raw, S->Effective, S->VirtualMode, S->InstallDdi, RkgDispCalcMpoFactorMilli(S->MaxStretchBits),
        RkgDispCalcMpoFactorMilli(S->MaxShrinkBits), S->Why, RkgDispCalcMpoPostCompWhyName(S->Why));
}

void
TestMpoPostCompSwitch (void)
{
  RKG_DISP_CHILD_DESC          Table[2];
  RKG_DISP_MPO_POSTCOMP_SWITCH S;
  uint32_t                     Uids[2];
  uint32_t                     Bad[2];
  uint32_t                     Got;
  uint32_t                     R;

  Section("DSP-MPO-PSCL post composition switch");

  // ---- 1. 驱动的子设备表：两个口都上报时 ChildUid 是 0 与 1，只报第一个口时只有 0 ----
  memset(Table, 0xFF, sizeof(Table));
  Got = RkgDispCalcChildTable(RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1), Table, 2u);
  Uids[0] = Table[0].Uid;
  Uids[1] = Table[1].Uid;
  Check(Got == 2u && Uids[0] == 0u && Uids[1] == 1u, "child table with both ports: %u children, ChildUid %u and %u",
        Got, Uids[0], Uids[1]);

  // ---- 2. 开关没写、写 0、写 1 以外的值：两项都不做，系统取到的倍率是 1.0/1.0 ----
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(0u, 0u, 1u, Uids, Got, &S);
  CheckPostCompOff(&S, R, RKG_DISP_DEF_POST_COMP, RKG_DISP_MPO_PC_SWITCH, "switch not written (default)");
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(0u, 1u, 1u, Uids, Got, &S);
  CheckPostCompOff(&S, R, RKG_DISP_DEF_POST_COMP, RKG_DISP_MPO_PC_SWITCH,
                   "switch not written, stale value 1 in the buffer is not used");
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 0u, 1u, Uids, Got, &S);
  CheckPostCompOff(&S, R, 0u, RKG_DISP_MPO_PC_SWITCH, "switch written 0");
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 2u, 1u, Uids, Got, &S);
  CheckPostCompOff(&S, R, 2u, RKG_DISP_MPO_PC_SWITCH, "switch written 2 (only 1 turns it on)");
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 0xFFFFFFFFu, 1u, Uids, Got, &S);
  CheckPostCompOff(&S, R, 0xFFFFFFFFu, RKG_DISP_MPO_PC_SWITCH, "switch written 0xffffffff");

  // ---- 3. 开关写 1，子设备号满足：三处一起打开，放大 4.0、缩小 1.0 ----
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, Uids, Got, &S);
  Check(R == 1u && S.Raw == 1u && S.Effective == 1u && S.VirtualMode == 1u && S.InstallDdi == 1u &&
            S.MaxStretchBits == RKG_DISP_MPO_STRETCH_4_BITS && S.MaxShrinkBits == RKG_DISP_MPO_SHRINK_1_BITS &&
            S.Why == RKG_DISP_MPO_PC_ON && RkgDispCalcMpoFactorMilli(S.MaxStretchBits) == 4000u &&
            RkgDispCalcMpoFactorMilli(S.MaxShrinkBits) == 1000u,
        "switch written 1, ChildUid 0 and 1: effective %u, VirtualModeSupport %u, ddi %u, stretch %u/1000 (0x%08x), "
        "shrink %u/1000 (0x%08x), why %u (%s)", S.Effective, S.VirtualMode, S.InstallDdi,
        RkgDispCalcMpoFactorMilli(S.MaxStretchBits), S.MaxStretchBits, RkgDispCalcMpoFactorMilli(S.MaxShrinkBits),
        S.MaxShrinkBits, S.Why, RkgDispCalcMpoPostCompWhyName(S.Why));
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, Uids, 1u, &S);
  Check(R == 1u && S.Effective == 1u && S.VirtualMode == 1u && S.InstallDdi == 1u,
        "switch written 1, only the first port reported (ChildUid 0): on");
  Bad[0] = 0x00FFFFFFu;
  Bad[1] = 0x00000001u;
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, Bad, 2u, &S);
  Check(R == 1u && S.Effective == 1u, "ChildUid 0x00ffffff (bits 31..24 all 0, the largest allowed value): on");

  // ---- 4. 开关写 1 而子设备号不满足：按 0 处理，写出是哪一个子设备与它的取值 ----
  Bad[0] = 0u;
  Bad[1] = 0x01000000u;
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, Bad, 2u, &S);
  CheckPostCompOff(&S, R, 1u, RKG_DISP_MPO_PC_CHILD_UID, "second child ChildUid 0x01000000 (bit 24)");
  Check(S.BadIndex == 1u && S.BadUid == 0x01000000u, "the failing child is reported: index %u, ChildUid 0x%08x",
        S.BadIndex, S.BadUid);
  Bad[0] = 0x80000000u;
  Bad[1] = 0xFF000001u;
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, Bad, 2u, &S);
  CheckPostCompOff(&S, R, 1u, RKG_DISP_MPO_PC_CHILD_UID, "first child ChildUid 0x80000000 (bit 31)");
  Check(S.BadIndex == 0u && S.BadUid == 0x80000000u, "the first failing child is the one reported: index %u, "
        "ChildUid 0x%08x", S.BadIndex, S.BadUid);
  // 子设备号不满足而开关不为 1：原因是开关，不是子设备号
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 0u, 1u, Bad, 2u, &S);
  CheckPostCompOff(&S, R, 0u, RKG_DISP_MPO_PC_SWITCH, "switch written 0 with a bad ChildUid: the switch is the reason");

  // ---- 5. 开关写 1 而显示 DDI 没挂，或没有可核对的子设备：按 0 处理 ----
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 0u, Uids, Got, &S);
  CheckPostCompOff(&S, R, 1u, RKG_DISP_MPO_PC_NO_DISPLAY, "switch written 1, display DDIs not hooked");
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, Uids, 0u, &S);
  CheckPostCompOff(&S, R, 1u, RKG_DISP_MPO_PC_NO_CHILD, "switch written 1, 0 children");
  memset(&S, 0xFF, sizeof(S));
  R = RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, NULL, 2u, &S);
  CheckPostCompOff(&S, R, 1u, RKG_DISP_MPO_PC_NO_CHILD, "switch written 1, null child table");
  Check(RkgDispCalcMpoPostCompSwitch(1u, 1u, 1u, Uids, Got, NULL) == 0u, "null output: 0");
}

// =====================================================================================================================
// M27 合成后参数折算进各平面：一项能否折算（RkgDispCalcMpoPostCompJudge）、坐标映射（RkgDispCalcMpoPostCompMap、
// RkgDispCalcMpoPostCompFoldPlane）与带合成后参数的核对（RkgDispCalcMpoCheck3、RkgDispCalcMpoCheck3Groups）。
// 输入的来源：
//   开发板实测（虚拟模式取证，桌面 1280×720、源模式 1920×1080）：核对一侧没有合成后参数（原始行 0 条），
//     dwm 让平面 0 自己放大，核对拒绝行 "plane 0 layer 0 window CLUSTER2, field StretchQuality, value 2; src 1280x720
//     dst 1920x1080; src 0,0,1280,720 dst 0,0,1920,1080 alloc 1920x1080 layout 1"。系统没有给过不恒等的合成后参数。
//   SDK 文档的三组示例（1024×768 的虚拟模式在 1920×1080 上的拉伸、居中、保持宽高比）
//     [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_post_composition.md]。
//   设想值：桌面 1280×720 在源模式 1920×1080 上的 1.5 倍（按上面的开发板桌面与源模式组成，系统实际没有这样给过）、
//     2、4、4.01 倍、缩小、翻转位 1～3、旋转 0（未定）与 2～5、空矩形、越出模式、负坐标。
// 映射与倍率的期望值按同一算式（向下取整）在驱动代码之外另行计算，不由被测函数生成。
// =====================================================================================================================
static void
PcSet (RKG_DISP_MPO_POSTCOMP_IN *Pc, int32_t Sl, int32_t St, int32_t Sr, int32_t Sb, int32_t Tl, int32_t Tt, int32_t Tr,
       int32_t Tb)
{
  memset(Pc, 0, sizeof(*Pc));
  Pc->SrcLeft = Sl;
  Pc->SrcTop = St;
  Pc->SrcRight = Sr;
  Pc->SrcBottom = Sb;
  Pc->DstLeft = Tl;
  Pc->DstTop = Tt;
  Pc->DstRight = Tr;
  Pc->DstBottom = Tb;
  Pc->Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Pc->ModeWidth = 1920u;
  Pc->ModeHeight = 1080u;
}

static void
CheckJudge (const RKG_DISP_MPO_POSTCOMP_IN *Pc, uint32_t Result, uint32_t Value, uint32_t Xm, uint32_t Ym,
            const char *What)
{
  RKG_DISP_MPO_POSTCOMP_JUDGE J;
  uint32_t                    R = RkgDispCalcMpoPostCompJudge(Pc, &J);

  Check(R == Result && J.Result == Result && J.Value == Value && J.ScaleXMilli == Xm && J.ScaleYMilli == Ym,
        "%s: result %u (%s) value %u, scale %u/%u (got %u (%s) value %u, scale %u/%u)", What, Result,
        RkgDispCalcMpoPostCompJudgeName(Result), Value, Xm, Ym, J.Result, RkgDispCalcMpoPostCompJudgeName(J.Result),
        J.Value, J.ScaleXMilli, J.ScaleYMilli);
}

static void
CheckFold (const RKG_DISP_MPO_POSTCOMP_IN *Pc, int32_t L, int32_t T, int32_t R, int32_t B, int32_t WantL, int32_t WantT,
           int32_t WantR, int32_t WantB, const char *What)
{
  RKG_DISP_MPO_PLANE_IN P;
  RKG_DISP_MPO_PLANE_IN F;
  uint32_t              Ok;

  PlaneDefault(&P, 1u, RKG_DISP_WIN_ESMART0);
  P.DstLeft = L;
  P.DstTop = T;
  P.DstRight = R;
  P.DstBottom = B;
  Ok = RkgDispCalcMpoPostCompFoldPlane(Pc, &P, &F);
  Check(Ok == 1u && F.DstLeft == WantL && F.DstTop == WantT && F.DstRight == WantR && F.DstBottom == WantB &&
            F.SrcRight == P.SrcRight && F.SrcBottom == P.SrcBottom && F.Window == P.Window,
        "%s: dst %d,%d,%d,%d -> %d,%d,%d,%d (got %u, %d,%d,%d,%d; source rectangle unchanged)", What, L, T, R, B, WantL,
        WantT, WantR, WantB, Ok, F.DstLeft, F.DstTop, F.DstRight, F.DstBottom);
}

void
TestMpoPostCompFold (void)
{
  RKG_DISP_MPO_POOL_IN        PoolIn;
  RKG_DISP_MPO_POOL           Pool0;
  RKG_DISP_MPO_POOL           PoolP1Cl;
  RKG_DISP_MPO_POOL           PoolBoth;
  RKG_DISP_MPO_POSTCOMP_IN    Pc;
  RKG_DISP_MPO_POSTCOMP_IN    PcId;
  RKG_DISP_MPO_CHECK3_IN      In;
  RKG_DISP_MPO_CHECK3         Out;
  RKG_DISP_MPO_PLANE_IN       Planes[3];
  RKG_DISP_MPO_PLANE_IN       F;
  uint32_t                    R;

  Section("DSP-MPO-PSCL post composition fold");

  // 三种池与 M3 相同（状态 A 的层序与归属）：Pool0 第一个口缺省（ESMART2 桌面）；PoolP1Cl 第二个口 CLUSTER1 桌面、
  // 层 1 ESMART0；PoolBoth 第一个口 CLUSTER2 桌面、层 1 CLUSTER3、层 2 ESMART2（开发板虚拟模式取证时的第一个口）。
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_A;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Mpo = 1u;
  PoolIn.Port = RKG_DISP_PORT0;
  RkgDispCalcMpoPool(&PoolIn, &Pool0);
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP1;
  PoolIn.LayerSel = MPO_LS_P1_CL1;
  PoolIn.Port = RKG_DISP_PORT1;
  RkgDispCalcMpoPool(&PoolIn, &PoolP1Cl);
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.Port = RKG_DISP_PORT0;
  RkgDispCalcMpoPool(&PoolIn, &PoolBoth);
  Check(Pool0.Desktop.Win == RKG_DISP_WIN_ESMART2 && PoolP1Cl.Desktop.Win == RKG_DISP_WIN_CLUSTER1 &&
            PoolP1Cl.Overlay.Win == RKG_DISP_WIN_ESMART0 && PoolBoth.Desktop.Win == RKG_DISP_WIN_CLUSTER2 &&
            PoolBoth.Overlay.Win == RKG_DISP_WIN_CLUSTER3,
        "pools: esmart2 desktop; cluster1 desktop + esmart0; cluster2 desktop + cluster3");

  // ---- 1. 一项能否折算 ----
  PcSet(&Pc, 0, 0, 1024, 768, 0, 0, 1920, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 1875u, 1406u, "sdk example stretch 1024x768 -> 0,0,1920,1080");
  PcSet(&Pc, 0, 0, 1024, 768, 448, 156, 1472, 924);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 1000u, 1000u, "sdk example centered -> 448,156,1472,924");
  PcSet(&Pc, 0, 0, 1024, 768, 240, 0, 1680, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 1406u, 1406u, "sdk example aspect ratio -> 240,0,1680,1080");
  PcSet(&Pc, 0, 0, 1280, 720, 0, 0, 1920, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 1500u, 1500u, "desktop 1280x720 on the 1920x1080 source mode (1.5x)");
  PcSet(&Pc, 0, 0, 960, 540, 0, 0, 1920, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 2000u, 2000u, "2x");
  PcSet(&Pc, 0, 0, 480, 270, 0, 0, 1920, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 4000u, 4000u, "4x (the reported MaxStretchFactor)");
  PcSet(&Pc, 0, 0, 400, 270, 0, 0, 1604, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_STRETCH, 4010u, 4010u, 4000u, "4.01x across");
  PcSet(&Pc, 0, 0, 1920, 1080, 0, 0, 1280, 720);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_SHRINK, 666u, 666u, 666u, "1920x1080 shrunk to 1280x720");
  PcSet(&Pc, 0, 0, 1280, 720, 0, 0, 1920, 1080);
  Pc.Flags = 1u;
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_FLIP, 1u, 1500u, 1500u, "vertical flip");
  Pc.Flags = 2u;
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_FLIP, 2u, 1500u, 1500u, "horizontal flip");
  Pc.Flags = 3u;
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_FLIP, 3u, 1500u, 1500u, "both flips (180 degrees)");
  Pc.Flags = 0u;
  Pc.Rotation = 0u;
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 1500u, 1500u, "rotation 0 (unspecified) is no rotation");
  for (R = 2u; R <= 5u; R++) {
    Pc.Rotation = R;
    CheckJudge(&Pc, RKG_DISP_MPO_PCJ_ROTATION, R, 1500u, 1500u,
               (R == 5u) ? "rotation 5 (not in D3DDDI_ROTATION)" : "rotation 90, 180 or 270");
  }
  PcSet(&Pc, 0, 0, 0, 720, 0, 0, 1920, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_SRC_EMPTY, 0u, 0u, 1500u, "empty source width");
  PcSet(&Pc, 0, 720, 1280, 720, 0, 0, 1920, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_SRC_EMPTY, 720u, 1500u, 0u, "empty source height");
  PcSet(&Pc, 0, 0, 1280, 720, 0, 0, 1920, 0);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_DST_EMPTY, 0u, 1500u, 0u, "empty destination height");
  PcSet(&Pc, 0, 0, 1280, 720, 1, 0, 1921, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_DST_MODE, 1921u, 1500u, 1500u, "destination past the mode width");
  PcSet(&Pc, 0, 0, 1280, 720, -1, 0, 1919, 1080);
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_DST_MODE, (uint32_t)-1, 1500u, 1500u, "destination left of the mode");
  Pc.ModeWidth = 0u;
  Pc.ModeHeight = 0u;
  CheckJudge(&Pc, RKG_DISP_MPO_PCJ_OK, 0u, 1500u, 1500u, "mode not committed yet: the destination is not compared");
  CheckJudge(NULL, RKG_DISP_MPO_PCJ_PARAM, 0u, 0u, 0u, "no input");
  Check(RkgDispCalcMpoPostCompJudge(&Pc, NULL) == RKG_DISP_MPO_PCJ_PARAM, "no output: param");
  Check(strcmp(RkgDispCalcMpoPostCompJudgeName(99u), "unknown") == 0 &&
            strcmp(RkgDispCalcMpoPostCompJudgeName(RKG_DISP_MPO_PCJ_STRETCH),
                   RkgDispCalcMpoPostCompJudgeName(RKG_DISP_MPO_PCJ_SHRINK)) != 0,
        "reason names: unknown for 99, stretch and shrink differ");

  // ---- 2. 坐标映射：四条边同一算式，S 映到 T，公共边映到同一列 ----
  PcSet(&Pc, 0, 0, 1024, 768, 0, 0, 1920, 1080);
  CheckFold(&Pc, 0, 0, 1024, 768, 0, 0, 1920, 1080, "stretch: the whole S");
  CheckFold(&Pc, 100, 100, 300, 200, 187, 140, 562, 281, "stretch: a plane inside S");
  CheckFold(&Pc, 0, 0, 512, 384, 0, 0, 960, 540, "stretch: left half of two neighbours");
  CheckFold(&Pc, 512, 0, 1024, 384, 960, 0, 1920, 540, "stretch: right half shares column 960");
  PcSet(&Pc, 0, 0, 1024, 768, 448, 156, 1472, 924);
  CheckFold(&Pc, 100, 100, 300, 200, 548, 256, 748, 356, "centered: moved, not scaled");
  PcSet(&Pc, 0, 0, 1024, 768, 240, 0, 1680, 1080);
  CheckFold(&Pc, 100, 100, 300, 200, 380, 140, 661, 281, "aspect ratio");
  PcSet(&Pc, -100, -50, 924, 718, 0, 0, 1920, 1080);
  CheckFold(&Pc, -99, -49, 0, 0, 1, 1, 187, 70, "S with a negative origin");
  PcSet(&Pc, 0, 0, 2, 2, 0, 0, 3, 3);
  Check(RkgDispCalcMpoPostCompMap(&Pc, -1, 0u) == -2 && RkgDispCalcMpoPostCompMap(&Pc, 1, 1u) == 1 &&
            RkgDispCalcMpoPostCompMap(NULL, 7, 0u) == 7,
        "map rounds down: -1 -> -2 (not -1), 1 -> 1; no input returns the coordinate");
  PcSet(&Pc, 0, 0, 1280, 720, 0, 0, 1920, 1080);
  PlaneDefault(&Planes[0], 1u, RKG_DISP_WIN_ESMART0);
  Planes[0].DstRight = 1281;
  Planes[0].DstBottom = 720;
  R = RkgDispCalcMpoPostCompFoldPlane(&Pc, &Planes[0], &F);
  Check(R == 0u && F.DstRight == 1281 && F.DstBottom == 720, "plane past S (right 1281 > 1280): not folded, copied");
  R = RkgDispCalcMpoPostCompFoldPlane(NULL, &Planes[0], &F);
  Check(R == 0u && F.DstRight == 1281, "no post composition: not folded, copied");
  R = RkgDispCalcMpoPostCompFoldPlane(&Pc, NULL, &F);
  Check(R == 0u && F.DstRight == 0 && F.Window == 0u, "no plane: zeroed");

  // ---- 3. 开发板实测的那一次核对（没有合成后参数），以及按同一取值组成的恒等合成后参数：结论与改动前相同 ----
  memset(&In, 0, sizeof(In));
  In.Source = 0u;
  In.ModeWidth = 1920u;
  In.ModeHeight = 1080u;
  In.PlaneCount = 1u;
  In.Planes = Planes;
  In.Pool = &PoolBoth;
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 720;
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u && Out.Folded == 0u,
        "board virtual mode check (no post composition): layer 0 crop 1280x720 to 1920x1080 with quality 2: ok, "
        "%u plane(s)", Out.Planes);
  PcSet(&PcId, 0, 0, 1920, 1080, 0, 0, 1920, 1080);
  In.Post = &PcId;
  In.PostFlip = 1u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u && Out.Folded == 0u,
        "the same check with an identity post composition: ok, %u plane(s)", Out.Planes);

  // ---- 4. 同一个桌面按合成后参数给出（设想值）：平面 0 在 S 里 1:1，S = 1280×720，T = 整幅 ----
  PcSet(&Pc, 0, 0, 1280, 720, 0, 0, 1920, 1080);
  In.Post = &Pc;
  In.PostFlip = 1u;
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 720;
  Planes[0].DstRight = 1280;
  Planes[0].DstBottom = 720;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u && Out.Folded == 1u,
        "folded desktop: afbc 1280x720 of 1920x1080 onto 0,0,1920,1080 (cluster2, 1.5x): ok, %u plane(s)", Out.Planes);
  In.PostFlip = 0u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_POST_COMP, 1500u,
                 "post composition folds into the planes, but the flip writes the planes unfolded",
                 "the same request while the flip writes unfolded planes");
  Check(Out.Folded == 1u && Out.Planes == 0u, "unfolded flip: folded 1, no plane passed");
  In.PostFlip = 1u;
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u && Out.Folded == 1u,
        "folded desktop with StretchQuality 2 (the board value): ok (horizontal up bicubic), %u plane(s)", Out.Planes);
  Planes[0].StretchQuality = 0u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_STRETCH, 0u, "folded desktop with StretchQuality 0 (unspecified)");
  Planes[0].StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  // AFBC 源矩形只要求在分配之内：1000×700 不在超块边界也放行（层 0 的折算规则沿用 AFBC 的源矩形判据）
  PcSet(&Pc, 0, 0, 1000, 700, 0, 0, 1920, 1080);
  Planes[0].SrcRight = 1000;
  Planes[0].SrcBottom = 700;
  Planes[0].DstRight = 1000;
  Planes[0].DstBottom = 700;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u,
        "folded afbc desktop with a 1000x700 source (no superblock edge): ok, %u plane(s)", Out.Planes);
  // 源矩形越过分配：折算之后仍按分配的边界拒
  Planes[0].AllocWidth = 960u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_SRC_RIGHT, 1000u,
                 "layer 0 with post composition: the source rectangle must be non-empty and inside the allocation",
                 "folded afbc desktop with the source 40 columns past a 960 wide allocation");
  Planes[0].AllocWidth = 1920u;
  // 线性桌面的源矩形越过分配
  PcSet(&Pc, 0, 0, 1280, 721, 0, 0, 1920, 1080);
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].AllocWidth = 1280u;
  Planes[0].AllocHeight = 720u;
  Planes[0].Pitch = 5120u;
  Planes[0].SrcRight = 1280;
  Planes[0].SrcBottom = 721;
  Planes[0].DstRight = 1280;
  Planes[0].DstBottom = 721;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_SRC_BOTTOM, 721u,
                 "layer 0 with post composition: the source rectangle must be non-empty and inside the allocation",
                 "folded linear desktop with the source 1 row past a 1280x720 allocation");
  // 4 倍：Cluster 与 Esmart 桌面都在上限之内
  PcSet(&Pc, 0, 0, 480, 270, 0, 0, 1920, 1080);
  PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
  Planes[0].SrcRight = 480;
  Planes[0].SrcBottom = 270;
  Planes[0].DstRight = 480;
  Planes[0].DstBottom = 270;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u, "folded cluster2 desktop at 4x: ok");
  In.Pool = &Pool0;
  Planes[0].Window = Pool0.Desktop.Win;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u, "folded esmart2 desktop at 4x: ok");
  // 合成后参数本身不能折算时，在逐平面之前整次拒绝，取值来自判定
  Pc.Flags = 1u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_POST_COMP, 1u,
                 "post composition flips cannot be folded: the windows have no whole-frame mirror",
                 "post composition with a vertical flip");
  Check(Out.HasAttr == 0u && Out.Folded == 1u, "the flip rejection names no plane");
  PcSet(&Pc, 0, 0, 400, 270, 0, 0, 1604, 1080);
  In.PostFlip = 0u;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 0u, RKG_DISP_MPO_F_POST_COMP, 4010u,
                 "post composition stretch (1/1000) above the reported MaxStretchFactor 4.0",
                 "4.01x is rejected by the judge before the unfolded-flip rule");
  In.PostFlip = 1u;

  // ---- 5. 叠加平面：折算后的目标矩形交给翻页的同一张写表试算，合并倍率按窗口类别判 ----
  PcSet(&Pc, 0, 0, 480, 270, 0, 0, 1920, 1080);
  In.PlaneCount = 2u;
  In.Pool = &PoolP1Cl;
  PlaneDefault(&Planes[0], 0u, PoolP1Cl.Desktop.Win);
  Planes[0].SrcRight = 480;
  Planes[0].SrcBottom = 270;
  Planes[0].DstRight = 480;
  Planes[0].DstBottom = 270;
  PlaneDefault(&Planes[1], 1u, PoolP1Cl.Overlay.Win);
  Planes[1].Format = RKG_DISP_MPO_FMT_A8B8G8R8;
  Planes[1].Blend = RKG_DISP_MPO_BLEND_ALPHA;
  Planes[1].SrcRight = 100;
  Planes[1].SrcBottom = 50;
  Planes[1].DstRight = 200;
  Planes[1].DstBottom = 100;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
        "esmart0 overlay 2x inside S, post composition 4x: merged 8x within the esmart limit, %u plane(s)", Out.Planes);
  In.Pool = &PoolBoth;
  Planes[0].Window = PoolBoth.Desktop.Win;
  Planes[1].Window = PoolBoth.Overlay.Win;
  Planes[1].Format = RKG_DISP_FMT_A8R8G8B8;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 8000u, "the same overlay on cluster3: merged 8x exceeds the cluster 4x");
  Check(Out.Folded == 1u && Out.Attr.DstRight == 800 && Out.Attr.DstBottom == 400,
        "the cluster3 rejection carries the folded dst 0,0,800,400 (got %d,%d)", Out.Attr.DstRight,
        Out.Attr.DstBottom);
  // 平面越出 S：下边 280 > 270
  In.Pool = &PoolP1Cl;
  Planes[0].Window = PoolP1Cl.Desktop.Win;
  Planes[1].Window = PoolP1Cl.Overlay.Win;
  Planes[1].Format = RKG_DISP_MPO_FMT_A8B8G8R8;
  Planes[1].DstLeft = 400;
  Planes[1].DstTop = 180;
  Planes[1].DstRight = 480;
  Planes[1].DstBottom = 280;
  RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_DST_BOTTOM, 280u,
                 "the plane destination is outside the post composition source rectangle", "overlay past the bottom of S");
  // SDK 的居中示例：平移、不缩放；叠加平面自身 2 倍
  PcSet(&Pc, 0, 0, 1024, 768, 448, 156, 1472, 924);
  PlaneDefault(&Planes[0], 0u, PoolP1Cl.Desktop.Win);
  Planes[0].SrcRight = 1024;
  Planes[0].SrcBottom = 768;
  Planes[0].DstRight = 1024;
  Planes[0].DstBottom = 768;
  Planes[1].SrcRight = 100;
  Planes[1].SrcBottom = 100;
  Planes[1].DstLeft = 100;
  Planes[1].DstTop = 100;
  Planes[1].DstRight = 300;
  Planes[1].DstBottom = 300;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "sdk centered example with a 2x esmart0 overlay: ok");
  // 平面全关着：与没有合成后参数时一样按关平面处理
  Planes[0].Enabled = 0u;
  Planes[1].Enabled = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OFF, "all planes off with a post composition: off");

  // ---- 6. 分组核对：合成后参数只交给所属的组，PostFlip 交给每一组 ----
  {
    RKG_DISP_MPO_PLANE_IN         GP[2][1];
    RKG_DISP_MPO_CHECK3_GROUP_IN  Gs[2];
    RKG_DISP_MPO_CHECK3_GROUPS_IN GIn;
    uint32_t                      GL[2][1];

    memset(&GIn, 0, sizeof(GIn));
    memset(Gs, 0, sizeof(Gs));
    PlaneDefault(&GP[0][0], 0u, PoolP1Cl.Desktop.Win);
    PlaneDefault(&GP[1][0], 0u, PoolBoth.Desktop.Win);
    GP[1][0].SrcRight = 1280;
    GP[1][0].SrcBottom = 720;
    GP[1][0].DstRight = 1280;
    GP[1][0].DstBottom = 720;
    PcSet(&Pc, 0, 0, 1280, 720, 0, 0, 1920, 1080);
    GL[0][0] = 0u;
    GL[1][0] = 1u;
    Gs[0].Source = 0u;
    Gs[0].ModeWidth = 1920u;
    Gs[0].ModeHeight = 1080u;
    Gs[0].PlaneCount = 1u;
    Gs[0].Planes = GP[0];
    Gs[0].Global = GL[0];
    Gs[0].Pool = &PoolP1Cl;
    Gs[1] = Gs[0];
    Gs[1].Source = 1u;
    Gs[1].Planes = GP[1];
    Gs[1].Global = GL[1];
    Gs[1].Pool = &PoolBoth;
    Gs[1].Post = &Pc;
    GIn.GroupCount = 2u;
    GIn.Groups = Gs;
    GIn.PostFlip = 1u;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
          "two sources, source 1 with a 1.5x post composition, folded flip: ok, %u plane(s)", Out.Planes);
    GIn.PostFlip = 0u;
    RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    CheckGroupReject(&Out, 1u, 1u, RKG_DISP_MPO_F_POST_COMP, 1500u,
                     "the same call while the flip writes unfolded planes: source 1, global plane 1");
    Gs[1].Post = NULL;
    R = RkgDispCalcMpoCheck3Groups(&GIn, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u,
          "source 1 without its post composition: its layer 0 crop 1280x720 onto 1280x720 stands on its own "
          "(layer 0 may scan part of the allocation), ok, %u plane(s)", Out.Planes);
  }

  // ---- 6b. 合成后参数的源号边界：源 2（DP）没有叠加平面，不写 PostIn/PostHas ----
  {
    RKG_DISP_MPO_POSTCOMP_IN Bp;

    PcSet(&Bp, 0, 0, 960, 540, 0, 0, 1920, 1080);
    memset(&In, 0, sizeof(In));
    In.Source = RKG_DISP_MPO_SRC_COUNT - 1u;
    In.ModeWidth = 1920u;
    In.ModeHeight = 1080u;
    In.PlaneCount = 1u;
    In.Planes = Planes;
    In.Pool = &PoolBoth;
    In.Post = &Bp;
    In.PostFlip = 1u;
    PlaneDefault(&Planes[0], 0u, PoolBoth.Desktop.Win);
    Planes[0].SrcRight = 960;
    Planes[0].SrcBottom = 540;
    Planes[0].DstRight = 960;
    Planes[0].DstBottom = 540;
    R = RkgDispCalcMpoCheck3(&In, &Out);
    Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 1u && Out.Folded == 1u,
          "VidPnSourceId %u (the last source with a post composition): folded, %u plane(s)", In.Source, Out.Planes);
    In.Source = RKG_DISP_MPO_SRC_COUNT;
    R = RkgDispCalcMpoCheck3(&In, &Out);
    CheckReject(&Out, 0u, RKG_DISP_MPO_F_SOURCE, RKG_DISP_MPO_SRC_COUNT,
                "VidPnSourceId 2 with a post composition: rejected");
    Check(Out.Folded == 0u && Out.Planes == 0u,
          "VidPnSourceId 2: the post composition is not folded and no plane is counted");
  }

  // ---- 7. 翻页的合成后参数变化行（RkgDispCalcMpoFlipPostDue） ----
  // 开发板实测：第 3 版翻页的原始参数行一直是 "post composition none"（指针为空，按全 0 记），见开发板判据第 1 条。
  {
    RKG_DISP_MPO_POSTCOMP_IN None;
    RKG_DISP_MPO_POSTCOMP_IN Last;

    memset(&None, 0, sizeof(None));
    Last = None;
    Check(RkgDispCalcMpoFlipPostDue(&Last, &None, 0u) == 0u, "flip post composition none after none (board): no line");
    PcSet(&Pc, 0, 0, 1280, 720, 0, 0, 1920, 1080);
    Pc.ModeWidth = 0u;
    Pc.ModeHeight = 0u;
    Check(RkgDispCalcMpoFlipPostDue(&Last, &Pc, 0u) == 1u, "none -> 1280x720 onto 0,0,1920,1080: a line");
    Last = Pc;
    Check(RkgDispCalcMpoFlipPostDue(&Last, &Pc, 1u) == 0u, "the same value again: no line");
    Pc.ModeWidth = 1920u;
    Check(RkgDispCalcMpoFlipPostDue(&Last, &Pc, 1u) == 0u, "only the mode differs: no line (the mode is not compared)");
    Pc.Rotation = 0u;
    Check(RkgDispCalcMpoFlipPostDue(&Last, &Pc, 1u) == 1u, "rotation 1 -> 0: a line");
    Check(RkgDispCalcMpoFlipPostDue(&Last, &None, 1u) == 1u, "back to none: a line");
    Check(RkgDispCalcMpoFlipPostDue(&Last, &None, RKG_DISP_MPO_FLIP_POST_LINES - 1u) == 1u &&
              RkgDispCalcMpoFlipPostDue(&Last, &None, RKG_DISP_MPO_FLIP_POST_LINES) == 0u,
          "a change with %u lines written: a line; with %u: none (the per-source limit)",
          RKG_DISP_MPO_FLIP_POST_LINES - 1u, RKG_DISP_MPO_FLIP_POST_LINES);
    Check(RkgDispCalcMpoFlipPostDue(NULL, &None, 0u) == 0u && RkgDispCalcMpoFlipPostDue(&Last, NULL, 0u) == 0u,
          "no input: no line");
  }
}

// =====================================================================================================================
// DSP-MPO-YUV assign：叠加窗口的分派（层 1、层 2 落在池里的哪个叠加窗口）
// =====================================================================================================================
// 池取自状态 A 的两张布局：第一个口 CLUSTER2 桌面（上窗口 CLUSTER3、下窗口 ESMART2）、第二个口 CLUSTER1 桌面
// （只有一个叠加窗口 ESMART0），以及缺省的 ESMART2 / ESMART0 桌面布局（叠加窗口全在 Cluster 上）。
static void
M32Pool (uint32_t Port, uint32_t LayerSel, uint32_t DeskWin, uint32_t DeskCluster, RKG_DISP_MPO_POOL *Pool)
{
  RKG_DISP_MPO_POOL_IN In;

  memset(&In, 0, sizeof(In));
  In.LayerSel = LayerSel;
  In.PortSel = MPO_PS_A;
  In.Port = Port;
  In.Mpo = 1u;
  In.DeskCluster = DeskCluster;
  In.DeskWin = DeskWin;
  (void)RkgDispCalcMpoPool(&In, Pool);
}

// 一层的状态、需要、上一次所在的窗口与它的有效位（1 = 上一次所在的窗口有效，编号可以是 CLUSTER0）。
void
M32LayerOn (RKG_DISP_MPO_ASSIGN_IN *In, uint32_t Layer, uint32_t State, uint32_t Need, uint32_t WasWin,
            uint32_t WasOn)
{
  In->Layer[Layer - 1u].State = State;
  In->Layer[Layer - 1u].Need = Need;
  In->Layer[Layer - 1u].WasWin = WasWin;
  In->Layer[Layer - 1u].WasOn = WasOn;
}

// 一层的状态、需要与上一次所在的窗口：WasWin 非 0 就是有窗口（CLUSTER0 的用例走 M32LayerOn）。
static void
M32Layer (RKG_DISP_MPO_ASSIGN_IN *In, uint32_t Layer, uint32_t State, uint32_t Need, uint32_t WasWin)
{
  M32LayerOn(In, Layer, State, Need, WasWin, (WasWin != 0u) ? 1u : 0u);
}


// 一层开着时分到哪个窗口，且没有要关的窗口。
static void
M32One (const RKG_DISP_MPO_POOL *Pool, uint32_t Layer, uint32_t Need, uint32_t Win, const char *What)
{
  RKG_DISP_MPO_ASSIGN_IN In;
  RKG_DISP_MPO_ASSIGN    As;
  uint32_t               R;

  memset(&In, 0, sizeof(In));
  In.Pool = Pool;
  M32Layer(&In, Layer, RKG_DISP_MPO_AS_ON, Need, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[Layer - 1u] == Win && As.Close[0] == 0u && As.Close[1] == 0u &&
            As.Why[0] == '\0',
        "%s: layer %u -> %s, nothing to close (got result %u, window %s, close %s)", What, Layer,
        RkgDispCalcMpoWinLabel(Win), R, RkgDispCalcMpoWinLabel(As.Win[Layer - 1u]),
        RkgDispCalcMpoWinLabel(As.Close[0]));
}

// 一层开着而合需要的窗口没有：字段、取值与原因串。
static void
M32Reject (const RKG_DISP_MPO_POOL *Pool, uint32_t Layer, uint32_t Need, uint32_t Value, const char *Why,
           const char *What)
{
  RKG_DISP_MPO_ASSIGN_IN In;
  RKG_DISP_MPO_ASSIGN    As;
  uint32_t               R;

  memset(&In, 0, sizeof(In));
  In.Pool = Pool;
  M32Layer(&In, Layer, RKG_DISP_MPO_AS_ON, Need, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_WINDOW && As.Layer == Layer && As.Field == RKG_DISP_MPO_F_WINDOW &&
            As.Value == Value && strcmp(As.Why, Why) == 0,
        "%s: rejected at layer %u, field %s, value %s, reason \"%s\" (got result %u, layer %u, value %u, \"%s\")", What,
        Layer, RkgDispCalcMpoFieldName(As.Field), RkgDispCalcMpoWinLabel(Value), Why, R, As.Layer, As.Value, As.Why);
}

void
TestMpoAssign (void)
{
  RKG_DISP_MPO_POOL        P0Cl2;      // 第一个口 CLUSTER2 桌面：上 CLUSTER3、下 ESMART2
  RKG_DISP_MPO_POOL        P1Cl1;      // 第二个口 CLUSTER1 桌面：只有 ESMART0
  RKG_DISP_MPO_POOL        P0Es;       // 第一个口缺省 ESMART2 桌面：CLUSTER3 + CLUSTER2
  RKG_DISP_MPO_POOL        P1Es;       // 第二个口缺省 ESMART0 桌面：CLUSTER1
  RKG_DISP_MPO_ASSIGN_IN   In;
  RKG_DISP_MPO_ASSIGN      As;
  uint32_t                 R;

  Section("DSP-MPO-YUV assign");

  M32Pool(RKG_DISP_PORT0, MPO_LS_P0_CL2, RKG_DISP_WIN_CLUSTER2, 0u, &P0Cl2);
  M32Pool(RKG_DISP_PORT1, MPO_LS_P1_CL1, RKG_DISP_WIN_CLUSTER1, 0u, &P1Cl1);
  M32Pool(RKG_DISP_PORT0, MPO_LS_A, 0u, 0u, &P0Es);
  M32Pool(RKG_DISP_PORT1, MPO_LS_A, 0u, 0u, &P1Es);
  Check(P0Cl2.Planes == 3u && P0Cl2.Overlay.Win == RKG_DISP_WIN_CLUSTER3 &&
            P0Cl2.Overlay2.Win == RKG_DISP_WIN_ESMART2,
        "port 0 cluster2 desktop: upper %s, lower %s", RkgDispCalcMpoWinLabel(P0Cl2.Overlay.Win),
        RkgDispCalcMpoWinLabel(P0Cl2.Overlay2.Win));
  Check(P1Cl1.Planes == 2u && P1Cl1.Overlay.Win == RKG_DISP_WIN_ESMART0 && P1Cl1.Overlay2.Win == 0u,
        "port 1 cluster1 desktop: the only overlay window is %s", RkgDispCalcMpoWinLabel(P1Cl1.Overlay.Win));

  // ---- 第一个口 CLUSTER2 桌面：单层按需要取窗口 ----
  M32One(&P0Cl2, 1u, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_CLUSTER3, "single layer 1 linear rgb");
  M32One(&P0Cl2, 1u, RKG_DISP_MPO_NEED_ESMART, RKG_DISP_WIN_ESMART2, "single layer 1 nv12");
  M32One(&P0Cl2, 1u, RKG_DISP_MPO_NEED_CLUSTER, RKG_DISP_WIN_CLUSTER3, "single layer 1 afbc");
  M32One(&P0Cl2, 2u, RKG_DISP_MPO_NEED_ESMART, RKG_DISP_WIN_ESMART2, "single layer 2 nv12");
  M32One(&P0Cl2, 2u, RKG_DISP_MPO_NEED_CLUSTER, RKG_DISP_WIN_CLUSTER3, "single layer 2 afbc");
  M32One(&P0Cl2, 2u, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_ESMART2, "single layer 2 linear rgb");

  // ---- 两层：层 1 上窗口、层 2 下窗口；不合窗口类别时拒 ----
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_CLUSTER3 && As.Win[1] == RKG_DISP_WIN_ESMART2,
        "two linear rgb layers: layer 1 -> %s, layer 2 -> %s", RkgDispCalcMpoWinLabel(As.Win[0]),
        RkgDispCalcMpoWinLabel(As.Win[1]));
  // 两层都按层号对应的窗口，分到的池项跟着窗口：层 2 查到 ESMART2 的槽与混合器
  Check(As.Item[0].Win == RKG_DISP_WIN_CLUSTER3 && As.Item[1].Win == RKG_DISP_WIN_ESMART2 &&
            As.Item[1].Slot == P0Cl2.Overlay2.Slot && As.Item[1].MixerOff == P0Cl2.Overlay2.MixerOff,
        "two layers: the pool item of layer 2 is the lower window (slot %u, mixer 0x%03X)", As.Item[1].Slot,
        As.Item[1].MixerOff);

  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ESMART, 0u);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_WINDOW && As.Layer == 1u && As.Field == RKG_DISP_MPO_F_WINDOW &&
            As.Value == RKG_DISP_WIN_CLUSTER3 &&
            strcmp(As.Why, "a yuv plane needs an esmart window") == 0,
        "layer 1 nv12 with layer 2 rgb: rejected at layer 1, value %s, reason \"%s\"",
        RkgDispCalcMpoWinLabel(As.Value), As.Why);

  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ESMART, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_CLUSTER3 && As.Win[1] == RKG_DISP_WIN_ESMART2,
        "layer 1 rgb with layer 2 nv12: layer 1 -> %s, layer 2 -> %s", RkgDispCalcMpoWinLabel(As.Win[0]),
        RkgDispCalcMpoWinLabel(As.Win[1]));

  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_CLUSTER, 0u);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ESMART, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_CLUSTER3 && As.Win[1] == RKG_DISP_WIN_ESMART2,
        "layer 1 afbc with layer 2 nv12: layer 1 -> %s, layer 2 -> %s", RkgDispCalcMpoWinLabel(As.Win[0]),
        RkgDispCalcMpoWinLabel(As.Win[1]));

  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ESMART, 0u);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_CLUSTER, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_WINDOW && As.Layer == 1u &&
            strcmp(As.Why, "a yuv plane needs an esmart window") == 0,
        "layer 1 nv12 with layer 2 afbc: rejected at layer 1, reason \"%s\"", As.Why);

  // ---- 带上一次的状态（翻页才有） ----
  // 没列出而开着的层 1 在 ESMART2，这一笔列出层 2：层 1 该在 CLUSTER3，整次拒
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_OPEN, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_ESMART2);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_ORDER && As.Layer == 1u && As.Value == RKG_DISP_WIN_CLUSTER3 &&
            strcmp(As.Why, "layer 1 is not in this call and sits on ESMART2; the layer order needs it on CLUSTER3") == 0,
        "layer 1 open on esmart2, layer 2 listed: rejected, reason \"%s\"", As.Why);

  // 层 1 上一次在 ESMART2、这次列出而关着，同时列出层 2：层 2 分到 ESMART2（直接改写），没有要关的窗口
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_OFF, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_ESMART2);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[1] == RKG_DISP_WIN_ESMART2 && As.Close[0] == 0u && As.Close[1] == 0u,
        "layer 1 off on esmart2, layer 2 listed: layer 2 -> %s, nothing to close",
        RkgDispCalcMpoWinLabel(As.Win[1]));

  // 层 1 上一次在 CLUSTER3，这次列出 NV12：分到 ESMART2，CLUSTER3 要关
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ESMART, RKG_DISP_WIN_CLUSTER3);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_ESMART2 && As.Close[0] == RKG_DISP_WIN_CLUSTER3,
        "layer 1 rgb on cluster3, now nv12: window %s, close %s", RkgDispCalcMpoWinLabel(As.Win[0]),
        RkgDispCalcMpoWinLabel(As.Close[0]));

  // 层 1 上一次在 ESMART2，这次列出 RGB：回到缺省窗口 CLUSTER3，ESMART2 要关
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_ESMART2);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_CLUSTER3 && As.Close[0] == RKG_DISP_WIN_ESMART2,
        "layer 1 nv12 on esmart2, now rgb: window %s, close %s", RkgDispCalcMpoWinLabel(As.Win[0]),
        RkgDispCalcMpoWinLabel(As.Close[0]));

  // 层 1 AFBC 在 CLUSTER3、这次没列出，列出层 2 NV12：层 1 不动，层 2 取 ESMART2，没有要关的窗口。
  // 没列出而开着的层也给出它所在的窗口与池项：层 1 仍在 CLUSTER3，池项是上窗口
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_OPEN, RKG_DISP_MPO_NEED_CLUSTER, RKG_DISP_WIN_CLUSTER3);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ESMART, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_CLUSTER3 && As.Item[0].Win == RKG_DISP_WIN_CLUSTER3 &&
            As.Win[1] == RKG_DISP_WIN_ESMART2 && As.Close[0] == 0u,
        "layer 1 afbc open on cluster3, layer 2 nv12 listed: layer 1 -> %s, layer 2 -> %s, nothing to close",
        RkgDispCalcMpoWinLabel(As.Win[0]), RkgDispCalcMpoWinLabel(As.Win[1]));

  // 只有层 1、它没列出而开在 ESMART2：分派报它仍在 ESMART2，池项是下窗口
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Cl2;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_OPEN, RKG_DISP_MPO_NEED_ESMART, RKG_DISP_WIN_ESMART2);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_ESMART2 && As.Item[0].Win == RKG_DISP_WIN_ESMART2 &&
            As.Item[0].Slot == P0Cl2.Overlay2.Slot && As.Close[0] == 0u,
        "layer 1 nv12 open on esmart2, no other layer: window %s, nothing to close",
        RkgDispCalcMpoWinLabel(As.Win[0]));

  // ---- 第二个口 CLUSTER1 桌面：只有一个叠加窗口 ----
  M32One(&P1Cl1, 1u, RKG_DISP_MPO_NEED_ESMART, RKG_DISP_WIN_ESMART0, "port 1 single layer 1 nv12");
  M32Reject(&P1Cl1, 1u, RKG_DISP_MPO_NEED_CLUSTER, RKG_DISP_WIN_ESMART0,
            "an afbc plane needs a cluster window", "port 1 single layer 1 afbc");
  M32One(&P1Cl1, 1u, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_ESMART0, "port 1 single layer 1 linear rgb");

  // ---- 缺省的两种 ESMART 桌面布局：叠加窗口全在 Cluster 上 ----
  M32Reject(&P0Es, 1u, RKG_DISP_MPO_NEED_ESMART, RKG_DISP_WIN_CLUSTER3,
            "a yuv plane needs an esmart window", "port 0 esmart2 desktop, single layer 1 nv12");
  M32One(&P0Es, 1u, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_CLUSTER3, "port 0 esmart2 desktop, single layer 1 rgb");
  M32One(&P0Es, 2u, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_CLUSTER2, "port 0 esmart2 desktop, single layer 2 rgb");
  memset(&In, 0, sizeof(In));
  In.Pool = &P0Es;
  M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  M32Layer(&In, 2u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
  R = RkgDispCalcMpoAssign(&In, &As);
  Check(R == RKG_DISP_MPO_AS_OK && As.Win[0] == RKG_DISP_WIN_CLUSTER3 && As.Win[1] == RKG_DISP_WIN_CLUSTER2,
        "port 0 esmart2 desktop, two rgb layers: %s + %s (the same as the fixed layer order)",
        RkgDispCalcMpoWinLabel(As.Win[0]), RkgDispCalcMpoWinLabel(As.Win[1]));
  M32Reject(&P1Es, 1u, RKG_DISP_MPO_NEED_ESMART, RKG_DISP_WIN_CLUSTER1,
            "a yuv plane needs an esmart window", "port 1 esmart0 desktop, single layer 1 nv12");
  M32One(&P1Es, 1u, RKG_DISP_MPO_NEED_ANY, RKG_DISP_WIN_CLUSTER1, "port 1 esmart0 desktop, single layer 1 rgb");

  // ---- 池里没有叠加窗口、入参为空 ----
  {
    RKG_DISP_MPO_POOL Off;

    memset(&Off, 0, sizeof(Off));
    memset(&In, 0, sizeof(In));
    In.Pool = &Off;
    M32Layer(&In, 1u, RKG_DISP_MPO_AS_ON, RKG_DISP_MPO_NEED_ANY, 0u);
    R = RkgDispCalcMpoAssign(&In, &As);
    Check(R == RKG_DISP_MPO_AS_WINDOW && As.Value == 0u, "a pool without overlay windows: rejected (%u)", R);
  }
  Check(RkgDispCalcMpoAssign(NULL, &As) == RKG_DISP_MPO_AS_PARAM &&
            RkgDispCalcMpoAssign(&In, NULL) == RKG_DISP_MPO_AS_PARAM,
        "a null input or output: rejected without a crash");

  // ---- 分派拒绝经核对交出的原因串 ----
  // 开发板实测的一次核对（第二个口 CLUSTER1 桌面，源 0）：单平面、层 1、格式 21、AFBC、分配 1920x1080、
  // src 0,0,1920,1080 dst 0,0,1920,1080、旋转 1、StretchQuality 2、ColorSpaceType 0、SDRWhiteLevel 0、Blend 0、
  // Flags 0。叠加窗口只有 ESMART0，拒。原因串要留在结果结构里：分派结果是核对函数的局部变量，原先结果里的
  // 指针指向它，返回后读到的是栈上的残留（开发板日志的行尾是乱码）；分组核对再按值拷贝一次，原因串也要跟着走。
  {
    RKG_DISP_MPO_PLANE_IN         Bp[1];
    RKG_DISP_MPO_CHECK3_IN        Ci;
    RKG_DISP_MPO_CHECK3           Co;
    RKG_DISP_MPO_CHECK3_GROUP_IN  Bg[1];
    RKG_DISP_MPO_CHECK3_GROUPS_IN BgIn;
    RKG_DISP_MPO_CHECK3           Go;
    uint32_t                      Cr;

    PlaneDefault(&Bp[0], 1u, P1Cl1.Overlay.Win);
    Bp[0].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
    Bp[0].Pitch = 7680u;                         // AFBC 行距 = 超块列数 120 × 64 字节
    Bp[0].StretchQuality = RKG_DISP_MPO_SQ_HIGH;
    memset(&Ci, 0, sizeof(Ci));
    Ci.Source = 0u;
    Ci.ModeWidth = 1920u;
    Ci.ModeHeight = 1080u;
    Ci.PlaneCount = 1u;
    Ci.Planes = Bp;
    Ci.Pool = &P1Cl1;
    Cr = RkgDispCalcMpoCheck3(&Ci, &Co);
    Check(Cr == RKG_DISP_MPO_CHK_REJECT && Co.Field == RKG_DISP_MPO_F_WINDOW && Co.Value == RKG_DISP_WIN_ESMART0 &&
              Co.Why == NULL && strcmp(Co.WhyText, "an afbc plane needs a cluster window") == 0,
          "board check, port 1 single layer 1 afbc: rejected, field %s, value %s, reason \"%s\" kept in the result",
          RkgDispCalcMpoFieldName(Co.Field), RkgDispCalcMpoWinLabel(Co.Value), Co.WhyText);
    memset(Bg, 0, sizeof(Bg));
    memset(&BgIn, 0, sizeof(BgIn));
    Bg[0].Source = 0u;
    Bg[0].ModeWidth = 1920u;
    Bg[0].ModeHeight = 1080u;
    Bg[0].PlaneCount = 1u;
    Bg[0].Planes = Bp;
    Bg[0].Pool = &P1Cl1;
    BgIn.GroupCount = 1u;
    BgIn.Groups = Bg;
    Cr = RkgDispCalcMpoCheck3Groups(&BgIn, &Go);
    Check(Cr == RKG_DISP_MPO_CHK_REJECT && Go.Source == 0u && Go.Why == NULL &&
              strcmp(Go.WhyText, "an afbc plane needs a cluster window") == 0,
          "board check through the grouped check: reason \"%s\" survives the copy", Go.WhyText);
    // 同一个平面换成线性 RGB：落到 ESMART0，放行，原因串为空
    Bp[0].Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
    Cr = RkgDispCalcMpoCheck3(&Ci, &Co);
    Check(Cr == RKG_DISP_MPO_CHK_OK && Co.WhyText[0] == '\0',
          "board check with a linear buffer: accepted, no reason text (result %u)", Cr);
  }

  // ---- 平面的窗口类别 ----
  Check(RkgDispCalcMpoPlaneNeed(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR) == RKG_DISP_MPO_NEED_ESMART &&
            RkgDispCalcMpoPlaneNeed(RKG_DISP_MPO_FMT_YUY2, RKG_DISP_MPO_LAYOUT_LINEAR) == RKG_DISP_MPO_NEED_ESMART &&
            RkgDispCalcMpoPlaneNeed(RKG_DISP_MPO_FMT_A8B8G8R8, RKG_DISP_MPO_LAYOUT_AFBC) == RKG_DISP_MPO_NEED_CLUSTER &&
            RkgDispCalcMpoPlaneNeed(RKG_DISP_FMT_A8R8G8B8, RKG_DISP_MPO_LAYOUT_LINEAR) == RKG_DISP_MPO_NEED_ANY,
        "plane needs: nv12/yuy2 esmart, afbc cluster, linear rgb any");
}

// =====================================================================================================================
// DSP-MPO-CHECK layer window：日志里一个平面写的窗口（RkgDispCalcMpoLayerWindow）
// =====================================================================================================================
// 核对的放行行与拒绝的取证行都按它写平面分到的窗口。输入取开发板实测的两张池：第一个口 CLUSTER2 桌面（叠加窗口
// CLUSTER3、ESMART2）、第二个口 CLUSTER1 桌面（只有一个叠加窗口 ESMART0，池 2 个平面），以及那一次被拒的平面
// （第二个口、层 1、格式 21、布局 1（AFBC）、分配 1920x1080、src 与 dst 0,0,1920,1080）。分派结果与核对、翻页
// 写硬件用的是同一个函数，日志因此与真正写下去的窗口一致。
void
TestMpoLayerWindow (void)
{
  RKG_DISP_MPO_POOL     P1Cl1;
  RKG_DISP_MPO_POOL     P0Cl2;
  RKG_DISP_MPO_ASSIGN   Asg;
  RKG_DISP_MPO_PLANE_IN Pl[2];
  uint32_t              R;

  Section("DSP-MPO-CHECK layer window");

  // 布局常量在内核侧两处各一份（纯头 dispout_mpo.h 与 dispout_calc.h），dispout_mpo.c 的编译期断言在主机上同样核一遍
  Check(RKG_DISP_MPO_LAYOUT_LINEAR == RKG_DISP_LAYOUT_LINEAR && RKG_DISP_MPO_LAYOUT_AFBC == RKG_DISP_LAYOUT_AFBC,
        "layout constants: linear %u/afbc %u, the same in dispout_mpo.h and dispout_calc.h", RKG_DISP_MPO_LAYOUT_LINEAR,
        RKG_DISP_MPO_LAYOUT_AFBC);

  // ---- 第二个口：桌面 CLUSTER1、一个叠加窗口 ESMART0 ----
  M32Pool(RKG_DISP_PORT1, MPO_LS_P1_CL1, RKG_DISP_WIN_CLUSTER1, 0u, &P1Cl1);
  Check(P1Cl1.Planes == 2u && P1Cl1.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && P1Cl1.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "board port 1 pool: %u planes, desktop cluster1, overlay esmart0", P1Cl1.Planes);
  memset(Pl, 0, sizeof(Pl));
  PlaneDefault(&Pl[0], 0u, P1Cl1.Desktop.Win);
  PlaneDefault(&Pl[1], 1u, P1Cl1.Overlay.Win);
  R = RkgDispCalcMpoAssignPlanes(&P1Cl1, Pl, 2u, &Asg);
  Check(R == RKG_DISP_MPO_AS_OK && Asg.Win[0] == RKG_DISP_WIN_ESMART0,
        "board port 1 planes (layer 0 + linear layer 1): layer 1 goes to %s (result %u)",
        RkgDispCalcMpoWinLabel(Asg.Win[0]), R);
  Check(RkgDispCalcMpoLayerWindow(0u, P1Cl1.Desktop.Win, &Asg) == RKG_DISP_WIN_CLUSTER1,
        "layer 0: the desktop window %s", RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER1));
  Check(RkgDispCalcMpoLayerWindow(1u, P1Cl1.Desktop.Win, &Asg) == RKG_DISP_WIN_ESMART0,
        "layer 1: the window of the assignment %s", RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART0));
  Check(RkgDispCalcMpoLayerWindow(2u, P1Cl1.Desktop.Win, &Asg) == 0u,
        "layer 2 on a two-plane pool: no window (0), the reject line reports the window it judged");
  Check(RkgDispCalcMpoLayerWindow(3u, P1Cl1.Desktop.Win, &Asg) == 0u,
        "layer 3 is beyond the two overlay layers: no window");

  // 同一个平面换成 AFBC（开发板那一次被拒的取值）：分派拒绝，没有窗口可分，取证行写 none 并由拒绝行给出 ESMART0
  Pl[1].Layout = RKG_DISP_MPO_LAYOUT_AFBC;
  R = RkgDispCalcMpoAssignPlanes(&P1Cl1, Pl, 2u, &Asg);
  Check(R == RKG_DISP_MPO_AS_WINDOW && Asg.Value == RKG_DISP_WIN_ESMART0 &&
            RkgDispCalcMpoLayerWindow(1u, P1Cl1.Desktop.Win, &Asg) == 0u,
        "board port 1, layer 1 afbc: the assignment refuses (result %u, window %s), the per-plane line writes none",
        R, RkgDispCalcMpoWinLabel(Asg.Value));

  // ---- 第一个口：桌面 CLUSTER2、两个叠加窗口 CLUSTER3 与 ESMART2 ----
  M32Pool(RKG_DISP_PORT0, MPO_LS_P0_CL2, RKG_DISP_WIN_CLUSTER2, 0u, &P0Cl2);
  memset(Pl, 0, sizeof(Pl));
  PlaneDefault(&Pl[0], 0u, P0Cl2.Desktop.Win);
  PlaneDefault(&Pl[1], 1u, P0Cl2.Overlay.Win);
  R = RkgDispCalcMpoAssignPlanes(&P0Cl2, Pl, 2u, &Asg);
  Check(R == RKG_DISP_MPO_AS_OK && RkgDispCalcMpoLayerWindow(1u, P0Cl2.Desktop.Win, &Asg) == RKG_DISP_WIN_CLUSTER3,
        "board port 0 (desktop cluster2, overlays cluster3 + esmart2): layer 1 -> %s",
        RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER3));
  memset(Pl, 0, sizeof(Pl));
  PlaneDefault(&Pl[0], 0u, P0Cl2.Desktop.Win);
  PlaneDefault(&Pl[1], 2u, P0Cl2.Overlay2.Win);
  R = RkgDispCalcMpoAssignPlanes(&P0Cl2, Pl, 2u, &Asg);
  Check(R == RKG_DISP_MPO_AS_OK && RkgDispCalcMpoLayerWindow(2u, P0Cl2.Desktop.Win, &Asg) == RKG_DISP_WIN_ESMART2,
        "board port 0, layer 2 listed alone: %s", RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART2));

  // ---- 没有分派结果（池没算过、开关 0 或分派失败）：层 0 照写桌面窗口，叠加层写 none ----
  Check(RkgDispCalcMpoLayerWindow(0u, RKG_DISP_WIN_ESMART0, NULL) == RKG_DISP_WIN_ESMART0,
        "no assignment: layer 0 still writes the desktop window esmart0");
  Check(RkgDispCalcMpoLayerWindow(1u, RKG_DISP_WIN_ESMART0, NULL) == 0u,
        "no assignment: an overlay layer writes no window (none)");
}
