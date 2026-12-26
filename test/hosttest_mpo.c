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
// 编译（MSVC x64，见 test\run-disp.ps1 第 4 节）：本文件与 test\disp\mpo_*.c 各编成一个目标文件，再同
//   driver\dispout_mpo_calc.c、driver\dispout_calc.c 一起链接；/W4 /WX /utf-8 /I ..\driver。
// 文件分工：本文件只有检查骨架（Check、Section、分节小计）、影子寄存器夹具（Shadow*，pool、flip、cluster 三份共用）
//   与 main；各节按主题分在 test/disp/mpo_*.c，跨源文件共用的声明在 test/disp/hosttest_mpo.h。新增一节时，在对应
//   的 mpo_*.c 写入口函数、在 hosttest_mpo.h 声明、在 main 里按位置调用；main 的调用顺序就是输出顺序。
#include "disp/hosttest_mpo.h"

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

void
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

void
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

uint32_t gShadowLive[SHADOW_REGS];
uint32_t gShadowPend[SHADOW_REGS];

// 驱动的软件寄存器缓存（dispout_vop2.c 的 RkgDispVop2ReadCached / RkgDispVop2WriteReg）的模型：格的编码与区间
// 用同一组纯函数。没有记下的格第一次读时取硬件读回的生效值。
static uint64_t gShadowCache[RKG_DISP_VOP2_CACHE_SLOTS];

void
ShadowReset (void)
{
  memset(gShadowLive, 0, sizeof(gShadowLive));
  memset(gShadowPend, 0, sizeof(gShadowPend));
  memset(gShadowCache, 0, sizeof(gShadowCache));
}

// 开发板上读到的现值：已生效与待生效相同。
void
ShadowSet (uint32_t Off, uint32_t Val)
{
  gShadowLive[(Off / 4u) % SHADOW_REGS] = Val;
  gShadowPend[(Off / 4u) % SHADOW_REGS] = Val;
}

uint32_t
ShadowRead (uint32_t Off)
{
  return gShadowLive[(Off / 4u) % SHADOW_REGS];
}

// 按写表逐笔读改写。Cached = 1 是驱动的写法：底值取软件缓存（没有记下时取读回值并记下），写入后记下新值；
// Cached = 0 是只按读回值做读改写的旧写法，用来复现开发板上的读数。Wrote 非空时回每笔写进去的整字。
void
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
void
ShadowCommit (void)
{
  if ((gShadowLive[RKG_DISP_VOP2_OVL_CTRL / 4u] & RKG_DISP_VOP2_OVL_CTRL_REGDONE_IMD) == 0u) {
    return;
  }
  memcpy(gShadowLive, gShadowPend, sizeof(gShadowLive));
}

// VP 出帧：帧同步的写组在帧起点整组取走，与 bit28 无关。写表用例（AFBC、翻页）用它模拟"写完、下一帧生效"。
void
ShadowFrame (void)
{
  memcpy(gShadowLive, gShadowPend, sizeof(gShadowLive));
}

// 写表执行之后、提交生效之后，逐笔读回该笔的寄存器，按该笔的掩码比该笔要写的值（同一寄存器的几笔掩码不重叠，
// 各比各的位）。回不一致的笔数，*First 回第一笔的下标（没有时回笔数）。
uint32_t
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
