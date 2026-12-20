// hosttest_mpo.c：多平面叠加纯函数的主机自测——M1 图层池规划、M2/M3 能力与逐平面核对、M4 源到端口与 Mpo 档位、M5 叠加窗口写表、M6 图层池的启用与撤回、M7 两平面写清单、M8 关平面、M9 完成上报的平面项、M10 Cluster 窗口的写表、M11 CLUSTER2 桌面在第 6 步的两张全量写表。另在 M1/M6/M10 加 DeskCluster bit1 的用例（CLUSTER1 桌面、ESMART0 叠加）与读通道号表、桌面 MST 偏移的交叉核对。另在 M1～M3 加三种桌面窗口组合（都 Esmart、只第二个口 Cluster、两个都 Cluster）的池与能力、核对，在 M7/M8 加双叠加平面的写清单（层 1 用 Cluster 的 13 笔，另加一行缓冲半块笔）与按层关窗，在 M9 加三平面的完成项。另在 M3 加跨源的分组核对（一次调用两个源、组内序号到全局序号的换算，板上这次的输入）。M12 两个多平面 DDI 的计数归属与日志限频。M13 核对与翻页共用的层号归位（板上那次核对放行的两个平面、只提叠加层与倒序的翻页）、带叠加层的写清单与多平面翻页拒绝行、通过行的限频。M14 关叠加平面那一帧的完成上报：关窗盖掉一次还没确认的叠加翻页时补报它的编号，源 0 接端口 1 时按源找记录。M15 平面集合（开着的叠加层）与 500 ms 等待行的判据。M16 关层那一笔给关掉的平面带的编号：中断确认关窗时与同一笔的层 0 一起报出一次，之后不再报，源 0 接端口 1、源 1 接端口 0 两种接法。M22 Cluster 窗口的 AFBC 写表（20 笔）。M23 叠加平面按分配的布局选写表（AFBC 进 20 笔、Esmart 拒 AFBC、整张清单 40 笔）。M26 只提层 0 的翻页：层 0 的状态（隐藏、不透明、预乘 Alpha、没列时沿用）与桌面混合器四笔，本口没有开着的叠加层时不写。M28 目标 2 报出来时的混合槽划分（VP0 槽 0、VP1 槽 1～3、VP2 槽 4～7）与第二个口在新区间下的池、层序与背景延迟，以及两笔的立即生效写法与读回超时后丢掉记录。M34 翻页按分派写窗口、让出窗口时同一笔关掉、YUV 平面的色度地址。M38 日志里一个平面写的窗口（层 0 是桌面窗口、叠加层取分派结果），两张口的池取开发板实测。M40 池按哪两笔算：qai 的回答取"目标 2 不在已提交拓扑"的划分（低六位 0x3f），按现值算是开发板实测的旧读数 0x25f。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DSP-MPO
//
// 用驱动同一份 driver\dispout_mpo_calc.c、driver\dispout_calc.c 与 dispout_regs.h 在 x64 用户态编译运行，
// 核对每口的桌面窗口与叠加窗口表：槽、混合器偏移、总线、读通道号，以及不可用的原因；
// 另核对每源的能力（平面数、能力位、两个倍率位型）与第 3 版逐平面核对的放行与拒绝。
// 输入用开发板上的两组层序与归属读数（状态 A 与状态 B，出处见各节的注释），不是设想值；
// 另喂几种把槽或归属改坏的布局，核对接不上时回不可用并带原因。
// 用法：hosttest_mpo.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS" 或 "RESULT: FAIL (n)"；
// 退出码 = 失败条数。
// 编译（MSVC x64，见 test\run-disp.ps1）：cl /W4 /WX /utf-8 /I ..\driver hosttest_mpo.c ..\driver\dispout_mpo_calc.c
//   ..\driver\dispout_calc.c
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define RKG_DISP_CALC_PROTOTYPES     // 展开 dispout_calc.h 的原型段（dispout_calc.c 的原型只有那一份）
#include "dispout_regs.h"   // 窗口编号、端口号与槽区间的常量
#include "dispout_mpo.h"    // 池规划的入参、输出与原因码（纯头，不含内核头）
#include "dispout_calc.h"   // dispout_calc.c 的常量、结构与函数原型
#include "rk3588gpu_uapi.h" // 适配器私有信息的 hw.flags 六位（M40 按 qai.c 的应答重算回答行）

// ---- 检查与分节小计（骨架同 hosttest_disp.c） -----------------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
// 汇总表按 Section() 的先后存每节一行，main 末尾统一打印。节数要运行到最后才知道，编译期核对不了，所以在
// Section() 里核对：行数用完时记一条 FAIL（RESULT 随之为 FAIL）并提示加大 HT_SUMMARY_ROWS，不静默丢掉汇总行。
#define HT_SUMMARY_ROWS   64
static char        gSummary[HT_SUMMARY_ROWS][96];
static int         gSecCount;

static void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

static void
Section (const char *Name)
{
  if (gSecName != NULL) {
    if (gSecCount < HT_SUMMARY_ROWS) {
      snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-12s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
    } else {
      Check(0, "summary table full (%d rows), no summary row for section \"%s\": raise HT_SUMMARY_ROWS",
            HT_SUMMARY_ROWS, gSecName);
    }
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// =====================================================================================================================
// DSP-MPO-POOL pool：图层池规划
// =====================================================================================================================
// 两组层序与归属的开发板读数：
//   状态 A（Windows）：OVL_LAYER_SEL = 0x76543210、OVL_PORT_SEL = 0xa5a47738
//   状态 B（Armbian 会话）：OVL_LAYER_SEL = 0x75643120、OVL_PORT_SEL = 0xE4E47531
// 状态 A 下第二个口（VP1）占槽 0～3：CLUSTER0 在槽 0（归 VP0）、CLUSTER1 在槽 1、桌面 ESMART0 在槽 2、光标 ESMART1 在槽 3；
// 第一个口（VP2）占槽 4～7：CLUSTER2 在槽 4、CLUSTER3 在槽 5、桌面 ESMART2 在槽 6、光标 ESMART3 在槽 7。混合器按槽表算，
// 起始号分别是 0 与 4。层 0（桌面）在最上，叠加窗口按层号自上而下排在桌面之下；两张换桌面的布局的层序由换窗与绑定写定：
//   第一个口 CLUSTER2 桌面：槽 4 与槽 6 对调，OVL_LAYER_SEL = 0x74563210；
//   第二个口 CLUSTER1 桌面：槽 1 与槽 2 对调，OVL_LAYER_SEL = 0x76543120。
#define MPO_LS_A       0x76543210u
#define MPO_PS_A       0xa5a47738u
#define MPO_LS_P0_CL2  0x74563210u
#define MPO_LS_P1_CL1  0x76543120u
// CLUSTER0 归第二个口（目标 2 不在已提交拓扑）时的归属与两笔层序。由开发板实测的状态 A 的归属值按设计算出：只把
// OVL_PORT_SEL 的 cluster0_sel_port 字段（[17:16]）是 1（VP1），其余位与状态 A 相同；层序按第二个口的四格布局排定
// （`0x74563102` 与 `0x74563210` 的高 16 位是第一个口 CLUSTER2 桌面的格 `0x7456`，低 16 位是第二个口的格）。
#define MPO_PS_P1_CL0    0xa5a57738u   // CLUSTER0 归 VP1：VP0 没有槽（mux 8）、VP1 槽 0～3
#define MPO_PS_SPLIT     0xa5a47730u   // CLUSTER0 归 VP0、目标 2 在拓扑（VP0 槽 0、VP1 槽 1～3）
#define MPO_LS_P1_4SL    0x74563102u   // 第二个口 CLUSTER1 桌面：槽 0 ESMART0、槽 1 CLUSTER0、槽 2 CLUSTER1、槽 3 ESMART1
#define MPO_LS_P1_4SL_E0 0x74563210u   // 第二个口 ESMART0 桌面：槽 0 CLUSTER0、槽 1 CLUSTER1、槽 2 ESMART0、槽 3 ESMART1
                                       // （与 MPO_LS_P0_CL2 数值相同：两个口各占四格时那两笔说的是同一个值）
#define MPO_LS_P1_3SL    0x74563120u   // 目标 2 在拓扑（第二个口三格）：槽 0 CLUSTER0、槽 1 ESMART0、槽 2 CLUSTER1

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

static void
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
static void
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

static void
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

static void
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

// =====================================================================================================================
// DSP-MPO-CHECK check：第 3 版核对的逐平面判
// =====================================================================================================================
// 一个开着的 32 位 RGB 平面，几何按源模式 1920x1080 整面，其余字段取系统常见的缺省值。
static void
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
static void
CheckReject (const RKG_DISP_MPO_CHECK3 *Out, uint32_t Plane, uint32_t Field, uint32_t Value, const char *What)
{
  Check(Out->Result == RKG_DISP_MPO_CHK_REJECT && Out->Plane == Plane && Out->Field == Field &&
            Out->Value == Value,
        "%s: rejected at plane %u, field %s, value %u (got plane %u, field %s, value %u)", What, Plane,
        RkgDispCalcMpoFieldName(Field), Value, Out->Plane, RkgDispCalcMpoFieldName(Out->Field), Out->Value);
}

// 带原因串的拒绝：字段与取值之外，另看纯函数给的那句英文原因（日志接在行尾）。
static void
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

static void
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
static void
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

// =====================================================================================================================
// DSP-MPO-FLIP win：叠加窗口的写表
// =====================================================================================================================
// 输入按开发板实际收到的值：几何取第二个口 1920×1080 的桌面（行距 7680），地址取第 3 版翻页那一次的段 2、
// 0xdf409000，读通道号取 ESMART1 的 CTRL1 读数
// 0x000010C0（YRGB 0x0C、UV 0x01），
// 1:1 的 SCL_CTRL 取板上 EDK2 写的 0x44。
// 一组窗口一个 1:1 的基准，其余各组只改一个字段：2 倍放大、4 倍缩小、奇宽降采样、左上负坐标、右下越界。
static void
WinBase (RKG_DISP_MPO_WIN_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->Window = RKG_DISP_WIN_ESMART1;              // 第二个口的叠加窗口（0x1A00）
  In->Format = RKG_DISP_FMT_A8R8G8B8;             // 板上那一次翻页的格式 21
  In->YrgbId = 0x0Cu;                             // ESMART1 的板上读数
  In->UvId = 0x01u;
  In->Pitch = 7680u;                              // 1920 × 4 字节
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->SrcRight = 1920;
  In->SrcBottom = 1080;
  In->DstRight = 1920;
  In->DstBottom = 1080;
  In->Pa = 0xdf409000ull;                         // 段 2 的地址（分配首地址）
  In->BufW = 1920u;                               // 分配宽高：板上那一次翻页的分配就是整幅
  In->BufH = 1080u;
  In->Bus = 1u;                                   // ESMART1 在总线 1（读通道号表）
}

static void
TestMpoWin (void)
{
  RKG_DISP_MPO_WIN_IN    In;
  RKG_DISP_MPO_WIN_PLAN  Plan;
  RKG_DISP_WIN_WRITE     Mix[4];
  RKG_DISP_WIN_WRITE     Close[2];
  uint32_t               Bad;
  uint32_t               First;
  uint32_t               R;

  Section("DSP-MPO-FLIP win");

  // ---- 1:1：11 笔的偏移、掩码与值逐笔核对 ----
  WinBase(&In);
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.Writes == RKG_DISP_MPO_WIN_WRITES,
        "1:1 esmart1 1920x1080: ok, %u writes", Plan.Writes);
  Check(Plan.W[0].Off == 0x1A34u && Plan.W[1].Off == 0x1A30u && Plan.W[2].Off == 0x1A04u &&
            Plan.W[3].Off == 0x1A10u && Plan.W[4].Off == 0x1A1Cu && Plan.W[5].Off == 0x1A14u &&
            Plan.W[6].Off == 0x1A20u && Plan.W[7].Off == 0x1A24u && Plan.W[8].Off == 0x1A28u &&
            Plan.W[9].Off == 0x1A10u && Plan.W[10].Off == 0x1A00u && Plan.W[11].Off == 0x1A08u,
        "write order: scl_factor, scl_ctrl, ctrl1, fmt, vir, mst, act, dsp_info, dsp_st, win_en, ctrl0, axi_ctrl");
  // 总线号每帧写：AXI_CTRL bit1（主线的 VOP2_WIN_AXI_BUS_ID），ESMART1 在总线 1
  Check(Plan.W[11].Mask == 0x00000002u && Plan.W[11].Val == 0x00000002u,
        "axi_ctrl write mask 0x%08X value 0x%08X: bus 1 in bit1", Plan.W[11].Mask, Plan.W[11].Val);
  Check(Plan.W[0].Mask == 0xFFFFFFFFu && Plan.W[0].Val == 0u && Plan.SclFactor == 0u && Plan.W[1].Val == 0x44u &&
            Plan.W[1].Mask == 0x000FFFFFu && Plan.SclCtrl == 0x44u,
        "1:1 scale: SCL_FACTOR 0x%08X (whole word), SCL_CTRL 0x%02X (mode none, bilinear filter; the mask covers the "
        "chroma pair and both bicubic coefficient pairs)", Plan.W[0].Val, Plan.W[1].Val);
  // 读通道号与 YMIRROR 并成一笔：0x01 << 12 | 0x0C << 4 = 0x10C0，与 ESMART1 的板上读数一致
  Check(Plan.W[2].Mask == 0x8001F1F0u && Plan.W[2].Val == 0x000010C0u,
        "ctrl1 write 0x%08X (mask 0x%08X): ymirror 0, yrgb 0x%02X, uv 0x%02X, the board reads 0x000010C0",
        Plan.W[2].Val, Plan.W[2].Mask, In.YrgbId, In.UvId);
  Check(Plan.W[3].Mask == 0x00014F3Eu && Plan.W[3].Val == 0u && Plan.FormatCode == 0u,
        "region0_ctrl format write: mask 0x%04X (format, rb swap bit14 and the three yuv-only bits), value 0x%08X "
        "(argb8888, no swap, uv swap and both chroma interlace bits 0)", Plan.W[3].Mask, Plan.W[3].Val);
  Check(Plan.W[4].Val == 0x780u && Plan.W[4].Mask == 0xFFFFFFFFu, "vir 0x%X = 7680 pitch / 4", Plan.W[4].Val);
  Check(Plan.W[5].Val == 0xdf409000u && Plan.Mst == 0xdf409000u, "yrgb_mst 0x%08X (no clipping)", Plan.W[5].Val);
  Check(Plan.W[6].Val == 0x0437077Fu && Plan.W[7].Val == 0x0437077Fu && Plan.ActInfo == 0x0437077Fu,
        "act_info and dsp_info 0x%08X = (1080-1) << 16 | (1920-1), the board value", Plan.W[6].Val);
  Check(Plan.W[8].Val == 0u && Plan.DspSt == 0u, "dsp_st 0 (window at the top left corner)");
  Check(Plan.W[9].Mask == RKG_DISP_LAYER_WIN_EN && Plan.W[9].Val == RKG_DISP_LAYER_WIN_EN,
        "region0_ctrl win_en written last, mask 0x%08X value 0x%08X", Plan.W[9].Mask, Plan.W[9].Val);
  Check(Plan.W[10].Mask == 0x0000000Fu && Plan.W[10].Val == 0x00000004u,
        "ctrl0 write mask 0x%08X value 0x%08X: rgb output, y2r and r2y 0, csc bt709l", Plan.W[10].Mask,
        Plan.W[10].Val);
  WinBase(&In);

  // ---- 2 倍放大：源 100×100、目标 200×200，位置 (100, 50) ----
  WinBase(&In);
  In.SrcRight = 100;
  In.SrcBottom = 100;
  In.DstLeft = 100;
  In.DstTop = 50;
  In.DstRight = 300;
  In.DstBottom = 250;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  // 因子照 vop2_scale_factor——放大 ((99) << 16) / 199 = 0x7F5B，校验一步即停
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SclFactor == 0x7F5B7F5Bu && Plan.SclCtrl == 0x55u,
        "2x stretch: scl_factor 0x%08X (0x7F5B per axis = ((100-1) << 16) / (200-1)), scl_ctrl 0x%02X (up, bilinear)",
        Plan.SclFactor, Plan.SclCtrl);
  Check(Plan.ActInfo == 0x00630063u && Plan.DspInfo == 0x00C700C7u && Plan.DspSt == 0x00320064u,
        "2x stretch: act 0x%08X (100x100), dsp 0x%08X (200x200), dsp_st 0x%08X (100, 50)", Plan.ActInfo,
        Plan.DspInfo, Plan.DspSt);

  // ---- 4 倍缩小：源 400×300、目标 100×100（源宽是偶数才许缩） ----
  WinBase(&In);
  In.SrcRight = 400;
  In.SrcBottom = 300;
  In.DstRight = 100;
  In.DstBottom = 100;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  // 双线性缩小 ((源 − 1) << 12) / (目标 − 1) 再校准——x ((399) << 12) / 99 = 0x407C、
  // y ((299) << 12) / 99 = 0x3052，各自校验一步即停
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SclFactor == 0x3052407Cu && Plan.SclCtrl == 0x66u,
        "4x shrink: scl_factor 0x%08X (x 0x407C = ((400-1) << 12) / (100-1), y 0x3052 = ((300-1) << 12) / (100-1)), "
        "scl_ctrl 0x%02X (down, bilinear)",
        Plan.SclFactor, Plan.SclCtrl);
  Check(Plan.ActInfo == 0x012B018Fu && Plan.DspInfo == 0x00630063u,
        "4x shrink: act 0x%08X (400x300) stays the source, dsp 0x%08X (100x100)", Plan.ActInfo, Plan.DspInfo);

  // ---- 奇宽降采样：源宽 401、目标 100，拒，一笔不写 ----
  WinBase(&In);
  In.SrcRight = 401;
  In.SrcBottom = 300;
  In.DstRight = 100;
  In.DstBottom = 100;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_ODD && Plan.Writes == 0u,
        "odd source width 401 in a 4x shrink: rejected (%s), no write", RkgDispCalcMpoWinName(R));

  // ---- 左上负坐标：目标 (−100, −50) 起、800×800，源按同一比例前移 ----
  WinBase(&In);
  In.Pitch = 3200u;                               // 800 × 4 字节
  In.SrcRight = 800;
  In.SrcBottom = 800;
  In.DstLeft = -100;
  In.DstTop = -50;
  In.DstRight = 700;
  In.DstBottom = 750;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.DstX == 0u && Plan.DstY == 0u && Plan.DstW == 700u && Plan.DstH == 750u,
        "dst rect from (-100, -50): clipped to (%u, %u) %ux%u", Plan.DstX, Plan.DstY, Plan.DstW, Plan.DstH);
  Check(Plan.SrcX == 100u && Plan.SrcY == 50u && Plan.SrcW == 700u && Plan.SrcH == 750u,
        "src rect moved by the clipped pixels: (%u, %u) %ux%u", Plan.SrcX, Plan.SrcY, Plan.SrcW, Plan.SrcH);
  Check(Plan.Mst == 0xdf409000u + 50u * 3200u + 100u * 4u && Plan.W[5].Val == Plan.Mst,
        "scan address moved to 0x%08X (+ 50 rows x 3200 + 100 pixels x 4)", Plan.Mst);
  Check(Plan.DspSt == 0u && Plan.ActInfo == 0x02ED02BBu,
        "dsp_st 0x%08X (no negative coordinate in the register), act_info 0x%08X (700x750)", Plan.DspSt, Plan.ActInfo);

  // ---- 右下越界：目标 (1800, 1000) 起、200×200，裁到 1920×1080 里 ----
  WinBase(&In);
  In.Pitch = 800u;                                // 200 × 4 字节
  In.SrcRight = 200;
  In.SrcBottom = 200;
  In.DstLeft = 1800;
  In.DstTop = 1000;
  In.DstRight = 2000;
  In.DstBottom = 1200;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.DstX == 1800u && Plan.DstY == 1000u && Plan.DstW == 120u && Plan.DstH == 80u,
        "dst rect past the bottom right corner: clipped to (%u, %u) %ux%u", Plan.DstX, Plan.DstY, Plan.DstW,
        Plan.DstH);
  Check(Plan.SrcX == 0u && Plan.SrcY == 0u && Plan.SrcW == 120u && Plan.SrcH == 80u && Plan.Mst == 0xdf409000u,
        "src rect shrunk to %ux%u at (%u, %u), address unchanged 0x%08X", Plan.SrcW, Plan.SrcH, Plan.SrcX, Plan.SrcY,
        Plan.Mst);
  Check(Plan.DspSt == 0x03E80708u && Plan.DspInfo == 0x004F0077u,
        "dsp_st 0x%08X (1800, 1000), dsp_info 0x%08X (120x80)", Plan.DspSt, Plan.DspInfo);
  // 整块在左边界之外：拒
  WinBase(&In);
  In.DstLeft = -1000;
  In.DstRight = -200;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_OUT && Plan.Writes == 0u, "dst rect entirely left of the mode: rejected (%s)",
        RkgDispCalcMpoWinName(R));

  // ---- 关窗口：两笔，清 WIN_EN 与 UV 交换，再清 Y2R（同一个窗口会在相邻两帧承载 RGB 与 YUV 平面） ----
  R = RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, Close, 2u);
  Check(R == 2u && Close[0].Off == 0x1A10u && Close[0].Mask == 0x00010001u && Close[0].Val == 0u &&
            Close[1].Off == 0x1A00u && Close[1].Mask == 0x00000001u && Close[1].Val == 0u,
        "close esmart1: %u write(s): region0_ctrl 0x%04X mask 0x%08X, ctrl0 0x%04X mask 0x%08X (y2r 0)",
        R, Close[0].Off, Close[0].Mask, Close[1].Off, Close[1].Mask);
  R = RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART3, Close, 2u);
  Check(R == 2u && Close[0].Off == 0x1E10u && Close[1].Off == 0x1E00u,
        "close esmart3: two writes at 0x%04X and 0x%04X", Close[0].Off, Close[1].Off);
  Check(RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_CLUSTER2, Close, 2u) == 0u,
        "close cluster2: not an esmart window, no write");
  Check(RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, NULL, 2u) == 0u &&
            RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, Close, 1u) == 0u,
        "close with a null buffer or room for one write only: no write (the two writes go together)");

  // ---- 混合器的两种写法各四个值 ----
  // 取值照 Linux vop2_parse_alpha：不透明是"源不用像素 Alpha、全局 Alpha 0xFF"那一组
  R = RkgDispCalcMpoMixerWrites(0x670u, 0u, Mix, 4u);
  Check(R == 4u && Mix[0].Off == 0x670u && Mix[1].Off == 0x674u && Mix[2].Off == 0x678u && Mix[3].Off == 0x67Cu &&
            Mix[0].Val == 0x00FF01A0u && Mix[1].Val == 0x00FF0060u && Mix[2].Val == 0x00000020u &&
            Mix[3].Val == 0x00000074u,
        "opaque mixer at 0x670: 0x%08X 0x%08X 0x%08X 0x%08X", Mix[0].Val, Mix[1].Val, Mix[2].Val, Mix[3].Val);
  R = RkgDispCalcMpoMixerWrites(0x6B0u, RKG_DISP_MPO_BLEND_ALPHA, Mix, 4u);
  Check(R == 4u && Mix[0].Val == 0x00FF0124u && Mix[1].Val == 0x00FF0060u && Mix[2].Val == 0x00000024u &&
            Mix[3].Val == 0x00000074u,
        "premultiplied mixer at 0x6B0: 0x%08X 0x%08X 0x%08X 0x%08X (the board values)", Mix[0].Val, Mix[1].Val,
        Mix[2].Val, Mix[3].Val);
  Check(Mix[0].Mask == 0xFFFFFFFFu, "mixer writes are whole words (mask 0x%08X)", Mix[0].Mask);
  Check(RkgDispCalcMpoMixerWrites(0u, 0u, Mix, 4u) == 0u,
        "mixer offset 0 (window at the port's lowest slot): nothing to write");
  Check(RkgDispCalcMpoMixerWrites(0x65Cu, 0u, Mix, 4u) == 0u && RkgDispCalcMpoMixerWrites(0x6C0u, 0u, Mix, 4u) == 0u,
        "mixer offset outside 0x650..0x6BC or not a group of 0x10: rejected");
  Check(RkgDispCalcMpoMixerWrites(0x670u, 3u, Mix, 4u) == 0u && RkgDispCalcMpoMixerWrites(0x670u, 0u, Mix, 3u) == 0u,
        "blend 3 or a buffer shorter than four writes: rejected");

  // ---- 格式与 RB 交换：21、22 同序，32 要换 R 与 B ----
  WinBase(&In);
  In.Format = RKG_DISP_FMT_X8R8G8B8;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.RbSwap == 0u && Plan.W[3].Val == 0u && Plan.W[10].Val == 0x00000004u,
        "format 22 (X8R8G8B8): no rb swap, region0_ctrl 0x%08X, ctrl0 0x%08X", Plan.W[3].Val, Plan.W[10].Val);
  WinBase(&In);
  In.Format = RKG_DISP_MPO_FMT_A8B8G8R8;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  // 主线的 Esmart 字段表：RB 交换在 REGION0_CTRL bit14，CTRL0 没有这一位
  Check(Plan.RbSwap == 1u && Plan.W[3].Val == 0x00004000u && Plan.W[3].Mask == 0x00014F3Eu &&
            Plan.W[10].Val == 0x00000004u && Plan.W[10].Mask == 0x0000000Fu,
        "format 32 (A8B8G8R8, memory R,G,B,A): rb swap in region0_ctrl 0x%08X, ctrl0 0x%08X untouched by the swap",
        Plan.W[3].Val, Plan.W[10].Val);
  In.Format = 23u;                                // D3DDDIFMT_R5G6B5
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_FORMAT && Plan.Writes == 0u, "format 23 (R5G6B5): rejected (%s)",
        RkgDispCalcMpoWinName(R));

  // ---- YMIRROR：垂直翻转写 CTRL1 的 bit31 ----
  WinBase(&In);
  In.FlipVertical = 1u;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[2].Val == 0x800010C0u, "vertical flip: ctrl1 0x%08X (ymirror + the ids)", Plan.W[2].Val);
  // 主线 vop2_plane_atomic_update：翻转时首行是要扫区域的最后一行。整幅 1080 行、不裁剪时首行是第 1079 行
  Check(Plan.Mst == 0xdf409000u + 1079u * 7680u && Plan.SrcY == 0u && Plan.SrcH == 1080u,
        "vertical flip, no clipping: mst 0x%08X = pa + 1079 rows (the last row first)", Plan.Mst);
  // 翻转 + 目标上边被裁 50 行：屏上被裁掉的是源的下边，要扫的区域是源的 [0, 150)，首行 149
  WinBase(&In);
  In.FlipVertical = 1u;
  In.SrcRight = 100;
  In.SrcBottom = 200;
  In.DstTop = -50;
  In.DstRight = 100;
  In.DstBottom = 150;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcY == 0u && Plan.SrcH == 150u && Plan.DstY == 0u &&
            Plan.Mst == 0xdf409000u + 149u * 7680u,
        "flip with the top 50 destination rows clipped: scans source rows %u..%u, mst 0x%08X (row 149)", Plan.SrcY,
        Plan.SrcY + Plan.SrcH - 1u, Plan.Mst);
  // 同一平面不翻转：被裁掉的是源的上边，首行 50
  In.FlipVertical = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcY == 50u && Plan.Mst == 0xdf409000u + 50u * 7680u,
        "no flip with the top 50 destination rows clipped: first row %u, mst 0x%08X", Plan.SrcY, Plan.Mst);
  // 翻转 + 目标下边被裁（屏高 150）：屏上被裁掉的是源的上边，要扫 [50, 200)，首行 199
  WinBase(&In);
  In.FlipVertical = 1u;
  In.SrcRight = 100;
  In.SrcBottom = 200;
  In.DstRight = 100;
  In.DstBottom = 200;
  In.ScreenH = 150u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcY == 50u && Plan.SrcH == 150u &&
            Plan.Mst == 0xdf409000u + 199u * 7680u,
        "flip with the bottom 50 destination rows clipped: scans source rows %u..%u, mst 0x%08X (row 199)", Plan.SrcY,
        Plan.SrcY + Plan.SrcH - 1u, Plan.Mst);

  // ---- 源矩形起点不是 0：地址从分配首地址按源矩形左上算 ----
  WinBase(&In);
  In.SrcLeft = 100;
  In.SrcTop = 40;
  In.SrcRight = 300;
  In.SrcBottom = 240;
  In.DstRight = 200;
  In.DstBottom = 200;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcX == 100u && Plan.SrcY == 40u &&
            Plan.Mst == 0xdf409000u + 40u * 7680u + 100u * 4u && Plan.ActInfo == 0x00C700C7u,
        "source rect from (100, 40): mst 0x%08X = pa + 40 rows + 100 pixels, act_info 0x%08X (200x200)", Plan.Mst,
        Plan.ActInfo);
  // 同一源矩形左边裁 20 列（目标从 -20 起）：列 = 源左 100 + 20
  In.DstLeft = -20;
  In.DstRight = 180;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcX == 120u && Plan.Mst == 0xdf409000u + 40u * 7680u + 120u * 4u,
        "source rect from (100, 40) with 20 columns clipped: first column %u, mst 0x%08X", Plan.SrcX, Plan.Mst);
  // 源矩形越出分配：右边 1921 > 分配宽 1920，下边 1081 > 分配高 1080；分配宽高为 0 也拒
  WinBase(&In);
  In.SrcLeft = 1;
  In.SrcRight = 1921;
  In.Pitch = 7688u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_REJ_ALLOC && Plan.Writes == 0u, "source right 1921 past the 1920 allocation: %s",
        RkgDispCalcMpoWinName(R));
  (void)RkgDispCalcMpoWinRejectField(&In, R, &Bad, (int32_t *)&First);
  Check(Bad == RKG_DISP_MPO_WF_ALLOC && First == 1921u, "the reject field is %s, value %u",
        RkgDispCalcMpoWinFieldName(Bad), First);
  WinBase(&In);
  In.SrcTop = 1;
  In.SrcBottom = 1081;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_ALLOC,
        "source bottom 1081 past the 1080 allocation: rejected");
  WinBase(&In);
  In.BufW = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_ALLOC, "allocation width 0: rejected");
  // 行距要装得下从分配左边到源矩形右边：源 (1000, 0)～(1920, 1080) 时行距 920 × 4 不够
  WinBase(&In);
  In.SrcLeft = 1000;
  In.Pitch = 3680u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH,
        "pitch 3680 covers the source width 920 but not the row up to column 1920: rejected");

  // ---- 线路编码：输出 YCbCr 时 CTRL0 置 R2Y 与 CSC，与写表同一笔 ----
  WinBase(&In);
  In.Encoding = 2u;                               // RKG_DISP_WIRE_YUV444
  In.Csc = 1u;                                    // RKG_DISP_CSC_BT709L
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[10].Mask == 0x0000000Fu && Plan.W[10].Val == 0x00000006u,
        "yuv444 output, bt709l: ctrl0 0x%08X (r2y bit1 + csc 1 in [3:2])", Plan.W[10].Val);
  In.Csc = 3u;                                    // RKG_DISP_CSC_BT2020（输出色彩空间 G2084_P2020）
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[10].Val == 0x0000000Eu, "yuv444 output, bt2020: ctrl0 0x%08X", Plan.W[10].Val);
  In.Encoding = 0u;
  RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(Plan.W[10].Val == 0x00000004u, "rgb output: ctrl0 0x%08X (r2y cleared, csc bt709l)", Plan.W[10].Val);

  // ---- 线性 Cluster：源矩形起点不是 0 照算地址；越出分配与转换位 ----
  {
    RKG_DISP_MPO_CL_IN   Cl;
    RKG_DISP_MPO_CL_PLAN ClPlan;

    memset(&Cl, 0, sizeof(Cl));
    Cl.Window = RKG_DISP_WIN_CLUSTER3;
    Cl.Format = RKG_DISP_FMT_A8R8G8B8;
    Cl.YrgbId = 6u;
    Cl.UvId = 7u;
    Cl.Pitch = 7680u;
    Cl.ScreenW = 1920u;
    Cl.ScreenH = 1080u;
    Cl.SrcLeft = 64;
    Cl.SrcTop = 32;
    Cl.SrcRight = 64 + 640;
    Cl.SrcBottom = 32 + 480;
    Cl.DstLeft = 100;
    Cl.DstTop = 100;
    Cl.DstRight = 740;
    Cl.DstBottom = 580;
    Cl.Pa = 0xe0000000ull;
    Cl.SysStatus0 = 0x00001002u;                  // 板上实值，Cluster 电源位全 0
    Cl.BufW = 1920u;
    Cl.BufH = 1080u;
    R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
    Check(R == RKG_DISP_MPO_CL_OK && ClPlan.Mst == 0xe0000000u + 32u * 7680u + 64u * 4u &&
              ClPlan.W[3].Val == ClPlan.Mst && ClPlan.ActInfo == 0x01DF027Fu,
          "linear cluster3 source from (64, 32): ok, mst 0x%08X, act_info 0x%08X (640x480)", ClPlan.Mst,
          ClPlan.ActInfo);
    Check(ClPlan.W[0].Mask == 0x0000003Eu, "the desktop form (CscWrite 0) leaves r2y and csc alone: mask 0x%08X",
          ClPlan.W[0].Mask);
    Cl.CscWrite = 1u;
    Cl.Encoding = 2u;                             // RKG_DISP_WIRE_YUV444
    Cl.Csc = 1u;                                  // RKG_DISP_CSC_BT709L
    RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
    Check(ClPlan.W[0].Mask == 0x00000E3Eu && ClPlan.W[0].Val == 0x00000600u,
          "yuv444 cluster overlay: win_ctrl0 first write 0x%08X (r2y bit9 + csc 1 in [11:10]), mask 0x%08X",
          ClPlan.W[0].Val, ClPlan.W[0].Mask);
    Cl.SrcRight = 1921;
    Cl.Pitch = 7684u;
    R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
    Check(R == RKG_DISP_MPO_CL_REJ_LAYOUT && ClPlan.Writes == 0u,
          "linear cluster source right 1921 past the 1920 allocation: rejected (%s)", RkgDispCalcMpoClName(R));
  }

  // ---- 拒绝：窗口、矩形、行距、地址、读通道号、倍率、4×4 下限 ----
  WinBase(&In);
  In.Window = RKG_DISP_WIN_CLUSTER2;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_WINDOW && Plan.Writes == 0u,
        "cluster2 is not an esmart window: rejected");
  WinBase(&In);
  In.SrcLeft = -1;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "negative source left: rejected");
  WinBase(&In);
  In.SrcTop = -1;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "negative source top: rejected");
  WinBase(&In);
  In.SrcRight = 0;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "empty source rect: rejected");
  WinBase(&In);
  In.ScreenW = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT, "empty mode: rejected");
  WinBase(&In);
  In.SrcRight = 4097;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_RECT,
        "source wider than 4096: rejected");
  WinBase(&In);
  In.Pitch = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH, "pitch 0: rejected");
  WinBase(&In);
  In.Pitch = 7678u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH,
        "pitch not a multiple of 4: rejected");
  WinBase(&In);
  In.Pitch = 4096u;                               // 装不下 1920 像素一行
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PITCH,
        "pitch shorter than one 1920 pixel row: rejected");
  WinBase(&In);
  In.Pa = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PA, "address 0: rejected");
  WinBase(&In);
  In.Pa = 0xdf409800ull;                          // 没页对齐
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PA, "address not page aligned: rejected");
  WinBase(&In);
  In.Pa = 0xFFFFFF000ull;                         // 最后一行越过 4 GiB
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_PA,
        "the window runs past 4 GiB: rejected");
  WinBase(&In);
  In.YrgbId = 0u;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_IDS, "read channel id 0: rejected");
  WinBase(&In);
  In.UvId = 0x0Fu;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_IDS, "read channel id 0x0F: rejected");
  WinBase(&In);
  In.UvId = In.YrgbId;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_IDS,
        "the two read channel ids equal: rejected");
  WinBase(&In);
  In.SrcRight = 100;
  In.SrcBottom = 100;
  In.Pitch = 400u;
  In.DstLeft = 1918;                              // 只剩 2 列在屏内
  In.DstRight = 2018;
  In.DstBottom = 100;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_MIN && Plan.Writes == 0u,
        "only 2 of 100 columns inside the mode: rejected as smaller than 4x4 (%s)",
        RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_REJ_MIN));
  WinBase(&In);
  In.SrcRight = 100;
  In.SrcBottom = 100;
  In.DstRight = 1200;                             // 12 倍：超出 8 倍上限
  In.DstBottom = 100;
  Check(RkgDispCalcMpoWindowWrites(&In, &Plan) == RKG_DISP_MPO_WIN_REJ_SCALE,
        "a 12x stretch: rejected (%s)", RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_REJ_SCALE));

  // ---- 空指针与原因码的英文名 ----
  Check(RkgDispCalcMpoWindowWrites(NULL, &Plan) == RKG_DISP_MPO_WIN_REJ_PARAM, "null input: rejected");
  WinBase(&In);
  Check(RkgDispCalcMpoWindowWrites(&In, NULL) == RKG_DISP_MPO_WIN_REJ_PARAM, "null output: rejected");
  Check(strcmp(RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_OK), "ok") == 0 &&
            strcmp(RkgDispCalcMpoWinName(RKG_DISP_MPO_WIN_REJ_ODD), "the source width is odd in a downscale") == 0 &&
            strcmp(RkgDispCalcMpoWinName(0xFFu), "unknown") == 0,
        "reason names for the log: ok / odd width / unknown");

  // ---- 窗口编号的英文名（关叠加窗口那一行日志用） ----
  // 开发板实测：关窗日志的窗口是编号 7（ctrl @0x1600，即 CLUSTER3）。7 同时是结果码 REJ_PITCH，取名用成结果码那个函数
  // 会打出 "overlay the pitch is 0, ... closed"；本条用这个实测值把两个函数区分开。
  Check(strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER0), "CLUSTER0") == 0 && RKG_DISP_WIN_CLUSTER0 == 0u &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER3), "CLUSTER3") == 0 && RKG_DISP_WIN_CLUSTER3 == 7u &&
            strcmp(RkgDispCalcMpoWinLabel(7u), RkgDispCalcMpoWinName(7u)) != 0,
        "window 7 (board: overlay closed at ctrl @0x1600) is named %s, not the reason code text \"%s\"",
        RkgDispCalcMpoWinLabel(7u), RkgDispCalcMpoWinName(7u));
  Check(strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER1), "CLUSTER1") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_CLUSTER2), "CLUSTER2") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART0), "ESMART0") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART1), "ESMART1") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART2), "ESMART2") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(RKG_DISP_WIN_ESMART3), "ESMART3") == 0,
        "pool windows: CLUSTER0..3 and ESMART0..3 named by their window number (window 0 is CLUSTER0)");
  Check(strcmp(RkgDispCalcMpoWinLabel(0u), "CLUSTER0") == 0 && strcmp(RkgDispCalcMpoWinLabel(4u), "none") == 0 &&
            strcmp(RkgDispCalcMpoWinLabel(5u), "none") == 0 && strcmp(RkgDispCalcMpoWinLabel(0xFFFFFFFFu), "none") == 0,
        "4, 5 (no window on RK3588) and 0xFFFFFFFF: \"none\" (window 0 is CLUSTER0, not \"no window\")");
}

// 启用时的三道核对与三笔读改写都在驱动里（RkgDispCalcMpoPoolOpen、RkgDispCalcMpoEnableIds），这里调它们。
// 理由：测试自己再写一份算式，测的是测试的式子，驱动真正写下去的值没人核对。
static void
TestMpoEnable (void)
{
  RKG_DISP_MPO_POOL_IN    In;
  RKG_DISP_MPO_POOL       Pool;
  RKG_DISP_MPO_ENABLE_IN  En;
  RKG_DISP_MPO_ENABLE_OUT Out;
  RKG_DISP_MPO_OPEN_IN    Open;
  RKG_DISP_WIN_WRITE      W[4];
  uint32_t                N;
  uint32_t                State;
  uint32_t                Y = 0u;
  uint32_t                U = 0u;

  Section("DSP-MPO-POOL enable");
  memset(W, 0, sizeof(W));

  // ---- ESMART1（总线 0，读通道号 0x0C/0x01）：启用的三笔按窗口表算。上下次序为层 0 在最上，ESMART1 只当第二个
  // 口的光标窗口，不在任何一张池布局里；这里只核对纯函数对这一窗口的算法 ----
  memset(&In, 0, sizeof(In));
  In.LayerSel = MPO_LS_A;
  In.PortSel = MPO_PS_A;
  In.Port = RKG_DISP_PORT1;
  In.Mpo = 1u;
  memset(&Pool, 0, sizeof(Pool));
  Pool.Overlay.Win = RKG_DISP_WIN_ESMART1;
  (void)RkgDispCalcMpoWinIds(Pool.Overlay.Win, &Pool.Overlay.Bus, &Pool.Overlay.YrgbId, &Pool.Overlay.UvId);
  // 三笔的输入是开发板实测的三个整字：ESMART1 的 CTRL1 0x000010C0、AXI_CTRL 0x0、SMART_DLY_NUM 0x17171717。
  memset(&En, 0, sizeof(En));
  En.Win = Pool.Overlay.Win;
  En.Ctrl1 = 0x000010C0u;
  En.Axi = 0x00000000u;
  En.Dly = 0x17171717u;
  En.YrgbId = Pool.Overlay.YrgbId;
  En.UvId = Pool.Overlay.UvId;
  En.Bus = Pool.Overlay.Bus;
  N = RkgDispCalcMpoEnableIds(&En, &Out);
  Check(N == RKG_DISP_MPO_R_OK && Out.Byte == 1u,
        "port 1 overlay esmart1: the three writes are computed, the delay byte is %u", Out.Byte);
  Check(Out.New1 == 0x000010C0u && RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART1, Out.New1, &Y, &U) == 1u &&
            Y == 0x0Cu && U == 0x01u,
        "port 1 overlay esmart1: the board ctrl1 0x000010C0 already carries 0x%02X/0x%02X, so the enable writes the "
        "same value", Pool.Overlay.YrgbId, Pool.Overlay.UvId);
  Check(Out.NewAxi == 0x00000000u && Out.AxiWrite == 0u,
        "port 1 overlay: axi_ctrl stays 0x0 for bus %u (the board reads 0x0, no write)", Pool.Overlay.Bus);
  // 窗口延迟 ESMART1 落在 SMART_DLY_NUM 的 [15:8]：板上 0x17171717 已经是 23，那一笔不写；从 0 起写一次得 0x00001700。
  Check(Out.NewDly == 0x17171717u && Out.DlyWrite == 0u,
        "port 1 overlay: smart_dly 0x%08X already holds 23 in byte 1 (no write)", Out.NewDly);
  En.Dly = 0x00000000u;
  RkgDispCalcMpoEnableIds(&En, &Out);
  Check(Out.NewDly == 0x00001700u && Out.DlyWrite == 1u,
        "port 1 overlay: an empty smart_dly becomes 0x%08X, one byte written", Out.NewDly);

  // ---- DeskCluster bit1 = 1，叠加窗口换成 ESMART0；三笔全是"已是这个值" ----
  // 开发板 ESMART0 的 CTRL1 读回 0x0000B0A0（0x0A/0x0B）、AXI_CTRL 0x0、SMART_DLY_NUM 字节 0 = 0x17。
  In.DeskCluster = RKG_DISP_DESK_CL_VP1;
  In.LayerSel = MPO_LS_P1_CL1;
  RkgDispCalcMpoPool(&In, &Pool);
  Check(Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && Pool.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "port 1 with DeskCluster bit1: desktop cluster1, overlay esmart0");
  En.Win = Pool.Overlay.Win;
  En.Ctrl1 = 0x0000B0A0u;
  En.Axi = 0x00000000u;
  En.Dly = 0x17171717u;
  En.YrgbId = Pool.Overlay.YrgbId;
  En.UvId = Pool.Overlay.UvId;
  En.Bus = Pool.Overlay.Bus;
  N = RkgDispCalcMpoEnableIds(&En, &Out);
  Check(N == RKG_DISP_MPO_R_OK && Out.Byte == 0u && Out.New1 == 0x0000B0A0u && Out.NewAxi == 0x00000000u &&
            Out.AxiWrite == 0u && Out.NewDly == 0x17171717u && Out.DlyWrite == 0u,
        "port 1 overlay esmart0: the board values already carry ids 0x0A/0x0B, bus 0 and delay 23 in byte 0; the "
        "enable writes the same ctrl1 and skips the other two (axi_write %u, dly_write %u)", Out.AxiWrite,
        Out.DlyWrite);
  In.DeskCluster = 0u;
  In.LayerSel = MPO_LS_A;

  // ---- ESMART3（总线 1，读通道号 0x0A/0x0B）：第一个口的光标窗口，同上只核对纯函数的算法 ----
  In.Port = RKG_DISP_PORT0;
  memset(&Pool, 0, sizeof(Pool));
  Pool.Overlay.Win = RKG_DISP_WIN_ESMART3;
  (void)RkgDispCalcMpoWinIds(Pool.Overlay.Win, &Pool.Overlay.Bus, &Pool.Overlay.YrgbId, &Pool.Overlay.UvId);
  En.Win = Pool.Overlay.Win;
  En.Ctrl1 = 0x0000D0C0u;
  En.Axi = 0x00000002u;
  En.Dly = 0x17171717u;
  En.YrgbId = Pool.Overlay.YrgbId;
  En.UvId = Pool.Overlay.UvId;
  En.Bus = Pool.Overlay.Bus;
  RkgDispCalcMpoEnableIds(&En, &Out);
  Check(Pool.Overlay.Win == RKG_DISP_WIN_ESMART3 && Out.New1 == 0x0000B0A0u &&
            RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART3, Out.New1, &Y, &U) == 1u && Y == 0x0Au && U == 0x0Bu,
        "port 0 overlay esmart3: the board ctrl1 0x0000D0C0 becomes 0x%08X (0x%02X/0x%02X), the same value the cursor "
        "bind wrote on the board", Out.New1, Pool.Overlay.YrgbId, Pool.Overlay.UvId);
  Check(Out.NewAxi == 0x00000002u && Out.AxiWrite == 0u && Out.Byte == 3u,
        "port 0 overlay: axi_ctrl stays 0x2 for bus %u (the board reads 0x2, esmart2 does too), the delay byte is %u",
        Pool.Overlay.Bus, Out.Byte);
  En.Dly = 0x00000000u;
  RkgDispCalcMpoEnableIds(&En, &Out);
  Check(Out.NewDly == 0x17000000u && Out.DlyWrite == 1u,
        "port 0 overlay: an empty smart_dly becomes 0x%08X, one byte written", Out.NewDly);
  // 不是 Esmart 窗口的号码没有这一字节：一笔不写。池只给 Esmart，这条只核对纯函数的拒绝。
  En.Win = RKG_DISP_WIN_CLUSTER0;
  Check(RkgDispCalcMpoEnableIds(&En, &Out) == RKG_DISP_MPO_R_PARAM && Out.New1 == 0u && Out.DlyWrite == 0u,
        "a cluster window has no byte in smart_dly_num: rejected");
  Check(RkgDispCalcMpoEnableIds(NULL, NULL) == RKG_DISP_MPO_R_PARAM, "null input and output: rejected");

  // ---- 图层池启用的一次性写：只出窗口延迟一笔（读通道号与总线号归每帧写表） ----
  {
    RKG_DISP_MPO_POOL_INIT Init;

    // 板上 SMART_DLY_NUM 是 0x17171717，四个字节都已是 23：0 笔
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_ESMART1, 0x17171717u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 0u &&
              Init.Byte == 1u,
          "pool init esmart1 on the board smart_dly 0x17171717: %u write(s), byte %u", Init.Writes, Init.Byte);
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_ESMART3, 0x00171717u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 1u &&
              Init.W[0].Off == 0x6F8u && Init.W[0].Mask == 0xFFFFFFFFu && Init.W[0].Val == 0x17171717u,
          "pool init esmart3 with byte 3 at 0: one write 0x%08X at 0x%03X (the only write at enable)", Init.W[0].Val,
          Init.W[0].Off);
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_CLUSTER3, 0u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 0u,
          "pool init cluster3: nothing to write (the window delay keeps the boot value)");
    Check(RkgDispCalcMpoPoolInit(RKG_DISP_WIN_CLUSTER0, 0u, &Init) == RKG_DISP_MPO_R_OK && Init.Writes == 0u &&
              RkgDispCalcMpoPoolInit(0xFFFFFFFFu, 0u, &Init) == RKG_DISP_MPO_R_PARAM &&
              RkgDispCalcMpoPoolInit(RKG_DISP_WIN_ESMART1, 0u, NULL) == RKG_DISP_MPO_R_PARAM,
          "pool init cluster0 (a cluster block: the second port's second overlay when cluster0 belongs to it, and a cluster "
          "window has no window delay to write): no one-time write; an unknown window and a "
          "null output: rejected");
  }

  // ---- 启用前的三条只读核对：板上读数各一遍（两口），电源域关、窗口已开、号相同各一遍 ----
  // 开发板 SYS_PD_CTRL = 0、SYS_STATUS0 = 0x00001002（bit15 为 0，Esmart 电源域开着）；两个口的读通道号见同一份读数的窗口表。
  memset(&Open, 0, sizeof(Open));
  Open.SysPdCtrl = 0x00000000u;
  Open.SysStatus0 = 0x00001002u;
  // 第二个口：桌面 ESMART0 在总线 0、0x0A/0x0B；叠加 ESMART1 在总线 0、0x0C/0x01
  Open.DeskBus = 0u;
  Open.DeskYrgbId = 0x0Au;
  Open.DeskUvId = 0x0Bu;
  Open.OverBus = 0u;
  Open.OverYrgbId = 0x0Cu;
  Open.OverUvId = 0x01u;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
        "port 1 on the board readings: the pool may enable (win_en 0, power on, ids 0x%02X/0x%02X vs 0x%02X/0x%02X)",
        Open.OverYrgbId, Open.OverUvId, Open.DeskYrgbId, Open.DeskUvId);
  // 第一个口：桌面 ESMART2 在总线 1、0x0C/0x0D；叠加 ESMART3 在总线 1、0x0A/0x0B
  Open.DeskBus = 1u;
  Open.DeskYrgbId = 0x0Cu;
  Open.DeskUvId = 0x0Du;
  Open.OverBus = 1u;
  Open.OverYrgbId = 0x0Au;
  Open.OverUvId = 0x0Bu;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
        "port 0 on the board readings: the pool may enable (win_en 0, power on, ids 0x%02X/0x%02X vs 0x%02X/0x%02X)",
        Open.OverYrgbId, Open.OverUvId, Open.DeskYrgbId, Open.DeskUvId);
  Open.WinEn = RKG_DISP_LAYER_WIN_EN;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_WIN_EN,
        "the overlay window is already on (win_en %u): not enabled", Open.WinEn);
  Open.WinEn = 0u;
  Open.SysPdCtrl = 0x00000080u;                   // bit7 = 1，PD_ESMART 关电
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_PD,
        "sys_pd_ctrl 0x%08X bit7 is 1: the esmart power domain is off, not enabled", Open.SysPdCtrl);
  Open.SysPdCtrl = 0x00000000u;
  Open.SysStatus0 = 0x00009002u;                  // bit15 = 1，状态寄存器报关电
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_PD,
        "sys_status0 0x%08X bit15 is 1: the esmart power domain is off, not enabled", Open.SysStatus0);
  Open.SysStatus0 = 0x00001002u;
  Open.OverYrgbId = 0x0Cu;                        // 与桌面窗口同号（同总线）
  Open.OverUvId = 0x0Du;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_IDS,
        "read ids 0x%02X/0x%02X are the same as the desktop window on bus %u: not enabled", Open.OverYrgbId,
        Open.OverUvId, Open.OverBus);
  Open.OverYrgbId = 0x0Du;                        // 交叉相同也算重叠
  Open.OverUvId = 0x0Cu;
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_IDS,
        "the overlay yrgb 0x%02X equals the desktop uv: not enabled", Open.OverYrgbId);
  Open.OverBus = 0u;                              // 不同总线：同号也放行
  Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
        "the same ids on another bus (%u) are allowed", Open.OverBus);
  Check(RkgDispCalcMpoPoolOpen(NULL) == RKG_DISP_MPO_OPEN_PARAM, "null input: rejected");

  // 按读通道号掩码读改写 CTRL1 只动 [8:4]/[16:12]，其它位（YMIRROR）保持现值。
  Check(RkgDispCalcVop2Masked(0x0000B0A0u, RKG_DISP_MPO_READ_ID_MASK, 0x0000D0C0u) == 0x0000D0C0u &&
            RkgDispCalcVop2Masked(0x8000B0A0u, RKG_DISP_MPO_READ_ID_MASK, 0x0000D0C0u) == 0x8000D0C0u &&
            RkgDispCalcVop2Masked(0x0000B0A0u, RKG_DISP_MPO_READ_ID_MASK, 0x0000B0A0u) == 0x0000B0A0u,
        "the write back restores only ctrl1 [8:4]/[16:12] to 0x0000D0C0 and keeps ymirror");
  // 光标绑定核对同一总线上开着的窗口时读它们现在用着的号（RkgDispCalcMpoWinLiveIds）：Esmart 在 CTRL1 的 [8:4]/[16:12]，
  // Cluster 在 CTRL2 的 [3:0]/[8:5]。ESMART2 固件值 0xD0C0；
  // CLUSTER2 的 2/3 取读通道号表（读数时板上 CLUSTER2 关着，没有寄存器读数）[推断]。
  {
    uint32_t IdOff = 0xEEu;

    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART2, 0x0000D0C0u, &Y, &U) == 1u && Y == 0x0Cu && U == 0x0Du &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_ESMART2, &IdOff) == 1u && IdOff == 0x04u,
          "esmart2 ids come from ctrl1 (+0x04) [8:4]/[16:12]: the board firmware value 0xd0c0 -> 0x0c/0x0d");
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER2, 0x00000062u, &Y, &U) == 1u && Y == 2u && U == 3u &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_CLUSTER2, &IdOff) == 1u && IdOff == RKG_DISP_MPO_CL_CTRL2_OFF,
          "cluster2 ids come from ctrl2 (+0x08) [3:0]/[8:5]: 0x62 -> 2/3 (the table)");
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER2, 0x0000016Au, &Y, &U) == 1u && Y == 0x0Au && U == 0x0Bu,
          "ctrl2 fields are [3:0]/[8:5]: a synthetic 0x0a/0x0b pair reads back as such (the esmart layout would misread it)");
    Open.WinEn = 0u;
    Open.SysPdCtrl = 0u;
    Open.SysStatus0 = 0u;
    Open.OverBus = 1u;
    Open.OverYrgbId = 0x0Au;
    Open.OverUvId = 0x0Bu;
    Open.DeskBus = 1u;
    Open.DeskYrgbId = Y;
    Open.DeskUvId = U;
    Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_IDS,
          "esmart3 0x0a/0x0b against an open bus-1 window that reads with 0x0a/0x0b: rejected");
    (void)RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER2, 0x00000062u, &Y, &U);
    Open.DeskYrgbId = Y;
    Open.DeskUvId = U;
    Check(RkgDispCalcMpoPoolOpen(&Open) == RKG_DISP_MPO_OPEN_OK,
          "esmart3 0x0a/0x0b against the cluster2 desktop's 2/3: allowed");
    Y = 0xEEu;
    U = 0xEEu;
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_CLUSTER0, 0x62u, &Y, &U) == 1u && Y == 2u && U == 3u &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_CLUSTER0, &IdOff) == 1u && IdOff == RKG_DISP_MPO_CL_CTRL2_OFF,
          "cluster0 ids come from ctrl2 (+0x08) [3:0]/[8:5] too: the table's bus 0, 2/3 for the target 2 desktop");
    Y = 0xEEu;
    U = 0xEEu;
    Check(RkgDispCalcMpoWinLiveIds(RKG_DISP_WIN_ESMART2, 0xD0C0u, NULL, &U) == 0u && U == 0u &&
              RkgDispCalcMpoWinIdOff(0xFFFFFFFFu, &IdOff) == 0u && IdOff == 0u &&
              RkgDispCalcMpoWinIdOff(RKG_DISP_WIN_ESMART2, NULL) == 0u,
          "unknown window and NULL outputs: 0, outputs cleared");
  }
  // 撤回的两笔：关窗口清 WIN_EN 与 UV 交换，再清 Y2R，格式位保持现值（顺序与绑定相反）。
  N = RkgDispCalcMpoWinCloseWrites(Pool.Overlay.Win, W, 4u);
  Check(N == 2u && W[0].Off == 0x1E10u && W[0].Mask == 0x00010001u && W[0].Val == 0u && W[1].Off == 0x1E00u &&
            W[1].Mask == 0x00000001u,
        "port 0 overlay: closing esmart3 takes %u writes at 0x%04X (win_en 0 and uv swap 0, format bits kept) and 0x%04X "
        "(y2r 0)", N, W[0].Off, W[1].Off);
  N = RkgDispCalcMpoWinCloseWrites(RKG_DISP_WIN_ESMART1, W, 4u);
  Check(N == 2u && W[0].Off == 0x1A10u && W[1].Off == 0x1A00u, "port 1 overlay: closing esmart1 takes %u writes at "
        "0x%04X and 0x%04X", N, W[0].Off, W[1].Off);

  // ---- 硬件光标开着不影响池（光标窗口在最上面一格，不在布局里）；状态 B 的布局没有可启用的窗口 ----
  // 池的结论按返回值判，State 也由纯函数一并填好：驱动启动日志与两平面拒绝的日志按 State 写结论。
  In.HwCursor = 1u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OK && Pool.State == State && Pool.Planes == 3u &&
            Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3 && Pool.Overlay2.Win == RKG_DISP_WIN_CLUSTER2,
        "port 0 with the hardware cursor: overlays cluster3 and cluster2 (state %u, planes %u): %s",
        State, Pool.Planes, RkgDispCalcMpoPoolName(Pool.Reason));
  In.HwCursor = 0u;
  In.LayerSel = 0x75643120u;
  In.PortSel = 0xE4E47531u;
  State = RkgDispCalcMpoPool(&In, &Pool);
  Check(State == RKG_DISP_MPO_POOL_OFF && Pool.State == State && Pool.Overlay.Win == 0u,
        "state B: port 0 has no overlay window to enable (state %u, planes %u, overlay %u): %s",
        State, Pool.Planes, Pool.Overlay.Win, RkgDispCalcMpoPoolName(Pool.Reason));

}

// =====================================================================================================================
// DSP-MPO-FLIP flip：两个平面一笔提交的写清单
// =====================================================================================================================
// 输入取开发板实际收到的值：第二个口的桌面是 1920×1080、行距 7680，第 3 版翻页那一次写的是段 2 的 0xdf409000；
// 叠加窗口 ESMART1 的读通道号是开发板的 0x0C/0x01
// （CTRL1 = 0x000010C0）；层序与归属是状态 A。第一个口按 HwCursor = 0 的池：桌面 ESMART2、
// 叠加 ESMART3、两个读通道号 0x0A/0x0B。
// 叠加平面的地址还没在板上出现过（第 1 段探查从没调到两个平面）：取段 2 内的一个页对齐值，标 [推断]。
// 核对的是驱动真正写下去的那张清单：RkgDispCalcMpoFlipTable 是排表的纯函数，RkgDispMpoFlipEmit 从第 1 笔起照抄。
static void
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

static void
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

static void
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

static void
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
// DSP-MPO-AFBC cluster：Cluster 窗口的写表（含行缓冲半块那一笔）
// =====================================================================================================================
// 真实输入：
//   SYS_STATUS0 = 0x00001002，bit8～11 全 0，电源核对放行；
//   开发板换到 CLUSTER2 之后每 16 行只有前 8 行有内容，
//   换窗那 13 笔里没有 AFBCD_CTRL（+0x6C），该位停在复位值 0 = 全块 16 行一条尾；
//   三个 Cluster 的读通道号与总线取 Linux 给 RK3588 的分配表（见 docs/external/vop2-hdmi/README.md）；
//   几何都是 1920×1080、行距 7680，与两个口的桌面模式一致。
static void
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

static void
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

// 影子寄存器的模型：读回的是已生效的值，写进去的是待生效的值。待生效的整组在两种时机生效：VP 出帧时取走
//（帧同步），或 OVL_CTRL 的 bit28（REGDONE_IMD）置起时写完立即取走。VOP2 的窗口寄存器就是这样：开发板实测，
// 第二个口写 MST 之后轮询 3 次（24 ms）读回才等于新地址 0xd6a10000。
// 偏移按 4 字节一格放进数组，覆盖 VOP2 块内 0x0000～0x1FFF（三个 Cluster 窗口块都在里面）。
#define SHADOW_REGS 0x800u
static uint32_t gShadowLive[SHADOW_REGS];
static uint32_t gShadowPend[SHADOW_REGS];

// 驱动的软件寄存器缓存（dispout_vop2.c 的 RkgDispVop2ReadCached / RkgDispVop2WriteReg）的模型：格的编码与区间
// 用同一组纯函数。没有记下的格第一次读时取硬件读回的生效值。
static uint64_t gShadowCache[RKG_DISP_VOP2_CACHE_SLOTS];

static void
ShadowReset (void)
{
  memset(gShadowLive, 0, sizeof(gShadowLive));
  memset(gShadowPend, 0, sizeof(gShadowPend));
  memset(gShadowCache, 0, sizeof(gShadowCache));
}

// 开发板上读到的现值：已生效与待生效相同。
static void
ShadowSet (uint32_t Off, uint32_t Val)
{
  gShadowLive[(Off / 4u) % SHADOW_REGS] = Val;
  gShadowPend[(Off / 4u) % SHADOW_REGS] = Val;
}

static uint32_t
ShadowRead (uint32_t Off)
{
  return gShadowLive[(Off / 4u) % SHADOW_REGS];
}

// 按写表逐笔读改写。Cached = 1 是驱动的写法：底值取软件缓存（没有记下时取读回值并记下），写入后记下新值；
// Cached = 0 是只按读回值做读改写的旧写法，用来复现开发板上的读数。Wrote 非空时回每笔写进去的整字。
static void
ShadowApply (const RKG_DISP_WIN_WRITE *W, uint32_t N, int Cached, uint32_t *Wrote)
{
  uint32_t I;

  for (I = 0u; I < N; I++) {
    uint32_t Slot = RkgDispCalcVop2CacheSlot(W[I].Off);
    uint32_t Cur = ShadowRead(W[I].Off);
    uint32_t New;

    if (Cached && Slot != RKG_DISP_VOP2_CACHE_NONE &&
        RkgDispCalcVop2CacheHit(gShadowCache[Slot], &Cur) == 0u) {
      gShadowCache[Slot] = RkgDispCalcVop2CacheEntry(Cur);
    }
    New = RkgDispCalcVop2Masked(Cur, W[I].Mask, W[I].Val);
    gShadowPend[(W[I].Off / 4u) % SHADOW_REGS] = New;
    if (Cached && Slot != RKG_DISP_VOP2_CACHE_NONE) {
      gShadowCache[Slot] = RkgDispCalcVop2CacheEntry(New);
    }
    if (Wrote != NULL) {
      Wrote[I] = New;
    }
  }
}

// 立即生效的提交：OVL_CTRL 的 bit28 置起时，写完整组立即取走；没有置起时不取，待生效值留着（选定的那个 VP
// 不出帧就一直留着）。注意 bit28 在生效值里算：驱动先把它写进 OVL_CTRL，后面的两笔才跟着立即生效。
static void
ShadowCommit (void)
{
  if ((gShadowLive[RKG_DISP_VOP2_OVL_CTRL / 4u] & RKG_DISP_VOP2_OVL_CTRL_REGDONE_IMD) == 0u) {
    return;
  }
  memcpy(gShadowLive, gShadowPend, sizeof(gShadowLive));
}

// VP 出帧：帧同步的写组在帧起点整组取走，与 bit28 无关。写表用例（AFBC、翻页）用它模拟"写完、下一帧生效"。
static void
ShadowFrame (void)
{
  memcpy(gShadowLive, gShadowPend, sizeof(gShadowLive));
}

// 写表执行之后、提交生效之后，逐笔读回该笔的寄存器，按该笔的掩码比该笔要写的值（同一寄存器的几笔掩码不重叠，
// 各比各的位）。回不一致的笔数，*First 回第一笔的下标（没有时回笔数）。
static uint32_t
ShadowAfbcMismatch (const RKG_DISP_MPO_CL_AFBC_PLAN *Plan, uint32_t *First)
{
  uint32_t Bad = 0u;
  uint32_t I;

  *First = Plan->Writes;
  for (I = 0u; I < Plan->Writes && I < RKG_DISP_MPO_CL_AFBC_WRITES; I++) {
    if ((ShadowRead(Plan->W[I].Off) & Plan->W[I].Mask) != (Plan->W[I].Val & Plan->W[I].Mask)) {
      if (Bad == 0u) {
        *First = I;
      }
      Bad++;
    }
  }
  return Bad;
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

static void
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

static void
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
static void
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
// DSP-MPO-CHECK ddi count：两个多平面 DDI 的计数归属与日志限频
// =====================================================================================================================
// 开发板的三种核对调用：
//   扩展模式一次给两个源：平面 0 源 0、平面 1 源 1，都是层 0；
//   源 0 单平面 1920×1080 被拒（拉伸质量 2）；
//   源 1 单平面的每帧翻页（核对与翻页同一张平面表）。
// 能力取开发板的读数：两个源都是 3 个平面、rgb 3、yuv 0、能力位 0x54。
// 源号另喂 SDK 的未定值 D3DDDI_ID_UNINITIALIZED（全 1）[SDK: shared/d3dukmdt.h D3DDDI_ID_UNINITIALIZED]。
static void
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

static void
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

static void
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

static void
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

static void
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

static void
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

static void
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

static void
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
static void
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

static void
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
static void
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

static void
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

static void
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
// DSP-MPO-POOL apply：混合槽划分的两笔怎么生效（置不置 OVL_CTRL bit28 两条路径）
// =====================================================================================================================
// 上下文建立时第一个口（VP2）可能没有被固件点亮（固件的接管跳过是正常路径），两个共享寄存器按 OVL_CTRL [31:30]
// 选定的那个 VP 的帧同步生效，那个 VP 不出帧时写进去的值留在影子寄存器里，本口 CFG_DONE 也不自清；软件却已经把
// 新值记进 OvlPortSel，池与混合器会按 1～3 算而硬件仍是 0～3。驱动的写法是置 OVL_CTRL 的 bit28（立即生效）、
// 把两笔一笔写完，再把 bit28 恢复成写前的值（恢复是本驱动的选择，后续的帧同步写组依赖它为 0；参考只置位、不恢复
// [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:857-880]）；读回不是
// 新值时丢掉两格的记录，下一次从硬件取。驱动文件带内核头，主机单测链不进来，这里用同一组常量与影子寄存器的模型
// 核对：两条路径做同一个提交，差别只在 OVL_CTRL 的 bit28 置没置起。
static void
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
// DSP-MPO-CHECK path map：叠加层的 ClipRect、路径缩放与复制模式回退
// =====================================================================================================================
static void
MpoTestRect (RKG_DISP_MPO_RECT *R, int32_t Left, int32_t Top, int32_t Right, int32_t Bottom)
{
  R->Left = Left;
  R->Top = Top;
  R->Right = Right;
  R->Bottom = Bottom;
}

static void
TestMpoPathMap (void)
{
  RKG_DISP_MPO_PATH_IN  In;
  RKG_DISP_MPO_PATH_OUT Out;
  RKG_DISP_WIN_GEOM     Geom;
  RKG_DISP_MPO_RECT     Src;
  RKG_DISP_MPO_RECT     Dst;
  uint32_t              R;

  Section("DSP-MPO-CHECK path map");
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 7680u,
                           3840u, 2160u, &Geom);
  Check(R == 1u && Geom.Plan.DstW == 3840u && Geom.Plan.DstH == 2160u,
        "path plan: desktop 1920x1080 to target 3840x2160");

  // 开发板实测：全屏视频 src/dst 0,0,1920,1080，目标 0 的有效区是 3840x2160。
  memset(&In, 0, sizeof(In));
  MpoTestRect(&In.Src, 0, 0, 1920, 1080);
  MpoTestRect(&In.Dst, 0, 0, 1920, 1080);
  In.ModeW = 1920u;
  In.ModeH = 1080u;
  In.Geom = &Geom;
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.ScreenW == 3840u && Out.ScreenH == 2160u,
        "board fullscreen: path map accepted, target screen %ux%u", Out.ScreenW, Out.ScreenH);
  Check(Out.Src.Left == 0 && Out.Src.Top == 0 && Out.Src.Right == 1920 && Out.Src.Bottom == 1080 &&
            Out.Dst.Left == 0 && Out.Dst.Top == 0 && Out.Dst.Right == 3840 && Out.Dst.Bottom == 2160,
        "board fullscreen: dst 0,0,3840,2160 (got %d,%d,%d,%d)", Out.Dst.Left, Out.Dst.Top, Out.Dst.Right,
        Out.Dst.Bottom);
  Check(Out.FactorX == 0x7FF7u && Out.FactorY == 0x7FF0u && Out.ModeX == RKG_DISP_SCALE_MODE_UP &&
            Out.ModeY == RKG_DISP_SCALE_MODE_UP,
        "board fullscreen: scale 0x7FF7 0x7FF0 (got 0x%04X 0x%04X)", Out.FactorX, Out.FactorY);

  // 开发板实测：浏览器窗口 src 0,0,1535,1004，dst 93,0,1628,1004。
  MpoTestRect(&In.Src, 0, 0, 1535, 1004);
  MpoTestRect(&In.Dst, 93, 0, 1628, 1004);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.Dst.Left == 186 && Out.Dst.Top == 0 && Out.Dst.Right == 3256 &&
            Out.Dst.Bottom == 2008,
        "board browser window: dst 186,0,3256,2008 (got %d,%d,%d,%d)", Out.Dst.Left, Out.Dst.Top, Out.Dst.Right,
        Out.Dst.Bottom);
  Check(Out.Src.Left == 0 && Out.Src.Top == 0 && Out.Src.Right == 1535 && Out.Src.Bottom == 1004 &&
            Out.FactorX == 0x7FF5u && Out.FactorY == 0x7FEFu,
        "board browser window: source unchanged, scale 0x7FF5 0x7FEF (got 0x%04X 0x%04X)", Out.FactorX,
        Out.FactorY);

  // 源与目标相同，且没有附加裁剪：输出与输入相同，两个轴都不缩放。
  RkgDispCalcGeomIdentity(1920u, 1080u, 7680u, &Geom);
  MpoTestRect(&In.Src, 0, 0, 1920, 1080);
  MpoTestRect(&In.Dst, 0, 0, 1920, 1080);
  In.Geom = &Geom;
  Src = In.Src;
  Dst = In.Dst;
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && memcmp(&Out.Src, &Src, sizeof(Src)) == 0 &&
            memcmp(&Out.Dst, &Dst, sizeof(Dst)) == 0 && Out.FactorX == 0u && Out.FactorY == 0u &&
            Out.ModeX == RKG_DISP_SCALE_MODE_NONE && Out.ModeY == RKG_DISP_SCALE_MODE_NONE,
        "same source and target: input rectangles and 1:1 modes are unchanged");

  // 1 像素源按参考算式回因子 0，不在既有因子函数的减 1 校准里下溢；窗口写表仍按最小尺寸拒绝。
  MpoTestRect(&In.Src, 0, 0, 1, 1);
  MpoTestRect(&In.Dst, 0, 0, 2, 2);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.FactorX == 0u && Out.FactorY == 0u &&
            Out.ModeX == RKG_DISP_SCALE_MODE_UP && Out.ModeY == RKG_DISP_SCALE_MODE_UP,
        "one-pixel source: scale factors are zero instead of underflowing");

  // ClipRect 先在源模式里裁源与目标，再套本路径的 2 倍映射。
  MpoTestRect(&In.Src, 0, 0, 1920, 1080);
  MpoTestRect(&In.Dst, 0, 0, 1920, 1080);
  R = RkgDispCalcPort0Geom(RKG_DISP_SCALE_WIN_CLUSTER, RKG_DISP_SCALE_STRETCHED, 1920u, 1080u, 7680u,
                           3840u, 2160u, &Geom);
  In.Geom = &Geom;
  MpoTestRect(&In.Clip, 480, 270, 1440, 810);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.Src.Left == 480 && Out.Src.Top == 270 && Out.Src.Right == 1440 &&
            Out.Src.Bottom == 810 && Out.Dst.Left == 960 && Out.Dst.Top == 540 && Out.Dst.Right == 2880 &&
            Out.Dst.Bottom == 1620,
        "clip before path mapping: src 480,270,1440,810 -> dst 960,540,2880,1620");

  // 垂直翻转时，屏上上边的裁剪对应源的下边；非对称裁剪能区分两种方向。
  MpoTestRect(&In.Clip, 0, 100, 1920, 700);
  In.FlipVertical = 1u;
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_OK && Out.Src.Top == 380 && Out.Src.Bottom == 980 && Out.Dst.Top == 200 &&
            Out.Dst.Bottom == 1400,
        "vertical flip clip: source uses the opposite rows (got src top/bottom %d/%d)", Out.Src.Top,
        Out.Src.Bottom);

  // 裁剪后为空：原因名 clip。
  In.FlipVertical = 0u;
  MpoTestRect(&In.Clip, 2000, 0, 2100, 100);
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_REJ_CLIP && strcmp(RkgDispCalcMpoPathName(R), "clip") == 0,
        "empty clip: rejected with reason clip");

  // 平面自身 5 倍，再经路径 2 倍，合计 10 倍：超过硬件 8 倍，原因名 scale。
  MpoTestRect(&In.Src, 0, 0, 100, 100);
  MpoTestRect(&In.Dst, 0, 0, 500, 500);
  memset(&In.Clip, 0, sizeof(In.Clip));
  R = RkgDispCalcMpoPathMap(&In, &Out);
  Check(R == RKG_DISP_MPO_PATH_REJ_SCALE && Out.Value == 10000u &&
            strcmp(RkgDispCalcMpoPathName(R), "scale") == 0,
        "10x combined scale: rejected with reason scale and value %u", Out.Value);

  // 复制源（掩码 0x3、0x5、0x6、0x7）多于 1 个平面或含叠加层时拒绝，原因名 clone，单平面桌面层放行；
  // 单目标 HDMI（0x1、0x2）、空掩码（0x0）与越界单目标不因复制拒绝。开发板实测双 HDMI 复制拒绝行为 value 3 (0x00000003)、
  // targets 0 and 1。
  Check(RkgDispCalcMpoCloneReject(0x3u, 1u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x3u), "targets 0 and 1") == 0,
        "clone 0x3 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x3u));
  Check(RkgDispCalcMpoCloneReject(0x5u, 1u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x5u), "targets 0 and 2") == 0,
        "clone 0x5 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x5u));
  Check(RkgDispCalcMpoCloneReject(0x6u, 1u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x6u), "targets 1 and 2") == 0,
        "clone 0x6 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x6u));
  Check(RkgDispCalcMpoCloneReject(0x7u, 1u) == 1u && RkgDispCalcMpoCloneReject(0x7u, 2u) == 1u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x7u), "targets 0, 1 and 2") == 0,
        "clone 0x7 with overlay: rejected with reason clone and \"%s\"", RkgDispCalcMpoCloneTargetsName(0x7u));
  Check(RkgDispCalcMpoCloneReject(0x3u, 0u) == 0u && RkgDispCalcMpoCloneReject(0x5u, 0u) == 0u &&
            RkgDispCalcMpoCloneReject(0x6u, 0u) == 0u && RkgDispCalcMpoCloneReject(0x7u, 0u) == 0u,
        "clone 0x3/0x5/0x6/0x7 primary plane only: accepted");
  Check(RkgDispCalcMpoCloneReject(0x0u, 0u) == 0u && RkgDispCalcMpoCloneReject(0x0u, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0x1u, 1u) == 0u && RkgDispCalcMpoCloneReject(0x2u, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0x4u, 1u) == 0u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x0u), "none") == 0 &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0x4u), "none") == 0,
        "masks 0x0/0x1/0x2/0x4: not rejected as clone");
  Check(RkgDispCalcMpoCloneReject(0x8u, 1u) == 0u && RkgDispCalcMpoCloneReject(0x9u, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0xAu, 1u) == 0u && RkgDispCalcMpoCloneReject(0xCu, 1u) == 0u &&
            RkgDispCalcMpoCloneReject(0xBu, 1u) == 1u && RkgDispCalcMpoCloneReject(0xDu, 1u) == 1u &&
            RkgDispCalcMpoCloneReject(0xEu, 1u) == 1u && RkgDispCalcMpoCloneReject(0xFFFFFFFFu, 1u) == 1u &&
            RkgDispCalcMpoCloneReject(0xFFFFFFFFu, 0u) == 0u &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0xBu), "targets 0 and 1") == 0 &&
            strcmp(RkgDispCalcMpoCloneTargetsName(0xFFFFFFFFu), "targets 0, 1 and 2") == 0,
        "out-of-range mask bits: masked to valid targets 0..2");

  // 源单独接目标 2（掩码 0x4，含源 2 及单屏/扩展下的源 0、源 1）：VP0 仅分配 CLUSTER0 作 1:1 桌面扫描，无叠加窗口。
  {
    RKG_DISP_MPO_SRC_PORT_IN SpIn;
    RKG_DISP_MPO_SRC_PORT    SpOut;
    RKG_DISP_MPO_PLANE_IN    DpP;
    RKG_DISP_MPO_CHECK3      DpOut;
    uint32_t                 s;

    // 源 0 单屏驱动目标 2（Feed 全未命中 HDMI 口、TargetMask = 0x4）与双屏扩展（源 0 -> 口 0，源 1 -> 目标 2）：
    // RkgDispCalcMpoSourcePort 对单接目标 2 的源返回 NOPORT，不误分配 HDMI 口的叠加池。
    memset(&SpIn, 0, sizeof(SpIn));
    SpIn.Source = 0u;
    SpIn.Feed[0] = RKG_DISP_FEED_NONE;
    SpIn.Feed[1] = RKG_DISP_FEED_NONE;
    SpIn.TargetMask = 0x4u;
    R = RkgDispCalcMpoSourcePort(&SpIn, &SpOut);
    Check(R == RKG_DISP_MPO_SRC_PORT_NOPORT && SpOut.Port == RKG_DISP_MPO_PORT_NONE && SpOut.FromFeed == 0u,
          "source 0 feeding target 2 only (mask 0x4): no hdmi port pool");
    SpIn.Source = 1u;
    SpIn.Feed[0] = 0u;
    SpIn.Feed[1] = RKG_DISP_FEED_NONE;
    SpIn.TargetMask = 0x4u;
    R = RkgDispCalcMpoSourcePort(&SpIn, &SpOut);
    Check(R == RKG_DISP_MPO_SRC_PORT_NOPORT && SpOut.Port == RKG_DISP_MPO_PORT_NONE,
          "extend hdmi0 + dp2 (source 1 mask 0x4): source 1 has no hdmi port pool");

    // RkgDispCalcMpoDpOnlySource：源 2 恒为 1；源 0、1 仅在有效掩码为 0x4 时为 1；越界源号为 0。
    Check(RkgDispCalcMpoDpOnlySource(2u, 0x4u) == 1u && RkgDispCalcMpoDpOnlySource(2u, 0x0u) == 1u &&
              RkgDispCalcMpoDpOnlySource(0u, 0x4u) == 1u && RkgDispCalcMpoDpOnlySource(1u, 0x4u) == 1u &&
              RkgDispCalcMpoDpOnlySource(0u, 0xCu) == 1u,
          "dp-only source: sources 0, 1 (mask 0x4) and source 2 recognized");
    Check(RkgDispCalcMpoDpOnlySource(0u, 0x0u) == 0u && RkgDispCalcMpoDpOnlySource(0u, 0x1u) == 0u &&
              RkgDispCalcMpoDpOnlySource(1u, 0x2u) == 0u && RkgDispCalcMpoDpOnlySource(0u, 0x3u) == 0u &&
              RkgDispCalcMpoDpOnlySource(0u, 0x5u) == 0u && RkgDispCalcMpoDpOnlySource(1u, 0x6u) == 0u &&
              RkgDispCalcMpoDpOnlySource(0u, 0x7u) == 0u && RkgDispCalcMpoDpOnlySource(0u, 0xDu) == 0u &&
              RkgDispCalcMpoDpOnlySource(3u, 0x4u) == 0u && RkgDispCalcMpoDpOnlySource(0xFFFFFFFFu, 0x4u) == 0u,
          "dp-only source: hdmi, clone, empty and out-of-range sources return 0");

    // RkgDispCalcMpoDpTargetReject：源 0、1、2 接 0x4 时单平面层 0 放行，多平面返回 REJ_COUNT，非 0 层返回 REJ_LAYER。
    for (s = 0u; s < RKG_DISP_SRC_COUNT; s++) {
      Check(RkgDispCalcMpoDpTargetReject(s, 0x4u, 1u, 0u) == RKG_DISP_MPO_DP_OK &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 0u, 0u) == RKG_DISP_MPO_DP_OK,
            "source %u mask 0x4: 0/1 plane on layer 0 passes target-2 gate", (unsigned)s);
      Check(RkgDispCalcMpoDpTargetReject(s, 0x4u, 2u, 0u) == RKG_DISP_MPO_DP_REJ_COUNT &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 2u, 1u) == RKG_DISP_MPO_DP_REJ_COUNT &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 3u, 2u) == RKG_DISP_MPO_DP_REJ_COUNT,
            "source %u mask 0x4: 2..3 planes rejected (REJ_COUNT)", (unsigned)s);
      Check(RkgDispCalcMpoDpTargetReject(s, 0x4u, 1u, 1u) == RKG_DISP_MPO_DP_REJ_LAYER &&
                RkgDispCalcMpoDpTargetReject(s, 0x4u, 1u, 2u) == RKG_DISP_MPO_DP_REJ_LAYER,
            "source %u mask 0x4: single plane on layer 1/2 rejected (REJ_LAYER)", (unsigned)s);
    }
    Check(RkgDispCalcMpoDpTargetReject(0u, 0x1u, 2u, 1u) == RKG_DISP_MPO_DP_OK &&
              RkgDispCalcMpoDpTargetReject(1u, 0x2u, 2u, 1u) == RKG_DISP_MPO_DP_OK &&
              strcmp(RkgDispCalcMpoDpTargetRejectWhy(RKG_DISP_MPO_DP_REJ_COUNT),
                     "target 2 (displayport) has no overlay plane: only the primary plane is accepted") == 0 &&
              strcmp(RkgDispCalcMpoDpTargetRejectWhy(RKG_DISP_MPO_DP_REJ_LAYER),
                     "target 2 (displayport) has no overlay plane: layer 0 is the only layer") == 0 &&
              strcmp(RkgDispCalcMpoDpTargetRejectWhy(99u), "unknown") == 0,
          "target-2 reject strings and non-dp masks verified");

    // RkgDispCalcMpoDpPrimaryCheck：按开发板实测桌面平面原值（1920x1080、格式 21、旋转 1、拉伸质量 2、白点 0、
    // 混合 1、翻转 0）逐源核对 CLUSTER0 的 1:1 放行与越界/缩放/旋转/未指定枚举值拒绝，并核对 HDR 输出色彩空间 12。
    for (s = 0u; s < RKG_DISP_SRC_COUNT; s++) {
      PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
      DpP.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
      DpP.Blend = RKG_DISP_MPO_BLEND_ALPHA;
      DpP.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
      DpP.SdrWhiteLevel = 0u;
      R = RkgDispCalcMpoDpPrimaryCheck(s, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut);
      Check(R == RKG_DISP_MPO_CHK_OK && DpOut.Planes == 1u,
            "source %u target 2 primary (board 1920x1080 AFBC): accepted", (unsigned)s);
    }
    // 线性 8 位与 10 位 AFBC 放行；10 位线性拒绝；输出色彩空间 12（HDR）时 10 位 AFBC 配平面 12 放行、平面 0 拒绝。
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.StretchQuality = 0u;                        // 1:1 下未指定拉伸质量 0 放行
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OK,
          "target 2 primary linear 32-bit with StretchQuality 0: accepted");
    DpP.Format = RKG_DISP_MPO_FMT_A2B10G10R10;
    DpP.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OK,
          "target 2 primary 10-bit AFBC on cluster0 (SDR): accepted");
    DpP.ColorSpace = 12u;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, 12u, &DpP, &DpOut) == RKG_DISP_MPO_CHK_OK,
          "target 2 primary 10-bit AFBC on cluster0 (HDR output 12, plane 12): accepted");
    DpP.ColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, 12u, &DpP, &DpOut) == RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_COLOR_SPACE && DpOut.Value == 0u,
          "target 2 primary HDR output 12 with SDR plane 0: rejected");
    DpP.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_FORMAT && DpOut.Value == RKG_DISP_MPO_FMT_A2B10G10R10,
          "target 2 primary 10-bit linear: rejected (Format %u)", DpOut.Value);

    // 层 0 裁剪、缩放、偏移与附加裁剪：CLUSTER0 仅整幅 1:1 写，一律拒绝。
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.SrcRight = 1280;
    DpP.SrcBottom = 720;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_SRC_RIGHT && DpOut.Value == 1280u,
          "target 2 primary cropped SrcRect: rejected (field %s, value %u)",
          RkgDispCalcMpoFieldName(DpOut.Field), DpOut.Value);
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.AllocWidth = 1280u;
    DpP.AllocHeight = 720u;
    DpP.SrcRight = 1280;
    DpP.SrcBottom = 720;
    Check(RkgDispCalcMpoDpPrimaryCheck(1u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_SCALE && DpOut.Value == 1500u,
          "target 2 primary 1280x720 -> 1920x1080 stretch: rejected (scale %u/1000)", DpOut.Value);
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.ClipRight = 960;
    DpP.ClipBottom = 540;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_DST_RIGHT && DpOut.Value == 960u,
          "target 2 primary sub-rect ClipRect: rejected (value %u)", DpOut.Value);
    DpP.ClipRight = 1920;
    DpP.ClipBottom = 1080;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OK,
          "target 2 primary full-mode ClipRect: accepted");

    // SDK 枚举未定/未指定值与边界：旋转 0、翻转 1、混合 2、颜色空间 12/0xFFFFFFFF（在 SDR 输出 0 下）、拉伸质量 3、关平面与空指针。
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.Rotation = 0u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_ROTATION && DpOut.Value == 0u,
          "target 2 primary uninitialized rotation 0: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.FlipFlags = RKG_DISP_MPO_FLIP_VERTICAL;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_FLIP,
          "target 2 primary vertical flip: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.Blend = 2u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_BLEND && DpOut.Value == 2u,
          "target 2 primary blend 2: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.ColorSpace = 12u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_COLOR_SPACE && DpOut.Value == 12u,
          "target 2 primary HDR color space 12 on SDR output: rejected");
    DpP.ColorSpace = 0xFFFFFFFFu;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_COLOR_SPACE,
          "target 2 primary color space 0xFFFFFFFF: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.StretchQuality = 3u;
    Check(RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_STRETCH && DpOut.Value == 3u,
          "target 2 primary StretchQuality 3: rejected");
    PlaneDefault(&DpP, 0u, RKG_DISP_WIN_CLUSTER0);
    DpP.Enabled = 0u;
    Check(RkgDispCalcMpoDpPrimaryCheck(2u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_OFF && DpOut.Planes == 0u,
          "target 2 primary disabled plane: returns CHK_OFF");
    Check(RkgDispCalcMpoDpPrimaryCheck(3u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, &DpOut) ==
              RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_SOURCE &&
              RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, NULL, &DpOut) ==
                  RKG_DISP_MPO_CHK_REJECT &&
              DpOut.Field == RKG_DISP_MPO_F_PARAM &&
              RkgDispCalcMpoDpPrimaryCheck(0u, 1920u, 1080u, RKG_DISP_MPO_CS_RGB_FULL_G22_P709, &DpP, NULL) ==
                  RKG_DISP_MPO_CHK_REJECT,
          "target 2 primary out-of-range source and null pointers: rejected");
  }

  // 两组开发板实测输入再过一遍核对与 AFBC Cluster 写表，检查最终寄存器而非仅检查映射输出。
  {
    static const struct {
      int32_t  SrcW;
      int32_t  SrcH;
      int32_t  DstLeft;
      int32_t  WantLeft;
      int32_t  WantRight;
      uint32_t FactorX;
      uint32_t FactorY;
    } Cases[2] = {
      { 1920, 1080, 0, 0, 3840, 0x7FF7u, 0x7FF0u },
      { 1535, 1004, 93, 186, 3256, 0x7FF5u, 0x7FEFu },
    };
    RKG_DISP_MPO_POOL_IN   PoolIn;
    RKG_DISP_MPO_POOL      Pool;
    RKG_DISP_MPO_CHECK3_IN CheckIn;
    RKG_DISP_MPO_CHECK3    CheckOut;
    RKG_DISP_MPO_PLANE_IN  Plane;
    RKG_DISP_MPO_PLANE_IN  Mapped;
    RKG_DISP_MPO_CL_AFBC_IN AfIn;
    RKG_DISP_MPO_OV_PLAN   Plan;
    uint32_t               ScreenW = 0u;
    uint32_t               ScreenH = 0u;
    uint32_t               WantSt;
    uint32_t               WantInfo;
    uint32_t               i;

    memset(&PoolIn, 0, sizeof(PoolIn));
    PoolIn.LayerSel = MPO_LS_P0_CL2;
    PoolIn.PortSel = MPO_PS_A;
    PoolIn.Port = RKG_DISP_PORT0;
    PoolIn.Mpo = 1u;
    PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP0;
    PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
    RkgDispCalcMpoPool(&PoolIn, &Pool);
    for (i = 0u; i < 2u; i++) {
      PlaneDefault(&Plane, 1u, Pool.Overlay.Win);
      Plane.Layout = RKG_DISP_MPO_LAYOUT_AFBC;
      Plane.AllocWidth = (uint32_t)Cases[i].SrcW;
      Plane.AllocHeight = (uint32_t)Cases[i].SrcH;
      Plane.Pitch = (uint32_t)Cases[i].SrcW * 4u;
      Plane.SrcRight = Cases[i].SrcW;
      Plane.SrcBottom = Cases[i].SrcH;
      Plane.DstLeft = Cases[i].DstLeft;
      Plane.DstRight = Cases[i].DstLeft + Cases[i].SrcW;
      Plane.DstBottom = Cases[i].SrcH;
      Plane.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
      Plane.SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
      memset(&CheckIn, 0, sizeof(CheckIn));
      CheckIn.Source = 0u;
      CheckIn.ModeWidth = 1920u;
      CheckIn.ModeHeight = 1080u;
      CheckIn.OutputColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
      CheckIn.PlaneCount = 1u;
      CheckIn.Planes = &Plane;
      CheckIn.Pool = &Pool;
      CheckIn.DeskGeom = &Geom;
      R = RkgDispCalcMpoCheck3(&CheckIn, &CheckOut);
      Check(R == RKG_DISP_MPO_CHK_OK && CheckOut.Planes == 1u,
            "board case %u: check accepts the scaled AFBC overlay", (unsigned)i);
      R = RkgDispCalcMpoOverlayPath(&Plane, &Geom, 1920u, 1080u, &Mapped, &ScreenW, &ScreenH);
      Check(R == RKG_DISP_MPO_PATH_OK && Mapped.DstLeft == Cases[i].WantLeft &&
                Mapped.DstRight == Cases[i].WantRight && Mapped.DstBottom == Cases[i].SrcH * 2,
            "board case %u: mapped dst %d,0,%d,%d", (unsigned)i, Mapped.DstLeft, Mapped.DstRight,
            Mapped.DstBottom);
      memset(&AfIn, 0, sizeof(AfIn));
      AfIn.Window = Pool.Overlay.Win;
      AfIn.Format = Mapped.Format;
      AfIn.YrgbId = Pool.Overlay.YrgbId;
      AfIn.UvId = Pool.Overlay.UvId;
      AfIn.BufW = Mapped.AllocWidth;
      AfIn.BufH = Mapped.AllocHeight;
      AfIn.SrcLeft = Mapped.SrcLeft;
      AfIn.SrcTop = Mapped.SrcTop;
      AfIn.SrcW = (uint32_t)(Mapped.SrcRight - Mapped.SrcLeft);
      AfIn.SrcH = (uint32_t)(Mapped.SrcBottom - Mapped.SrcTop);
      AfIn.ScreenW = ScreenW;
      AfIn.ScreenH = ScreenH;
      AfIn.DstLeft = Mapped.DstLeft;
      AfIn.DstTop = Mapped.DstTop;
      AfIn.DstRight = Mapped.DstRight;
      AfIn.DstBottom = Mapped.DstBottom;
      AfIn.Pa = RKG_DISP_MPO_CHECK_PA;
      AfIn.Encoding = RKG_DISP_MPO_WIRE_RGB;
      R = RkgDispCalcMpoClusterAfbcWrites(&AfIn, &Plan.A);
      WantSt = (uint32_t)Cases[i].WantLeft;
      WantInfo = (uint32_t)(Cases[i].WantRight - Cases[i].WantLeft - 1) |
                 ((uint32_t)(Cases[i].SrcH * 2 - 1) << 16);
      Check(R == RKG_DISP_MPO_CL_OK && Plan.A.DspSt == WantSt && Plan.A.DspInfo == WantInfo,
            "board case %u: AFBC DSP_ST 0x%08X DSP_INFO 0x%08X", (unsigned)i, Plan.A.DspSt, Plan.A.DspInfo);
      Check(Plan.A.SclFactor == (Cases[i].FactorX | (Cases[i].FactorY << 16)),
            "board case %u: AFBC scale 0x%08X", (unsigned)i, Plan.A.SclFactor);
    }
  }
}

// =====================================================================================================================
// DSP-MPO-YUV yuv format：YUV 平面的格式表
// =====================================================================================================================
// 期望值取自"分配格式 → 格式码、抽样倍数、平面数、亮度每像素字节、UV 交换"的表：NV12 与 YUY2 是 Windows 有的两种
// 分配格式，格式码与 UV 交换取主线 vop2_convert_format 与 vop2_win_uv_swap 的取值。
static void
TestMpoYuvFormat (void)
{
  RKG_DISP_MPO_YUV_FMT F;
  uint32_t             R;
  uint32_t             I;
  static const uint32_t NotYuv[] = { 21u, 22u, 32u, 31u, 0x59565955u, 100u, 0u };

  Section("DSP-MPO-YUV yuv format");

  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_NV12, &F);
  Check(R == 1u && F.Format == 0x3231564Eu && F.Code == 0x04u && F.HSub == 2u && F.VSub == 2u && F.Planes == 2u &&
            F.LumaBytes == 1u && F.UvSwap == 1u && strcmp(F.Name, "NV12") == 0 && F.Why == NULL,
        "NV12 (0x3231564E): code 0x%02X, hsub %u, vsub %u, %u plane(s), %u luma byte(s), uv swap %u, name \"%s\"",
        F.Code, F.HSub, F.VSub, F.Planes, F.LumaBytes, F.UvSwap, F.Name);
  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_YUY2, &F);
  Check(R == 1u && F.Format == 0x32595559u && F.Code == 0x0Au && F.HSub == 2u && F.VSub == 1u && F.Planes == 1u &&
            F.LumaBytes == 2u && F.UvSwap == 1u && strcmp(F.Name, "YUY2") == 0 && F.Why == NULL,
        "YUY2 (0x32595559): code 0x%02X, hsub %u, vsub %u, %u plane(s), %u luma byte(s), uv swap %u, name \"%s\"",
        F.Code, F.HSub, F.VSub, F.Planes, F.LumaBytes, F.UvSwap, F.Name);
  // P010 收不了，原因写样点的位宽与窗口能读的格式
  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_P010, &F);
  Check(R == 0u && F.Why != NULL &&
            strcmp(F.Why, "p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only") == 0,
        "P010: rejected, reason \"%s\"", (F.Why != NULL) ? F.Why : "");
  // 不是 YUV 的格式（21、22、32 三种 RGB、31、UYVY、AYUV 的 DXGI 值 100、0）：回 0 且不给原因，调用方按"格式"一条拒
  for (I = 0u; I < (uint32_t)(sizeof(NotYuv) / sizeof(NotYuv[0])); I++) {
    R = RkgDispCalcMpoYuvFormat(NotYuv[I], &F);
    Check(R == 0u && F.Why == NULL, "format %u (0x%08X) is not a YUV table entry: rejected without a reason",
          NotYuv[I], NotYuv[I]);
  }
  Check(RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_NV12, NULL) == 0u, "a null output: rejected without a crash");
}

// =====================================================================================================================
// DSP-MPO-YUV yuv csc：平面颜色空间到窗口矩阵的选择
// =====================================================================================================================
// 输出 SDR 时颜色空间 0～24 的结论。收下的四项对应四个矩阵：5、7 BT601F、6 BT601L、8 BT709L；9、10、11、13、15、16
// 各有原因，18、19 是 HLG，22～24 是 G24；RGB 的三项与 4 是"不是 YCbCr"。
#define M30_WHY_RGB   "a yuv plane needs a ycbcr color space"
#define M30_WHY_709F  "full-range bt.709 has no esmart matrix"
#define M30_WHY_2020  "bt.2020 primaries need a gamut conversion"
#define M30_WHY_2084  "an st 2084 plane needs an hdr output"
#define M30_WHY_HLG   "hlg has no conversion in the esmart window"
#define M30_WHY_G24   "a gamma 2.4 plane differs from the output transfer function"
#define M30_WHY_SDR   "an sdr plane on an hdr output needs tone mapping"
#define M30_WHY_WIRE  "the plane matrix differs from the ycbcr wire matrix"
#define M30_WHY_OUT   "output color space takes no yuv plane"

static void
TestMpoYuvCsc (void)
{
  static const struct {
    uint32_t    Cs;
    uint32_t    Ok;
    uint32_t    Csc;      // 收下时写进 CTRL0 [3:2] 的矩阵
    const char *Why;
  } Sdr[25] = {
      { 0u, 0u, 0u, M30_WHY_RGB },  { 1u, 0u, 0u, M30_WHY_RGB },  { 2u, 0u, 0u, M30_WHY_RGB },
      { 3u, 0u, 0u, M30_WHY_RGB },  { 4u, 0u, 0u, M30_WHY_RGB },  { 5u, 1u, 2u, NULL },
      { 6u, 1u, 0u, NULL },         { 7u, 1u, 2u, NULL },         { 8u, 1u, 1u, NULL },
      { 9u, 0u, 0u, M30_WHY_709F }, { 10u, 0u, 0u, M30_WHY_2020 }, { 11u, 0u, 0u, M30_WHY_2020 },
      { 12u, 0u, 0u, M30_WHY_RGB }, { 13u, 0u, 0u, M30_WHY_2084 }, { 14u, 0u, 0u, M30_WHY_RGB },
      { 15u, 0u, 0u, M30_WHY_2020 }, { 16u, 0u, 0u, M30_WHY_2084 }, { 17u, 0u, 0u, M30_WHY_RGB },
      { 18u, 0u, 0u, M30_WHY_HLG }, { 19u, 0u, 0u, M30_WHY_HLG }, { 20u, 0u, 0u, M30_WHY_RGB },
      { 21u, 0u, 0u, M30_WHY_RGB }, { 22u, 0u, 0u, M30_WHY_G24 }, { 23u, 0u, 0u, M30_WHY_G24 },
      { 24u, 0u, 0u, M30_WHY_G24 },
  };
  RKG_DISP_MPO_YUV_CSC_IN In;
  RKG_DISP_MPO_YUV_CSC    Out;
  uint32_t                Ctrl0;
  uint32_t                I;
  uint32_t                Bad;
  uint32_t                R;

  Section("DSP-MPO-YUV yuv csc");

  // ---- 输出 SDR（0）、线路 RGB：0～24 逐个核结论、原因串与 CTRL0 ----
  memset(&In, 0, sizeof(In));
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In.Encoding = RKG_DISP_MPO_WIRE_RGB;
  Bad = 0u;
  for (I = 0u; I < 25u; I++) {
    In.ColorSpace = Sdr[I].Cs;
    R = RkgDispCalcMpoYuvCsc(&In, &Out);
    Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << RKG_DISP_WIN_CTRL0_CSC_SHIFT)) : 0u;
    if ((Sdr[I].Ok != 0u) ? (R != RKG_DISP_MPO_YUV_OK || Out.Y2r != 1u || Out.Csc != Sdr[I].Csc || Out.Why != NULL ||
                             Ctrl0 != (0x1u | (Sdr[I].Csc << 2)))
                          : (R != RKG_DISP_MPO_YUV_REJ || Out.Y2r != 0u || Out.Why == NULL ||
                             strcmp(Out.Why, Sdr[I].Why) != 0)) {
      Bad++;
      printf("        cs %u: result %u, y2r %u, csc %u, ctrl0 0x%08X, reason \"%s\"\n", Sdr[I].Cs, R, Out.Y2r, Out.Csc,
             Ctrl0, (Out.Why != NULL) ? Out.Why : "");
    }
  }
  Check(Bad == 0u, "output 0 (SDR) on an RGB wire: color spaces 0..24 take the four esmart matrices or give their "
        "reason (%u wrong)", Bad);
  // CUSTOM（0xFFFFFFFF）与大于 24 的值：不是 YCbCr
  In.ColorSpace = 0xFFFFFFFFu;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_RGB) == 0,
        "CUSTOM color space (0xFFFFFFFF): rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.ColorSpace = 30u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_RGB) == 0,
        "color space 30 (above the enum): rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  // CTRL0 的四个值：BT601L 0x1、BT709L 0x5、BT601F 0x9、BT2020 0xD（CTRL0 = 1 | (CSC << 2)，CSC 取 RKG_DISP_CSC_*）
  Check((0x1u | (RKG_DISP_CSC_BT601L << 2)) == 0x00000001u && (0x1u | (RKG_DISP_CSC_BT709L << 2)) == 0x00000005u &&
            (0x1u | (RKG_DISP_CSC_BT601F << 2)) == 0x00000009u && (0x1u | (RKG_DISP_CSC_BT2020 << 2)) == 0x0000000Du,
        "ctrl0 values: bt601l 0x1, bt709l 0x5, bt601f 0x9, bt2020 0xD");

  // ---- 输出 HDR10（12）、线路 RGB：收 13 与 16（BT2020），SDR 的平面拒 ----
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  In.ColorSpace = 13u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << 2)) : 0u;
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Y2r == 1u && Out.Csc == RKG_DISP_CSC_BT2020 && Ctrl0 == 0x0000000Du,
        "output 12, color space 13: ctrl0 0x%08X (bt2020)", Ctrl0);
  In.ColorSpace = 16u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Csc == RKG_DISP_CSC_BT2020, "output 12, color space 16: bt2020");
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_SDR) == 0,
        "output 12, color space 8: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.ColorSpace = 5u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_SDR) == 0,
        "output 12, color space 5: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");

  // ---- 线路 YCbCr：矩阵相同才直通（CTRL0 写 0），不同就拒 ----
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In.Encoding = RKG_DISP_WIRE_YUV444;
  In.WireCsc = RKG_DISP_CSC_BT709L;
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << 2)) : 0u;
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Y2r == 0u && Out.Csc == 0u && Ctrl0 == 0u,
        "yuv444 wire (bt709l), color space 8: passed through (ctrl0 0x%08X)", Ctrl0);
  In.ColorSpace = 6u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_WIRE) == 0,
        "yuv444 wire (bt709l), color space 6 (bt601l): rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G2084_P2020;
  In.Encoding = RKG_DISP_WIRE_YUV420;
  In.WireCsc = RKG_DISP_CSC_BT2020;
  In.ColorSpace = 16u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_OK && Out.Y2r == 0u && Out.Csc == 0u,
        "yuv420 wire (bt2020), color space 16: passed through");

  // ---- 输出既不是 0 也不是 12：拒 ----
  In.OutputColorSpace = 1u;
  In.Encoding = RKG_DISP_MPO_WIRE_RGB;
  In.WireCsc = 0u;
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_OUT) == 0,
        "output color space 1: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  Check(RkgDispCalcMpoYuvCsc(NULL, &Out) == RKG_DISP_MPO_YUV_REJ && RkgDispCalcMpoYuvCsc(&In, NULL) ==
            RKG_DISP_MPO_YUV_REJ,
        "a null input or output: rejected without a crash");

  // ---- 开发板实测的两组输入 ----
  // 两个口的线路编码与输出色彩空间（扩展模式）：
  //   日志原文：wire port1: rgb 8-bit, cs 0 (g22_p709)    /  wire port0: not written by the driver, cs 0 (g22_p709)
  // 平面颜色空间 0（现有 RGB 叠加平面的值）在 YUV 函数里按第 1 条拒；换成 8（H.264 的限幅 BT.709）收下。
  In.OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In.Encoding = RKG_DISP_MPO_WIRE_RGB;
  In.ColorSpace = 0u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Check(R == RKG_DISP_MPO_YUV_REJ && Out.Why != NULL && strcmp(Out.Why, M30_WHY_RGB) == 0,
        "board wire (rgb 8-bit, cs 0), plane color space 0: rejected, reason \"%s\"", (Out.Why != NULL) ? Out.Why : "");
  In.ColorSpace = 8u;
  R = RkgDispCalcMpoYuvCsc(&In, &Out);
  Ctrl0 = (Out.Y2r != 0u) ? (0x1u | (Out.Csc << 2)) : 0u;
  Check(R == RKG_DISP_MPO_YUV_OK && Ctrl0 == 0x00000005u,
        "board wire (rgb 8-bit, cs 0), plane color space 8: ctrl0 0x%08X (bt709l, the board value)", Ctrl0);
}

// =====================================================================================================================
// DSP-MPO-YUV yuv win：Esmart 窗口扫 YUV 平面时的 14 笔写表
// =====================================================================================================================
// 期望值按下面的规则推出：缩放因子照 RkgDispCalcScaleFactor，色度一组照主线 vop2_setup_scale 的
// cbcr 分支，色度地址照厂商内核 vop2_plane_atomic_update。
static void
YuvWinBase (RKG_DISP_MPO_WIN_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->Window = RKG_DISP_WIN_ESMART0;               // 第二个口的叠加窗口（0x1800），总线 0
  In->Format = RKG_DISP_MPO_FMT_NV12;
  In->YrgbId = 0x0Au;                              // ESMART0 的读通道号（池的读通道号表）
  In->UvId = 0x0Bu;
  In->Bus = 0u;
  In->Y2r = 1u;
  In->YuvCsc = RKG_DISP_CSC_BT709L;                // 输出 SDR、平面颜色空间 8
  In->Pitch = 2048u;                               // 解码表面：行距 2048，高度按 64 对齐（1088 行）
  In->ChromaOffset = 0x220000ull;                  // 2048 × 1088
  In->Pa = 0xDF409000ull;
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->SrcRight = 1920;
  In->SrcBottom = 1080;
  In->DstRight = 1920;
  In->DstBottom = 1080;
  In->BufW = 1920u;
  In->BufH = 1080u;
}

// 一笔写是不是（偏移、掩码、值）三样都对
static uint32_t
YuvWriteIs (const RKG_DISP_MPO_WIN_PLAN *P, uint32_t I, uint32_t Off, uint32_t Mask, uint32_t Val)
{
  return (P->W[I].Off == Off && P->W[I].Mask == Mask && P->W[I].Val == Val) ? 1u : 0u;
}

static void
TestMpoYuvWin (void)
{
  static const uint32_t      OffA[RKG_DISP_MPO_WIN_YUV_WRITES] = {
      0x1834u, 0x1838u, 0x1830u, 0x1804u, 0x1810u, 0x181Cu, 0x1814u,
      0x1818u, 0x1820u, 0x1824u, 0x1828u, 0x1810u, 0x1800u, 0x1808u,
  };
  // 手写的 NV16 与 NV24 描述：Windows 没有这两种分配格式，只用来核对写表按描述工作
  static const RKG_DISP_MPO_YUV_FMT Nv16 = { 0u, 0x05u, 2u, 1u, 2u, 1u, 1u, "NV16", NULL };
  static const RKG_DISP_MPO_YUV_FMT Nv24 = { 0u, 0x06u, 1u, 1u, 2u, 1u, 1u, "NV24", NULL };
  RKG_DISP_MPO_WIN_IN    In;
  RKG_DISP_MPO_WIN_PLAN  Plan;
  RKG_DISP_MPO_YUV_FMT   Fmt;
  uint64_t               Span;
  uint32_t               Field;
  int32_t                Value;
  uint32_t               R;
  uint32_t               I;
  uint32_t               Bad;

  Section("DSP-MPO-YUV yuv win");

  // ---- A：NV12 1920×1080、行距 2048、解码表面、ESMART0、1:1 ----
  YuvWinBase(&In);
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.Writes == RKG_DISP_MPO_WIN_YUV_WRITES,
        "A nv12 1920x1080 on esmart0: ok, %u writes", Plan.Writes);
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_MPO_WIN_YUV_WRITES; I++) {
    Bad += (Plan.W[I].Off == OffA[I]) ? 0u : 1u;
  }
  Check(Bad == 0u, "A write order: scl_factor_yrgb, scl_factor_cbcr, scl_ctrl, ctrl1, fmt, vir, yrgb_mst, "
        "cbcr_mst, act, dsp_info, dsp_st, win_en, ctrl0, axi_ctrl (%u wrong)", Bad);
  Check(YuvWriteIs(&Plan, 0u, 0x1834u, RKG_DISP_LAYER_ANY, 0x00000000u),
        "A scl_factor_yrgb 0x%08X (1:1)", Plan.W[0].Val);
  Check(YuvWriteIs(&Plan, 1u, 0x1838u, RKG_DISP_LAYER_ANY, 0x7FE17FEEu),
        "A scl_factor_cbcr 0x%08X (cfy 32737, cfx 32750; chroma src 960x540)", Plan.W[1].Val);
  Check(YuvWriteIs(&Plan, 2u, 0x1830u, 0x000FFFFFu, 0x00005544u),
        "A scl_ctrl 0x%08X (yrgb 1:1, cbcr 2x up, bilinear both)", Plan.W[2].Val);
  Check(YuvWriteIs(&Plan, 3u, 0x1804u, 0x8001F1F0u, 0x0000B0A0u),
        "A ctrl1 0x%08X (no mirror, yrgb 0x0A, uv 0x0B)", Plan.W[3].Val);
  Check(YuvWriteIs(&Plan, 4u, 0x1810u, 0x00014F3Eu, 0x00010008u) && Plan.FormatCode == 0x04u,
        "A region0_ctrl format 0x%08X (code 0x%02X, uv swap, no cbcr interlace, no rb swap)", Plan.W[4].Val,
        Plan.FormatCode);
  Check(YuvWriteIs(&Plan, 5u, 0x181Cu, RKG_DISP_LAYER_ANY, 0x02000200u),
        "A vir 0x%08X (yrgb 2048 / 4, cbcr 2048 / 4)", Plan.W[5].Val);
  Check(YuvWriteIs(&Plan, 6u, 0x1814u, RKG_DISP_LAYER_ANY, 0xDF409000u) && Plan.Mst == 0xDF409000u,
        "A yrgb_mst 0x%08X (row 0, column 0)", Plan.W[6].Val);
  Check(YuvWriteIs(&Plan, 7u, 0x1818u, RKG_DISP_LAYER_ANY, 0xDF629000u),
        "A cbcr_mst 0x%08X (first address + chroma offset 0x220000)", Plan.W[7].Val);
  Check(YuvWriteIs(&Plan, 8u, 0x1820u, RKG_DISP_LAYER_ANY, 0x0437077Fu) && Plan.ActInfo == 0x0437077Fu,
        "A act_info 0x%08X (1920x1080)", Plan.W[8].Val);
  Check(YuvWriteIs(&Plan, 9u, 0x1824u, RKG_DISP_LAYER_ANY, 0x0437077Fu) && Plan.DspInfo == 0x0437077Fu,
        "A dsp_info 0x%08X (1920x1080)", Plan.W[9].Val);
  Check(YuvWriteIs(&Plan, 10u, 0x1828u, RKG_DISP_LAYER_ANY, 0x00000000u) && Plan.DspSt == 0u,
        "A dsp_st 0 (top left corner)");
  Check(YuvWriteIs(&Plan, 11u, 0x1810u, RKG_DISP_LAYER_WIN_EN, RKG_DISP_LAYER_WIN_EN),
        "A win_en written last, mask 0x%08X", Plan.W[11].Mask);
  Check(YuvWriteIs(&Plan, 12u, 0x1800u, 0x0000000Fu, 0x00000005u),
        "A ctrl0 0x%08X (y2r 1, bt709l)", Plan.W[12].Val);
  Check(YuvWriteIs(&Plan, 13u, 0x1808u, 0x00000002u, 0x00000000u), "A axi_ctrl 0x%08X (bus 0)", Plan.W[13].Val);

  // ---- B：NV12 1280×720 放大到 1920×1080、ESMART2、总线 1 ----
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.YuvCsc = RKG_DISP_CSC_BT601L;                 // 与 yuv_expect 的 B 组同一份几何，矩阵只影响 CTRL0
  In.Pitch = 1280u;
  In.ChromaOffset = 0xE1000ull;                    // 1280 × 720
  In.Pa = 0xE0000000ull;
  In.SrcRight = 1280;
  In.SrcBottom = 720;
  In.DstRight = 1920;
  In.DstBottom = 1080;
  In.BufW = 1280u;
  In.BufH = 720u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[0].Val == 0xAA96AA9Fu && Plan.W[1].Val == 0x552C553Eu,
        "B nv12 1280x720 up to 1920x1080: scl_factor 0x%08X, cbcr 0x%08X", Plan.W[0].Val, Plan.W[1].Val);
  Check(Plan.W[2].Val == 0x00005555u && Plan.W[5].Val == 0x01400140u && Plan.W[7].Val == 0xE00E1000u &&
            Plan.W[8].Val == 0x02CF04FFu,
        "B scl_ctrl 0x%08X, vir 0x%08X, cbcr_mst 0x%08X, act 0x%08X", Plan.W[2].Val, Plan.W[5].Val, Plan.W[7].Val,
        Plan.W[8].Val);
  Check(Plan.W[3].Val == 0x0000D0C0u && Plan.W[13].Val == 0x00000002u,
        "B ctrl1 0x%08X (esmart2 ids), axi_ctrl 0x%08X (bus 1)", Plan.W[3].Val, Plan.W[13].Val);

  // ---- C：YUY2 1920×1080、行距 3840、ESMART2、1:1 ----
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.Format = RKG_DISP_MPO_FMT_YUY2;
  In.Pitch = 3840u;
  In.ChromaOffset = 0u;
  In.Pa = 0xE0000000ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[4].Val == 0x00010014u && Plan.FormatCode == 0x0Au,
        "C yuy2 1920x1080: format 0x%08X (code 0x%02X, uv swap)", Plan.W[4].Val, Plan.FormatCode);
  Check(Plan.W[1].Val == 0x00007FEEu && Plan.W[2].Val == 0x00004544u && Plan.W[5].Val == 0x000003C0u &&
            Plan.W[6].Val == 0xE0000000u && Plan.W[7].Val == 0xE0000000u && Plan.W[8].Val == 0x0437077Fu,
        "C cbcr 0x%08X (2x up), scl_ctrl 0x%08X, vir 0x%08X (no cbcr stride), both addresses 0x%08X, act 0x%08X",
        Plan.W[1].Val, Plan.W[2].Val, Plan.W[5].Val, Plan.W[7].Val, Plan.W[8].Val);

  // ---- D：A 的目标矩形 (-101,-51,1819,1029)，源按色度抽样取整 ----
  YuvWinBase(&In);
  In.DstLeft = -101;
  In.DstTop = -51;
  In.DstRight = 1819;
  In.DstBottom = 1029;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.SrcX == 102u && Plan.SrcY == 52u && Plan.SrcW == 1818u &&
            Plan.SrcH == 1028u && Plan.DstW == 1819u && Plan.DstH == 1029u,
        "D clipped: src (%u, %u) %ux%u, dst %ux%u", Plan.SrcX, Plan.SrcY, Plan.SrcW, Plan.SrcH, Plan.DstW, Plan.DstH);
  Check(Plan.W[0].Val == 0xFFC0FFDBu && Plan.W[1].Val == 0x7FC07FDBu && Plan.W[2].Val == 0x00005555u,
        "D scl_factor 0x%08X, cbcr 0x%08X, scl_ctrl 0x%08X", Plan.W[0].Val, Plan.W[1].Val, Plan.W[2].Val);
  Check(Plan.W[6].Val == 0xDF423066u && Plan.W[7].Val == 0xDF636066u && Plan.W[8].Val == 0x04030719u &&
            Plan.W[9].Val == 0x0404071Au,
        "D yrgb_mst 0x%08X, cbcr_mst 0x%08X, act 0x%08X, dsp_info 0x%08X", Plan.W[6].Val, Plan.W[7].Val,
        Plan.W[8].Val, Plan.W[9].Val);

  // ---- E：A 加垂直翻转：两个地址都取要扫区域的最后一行 ----
  YuvWinBase(&In);
  In.FlipVertical = 1u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[6].Val == 0xDF624800u && Plan.W[7].Val == 0xDF736800u &&
            Plan.W[3].Val == 0x8000B0A0u,
        "E vertical flip: yrgb_mst 0x%08X, cbcr_mst 0x%08X, ctrl1 0x%08X (bit31)", Plan.W[6].Val, Plan.W[7].Val,
        Plan.W[3].Val);

  // ---- G、H：手写的 NV16 与 NV24 描述，写表按描述工作 ----
  YuvWinBase(&In);
  In.Format = 0u;                                  // 描述自己带格式码，写表不看分配格式
  In.Pitch = 1280u;
  In.ChromaOffset = 921600ull;                     // 1280 × 720
  In.Pa = 0xE0000000ull;
  In.SrcRight = 1280;
  In.SrcBottom = 720;
  In.BufW = 1280u;
  In.BufH = 720u;
  In.DstRight = 1280;
  In.DstBottom = 720;
  R = RkgDispCalcMpoYuvWrites(&In, &Nv16, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.Writes == 14u && Plan.W[4].Val == 0x0001000Au && Plan.FormatCode == 0x05u,
        "G nv16 1280x720: format 0x%08X (code 0x%02X)", Plan.W[4].Val, Plan.FormatCode);
  Check(Plan.W[1].Val == 0x00007FE6u && Plan.W[2].Val == 0x00004544u && Plan.W[5].Val == 0x01400140u &&
            Plan.W[7].Val == 0xE00E1000u,
        "G cbcr 0x%08X (chroma 640x720), scl_ctrl 0x%08X, vir 0x%08X, cbcr_mst 0x%08X", Plan.W[1].Val, Plan.W[2].Val,
        Plan.W[5].Val, Plan.W[7].Val);

  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.Format = 0u;
  In.Pitch = 800u;
  In.ChromaOffset = 480000ull;                     // 800 × 600
  In.Pa = 0xE0000000ull;
  In.SrcLeft = 8;
  In.SrcRight = 408;
  In.SrcBottom = 300;
  In.DstLeft = 8;
  In.DstRight = 408;
  In.DstBottom = 300;
  In.BufW = 800u;
  In.BufH = 600u;
  R = RkgDispCalcMpoYuvWrites(&In, &Nv24, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.W[4].Val == 0x0001000Cu && Plan.FormatCode == 0x06u,
        "H nv24 800x600: format 0x%08X (code 0x%02X)", Plan.W[4].Val, Plan.FormatCode);
  Check(Plan.W[5].Val == 0x019000C8u && Plan.W[6].Val == 0xE0000008u &&
            Plan.W[7].Val == 0xE0000000u + 480000u + 16u && Plan.W[2].Val == 0x00004444u,
        "H vir 0x%08X (cbcr stride 2x the luma stride), yrgb_mst 0x%08X, cbcr_mst 0x%08X (column 8 x 2 bytes), "
        "scl_ctrl 0x%08X", Plan.W[5].Val, Plan.W[6].Val, Plan.W[7].Val, Plan.W[2].Val);

  // ---- 拒绝：每一格同时核字段名 ----
  YuvWinBase(&In);
  In.ChromaOffset = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PARAM && Plan.Writes == 0u && Field == RKG_DISP_MPO_WF_CHROMA_OFFSET &&
            Value == 0,
        "A with chroma offset 0: rejected (%s), field %s value %d, no write", RkgDispCalcMpoWinName(R),
        RkgDispCalcMpoWinFieldName(Field), Value);
  YuvWinBase(&In);
  In.SrcBottom = 1082;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_ALLOC && Field == RKG_DISP_MPO_WF_ALLOC && Value == 1082,
        "A with src bottom 1082 past the allocation height 1080: rejected, field %s value %d",
        RkgDispCalcMpoWinFieldName(Field), Value);
  YuvWinBase(&In);
  In.Pitch = 1918u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PITCH && Field == RKG_DISP_MPO_WF_PITCH && Value == 1918,
        "A with pitch 1918 (not a multiple of 4): rejected, field %s value %d", RkgDispCalcMpoWinFieldName(Field),
        Value);
  YuvWinBase(&In);
  In.Format = RKG_DISP_MPO_FMT_YUY2;
  In.Pitch = 3836u;
  In.ChromaOffset = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PITCH && Field == RKG_DISP_MPO_WF_PITCH && Value == 3836,
        "yuy2 with pitch 3836 (below 1920 x 2): rejected, field %s value %d", RkgDispCalcMpoWinFieldName(Field), Value);
  YuvWinBase(&In);
  In.Pa = 0xDF409800ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PA && Field == RKG_DISP_MPO_WF_PA && (uint32_t)Value == 0xDF409800u,
        "A with an address that is not page aligned: rejected, field %s", RkgDispCalcMpoWinFieldName(Field));
  YuvWinBase(&In);
  In.Pa = 0xFFE00000ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PA && Field == RKG_DISP_MPO_WF_PA,
        "A with the luma last row past 4 GiB: rejected, field %s", RkgDispCalcMpoWinFieldName(Field));
  YuvWinBase(&In);
  In.Pa = 0xFFD00000ull;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_PA && Field == RKG_DISP_MPO_WF_PA,
        "A with the luma last byte inside 4 GiB and the chroma last byte (0x10002DF7F) past it: rejected, field %s",
        RkgDispCalcMpoWinFieldName(Field));
  YuvWinBase(&In);
  In.SrcRight = 200;
  In.SrcBottom = 120;
  In.Pitch = 256u;
  In.ChromaOffset = 0x10000ull;
  In.BufW = 200u;
  In.BufH = 120u;
  In.DstRight = 1800;
  In.DstBottom = 1080;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_SCALE && Field == RKG_DISP_MPO_WF_SCALE,
        "A 200x120 stretched to 1800x1080 (9x): rejected, field %s value %d", RkgDispCalcMpoWinFieldName(Field),
        Value);
  // P010 的写表按"格式"一条拒
  YuvWinBase(&In);
  In.Format = RKG_DISP_MPO_FMT_P010;
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  RkgDispCalcMpoWinRejectField(&In, R, &Field, &Value);
  Check(R == RKG_DISP_MPO_WIN_REJ_FORMAT && Field == RKG_DISP_MPO_WF_FORMAT && (uint32_t)Value == 0x30313050u,
        "P010: rejected as a format (%s)", RkgDispCalcMpoWinName(R));

  // ---- 整块长度 ----
  YuvWinBase(&In);
  Check(RkgDispCalcMpoPlaneSpan(In.Format, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, In.ChromaOffset, &Span) == 1u &&
            Span == 3334144u,
        "A span %llu (0x%llX = chroma offset 0x220000 + 2048 x 540)", (unsigned long long)Span,
        (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 1280u, 720u, 0xE1000u, &Span) == 1u &&
            Span == 1382400u,
        "B span %llu", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_YUY2, RKG_DISP_MPO_LAYOUT_LINEAR, 3840u, 1080u, 0u, &Span) == 1u &&
            Span == 4147200u,
        "C span %llu (packed: pitch x height)", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_FMT_A8R8G8B8, RKG_DISP_MPO_LAYOUT_LINEAR, 7680u, 1080u, 0u, &Span) == 1u &&
            Span == 8294400u,
        "linear rgb 1920x1080 pitch 7680: span %llu", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_A8B8G8R8, RKG_DISP_MPO_LAYOUT_AFBC, 7680u, 1080u, 0u, &Span) == 1u &&
            Span == 8486400u,
        "afbc 1920x1080 (pitch 120 x 64): span %llu", (unsigned long long)Span);
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0u, &Span) == 0u &&
            Span == 0u,
        "nv12 without a chroma offset: no span");
  Check(RkgDispCalcMpoPlaneSpan(100u, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0u, &Span) == 0u &&
            RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0x220000u, NULL) ==
                0u,
        "an unknown format or a null length: no span");
  YuvWinBase(&In);
  RkgDispCalcMpoYuvFormat(In.Format, &Fmt);
  Check(RkgDispCalcMpoYuvWrites(NULL, &Fmt, &Plan) == RKG_DISP_MPO_WIN_REJ_PARAM &&
            RkgDispCalcMpoYuvWrites(&In, NULL, &Plan) == RKG_DISP_MPO_WIN_REJ_PARAM &&
            RkgDispCalcMpoYuvWrites(&In, &Fmt, NULL) == RKG_DISP_MPO_WIN_REJ_PARAM,
        "a null input, description or output: rejected without a crash");
  R = RkgDispCalcMpoWindowWrites(&In, &Plan);
  Check(R == RKG_DISP_MPO_WIN_OK && Plan.FormatCode == Fmt.Code,
        "the nv12 description of the table drives the same table as the format lookup (code 0x%02X)", Fmt.Code);

  // ---- 色度起点与格式名供日志用 ----
  R = RkgDispCalcMpoYuvFormat(RKG_DISP_MPO_FMT_NV12, &Fmt);
  Check(R == 1u && In.ChromaOffset == 0x220000ull, "nv12 name \"%s\", the decoder chroma offset 0x%llX", Fmt.Name,
        (unsigned long long)In.ChromaOffset);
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
static void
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

static void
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
static void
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

// =====================================================================================================================
// DSP-MPO-POOL cl0 window：窗口编号 0（CLUSTER0）当第一个口的第二个叠加窗口时，按层关窗、翻页的关窗清单与复位/蓝屏的清单
// 都关得到它；没有窗口的那一层（有效位为 0）不关任何窗口。
// 输入用开发板实测的状态 A（OVL_LAYER_SEL 0x76543210、OVL_PORT_SEL 0xA5A47738：CLUSTER0 归 VP0，第二个口只有
// ESMART0 一个叠加窗口）与由它算出的 0xA5A57738 + 层序 0x74563102 / 0x74563210（CLUSTER0 归 VP1，第二个口三平面、
// 层 1 的窗口就是 CLUSTER0）。口径：窗口编号 0 是 CLUSTER0，"没有窗口"由有效位（WasOn / CloseOn / OverOn /
// WinOn / DeskOn）说，不看编号。
// =====================================================================================================================
static void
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

static void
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

// =====================================================================================================================
// DSP-MPO-YUV yuv check：核对里的 YUV 平面判据
// =====================================================================================================================
// 开发板实测的叠加平面（层 1、src 0,0,1920,1080 dst 0,0,1920,1080、StretchQuality 2、ColorSpaceType 0、
// SDRWhiteLevel 0、Blend 0x0、Flags 0x0）把格式换成 NV12：
// 分配取解码表面的形状（行距 2048、色度起点 0x220000），颜色空间换成 H.264 的限幅 BT.709（8）。
static void
M33Plane (RKG_DISP_MPO_PLANE_IN *P, uint32_t Win, uint32_t Format)
{
  memset(P, 0, sizeof(*P));
  P->LayerIndex = 1u;
  P->Window = Win;
  P->Enabled = 1u;
  P->Format = Format;
  P->Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  P->AllocWidth = 1920u;
  P->AllocHeight = 1080u;
  P->Pitch = 2048u;
  P->ChromaOffset = 0x220000ull;
  P->SegScannable = 1u;
  P->SegSet = 0x2u;
  P->SrcRight = 1920;
  P->SrcBottom = 1080;
  P->DstRight = 1920;
  P->DstBottom = 1080;
  P->Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  P->FlipFlags = 0u;
  P->Blend = 0u;
  P->ColorSpace = 8u;
  P->StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  P->SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
}

static void
M33Base (RKG_DISP_MPO_CHECK3_IN *In, RKG_DISP_MPO_PLANE_IN *Planes, const RKG_DISP_MPO_POOL *Pool)
{
  RKG_DISP_MPO_ASSIGN Asg;

  memset(In, 0, sizeof(*In));
  In->Source = 1u;
  In->ModeWidth = 1920u;
  In->ModeHeight = 1080u;
  In->OutputColorSpace = RKG_DISP_SET_TIMING_CS_G22_P709;
  In->Encoding = RKG_DISP_MPO_WIRE_RGB;           // 开发板实测：两个口都是 rgb 8-bit
  In->WireCsc = RKG_DISP_CSC_BT709L;
  In->PlaneCount = 2u;
  In->Planes = Planes;
  In->Pool = Pool;
  PlaneDefault(&Planes[0], 0u, Pool->Desktop.Win);
  M33Plane(&Planes[1], Pool->Overlay.Win, RKG_DISP_MPO_FMT_NV12);
  // 层 1 的窗口取分派结果（核对核"层号与分到的窗口对得上"）：第一个口 CLUSTER2 桌面的池里是 ESMART2
  if (RkgDispCalcMpoAssignPlanes(Pool, Planes, 2u, &Asg) == RKG_DISP_MPO_AS_OK && Asg.Win[0] != 0u) {
    Planes[1].Window = Asg.Win[0];
  }
}

static void
TestMpoYuvCheck (void)
{
  RKG_DISP_MPO_POOL      Pool;
  RKG_DISP_MPO_POOL_IN   PoolIn;
  RKG_DISP_MPO_CHECK3_IN In;
  RKG_DISP_MPO_CHECK3    Out;
  RKG_DISP_MPO_PLANE_IN  Planes[2];
  RKG_DISP_MPO_WIN_IN    Wi;
  RKG_DISP_MPO_WIN_PLAN  Wp;
  uint32_t               R;

  Section("DSP-MPO-YUV yuv check");

  // 第一个口 CLUSTER2 桌面：上窗口 CLUSTER3、下窗口 ESMART2，层 1 的 NV12 因此分到 ESMART2
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Mpo = 1u;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);

  // ---- 开发板的那一组：平面颜色空间 0（RGB 平面的值）在 YUV 函数里按"不是 YCbCr"拒 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].ColorSpace = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0u, "a yuv plane needs a ycbcr color space",
                 "board plane as nv12 with color space 0");
  Check(R == RKG_DISP_MPO_CHK_REJECT && strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_COLOR_SPACE),
                                               "ColorSpaceType") == 0,
        "the reject names the plane field ColorSpaceType");

  // ---- 限幅 BT.709（8）：收下，层 1 分到 ESMART2 ----
  M33Base(&In, Planes, &Pool);
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u && Out.Win == 0u &&
            RkgDispCalcMpoWinIsCluster(Pool.Overlay2.Win) == 0u,
        "nv12 on layer 1 (cs 8): ok, %u plane(s); the lower overlay window is %s", Out.Planes,
        RkgDispCalcMpoWinLabel(Pool.Overlay2.Win));

  // 同一平面加垂直翻转（开发板的 Flags 取值 0 与 1）：收
  M33Base(&In, Planes, &Pool);
  Planes[1].FlipFlags = RKG_DISP_MPO_FLIP_VERTICAL;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK && Out.Planes == 2u, "nv12 with Flags 1 (vertical flip): ok");

  // ---- 层 0 给 NV12：拒（桌面窗口只按 32 位 RGB 填） ----
  M33Base(&In, Planes, &Pool);
  Planes[0].Format = RKG_DISP_MPO_FMT_NV12;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_NV12, "nv12 on layer 0");

  // ---- P010：拒，原因写样点的位宽（P010 不是本表接的 YUV 格式，分派按不认识的格式给缺省窗口 CLUSTER3） ----
  M33Base(&In, Planes, &Pool);
  Planes[1].Format = RKG_DISP_MPO_FMT_P010;
  Planes[1].Window = RKG_DISP_WIN_CLUSTER3;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_FORMAT, RKG_DISP_MPO_FMT_P010,
                 "p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only",
                 "p010 on layer 1");

  // ---- 分配不在可扫描段（段集合 0x1）：拒，取值是段集合 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].SegScannable = 0u;
  Planes[1].SegSet = 0x1u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_ALLOC_SEGMENT, 0x1u, "a yuv plane must be in a scanout segment",
                 "nv12 in segment 1");
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_ALLOC_SEGMENT), "allocation segment") == 0,
        "the field name of the segment reject is allocation segment");

  // ---- 色度起点为 0：写表按参数拒，核对的字段是色度起点、取值 0 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].ChromaOffset = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_CHROMA_OFFSET, 0u, "nv12 without a chroma offset");
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_CHROMA_OFFSET), "allocation chroma offset") == 0,
        "the field name of the chroma offset reject is allocation chroma offset");

  // ---- 本源的输出色彩空间既不是 0 也不是 12：字段与取值都是本源的输出色彩空间 ----
  M33Base(&In, Planes, &Pool);
  In.OutputColorSpace = 1u;
  Planes[0].ColorSpace = 1u;                      // 桌面平面跟着输出色彩空间，好让 YUV 平面走到矩阵选择
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_OUTPUT_CS, 1u, "output color space takes no yuv plane",
                 "nv12 on an output color space 1");
  Check(strcmp(RkgDispCalcMpoFieldName(RKG_DISP_MPO_F_OUTPUT_CS), "output color space") == 0,
        "the field name is output color space, and the value is the source's output color space");

  // ---- 线路是 YCbCr：矩阵相同才直通（开发板两个口都是 RGB 线路，这一组按平台事实输入） ----
  M33Base(&In, Planes, &Pool);
  In.Encoding = RKG_DISP_WIRE_YUV444;
  In.WireCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK, "nv12 (cs 8) on a yuv444 wire with bt709l: passed through");
  M33Base(&In, Planes, &Pool);
  In.Encoding = RKG_DISP_WIRE_YUV444;
  In.WireCsc = RKG_DISP_CSC_BT2020;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 8u, "the plane matrix differs from the ycbcr wire matrix",
                 "nv12 (cs 8) on a yuv444 wire with bt2020");

  // ---- 拉伸质量：不缩放时 0 放行；缩放时 0 拒（与 RGB 同一条） ----
  M33Base(&In, Planes, &Pool);
  Planes[1].StretchQuality = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK, "nv12 at 1:1 with StretchQuality 0 (the enum's unset value): ok");
  M33Base(&In, Planes, &Pool);
  Planes[1].StretchQuality = 0u;
  Planes[1].SrcRight = 960;
  Planes[1].SrcBottom = 540;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_STRETCH, 0u, "nv12 (cs 8) scaled 2x with StretchQuality 0");

  // ---- 旋转 0（未定）与颜色空间 4、CUSTOM：各一格 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].Rotation = 0u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_ROTATION, 0u, "nv12 with Rotation 0 (unset)");
  M33Base(&In, Planes, &Pool);
  Planes[1].ColorSpace = 4u;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 4u, "a yuv plane needs a ycbcr color space",
                 "nv12 with ColorSpaceType 4 (reserved)");
  M33Base(&In, Planes, &Pool);
  Planes[1].ColorSpace = 0xFFFFFFFFu;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckRejectWhy(&Out, 1u, RKG_DISP_MPO_F_COLOR_SPACE, 0xFFFFFFFFu, "a yuv plane needs a ycbcr color space",
                 "nv12 with ColorSpaceType CUSTOM");

  // ---- 源矩形左边 1（奇数）：收，试算后源 x 为 2（厂商内核的取整） ----
  M33Base(&In, Planes, &Pool);
  Planes[1].SrcLeft = 1;
  Planes[1].SrcRight = 1920;
  Planes[1].DstRight = 1919;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  Check(R == RKG_DISP_MPO_CHK_OK, "nv12 with src left 1 (odd): accepted");
  RkgDispCalcMpoPlaneWinIn(&Planes[1], &Pool.Overlay2, 1920u, 1080u, RKG_DISP_MPO_CHECK_PA,
                           RKG_DISP_MPO_WIRE_RGB, 0u, &Wi);
  Wi.ChromaOffset = Planes[1].ChromaOffset;
  Wi.Y2r = 1u;
  Wi.YuvCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoWindowWrites(&Wi, &Wp);
  Check(R == RKG_DISP_MPO_WIN_OK && Wp.SrcX == 2u && Wp.SrcW == 1918u,
        "the trial table with src left 1: x = %u, width %u", Wp.SrcX, Wp.SrcW);

  // ---- 放大 8.01 倍：拒，倍率按 1/1000 报 8010 ----
  M33Base(&In, Planes, &Pool);
  Planes[1].SrcRight = 200;
  Planes[1].SrcBottom = 120;
  Planes[1].DstRight = 1602;
  Planes[1].DstBottom = 960;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 1u, RKG_DISP_MPO_F_SCALE, 8010u, "nv12 200x120 stretched 8.01x");

  // ---- 开关 0（没有池）时平面数上限是 1：两个平面在层号归位之前就拒（池的平面数） ----
  M33Base(&In, Planes, &Pool);
  In.Pool = NULL;
  R = RkgDispCalcMpoCheck3(&In, &Out);
  CheckReject(&Out, 0u, RKG_DISP_MPO_F_POOL, 1u, "nv12 with layer 1 and no pool (Mpo 0)");
}

// =====================================================================================================================
// DSP-MPO-YUV yuv flip：翻页按分派写窗口、让出窗口时同一笔关掉、YUV 平面的色度地址
// =====================================================================================================================
// 第一个口的池取板上布局：CLUSTER2 桌面、层 1 的 CLUSTER3、层 2 的 ESMART2（与 M20 的池同值）；SYS_STATUS0 取开发板
// 实测的 0x00001002（Cluster 电源位全 0）；YUV 平面的几何与地址取 yuv_expect.out 的 A 组（NV12 1920×1080、行距 2048
// 的解码表面、色度起点 0x220000、首地址 0xDF409000），窗口换成 ESMART2 之后读通道号 0x0C/0x0D、总线 1（池的读通道号
// 表）、色度地址 0xDF629000。分到的窗口由用例按 RkgDispMpoFlipPrepare 的填法写进 In.OverWin/Over2Win 与
// Over.Window（那一处要读记录，纯函数的入参由驱动程序填）；"没列出而开着"的层与分派拒绝在驱动与 M32 里，这里只用
// 分派函数核一份拒绝的结论。
static void
M34Base (RKG_DISP_MPO_POOL *Pool, RKG_DISP_MPO_FLIP_IN *In)
{
  RKG_DISP_MPO_POOL_IN PoolIn;

  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.HwCursor = 0u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, Pool);

  memset(In, 0, sizeof(*In));
  In->Port = RKG_DISP_PORT0;
  In->Planes = 2u;
  In->MaxPlanes = 3u;
  In->PoolPlanes = Pool->Planes;
  In->DeskWin = Pool->Desktop.Win;
  In->ScreenW = 1920u;
  In->ScreenH = 1080u;
  In->DeskPa = 0xdf409000ull;
  In->SysStatus0 = 0x00001002u;                 // 开发板实测（Cluster 电源位全 0）
  In->DeskMixerOff = Pool->Desktop.MixerOff;    // 本口是 CLUSTER2 桌面：槽 6，0x6A0
  In->DeskBlend = 0u;
}

// A 组的 YUV 平面写进 ESMART2（分派的结果）：窗口、读通道号与总线号取池的 ESMART2 那一项。
static void
M34Yuv (const RKG_DISP_MPO_POOL *Pool, RKG_DISP_MPO_WIN_IN *W)
{
  memset(W, 0, sizeof(*W));
  W->Window = Pool->Overlay2.Win;
  W->Format = RKG_DISP_MPO_FMT_NV12;
  W->YrgbId = Pool->Overlay2.YrgbId;
  W->UvId = Pool->Overlay2.UvId;
  W->Bus = Pool->Overlay2.Bus;
  W->Encoding = RKG_DISP_MPO_WIRE_RGB;
  W->Pitch = 2048u;                             // 解码表面：行距 2048，高度按 64 对齐（1088 行）
  W->ScreenW = 1920u;
  W->ScreenH = 1080u;
  W->SrcRight = 1920;
  W->SrcBottom = 1080;
  W->DstRight = 1920;
  W->DstBottom = 1080;
  W->Pa = 0xDF409000ull;
  W->Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  W->BufW = 1920u;
  W->BufH = 1080u;
  W->ChromaOffset = 0x220000ull;
  W->Y2r = 1u;
  W->YuvCsc = RKG_DISP_CSC_BT709L;
}

// RGB 平面写进池的某一项（CLUSTER3 是线性 Cluster 13 笔，ESMART2 是 12 笔）。
static void
M34Rgb (const RKG_DISP_MPO_WIN *Item, RKG_DISP_MPO_WIN_IN *W)
{
  memset(W, 0, sizeof(*W));
  W->Window = Item->Win;
  W->Format = RKG_DISP_FMT_A8R8G8B8;
  W->YrgbId = Item->YrgbId;
  W->UvId = Item->UvId;
  W->Bus = Item->Bus;
  W->Encoding = RKG_DISP_MPO_WIRE_RGB;
  W->Pitch = 7680u;
  W->ScreenW = 1920u;
  W->ScreenH = 1080u;
  W->SrcRight = 1920;
  W->SrcBottom = 1080;
  W->DstRight = 1920;
  W->DstBottom = 1080;
  W->Pa = 0xe0000000ull;                        // [推断] 叠加平面还没在板上出现过，取段 2 内一个页对齐值
  W->Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  W->BufW = 1920u;
  W->BufH = 1080u;
}

// 写清单里落在 [Lo, Hi) 的笔数（与 M20 的 M20InBlock 同一个算法；本文件里叫另一个名字）
static uint32_t
M34InBlock (const RKG_DISP_MPO_FLIP *T, uint32_t Lo, uint32_t Hi)
{
  uint32_t i;
  uint32_t N = 0u;

  for (i = 0u; i < T->Count; i++) {
    if (T->W[i].Off >= Lo && T->W[i].Off < Hi) {
      N++;
    }
  }
  return N;
}

static void
TestMpoYuvFlip (void)
{
  RKG_DISP_MPO_POOL       Pool;
  RKG_DISP_MPO_FLIP_IN    In;
  RKG_DISP_MPO_FLIP       Table;
  RKG_DISP_MPO_ASSIGN_IN  AsgIn;
  RKG_DISP_MPO_ASSIGN     Asg;
  uint64_t                Span = 0u;
  uint32_t                R;

  Section("DSP-MPO-YUV yuv flip");

  M34Base(&Pool, &In);
  Check(Pool.Planes == 3u && Pool.Overlay.Win == RKG_DISP_WIN_CLUSTER3 &&
            Pool.Overlay2.Win == RKG_DISP_WIN_ESMART2 && Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER2,
        "port 0 pool as on the board: cluster2 desktop, cluster3 on layer 1, esmart2 on layer 2");
  Check(Pool.Overlay2.YrgbId == 0x0Cu && Pool.Overlay2.UvId == 0x0Du && Pool.Overlay2.Bus == 1u,
        "esmart2 reads with 0x%02X/0x%02X on bus %u (the board reading 0x0000D0C0)",
        Pool.Overlay2.YrgbId, Pool.Overlay2.UvId, Pool.Overlay2.Bus);

  // ---- 1. 单层 1 NV12：线性 YUV 只能进 Esmart，分派给 ESMART2。清单 1 + 14 + 桌面混合器 4 ----
  In.Layer = 1u;
  In.OverWin = RKG_DISP_WIN_ESMART2;
  In.OverMixerOff = Pool.Overlay2.MixerOff;     // ESMART2 在本口首槽：0，不经混合器
  M34Yuv(&Pool, &In.Over);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 19u && Table.OvPresent[0] == 1u && Table.OvIsCl[0] == 0u &&
            Table.OvWin[0] == RKG_DISP_WIN_ESMART2 && Table.OvMst[0] == 0xDF409000u,
        "layer 1 nv12 takes esmart2: ok, %u writes (1 desktop address + 14 esmart + 4 desktop mixer, no mixer of its "
        "own), mst 0x%08X", Table.Count, Table.OvMst[0]);
  Check(Table.W[0].Off == 0x1410u && Table.W[0].Val == 0xdf409000u,
        "write 0 is the desktop address at 0x%04X (cluster2 yrgb_mst)", Table.W[0].Off);
  Check(Table.W[1].Off == 0x1C34u && Table.W[1].Val == 0x00000000u && Table.W[2].Off == 0x1C38u &&
            Table.W[2].Val == 0x7FE17FEEu && Table.W[3].Off == 0x1C30u && Table.W[3].Val == 0x00005544u &&
            Table.W[4].Off == 0x1C04u && Table.W[4].Val == 0x0000D0C0u,
        "esmart2 yuv table: scl_factor 0x%08X, cbcr factor 0x%08X, scl_ctrl 0x%08X, ctrl1 0x%08X (0x0C/0x0D)",
        Table.W[1].Val, Table.W[2].Val, Table.W[3].Val, Table.W[4].Val);
  Check(Table.W[5].Off == 0x1C10u && Table.W[5].Mask == 0x00014F3Eu && Table.W[5].Val == 0x00010008u &&
            Table.W[6].Off == 0x1C1Cu && Table.W[6].Val == 0x02000200u,
        "format write 0x%08X (code 0x04, uv swap) and vir 0x%08X (luma and chroma stride 2048 / 4)",
        Table.W[5].Val, Table.W[6].Val);
  Check(Table.W[7].Off == 0x1C14u && Table.W[7].Val == 0xDF409000u && Table.W[8].Off == 0x1C18u &&
            Table.W[8].Val == 0xDF629000u,
        "luma 0x%08X, chroma 0x%08X = first address + chroma offset 0x220000 (yuv_expect A)", Table.W[7].Val,
        Table.W[8].Val);
  Check(Table.W[12].Off == 0x1C10u && Table.W[12].Mask == RKG_DISP_LAYER_WIN_EN &&
            Table.W[12].Val == RKG_DISP_LAYER_WIN_EN && Table.W[13].Off == 0x1C00u && Table.W[13].Val == 0x00000005u &&
            Table.W[14].Off == 0x1C08u && Table.W[14].Val == 0x00000002u,
        "win_en last, ctrl0 0x%08X (y2r 1, bt709l), axi_ctrl 0x%08X (bus 1)", Table.W[13].Val, Table.W[14].Val);
  Check(Table.W[15].Off == 0x6A0u && Table.W[15].Val == 0x00FF01A0u && Table.W[18].Off == 0x6ACu &&
            Table.W[18].Val == 0x00000074u,
        "the desktop mixer follows at 0x%03X (opaque values)", Table.W[15].Off);

  // ---- 2. 上一帧层 1 RGB 在 CLUSTER3，这一帧 NV12：分派让出 CLUSTER3，先关它的两笔再写 ESMART2 ----
  In.Layer = 1u;
  In.OverWin = RKG_DISP_WIN_ESMART2;
  In.CloseWin[0] = RKG_DISP_WIN_CLUSTER3;
  In.CloseOn = 1u;
  M34Yuv(&Pool, &In.Over);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 21u && Table.W[1].Off == 0x1600u &&
            Table.W[1].Mask == RKG_DISP_MPO_CL_ENABLE && Table.W[1].Val == 0u && Table.W[2].Off == 0x1700u &&
            Table.W[2].Val == 0u,
        "the layer moved off cluster3: %u writes, cluster3 closes first (0x%04X and 0x%04X), then the esmart table",
        Table.Count, Table.W[1].Off, Table.W[2].Off);
  Check(Table.W[3].Off == 0x1C34u && M34InBlock(&Table, 0x1600u, 0x1800u) == 2u,
        "after the two close writes the esmart2 table starts at 0x%04X; the cluster3 block has exactly the two close "
        "writes", Table.W[3].Off);

  // ---- 3. 再下一帧层 1 回到 CLUSTER3（线性 RGB 取缺省窗口）：先关 ESMART2 的两笔，再写 CLUSTER3 的 13 笔 ----
  In.OverWin = RKG_DISP_WIN_CLUSTER3;
  In.OverMixerOff = Pool.Overlay.MixerOff;
  In.CloseWin[0] = RKG_DISP_WIN_ESMART2;
  In.CloseOn = 1u;
  M34Rgb(&Pool.Overlay, &In.Over);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 28u && Table.W[1].Off == 0x1C10u &&
            Table.W[1].Mask == 0x00010001u && Table.W[1].Val == 0u && Table.W[2].Off == 0x1C00u &&
            Table.W[2].Mask == 0x00000001u,
        "the layer moved back to cluster3: %u writes, esmart2 closes first (region0_ctrl 0x%08X, ctrl0 0x%08X)",
        Table.Count, Table.W[1].Mask, Table.W[2].Mask);
  Check(Table.W[3].Off == 0x1600u && Table.W[3].Mask == 0x00000E3Eu && Table.OvIsCl[0] == 1u &&
            M34InBlock(&Table, 0x1C00u, 0x1E00u) == 2u,
        "then the cluster3 table (win_ctrl0 at 0x%04X) and the two esmart2 close writes: no yuv write is left",
        Table.W[3].Off);

  // ---- 4. 层 1 AFBC 没列出（留在 CLUSTER3），这一帧只列层 2 的 NV12：CLUSTER3 一笔不写 ----
  M34Base(&Pool, &In);
  In.Layer2 = 2u;
  In.Over2Win = RKG_DISP_WIN_ESMART2;
  In.Over2MixerOff = Pool.Overlay2.MixerOff;
  M34Yuv(&Pool, &In.Over2);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 19u && Table.OvPresent[0] == 0u && Table.OvPresent[1] == 1u &&
            Table.OvWin[1] == RKG_DISP_WIN_ESMART2 && M34InBlock(&Table, 0x1600u, 0x1800u) == 0u,
        "layer 2 nv12 on esmart2 while layer 1 stays on cluster3: %u writes, nothing written to the cluster3 block",
        Table.Count);

  // ---- 5. 分派拒绝的那一组：层 1 NV12 没列出而开着在 ESMART2，这一帧列层 2 的 RGB ----
  // 翻页的准备按记录交状态；分派拒了就不排表（RkgDispMpoFlipPrepare 在排表之前返回），这里只核分派的结论与原文。
  memset(&AsgIn, 0, sizeof(AsgIn));
  memset(&Asg, 0, sizeof(Asg));
  AsgIn.Pool = &Pool;
  AsgIn.Layer[0].State = RKG_DISP_MPO_AS_OPEN;
  AsgIn.Layer[0].Need = RKG_DISP_MPO_NEED_ESMART;
  AsgIn.Layer[0].WasWin = RKG_DISP_WIN_ESMART2;
  AsgIn.Layer[0].WasOn = 1u;                     // 记录里这一层有窗口（编号 0 是 CLUSTER0，有没有看这一位）
  AsgIn.Layer[1].State = RKG_DISP_MPO_AS_ON;
  AsgIn.Layer[1].Need = RKG_DISP_MPO_NEED_ANY;
  R = RkgDispCalcMpoAssign(&AsgIn, &Asg);
  Check(R == RKG_DISP_MPO_AS_ORDER && Asg.Layer == 1u &&
            strcmp(Asg.Why, "layer 1 is not in this call and sits on ESMART2; the layer order needs it on CLUSTER3") == 0,
        "layer 1 open on esmart2 while only layer 2 is listed: the assignment rejects (%s); the flip writes nothing",
        Asg.Why);

  // ---- 6. 层 1 NV12 在 ESMART2，这一帧列层 1 关、层 2 RGB：ESMART2 直接改写，不先关 ----
  M34Base(&Pool, &In);
  In.CloseMask = 1u;                            // 提了而关着：层 1
  In.Layer2 = 2u;
  In.Over2Win = RKG_DISP_WIN_ESMART2;
  In.Over2MixerOff = Pool.Overlay2.MixerOff;
  M34Rgb(&Pool.Overlay2, &In.Over2);
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 17u && Table.OvClose[0] == 1u && Table.OvPresent[1] == 1u &&
            Table.OvWin[1] == RKG_DISP_WIN_ESMART2 && Table.W[1].Off == 0x1C34u && Table.W[4].Off == 0x1C10u &&
            Table.W[4].Mask == 0x00014F3Eu && Table.W[10].Off == 0x1C10u &&
            Table.W[10].Mask == RKG_DISP_LAYER_WIN_EN,
        "layer 1 off and layer 2 rgb on the same esmart2: %u writes, the window is rewritten (region0_ctrl format "
        "0x%08X then win_en), not closed first", Table.Count, Table.W[4].Mask);

  // ---- 7. 层 1 提了而关着、没有别的层：只关窗口的一笔（没有层落在叠加窗口上），关窗笔加桌面混合器 ----
  M34Base(&Pool, &In);
  In.CloseMask = 1u;
  In.CloseWin[0] = RKG_DISP_WIN_ESMART2;
  In.CloseOn = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_OK && Table.Count == 7u && Table.OvClose[0] == 1u && Table.OvPresent[0] == 0u &&
            Table.W[1].Off == 0x1C10u && Table.W[1].Mask == 0x00010001u && Table.W[2].Off == 0x1C00u &&
            Table.W[3].Off == 0x6A0u,
        "a close-only flip (no layer lands on an overlay window): %u writes, esmart2 closes at 0x%04X and 0x%04X, "
        "then the desktop mixer", Table.Count, Table.W[1].Off, Table.W[2].Off);
  // 同一个窗口既分给开着的一层又要关：拒（分派不会给出这种组合，表函数再核一次）
  M34Base(&Pool, &In);
  In.Layer = 1u;
  In.OverWin = RKG_DISP_WIN_ESMART2;
  M34Yuv(&Pool, &In.Over);
  In.CloseWin[0] = RKG_DISP_WIN_ESMART2;
  In.CloseOn = 1u;
  R = RkgDispCalcMpoFlipTable(&In, &Table);
  Check(R == RKG_DISP_MPO_FL_LAYER && Table.Count == 0u,
        "esmart2 both carries layer 1 and sits in the close list: rejected (%s), %u writes",
        RkgDispCalcMpoFlipName(R), Table.Count);

  // ---- 8. 整块长度：NV12 解码表面 1920×1080 的 3334144 字节（色度起点 0x220000 加色度平面） ----
  Check(RkgDispCalcMpoPlaneSpan(RKG_DISP_MPO_FMT_NV12, RKG_DISP_MPO_LAYOUT_LINEAR, 2048u, 1080u, 0x220000ull, &Span) ==
                1u &&
            Span == 3334144ull,
        "the decoder surface spans %llu bytes (chroma offset 0x220000 + 540 chroma rows of 2048): the flip checks the "
        "segment against this length", (unsigned long long)Span);
}

// =====================================================================================================================
// 多平面全部平面关闭：桌面窗口按扫描地址所在区间关闭或保持开启、关窗一类等锁存，以及下一笔翻页重开
// =====================================================================================================================
static void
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
static void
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

// =====================================================================================================================
// DSP-MPO-FILT scl filter：能力位、滤波选择与两类窗口的滤波位
// =====================================================================================================================
// 期望值按 docs/display/mpo/filter/design.md 的规则由下面的输入推出。
// 几何取三组真实输入：探针 -mpo -scaled 的 480×270 -> 960×540（交换链是窗口的一半）、YUV 平面的 A/B/C
// 三组、开发板实测的叠加平面（层 1、src 0,0,960,540、StretchQuality 2，第一个口在 CLUSTER3，1:1 与目标放大 2 倍）
// 与层 0 的桌面 1280×720 -> 1920×1080（虚拟模式下系统让平面 0 自己放大）。
static void
TestMpoSclFilter (void)
{
  static const uint32_t Modes[3] = { RKG_DISP_SCALE_MODE_NONE, RKG_DISP_SCALE_MODE_UP, RKG_DISP_SCALE_MODE_DOWN };
  static const uint32_t Quals[3] = { 0u, RKG_DISP_MPO_SQ_BILINEAR, RKG_DISP_MPO_SQ_HIGH };
  RKG_DISP_MPO_CAPS            Caps;
  RKG_DISP_MPO_WIN_IN          In;
  RKG_DISP_MPO_WIN_IN          ChkWin;
  RKG_DISP_MPO_WIN_IN          FlipWin;
  RKG_DISP_MPO_WIN_PLAN        Up1;
  RKG_DISP_MPO_WIN_PLAN        Up2;
  RKG_DISP_MPO_CL_IN           Cl;
  RKG_DISP_MPO_CL_PLAN         ClPlan;
  RKG_DISP_MPO_POOL            Pool;
  RKG_DISP_MPO_POOL_IN         PoolIn;
  RKG_DISP_MPO_CHECK3_IN       ChkIn;
  RKG_DISP_MPO_CHECK3          ChkOut;
  RKG_DISP_MPO_PLANE_IN        Plane;
  RKG_DISP_MPO_PLANE_IN        Planes[2];
  RKG_DISP_MPO_WIN             Item;
  RKG_DISP_MPO_LAYER0_GEOM     L0;
  RKG_DISP_MPO_LAYER0_TABLE_IN Tin;
  RKG_DISP_MPO_OV_PLAN         LPlan;
  RKG_DISP_WIN_GEOM            Geom;
  RKG_DISP_WIN_WRITE           Copy[RKG_DISP_LAYER_WRITES];
  uint32_t                     LKind;
  uint32_t                     LField;
  int32_t                      LValue;
  uint32_t                     M;
  uint32_t                     H;
  uint32_t                     Q;
  uint32_t                     I;
  uint32_t                     N;
  uint32_t                     Bad;
  uint32_t                     R;
  uint32_t                     Val;
  uint32_t                     Mask;
  uint32_t                     Reg;

  Section("DSP-MPO-FILT scl filter");

  // ---- 滤波选择：模式 0、1、2 × 横向、竖向 × 拉伸质量 0、1、2 共 18 格 ----
  // 只有"放大、横向、拉伸质量 2"一格回 2（双三次），其余 17 格回 1（双线性）。
  Bad = 0u;
  for (M = 0u; M < 3u; M++) {
    for (H = 0u; H < 2u; H++) {
      for (Q = 0u; Q < 3u; Q++) {
        R = RkgDispCalcMpoSclFilter(Modes[M], H, Quals[Q]);
        Bad += (R == (((Modes[M] == RKG_DISP_SCALE_MODE_UP) && (H == 1u) &&
                       (Quals[Q] == RKG_DISP_MPO_SQ_HIGH)) ? 2u : 1u))
                   ? 0u
                   : 1u;
      }
    }
  }
  Check(Bad == 0u, "18 cells (mode none/up/down x horizontal/vertical x quality 0/1/2): only mode up, horizontal, "
        "quality 2 gives 2, the other 17 give 1 (%u wrong)", Bad);

  // ---- 能力位：报双线性的分支同时报高于双线性的滤波 ----
  R = RkgDispCalcMpoCaps(0u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 0u && Caps.Caps == 0u && Caps.MaxStretchBits == 0u &&
            Caps.MaxShrinkBits == 0u,
        "caps for 0 planes: every field 0 (no plane, no filter at all)");
  R = RkgDispCalcMpoCaps(1u, RKG_DISP_WIN_CLUSTER2, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 1u && Caps.Caps == 0x000000D0u &&
            Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_4_BITS,
        "caps for 1 plane on the cluster2 desktop: %u plane(s), caps 0x%08X (stretch rgb, bilinear, high filter), "
        "stretch 4.0", Caps.MaxPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(1u, RKG_DISP_WIN_ESMART2, 0u, &Caps);
  Check(R == 1u && Caps.Caps == 0x000000D0u && Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_8_BITS,
        "caps for 1 plane on the esmart2 desktop: caps 0x%08X, stretch 8.0", Caps.Caps);
  R = RkgDispCalcMpoCaps(1u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.Caps == 0x000000D0u && Caps.MaxStretchBits == RKG_DISP_MPO_SHRINK_1_BITS,
        "caps for 1 plane with the port unknown: caps 0x%08X, stretch 1.0", Caps.Caps);
  R = RkgDispCalcMpoCaps(2u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 2u && Caps.MaxRgbPlanes == 2u && Caps.MaxYuvPlanes == 0u &&
            Caps.Caps == 0x000000D4u && Caps.MaxStretchBits == RKG_DISP_MPO_STRETCH_8_BITS,
        "caps for 2 planes: %u plane(s), %u rgb, %u yuv, caps 0x%08X", Caps.MaxPlanes, Caps.MaxRgbPlanes,
        Caps.MaxYuvPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(2u, 0u, 1u, &Caps);
  Check(R == 1u && Caps.MaxYuvPlanes == 1u && Caps.Caps == 0x000000F4u,
        "caps for 2 planes with one esmart overlay window: %u yuv plane(s), caps 0x%08X (stretch yuv added)",
        Caps.MaxYuvPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(3u, 0u, 0u, &Caps);
  Check(R == 1u && Caps.MaxPlanes == 3u && Caps.MaxRgbPlanes == 3u && Caps.MaxYuvPlanes == 0u &&
            Caps.Caps == 0x000000D4u,
        "caps for 3 planes: %u plane(s), %u rgb, caps 0x%08X", Caps.MaxPlanes, Caps.MaxRgbPlanes, Caps.Caps);
  R = RkgDispCalcMpoCaps(3u, 0u, 2u, &Caps);
  Check(R == 1u && Caps.MaxYuvPlanes == 2u && Caps.Caps == 0x000000F4u,
        "caps for 3 planes with two esmart overlay windows: %u yuv plane(s), caps 0x%08X", Caps.MaxYuvPlanes,
        Caps.Caps);

  // ---- Esmart RGB：480×270 -> 960×540，拉伸质量 2 与 1 各一次，其余各笔逐笔相同 ----
  WinBase(&In);
  In.Pitch = 1920u;                               // 480 × 4 字节
  In.BufW = 480u;
  In.BufH = 270u;
  In.SrcRight = 480;
  In.SrcBottom = 270;
  In.DstRight = 960;
  In.DstBottom = 540;
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up2);
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up1) == RKG_DISP_MPO_WIN_OK &&
            Up2.W[1].Mask == 0x000FFFFFu && Up2.W[1].Val == 0x00000059u && Up1.W[1].Val == 0x00000055u,
        "480x270 -> 960x540: scl_ctrl 0x%02X at quality 2 (horizontal up bicubic, vertical up bilinear), 0x%02X at "
        "quality 1, mask 0x%08X",
        Up2.W[1].Val, Up1.W[1].Val, Up2.W[1].Mask);
  Bad = 0u;
  for (I = 0u; I < RKG_DISP_MPO_WIN_WRITES; I++) {
    if (I != 1u) {
      Bad += ((Up2.W[I].Off == Up1.W[I].Off) && (Up2.W[I].Mask == Up1.W[I].Mask) && (Up2.W[I].Val == Up1.W[I].Val))
                 ? 0u
                 : 1u;
    }
  }
  Check(Bad == 0u, "480x270 -> 960x540: the other %u writes are the same at quality 1 and 2 (%u differ)",
        RKG_DISP_MPO_WIN_WRITES - 1u, Bad);

  // ---- Esmart RGB 单轴放大与 1:1，拉伸质量 2：只有横向放大写双三次 ----
  WinBase(&In);
  In.Pitch = 5120u;                               // 1280 × 4 字节
  In.BufW = 1280u;
  In.BufH = 1080u;
  In.SrcRight = 1280;
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000049u,
        "horizontal 1280 -> 1920 only: scl_ctrl 0x%02X (horizontal up bicubic, vertical 1:1 bilinear)", Up1.W[1].Val);
  WinBase(&In);
  In.BufH = 720u;
  In.SrcBottom = 720;
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000054u,
        "vertical 720 -> 1080 only: scl_ctrl 0x%02X (vertical up stays bilinear)", Up1.W[1].Val);
  WinBase(&In);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000044u,
        "1:1 1920x1080 at quality 2: scl_ctrl 0x%02X (no scaling, both axes bilinear)", Up1.W[1].Val);

  // ---- Esmart YUV：YUV 平面的三组原样输入（A 1:1、B 放大、C 打包格式），各以拉伸质量 1 与 2 ----
  // A：NV12 1920×1080 1:1，色度一组 2 倍放大
  YuvWinBase(&In);
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up2) == RKG_DISP_MPO_WIN_OK &&
            Up1.W[2].Val == 0x00005544u && Up2.W[2].Val == 0x00005944u,
        "A nv12 1:1 1920x1080: scl_ctrl 0x%08X at quality 1, 0x%08X at quality 2 (chroma horizontal up bicubic)",
        Up1.W[2].Val, Up2.W[2].Val);
  // B：NV12 1280×720 放大到 1920×1080
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.YuvCsc = RKG_DISP_CSC_BT601L;
  In.Pitch = 1280u;
  In.ChromaOffset = 0xE1000ull;
  In.Pa = 0xE0000000ull;
  In.SrcRight = 1280;
  In.SrcBottom = 720;
  In.DstRight = 1920;
  In.DstBottom = 1080;
  In.BufW = 1280u;
  In.BufH = 720u;
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up2) == RKG_DISP_MPO_WIN_OK &&
            Up1.W[2].Val == 0x00005555u && Up2.W[2].Val == 0x00005959u,
        "B nv12 1280x720 -> 1920x1080: scl_ctrl 0x%08X at quality 1, 0x%08X at quality 2 (brightness both axes and "
        "chroma horizontal up bicubic)", Up1.W[2].Val, Up2.W[2].Val);
  // C：YUY2 1920×1080 1:1
  YuvWinBase(&In);
  In.Window = RKG_DISP_WIN_ESMART2;
  In.YrgbId = 0x0Cu;
  In.UvId = 0x0Du;
  In.Bus = 1u;
  In.Format = RKG_DISP_MPO_FMT_YUY2;
  In.Pitch = 3840u;
  In.ChromaOffset = 0u;
  In.Pa = 0xE0000000ull;
  In.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&In, &Up2) == RKG_DISP_MPO_WIN_OK &&
            Up1.W[2].Val == 0x00004544u && Up2.W[2].Val == 0x00004944u,
        "C yuy2 1:1 1920x1080: scl_ctrl 0x%08X at quality 1, 0x%08X at quality 2",
        Up1.W[2].Val, Up2.W[2].Val);

  // ---- Cluster：开发板实测的叠加平面（层 1、src 0,0,960,540、StretchQuality 2、CLUSTER3），1:1 与目标放大 2 倍 ----
  ClBase(&Cl, RKG_DISP_WIN_CLUSTER3);
  Cl.YrgbId = 0x06u;                              // CLUSTER3 的读通道号（池的读通道号表）
  Cl.UvId = 0x07u;
  Cl.Pitch = 3840u;                               // 960 × 4 字节
  Cl.SrcRight = 960;
  Cl.SrcBottom = 540;
  Cl.DstLeft = 480;
  Cl.DstTop = 270;
  Cl.DstRight = 1440;
  Cl.DstBottom = 810;
  R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
  Check(R == RKG_DISP_MPO_CL_OK && ClPlan.W[1].Off == 0x1604u && ClPlan.W[1].Mask == 0x3000F00Cu &&
            ClPlan.W[1].Val == 0x00000000u && (ClPlan.W[1].Val & RKG_DISP_MPO_CL_CTRL1_BIC_COE) == 0u,
        "board overlay 960x540 at (480,270) 1:1: ctrl1 mask 0x%08X value 0x%08X (modes none, bic_coe_sel 0)",
        ClPlan.W[1].Mask, ClPlan.W[1].Val);
  Cl.DstLeft = 0;
  Cl.DstTop = 0;
  Cl.DstRight = 1920;
  Cl.DstBottom = 1080;
  R = RkgDispCalcMpoClusterOpenWrites(&Cl, &ClPlan);
  Check(R == RKG_DISP_MPO_CL_OK && ClPlan.W[1].Mask == 0x3000F00Cu && ClPlan.W[1].Val == 0x00005000u &&
            (ClPlan.W[1].Val & RKG_DISP_MPO_CL_CTRL1_BIC_COE) == 0u,
        "the same plane 960x540 -> 1920x1080: ctrl1 0x%08X (both axes up; horizontal up is fixed bicubic in hardware, "
        "bic_coe_sel 0)", ClPlan.W[1].Val);

  // ---- 读改写：寄存器现值带着系数位（0x0C）或 GT2（0x10000000）时，按新掩码合成后都被清掉 ----
  Bad = 0u;
  for (I = 0u; I < 2u; I++) {
    static const uint32_t Before[2] = { 0x0000000Cu, 0x1000500Cu };

    Reg = (Before[I] & ~0x3000F00Cu) | (0x00005000u & 0x3000F00Cu);
    Bad += (Reg == 0x00005000u) ? 0u : 1u;
  }
  Check(Bad == 0u, "read-modify-write over ctrl1 0x0000000C and 0x1000500C with mask 0x3000F00C: both end at "
        "0x00005000 (bic_coe_sel and gt2 cleared)");

  // ---- 核对试算与翻页排表：同一个 ESMART0 平面（NV12 1280×720 -> 1920×1080、拉伸质量 2）两次的 SCL_CTRL 相同 ----
  memset(&Plane, 0, sizeof(Plane));
  Plane.LayerIndex = 1u;
  Plane.Window = RKG_DISP_WIN_ESMART0;
  Plane.Enabled = 1u;
  Plane.Format = RKG_DISP_MPO_FMT_NV12;
  Plane.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Plane.AllocWidth = 1280u;
  Plane.AllocHeight = 720u;
  Plane.Pitch = 1280u;
  Plane.ChromaOffset = 0xE1000ull;
  Plane.SegScannable = 1u;
  Plane.SrcRight = 1280;
  Plane.SrcBottom = 720;
  Plane.DstRight = 1920;
  Plane.DstBottom = 1080;
  Plane.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Plane.ColorSpace = 8u;
  Plane.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Plane.SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED;
  memset(&Item, 0, sizeof(Item));
  Item.Win = RKG_DISP_WIN_ESMART0;
  Item.YrgbId = 0x0Au;
  Item.UvId = 0x0Bu;
  Item.Bus = 0u;
  // 核对一侧用占位地址（RKG_DISP_MPO_CHECK_PA），翻页一侧用真实地址；两处之后补的 YUV 三项相同
  RkgDispCalcMpoPlaneWinIn(&Plane, &Item, 1920u, 1080u, RKG_DISP_MPO_CHECK_PA, RKG_DISP_MPO_WIRE_RGB, 0u, &ChkWin);
  ChkWin.ChromaOffset = Plane.ChromaOffset;
  ChkWin.Y2r = 1u;
  ChkWin.YuvCsc = RKG_DISP_CSC_BT709L;
  RkgDispCalcMpoPlaneWinIn(&Plane, &Item, 1920u, 1080u, 0xE0000000ull, RKG_DISP_MPO_WIRE_RGB, 0u, &FlipWin);
  FlipWin.ChromaOffset = Plane.ChromaOffset;
  FlipWin.Y2r = 1u;
  FlipWin.YuvCsc = RKG_DISP_CSC_BT709L;
  R = RkgDispCalcMpoWindowWrites(&ChkWin, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && RkgDispCalcMpoWindowWrites(&FlipWin, &Up2) == RKG_DISP_MPO_WIN_OK &&
            ChkWin.StretchQuality == RKG_DISP_MPO_SQ_HIGH && FlipWin.StretchQuality == ChkWin.StretchQuality &&
            Up1.SclCtrl == 0x00005959u && Up2.SclCtrl == Up1.SclCtrl,
        "check trial (placeholder address) and flip (real address) on the same plane: stretch %u in both inputs, "
        "scl_ctrl 0x%08X in both", ChkWin.StretchQuality, Up1.SclCtrl);

  // ---- 层 0 的 Esmart 桌面：ESMART2、1280×720 -> 1920×1080，拉伸质量 2 与 1；复制第二个口的同一缩放不填滤波 ----
  memset(&Plane, 0, sizeof(Plane));
  Plane.LayerIndex = 0u;
  Plane.Window = RKG_DISP_WIN_ESMART2;
  Plane.Enabled = 1u;
  Plane.Format = RKG_DISP_FMT_A8R8G8B8;
  Plane.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Plane.AllocWidth = 1280u;
  Plane.AllocHeight = 720u;
  Plane.Pitch = 5120u;
  Plane.SrcRight = 1280;
  Plane.SrcBottom = 720;
  Plane.DstRight = 1920;
  Plane.DstBottom = 1080;
  Plane.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Plane.ColorSpace = RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
  Plane.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Plane.SdrWhiteLevel = RKG_DISP_MPO_SDR_WHITE_DEFAULT;
  RkgDispCalcMpoLayer0Geom(&Plane, NULL, 1920u, 1080u, &L0);
  memset(&Tin, 0, sizeof(Tin));
  Tin.Window = RKG_DISP_WIN_ESMART2;
  Tin.Format = Plane.Format;
  Tin.Layout = Plane.Layout;
  Tin.BufW = Plane.AllocWidth;
  Tin.BufH = Plane.AllocHeight;
  Tin.Pitch = Plane.Pitch;
  Tin.Pa = RKG_DISP_MPO_CHECK_PA;
  Tin.SysStatus0 = 0u;
  Tin.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
  Tin.L0 = &L0;
  Val = 0xFFFFFFFFu;
  Mask = 0u;
  N = 0u;
  R = RkgDispMpoLayer0Table(&Tin, &LPlan, &LKind, &LField, &LValue);
  for (I = 0u; I < LPlan.E.Writes; I++) {
    if (LPlan.E.W[I].Off == 0x1C30u) {
      Val = LPlan.E.W[I].Val;
      Mask = LPlan.E.W[I].Mask;
      N++;
    }
  }
  Check(R == RKG_DISP_MPO_FL_OK && LKind == RKG_DISP_MPO_KIND_ESMART && N == 1u && Val == 0x00000059u &&
            Mask == RKG_DISP_LAYER_SCL_CTRL_MASK,
        "layer 0 esmart2 1280x720 -> 1920x1080 at quality 2: scl_ctrl 0x%02X, mask 0x%02X (%u write(s) at 0x1C30)",
        Val, Mask, N);
  // 复合几何带上层 0 平面的拉伸质量：翻页一侧按它与核对调同一个滤波函数（RkgDispCalcMpoSclFilter），
  // 桌面写表得到的 SCL_CTRL 与核对试算的值相同（开发板实测的层 0 平面：源 1280×720 → 1920×1080、拉伸质量 2）
  Check(L0.StretchQuality == RKG_DISP_MPO_SQ_HIGH && L0.ModeX == RKG_DISP_SCALE_MODE_UP &&
            RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality) == 2u,
        "the layer 0 geometry at quality 2 carries %u, horizontal mode %u, filter code %u (want 2)",
        L0.StretchQuality, L0.ModeX, RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality));
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWritesFilter(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom,
                                         RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality), Copy,
                                         RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u && Copy[1].Val == Val,
        "the flip side table on the same layer 0 geometry at quality 2: scl_ctrl 0x%02X (the check trial wrote 0x%02X)",
        Copy[1].Val, Val);
  Tin.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  R = RkgDispMpoLayer0Table(&Tin, &LPlan, &LKind, &LField, &LValue);
  Val = 0xFFFFFFFFu;
  for (I = 0u; I < LPlan.E.Writes; I++) {
    if (LPlan.E.W[I].Off == 0x1C30u) {
      Val = LPlan.E.W[I].Val;
    }
  }
  Check(R == RKG_DISP_MPO_FL_OK && Val == 0x00000055u,
        "the same layer 0 at quality 1: scl_ctrl 0x%02X (bilinear)", Val);
  // 质量 1 的复合几何带 1，翻页一侧的滤波码是 1：两处都是双线性
  Plane.StretchQuality = RKG_DISP_MPO_SQ_BILINEAR;
  RkgDispCalcMpoLayer0Geom(&Plane, NULL, 1920u, 1080u, &L0);
  Check(L0.StretchQuality == RKG_DISP_MPO_SQ_BILINEAR &&
            RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality) == 1u,
        "the same layer 0 plane at quality 1: geometry carries %u, filter code %u", L0.StretchQuality,
        RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality));
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWritesFilter(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom,
                                         RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality), Copy,
                                         RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u && Copy[1].Val == Val,
        "the flip side table on the same layer 0 geometry at quality 1: scl_ctrl 0x%02X (the check trial wrote 0x%02X)",
        Copy[1].Val, Val);
  // 复制第二个口的同一缩放走 RkgDispCalcLayerWindowWrites（不填横向滤波）：仍是双线性，与改动前相同
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWrites(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom, Copy, RKG_DISP_LAYER_WRITES);
  Check(N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u && Copy[1].Val == 0x00000055u &&
            Copy[1].Mask == RKG_DISP_LAYER_SCL_CTRL_MASK,
        "the copy path (no filter argument) on the same geometry: scl_ctrl 0x%02X, mask 0x%02X", Copy[1].Val,
        Copy[1].Mask);

  // ---- 枚举的未定值：拉伸质量 0 在 1:1 下写 0x44；0xFFFFFFFF 核对拒，字段与取值与改动前相同 ----
  WinBase(&In);
  In.StretchQuality = 0u;
  R = RkgDispCalcMpoWindowWrites(&In, &Up1);
  Check(R == RKG_DISP_MPO_WIN_OK && Up1.W[1].Val == 0x00000044u,
        "1:1 at stretch quality 0 (the enum's unset value): scl_ctrl 0x%02X, written and accepted", Up1.W[1].Val);
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = MPO_LS_P0_CL2;
  PoolIn.PortSel = MPO_PS_A;
  PoolIn.Port = RKG_DISP_PORT0;
  PoolIn.Mpo = 1u;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER2;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);
  M33Base(&ChkIn, Planes, &Pool);
  Planes[1].Window = Pool.Overlay2.Win;
  Planes[1].StretchQuality = 0xFFFFFFFFu;
  R = RkgDispCalcMpoCheck3(&ChkIn, &ChkOut);
  Check(R == RKG_DISP_MPO_CHK_REJECT && ChkOut.Plane == 1u && ChkOut.Field == RKG_DISP_MPO_F_STRETCH &&
            ChkOut.Value == 0xFFFFFFFFu && ChkOut.SrcW == 1920u && ChkOut.SrcH == 1080u && ChkOut.DstW == 1920u &&
            ChkOut.DstH == 1080u,
        "stretch quality 0xFFFFFFFF (outside the enum): rejected at plane %u, field %s, value 0x%08X, src %ux%u "
        "dst %ux%u", ChkOut.Plane, RkgDispCalcMpoFieldName(ChkOut.Field), ChkOut.Value, ChkOut.SrcW, ChkOut.SrcH,
        ChkOut.DstW, ChkOut.DstH);
}

// =====================================================================================================================
// DSP-MPO-FILT scl flip chain：开发板第二个口的 NV12 叠加平面按翻页的纯函数链算 ESMART0 的 SCL_CTRL
// =====================================================================================================================
// 链与翻页一侧（RkgDispMpoFlipPrepare）相同：平面属性搬进纯结构（照 RkgDispMpoPlaneFromAttr 的填法）→
// RkgDispCalcMpoOverlayPath → RkgDispCalcMpoAssign → RkgDispCalcMpoPlaneWinIn → RkgDispCalcMpoYuvCsc →
// RkgDispCalcMpoFlipTable，取清单里写 ESMART0 +0x30（0x1830）的那一笔。
// 开发板实测输入：层序 0x76543120、归属 0xA5A47730，CLUSTER1 桌面、ESMART0 叠加；屏 1920×1080；
// 放大一例 NV12 480×270、行距 512、色度起点 0x21C00、亮度 0x43786000，目标 480,270,1440,810；
// 1:1 一例 NV12 960×540、行距 1024、色度起点 0x87000、亮度 0x437EC000，目标同上；ColorSpaceType 8。
// 稳态的翻页只提层 1（1 个平面，桌面地址不换），开窗那一次提层 0 与层 1（2 个平面），两种都核。
// 搬进纯结构之后与驱动一样经 RkgDispCalcMpoFlipQuality 换算拉伸质量。开发板实测：系统翻页给的拉伸质量是 0。
// 期望值按 docs/display/mpo/filter/testing.md 的期望表：拉伸质量 2 与 0 为 0x5959 / 0x5944，1 为 0x5555 / 0x5544。
static uint32_t
SclChainFlip (const RKG_DISP_MPO_POOL *Pool, int32_t SrcW, int32_t SrcH, uint32_t Pitch, uint64_t Chroma, uint64_t Pa,
              uint32_t Quality, uint32_t Planes, uint64_t DeskPa, uint32_t *Mask, uint32_t *Win)
{
  static RKG_DISP_MPO_FLIP    Table;
  static RKG_DISP_MPO_FLIP_IN Fin;
  RKG_DISP_MPO_PLANE_IN       Pl;
  RKG_DISP_MPO_PLANE_IN       Mapped;
  RKG_DISP_MPO_ASSIGN_IN      AsgIn;
  RKG_DISP_MPO_ASSIGN         Asg;
  RKG_DISP_MPO_YUV_CSC_IN     CscIn;
  RKG_DISP_MPO_YUV_CSC        CscOut;
  uint32_t                    ScreenW = 0u;
  uint32_t                    ScreenH = 0u;
  uint32_t                    Val = 0xFFFFFFFFu;
  uint32_t                    I;

  *Mask = 0u;
  *Win = 0u;
  memset(&Pl, 0, sizeof(Pl));
  Pl.LayerIndex = 1u;
  Pl.Enabled = 1u;
  Pl.Format = RKG_DISP_MPO_FMT_NV12;
  Pl.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Pl.AllocWidth = (uint32_t)SrcW;
  Pl.AllocHeight = (uint32_t)SrcH;
  Pl.Pitch = Pitch;
  Pl.ChromaOffset = Chroma;
  Pl.SegScannable = 1u;
  Pl.SrcRight = SrcW;
  Pl.SrcBottom = SrcH;
  Pl.DstLeft = 480;
  Pl.DstTop = 270;
  Pl.DstRight = 1440;
  Pl.DstBottom = 810;
  Pl.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Pl.ColorSpace = 8u;
  Pl.StretchQuality = RkgDispCalcMpoFlipQuality(Quality);
  if (RkgDispCalcMpoOverlayPath(&Pl, NULL, 1920u, 1080u, &Mapped, &ScreenW, &ScreenH) != RKG_DISP_MPO_PATH_OK) {
    return Val;
  }
  memset(&AsgIn, 0, sizeof(AsgIn));
  AsgIn.Pool = Pool;
  AsgIn.Layer[0].State = RKG_DISP_MPO_AS_ON;
  AsgIn.Layer[0].Need = RkgDispCalcMpoPlaneNeed(Mapped.Format, Mapped.Layout);
  if (RkgDispCalcMpoAssign(&AsgIn, &Asg) != RKG_DISP_MPO_AS_OK) {
    return Val;
  }
  memset(&Fin, 0, sizeof(Fin));
  Fin.Port = RKG_DISP_PORT1;
  Fin.Planes = Planes;
  Fin.MaxPlanes = Pool->Planes;
  Fin.PoolPlanes = Pool->Planes;
  Fin.Layer = 1u;
  Fin.DeskWin = Pool->Desktop.Win;
  Fin.OverWin = Asg.Win[0];
  Fin.OverMixerOff = Asg.Item[0].MixerOff;
  Fin.DeskMixerOff = Pool->Desktop.MixerOff;
  Fin.DeskBlend = RKG_DISP_MPO_BLEND_ALPHA;
  Fin.ScreenW = ScreenW;
  Fin.ScreenH = ScreenH;
  Fin.DeskPa = DeskPa;
  Fin.SysStatus0 = 0x00001002u;
  Mapped.Window = Asg.Win[0];
  RkgDispCalcMpoPlaneWinIn(&Mapped, &Asg.Item[0], ScreenW, ScreenH, Pa, RKG_DISP_MPO_WIRE_RGB, 0u, &Fin.Over);
  memset(&CscIn, 0, sizeof(CscIn));
  memset(&CscOut, 0, sizeof(CscOut));
  CscIn.ColorSpace = Mapped.ColorSpace;
  CscIn.OutputColorSpace = 0u;
  CscIn.Encoding = RKG_DISP_MPO_WIRE_RGB;
  CscIn.WireCsc = 0u;
  if (RkgDispCalcMpoYuvCsc(&CscIn, &CscOut) != RKG_DISP_MPO_YUV_OK) {
    return Val;
  }
  Fin.Over.ChromaOffset = Mapped.ChromaOffset;
  Fin.Over.Y2r = CscOut.Y2r;
  Fin.Over.YuvCsc = CscOut.Csc;
  if (RkgDispCalcMpoFlipTable(&Fin, &Table) != RKG_DISP_MPO_FL_OK) {
    return Val;
  }
  *Win = Table.OvWin[0];
  for (I = 1u; I < Table.Count; I++) {
    if (Table.W[I].Off == 0x1830u) {
      Val = Table.W[I].Val;
      *Mask = Table.W[I].Mask;
    }
  }
  return Val;
}

static void
TestMpoSclFlipChain (void)
{
  static const struct {
    int32_t     SrcW;
    int32_t     SrcH;
    uint32_t    Pitch;
    uint64_t    Chroma;
    uint64_t    Pa;
    uint32_t    Quality;
    uint32_t    Expect;
    const char *What;
  } Cases[] = {
    { 480, 270, 512u, 0x21C00ull, 0x43786000ull, RKG_DISP_MPO_SQ_HIGH, 0x00005959u, "480x270 -> 960x540 quality 2" },
    { 960, 540, 1024u, 0x87000ull, 0x437EC000ull, RKG_DISP_MPO_SQ_HIGH, 0x00005944u, "960x540 1:1 quality 2" },
    { 480, 270, 512u, 0x21C00ull, 0x43786000ull, RKG_DISP_MPO_SQ_BILINEAR, 0x00005555u, "480x270 -> 960x540 quality 1" },
    { 960, 540, 1024u, 0x87000ull, 0x437EC000ull, RKG_DISP_MPO_SQ_BILINEAR, 0x00005544u, "960x540 1:1 quality 1" },
    { 480, 270, 512u, 0x21C00ull, 0x43786000ull, 0u, 0x00005959u, "480x270 -> 960x540 quality 0 (board flip value)" },
    { 960, 540, 1024u, 0x87000ull, 0x437EC000ull, 0u, 0x00005944u, "960x540 1:1 quality 0 (board flip value)" },
  };
  RKG_DISP_MPO_POOL_IN PoolIn;
  RKG_DISP_MPO_POOL    Pool;
  uint32_t             Val;
  uint32_t             Mask;
  uint32_t             Win;
  uint32_t             I;

  Section("DSP-MPO-FILT scl flip chain");
  memset(&PoolIn, 0, sizeof(PoolIn));
  PoolIn.LayerSel = 0x76543120u;
  PoolIn.PortSel = 0xA5A47730u;
  PoolIn.Port = RKG_DISP_PORT1;
  PoolIn.HwCursor = 1u;
  PoolIn.Mpo = 1u;
  PoolIn.DeskCluster = RKG_DISP_DESK_CL_VP0 | RKG_DISP_DESK_CL_VP1;
  PoolIn.DeskWin = RKG_DISP_WIN_CLUSTER1;
  (void)RkgDispCalcMpoPool(&PoolIn, &Pool);
  Check(Pool.Planes == 2u && Pool.Desktop.Win == RKG_DISP_WIN_CLUSTER1 && Pool.Overlay.Win == RKG_DISP_WIN_ESMART0,
        "board port 1 pool (layer sel 0x76543120, port sel 0xA5A47730): %u planes, cluster1 desktop, esmart0 overlay",
        Pool.Planes);
  for (I = 0u; I < sizeof(Cases) / sizeof(Cases[0]); I++) {
    Val = SclChainFlip(&Pool, Cases[I].SrcW, Cases[I].SrcH, Cases[I].Pitch, Cases[I].Chroma, Cases[I].Pa,
                       Cases[I].Quality, 1u, 0ull, &Mask, &Win);
    Check(Val == Cases[I].Expect && Mask == 0x000FFFFFu && Win == RKG_DISP_WIN_ESMART0,
          "steady flip (layer 1 only) %s: esmart0 scl_ctrl 0x%08X mask 0x%08X (expect 0x%08X)", Cases[I].What, Val,
          Mask, Cases[I].Expect);
    Val = SclChainFlip(&Pool, Cases[I].SrcW, Cases[I].SrcH, Cases[I].Pitch, Cases[I].Chroma, Cases[I].Pa,
                       Cases[I].Quality, 2u, 0x42F9D000ull, &Mask, &Win);
    Check(Val == Cases[I].Expect && Mask == 0x000FFFFFu && Win == RKG_DISP_WIN_ESMART0,
          "opening flip (layers 0 and 1) %s: esmart0 scl_ctrl 0x%08X mask 0x%08X (expect 0x%08X)", Cases[I].What, Val,
          Mask, Cases[I].Expect);
  }
}

// 翻页给的拉伸质量的换算（RkgDispCalcMpoFlipQuality）：1 照用，0（开发板实测的翻页值，枚举没有定义）、2 与 3 起按 2；
// 桌面层（层 0 的 Esmart 桌面窗口）翻页一侧同样先换算：开发板实测的翻页值 0 经换算后横向放大写双三次。
static void
TestMpoFlipQuality (void)
{
  static const struct {
    uint32_t In;
    uint32_t Expect;
  } Cases[] = {
    { 0u, RKG_DISP_MPO_SQ_HIGH },
    { RKG_DISP_MPO_SQ_BILINEAR, RKG_DISP_MPO_SQ_BILINEAR },
    { RKG_DISP_MPO_SQ_HIGH, RKG_DISP_MPO_SQ_HIGH },
    { 3u, RKG_DISP_MPO_SQ_HIGH },
    { 0xFFFFFFFFu, RKG_DISP_MPO_SQ_HIGH },
  };
  RKG_DISP_MPO_PLANE_IN    Plane;
  RKG_DISP_MPO_LAYER0_GEOM L0;
  RKG_DISP_WIN_GEOM        Geom;
  RKG_DISP_WIN_WRITE       Copy[RKG_DISP_LAYER_WRITES];
  uint32_t                 N;
  uint32_t                 I;

  Section("DSP-MPO-FILT flip stretch quality");
  for (I = 0u; I < sizeof(Cases) / sizeof(Cases[0]); I++) {
    Check(RkgDispCalcMpoFlipQuality(Cases[I].In) == Cases[I].Expect,
          "flip stretch quality %u -> %u (expect %u)", Cases[I].In, RkgDispCalcMpoFlipQuality(Cases[I].In),
          Cases[I].Expect);
  }
  // 桌面层：ESMART2、1280×720 -> 1920×1080，翻页给 0，与驱动一样先换算再进复合几何
  memset(&Plane, 0, sizeof(Plane));
  Plane.LayerIndex = 0u;
  Plane.Window = RKG_DISP_WIN_ESMART2;
  Plane.Enabled = 1u;
  Plane.Format = RKG_DISP_FMT_A8R8G8B8;
  Plane.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
  Plane.AllocWidth = 1280u;
  Plane.AllocHeight = 720u;
  Plane.Pitch = 5120u;
  Plane.SrcRight = 1280;
  Plane.SrcBottom = 720;
  Plane.DstRight = 1920;
  Plane.DstBottom = 1080;
  Plane.Rotation = RKG_DISP_MPO_ROT_IDENTITY;
  Plane.StretchQuality = RkgDispCalcMpoFlipQuality(0u);
  RkgDispCalcMpoLayer0Geom(&Plane, NULL, 1920u, 1080u, &L0);
  RkgDispCalcMpoLayer0WinIn(&L0, Plane.Format, Plane.Pitch, &Geom, NULL, NULL);
  N = RkgDispCalcLayerWindowWritesFilter(RKG_DISP_WIN_ESMART2, 0x10000000ull, &Geom,
                                         RkgDispCalcMpoSclFilter(L0.ModeX, 1u, L0.StretchQuality), Copy,
                                         RKG_DISP_LAYER_WRITES);
  Check(L0.StretchQuality == RKG_DISP_MPO_SQ_HIGH && N == RKG_DISP_LAYER_WRITES && Copy[1].Off == 0x1C30u &&
            Copy[1].Val == 0x00000059u,
        "desktop esmart2 1280x720 -> 1920x1080, flip quality 0 (board value): geometry carries %u, scl_ctrl 0x%02X "
        "(expect 0x59)", L0.StretchQuality, Copy[1].Val);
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

static void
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

int
main (void)
{
  TestMpoPool();
  TestMpoOrder();
  TestMpoSlotSplit();
  TestMpoSlotSplitApply();
  TestMpoCaps();
  TestMpoCheck();
  TestMpoSourcePort();
  TestMpoWin();
  TestMpoEnable();
  TestMpoFlip();
  TestMpoClose();
  TestMpoVsync();
  TestMpoCluster();
  TestMpoClusterAfbc();
  TestMpoFlipAfbc();
  TestMpoDeskLayer();
  TestMpoDdiCount();
  TestMpoLayers();
  TestMpoCommit();
  TestMpoWait();
  TestMpoCloseId();
  TestMpoRefuse();
  TestMpoDefaults();
  TestMpoDeskOff();
  TestMpoDeskOnly();
  TestMpoReset();
  TestMpoRawKind();
  TestMpoPostCompSwitch();
  TestMpoPostCompFold();
  TestMpoPathMap();
  TestMpoYuvFormat();
  TestMpoYuvCsc();
  TestMpoYuvWin();
  TestMpoAssign();
  TestMpoLayerWindow();
  TestMpoCl0();
  TestMpoPoolRegs();
  TestMpoYuvCheck();
  TestMpoYuvFlip();
  TestMpoAllOff();
  TestMpoYuvBoard();
  TestMpoSclFilter();
  TestMpoSclFlipChain();
  TestMpoFlipQuality();
  TestDpHdrDesk();
  Section(NULL);

  printf("\n=== summary\n");
  for (int s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
  } else {
    printf("RESULT: PASS\n");
  }
  return gFail;
}
