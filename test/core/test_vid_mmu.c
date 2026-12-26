// test_vid_mmu.c：hosttest_core 的用例之一，覆盖视频的 IOMMU、复位与中断——瑞芯微 IOMMU 第 2 版、
//   Verisilicon IOMMU 1.2、影子页表与扣留链、页错误，编码核、AV1 与 vdec0 的复位入口，rkjpegd、AV1、
//   编码核与中断分派。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// 同一节的作业开始时切换页目录与读回比较（TestVidMmu 的末尾调用）
static void TestVidMmuSwitch(void);
// 写日志里写 vdec0 窗口的笔数（与写前通知次数应相等：通知也只对写这个窗口的步骤）
static uint32_t
VidJrnlVdec (const VID_SIM *S)
{
  uint32_t I;
  uint32_t N = 0u;

  for (I = 0u; I < S->NWr && I < VID_SIM_JOURNAL; I++) {
    if (S->J[I].Space == (uint8_t)RKG_VID_SP_VDEC0) {
      N++;
    }
  }
  return N;
}

// =====================================================================================================================
// VID-MMU-VSI（AV1 的 Verisilicon IOMMU 1.2）：页表项、目录项与 PTA 项的编码与反解、IOVA 的两级下标、
//   打开分页、关闭分页、刷 TLB、切换目录四张步骤表与故障的解码（header-only video_vsi_calc.h；上电链与作业的
//   硬件入口、影子同步的编码用同一份表与执行器）。模拟寄存器是本节自备的一小块（VSI 窗口 0x600 字节，寄存器
//   直存），不复用 VID_SIM：它的空间表没有 VSI 窗口。真实输入：AV1 单元还没有在开发板上过电，0x384 与 0x388
//   的读数按三类输入（0、0xFFFFFFFF、任意非零）；编码的三个物理地址取 0xFFFFF000、0x100000000、
//   0xFFFFFFF000，编不出的地址另取 0、64 字节对齐而不到 4 KiB 的 0x1040 与低 12 位非 0 的 0x1001；另取开发板
//   已实测的三个第 2 版目录地址（0x4_4BF1_D000、0x1_08E6_7000、0x1_4E8C_C000，见 VID-MMU-RKMMU 一节，都在
//   4 GiB 以上）核对 VSI 的目录项与 PTA 项编不出——VSI 的表页必须走 4 GiB 以下的取页回调；页表项的对照地址
//   取 vdec0 第一个解码分配映射的 0x10200000（开发板实测，同 VID-MMU-SHAD 一节），页错误的读回诊断那一例的
//   页表页 0x0E8CD000 用于目录项与 PTA 项的编码（同 VID-MMU-PF 一节）。
// =====================================================================================================================

// VSI 用例的模拟寄存器：写日志与 VID_SIM 同一结构（期望行核对用），寄存器直存（写模型只有 0x388 的 bit0 随
//   写值打开或关闭，直存已表达），冻结只针对 0x388 的读数（轮询超时用例）
typedef struct _VID_VSI_SIM {
  uint32_t W[0x600u / 4u];         // VSI 窗口的寄存器（偏移 / 4 存放）
  VID_SIM_WR J[VID_SIM_JOURNAL];   // 写日志
  uint32_t NWr;
  uint32_t Notify;                 // 写前通知次数：执行器对 VSI 空间不调（RkgVidSeqLogBefore 只盖 PMU 与 vdec0）
  uint32_t Delay1;                 // 1 µs 延时次数（轮询点之间）
  uint32_t FrLeft;                 // 冻结 0x388 的读数次数：0xFFFFFFFF = 直到用例结束
  uint32_t FrVal;
} VID_VSI_SIM;

static uint32_t
VidVsiSimRd (void *Ctx, uint32_t Space, uint32_t Off)
{
  VID_VSI_SIM *S = (VID_VSI_SIM *)Ctx;

  if (Space != RKG_VID_SP_VSI) {
    Check(0, "vsi sim: read outside the VSI space (space %u off 0x%03x)", Space, Off);
    return 0u;
  }
  if (S->FrLeft != 0u && Off == RKG_VID_VSI_CTRL) {
    S->FrLeft--;                         // 冻结的读数：轮询超时用例，0x388 永远读不到打开位
    return S->FrVal;
  }
  return (Off / 4u < (uint32_t)(sizeof(S->W) / sizeof(S->W[0]))) ? S->W[Off / 4u] : 0u;
}

static void
VidVsiSimWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val)
{
  VID_VSI_SIM *S = (VID_VSI_SIM *)Ctx;

  if (S->NWr < VID_SIM_JOURNAL) {
    S->J[S->NWr].Space = (uint8_t)Space;
    S->J[S->NWr].Off = Off;
    S->J[S->NWr].Val = Val;
  }
  S->NWr++;
  if (Space == RKG_VID_SP_VSI && Off / 4u < (uint32_t)(sizeof(S->W) / sizeof(S->W[0]))) {
    S->W[Off / 4u] = Val;                // 寄存器直存：0x388 写 1 打开分页、写 0 关闭，0x184 写 0 结束清除
  }
}

static void
VidVsiSimDelayUs (void *Ctx, uint32_t Us)
{
  VID_VSI_SIM *S = (VID_VSI_SIM *)Ctx;

  (void)Us;
  S->Delay1++;
}

static void
VidVsiSimNotify (void *Ctx, const RKG_VID_SEQ_STEP *Step)
{
  VID_VSI_SIM *S = (VID_VSI_SIM *)Ctx;

  (void)Step;
  S->Notify++;
}

static const RKG_VID_SEQ_CB VidVsiSimCb = { VidVsiSimRd, VidVsiSimWr, VidVsiSimDelayUs, VidVsiSimNotify, RKG_VID_SEQ_BEFORE_MASK };

// 第 I 笔写（从 0 起）与期望一致（VSI 空间）
static int
VidVsiWrIs (const VID_VSI_SIM *S, uint32_t I, uint32_t Off, uint32_t Val)
{
  if (I >= VID_SIM_JOURNAL || I >= S->NWr) {
    return 0;
  }
  return S->J[I].Space == (uint8_t)RKG_VID_SP_VSI && S->J[I].Off == Off && S->J[I].Val == Val;
}

// 步骤表一行：步号、操作、偏移、写值（或轮询的目标位）、判定掩码、期望值；Space 恒为 VSI、Rec 恒 0、RdOff 恒 0
typedef struct _VID_VSI_EXP {
  uint32_t No;
  uint32_t Op;
  uint32_t Off;
  uint32_t Val;
  uint32_t Mask;
  uint32_t Expect;
} VID_VSI_EXP;

// 逐行核对一张 VSI 步骤表（行数、顺序、每行的六个字段、Space、Rec = 0 与 RdOff = 0）
static void
VidVsiCheckTable (const char *What, const VID_VSI_EXP *Exp, uint32_t Count, const RKG_VID_SEQ_STEP *T)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    Check((uint32_t)T[I].No == Exp[I].No && (uint32_t)T[I].Op == Exp[I].Op &&
          (uint32_t)T[I].Space == RKG_VID_SP_VSI && T[I].IfRec0 == 0u && T[I].Off == Exp[I].Off &&
          T[I].Val == Exp[I].Val && T[I].Mask == Exp[I].Mask && T[I].Expect == Exp[I].Expect &&
          T[I].RdOff == 0u,
          "%s row %u = design step %u: op %u off 0x%03x val 0x%08x mask 0x%08x expect 0x%08x",
          What, I + 1u, Exp[I].No, Exp[I].Op, Exp[I].Off, Exp[I].Val, Exp[I].Mask, Exp[I].Expect);
  }
}

// 用例的两张 PTA 编码值（设想值：AV1 未在板上过电，目录地址还没有实测；4 KiB 对齐的低 10 位为 0，编码等于原值）
#define VID_VSI_PTAVAL   0x00020000u
#define VID_VSI_PTAVAL2  0x00030000u

// 打开分页 7 个子步，按 design.md"打开分页"：PTA、BIT28、AHB 异常、打开分页、刷 TLB 两笔、读回
static const VID_VSI_EXP VidVsiOnExp[RKG_VID_VSI_ON_STEPS] = {
  /* 1 写 PTA 的物理地址 */
  { 1u, RKG_VID_SEQ_WRITE, 0x38Cu, VID_VSI_PTAVAL, 0u, 0u },
  /* 2 写 0x1AC ← BIT28 */
  { 2u, RKG_VID_SEQ_WRITE, 0x1ACu, RKG_VID_VSI_OOB_BIT, 0u, 0u },
  /* 3 写 0x380 ← BIT0（AHB 异常控制） */
  { 3u, RKG_VID_SEQ_WRITE, 0x380u, RKG_VID_VSI_EN_BIT, 0u, 0u },
  /* 4 写 0x388 ← BIT0（打开分页） */
  { 4u, RKG_VID_SEQ_WRITE, 0x388u, RKG_VID_VSI_EN_BIT, 0u, 0u },
  /* 5 刷 TLB：写 BIT4 再写 0 */
  { 5u, RKG_VID_SEQ_WRITE, 0x184u, RKG_VID_VSI_FLUSH_BIT, 0u, 0u },
  { 5u, RKG_VID_SEQ_WRITE, 0x184u, 0u, 0u, 0u },
  /* 6 读回 0x388，bit0 为 1 */
  { 6u, RKG_VID_SEQ_POLL,  0x388u, RKG_VID_VSI_EN_BIT, RKG_VID_VSI_EN_BIT, 0u },
};

// 关闭分页 1 个子步：0x388 ← 0，没有读回
static const VID_VSI_EXP VidVsiOffExp[RKG_VID_VSI_OFF_STEPS] = {
  { 1u, RKG_VID_SEQ_WRITE, 0x388u, 0u, 0u, 0u },
};

// 刷 TLB 2 个子步：写 BIT4 再写 0，不轮询
static const VID_VSI_EXP VidVsiFlushExp[RKG_VID_VSI_FLUSH_STEPS] = {
  { 1u, RKG_VID_SEQ_WRITE, 0x184u, RKG_VID_VSI_FLUSH_BIT, 0u, 0u },
  { 1u, RKG_VID_SEQ_WRITE, 0x184u, 0u, 0u, 0u },
};

// 切换目录 8 个子步：先关闭分页，再按打开分页的整张表写本进程 PTA、BIT28、AHB 异常、打开分页、刷 TLB、读回
//   bit0 为 1。开发板实测：分页打开时只改写 0x38C 再刷 TLB，单元仍按设备级空目录翻译，每帧第一笔访问报
//   swreg1 = 0x00002109（bit13 总线错误）；PTA 只在分页由关到开时生效。起点的表只有后 3 步，本表核对失败
static const VID_VSI_EXP VidVsiSwExp[RKG_VID_VSI_SW_STEPS] = {
  { 1u, RKG_VID_SEQ_WRITE, 0x388u, 0u, 0u, 0u },
  { 2u, RKG_VID_SEQ_WRITE, 0x38Cu, VID_VSI_PTAVAL2, 0u, 0u },
  { 3u, RKG_VID_SEQ_WRITE, 0x1ACu, RKG_VID_VSI_OOB_BIT, 0u, 0u },
  { 4u, RKG_VID_SEQ_WRITE, 0x380u, RKG_VID_VSI_EN_BIT, 0u, 0u },
  { 5u, RKG_VID_SEQ_WRITE, 0x388u, RKG_VID_VSI_EN_BIT, 0u, 0u },
  { 6u, RKG_VID_SEQ_WRITE, 0x184u, RKG_VID_VSI_FLUSH_BIT, 0u, 0u },
  { 6u, RKG_VID_SEQ_WRITE, 0x184u, 0u, 0u, 0u },
  { 7u, RKG_VID_SEQ_POLL,  0x388u, RKG_VID_VSI_EN_BIT, RKG_VID_VSI_EN_BIT, 0u },
};

// =====================================================================================================================
// VID-PLAT-RST venc（编码核 0 的复位入口）：软复位成功、等不到 0x02C 的 bit2 时转 CRU 复位、复位之后两组重新打开
//   分页（不先关闭）、失效状态（本次加载期间不再为编码上电）与编码的复位只写它自己的寄存器。纯逻辑在
//   video_venc_calc.h（RkgVidVencRstRun、RkgVidVencRstWantsCru、RkgVidVencRstMarksBroken、RKG_VID_VENC_RST_*）；硬件侧 video_venc_hw.c 的 RkgVidVencReset 只做判定、日志与状态，调用点是 vdec.c 的引擎 2
//   复位体（单引擎复位、整卡复位与慢复位都经由它）。模拟寄存器
//   复用 VID_SIM（编码窗口、它的 IOMMU 组窗口、CRU 与 PMU），起点是"编码在运行"（上电表、链上游三笔、清中断与清
//   状态两笔、两组打开分页与两组屏蔽，共 23 笔）。
//   真实输入：0x02C 取开发板实测的 0x00000000（编码核第一次上电时软复位的 1000 次轮询读数都是它），另输入 bit2
//   置起的 0x00000004；0x000 的读数按 0、0xFFFFFFFF 与任意非零值三类；空页目录的编码取
//   开发板实测的第 2 版目录地址 0x44BF1D000（编码 0x4BF1D401、读回 0x4BF1D400）；CRU 与 PMU 的初值取 platform.md 的
//   "Windows 运行中"一表（VidVencBoardIn）。
// =====================================================================================================================

// 复位用例的空页目录：与 vdec0 的开发板实测目录同一个（物理地址 0x44BF1D000，编码 0x4BF1D401，读回 0x4BF1D400）
#define VID_VENC_RST_DTE    0x4BF1D401u
#define VID_VENC_RST_DTE_RD 0x4BF1D400u

// 复位用例的起点："编码在运行"。板读数组 → 核 0 上电表 6 笔 → 链上游三笔 → 清中断与清状态 2 笔 → 两组打开分页
//   10 笔 → 两组 INT_MASK ← 3 的 2 笔，共 23 笔；0x000 与两组 STATUS 各填一个可识别的读数（group 0 用 vdec0 的
//   开发板读数 0x00000018 作同一 IP 的参照）。返回 1 = 起点建好
static int
VidVencRstSetupRunning (VID_SIM *S)
{
  RKG_VID_VENC_SNAP In;
  RKG_VID_VENC_RUN  Run;
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_MMU_RUN   Mmu;

  VidVencBoardIn(&In);
  VidVencSimInit(S, &In);
  S->Vec[RKG_VID_VENC_CORE_ID / 4u] = VID_VENC_CHAIN_HWID;
  S->VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_VENC_MMU_STATUS) / 4u] = 0x00000018u;
  S->VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_VENC_MMU_STATUS) / 4u] = 0x00000018u;
  memset(&Run, 0, sizeof(Run));
  memset(&Fail, 0, sizeof(Fail));
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidVencUnitUp(0u, &VidSimCb, S, &Run) == 0u) {
    return 0;
  }
  if (RkgVidVencSeqChainPre(&VidSimCb, S, &Fail) == 0u) {
    return 0;
  }
  if (RkgVidVencSeqChainClr(&VidSimCb, S, &Fail) == 0u) {
    return 0;
  }
  if (RkgVidMmuOnRunBank(&VidSimCb, S, &RkgVidVencMmuBank, VID_VENC_RST_DTE, &Mmu) != RKG_VID_MMU_OK) {
    return 0;
  }
  return (RkgVidVencSeqChainIrqOn(&VidSimCb, S, &Fail) != 0u) ? 1 : 0;
}

void
TestVidVencRst (void)
{
  VID_SIM           Sim;
  RKG_VID_VENC_RST  Rst;
  RKG_VID_SEQ_RST   RstV;
  uint32_t          Base;
  uint32_t          Res;
  uint32_t          I;
  uint32_t          Bad;


  Section("VID-PLAT-RST venc entry");

  // 1. 复位入口的失败阶段与分类：入口的拒绝（窗口、失效、能否访问）由 RkgVidVencReset 直接返回，不进本段；本段的
  //    五个失败阶段都标失效。只有软复位的第 3 步（等 0x02C 的 bit2）等不到时改走 CRU 复位
  Check(RKG_VID_VENC_RST_NONE == 0u && RKG_VID_VENC_RST_SOFT == 4u && RKG_VID_VENC_RST_CRU == 5u &&
        RKG_VID_VENC_RST_READ == 6u && RKG_VID_VENC_RST_MMU == 7u && RKG_VID_VENC_RST_IRQ == 8u,
        "the reset stages are 0 none, 4 soft, 5 cru, 6 read, 7 mmu, 8 irq (the stage numbers in the log lines)");
  Check(RkgVidVencRstWantsCru(3u) == 1u && RkgVidVencRstWantsCru(0u) == 0u && RkgVidVencRstWantsCru(1u) == 0u &&
        RkgVidVencRstWantsCru(2u) == 0u && RkgVidVencRstWantsCru(4u) == 0u && RkgVidVencRstWantsCru(8u) == 0u,
        "only a missing 0x02c bit2 (soft reset step 3) switches to the cru reset; the other steps do not");
  Check(RkgVidVencRstMarksBroken(RKG_VID_VENC_RST_SOFT) == 1u && RkgVidVencRstMarksBroken(RKG_VID_VENC_RST_CRU) == 1u &&
        RkgVidVencRstMarksBroken(RKG_VID_VENC_RST_READ) == 1u &&
        RkgVidVencRstMarksBroken(RKG_VID_VENC_RST_MMU) == 1u &&
        RkgVidVencRstMarksBroken(RKG_VID_VENC_RST_IRQ) == 1u,
        "a soft reset, cru reset, 0x000 check, paging or mask-on failure marks the encoder broken");
  Check(RkgVidVencRstMarksBroken(RKG_VID_VENC_RST_NONE) == 0u,
        "a completed reset does not mark the encoder broken");

  // 2. [board] 软复位成功：起点"编码在运行" → 软复位 6 笔 → 两组重新打开分页（先组 0 后组 1，不先关闭；分页仍开着，
  //    每组进停顿、写目录、清 TLB、屏蔽写 0、置门控位、打开、退出停顿共 7 笔），共 20 笔；全程不写 PMU（不做空闲
  //    请求）、不写 CRU（软复位成功就不拉复位线）、不写 vdec0 与 AV1 的窗口；结束时两组的 DTE_ADDR 是同一张空页
  //    目录、分页位为 1
  Sim.NWr = 0u;
  Check(VidVencRstSetupRunning(&Sim) == 1 && Sim.NWr == 23u,
        "[board] reset setup: the encoder runs (power-on, mask, status clear, paging and both masks), 23 writes");
  Base = Sim.NWr;
  Sim.Delay5 = 0u;
  memset(&Rst, 0, sizeof(Rst));
  Res = RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst);
  Check(Res == 1u && Rst.Stage == RKG_VID_VENC_RST_NONE && Rst.Cru == 0u && Rst.Groups == RKG_VID_MMU_GROUPS &&
        Rst.HwId == VID_VENC_CHAIN_HWID,
        "[board] soft reset succeeds: no cru reset, both groups reopened, hwid 0x%08x (res %u)", Rst.HwId, Res);
  Check(Rst.Status == 0u && (Rst.MmuSt[0] & RKG_VID_MMU_ST_PAGING) != 0u && (Rst.MmuSt[1] & RKG_VID_MMU_ST_PAGING) != 0u,
        "the reset result carries 0x02c (0x%08x) and both group STATUS after the reopen (0x%08x, 0x%08x, paging set)",
        Rst.Status, Rst.MmuSt[0], Rst.MmuSt[1]);
  Check(Sim.NWr - Base == 20u,
        "soft reset path: 6 soft reset writes + 14 reopen (no close first) = 20 writes (%u)", Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 6u, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL),
        "the reopen starts with the stall command of group 0 (paging is still open), not with the close table");
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VENC, RKG_VID_VENC_INTMASK, 0x000003FFu) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VENC, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_SAFE) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_VENC, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_PREP) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_VENC, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_IDLE) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_VENC, RKG_VID_VENC_INTCLR, 0xFFFFFFFFu) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0u),
        "the reset starts with the eight-step soft reset table (six writes, the safe clear completes in the first poll)");
  Check(Sim.Delay5 == 1u, "soft reset path: exactly one 5us delay (the soft reset's own step 5)");
  Bad = 0u;
  for (I = Base; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_PMU || Sim.J[I].Space == RKG_VID_SP_CRU ||
        Sim.J[I].Space == RKG_VID_SP_VDEC0 || Sim.J[I].Space == RKG_VID_SP_AV1DEC || Sim.J[I].Space == RKG_VID_SP_VSI) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u,
        "the soft reset path writes the encoder window and its two iommu groups only: no pmu (no idle request), no "
        "cru, no vdec0 or av1 register");
  Check((Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_VENC_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_VENC_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_VENC_MMU_DTE) / 4u] == VID_VENC_RST_DTE_RD &&
        Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_VENC_MMU_DTE) / 4u] == VID_VENC_RST_DTE_RD,
        "after the reset both groups have paging open on the device level empty directory "
        "(dte_addr reads back 0x4bf1d400, the low 4 bits are not stored)");

  // 3. [board] 等不到 0x02C 的 bit2 → CRU 复位（不写 PMU）：冻结 0x02C 为开发板实测的 0x00000000，软复位第 3 步
  //    轮询 5 次（约 5 µs）超时，不算失败：后五个子步照样写完（6 笔与软复位成功时逐笔相同），随后拉 A、H、CORE 三根
  //    复位线、5 µs、撤销，再读 0x000、0x02C 与重新打开两组分页；整体结果取 CRU 复位之后的判定（成功），Cru 置 1，
  //    Soft 留第 3 步的读数与轮询次数（原因行用）
  Check(VidVencRstSetupRunning(&Sim) == 1, "cru reset setup: the encoder runs again");
  Base = Sim.NWr;
  VidSimFreeze(&Sim, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000000u);
  memset(&Rst, 0, sizeof(Rst));
  Sim.Delay5 = 0u;
  Res = RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst);
  Check(Res == 1u && Rst.Stage == RKG_VID_VENC_RST_NONE && Rst.Cru == 1u &&
        Rst.Groups == RKG_VID_MMU_GROUPS && Rst.HwId == VID_VENC_CHAIN_HWID && Rst.Status == 0u,
        "[board] 0x02c stays 0x00000000: the soft reset times out (not a failure), the cru reset follows and the "
        "reset finishes (res %u, cru %u)", Res, Rst.Cru);
  Check(Rst.Soft.Step == 3u && Rst.Soft.Off == RKG_VID_VENC_CORE_STATUS && Rst.Soft.Last == 0u &&
        Rst.Soft.Polls == RKG_VID_VENC_RST_POLLS,
        "the timeout is kept for the reason line: step 3, 0x02c, last 0x00000000 after %u polls", Rst.Soft.Polls);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VENC, RKG_VID_VENC_INTMASK, 0x000003FFu) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VENC, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_SAFE) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_VENC, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_PREP) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_VENC, RKG_VID_VENC_CLEAR, RKG_VID_VENC_CLR_IDLE) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_VENC, RKG_VID_VENC_INTCLR, 0xFFFFFFFFu) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0u) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_RST47, 0x00700070u) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_RST47, 0x00700000u),
        "the timeout path writes the whole soft reset (vendor order), then holds and releases the A/H/CORE lines of "
        "core 0");
  Check(Sim.Delay5 == 2u && Sim.Cru[RKG_VID_CRU_RST47 / 4u] == 0u && Sim.NWr - Base == 22u,
        "cru reset path: two 5us delays (soft reset step 5, cru hold), rst47 back to 0, 22 writes (6 soft + 2 cru + "
        "14 reopen) (%u)", Sim.NWr - Base);
  Bad = 0u;
  for (I = Base; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_PMU) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "cru reset path: no pmu write (rockchip,skip-pmu-idle-request makes the vendor idle request a "
        "no-op)");
  Check((Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_VENC_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_VENC_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Rst.MmuSt[0] & RKG_VID_MMU_ST_PAGING) != 0u && (Rst.MmuSt[1] & RKG_VID_MMU_ST_PAGING) != 0u,
        "cru reset path: the two paging groups are reopened after the reset lines are released and their STATUS is "
        "in the result");

  // 3a. 软复位第 3 步读到 0x00000004（bit2 置起）：软复位成功，不走 CRU 复位（没有 CRU 写、只有软复位自己的一次
  //     5 µs），20 笔写，结果行的 0x02C 是读到的 0x00000004
  Check(VidVencRstSetupRunning(&Sim) == 1, "safe clear done setup: the encoder runs again");
  Base = Sim.NWr;
  VidSimFreeze(&Sim, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000004u);
  memset(&Rst, 0, sizeof(Rst));
  Sim.Delay5 = 0u;
  Res = RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst);
  Bad = 0u;
  for (I = Base; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_CRU || Sim.J[I].Space == RKG_VID_SP_PMU) {
      Bad = 1u;
    }
  }
  Check(Res == 1u && Rst.Stage == RKG_VID_VENC_RST_NONE && Rst.Cru == 0u && Bad == 0u && Sim.Delay5 == 1u &&
        Sim.NWr - Base == 20u && Rst.Status == 0x00000004u,
        "0x02c reads 0x00000004 at step 3: the soft reset succeeds and no cru reset follows (%u writes)",
        Sim.NWr - Base);

  // 4. CRU 复位的拉住那一笔读回不符：停在 CRU 段（Step 1），补写一次撤销（复位线不留在拉住），两组分页一笔不动。
  //    这一段的失败标失效：本次加载期间的上电链按 RKG_VID_VENC_SKIP_BROKEN 跳过，第二次复位入口在写之上就返回
  Check(VidVencRstSetupRunning(&Sim) == 1, "cru reset failure setup: the encoder runs again");
  Base = Sim.NWr;
  VidSimFreeze(&Sim, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0u);
  Sim.CorruptWr = Base + 7u;                  // 软复位的六笔之后是 CRU 复位表第 1 步的拉住写
  Sim.CorruptXor = 0x00000070u;
  memset(&Rst, 0, sizeof(Rst));
  Res = RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst);
  Check(Res == 0u && Rst.Stage == RKG_VID_VENC_RST_CRU && Rst.Cru == 1u && Rst.Groups == 0u &&
        Rst.Seq.Step == 1u && Rst.Seq.Space == RKG_VID_SP_CRU && Rst.Seq.Off == RKG_VID_CRU_RST47 &&
        Rst.Seq.Expect == 0x00000070u && Rst.Seq.Last == 0u,
        "a failed hold write stops at the cru reset step 1 (cru 0xabc expect 0x70 got 0)");
  Check(Sim.NWr - Base == 8u && Sim.Cru[RKG_VID_CRU_RST47 / 4u] == 0u,
        "the failed cru reset adds the compensation release and leaves rst47 at 0 (8 writes, no paging write)");
  Check(RkgVidVencRstMarksBroken(Rst.Stage) == 1u,
        "a cru reset failure marks the encoder broken");
  Check(RkgVidVencChainSkip(1u, RkgVidVencRstMarksBroken(Rst.Stage), 0u, 0u, 0u) == RKG_VID_VENC_SKIP_BROKEN,
        "after the failure the power-on chain is skipped for the rest of this load (broken state)");

  // 5. 复位之后 0x000 的核对（0 与 0xFFFFFFFF 两类无效读数）：软复位成功（6 笔）之后停在 READ 段，两组分页一笔
  //    不动（关闭尚未开始），读数与偏移进 Chk。标失效
  Check(VidVencRstSetupRunning(&Sim) == 1, "read check setup: the encoder runs again");
  Base = Sim.NWr;
  Sim.Vec[RKG_VID_VENC_CORE_ID / 4u] = 0u;
  memset(&Rst, 0, sizeof(Rst));
  Res = RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst);
  Check(Res == 0u && Rst.Stage == RKG_VID_VENC_RST_READ && Rst.Chk.Item == 1u &&
        Rst.Chk.Space == RKG_VID_SP_VENC && Rst.Chk.Off == RKG_VID_VENC_CORE_ID && Rst.Chk.Val == 0u,
        "a zero 0x000 after the reset stops at the read stage (item 1, encoder window 0x000 = 0)");
  Check(Sim.NWr - Base == 6u && Rst.Groups == 0u,
        "the read check failure comes before the paging close: only the six soft reset writes (%u)", Sim.NWr - Base);
  Check(RkgVidVencRstMarksBroken(Rst.Stage) == 1u,
        "a unit that does not read back after the reset is marked broken");
  Check(VidVencRstSetupRunning(&Sim) == 1, "read check setup (all ones): the encoder runs again");
  Sim.Vec[RKG_VID_VENC_CORE_ID / 4u] = 0xFFFFFFFFu;
  memset(&Rst, 0, sizeof(Rst));
  Res = RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst);
  Check(Res == 0u && Rst.Stage == RKG_VID_VENC_RST_READ && Rst.Chk.Val == 0xFFFFFFFFu,
        "0xffffffff on 0x000 (the bus reads as all ones) fails the same way");

  // 6. 重新打开分页失败：组 0 进停顿（1 笔）之后的 DTE_ADDR 写被翻转（读回核对不过）。停在 MMU 段、组 0、打开
  //    分页表第 4 步，组 1 一笔不动。标失效，之后的上电链同样跳过。翻转"打开分页"那条命令不行：命令等待超时会
  //    重发一次，第二次没有翻转就通过了
  Check(VidVencRstSetupRunning(&Sim) == 1, "reopen failure setup: the encoder runs again");
  Base = Sim.NWr;
  Sim.CorruptWr = Base + 8u;                  // 6 笔软复位、组 0 进停顿 1 笔之后的那一笔（写 DTE_ADDR）
  Sim.CorruptXor = 0x00000010u;
  memset(&Rst, 0, sizeof(Rst));
  Res = RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst);
  Check(Res == 0u && Rst.Stage == RKG_VID_VENC_RST_MMU && Rst.MmuCode == RKG_VID_MMU_FAILED && Rst.Mmu.Group == 0u &&
        Rst.Groups == 0u && Rst.Mmu.Seq.Step == 4u,
        "a page directory write that does not read back stops at the mmu stage, group 0, open table step 4");
  Check(Sim.NWr - Base == 8u &&
        Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_VENC_MMU_DTE) / 4u] == VID_VENC_RST_DTE_RD,
        "after the failed reopen group 1 is not touched (8 writes; its directory is still the one of the setup)");
  Check(RkgVidVencRstMarksBroken(Rst.Stage) == 1u &&
        RkgVidVencChainSkip(1u, RkgVidVencRstMarksBroken(Rst.Stage), 0u, 0u, 0u) == RKG_VID_VENC_SKIP_BROKEN,
        "the failed reopen marks the encoder broken and the power-on chain refuses it for the rest of this load");

  // 6a. 复位入口先跑屏蔽头四笔（RkgVidVencSeqChainDown）再复位：CRU 复位、0x000 核对与重新打开分页三种失败出口，
  //     两组 INT_MASK 都保持为 0（标志此时已清，屏蔽为 0 保证电平中断不会到来）
  {
    uint32_t Case;
    static const char *const CaseName[3] = { "cru reset", "0x000 check", "paging reopen" };

    for (Case = 0u; Case < 3u; Case++) {
      RKG_VID_SEQ_FAIL HeadFail;

      Check(VidVencRstSetupRunning(&Sim) == 1, "masked failure setup (%s): the encoder runs", CaseName[Case]);
      memset(&HeadFail, 0, sizeof(HeadFail));
      (void)RkgVidVencSeqChainDown(&VidSimCb, &Sim, &HeadFail);
      Base = Sim.NWr;
      if (Case == 0u) {
        VidSimFreeze(&Sim, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0u);
        Sim.CorruptWr = Base + 7u;            // 软复位的六笔之后是 CRU 复位表第 1 步的拉住写
        Sim.CorruptXor = 0x00000070u;
      } else if (Case == 1u) {
        Sim.Vec[RKG_VID_VENC_CORE_ID / 4u] = 0u;
      } else {
        Sim.CorruptWr = Base + 8u;            // 6 笔软复位、组 0 进停顿之后写 DTE_ADDR 的那一笔
        Sim.CorruptXor = 0x00000010u;
      }
      memset(&Rst, 0, sizeof(Rst));
      Check(RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst) == 0u && RkgVidVencRstMarksBroken(Rst.Stage) == 1u &&
            Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_OFF &&
            Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_OFF &&
            Sim.Vec[RKG_VID_VENC_INTEN / 4u] == 0u,
            "a %s failure after the mask head leaves both iommu masks and 0x020 at 0 (stage %u)", CaseName[Case],
            Rst.Stage);
      Sim.CorruptWr = 0u;
    }
  }

  // 7. 编码的复位只写它自己的窗口与两组 IOMMU：整卡复位按引擎循环，编码由引擎 2 的复位体单独复位，与 vdec0 的
  //    复位互不依赖（软复位 6 笔 + 重新打开 14 笔）。vdec0 的硬复位失败（复位线的读回不符）不影响随后编码的复位
  Check(VidVencRstSetupRunning(&Sim) == 1, "own reset setup: the encoder runs");
  Base = Sim.NWr;
  memset(&Rst, 0, sizeof(Rst));
  Check(RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst) == 1u && Rst.Stage == RKG_VID_VENC_RST_NONE &&
        Sim.NWr - Base == 20u,
        "the encoder reset: soft reset, read check and both groups reopened (%u writes)", Sim.NWr - Base);
  Bad = 0u;
  for (I = Base; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_VDEC0 || Sim.J[I].Space == RKG_VID_SP_AV1DEC ||
        Sim.J[I].Space == RKG_VID_SP_VSI || Sim.J[I].Space == RKG_VID_SP_PMU) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "the encoder reset writes the encoder window and its two iommu groups only");
  Check(VidVencRstSetupRunning(&Sim) == 1, "failed vdec0 reset setup: the encoder runs");
  Base = Sim.NWr;
  Sim.CorruptWr = Base + 2u;                  // vdec0 硬复位的第 2 步：拉住五根复位线之后的读回不符
  Sim.CorruptXor = RKG_VID_CRU_RST40_LINES;
  memset(&RstV, 0, sizeof(RstV));
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_VENC_RST_DTE, &RstV) != RKG_VID_MMU_OK,
        "the vdec0 hard reset reports a failure when its reset lines do not read back");
  Sim.CorruptWr = 0u;
  Base = Sim.NWr;
  memset(&Rst, 0, sizeof(Rst));
  Check(RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst) == 1u && Rst.Stage == RKG_VID_VENC_RST_NONE &&
        Sim.NWr - Base == 20u,
        "a failed vdec0 reset cannot stop the encoder reset: it still writes 20");
}

void
TestVidVsi (void)
{
  VID_VSI_SIM Sim;
  RKG_VID_SEQ_STEP T[RKG_VID_VSI_SW_STEPS];
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_VSI_FAULT F;
  RKG_VID_VSI_SLOT Slot;
  uint32_t Ent;
  uint32_t V2F;
  uint32_t V2;
  uint32_t Bad;
  uint32_t Res;
  uint32_t I;
  /* 三个物理地址：0xFFFFF000（4 GiB 以下最后一页）、0x100000000（4 GiB 整）、0xFFFFFFF000（40 位顶页） */
  static const uint64_t PaTab[3] = { 0xFFFFF000ull, 0x100000000ull, 0xFFFFFFF000ull };
  /* 开发板实测的第 2 版目录地址（VID-MMU-RKMMU 一节）：都在 4 GiB 以上，VSI 的目录项与 PTA 项编不出 */
  static const uint64_t DirTab[3] = { 0x44BF1D000ull, 0x108E67000ull, 0x14E8CC000ull };
  /* 4 GiB 以下的三个地址：bit1 差与互逆的对照用（0x10200000 是 vdec0 第一个解码分配的映射，开发板实测） */
  static const uint64_t LoTab[3] = { 0x10200000ull, 0xFFFFF000ull, 0x1000ull };

  Section("VID-MMU-VSI");

  // 1. 页表项：三个物理地址的编码取值（PA[39:32] 在 [11:4]，属性 bit0 有效、bit2 可写）
  Check(RkgVidVsiPte(0xFFFFF000ull, RKG_VID_VSI_PTE_FLAGS) == 0xFFFFF005u &&
        RkgVidVsiPte(0x100000000ull, RKG_VID_VSI_PTE_FLAGS) == 0x00000015u &&
        RkgVidVsiPte(0xFFFFFFF000ull, RKG_VID_VSI_PTE_FLAGS) == 0xFFFFFFF5u,
        "pte: 0xFFFFF000 -> 0xfffff005, 0x1_0000_0000 -> 0x00000015, 0xF_FFFF_F000 -> 0xfffffff5");

  // 2. 页表项的编码→解码互逆：三个单测地址加三个 4 GiB 以下的地址回到原值
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    if (RkgVidVsiPtePa(RkgVidVsiPte(PaTab[I], RKG_VID_VSI_PTE_FLAGS)) != PaTab[I] ||
        RkgVidVsiPtePa(RkgVidVsiPte(LoTab[I], RKG_VID_VSI_PTE_FLAGS)) != LoTab[I]) {
      Bad++;
    }
  }
  Check(Bad == 0u, "pte roundtrip: encode then decode returns the original PA (6 addresses)");

  // 3. 页表项的属性位：只置有效（没有第 2 版的 bit1 可读）、Flags 的多余位被掩掉
  Check(RkgVidVsiPte(0x10200000ull, RKG_VID_VSI_PTE_VALID) == 0x10200001u,
        "pte flags: valid only -> 0x10200001 (VSI has no read bit)");
  Check(RkgVidVsiPte(0x10200000ull, 0xFFFFFFFFu) == 0x10200005u,
        "pte flags: stray bits in Flags are masked off (all-ones flags -> valid+write)");

  // 4. 与第 2 版的差异（PA < 4 GiB 时逐位只差 bit1：第 2 版的可读位，VSI 没有）
  V2F = RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE;
  Bad = 0u;
  for (I = 0u; I < 3u; I++) {
    if ((RkgVidMmuEnt(LoTab[I], V2F) ^ RkgVidVsiPte(LoTab[I], RKG_VID_VSI_PTE_FLAGS)) != 0x2u) {
      Bad++;
    }
  }
  Check(Bad == 0u, "below 4 GiB the VSI entry differs from the v2 entry by bit1 only (3 addresses)");

  // 5. 与第 2 版的差异（PA ≥ 4 GiB 时高 8 位的两个半字节次序相反）：VSI 的 [11:4] = PA[39:32]，第 2 版拆在
  //    [11:8]（PA[35:32]）与 [7:4]（PA[39:36]）；低半 [31:12] 两种格式相同
  V2 = RkgVidMmuEnt(0x100000000ull, V2F);
  Check((RkgVidVsiPte(0x100000000ull, RKG_VID_VSI_PTE_FLAGS) & 0xFF0u) ==
          (((V2 & 0x00000F00u) >> 4) | ((V2 & 0x000000F0u) << 4)) &&
        (RkgVidVsiPte(0x100000000ull, RKG_VID_VSI_PTE_FLAGS) & 0xFFFFF000u) == (V2 & 0xFFFFF000u),
        "0x1_0000_0000: v2 0x%08x -> vsi 0x%08x (high nibbles swapped, low half the same)",
        V2, RkgVidVsiPte(0x100000000ull, RKG_VID_VSI_PTE_FLAGS));
  V2 = RkgVidMmuEnt(0xFFFFFFF000ull, V2F);
  Check((RkgVidVsiPte(0xFFFFFFF000ull, RKG_VID_VSI_PTE_FLAGS) & 0xFF0u) ==
          (((V2 & 0x00000F00u) >> 4) | ((V2 & 0x000000F0u) << 4)) &&
        (RkgVidVsiPte(0xFFFFFFF000ull, RKG_VID_VSI_PTE_FLAGS) & 0xFFFFF000u) == (V2 & 0xFFFFF000u),
        "0xF_FFFF_F000: v2 0x%08x -> vsi 0x%08x (both nibbles 0xf, low half the same)",
        V2, RkgVidVsiPte(0xFFFFFFF000ull, RKG_VID_VSI_PTE_FLAGS));

  // 6. 目录项：编码与反解；页表页 ≥ 4 GiB 拒绝且不写 *Ent；开发板实测的三个第 2 版目录地址（都在 4 GiB 以上）
  //    编不出——VSI 的表页必须走 4 GiB 以下的取页回调（上电链与影子的小单）
  Check(RkgVidVsiDte(0xFFFFF000ull, &Ent) == 1u && Ent == 0xFFFFF001u &&
        RkgVidVsiDtePa(Ent) == 0xFFFFF000ull,
        "dte: 0xFFFFF000 -> 0xfffff001 (valid bit0, only [31:6] kept), decode back 0xFFFFF000");
  Check(RkgVidVsiDte(0x1000ull, &Ent) == 1u && Ent == 0x1001u,
        "dte: page-table pages keep [31:6] plus the valid bit");
  Ent = 0xDEADBEEFu;
  Bad = 0u;
  if (RkgVidVsiDte(0x100000000ull, &Ent) != 0u || RkgVidVsiDte(0xFFFFFFF000ull, &Ent) != 0u) {
    Bad++;
  }
  for (I = 0u; I < 3u; I++) {
    if (RkgVidVsiDte(DirTab[I], &Ent) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u && Ent == 0xDEADBEEFu,
        "dte: PA >= 4 GiB refused without writing the entry (2 unit-test addresses + 3 board directories)");

  // 7. PTA 的第 0 项：编码与反解（低位 0 = 4 KiB 页模式）；目录 ≥ 4 GiB 拒绝且不写 *Ent
  Check(RkgVidVsiPta(0xFFFFF000ull, &Ent) == 1u && Ent == 0xFFFFF000u &&
        RkgVidVsiPtaPa(Ent) == 0xFFFFF000ull,
        "pta[0]: 0xFFFFF000 -> 0xfffff000 (mode 0 = 4 KiB page in the low bits), decode back");
  Ent = 0xDEADBEEFu;
  Bad = 0u;
  if (RkgVidVsiPta(0x100000000ull, &Ent) != 0u || RkgVidVsiPta(0xFFFFFFF000ull, &Ent) != 0u) {
    Bad++;
  }
  for (I = 0u; I < 3u; I++) {
    if (RkgVidVsiPta(DirTab[I], &Ent) != 0u) {
      Bad++;
    }
  }
  Check(Bad == 0u && Ent == 0xDEADBEEFu,
        "pta[0]: directory >= 4 GiB refused without writing the entry");

  // 8. 目录项：地址 0、低 12 位不为 0 与 ≥ 4 GiB 都编不出（返回 0、*Ent 保持哨兵）。地址 0 让单元按物理地址 0
  //    走表；硬件只保存 [31:6]，非 4 KiB 对齐的地址会被截成另一页
  {
    static const struct { uint64_t Pa; uint32_t Ok; uint32_t Ent; } Case[] = {
      { 0x0000000000ull, 0u, 0xDEADBEEFu },   // 0 地址
      { 0x0000001000ull, 1u, 0x00001001u  },  // 4 KiB 对齐的一页
      { 0x0000001040ull, 0u, 0xDEADBEEFu },   // 64 字节对齐、非 4 KiB
      { 0x0000001001ull, 0u, 0xDEADBEEFu },   // 低 12 位不为 0
      { 0x00FFFFF000ull, 1u, 0xFFFFF001u  },  // 4 GiB 以下最高的 4 KiB 页
      { 0x0100000000ull, 0u, 0xDEADBEEFu },   // 4 GiB 整：编不进 32 位
    };

    Bad = 0u;
    for (I = 0u; I < (uint32_t)(sizeof(Case) / sizeof(Case[0])); I++) {
      Ent = 0xDEADBEEFu;
      if (RkgVidVsiDte(Case[I].Pa, &Ent) != Case[I].Ok || Ent != Case[I].Ent) {
        Bad++;
      }
    }
    Check(Bad == 0u, "dte: 0, 0x1040 (64-byte aligned, not 4 KiB) and 0x1001 are refused without writing the "
          "entry; 0x1000 -> 0x1001 and 0xFFFFF000 -> 0xfffff001 still encode (%u differ)", Bad);
  }

  // 9. PTA 的第 0 项：同一判定次序、同一组输入；编得出时低位 0（4 KiB 页模式），4 GiB 以下最高的两页仍在范围里
  {
    static const struct { uint64_t Pa; uint32_t Ok; uint32_t Ent; } Case[] = {
      { 0x0000000000ull, 0u, 0xDEADBEEFu },
      { 0x0000001000ull, 1u, 0x00001000u  },
      { 0x0000001040ull, 0u, 0xDEADBEEFu },
      { 0x0000001001ull, 0u, 0xDEADBEEFu },
      { 0x00FFFFF000ull, 1u, 0xFFFFF000u  },
      { 0x0100000000ull, 0u, 0xDEADBEEFu },
    };

    Bad = 0u;
    for (I = 0u; I < (uint32_t)(sizeof(Case) / sizeof(Case[0])); I++) {
      Ent = 0xDEADBEEFu;
      if (RkgVidVsiPta(Case[I].Pa, &Ent) != Case[I].Ok || Ent != Case[I].Ent) {
        Bad++;
      }
    }
    Check(Bad == 0u, "pta[0]: the same six addresses are refused and encoded like the directory entry, with 0 in "
          "the low bits for a 4 KiB page mode (%u differ)", Bad);
  }

  // 10. 真实输入：页错误读回诊断那一例的页表页地址 0x0E8CD000（VID-MMU-PF 一节，见页错误的测试文档）
  //     两项都编得出，PTA 项的低位是页模式 0
  Ent = 0xDEADBEEFu;
  Check(RkgVidVsiDte(0x0E8CD000ull, &Ent) == 1u && Ent == 0x0E8CD001u &&
        RkgVidVsiPta(0x0E8CD000ull, &Ent) == 1u && Ent == 0x0E8CD000u,
        "the page table page 0x0_E8CD_000 of the fault walk: dte 0x0E8CD001, pta 0x0E8CD000");

  // 11. IOVA 的两级下标：[31:22] 选目录项、[21:12] 选页表项；两个下标重建 IOVA 回到原值
  Slot = RkgVidVsiSlot(0x10200000u);
  Check(Slot.Dir == 64u && Slot.Pte == 512u && ((Slot.Dir << 22) | (Slot.Pte << 12)) == 0x10200000u,
        "slot: IOVA 0x10200000 -> dir 64, pte 512, rebuild matches");
  Slot = RkgVidVsiSlot(0xFFFFFFFFu);
  Check(Slot.Dir == 0x3FFu && Slot.Pte == 0x3FFu,
        "slot: the top IOVA 0xFFFFFFFF -> dir 1023, pte 1023 (the whole 4 GiB is reachable)");
  Slot = RkgVidVsiSlot(0u);
  Check(Slot.Dir == 0u && Slot.Pte == 0u, "slot: IOVA 0 -> dir 0, pte 0");

  // 12. 故障的解码（真实输入：AV1 没有在板上过电，0x384 的读数按 0、0xFFFFFFFF 与任意非零三类）：Kind = 原值
  //    & 0x7，0x380 的读数原样带出，清源值恒 0（ISR 写 0x384 ← 0），三个状态位原样记录
  RkgVidVsiFault(0u, 0x10200000u, &F);
  Check(F.Status == 0u && F.Kind == 0u && F.Iova == 0x10200000u && F.Clear == 0u,
        "fault: status 0 (never powered, board class 0) -> kind 0, the ISR skips 0x380 and the clear");
  RkgVidVsiFault(0xFFFFFFFFu, 0x10200000u, &F);
  Check(F.Status == 0xFFFFFFFFu && F.Kind == 7u && F.Iova == 0x10200000u && F.Clear == 0u,
        "fault: status 0xffffffff (board class all-ones) -> kind 7, status kept as-is, clear 0");
  RkgVidVsiFault(0x3u, 0u, &F);
  Check(F.Status == 0x3u && F.Kind == 3u && F.Iova == 0u && F.Clear == 0u,
        "fault: status 3 (arbitrary non-zero, board class) -> kind 3, clear 0");
  RkgVidVsiFault(0x5u, 0xFFFFF000u, &F);
  Check(F.Kind == 5u && F.Iova == 0xFFFFF000u, "fault: status 5 -> kind 5, IOVA passed through");

  // 10. 四张表逐行与 design.md 的四张表相同：打开分页 7 个子步、关闭分页 1 个、刷 TLB 2 个、切换目录
  //     4 个；全部无条件（没有停顿与命令寄存器），读回只在打开与切换的末步
  RkgVidVsiOnTable(VID_VSI_PTAVAL, T);
  VidVsiCheckTable("vsi on table", VidVsiOnExp, RKG_VID_VSI_ON_STEPS, T);
  RkgVidVsiOffTable(T);
  VidVsiCheckTable("vsi off table", VidVsiOffExp, RKG_VID_VSI_OFF_STEPS, T);
  RkgVidVsiFlushTable(1u, T);
  VidVsiCheckTable("vsi flush table", VidVsiFlushExp, RKG_VID_VSI_FLUSH_STEPS, T);
  RkgVidVsiSwitchTable(VID_VSI_PTAVAL2, T);
  VidVsiCheckTable("vsi switch table", VidVsiSwExp, RKG_VID_VSI_SW_STEPS, T);

  // 11. 打开分页（模拟寄存器，0x388 起点 0 = 分页关闭，板上还没有读过 VSI 的任何寄存器）：6 笔写按 design.md"打开分页"的
  //     次序，读回通过；写前通知次数为 0（执行器只对 PMU 与 vdec0 空间通知，VSI 的落盘在驱动的写回调里做）
  memset(&Sim, 0, sizeof(Sim));
  Res = RkgVidVsiOn(&VidVsiSimCb, &Sim, VID_VSI_PTAVAL, &Fail);
  Check(Res == 1u && Sim.NWr == 6u && Sim.Notify == 0u &&
        VidVsiWrIs(&Sim, 0u, 0x38Cu, VID_VSI_PTAVAL) && VidVsiWrIs(&Sim, 1u, 0x1ACu, RKG_VID_VSI_OOB_BIT) &&
        VidVsiWrIs(&Sim, 2u, 0x380u, RKG_VID_VSI_EN_BIT) && VidVsiWrIs(&Sim, 3u, 0x388u, RKG_VID_VSI_EN_BIT) &&
        VidVsiWrIs(&Sim, 4u, 0x184u, RKG_VID_VSI_FLUSH_BIT) && VidVsiWrIs(&Sim, 5u, 0x184u, 0u),
        "vsi on: 6 writes in row-12 order (pta, bit28, ahb-exception, enable, flush bit4, flush 0)");
  Check(Sim.W[0x38Cu / 4u] == VID_VSI_PTAVAL && Sim.W[0x388u / 4u] == RKG_VID_VSI_EN_BIT &&
        Sim.W[0x1ACu / 4u] == RKG_VID_VSI_OOB_BIT && Sim.W[0x380u / 4u] == RKG_VID_VSI_EN_BIT &&
        Sim.W[0x184u / 4u] == 0u,
        "vsi on: the registers hold the written values after the read-back poll passes");

  // 12. 打开分页（0x388 起点 0xFFFFFFFF，任意非零一类）：表无条件重写（主线挂接时正是分页可能已打开的状态）
  memset(&Sim, 0, sizeof(Sim));
  Sim.W[0x388u / 4u] = 0xFFFFFFFFu;
  Res = RkgVidVsiOn(&VidVsiSimCb, &Sim, VID_VSI_PTAVAL, &Fail);
  Check(Res == 1u && Sim.NWr == 6u && Sim.W[0x388u / 4u] == RKG_VID_VSI_EN_BIT,
        "vsi on with paging already on (0xffffffff): the table rewrites all six registers unconditionally");

  // 13. 打开分页的读回超时（0x388 的读数冻结在 0，设想硬件不接受打开写）：停在第 6 步，Fail 带步号、偏移、期望
  //     值与最后读数；6 笔写都已写出
  memset(&Sim, 0, sizeof(Sim));
  Sim.FrLeft = 0xFFFFFFFFu;
  Sim.FrVal = 0u;
  Res = RkgVidVsiOn(&VidVsiSimCb, &Sim, VID_VSI_PTAVAL, &Fail);
  Check(Res == 0u && Fail.Step == 6u && Fail.Space == RKG_VID_SP_VSI && Fail.Off == 0x388u &&
        Fail.Expect == RKG_VID_VSI_EN_BIT && Fail.Last == 0u && Fail.Polls == RKG_VID_SEQ_POLLS &&
        Sim.NWr == 6u,
        "vsi on timeout: stops at step 6 (read-back poll), fail names offset 0x388 expect 1 last 0");

  // 14. 关闭分页：一笔 0x388 ← 0，没有读回（调用点随后断开电源域）
  memset(&Sim, 0, sizeof(Sim));
  Sim.W[0x388u / 4u] = RKG_VID_VSI_EN_BIT;
  Res = RkgVidVsiOff(&VidVsiSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr == 1u && VidVsiWrIs(&Sim, 0u, 0x388u, 0u) && Sim.W[0x388u / 4u] == 0u,
        "vsi off: one write 0x388 <- 0, no read-back");

  // 15. 刷 TLB：写 BIT4 再写 0，不轮询（主线与厂商刷完都不等待）
  memset(&Sim, 0, sizeof(Sim));
  Res = RkgVidVsiFlush(&VidVsiSimCb, &Sim, &Fail);
  Check(Res == 1u && Sim.NWr == 2u && VidVsiWrIs(&Sim, 0u, 0x184u, RKG_VID_VSI_FLUSH_BIT) &&
        VidVsiWrIs(&Sim, 1u, 0x184u, 0u),
        "vsi flush: write 0x184 <- bit4 then 0, no polling");

  // 16. 切换目录（0x388 起点 1 = 分页打开，即上电链或复位重开之后的状态；0x38C 起点是开发板实测的设备级空目录
  //     PTA 0xEF29A000）：第一笔关闭分页，0x38C 在分页关闭之后才写，随后重新打开、刷 TLB，读回 bit0 为 1
  memset(&Sim, 0, sizeof(Sim));
  Sim.W[0x388u / 4u] = RKG_VID_VSI_EN_BIT;
  Sim.W[0x38Cu / 4u] = 0xEF29A000u;
  Res = RkgVidVsiSwitch(&VidVsiSimCb, &Sim, VID_VSI_PTAVAL2, &Fail);
  Check(Res == 1u && Sim.NWr == 7u && VidVsiWrIs(&Sim, 0u, 0x388u, 0u) &&
        VidVsiWrIs(&Sim, 1u, 0x38Cu, VID_VSI_PTAVAL2) && VidVsiWrIs(&Sim, 2u, 0x1ACu, RKG_VID_VSI_OOB_BIT) &&
        VidVsiWrIs(&Sim, 3u, 0x380u, RKG_VID_VSI_EN_BIT) && VidVsiWrIs(&Sim, 4u, 0x388u, RKG_VID_VSI_EN_BIT) &&
        VidVsiWrIs(&Sim, 5u, 0x184u, RKG_VID_VSI_FLUSH_BIT) && VidVsiWrIs(&Sim, 6u, 0x184u, 0u) &&
        Sim.W[0x38Cu / 4u] == VID_VSI_PTAVAL2 && Sim.W[0x388u / 4u] == RKG_VID_VSI_EN_BIT,
        "vsi switch: 7 writes (disable, pta, bit28, ahb-exception, enable, flush bit4, flush 0); the pta is written "
        "while paging is off");

  // 17. 切换目录的读回超时（设想重新打开之后 0x388 的读数是 0）：停在第 7 步，调用者不写启动位
  memset(&Sim, 0, sizeof(Sim));
  Sim.FrLeft = 0xFFFFFFFFu;
  Sim.FrVal = 0u;
  Res = RkgVidVsiSwitch(&VidVsiSimCb, &Sim, VID_VSI_PTAVAL2, &Fail);
  Check(Res == 0u && Fail.Step == 7u && Fail.Space == RKG_VID_SP_VSI && Fail.Off == 0x388u &&
        Fail.Expect == RKG_VID_VSI_EN_BIT && Fail.Last == 0u && Sim.NWr == 7u,
        "vsi switch timeout: stops at step 7, fail names offset 0x388 expect 1 last 0");

  // 18. 地址的来源与剪裁（开发板实测，第一帧 66x66 的写表与影子同步日志）：写表里带地址标志的 17 个地址都是进程
  //     的 GPU VA，在预留区 [0x200000, 0x10200000) 之后、0xFFE00000 之下，全部进影子；日志里被剪掉的两段
  //     （va 0x800000001000 +511、va 0x800000000000 +1）是 4 GiB 以上的其他分配，整段不进影子，与写表无关
  {
    static const uint32_t BoardIova[17] = {
      0x10219000u, 0x1020A000u, 0x10204000u, 0x10205000u, 0x10208000u, 0x1021A104u, 0x1021A9C0u, 0x1020B000u,
      0x10200000u, 0x10215000u, 0x10212000u, 0x10210000u, 0x10210000u, 0x10202000u, 0x10203000u, 0x1021E000u,
      0x1021F680u,
    };
    RKG_VID_SHAD_PLAN Plan;
    uint32_t          AllIn = 1u;

    for (I = 0u; I < 17u; I++) {
      if (RkgVidShadAllow(BoardIova[I], 0x200000ull, 0x10000000ull) == 0u) {
        AllIn = 0u;
      }
    }
    Check(AllIn == 1u, "board write table: the 17 address entries (0x10200000..0x1021F680) are all inside the shadow "
                       "range (after the reservation, below 0xFFE00000)");
    Check(RkgVidShadPlan(0x800000001000ull, 511u, 0x200000ull, 0x10000000ull, &Plan) == 0u && Plan.Clipped == 1u &&
          RkgVidShadPlan(0x800000000000ull, 1u, 0x200000ull, 0x10000000ull, &Plan) == 0u && Plan.Clipped == 1u,
          "board clipped ranges va 0x800000001000 +511 and va 0x800000000000 +1: nothing goes into the shadow");
    // 开发板实测的页框 0x55B2E0000（5 号 GiB 之上）：VSI 页表项把 [39:32] = 0x5 放进 [11:4]，解码回原地址
    Check(RkgVidVsiPte(0x55B2E0000ull, RKG_VID_VSI_PTE_FLAGS) == 0x5B2E0055u &&
          RkgVidVsiPtePa(0x5B2E0055u) == 0x55B2E0000ull,
          "board page frame 0x55b2e0000 -> vsi pte 0x5b2e0055 and back (40-bit frames are reachable through the pte)");
  }
}

// =====================================================================================================================
// VID-MMU-RKMMU（瑞芯微 IOMMU 第 2 版）：表项编码与解码、打开与关闭分页的步骤表、清除 TLB、故障解码
//   （header-only rk_iommu_v2.h；硬件入口用同一份表与执行器）。模拟寄存器的 vdec0 窗口按组内偏移存放，
//   写 COMMAND 按命令码改同一组 STATUS 的位，写 DTE_ADDR 仅保存写入值的 [31:4]（开发板实测）。真实输入取包
//   开发板读数（docs\video\platform\power-clock\testing.md 的验证记录）：两组 STATUS 0x00000018
//   （idle、replay-empty、分页未打开、没有未处理的页错误）、AUTO_GATING 0x80000003、DTE_ADDR 与 INT_STATUS 为 0。
//   编码的三个物理地址：0x2_8000_0000 与 0x3_FFFF_F000 在 4 GiB 以上，0x80000000 在 4 GiB 以下（主机页表模拟发放
//   页框的基址，同 gPtNextPa）。打开分页的用例另按开发板实测的两张空页目录地址 0x4_4BF1_D000 与 0x1_08E6_7000 输入。
// =====================================================================================================================

// 空页目录：物理地址 0x80000000，DTE_ADDR 的写值是它的编码（与目录项同一编码，bit0 为有效位）。读回值取编码去掉
//   低 4 位（RKG_VID_MMU_DTE_RD_MASK），硬件不保存低 4 位
#define VID_MMU_DTE_PA   0x80000000ull
#define VID_MMU_DTE      0x80000001u

// 开发板实测的两张空页目录：物理地址、写进 DTE_ADDR 的编码与开发板读回的值。读回值等于编码去掉低 4 位
#define VID_MMU_DTE_PA_PB1   0x44BF1D000ull      // 开发板实测：写 0x4BF1D401，读回 0x4BF1D400
#define VID_MMU_DTE_PB1      0x4BF1D401u
#define VID_MMU_DTE_RD_PB1   0x4BF1D400u
#define VID_MMU_DTE_PA_PB2   0x108E67000ull      // 开发板实测：写 0x08E67101，读回 0x08E67100
#define VID_MMU_DTE_PB2      0x08E67101u
#define VID_MMU_DTE_RD_PB2   0x08E67100u

// 一组步骤表的期望行：步号、操作、条件记录、写或轮询的偏移（组 0）、写值或目标位、判定掩码、期望值、轮询偏移
typedef struct _VID_MMU_EXP {
  uint32_t No;
  uint32_t Op;
  uint32_t Rec;
  uint32_t Off;
  uint32_t Val;
  uint32_t Mask;
  uint32_t Expect;
  uint32_t RdOff;
} VID_MMU_EXP;

// 打开分页一组 11 个子步，按 design.md"打开分页"表
static const VID_MMU_EXP VidMmuOnExp[RKG_VID_MMU_ON_STEPS] = {
  /* 1 读 STATUS：记下分页是否已打开 */
  { 1u, RKG_VID_SEQ_RECZ,   RKG_VID_MMU_REC_NOPAGING, 0x704u, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u },
  /* 2 读页错误位；为 1 时写命令 5 再等它清 0 */
  { 2u, RKG_VID_SEQ_RECZ,   RKG_VID_MMU_REC_NOFAULT,  0x704u, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u },
  { 2u, RKG_VID_SEQ_WRITE,  RKG_VID_MMU_REC_NOFAULT,  0x708u, RKG_VID_MMU_CMD_FLT_DONE, 0u, 0u, 0u },
  { 2u, RKG_VID_SEQ_POLL,   RKG_VID_MMU_REC_NOFAULT,  0x704u, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u },
  /* 3 进入停顿（分页已打开时）：等停顿位，超时重发命令 2 */
  { 3u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING, 0x708u, RKG_VID_MMU_CMD_STALL,
    RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_STALL, 0x704u },
  /* 4 写页目录地址，读回仅核对硬件保存的 [31:4] */
  { 4u, RKG_VID_SEQ_WRITE,  0u, 0x700u, VID_MMU_DTE, RKG_VID_MMU_DTE_RD_MASK,
    (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK), 0u },
  /* 5 清除整个 TLB，不轮询 */
  { 5u, RKG_VID_SEQ_WRITE,  0u, 0x708u, RKG_VID_MMU_CMD_ZAP, 0u, 0u, 0u },
  /* 6 中断屏蔽写 0，读回为 0 */
  { 6u, RKG_VID_SEQ_WRITE,  0u, 0x71Cu, 0u, 0xFFFFFFFFu, 0u, 0u },
  /* 7 读 AUTO_GATING，置 bit31 后写回，读回该位为 1 */
  { 7u, RKG_VID_SEQ_WROR,   0u, 0x724u, RKG_VID_MMU_GATE_B31, RKG_VID_MMU_GATE_B31, RKG_VID_MMU_GATE_B31, 0u },
  /* 8 打开分页：等分页位，超时重发命令 0 */
  { 8u, RKG_VID_SEQ_CMDWAIT, 0u, 0x708u, RKG_VID_MMU_CMD_ON,
    RKG_VID_MMU_ST_PAGING, RKG_VID_MMU_ST_PAGING, 0x704u },
  /* 9 退出停顿（第 3 步进过停顿才做）：等停顿位清 0，超时重发命令 3 */
  { 9u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING, 0x708u, RKG_VID_MMU_CMD_UNSTALL,
    RKG_VID_MMU_ST_STALL, 0u, 0x704u },
};

// 关闭分页一组 11 个子步，按 design.md"关闭分页"表：照主线 rk_iommu_disable，每一步之前重读 STATUS 决定发不发命令
static const VID_MMU_EXP VidMmuOffExp[RKG_VID_MMU_OFF_STEPS] = {
  /* 1 读 STATUS：分页没开时写一行说明；分页已开、没有停顿时才进停顿，此时有残留页错误先写命令 5 */
  { 1u, RKG_VID_SEQ_NOTE,    0u, 0x704u, RKG_VID_SEQ_NOTE_MMU_CLOSED, RKG_VID_MMU_ST_PAGING, 0u, 0u },
  { 1u, RKG_VID_SEQ_RECNE,   RKG_VID_MMU_OFF_REC_NOSTALLCMD, 0x704u, 0u,
    RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_PAGING, 0u },
  { 1u, RKG_VID_SEQ_RECNE,   RKG_VID_MMU_OFF_REC_NOACK, 0x704u, 0u,
    RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL | RKG_VID_MMU_ST_FAULT, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT,
    0u },
  { 1u, RKG_VID_SEQ_WRITE,   RKG_VID_MMU_OFF_REC_NOACK, 0x708u, RKG_VID_MMU_CMD_FLT_DONE, 0u, 0u, 0u },
  { 1u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_OFF_REC_NOSTALLCMD, 0x708u, RKG_VID_MMU_CMD_STALL,
    RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_STALL, 0x704u },
  /* 2 关闭分页（分页已开时）：等分页位清 0，超时重发命令 1 */
  { 2u, RKG_VID_SEQ_RECZ,    RKG_VID_MMU_OFF_REC_NOPAGING, 0x704u, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u },
  { 2u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_OFF_REC_NOPAGING, 0x708u, RKG_VID_MMU_CMD_OFF, RKG_VID_MMU_ST_PAGING, 0u,
    0x704u },
  /* 3 中断屏蔽写 0，读回为 0 */
  { 3u, RKG_VID_SEQ_WRITE,  0u, 0x71Cu, 0u, 0xFFFFFFFFu, 0u, 0u },
  /* 4 页目录地址写 0，读回为 0 */
  { 4u, RKG_VID_SEQ_WRITE,  0u, 0x700u, 0u, 0xFFFFFFFFu, 0u, 0u },
  /* 5 退出停顿（停顿已生效时）：等停顿位清 0，超时重发命令 3 */
  { 5u, RKG_VID_SEQ_RECZ,    RKG_VID_MMU_OFF_REC_NOSTALL, 0x704u, 0u, RKG_VID_MMU_ST_STALL, 0u, 0u },
  { 5u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_OFF_REC_NOSTALL, 0x708u, RKG_VID_MMU_CMD_UNSTALL, RKG_VID_MMU_ST_STALL, 0u,
    0x704u },
};

// 切换页目录一组 10 个子步，按 design.md"切换页目录"表。第 4 步的写值用开发板第一个作业的目录
//   （影子目录 0x1_4E8C_C000 → 0x4E8CC101，硬件读回 0x4E8CC100）
#define VID_MMU_DTE_PA_J17   0x14E8CC000ull      // 开发板：job 17 的 "dir 14e8cc000 (dte 0x4e8cc101)"
#define VID_MMU_DTE_J17      0x4E8CC101u
#define VID_MMU_DTE_RD_J17   0x4E8CC100u
#define VID_MMU_DTE_PA_BOOT  0x10C85B000ull      // 开发板：开机硬复位写进两组的空页目录 "0x700 <= 0x0c85b101"
#define VID_MMU_DTE_BOOT     0x0C85B101u
#define VID_MMU_DTE_RD_BOOT  0x0C85B100u
#define VID_MMU_ST_JOB       0x00000019u         // 开发板：作业开始前两组的 STATUS（分页打开、空闲、重放缓冲为空）

static const VID_MMU_EXP VidMmuSwExp[RKG_VID_MMU_SW_STEPS] = {
  /* 1 读分页位两次：没打开时 REC_NOPAGING 记 1，已打开时 REC_PAGING 记 1 */
  { 1u, RKG_VID_SEQ_RECZ,   RKG_VID_MMU_REC_NOPAGING, 0x704u, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u },
  { 1u, RKG_VID_SEQ_REC,    RKG_VID_MMU_REC_PAGING,   0x704u, 0u, RKG_VID_MMU_ST_PAGING, 0u, 0u },
  /* 2 读页错误位；为 1 时写命令 5 再等它清 0 */
  { 2u, RKG_VID_SEQ_RECZ,   RKG_VID_MMU_REC_NOFAULT,  0x704u, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u },
  { 2u, RKG_VID_SEQ_WRITE,  RKG_VID_MMU_REC_NOFAULT,  0x708u, RKG_VID_MMU_CMD_FLT_DONE, 0u, 0u, 0u },
  { 2u, RKG_VID_SEQ_POLL,   RKG_VID_MMU_REC_NOFAULT,  0x704u, 0u, RKG_VID_MMU_ST_FAULT, 0u, 0u },
  /* 3 进入停顿（分页已打开时）：等停顿位，超时重发命令 2 */
  { 3u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING, 0x708u, RKG_VID_MMU_CMD_STALL,
    RKG_VID_MMU_ST_STALL, RKG_VID_MMU_ST_STALL, 0x704u },
  /* 4 写本作业的页目录地址，读回核对 [31:4] */
  { 4u, RKG_VID_SEQ_WRITE,  0u, 0x700u, VID_MMU_DTE_J17, RKG_VID_MMU_DTE_RD_MASK, VID_MMU_DTE_RD_J17, 0u },
  /* 5 清除整个 TLB */
  { 5u, RKG_VID_SEQ_WRITE,  0u, 0x708u, RKG_VID_MMU_CMD_ZAP, 0u, 0u, 0u },
  /* 6 打开分页（进入时没打开才做）：等分页位，超时重发命令 0 */
  { 6u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_PAGING, 0x708u, RKG_VID_MMU_CMD_ON,
    RKG_VID_MMU_ST_PAGING, RKG_VID_MMU_ST_PAGING, 0x704u },
  /* 7 退出停顿（第 3 步进过停顿才做）：等停顿位清 0，超时重发命令 3 */
  { 7u, RKG_VID_SEQ_CMDWAIT, RKG_VID_MMU_REC_NOPAGING, 0x708u, RKG_VID_MMU_CMD_UNSTALL,
    RKG_VID_MMU_ST_STALL, 0u, 0x704u },
};

// 起始状态 = 开发板读数：两组 STATUS 0x00000018、AUTO_GATING 0x80000003，DTE_ADDR 与 INT_STATUS 为 0
static void
VidMmuInit (VID_SIM *S)
{
  memset(S, 0, sizeof(*S));
  S->Vd[0x704u / 4u] = 0x00000018u;
  S->Vd[0x744u / 4u] = 0x00000018u;
  S->Vd[0x724u / 4u] = 0x80000003u;
  S->Vd[0x764u / 4u] = 0x80000003u;
}

// 逐行核对生成的表与 design.md 的表；Win 是该单元组 0 的组基址（vdec0 是窗口内 +0x700，编码核是它的 IOMMU 组
//   窗口内 +0x00），Delta 是组内增量（组 0 为 0、组 1 为 0x40），Space 是该单元的寄存器组（vdec0 是
//   RKG_VID_SP_VDEC0，编码核是 RKG_VID_SP_VENC_MMU）。期望表的偏移与轮询偏移都按 vdec0 的 +0x700 写成窗口偏移，
//   这里先减去 +0x700 换成组内偏移，再加上该单元的组基址
static void
VidMmuCheckTable (const char *What, const VID_MMU_EXP *Exp, uint32_t Count, const RKG_VID_SEQ_STEP *T, uint32_t Win,
                  uint32_t Delta, uint32_t Space)
{
  uint32_t I;
  uint32_t Rd;
  uint32_t Off;

  for (I = 0u; I < Count; I++) {
    Off = Exp[I].Off - RkgVidMmuBase[0] + Win + Delta;
    Rd = (Exp[I].RdOff == 0u) ? 0u : Exp[I].RdOff - RkgVidMmuBase[0] + Win + Delta;
    Check(T[I].Space == Space && (uint32_t)T[I].No == Exp[I].No && (uint32_t)T[I].Op == Exp[I].Op &&
          (uint32_t)T[I].IfRec0 == Exp[I].Rec && T[I].Off == Off && T[I].Val == Exp[I].Val &&
          T[I].Mask == Exp[I].Mask && T[I].Expect == Exp[I].Expect && T[I].RdOff == Rd,
          "%s row %u = design step %u: op %u rec %u off 0x%03x val 0x%08x mask 0x%08x expect 0x%08x poll 0x%03x",
          What, I + 1u, Exp[I].No, Exp[I].Op, Exp[I].Rec, Off, Exp[I].Val, Exp[I].Mask,
          Exp[I].Expect, Rd);
  }
}

// ---- 按 Bank 的组数与强制复位（RKG_VID_MMU_BANK 的 Groups、ForceReset；执行器的长轮询 RKG_VID_SEQ_POLL_LONG） ----
// 合成一个只有 1 组的 IOMMU：窗口内 +0x800（VDPU121 的 IOMMU 在它窗口的 +0x800，设备树 iommu@fdb50800 的 reg 长
//   0x40）。模拟寄存器按 vdec0 窗口同一套命令模型（VidSimMmuCmd），DTE_ADDR 只保存 [31:4]；命令 6 的模型：写入之后
//   第 ZeroAt 次读 DTE_ADDR 时复位完成、读数归 0（ZeroAt 为 0 = 一直不归 0）；DteDead 为 1 时 DTE_ADDR 的写不生效
//   （读回一直是 0）。VDPU121 还没有上过电，起始状态取 vdec0 两组的开发板读数（STATUS 0x00000018、AUTO_GATING
//   0x80000003），DTE_ADDR 为 0
#define VID_FR_BASE      0x800u
#define VID_FR_JOURNAL   32u

typedef struct _VID_FR_SIM {
  uint32_t   R[0x900u / 4u];     // 窗口 0x000～0x8FF
  VID_SIM_WR J[VID_FR_JOURNAL];
  uint32_t   NWr;
  uint32_t   Cmd6;               // 已写过命令 6、复位还没完成
  uint32_t   ZeroAt;
  uint32_t   DteRdAfter;         // 写命令 6 之后到复位完成（含归 0 的那一次）读 DTE_ADDR 的次数
  uint32_t   DteDead;
  uint32_t   Delay100;           // 100 µs 延时次数（长轮询）
  uint32_t   DelayOther;         // 其余延时次数
} VID_FR_SIM;

static uint32_t
VidFrRd (void *Ctx, uint32_t Space, uint32_t Off)
{
  VID_FR_SIM *S = (VID_FR_SIM *)Ctx;

  (void)Space;
  if (Off / 4u >= (uint32_t)(sizeof(S->R) / sizeof(S->R[0]))) {
    return 0xFFFFFFFFu;
  }
  if ((Off & 0x3Fu) == RKG_VID_MMU_DTE_ADDR && S->Cmd6 != 0u) {
    S->DteRdAfter++;
    if (S->ZeroAt != 0u && S->DteRdAfter >= S->ZeroAt) {
      S->R[Off / 4u] = 0u;                 // 复位完成：DTE_ADDR 归 0
      S->Cmd6 = 0u;
    }
  }
  return S->R[Off / 4u];
}

static void
VidFrWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val)
{
  VID_FR_SIM *S = (VID_FR_SIM *)Ctx;

  if (S->NWr < VID_FR_JOURNAL) {
    S->J[S->NWr].Space = (uint8_t)Space;
    S->J[S->NWr].Off = Off;
    S->J[S->NWr].Val = Val;
  }
  S->NWr++;
  if (Off / 4u >= (uint32_t)(sizeof(S->R) / sizeof(S->R[0]))) {
    return;
  }
  if ((Off & 0x3Fu) == RKG_VID_MMU_DTE_ADDR) {
    if (S->DteDead != 0u) {
      return;
    }
    Val &= 0xFFFFFFF0u;
  }
  S->R[Off / 4u] = Val;
  if ((Off & 0x3Fu) == RKG_VID_MMU_COMMAND && Val == RKG_VID_MMU_CMD_FORCE_RST) {
    S->Cmd6 = 1u;
    S->DteRdAfter = 0u;
    return;
  }
  VidSimMmuCmd(S->R, (uint32_t)(sizeof(S->R) / sizeof(S->R[0])), Off, Val);
}

static void
VidFrDelayUs (void *Ctx, uint32_t Us)
{
  VID_FR_SIM *S = (VID_FR_SIM *)Ctx;

  if (Us == RKG_VID_SEQ_POLL_LONG_US) {
    S->Delay100++;
  } else {
    S->DelayOther++;
  }
}

static void
VidFrNotify (void *Ctx, const RKG_VID_SEQ_STEP *Step)
{
  (void)Ctx;
  (void)Step;
}

static const RKG_VID_SEQ_CB VidFrCb = { VidFrRd, VidFrWr, VidFrDelayUs, VidFrNotify, RKG_VID_SEQ_BEFORE_MASK };

static void
VidFrInit (VID_FR_SIM *S, uint32_t ZeroAt)
{
  memset(S, 0, sizeof(*S));
  S->R[(VID_FR_BASE + RKG_VID_MMU_STATUS) / 4u] = 0x00000018u;
  S->R[(VID_FR_BASE + RKG_VID_MMU_AUTO_GATING) / 4u] = 0x80000003u;
  S->ZeroAt = ZeroAt;
}

// 写日志的每一笔都落在 [Lo, Lo + 0x3F] 内、寄存器组是 Space
static int
VidFrAllIn (const VID_FR_SIM *S, uint32_t Lo, uint32_t Space)
{
  uint32_t I;

  for (I = 0u; I < S->NWr && I < VID_FR_JOURNAL; I++) {
    if (S->J[I].Off < Lo || S->J[I].Off > Lo + 0x3Fu || S->J[I].Space != Space) {
      return 0;
    }
  }
  return 1;
}

// 表的每一行的偏移（与轮询偏移，非 0 时）都落在 [Lo, Lo + 0x3F] 内
static int
VidFrTabIn (const RKG_VID_SEQ_STEP *T, uint32_t Count, uint32_t Lo)
{
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    if (T[I].Off < Lo || T[I].Off > Lo + 0x3Fu || (T[I].RdOff != 0u && (T[I].RdOff < Lo || T[I].RdOff > Lo + 0x3Fu))) {
      return 0;
    }
  }
  return 1;
}

static void
TestVidMmuBankGroups (void)
{
  static const uint16_t OneBase[RKG_VID_MMU_GROUPS] = { VID_FR_BASE, 0u };
  static const uint16_t TwoBase[RKG_VID_MMU_GROUPS] = { 0x700u, 0x740u };
  const RKG_VID_MMU_BANK One = { OneBase, RKG_VID_SP_VDEC1, 1u, 0u };
  const RKG_VID_MMU_BANK OneFr = { OneBase, RKG_VID_SP_VDEC1, 1u, 1u };
  const RKG_VID_MMU_BANK Two = { TwoBase, RKG_VID_SP_VDEC0, 2u, 0u };
  RKG_VID_SEQ_STEP   T[RKG_VID_MMU_ON_STEPS_MAX];
  RKG_VID_SEQ_STEP   T0[RKG_VID_MMU_ON_STEPS_MAX];
  RKG_VID_MMU_RUN    Run;
  RKG_VID_MMU_SW_RUN Sw;
  VID_FR_SIM         S;
  uint32_t           N;
  uint32_t           G;
  uint32_t           I;
  int                Same;

  Section("VID-MMU-RKMMU groups and force reset");

  // 1. 常量与现有三个 Bank：长轮询取下一个未用的种类号 8，每 100 µs 读一次、最多 1000 次；vdec0 与编码核的 Bank
  //    是 2 组、不强制复位（节点带 rockchip,disable-mmu-reset）；强制复位写的是 pt_address(0xCAFEBABE) 的低 32 位
  Check(RKG_VID_SEQ_POLL_LONG == 8u && RKG_VID_SEQ_POLL_LONG == RKG_VID_SEQ_RDNEQ + 1u &&
        RKG_VID_SEQ_POLLS_LONG == 1000u && RKG_VID_SEQ_POLL_LONG_US == 100u,
        "long poll: op 8 (after RDNEQ 7), 1000 reads 100 us apart");
  Check(RkgVidMmuBankVdec0.Groups == 2u && RkgVidMmuBankVdec0.ForceReset == 0u &&
        RkgVidVencMmuBank.Groups == 2u && RkgVidVencMmuBank.ForceReset == 0u,
        "vdec0 and encoder banks: 2 groups, no force reset");
  {
    volatile uint64_t Dummy = 0xCAFEBABEull;     // DTE_ADDR_DUMMY；按 rk_dte_pt_address_v2 换算
    uint64_t          Pt = ((Dummy & 0xF0u) << 32) | ((Dummy & 0xF00u) << 24) | (Dummy & 0xFFFFF000u);

    Check(Pt == 0xBACAFEB000ull && RKG_VID_MMU_FR_DUMMY == (uint32_t)(Pt & 0xFFFFFFFFu) &&
          RKG_VID_MMU_FR_DUMMY == 0xCAFEB000u && RKG_VID_MMU_CMD_FORCE_RST == 6u,
          "force reset: rk_dte_pt_address_v2(0xCAFEBABE) = 0xBACAFEB000, its low 32 bits 0xCAFEB000 go to dte_addr; "
          "command 6");
  }

  // 2. 合成 2 组、不强制复位、基址 0x700/0x740、vdec0 的寄存器组：打开、关闭、切换三张表两组都与 RkgVidMmuBankVdec0
  //    生成的逐笔相同；打开与关闭的写序列也逐笔相同
  Same = 1;
  for (G = 0u; G < 2u; G++) {
    N = RkgVidMmuOnTable(&Two, G, VID_MMU_DTE, T);
    if (N != RKG_VID_MMU_ON_STEPS || RkgVidMmuOnTable(&RkgVidMmuBankVdec0, G, VID_MMU_DTE, T0) != N ||
        memcmp(T, T0, N * sizeof(T[0])) != 0) {
      Same = 0;
    }
    RkgVidMmuOffTable(&Two, G, T);
    RkgVidMmuOffTable(&RkgVidMmuBankVdec0, G, T0);
    if (memcmp(T, T0, RKG_VID_MMU_OFF_STEPS * sizeof(T[0])) != 0) {
      Same = 0;
    }
    RkgVidMmuSwitchTable(&Two, G, VID_MMU_DTE_J17, T);
    RkgVidMmuSwitchTable(&RkgVidMmuBankVdec0, G, VID_MMU_DTE_J17, T0);
    if (memcmp(T, T0, RKG_VID_MMU_SW_STEPS * sizeof(T[0])) != 0) {
      Same = 0;
    }
  }
  Check(Same != 0, "2 groups, no force reset, bases 0x700/0x740: open, close and switch tables equal vdec0's for both "
        "groups");
  {
    VID_SIM A;
    VID_SIM B;

    VidMmuInit(&A);
    VidMmuInit(&B);
    Same = (RkgVidMmuOnRunBank(&VidSimCb, &A, &Two, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK && Run.Group == 1u &&
            RkgVidMmuOnRun(&VidSimCb, &B, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK &&
            RkgVidMmuOffRunBank(&VidSimCb, &A, &Two, &Run) == RKG_VID_MMU_OK &&
            RkgVidMmuOffRun(&VidSimCb, &B, &Run) == RKG_VID_MMU_OK && A.NWr == 20u && A.NWr == B.NWr) ? 1 : 0;
    for (I = 0u; Same != 0 && I < A.NWr && I < VID_SIM_JOURNAL; I++) {
      if (!VidWrIs(&B, I, A.J[I].Space, A.J[I].Off, A.J[I].Val)) {
        Same = 0;
      }
    }
    Check(Same != 0, "2 groups, no force reset: open and close write the same 20 writes as the vdec0 entries");
  }

  // 3. 合成 1 组、不强制复位、基址 0x800：打开表只有组 0 的 11 行、偏移都在 0x800～0x83F；执行时只写组 0 的 5 笔、
  //    Run.Group 为 0；关闭表 11 行同样在范围内，关闭只写 5 笔；切换页目录只换组 0
  N = RkgVidMmuOnTable(&One, 0u, VID_MMU_DTE, T);
  Check(N == RKG_VID_MMU_ON_STEPS && VidFrTabIn(T, N, VID_FR_BASE) && T[0].Space == RKG_VID_SP_VDEC1 &&
        T[0].Op == RKG_VID_SEQ_RECZ && T[0].No == 1u,
        "1 group at 0x800, no force reset: the open table has the 11 rows of group 0, offsets in 0x800-0x83F");
  RkgVidMmuOffTable(&One, 0u, T);
  Check(VidFrTabIn(T, RKG_VID_MMU_OFF_STEPS, VID_FR_BASE), "1 group at 0x800: the close table stays in 0x800-0x83F");
  VidFrInit(&S, 0u);
  Check(RkgVidMmuOnRunBank(&VidFrCb, &S, &One, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK && Run.Group == 0u &&
        S.NWr == 5u && VidFrAllIn(&S, VID_FR_BASE, RKG_VID_SP_VDEC1) &&
        S.J[0].Off == VID_FR_BASE + RKG_VID_MMU_DTE_ADDR && S.J[0].Val == VID_MMU_DTE &&
        S.J[4].Off == VID_FR_BASE + RKG_VID_MMU_COMMAND && S.J[4].Val == RKG_VID_MMU_CMD_ON &&
        (S.R[(VID_FR_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        S.Delay100 == 0u && S.DelayOther == 0u,
        "1 group, no force reset: open writes 5 times at 0x800-0x83F (dte first, enable paging last), group 0 only");
  Check(RkgVidMmuOffRunBank(&VidFrCb, &S, &One, &Run) == RKG_VID_MMU_OK && Run.Group == 0u && S.NWr == 10u &&
        VidFrAllIn(&S, VID_FR_BASE, RKG_VID_SP_VDEC1) &&
        (S.R[(VID_FR_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) == 0u,
        "1 group: close writes 5 times at 0x800-0x83F and paging is off");
  VidFrInit(&S, 0u);
  Check(RkgVidMmuSwitchRunBank(&VidFrCb, &S, &One, VID_MMU_DTE_J17, &Sw) == 1u && Sw.Group == 0u &&
        Sw.PagingOff == 1u && VidFrAllIn(&S, VID_FR_BASE, RKG_VID_SP_VDEC1) &&
        S.R[(VID_FR_BASE + RKG_VID_MMU_DTE_ADDR) / 4u] == (VID_MMU_DTE_J17 & RKG_VID_MMU_DTE_RD_MASK),
        "1 group: switch changes only group 0 (paging was off, step 6 opened it)");

  // 4. 合成 1 组、强制复位：表的开头是四步（写 0xCAFEB000、轮询读回、写命令 6、长轮询 DTE_ADDR == 0），其后与不强制
  //    复位的表逐笔相同
  N = RkgVidMmuOnTable(&OneFr, 0u, VID_MMU_DTE, T);
  (void)RkgVidMmuOnTable(&One, 0u, VID_MMU_DTE, T0);
  Check(N == RKG_VID_MMU_ON_STEPS_MAX && N == 15u &&
        T[0].No == 10u && T[0].Op == RKG_VID_SEQ_WRITE && T[0].Off == 0x800u && T[0].Val == 0xCAFEB000u &&
        T[0].Mask == 0u &&
        T[1].No == 11u && T[1].Op == RKG_VID_SEQ_POLL && T[1].Off == 0x800u && T[1].Val == 0xCAFEB000u &&
        T[1].Mask == RKG_VID_MMU_DTE_RD_MASK &&
        T[2].No == 12u && T[2].Op == RKG_VID_SEQ_WRITE && T[2].Off == 0x808u && T[2].Val == 6u && T[2].Mask == 0u &&
        T[3].No == 13u && T[3].Op == RKG_VID_SEQ_POLL_LONG && T[3].Off == 0x800u && T[3].Val == 0u &&
        T[3].Mask == 0xFFFFFFFFu &&
        T[0].Space == RKG_VID_SP_VDEC1 && T[3].Space == RKG_VID_SP_VDEC1 &&
        memcmp(&T[RKG_VID_MMU_FR_STEPS], T0, RKG_VID_MMU_ON_STEPS * sizeof(T[0])) == 0,
        "force reset table: write 0xCAFEB000, poll it back, command 6, long poll dte == 0, then the 11 open rows");

  // 5. 强制复位成功：命令 6 之后第 3 次读 DTE_ADDR 归 0。长轮询读 3 次、延时 100 µs 2 次，其余轮询一次通过；
  //    写序列：0x800 ← 0xCAFEB000、0x808 ← 6，再是组 0 打开分页的 5 笔
  VidFrInit(&S, 3u);
  Check(RkgVidMmuOnRunBank(&VidFrCb, &S, &OneFr, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK && Run.Group == 0u,
        "force reset: dte_addr clears on the 3rd read after command 6, the open succeeds");
  Check(S.DteRdAfter == 3u && S.Delay100 == 2u && S.DelayOther == 0u,
        "force reset: the long poll reads 3 times and delays 100 us twice (got %u reads, %u long delays, %u others)",
        S.DteRdAfter, S.Delay100, S.DelayOther);
  Check(S.NWr == 7u && S.J[0].Off == 0x800u && S.J[0].Val == 0xCAFEB000u && S.J[1].Off == 0x808u &&
        S.J[1].Val == 6u && S.J[2].Off == 0x800u && S.J[2].Val == VID_MMU_DTE && S.J[6].Off == 0x808u &&
        S.J[6].Val == RKG_VID_MMU_CMD_ON && VidFrAllIn(&S, VID_FR_BASE, RKG_VID_SP_VDEC1) &&
        S.R[0x800u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK),
        "force reset: 7 writes (dummy, command 6, then the 5 open writes), dte_addr holds the empty directory");

  // 6. DTE_ADDR 一直不归 0：停在长轮询（步 13），读满 1000 次、期望 0、最后读数是 0xCAFEB000；组 0 自己失败，
  //    没有要关的组；之后的打开步骤一笔没写
  VidFrInit(&S, 0u);
  Check(RkgVidMmuOnRunBank(&VidFrCb, &S, &OneFr, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Group == 0u &&
        Run.Seq.Step == 13u && Run.Seq.Off == 0x800u && Run.Seq.Space == RKG_VID_SP_VDEC1 &&
        Run.Seq.Polls == RKG_VID_SEQ_POLLS_LONG && Run.Seq.Expect == 0u && Run.Seq.Last == 0xCAFEB000u &&
        S.DteRdAfter == 1000u && S.Delay100 == 1000u && S.NWr == 2u,
        "force reset timeout: stops at step 13 after 1000 reads, expect 0, last 0xCAFEB000, no open writes");

  // 7. 写 0xCAFEB000 之后读回 0（DTE_ADDR 不可写）：停在第一次轮询（步 11），读满 RKG_VID_SEQ_POLLS 次，期望
  //    0xCAFEB000、最后读数 0；命令 6 没有发
  VidFrInit(&S, 3u);
  S.DteDead = 1u;
  Check(RkgVidMmuOnRunBank(&VidFrCb, &S, &OneFr, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Group == 0u &&
        Run.Seq.Step == 11u && Run.Seq.Off == 0x800u && Run.Seq.Polls == RKG_VID_SEQ_POLLS &&
        Run.Seq.Expect == 0xCAFEB000u && Run.Seq.Last == 0u && S.NWr == 1u && S.Delay100 == 0u &&
        S.DelayOther == RKG_VID_SEQ_POLLS,
        "force reset: dte_addr reads 0 after the dummy write, stop at step 11 after %u reads, command 6 not sent",
        RKG_VID_SEQ_POLLS);
}

// ---- 关闭分页按 STATUS 跳过命令（主线 rk_iommu_disable 的提前返回）与说明步 -----------------------------------------
// 说明步（RKG_VID_SEQ_NOTE）的模拟回调：记次数与最后一次的步号、偏移、说明编号与读数（驱动在这里写一行 D）
static uint32_t gVidMmuNoteCount;
static uint32_t gVidMmuNoteNo;
static uint32_t gVidMmuNoteOff;
static uint32_t gVidMmuNoteCode;
static uint32_t gVidMmuNoteVal;

static void
VidMmuNote (void *Ctx, const RKG_VID_SEQ_STEP *Step, uint32_t Val)
{
  (void)Ctx;
  gVidMmuNoteCount++;
  gVidMmuNoteNo = Step->No;
  gVidMmuNoteOff = Step->Off;
  gVidMmuNoteCode = Step->Val;
  gVidMmuNoteVal = Val;
}

static const RKG_VID_SEQ_CB VidSimNoteCb = { VidSimRd, VidSimWr, VidSimDelayUs, VidSimNotify, RKG_VID_SEQ_BEFORE_MASK,
                                             VidMmuNote };
static const RKG_VID_SEQ_CB VidSimNoteCbCru = { VidSimRd, VidSimWr, VidSimDelayUs, VidSimNotify, RKG_VID_SEQ_BEFORE_CRU,
                                                VidMmuNote };

// vdec0 组 0 以 STATUS = St 进入关闭分页：返回 RkgVidMmuOffGroupBank 的结果，说明的记数清零
static uint32_t
VidMmuOffFrom (VID_SIM *S, uint32_t St, RKG_VID_SEQ_FAIL *Fail)
{
  VidMmuInit(S);
  S->Vd[0x704u / 4u] = St;
  S->Vd[0x700u / 4u] = VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK;
  gVidMmuNoteCount = 0u;
  memset(Fail, 0, sizeof(*Fail));
  return RkgVidMmuOffGroupBank(&VidSimNoteCb, S, &RkgVidMmuBankVdec0, 0u, Fail);
}

// 关闭分页的每个判断都照主线在该步之前重读 STATUS：分页没开时停顿与关闭分页两条命令都不发、写一行说明、按已关闭
//   返回；停顿已生效时不再请求；残留页错误先应答；停顿生效时才退出停顿。输入含开发板实测的两个 STATUS：0x18（CRU
//   复位之后与上电之后、打开分页之前，分页没开、空闲、重放缓冲为空）与 0x19（打开分页之后），其余是设想值
static void
TestVidMmuOffSkip (void)
{
  VID_SIM          Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  Run;
  uint32_t         I;
  int              No808;

  Section("VID-MMU-RKMMU close skips");

  // 1. 开发板实测 0x18（分页未开、空闲）：不写 0x708（COMMAND），只写 INT_MASK 与 DTE_ADDR 两笔，返回成功；第 1 步的
  //    说明步写一行（读数 0x18、说明编号"已关闭"）
  Check(VidMmuOffFrom(&Sim, 0x00000018u, &Fail) == 1u, "close from STATUS 0x18 (board, paging off): returns closed");
  No808 = 1;
  for (I = 0u; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Off == 0x708u) {
      No808 = 0;
    }
  }
  Check(No808 != 0 && Sim.NWr == 2u && VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x71Cu, 0u) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x700u, 0u) && Sim.Vd[0x700u / 4u] == 0u,
        "close from 0x18: no COMMAND write at 0x708, only INT_MASK <- 0 and DTE_ADDR <- 0; writes %u", Sim.NWr);
  Check(gVidMmuNoteCount == 1u && gVidMmuNoteNo == 1u && gVidMmuNoteOff == 0x704u &&
        gVidMmuNoteCode == RKG_VID_SEQ_NOTE_MMU_CLOSED && gVidMmuNoteVal == 0x00000018u &&
        strcmp(RkgVidSeqNoteText(gVidMmuNoteCode),
               "paging is not enabled; the stall and paging-off commands are skipped and the group counts as "
               "closed") == 0,
        "close from 0x18: one note at step 1 with STATUS 0x704 = 0x18, reason 'counts as closed'");
  Check(Sim.Delay1 == 0u, "close from 0x18: no poll waits at all");

  // 2. 0x05（分页已开、停顿已生效）：不再写命令 2，直接写命令 1 并等 bit0 清零；写 INT_MASK 与 DTE_ADDR；停顿仍生效，
  //    最后写命令 3
  Check(VidMmuOffFrom(&Sim, 0x00000005u, &Fail) == 1u && Sim.NWr == 4u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_OFF) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x71Cu, 0u) && VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x700u, 0u) &&
        VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL) && gVidMmuNoteCount == 0u &&
        (Sim.Vd[0x704u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL)) == 0u,
        "close from 0x05 (paging on, already stalled): no stall command, disable paging, clear, unstall; writes %u",
        Sim.NWr);

  // 3. 0x01（分页已开）：写命令 2 等 bit2，再写命令 1 等 bit0 清零，清屏蔽与地址，最后写命令 3 解除停顿
  Check(VidMmuOffFrom(&Sim, 0x00000001u, &Fail) == 1u && Sim.NWr == 5u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_OFF) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x71Cu, 0u) && VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x700u, 0u) &&
        VidWrIs(&Sim, 4u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL) && gVidMmuNoteCount == 0u &&
        (Sim.Vd[0x704u / 4u] & (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL)) == 0u,
        "close from 0x01 (paging on): stall, disable paging, clear mask and address, unstall; writes %u", Sim.NWr);

  // 4. 开发板实测 0x19（打开分页之后：分页已开、空闲、重放缓冲为空）：与 0x01 同样的 5 笔
  Check(VidMmuOffFrom(&Sim, 0x00000019u, &Fail) == 1u && Sim.NWr == 5u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 4u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL) && gVidMmuNoteCount == 0u &&
        Sim.Vd[0x704u / 4u] == 0x00000018u,
        "close from 0x19 (board, paging on and idle): the five writes, STATUS ends 0x18");

  // 5. 0x03（分页已开、残留页错误）：照主线先写命令 5 应答，再进停顿，共 6 笔
  Check(VidMmuOffFrom(&Sim, 0x00000003u, &Fail) == 1u && Sim.NWr == 6u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_FLT_DONE) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 5u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL),
        "close from 0x03 (paging on, stale page fault): command 5 first, then the usual five writes");

  // 6. 0x07（分页已开、停顿已生效、残留页错误）：停顿已生效时主线整段 rk_iommu_enable_stall 都不执行，不写命令 5
  Check(VidMmuOffFrom(&Sim, 0x00000007u, &Fail) == 1u && Sim.NWr == 4u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_OFF),
        "close from 0x07 (stalled with a fault): neither command 5 nor command 2, disable paging first");

  // 7. 0x04（停顿位为 1、分页没开）：说明一行，不写命令 2 与 1；清屏蔽与地址之后停顿仍生效，写命令 3
  Check(VidMmuOffFrom(&Sim, 0x00000004u, &Fail) == 1u && Sim.NWr == 3u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x71Cu, 0u) && VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x700u, 0u) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL) && gVidMmuNoteCount == 1u &&
        gVidMmuNoteVal == 0x00000004u,
        "close from 0x04 (stalled, paging off): one note, clear, then unstall only");

  // 8. 0x00（全 0，未指定的读数）：按分页没开处理，与 0x18 同样只写两笔
  Check(VidMmuOffFrom(&Sim, 0u, &Fail) == 1u && Sim.NWr == 2u && gVidMmuNoteCount == 1u,
        "close from STATUS 0 (unspecified): treated as paging off, two writes and one note");

  // 9. 分页开着而停顿永不生效（STATUS 冻结为 0x01）：仍在第 1 步失败，四次命令 2 之后返回失败
  VidMmuInit(&Sim);
  Sim.Vd[0x704u / 4u] = 0x00000001u;
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, 0x00000001u);
  gVidMmuNoteCount = 0u;
  Check(RkgVidMmuOffGroupBank(&VidSimNoteCb, &Sim, &RkgVidMmuBankVdec0, 0u, &Fail) == 0u && Fail.Step == 1u &&
        Fail.Off == 0x708u && Fail.Expect == RKG_VID_MMU_ST_STALL && Fail.Last == 0x00000001u &&
        Fail.Polls == 4u * RKG_VID_SEQ_POLLS && Sim.NWr == 4u && gVidMmuNoteCount == 0u,
        "close with paging on and a stall that never takes: four stall commands, then step 1 fails");

  // 10. 开发板的现场（探测单元 7 模式 2，核 0）：CRU 复位之后这一组读到 STATUS 0x18、DTE_ADDR 0。关闭核 0 的一组
  //     不写 0x808，只写 0x81C 与 0x800 两笔，返回成功；说明行的偏移是 0x804
  VidMmuInit(&Sim);
  Sim.Jpe[0][(RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] = 0x00000018u;
  Sim.Jpe[0][(RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_DTE_ADDR) / 4u] = 0u;
  gVidMmuNoteCount = 0u;
  memset(&Run, 0, sizeof(Run));
  Check(RkgVidMmuOffRunBank(&VidSimNoteCbCru, &Sim, RkgVidJpeCore[0].Bank, &Run) == RKG_VID_MMU_OK &&
        Sim.NWr == 2u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_DTE_ADDR, 0u) &&
        gVidMmuNoteCount == 1u && gVidMmuNoteOff == RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_STATUS &&
        gVidMmuNoteVal == 0x00000018u,
        "jpege core 0 after the cru reset (board: STATUS 0x804 = 0x18): closed with 0x81c and 0x800 only, no 0x808 "
        "write, one note");
}

void
TestVidMmu (void)
{
  VID_SIM Sim;
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];   // 打开分页与关闭分页两张表共用（关闭表 11 行）
  RKG_VID_MMU_RUN Run;
  RKG_VID_MMU_FAULT F;

  Section("VID-MMU-RKMMU");

  // 0. 表项编码：两个 4 GiB 以上的物理地址与一个 4 GiB 以下的地址，编码后解码回到原值；物理地址的两个高位
  //    nibble 放在表项的 [11:8]（[35:32]）与 [7:4]（[39:36]），bit0 为有效位（platform.md 的页表格式）。
  //    0x2F_0000_0000 是唯一一个 [39:36] 非零的输入，[7:4] 这一段靠它覆盖
  Check(RkgVidMmuEnt(0x280000000ull, RKG_VID_MMU_ENT_VALID) == 0x80000201u,
        "entry: 0x2_8000_0000 -> 0x80000201 ([39:36] 0, [35:32] 2 in [11:8], [31:12] in [31:12], valid bit0)");
  Check(RkgVidMmuEnt(0x3FFFFF000ull, RKG_VID_MMU_ENT_VALID) == 0xFFFFF301u,
        "entry: 0x3_FFFF_F000 -> 0xFFFFF301 ([39:36] 0, [35:32] 3 in [11:8])");
  Check(RkgVidMmuEnt(0x2F00000000ull, RKG_VID_MMU_ENT_VALID) == 0x00000F21u,
        "entry: 0x2F_0000_0000 -> 0x00000F21 ([39:36] 2 in [7:4], [35:32] 15 in [11:8], no page address)");
  Check(RkgVidMmuEnt(VID_MMU_DTE_PA, RKG_VID_MMU_ENT_VALID) == VID_MMU_DTE,
        "entry: 0x80000000 (4 GiB below) -> 0x80000001, the empty page directory's DTE_ADDR");
  Check(RkgVidMmuEntPa(0x80000201u) == 0x280000000ull && RkgVidMmuEntPa(0xFFFFF301u) == 0x3FFFFF000ull &&
        RkgVidMmuEntPa(0x00000F21u) == 0x2F00000000ull && RkgVidMmuEntPa(VID_MMU_DTE) == VID_MMU_DTE_PA,
        "decode: the four addresses come back unchanged");
  Check(RkgVidMmuEnt(VID_MMU_DTE_PA, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE) ==
        (VID_MMU_DTE | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE) &&
        RkgVidMmuEntPa(VID_MMU_DTE | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE) == VID_MMU_DTE_PA,
        "entry flags: readable bit1 and writable bit2 do not change the decoded address");
  Check(RkgVidMmuEntPa(0xFFFFFFFFu) == 0xFFFFFFF000ull && RkgVidMmuEntPa(0u) == 0u,
        "decode: only [39:12] is address, an all-ones entry is 0xF_FFFF_F000 and 0 stays 0");

  // 0b. 设备级的空页目录（design.md 的"空页目录"）：1024 项 × 4 字节 = 4 KiB，全部为 0（所有项无效）。表页缓存
  //    交出来的页写入 DTE_ADDR 之前由 RkgVidMmuDirEmpty 核对（video_hw.c 的 vidMmuDir），非 0 的表页不写进 DTE_ADDR
  {
    static uint32_t Dir[RKG_VID_MMU_DIR_ENTRIES];

    memset(Dir, 0, sizeof(Dir));
    Check(RKG_VID_MMU_DIR_ENTRIES == 1024u && RKG_VID_MMU_DIR_BYTES == 4096u,
          "empty page directory: 1024 entries x 4 bytes = 4 KiB, one 4 KiB-aligned table page");
    Check(RkgVidMmuDirEmpty(Dir) == 0u,
          "empty page directory: an all-zero page passes the check (every entry invalid)");
    Dir[0] = RkgVidMmuEnt(VID_MMU_DTE_PA, RKG_VID_MMU_ENT_VALID);
    Check(RkgVidMmuDirEmpty(Dir) == 1u,
          "empty page directory: a valid entry at index 0 is reported as 1 (index of the first entry + 1)");
    Dir[0] = 0u;
    Dir[500] = RkgVidMmuEnt(0x280000000ull, RKG_VID_MMU_ENT_VALID);
    Check(RkgVidMmuDirEmpty(Dir) == 501u,
          "empty page directory: one entry above 4 GiB at index 500 is reported as 501");
    Dir[500] = 0u;
    Dir[RKG_VID_MMU_DIR_ENTRIES - 1u] = 0x00000001u;
    Check(RkgVidMmuDirEmpty(Dir) == RKG_VID_MMU_DIR_ENTRIES,
          "empty page directory: the last entry (index 1023) is covered too");
    Dir[RKG_VID_MMU_DIR_ENTRIES - 1u] = 0u;
  }

  // 1. 三张步骤表的形状：打开分页一组 11 个子步、关闭分页一组 11 个子步，逐行对照 design.md 的表；
  //    两组只有组基址不同（0x700 与 0x740）
  Check(RkgVidMmuBase[0] == 0x700u && RkgVidMmuBase[1] == 0x740u,
        "groups: two register banks at window +0x700 and +0x740");
  RkgVidMmuOnTable(&RkgVidMmuBankVdec0, 0u, VID_MMU_DTE, T);
  VidMmuCheckTable("open group 0", VidMmuOnExp, RKG_VID_MMU_ON_STEPS, T, 0x700u, 0u, RKG_VID_SP_VDEC0);
  RkgVidMmuOnTable(&RkgVidMmuBankVdec0, 1u, VID_MMU_DTE, T);
  VidMmuCheckTable("open group 1", VidMmuOnExp, RKG_VID_MMU_ON_STEPS, T, 0x700u, 0x40u, RKG_VID_SP_VDEC0);
  Check(RkgVidMmuZapTable(&RkgVidMmuBankVdec0, 0u, 1u, T) == 1u && (uint32_t)T[0].Op == RKG_VID_SEQ_WRITE &&
        T[0].Off == 0x708u && T[0].Val == RKG_VID_MMU_CMD_ZAP && T[0].Mask == 0u,
        "zap TLB: one write of command 4, no poll");
  RkgVidMmuOffTable(&RkgVidMmuBankVdec0, 0u, T);
  VidMmuCheckTable("close group 0", VidMmuOffExp, RKG_VID_MMU_OFF_STEPS, T, 0x700u, 0u, RKG_VID_SP_VDEC0);
  RkgVidMmuOffTable(&RkgVidMmuBankVdec0, 1u, T);
  VidMmuCheckTable("close group 1", VidMmuOffExp, RKG_VID_MMU_OFF_STEPS, T, 0x700u, 0x40u, RKG_VID_SP_VDEC0);

  // 2. 打开两组的分页，起始是开发板读数（分页未打开、没有未处理的页错误）：第 2、3、9 步都跳过，
  //    每组 5 笔写——页目录地址、清 TLB、中断屏蔽、自动门控、打开分页
  VidMmuInit(&Sim);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK,
        "open: both groups succeed on the board's idle state");
  Check(Sim.NWr == 10u && Sim.Notify == 10u && Sim.Notify == VidJrnlVdec(&Sim),
        "open: ten writes, each preceded by the log-and-persist callback");
  Check(VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x71Cu, 0u) &&
        VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x724u, 0x80000003u) &&
        VidWrIs(&Sim, 4u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_ON),
        "open group 0: DTE_ADDR, zap, INT_MASK 0, AUTO_GATING with bit31, enable paging");
  Check(VidWrIs(&Sim, 5u, RKG_VID_SP_VDEC0, 0x740u, VID_MMU_DTE) &&
        VidWrIs(&Sim, 9u, RKG_VID_SP_VDEC0, 0x748u, RKG_VID_MMU_CMD_ON),
        "open group 1: group 0 runs first, then the same five writes at window +0x740");
  Check((Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u && (Sim.Vd[0x744u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        Sim.Vd[0x700u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) &&
        Sim.Vd[0x740u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) &&
        Sim.Vd[0x71Cu / 4u] == 0u &&
        (Sim.Vd[0x724u / 4u] & RKG_VID_MMU_GATE_B31) != 0u,
        "open: both groups end with paging enabled, the page directory's [31:4] in DTE_ADDR and interrupts masked");

  // 3. 进入时分页已打开：第 3、9 步的停顿命令生效，第 2 步仍跳过，每组 7 笔写
  VidMmuInit(&Sim);
  Sim.Vd[0x704u / 4u] = RKG_VID_MMU_ST_PAGING;
  Sim.Vd[0x744u / 4u] = RKG_VID_MMU_ST_PAGING;
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK && Sim.NWr == 14u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 6u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL) &&
        (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_STALL) == 0u,
        "open with paging already on: stall first and unstall last, seven writes per group");

  // 4. 进入时有未处理的页错误（开机固件留下的）：第 2 步先写命令 5，再等它清掉
  VidMmuInit(&Sim);
  Sim.Vd[0x704u / 4u] = RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT;
  Sim.Vd[0x744u / 4u] = RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT;
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK && Sim.NWr == 16u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_FLT_DONE) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_FAULT) == 0u,
        "open with a stale page fault: command 5 first, then the stall command");

  // 5. 每个命令轮询点的超时与重发（七处）：命令不生效时连写 4 次（1 次加 3 次重发）、每次轮询 10000 下，
  //    停在失败步并回报期望值与最后读数；打开第 2 步是例外，命令只写一次、只轮询一轮
  //    (1) 打开第 2 步（清未处理的页错误）：写命令 5 之后页错误位一直为 1，不重发
  VidMmuInit(&Sim);
  Sim.Vd[0x704u / 4u] = RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT;
  Sim.Vd[0x744u / 4u] = RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT;
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Group == 0u &&
        Run.Seq.Step == 2u && Run.Seq.Space == RKG_VID_SP_VDEC0 && Run.Seq.Off == 0x704u &&
        Run.Seq.Expect == 0u && Run.Seq.Last == (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT) &&
        Run.Seq.Polls == RKG_VID_SEQ_POLLS && Sim.NWr == 1u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_FLT_DONE),
        "open step 2: one command 5, 10000 polls, no resend, then the step fails");
  //    (2) 打开第 3 步（进停顿）：分页已打开，停顿位却永不为 1
  VidMmuInit(&Sim);
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, RKG_VID_MMU_ST_PAGING);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Group == 0u &&
        Run.Seq.Step == 3u && Run.Seq.Space == RKG_VID_SP_VDEC0 && Run.Seq.Off == 0x708u &&
        Run.Seq.Expect == RKG_VID_MMU_ST_STALL && Run.Seq.Last == RKG_VID_MMU_ST_PAGING &&
        Run.Seq.Polls == 4u * RKG_VID_SEQ_POLLS && Sim.NWr == 4u,
        "open step 3: four stall commands, 40000 polls, no rollback because group 0 failed");
  //    (3) 打开第 8 步（打开分页）：分页位永不为 1
  VidMmuInit(&Sim);
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, 0u);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Seq.Step == 8u &&
        Run.Seq.Expect == RKG_VID_MMU_ST_PAGING && Run.Seq.Last == 0u && Sim.NWr == 8u,
        "open step 8: address, zap, mask and auto-gating, then four enable commands");
  //    (4) 打开第 9 步（退出停顿）：停顿位一直为 1
  VidMmuInit(&Sim);
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Seq.Step == 9u &&
        Run.Seq.Expect == 0u && Run.Seq.Last == (RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL) && Sim.NWr == 10u,
        "open step 9: stall and enable pass, four unstall commands, then the step fails");
  //    (5) 关闭第 1 步（进停顿）：组 1 的停顿位永不为 1
  VidMmuInit(&Sim);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK,
        "close cases setup: open succeeds first");
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x744u, RKG_VID_MMU_ST_PAGING);
  Check(RkgVidMmuOffRun(&VidSimCb, &Sim, &Run) == RKG_VID_MMU_BROKEN && Run.Group == 1u && Run.Seq.Step == 1u &&
        Run.Seq.Polls == 4u * RKG_VID_SEQ_POLLS && Sim.NWr == 14u,
        "close step 1: group 1 first, four stall commands, 40000 polls, then broken");
  //    (6) 关闭第 2 步（关闭分页）：组 0 的分页位与停顿位一直为 1（组 1 先关掉）。停顿已生效，不再写命令 2
  VidMmuInit(&Sim);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK,
        "close step 2 setup: open succeeds first");
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_STALL);
  Check(RkgVidMmuOffRun(&VidSimCb, &Sim, &Run) == RKG_VID_MMU_BROKEN && Run.Group == 0u && Run.Seq.Step == 2u &&
        Run.Seq.Expect == 0u && Sim.NWr == 19u &&
        VidWrIs(&Sim, 15u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_OFF),
        "close step 2: group 1 closes, then group 0 (already stalled, no stall command) gets four disable commands");
  //    (7) 关闭第 5 步（退出停顿）：组 0 的 STATUS 一直是 0x04（停顿位卡在 1、分页没开）。分页没开时第 1、2 步的命令
  //        都不写，第 3、4 步照写，停顿已生效所以写命令 3，四次之后失败
  VidMmuInit(&Sim);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK,
        "close step 5 setup: open succeeds first");
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, RKG_VID_MMU_ST_STALL);
  Check(RkgVidMmuOffRun(&VidSimCb, &Sim, &Run) == RKG_VID_MMU_BROKEN && Run.Group == 0u && Run.Seq.Step == 5u &&
        Run.Seq.Last == RKG_VID_MMU_ST_STALL && Sim.NWr == 21u &&
        VidWrIs(&Sim, 15u, RKG_VID_SP_VDEC0, 0x71Cu, 0u) && VidWrIs(&Sim, 16u, RKG_VID_SP_VDEC0, 0x700u, 0u) &&
        VidWrIs(&Sim, 17u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL),
        "close step 5: group 0 with paging off skips the stall and disable commands, clears mask and address, then "
        "four unstall commands");

  // 6. 读回核对失败的三处：地址、自动门控、关闭分页的地址。第 4 步的注入落在页地址位 bit12 上：开发板实测硬件
  //    不保存低 4 位，落在 bit0 的注入不进入核对范围
  VidMmuInit(&Sim);
  Sim.CorruptWr = 1u;
  Sim.CorruptXor = 0x00001000u;
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Seq.Step == 4u &&
        Run.Seq.Off == 0x700u && Run.Seq.Expect == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) &&
        Run.Seq.Last == 0x80001000u && Run.Seq.Polls == 1u && Sim.NWr == 1u,
        "open step 4: DTE_ADDR reads back the address with bit12 flipped (0x80001000) and the step fails");
  VidMmuInit(&Sim);
  Sim.CorruptWr = 4u;
  Sim.CorruptXor = RKG_VID_MMU_GATE_B31;
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Seq.Step == 7u &&
        Run.Seq.Off == 0x724u && Run.Seq.Expect == RKG_VID_MMU_GATE_B31 && Run.Seq.Last == 0x00000003u &&
        Sim.NWr == 4u,
        "open step 7: AUTO_GATING reads back 0x00000003 without bit31, then the step fails");
  VidMmuInit(&Sim);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK,
        "close address case setup: open succeeds first");
  Sim.CorruptWr = 14u;                       // 打开两组的 10 笔之后，关闭组 1 的第 4 笔
  Sim.CorruptXor = 0x00001000u;              // 写 0 之后寄存器里多出 bit12，低 4 位的注入会被硬件丢弃
  Check(RkgVidMmuOffRun(&VidSimCb, &Sim, &Run) == RKG_VID_MMU_BROKEN && Run.Group == 1u && Run.Seq.Step == 4u &&
        Run.Seq.Off == 0x740u && Run.Seq.Expect == 0u && Run.Seq.Last == 0x00001000u && Sim.NWr == 14u,
        "close step 4: DTE_ADDR reads back 0x00001000 instead of 0");

  // 7. 故障解码：开发板读数与设想的页错误、总线读错误
  RkgVidMmuFault(0u, 0x00000018u, 0u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_NONE && F.Write == 0u && F.Iova == 0u && F.Clear == 0u,
        "fault: the board's idle reading (INT_STATUS 0, STATUS 0x00000018) is no fault");
  RkgVidMmuFault(RKG_VID_MMU_INT_PAGE, 0x00000038u, 0x12345000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_PAGE && F.Write == 1u && F.Iova == 0x12345000u &&
        F.Clear == RKG_VID_MMU_INT_PAGE,
        "fault: page fault with STATUS bit5 set is a write at IOVA 0x12345000");
  RkgVidMmuFault(RKG_VID_MMU_INT_PAGE, 0x00000018u, 0x00007000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_PAGE && F.Write == 0u && F.Iova == 0x00007000u,
        "fault: page fault without STATUS bit5 is a read at IOVA 0x00007000");
  RkgVidMmuFault(RKG_VID_MMU_INT_BUS, 0x00000018u, 0x0000A000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_BUS && F.Write == 0u && F.Iova == 0x0000A000u &&
        F.Clear == RKG_VID_MMU_INT_BUS,
        "fault: bus read error at IOVA 0x0000A000, always a read");
  RkgVidMmuFault(RKG_VID_MMU_INT_BOTH, 0x00000018u, 0x0000B000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_BOTH && F.Clear == RKG_VID_MMU_INT_BOTH,
        "fault: both bits set, both written back to INT_CLEAR");
  RkgVidMmuFault(0x00000004u, 0x00000018u, 0u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_NONE && F.Clear == 0x00000004u,
        "fault: a bit outside the two is neither page nor bus, and INT_CLEAR takes the raw reading");

  // 8. 打开失败之后关掉已打开的那一组：组 1 打开失败（分页位永不为 1），组 0 已打开，按关闭分页倒序关掉
  VidMmuInit(&Sim);
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x744u, 0u);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_ROLLED && Run.Group == 1u &&
        Run.Seq.Step == 8u,
        "open: group 1 fails at step 8, the opened group 0 is closed and the result is rolled back");
  Check(Sim.NWr == 18u && VidWrIs(&Sim, 13u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 17u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL),
        "open rollback: the five close writes of group 0 follow the failed group 1");

  // 9. 开发板实测的两张空页目录：物理地址经 RkgVidMmuEnt 编码成写进 DTE_ADDR 的值；打开分页通过，两组的读数
  //    等于编码去掉低 4 位（硬件不保存低 4 位，编码写在 bit0 的有效位无法读出，第 4 步仅核对 [31:4]）
  Check(RkgVidMmuEnt(VID_MMU_DTE_PA_PB1, RKG_VID_MMU_ENT_VALID) == VID_MMU_DTE_PB1 &&
        RkgVidMmuEnt(VID_MMU_DTE_PA_PB2, RKG_VID_MMU_ENT_VALID) == VID_MMU_DTE_PB2,
        "board directory: 0x4_4BF1_D000 encodes to 0x4BF1D401, 0x1_08E6_7000 encodes to 0x08E67101 (board readings)");
  Check(RkgVidMmuEntPa(VID_MMU_DTE_RD_PB1) == VID_MMU_DTE_PA_PB1 &&
        RkgVidMmuEntPa(VID_MMU_DTE_RD_PB2) == VID_MMU_DTE_PA_PB2,
        "board directory: the read-back values 0x4BF1D400 and 0x08E67100 decode back to the physical addresses");

  VidMmuInit(&Sim);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE_PB1, &Run) == RKG_VID_MMU_OK,
        "open 0x4_4BF1_D000: step 4 passes although DTE_ADDR reads back 0x4BF1D400 instead of 0x4BF1D401");
  Check(VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE_PB1) &&
        VidWrIs(&Sim, 5u, RKG_VID_SP_VDEC0, 0x740u, VID_MMU_DTE_PB1) &&
        Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_PB1 && Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_PB1 &&
        (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Sim.Vd[0x744u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u,
        "open 0x4_4BF1_D000: both groups are written with 0x4BF1D401 and read back 0x4BF1D400, paging open");

  VidMmuInit(&Sim);
  Check(RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE_PB2, &Run) == RKG_VID_MMU_OK,
        "open 0x1_08E6_7000: step 4 passes although DTE_ADDR reads back 0x08E67100 instead of 0x08E67101");
  Check(VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE_PB2) &&
        VidWrIs(&Sim, 5u, RKG_VID_SP_VDEC0, 0x740u, VID_MMU_DTE_PB2) &&
        Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_PB2 && Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_PB2 &&
        (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Sim.Vd[0x744u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u,
        "open 0x1_08E6_7000: both groups are written with 0x08E67101 and read back 0x08E67100, paging open");

  TestVidMmuSwitch();
  TestVidMmuBankGroups();
  TestVidMmuOffSkip();
}

// 作业开始时切换页目录（design.md"切换页目录"）：步骤表、开发板起始状态下的写序列、分页没打开、残留页错误、
//   停顿超时、读回不一致与重试，以及读回比较函数 RkgVidMmuDteSame。起始状态取开发板第一个作业的读数：两组 STATUS
//   0x19、DTE_ADDR 是开机硬复位写进去的空页目录（读回 0x0C85B100），本作业的目录是 0x1_4E8C_C000。
//   模拟器的 DteGate 表示"分页打开、不在停顿中时写 DTE_ADDR 不生效"：这是设想的硬件行为（资料里没有写明它在这种状态
//   下的行为），用来说明切换的顺序不依赖这一点——停顿中写入时它与真实硬件的哪一种行为都一致
static void
TestVidMmuSwitch (void)
{
  VID_SIM            Sim;
  RKG_VID_SEQ_STEP   T[RKG_VID_MMU_SW_STEPS];
  RKG_VID_MMU_SW_RUN Sw;
  uint32_t           G;

  // 10. 板上读数的编码：job 17 的目录、开机的空页目录、数据区第一页的页表项（GPU 页表 pt_walk 的物理地址
  //     0x1_5264_1000，影子置有效、可读、可写）
  Check(RkgVidMmuEnt(VID_MMU_DTE_PA_J17, RKG_VID_MMU_ENT_VALID) == VID_MMU_DTE_J17 &&
        RkgVidMmuEnt(VID_MMU_DTE_PA_BOOT, RKG_VID_MMU_ENT_VALID) == VID_MMU_DTE_BOOT,
        "board directories: 0x1_4E8C_C000 -> 0x4E8CC101 (job 17), 0x1_0C85_B000 -> 0x0C85B101 (boot hard reset)");
  Check(RkgVidMmuEnt(0x152641000ull, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE) ==
        0x52641107u && RkgVidMmuEntPa(0x52641107u) == 0x152641000ull,
        "board page: 0x1_5264_1000 (pt_walk of va 0x10200000) -> page table entry 0x52641107 ([35:32] 1 in [11:8], "
        "valid, read, write) and back");

  // 11. 读回比较：只比 [31:4]。开发板的三对读数一致；开机空页目录与本作业目录不一致；页地址差一位不一致
  Check(RkgVidMmuDteSame(VID_MMU_DTE_J17, VID_MMU_DTE_RD_J17) == 1u &&
        RkgVidMmuDteSame(VID_MMU_DTE_PB1, VID_MMU_DTE_RD_PB1) == 1u &&
        RkgVidMmuDteSame(VID_MMU_DTE_PB2, VID_MMU_DTE_RD_PB2) == 1u,
        "dte compare: written 0x4E8CC101 / 0x4BF1D401 / 0x08E67101 match the read-backs 0x4E8CC100 / 0x4BF1D400 / "
        "0x08E67100 (bit0..bit3 are not kept)");
  Check(RkgVidMmuDteSame(VID_MMU_DTE_J17, VID_MMU_DTE_RD_BOOT) == 0u &&
        RkgVidMmuDteSame(VID_MMU_DTE_J17, 0x4E8CD100u) == 0u && RkgVidMmuDteSame(VID_MMU_DTE_J17, 0u) == 0u,
        "dte compare: the boot empty directory 0x0C85B100, a one-bit page difference 0x4E8CD100 and 0 do not match");

  // 12. 表的形状：两组各 10 个子步，逐行对照 design.md 的表
  RkgVidMmuSwitchTable(&RkgVidMmuBankVdec0, 0u, VID_MMU_DTE_J17, T);
  VidMmuCheckTable("switch group 0", VidMmuSwExp, RKG_VID_MMU_SW_STEPS, T, 0x700u, 0u, RKG_VID_SP_VDEC0);
  RkgVidMmuSwitchTable(&RkgVidMmuBankVdec0, 1u, VID_MMU_DTE_J17, T);
  VidMmuCheckTable("switch group 1", VidMmuSwExp, RKG_VID_MMU_SW_STEPS, T, 0x700u, 0x40u, RKG_VID_SP_VDEC0);
  Check(strcmp(RkgVidMmuSwitchStepName(3u), "enter stall") == 0 &&
        strcmp(RkgVidMmuSwitchStepName(4u), "DTE_ADDR read-back") == 0 && strcmp(RkgVidMmuSwitchStepName(0u), "?") == 0 &&
        strcmp(RkgVidMmuSwitchStepName(8u), "?") == 0,
        "switch step names: 3 enter stall, 4 DTE_ADDR read-back, out of range '?'");

  // 13. 开发板起始状态：每组 4 笔写——停顿、地址、清 TLB、退出停顿，先组 0 后组 1；结束时两组都是本作业的目录、
  //     分页打开、不在停顿中
  VidMmuInit(&Sim);
  Sim.DteGate = 1u;
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    Sim.Vd[(RkgVidMmuBase[G] + RKG_VID_MMU_STATUS) / 4u] = VID_MMU_ST_JOB;
    Sim.Vd[(RkgVidMmuBase[G] + RKG_VID_MMU_DTE_ADDR) / 4u] = VID_MMU_DTE_RD_BOOT;
  }
  Check(RkgVidMmuSwitchRun(&VidSimCb, &Sim, VID_MMU_DTE_J17, &Sw) == 1u && Sw.PagingOff == 0u && Sw.FaultAck == 0u &&
        Sim.NWr == 8u && Sim.Notify == 8u && Sim.DteDropped == 0u,
        "switch from the board state (STATUS 0x19, DTE_ADDR 0x0C85B100): both groups succeed with 8 writes, each "
        "preceded by the write callback, and no DTE_ADDR write is dropped");
  Check(VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE_J17) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL) &&
        VidWrIs(&Sim, 4u, RKG_VID_SP_VDEC0, 0x748u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 5u, RKG_VID_SP_VDEC0, 0x740u, VID_MMU_DTE_J17) &&
        VidWrIs(&Sim, 6u, RKG_VID_SP_VDEC0, 0x748u, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, 7u, RKG_VID_SP_VDEC0, 0x748u, RKG_VID_MMU_CMD_UNSTALL),
        "switch order per group: stall (cmd 2), DTE_ADDR <- 0x4E8CC101, zap (cmd 4), unstall (cmd 3)");
  Check(Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_J17 && Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_J17 &&
        Sim.Vd[0x704u / 4u] == VID_MMU_ST_JOB && Sim.Vd[0x744u / 4u] == VID_MMU_ST_JOB,
        "after the switch: both DTE_ADDR read 0x4E8CC100, both STATUS back to 0x19 (paging on, not stalled)");

  // 14. 对照：分页打开、不停顿直接写地址的写法在 DteGate 下不生效，读回仍是开机的空页目录，比较函数判不一致。
  //     作业开始的读回核对正是为这种情况设的：不一致时不写启动位
  VidMmuInit(&Sim);
  Sim.DteGate = 1u;
  Sim.Vd[0x704u / 4u] = VID_MMU_ST_JOB;
  Sim.Vd[0x700u / 4u] = VID_MMU_DTE_RD_BOOT;
  VidSimWr(&Sim, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE_J17);
  Check(Sim.DteDropped == 1u && Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_BOOT &&
        RkgVidMmuDteSame(VID_MMU_DTE_J17, Sim.Vd[0x700u / 4u]) == 0u,
        "contrast: writing DTE_ADDR with paging on and no stall is dropped under DteGate, the read-back stays "
        "0x0C85B100 and the compare reports a mismatch");

  // 15. 进入时分页没打开（上电链与复位之后不应出现）：不进停顿，写地址、清 TLB 之后打开分页，每组 3 笔
  VidMmuInit(&Sim);
  Sim.DteGate = 1u;
  Check(RkgVidMmuSwitchRun(&VidSimCb, &Sim, VID_MMU_DTE_J17, &Sw) == 1u && Sw.PagingOff == 3u && Sw.FaultAck == 0u &&
        Sim.NWr == 6u && VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE_J17) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_ON) &&
        (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u && (Sim.Vd[0x744u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_J17,
        "switch with paging off (STATUS 0x18): address, zap, enable paging per group, PagingOff mask 0x3");

  // 16. 进入时有未处理的页错误：先写命令 5，再停顿，每组 5 笔
  VidMmuInit(&Sim);
  Sim.Vd[0x704u / 4u] = VID_MMU_ST_JOB | RKG_VID_MMU_ST_FAULT;
  Sim.Vd[0x744u / 4u] = VID_MMU_ST_JOB | RKG_VID_MMU_ST_FAULT;
  Check(RkgVidMmuSwitchRun(&VidSimCb, &Sim, VID_MMU_DTE_J17, &Sw) == 1u && Sw.FaultAck == 3u && Sw.PagingOff == 0u &&
        Sim.NWr == 10u && VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_FLT_DONE) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        (Sim.Vd[0x704u / 4u] & (RKG_VID_MMU_ST_FAULT | RKG_VID_MMU_ST_STALL)) == 0u,
        "switch with a pending page fault (STATUS 0x1b): command 5 first, then stall, FaultAck mask 0x3");

  // 17. 停顿超时：分页打开、停顿位永不为 1。停在组 0 第 3 步，4 次命令、40000 次轮询，地址一笔都不写
  VidMmuInit(&Sim);
  Sim.Vd[0x700u / 4u] = VID_MMU_DTE_RD_BOOT;
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x704u, VID_MMU_ST_JOB);
  Check(RkgVidMmuSwitchRun(&VidSimCb, &Sim, VID_MMU_DTE_J17, &Sw) == 0u && Sw.Group == 0u && Sw.Seq.Step == 3u &&
        Sw.Seq.Off == 0x708u && Sw.Seq.Expect == RKG_VID_MMU_ST_STALL && Sw.Seq.Last == VID_MMU_ST_JOB &&
        Sw.Seq.Polls == 4u * RKG_VID_SEQ_POLLS && Sim.NWr == 4u && Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_BOOT,
        "switch, stall timeout: group 0 step 3 fails after four stall commands, DTE_ADDR is not written");

  // 18. 读回不一致：组 0 的地址写（第 2 笔）落到寄存器里多一位 bit12。停在组 0 第 4 步，期望 0x4E8CC100、
  //     最后读数 0x4E8CD100；组 0 留在停顿中，组 1 一笔都不写
  VidMmuInit(&Sim);
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    Sim.Vd[(RkgVidMmuBase[G] + RKG_VID_MMU_STATUS) / 4u] = VID_MMU_ST_JOB;
    Sim.Vd[(RkgVidMmuBase[G] + RKG_VID_MMU_DTE_ADDR) / 4u] = VID_MMU_DTE_RD_BOOT;
  }
  Sim.CorruptWr = 2u;
  Sim.CorruptXor = 0x00001000u;
  Check(RkgVidMmuSwitchRun(&VidSimCb, &Sim, VID_MMU_DTE_J17, &Sw) == 0u && Sw.Group == 0u && Sw.Seq.Step == 4u &&
        Sw.Seq.Off == 0x700u && Sw.Seq.Expect == VID_MMU_DTE_RD_J17 && Sw.Seq.Last == 0x4E8CD100u &&
        Sw.Seq.Polls == 1u && Sim.NWr == 2u && (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_STALL) != 0u &&
        Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_BOOT,
        "switch, read-back mismatch: group 0 step 4 expects 0x4E8CC100 and reads 0x4E8CD100; group 0 stays stalled, "
        "group 1 is not touched (the start bit is not written)");
  //     下一个作业从头再切换一次：组 0 已在停顿中，第 3 步的停顿命令立即通过，两组都换到目录，组 0 退出停顿
  Sim.CorruptWr = 0u;
  Sim.NWr = 0u;
  Check(RkgVidMmuSwitchRun(&VidSimCb, &Sim, VID_MMU_DTE_J17, &Sw) == 1u && Sim.NWr == 8u &&
        Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_J17 && Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_J17 &&
        (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_STALL) == 0u,
        "switch retry by the next job: the stalled group passes step 3 at once and both groups end on the directory");
  //     组 1 的读回不一致（第 6 笔）：组 0 已经换好，停在组 1 第 4 步
  VidMmuInit(&Sim);
  Sim.Vd[0x704u / 4u] = VID_MMU_ST_JOB;
  Sim.Vd[0x744u / 4u] = VID_MMU_ST_JOB;
  Sim.CorruptWr = 6u;
  Sim.CorruptXor = 0x00001000u;
  Check(RkgVidMmuSwitchRun(&VidSimCb, &Sim, VID_MMU_DTE_J17, &Sw) == 0u && Sw.Group == 1u && Sw.Seq.Step == 4u &&
        Sw.Seq.Off == 0x740u && Sw.Seq.Last == 0x4E8CD100u && Sim.NWr == 6u &&
        Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_J17,
        "switch, group 1 read-back mismatch: group 0 is already switched, the run stops at group 1 step 4");

  // 19. 组基址与寄存器组是入参：vdec0 的一份是窗口 +0x700、+0x740 与 RKG_VID_SP_VDEC0，编码核的一份是它的 IOMMU
  //     组窗口 +0x00、+0x40 与 RKG_VID_SP_VENC_MMU。三张表按编码核的基址建出来只差基址与寄存器组，逐行与 design.md
  //     的表相同（表本身对两组、两个单元是同一份）。19～21 用独立的表缓冲（最大一张是打开分页的 11 行）与打开、
  //     关闭的结果结构，不复用上面切换页目录的两者
  {
    RKG_VID_SEQ_STEP T2[RKG_VID_MMU_ON_STEPS];
    RKG_VID_MMU_RUN  Run2;

    Check(RkgVidMmuBankVdec0.Base == RkgVidMmuBase && RkgVidMmuBankVdec0.Space == RKG_VID_SP_VDEC0,
          "vdec0 bank: RkgVidMmuBase (+0x700, +0x740) with the vdec0 register space");
    Check(RkgVidVencMmuBase[0] == 0x000u && RkgVidVencMmuBase[1] == 0x040u &&
          RkgVidVencMmuBank.Base == RkgVidVencMmuBase && RkgVidVencMmuBank.Space == RKG_VID_SP_VENC_MMU,
          "encoder bank: iommu group window +0x00 / +0x40 with the encoder iommu register space");
    RkgVidMmuOnTable(&RkgVidVencMmuBank, 0u, VID_MMU_DTE, T2);
    VidMmuCheckTable("venc open group 0", VidMmuOnExp, RKG_VID_MMU_ON_STEPS, T2, 0x000u, 0u, RKG_VID_SP_VENC_MMU);
    RkgVidMmuOnTable(&RkgVidVencMmuBank, 1u, VID_MMU_DTE, T2);
    VidMmuCheckTable("venc open group 1", VidMmuOnExp, RKG_VID_MMU_ON_STEPS, T2, 0x000u, 0x40u, RKG_VID_SP_VENC_MMU);
    RkgVidMmuOffTable(&RkgVidVencMmuBank, 0u, T2);
    VidMmuCheckTable("venc close group 0", VidMmuOffExp, RKG_VID_MMU_OFF_STEPS, T2, 0x000u, 0u, RKG_VID_SP_VENC_MMU);
    RkgVidMmuOffTable(&RkgVidVencMmuBank, 1u, T2);
    VidMmuCheckTable("venc close group 1", VidMmuOffExp, RKG_VID_MMU_OFF_STEPS, T2, 0x000u, 0x40u, RKG_VID_SP_VENC_MMU);
    RkgVidMmuSwitchTable(&RkgVidVencMmuBank, 0u, VID_MMU_DTE_J17, T2);
    VidMmuCheckTable("venc switch group 0", VidMmuSwExp, RKG_VID_MMU_SW_STEPS, T2, 0x000u, 0u, RKG_VID_SP_VENC_MMU);
    RkgVidMmuSwitchTable(&RkgVidVencMmuBank, 1u, VID_MMU_DTE_J17, T2);
    VidMmuCheckTable("venc switch group 1", VidMmuSwExp, RKG_VID_MMU_SW_STEPS, T2, 0x000u, 0x40u, RKG_VID_SP_VENC_MMU);
    Check(RkgVidMmuZapTable(&RkgVidVencMmuBank, 1u, 5u, T2) == 1u && T2[0].Off == 0x048u &&
          T2[0].Val == RKG_VID_MMU_CMD_ZAP && T2[0].Space == RKG_VID_SP_VENC_MMU,
          "venc zap TLB: command 4 at group 1 +0x48 in the encoder iommu space");

    // 20. 编码核的两组按同一份表执行：打开先组 0 后组 1，写落在组窗口的 +0x00 与 +0x40 起，每组 5 笔（起始是分页
    //     未打开、没有页错误——状态位与 vdec0 同一套，STATUS 取开发板读数 0x00000018）
    memset(&Sim, 0, sizeof(Sim));
    Sim.VecMmu[0x004u / 4u] = 0x00000018u;
    Sim.VecMmu[0x044u / 4u] = 0x00000018u;
    Sim.VecMmu[0x024u / 4u] = 0x80000003u;
    Sim.VecMmu[0x064u / 4u] = 0x80000003u;
    Check(RkgVidMmuOnRunBank(&VidSimCb, &Sim, &RkgVidVencMmuBank, VID_MMU_DTE, &Run2) == RKG_VID_MMU_OK &&
          Sim.NWr == 10u,
          "venc open: both groups succeed on the board's idle status 0x18, ten writes");
    Check(VidWrIs(&Sim, 0u, RKG_VID_SP_VENC_MMU, 0x000u, VID_MMU_DTE) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_VENC_MMU, 0x008u, RKG_VID_MMU_CMD_ZAP) &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_VENC_MMU, 0x01Cu, 0u) &&
          VidWrIs(&Sim, 3u, RKG_VID_SP_VENC_MMU, 0x024u, 0x80000003u) &&
          VidWrIs(&Sim, 4u, RKG_VID_SP_VENC_MMU, 0x008u, RKG_VID_MMU_CMD_ON),
          "venc open group 0: dte at +0x00, zap at +0x08, int mask 0, auto gating, enable paging");
    Check(VidWrIs(&Sim, 5u, RKG_VID_SP_VENC_MMU, 0x040u, VID_MMU_DTE) &&
          VidWrIs(&Sim, 9u, RKG_VID_SP_VENC_MMU, 0x048u, RKG_VID_MMU_CMD_ON),
          "venc open group 1: the same five writes at +0x40");
    Check((Sim.VecMmu[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
          (Sim.VecMmu[0x044u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
          Sim.VecMmu[0x000u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) &&
          Sim.VecMmu[0x040u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK),
          "venc open: both groups end with paging on and the page directory's [31:4] in dte_addr");
    Check(RkgVidMmuOffRunBank(&VidSimCb, &Sim, &RkgVidVencMmuBank, &Run2) == RKG_VID_MMU_OK && Sim.NWr == 20u,
          "venc close: both groups close, five writes each");
    Check(VidWrIs(&Sim, 10u, RKG_VID_SP_VENC_MMU, 0x048u, RKG_VID_MMU_CMD_STALL) &&
          VidWrIs(&Sim, 19u, RKG_VID_SP_VENC_MMU, 0x008u, RKG_VID_MMU_CMD_UNSTALL) &&
          (Sim.VecMmu[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u &&
          (Sim.VecMmu[0x044u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u,
          "venc close: group 1 first, group 0 last, paging off on both groups");

    // 21. 不带 Bank 的三个入口用 RkgVidMmuBankVdec0（vdec0 的三个调用点不传基址）：与显式传这一份的写序列逐笔相同
    {
      VID_SIM Sim2;
      uint32_t I;
      int Same;

      VidMmuInit(&Sim);
      VidMmuInit(&Sim2);
      Same = (RkgVidMmuOnRun(&VidSimCb, &Sim, VID_MMU_DTE, &Run2) == RKG_VID_MMU_OK &&
              RkgVidMmuOnRunBank(&VidSimCb, &Sim2, &RkgVidMmuBankVdec0, VID_MMU_DTE, &Run2) == RKG_VID_MMU_OK &&
              Sim.NWr == Sim2.NWr) ? 1 : 0;
      for (I = 0u; Same != 0 && I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
        if (!VidWrIs(&Sim2, I, Sim.J[I].Space, Sim.J[I].Off, Sim.J[I].Val)) {
          Same = 0;
        }
      }
      Check(Same != 0, "vdec0 open: the plain entry writes the same sequence as RkgVidMmuBankVdec0");
    }
  }

  // 22. 探测模式 2 的前两段（RkgVidVencMode2Run）：先软复位（6 笔写、一次 5 µs 延时），再用设备级空页目录打开该
  //     核的两组分页（10 笔写）。起始状态取开发板的两组 STATUS 0x00000018 与 AUTO_GATING 0x80000003。两段都
  //     完成时 Stage 为 OK、Code 为 RKG_VID_MMU_OK、Cru 为 0，0x014 回到 0，两组分页已打开、DTE_ADDR 的 [31:4]
  //     是这张空页目录
  {
    RKG_VID_VENC_SNAP BIn;
    RKG_VID_VENC_M2   M2;
    VID_SIM           S2;

    VidVencBoardIn(&BIn);
    VidVencSimInit(&S2, &BIn);
    S2.VecMmu[0x004u / 4u] = 0x00000018u;
    S2.VecMmu[0x044u / 4u] = 0x00000018u;
    S2.VecMmu[0x024u / 4u] = 0x80000003u;
    S2.VecMmu[0x064u / 4u] = 0x80000003u;
    memset(&M2, 0xFF, sizeof(M2));
    Check(RkgVidVencMode2Run(0u, VID_MMU_DTE, &VidSimCb, &S2, &M2) == 1u && M2.Stage == RKG_VID_VENC_M2_OK &&
          M2.Code == RKG_VID_MMU_OK && M2.Cru == 0u && S2.NWr == 16u && S2.Delay5 == 1u,
          "venc mode 2: soft reset (6 writes) then both iommu groups (10 writes), stage ok, code ok");
    Check(VidWrIs(&S2, 0u, RKG_VID_SP_VENC, 0x024u, 0x000003FFu) &&
          VidWrIs(&S2, 1u, RKG_VID_SP_VENC, 0x014u, 0x00000001u) &&
          VidWrIs(&S2, 2u, RKG_VID_SP_VENC, 0x014u, 0x00000002u) &&
          VidWrIs(&S2, 3u, RKG_VID_SP_VENC, 0x014u, 0x00000000u) &&
          VidWrIs(&S2, 4u, RKG_VID_SP_VENC, 0x028u, 0xFFFFFFFFu) &&
          VidWrIs(&S2, 5u, RKG_VID_SP_VENC, 0x02Cu, 0x00000000u) &&
          VidWrIs(&S2, 6u, RKG_VID_SP_VENC_MMU, 0x000u, VID_MMU_DTE) &&
          VidWrIs(&S2, 15u, RKG_VID_SP_VENC_MMU, 0x048u, RKG_VID_MMU_CMD_ON),
          "venc mode 2: the six reset writes come first, then group 0 and group 1 of the iommu");
    Check((S2.VecMmu[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
          (S2.VecMmu[0x044u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
          S2.VecMmu[0x000u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) &&
          S2.VecMmu[0x040u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) && S2.Vec[0x014u / 4u] == 0u,
          "venc mode 2: both groups end with paging on and the same empty page directory, 0x014 back to 0");

    // 23. [board] 开发板实测：模式 2 在 stage 7 (reset) step 3 失败，0x02C 恒为 0x00000000。软复位超时不算失败：
    //     软复位 6 笔照写，接着做该核的 CRU 复位（核 0 写 SOFTRST_CON(47)、核 1 写 SOFTRST_CON(48)，各拉住与撤销两笔），
    //     再打开两组分页，两段都完成；Soft 留第 3 步的读数（原因行用）
    {
      uint32_t Core;

      for (Core = 0u; Core < 2u; Core++) {
        uint32_t RstOff = (Core != 0u) ? RKG_VID_CRU_RST48 : RKG_VID_CRU_RST47;

        VidVencSimInit(&S2, &BIn);
        S2.VecMmu[0x004u / 4u] = 0x00000018u;
        S2.VecMmu[0x044u / 4u] = 0x00000018u;
        S2.VecMmu[0x024u / 4u] = 0x80000003u;
        S2.VecMmu[0x064u / 4u] = 0x80000003u;
        VidSimFreeze(&S2, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000000u);
        memset(&M2, 0, sizeof(M2));
        Check(RkgVidVencMode2Run(Core, VID_MMU_DTE, &VidSimCb, &S2, &M2) == 1u && M2.Stage == RKG_VID_VENC_M2_OK &&
              M2.Cru == 1u && M2.Soft.Step == 3u && M2.Soft.Off == RKG_VID_VENC_CORE_STATUS && M2.Soft.Last == 0u &&
              M2.Soft.Polls == RKG_VID_VENC_RST_POLLS && S2.NWr == 18u && S2.Delay5 == 2u,
              "[board] venc%u mode 2, 0x02c stays 0: soft reset times out, cru reset follows, paging opens (%u writes)",
              Core, S2.NWr);
        Check(VidWrIs(&S2, 5u, RKG_VID_SP_VENC, 0x02Cu, 0x00000000u) &&
              VidWrIs(&S2, 6u, RKG_VID_SP_CRU, RstOff, 0x00700070u) &&
              VidWrIs(&S2, 7u, RKG_VID_SP_CRU, RstOff, 0x00700000u) &&
              VidWrIs(&S2, 8u, RKG_VID_SP_VENC_MMU, 0x000u, VID_MMU_DTE) && S2.Cru[RstOff / 4u] == 0u,
              "venc%u mode 2 timeout: the six soft reset writes, then the core's own A/H/CORE lines, then the iommu",
              Core);
      }
    }
    // 23a. CRU 复位表失败（拉住那一笔读回不符）：停在 RESET 段，失败点是 CRU 表第 1 步，补写撤销，两组分页一笔不写
    VidVencSimInit(&S2, &BIn);
    VidSimFreeze(&S2, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000000u);
    S2.CorruptWr = 7u;              // 软复位六笔之后的第 7 笔：拉住
    S2.CorruptXor = 0x00000070u;
    memset(&M2, 0, sizeof(M2));
    Check(RkgVidVencMode2Run(0u, VID_MMU_DTE, &VidSimCb, &S2, &M2) == 0u && M2.Stage == RKG_VID_VENC_M2_RESET &&
          M2.Cru == 1u && M2.Seq.Step == 1u && M2.Seq.Space == RKG_VID_SP_CRU && M2.Seq.Off == RKG_VID_CRU_RST47 &&
          S2.NWr == 8u && S2.VecMmu[0x000u / 4u] == 0u && S2.Cru[RKG_VID_CRU_RST47 / 4u] == 0u,
          "venc mode 2, cru reset hold fails: stops in stage 1 at cru step 1, released again, iommu not touched");

    // 24. 第二段失败、回退成功：组 1 的打开等不到分页位（STATUS 冻结在 0x18），组 0 按"关闭分页"关掉，Code 为
    //     ROLLED；回退也失败（翻转回退第 3 笔写的 bit0——组 0 的 INT_MASK ← 0 读回为 1）时 Code 为 BROKEN，
    //     RollGroup 与 Roll 指出关不掉的那一组与失败步
    VidVencSimInit(&S2, &BIn);
    S2.VecMmu[0x004u / 4u] = 0x00000018u;
    S2.VecMmu[0x024u / 4u] = 0x80000003u;
    VidSimFreeze(&S2, RKG_VID_SP_VENC_MMU, 0x044u, 0x00000018u);
    memset(&M2, 0, sizeof(M2));
    Check(RkgVidVencMode2Run(0u, VID_MMU_DTE, &VidSimCb, &S2, &M2) == 0u && M2.Stage == RKG_VID_VENC_M2_MMU &&
          M2.Code == RKG_VID_MMU_ROLLED && M2.Mmu.Group == 1u && M2.Mmu.Seq.Step == 8u &&
          M2.Mmu.Seq.Expect == RKG_VID_MMU_ST_PAGING && (S2.VecMmu[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u,
          "venc mode 2, group 1 open timeout: stage 2, code rolled, group 0 is closed again");
    VidVencSimInit(&S2, &BIn);
    S2.VecMmu[0x004u / 4u] = 0x00000018u;
    S2.VecMmu[0x024u / 4u] = 0x80000003u;
    VidSimFreeze(&S2, RKG_VID_SP_VENC_MMU, 0x044u, 0x00000018u);
    S2.CorruptWr = 22u;      // 软复位 6 笔 + 组 0 的 5 笔 + 组 1 的 8 笔（命令重发共 4 笔）= 19 笔，回退的前三笔是
    S2.CorruptXor = 0x00000001u;   // 停顿、关闭分页、INT_MASK ← 0；翻转第 22 笔的 bit0 使第 3 步的读回核对失败
    memset(&M2, 0, sizeof(M2));
    Check(RkgVidVencMode2Run(0u, VID_MMU_DTE, &VidSimCb, &S2, &M2) == 0u && M2.Stage == RKG_VID_VENC_M2_MMU &&
          M2.Code == RKG_VID_MMU_BROKEN && M2.Mmu.Group == 1u && M2.Mmu.RollGroup == 0u &&
          M2.Mmu.Roll.Step == 3u && M2.Mmu.Roll.Off == 0x01Cu,
          "venc mode 2, rollback fails too: code broken, group 0 cannot be closed and the failure is step 3 of its close");
  }
}

// =====================================================================================================================
// VID-PLAT-RST（复位）：软复位的 5 步、硬复位的 4 步、硬复位之后重新打开分页的组合（header-only video_calc.h；
//   video_hw.c 的复位入口 RkgVidReset 与探测入口用同一份表，经 RkgVidSeqRun 执行）。模拟寄存器用 VID-MMU-RKMMU
//   的 VID_SIM：
//   vdec0 窗口直存（两组的 DTE_ADDR 0x700、0x740 仅保存写入值的 [31:4]，开发板实测），写 function 段的 0x2C 带
//   bit20 时把 0x380 的 bit9（软复位就绪）置 1；CRU 只存低 16 位
//   （高 16 位是写使能，读回为 0）。
//   真实输入取开发板读数（docs\video\platform\power-clock\testing.md 的验证记录，另见
//   docs\video\platform\reset\platform.md 的"开发板读数"）：SOFTRST_CON(40) 在 Windows 冷启动、运行中与 Linux
//   空闲时都是 0（没有复位线保持）；两组 STATUS 0x00000018、AUTO_GATING 0x80000003；产品号 0x53813F05。
//   0x380 的读数没有资料（platform.md 末条），软复位用例按设想的残留中断位 1 输入。
// =====================================================================================================================

// 步骤表一行逐项核对：步号、操作、寄存器组、偏移、写值（或轮询的目标位）、判定掩码与期望值；RdOff 必须为 0
static void
VidRstRow (const char *What, const RKG_VID_SEQ_STEP *S, uint32_t Space, uint32_t No, uint32_t Op, uint32_t Off,
           uint32_t Val, uint32_t Mask, uint32_t Expect)
{
  Check((uint32_t)S->No == No && (uint32_t)S->Op == Op && (uint32_t)S->Space == Space && S->IfRec0 == 0u &&
        S->Off == Off && S->Val == Val && S->Mask == Mask && S->Expect == Expect && S->RdOff == 0u,
        "%s: step %u op %u space %u off 0x%03x val 0x%08x mask 0x%08x expect 0x%08x",
        What, No, Op, Space, Off, Val, Mask, Expect);
}

void
TestVidRst (void)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_RST Run;
  RKG_VID_MMU_RUN MmuRun;

  Section("VID-PLAT-RST");

  // 1. 软复位的 5 步逐行对照 design.md"软复位的步骤表"：先清 0x380，再写 0x2C 的 bit20，延时 5 µs，等 0x380 的
  //    bit9，最后再清 0x380。第 1、2、5 步不读回；第 4 步按 10 ms 超时轮询
  Check(RKG_VID_SEQ_SOFT_RST_STEPS == 5u && RKG_VID_VDEC0_SOFT == 0x12Cu && RKG_VID_VDEC0_RSTS == 0x480u &&
        RKG_VID_VDEC0_SOFT_EN == 0x00100000u && RKG_VID_VDEC0_SOFT_RDY == 0x00000200u,
        "soft reset: function 0x2c is window 0x12c (bit20 starts it), function 0x380 is window 0x480 (bit9 is ready)");
  VidRstRow("soft step 1", &RkgVidSeqSoftRst[0], RKG_VID_SP_VDEC0, 1u, RKG_VID_SEQ_WRITE, 0x480u, 0u, 0u, 0u);
  VidRstRow("soft step 2", &RkgVidSeqSoftRst[1], RKG_VID_SP_VDEC0, 2u, RKG_VID_SEQ_WRITE, 0x12Cu, 0x00100000u, 0u, 0u);
  VidRstRow("soft step 3", &RkgVidSeqSoftRst[2], RKG_VID_SP_VDEC0, 3u, RKG_VID_SEQ_DELAY, 0u, 5u, 0u, 0u);
  VidRstRow("soft step 4", &RkgVidSeqSoftRst[3], RKG_VID_SP_VDEC0, 4u, RKG_VID_SEQ_POLL, 0x480u, 0x00000200u,
            0x00000200u, 0u);
  VidRstRow("soft step 5", &RkgVidSeqSoftRst[4], RKG_VID_SP_VDEC0, 5u, RKG_VID_SEQ_WRITE, 0x480u, 0u, 0u, 0u);

  // 2. 软复位完整执行：起点的 0x380 按设想的残留中断位 1（开发板没有这个读数）。三笔写都写 vdec0 窗口，写之前
  //    都要落盘；产品号寄存器不在表里，执行完仍是开发板实测的 0x53813F05
  VidMmuInit(&Sim);
  Sim.Vd[RKG_VID_VDEC0_RSTS / 4u] = 0x00000001u;
  Sim.Vd[0x100u / 4u] = 0x53813F05u;
  Check(RkgVidSeqSoftReset(&VidSimCb, &Sim, &Fail) == 1u,
        "soft reset: completes on the board's idle state");
  Check(Sim.NWr == 3u && VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x480u, 0u) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x12Cu, 0x00100000u) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x480u, 0u),
        "soft reset: clear 0x380, start it with 0x2c bit20, clear 0x380 again");
  Check(Sim.Delay5 == 1u && Sim.Notify == 3u && Sim.Notify == VidJrnlVdec(&Sim),
        "soft reset: one 5us delay, and each of the three window writes is preceded by the log-and-persist callback");
  Check(Sim.Vd[RKG_VID_VDEC0_RSTS / 4u] == 0u && Sim.Vd[0x100u / 4u] == 0x53813F05u,
        "soft reset: 0x380 ends 0 and the product id 0x53813f05 is untouched");

  // 3. 软复位的就绪位等不到：0x380 一直是 0，第 4 步读满 10 ms 判失败，第 5 步不执行
  VidMmuInit(&Sim);
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, RKG_VID_VDEC0_RSTS, 0u);
  Check(RkgVidSeqSoftReset(&VidSimCb, &Sim, &Fail) == 0u && Fail.Step == 4u &&
        Fail.Space == RKG_VID_SP_VDEC0 && Fail.Off == 0x480u && Fail.Expect == RKG_VID_VDEC0_SOFT_RDY &&
        Fail.Last == 0u && Fail.Polls == RKG_VID_SEQ_POLLS,
        "soft reset: a ready bit that never comes fails step 4 after 10000 polls of 1 us");
  Check(Sim.NWr == 2u,
        "soft reset timeout: step 5 (clearing 0x380) is not executed");

  // 4. 就绪位晚到：前 5 次读没有 bit9，第 6 次读到 1，序列通过，每次读之间各一次 1 µs 延时
  VidMmuInit(&Sim);
  VidSimFreezeN(&Sim, RKG_VID_SP_VDEC0, RKG_VID_VDEC0_RSTS, 0u, 5u);
  Check(RkgVidSeqSoftReset(&VidSimCb, &Sim, &Fail) == 1u && Sim.Delay1 == 5u && Sim.NWr == 3u,
        "soft reset: a ready bit that arrives after five reads still completes (5 x 1us between the polls)");

  // 5. 硬复位的 4 步逐行对照 design.md"硬复位的步骤表"。写使能（高 16 位）只覆盖 SOFTRST_CON(40) 的 bit3、4、7、
  //    8、9：拉住时写 0x03980398、撤销时写 0x03980000；bit2（A_RKVDEC_CCU）与 BIU 的 bit5、6 都不在写使能里；
  //    两笔都是整字直写（WRITE），不读改写
  Check(RKG_VID_SEQ_HARD_RST_STEPS == 4u && RKG_VID_CRU_RST40_LINES == 0x0398u,
        "hard reset: 4 steps, the five lines of SOFTRST_CON(40) are bit3/4/7/8/9");
  VidRstRow("hard step 1", &RkgVidSeqHardRst[0], RKG_VID_SP_VDEC0, 1u, RKG_VID_SEQ_WRITE, 0x480u, 0u, 0u, 0u);
  VidRstRow("hard step 2", &RkgVidSeqHardRst[1], RKG_VID_SP_CRU, 2u, RKG_VID_SEQ_WRITE, RKG_VID_CRU_RST40,
            0x03980398u, 0x0398u, 0x0398u);
  VidRstRow("hard step 3", &RkgVidSeqHardRst[2], RKG_VID_SP_CRU, 3u, RKG_VID_SEQ_DELAY, 0u, 5u, 0u, 0u);
  VidRstRow("hard step 4", &RkgVidSeqHardRst[3], RKG_VID_SP_CRU, 4u, RKG_VID_SEQ_WRITE, RKG_VID_CRU_RST40,
            0x03980000u, 0x0398u, 0u);
  Check((RKG_VID_CRU_RST40_HOLD >> 16) == 0x0398u && (RKG_VID_CRU_RST40_HOLD & 0xFFFFu) == 0x0398u &&
        ((RKG_VID_CRU_RST40_HOLD >> 16) & 0x0064u) == 0u,
        "hard reset hold: write enable 0x0398 with data 0x0398, bit2 (CCU) and bit5/6 (BIU) outside the write enable");
  Check((RKG_VID_CRU_RST40_REL >> 16) == 0x0398u && (RKG_VID_CRU_RST40_REL & 0xFFFFu) == 0u &&
        RkgVidSeqHardRst[1].Op == RKG_VID_SEQ_WRITE && RkgVidSeqHardRst[3].Op == RKG_VID_SEQ_WRITE,
        "hard reset release: write enable 0x0398 with data 0; both writes are whole-register, not read-modify-write");

  // 6. 硬复位之后的两段确认：读一次 0x380（读出全 1 按失败处理），打开两组分页之后读两组 STATUS 的 bit0
  Check(RKG_VID_SEQ_RST_GUARD_STEPS == 1u && RkgVidSeqRstGuard[0].Op == RKG_VID_SEQ_RDNEQ &&
        RkgVidSeqRstGuard[0].Space == RKG_VID_SP_VDEC0 && RkgVidSeqRstGuard[0].Off == 0x480u &&
        RkgVidSeqRstGuard[0].Val == 0xFFFFFFFFu && RkgVidSeqRstGuard[0].Mask == 0u,
        "after the hard reset 0x380 is read once: 0xffffffff (no answer) fails the sequence");
  Check(RKG_VID_SEQ_ON_CHECK_STEPS == 2u && RkgVidSeqMmuOnCheck[0].Off == 0x704u &&
        RkgVidSeqMmuOnCheck[1].Off == 0x744u &&
        RkgVidSeqMmuOnCheck[0].Val == RKG_VID_MMU_ST_PAGING &&
        RkgVidSeqMmuOnCheck[1].Val == RKG_VID_MMU_ST_PAGING &&
        RkgVidSeqMmuOnCheck[0].Mask == RKG_VID_MMU_ST_PAGING,
        "after opening: both groups' STATUS bit0 must read 1 (0x704 and 0x744)");

  // 7. 硬复位与重新打开分页完整执行（起点是开发板空闲状态：没有复位线保持、两组 STATUS 0x00000018、自动门控
  //    0x80000003）：清 0x380、拉住五根线、延时 5 µs、撤销，然后两组各 5 笔打开分页，两组用同一张空页目录
  VidMmuInit(&Sim);
  Sim.Vd[0x100u / 4u] = 0x53813F05u;
  Check(Sim.Cru[RKG_VID_CRU_RST40 / 4u] == 0u && Sim.Vd[0x704u / 4u] == 0x00000018u &&
        Sim.Vd[0x744u / 4u] == 0x00000018u,
        "start: the board's SOFTRST_CON(40) reads 0 and both STATUS read 0x00000018 (no line held, paging off)");
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK && Run.Stage == 0u,
        "hard reset + reopen: both groups end with paging open, stage 0");
  Check(Sim.NWr == 13u && VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x480u, 0u) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, 0x03980398u) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, 0x03980000u) &&
        VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE) &&
        VidWrIs(&Sim, 12u, RKG_VID_SP_VDEC0, 0x748u, RKG_VID_MMU_CMD_ON),
        "hard reset: clear 0x380, hold and release the five lines, then the ten paging writes of both groups");
  Check(Sim.Cru[RKG_VID_CRU_RST40 / 4u] == 0u && Sim.Delay5 == 1u,
        "hard reset: one 5us delay between hold and release, SOFTRST_CON(40) ends 0");
  Check(Sim.Notify == 11u && Sim.Notify == VidJrnlVdec(&Sim),
        "hard reset: the 0x380 write and the ten paging writes are preceded by the log-and-persist callback (CRU writes are not)");
  Check((Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Sim.Vd[0x744u / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        Sim.Vd[0x700u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) &&
        Sim.Vd[0x740u / 4u] == (VID_MMU_DTE & RKG_VID_MMU_DTE_RD_MASK) && Sim.Vd[0x100u / 4u] == 0x53813F05u,
        "hard reset: both STATUS bit0 = 1, the same page directory's [31:4] in both DTE_ADDR, product id untouched");

  // 8. 硬复位的两个读回核对失败：拉住之后读回不到五位全 1、撤销之后读回不到全 0。两种情况下都要先按第 4 步的
  //    写值撤销一次，单元不能留在复位保持
  VidMmuInit(&Sim);
  Sim.CorruptWr = 2u;                        // 第 2 笔写（拉住）落到寄存器里的 bit3 是 0
  Sim.CorruptXor = 0x0008u;
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Stage == 1u &&
        Run.Seq.Step == 2u && Run.Seq.Space == RKG_VID_SP_CRU && Run.Seq.Off == RKG_VID_CRU_RST40 &&
        Run.Seq.Expect == 0x0398u && Run.Seq.Last == 0x0390u && Run.Seq.Polls == 1u,
        "hard reset hold: the read-back misses bit3 (0x0390) and step 2 fails");
  Check(Sim.NWr == 3u && VidWrIs(&Sim, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, 0x03980000u) &&
        Sim.Cru[RKG_VID_CRU_RST40 / 4u] == 0u,
        "hard reset hold failure: the release value is written once more, SOFTRST_CON(40) ends 0");
  VidMmuInit(&Sim);
  Sim.CorruptWr = 3u;                        // 第 3 笔写（撤销）落到寄存器里多出 bit3
  Sim.CorruptXor = 0x0008u;
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Stage == 1u &&
        Run.Seq.Step == 4u && Run.Seq.Off == RKG_VID_CRU_RST40 && Run.Seq.Expect == 0u &&
        Run.Seq.Last == 0x0008u,
        "hard reset release: the read-back still has bit3 (0x0008) and step 4 fails");
  Check(Sim.NWr == 4u && VidWrIs(&Sim, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, 0x03980000u) &&
        Sim.Cru[RKG_VID_CRU_RST40 / 4u] == 0u,
        "hard reset release failure: the release value is written once more and the five lines go back to 0");

  // 9. 退出复位的确认失败：0x380 读出 0xFFFFFFFF（单元不应答），不打开分页，返回 FAILED
  VidMmuInit(&Sim);
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, RKG_VID_VDEC0_RSTS, 0xFFFFFFFFu);
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_FAILED && Run.Stage == 2u &&
        Run.Seq.Step == 1u && Run.Seq.Off == 0x480u && Run.Seq.Expect == 0xFFFFFFFFu &&
        Run.Seq.Last == 0xFFFFFFFFu && Run.Seq.Polls == 1u && Sim.NWr == 3u,
        "reopen: 0x380 reads 0xffffffff, the sequence stops before opening any paging (3 writes only)");

  // 10. 打开分页失败：组 1 的分页位等不到，组 0 已打开，按关闭分页倒序关掉，返回 ROLLED
  VidMmuInit(&Sim);
  VidSimFreeze(&Sim, RKG_VID_SP_VDEC0, 0x744u, 0u);
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_ROLLED && Run.Stage == 3u &&
        Run.Mmu.Group == 1u && Run.Mmu.Seq.Step == 8u,
        "reopen: group 1 fails at step 8, the opened group 0 is closed and the result is rolled back");
  Check(Sim.NWr == 21u && VidWrIs(&Sim, 16u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 20u, RKG_VID_SP_VDEC0, 0x708u, RKG_VID_MMU_CMD_UNSTALL),
        "reopen rollback: the five close writes of group 0 follow the failed group 1");

  // 11. 打开之后的确认失败：两组打开成功，但组 0 的 STATUS 在确认时读到分页位为 0（前两次读按真值通过，
  //     第 3 次起冻结，共 10000 次）。两组随即关掉，返回 ROLLED
  VidMmuInit(&Sim);
  VidSimFreezeSkip(&Sim, RKG_VID_SP_VDEC0, 0x704u, 0x00000018u, 3u);
  Sim.FrLeft = RKG_VID_SEQ_POLLS;
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_ROLLED && Run.Stage == 4u &&
        Run.Seq.Step == 3u && Run.Seq.Off == 0x704u && Run.Seq.Polls == RKG_VID_SEQ_POLLS,
        "reopen check: group 0's STATUS never reads bit0 again, the sequence fails after 10000 polls");
  Check(Sim.NWr == 23u && VidWrIs(&Sim, 13u, RKG_VID_SP_VDEC0, 0x748u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 21u, RKG_VID_SP_VDEC0, 0x700u, 0u),
        "reopen check failure: both groups are closed (group 1 first), ending with group 0's DTE_ADDR 0");

  // 12. 确认失败之后连关闭也失败：组 0 的关闭卡在中断屏蔽的读回，状态记为"失效"（BROKEN）
  VidMmuInit(&Sim);
  VidSimFreezeSkip(&Sim, RKG_VID_SP_VDEC0, 0x704u, 0x00000018u, 3u);
  Sim.FrLeft = RKG_VID_SEQ_POLLS;
  Sim.CorruptWr = 21u;                       // 组 0 关闭的第 3 笔（中断屏蔽写 0）
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_BROKEN && Run.Stage == 4u &&
        Run.Mmu.Group == 0u && Run.Mmu.Seq.Step == 3u && Run.Mmu.Seq.Off == 0x71Cu &&
        Run.Mmu.Seq.Last == 1u && Sim.NWr == 21u,
        "reopen check failure and a close that fails too: broken, the video state is marked invalid");

  // 13. 探测模式 2 的三段串起来跑：软复位、硬复位并重新打开两组分页、关闭两组分页（video_hw.c 的 RkgVidReset 与
  //     RkgVidMmuOff 按这个顺序调用同一批纯函数）。起点是开发板的空闲状态；三段都成功时两组的 DTE_ADDR 与
  //     分页位回到关闭状态，产品号寄存器不受影响
  VidMmuInit(&Sim);
  Sim.Vd[0x100u / 4u] = 0x53813F05u;
  Check(RkgVidSeqSoftReset(&VidSimCb, &Sim, &Fail) == 1u &&
        RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE, &Run) == RKG_VID_MMU_OK &&
        RkgVidMmuOffRun(&VidSimCb, &Sim, &MmuRun) == RKG_VID_MMU_OK,
        "mode 2 chain: soft reset, then the hard reset with both groups' paging reopened, then both groups closed");
  Check(Sim.NWr == 26u &&
        VidWrIs(&Sim, 0u, RKG_VID_SP_VDEC0, 0x480u, 0u) &&
        VidWrIs(&Sim, 1u, RKG_VID_SP_VDEC0, 0x12Cu, RKG_VID_VDEC0_SOFT_EN) &&
        VidWrIs(&Sim, 2u, RKG_VID_SP_VDEC0, 0x480u, 0u) &&
        VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x480u, 0u) &&
        VidWrIs(&Sim, 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, RKG_VID_CRU_RST40_HOLD) &&
        VidWrIs(&Sim, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST40, RKG_VID_CRU_RST40_REL) &&
        VidWrIs(&Sim, 6u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE) &&
        VidWrIs(&Sim, 15u, RKG_VID_SP_VDEC0, 0x748u, RKG_VID_MMU_CMD_ON),
        "mode 2 chain: the soft reset's three window writes, then the hard reset's clear/hold/release, then ten paging writes");
  Check((Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u &&
        (Sim.Vd[0x744u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u &&
        Sim.Vd[0x700u / 4u] == 0u && Sim.Vd[0x740u / 4u] == 0u &&
        Sim.Vd[0x71Cu / 4u] == 0u && Sim.Vd[0x75Cu / 4u] == 0u &&
        (Sim.Vd[0x704u / 4u] & RKG_VID_MMU_ST_STALL) == 0u &&
        Sim.Vd[0x100u / 4u] == 0x53813F05u,
        "mode 2 chain: paging off on both groups, DTE_ADDR 0, INT_MASK 0, no stall left, product id untouched");

  // 14. 硬复位之后用开发板实测的两张空页目录重新打开分页：写进 DTE_ADDR 的是编码值，读回的是编码去掉低 4 位的值，
  //     整条链（复位、确认、打开分页、打开之后的确认）判为通过
  VidMmuInit(&Sim);
  Sim.Vd[0x100u / 4u] = 0x53813F05u;
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE_PB1, &Run) == RKG_VID_MMU_OK && Run.Stage == 0u &&
        VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE_PB1) &&
        Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_PB1 && Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_PB1,
        "hard reset with the board's directory at 0x4_4BF1_D000: 0x4BF1D401 written, 0x4BF1D400 read back, stage 0");
  VidMmuInit(&Sim);
  Sim.Vd[0x100u / 4u] = 0x53813F05u;
  Check(RkgVidSeqResetHard(&VidSimCb, &Sim, VID_MMU_DTE_PB2, &Run) == RKG_VID_MMU_OK && Run.Stage == 0u &&
        VidWrIs(&Sim, 3u, RKG_VID_SP_VDEC0, 0x700u, VID_MMU_DTE_PB2) &&
        Sim.Vd[0x700u / 4u] == VID_MMU_DTE_RD_PB2 && Sim.Vd[0x740u / 4u] == VID_MMU_DTE_RD_PB2,
        "hard reset with the board's directory at 0x1_08E6_7000: 0x08E67101 written, 0x08E67100 read back, stage 0");
}

// =====================================================================================================================
// VID-PLAT-IRQ jpgd（rkjpegd 的两路中断，header-only video_jpgd_calc.h）：0x004 的认领位与一组 INT_STATUS 的故障
//   计数项。ISR 的认领条件没有抽成纯函数（它要读窗口并清源），这里按它用的同一个常量核对判据：bit6（厂商的
//   JPGDEC_IRQ_RAW）为 1 才认领，开始位、软复位使能与软复位完成都不认领；读数取五个值，另加
//   0xFFFFFFFF。故障的计数项与 vdec0 共用 RkgVidMmuFault / RkgVidIrqFaultKinds，从 vdec0 的同一组断言覆盖
// =====================================================================================================================

void
TestVidJpgdIrq (void)
{
  static const struct { uint32_t St; uint32_t Claim; } StCase[] = {
    { 0x00000000u, 0u },     // 上电链清过 0x004 之后
    { 0x00000300u, 0u },     // 完成与另一状态位，没有原始中断位
    { 0x00000040u, 1u },     // 只有原始中断位
    { 0x00000340u, 1u },     // 原始中断 + 完成
    { 0x00004340u, 1u },     // 原始中断 + 完成 + 软复位完成
    { 0xFFFFFFFFu, 1u },     // 未指定读数
  };
  uint32_t Bad;
  uint32_t I;

  Section("VID-PLAT-IRQ jpgd");

  // 1. 认领位：bit6，与厂商 jpgdec_irq 的 JPGDEC_IRQ_RAW 同一个位；厂商对 VPU720 另写的清除掩码不在本驱动的路径上
  Check(RKG_VID_JPGD_IRQ_RAW == 0x00000040u && RKG_VID_JPGD_INT == 0x004u && RKG_VID_JPGD_START == 0x00000001u &&
        RKG_VID_JPGD_SOFT_EN == 0x00000020u && RKG_VID_JPGD_SOFT_RDY == 0x00004000u,
        "rkjpegd 0x004: raw irq bit6 (0x40), start bit0, soft reset enable bit5, soft reset ready bit14");
  Bad = 0u;
  for (I = 0u; I < (uint32_t)(sizeof(StCase) / sizeof(StCase[0])); I++) {
    // ISR 的判据原文：if ((St & RKG_VID_JPGD_IRQ_RAW) != 0u) { 0x004 <- 0; ... }
    if ((((StCase[I].St & RKG_VID_JPGD_IRQ_RAW) != 0u) ? 1u : 0u) != StCase[I].Claim) {
      Bad++;
    }
  }
  Check(Bad == 0u, "the 0x004 claim rule (bit6): 0x0, 0x300 do not claim; 0x40, 0x340, 0x4340 and 0xffffffff claim "
        "(%u differ)", Bad);

  // 2. 一组 IOMMU 的故障计数项：页错误读、页错误写、总线读错误各一项，与 vdec0 同一份解码
  Check(RKG_VID_IRQ_KIND_COUNT == 3u && RKG_VID_JPGD_MMU_BASE == 0x480u && RKG_VID_JPGD_MMU_GROUP == 0u,
        "one iommu group at +0x480 with the three fault kinds (page read, page write, bus error)");
}

// =====================================================================================================================
// VID-PLAT-IRQ av1（AV1 的两路中断，header-only video_av1_calc.h）：swreg1 的认领判据（RkgVidAv1IrqClaim）与解码表
//   （RkgVidAv1StBits）、解码项的名称与日志级别（RkgVidAv1StName、RkgVidAv1StLevel）、VSI 0x384 的解码与认领
//   （RkgVidVsiFault，RKG_VID_VSI_IRQ_MASK）、标志、分页与 0x384 的先后状态表（RkgVidAv1IrqOrderStep，
//   interrupts/design.md 的 AV1 一节）。swreg1 与 0x384 的读数都输入 0（上电链清过的状态）、0xFFFFFFFF（未指定）
//   与任意非零值；swreg1 另按开发板实测的三个读数核对解码项与级别：正常完成的作业 0x00001100，总线错误 0x00002109
//   与 0x00003101。0x384 在开发板上还没有读到过非 0 值。swreg1 的位含义见 video_av1_calc.h 中 swreg1 一段的注释
// =====================================================================================================================

void
TestVidAv1Irq (void)
{
  // 第 3 部分的期望：各解码项的名称与级别（下标同 RkgVidAv1StBitNo）。bit8 与 bit12 在正常完成时也置起，为 D；
  //   bit13～bit18 是完成判定的六个错误位，为 E
  static const char *const WantName[RKG_VID_AV1_ST_COUNT] = {
    "raw irq", "done", "bus", "buffer empty", "aso", "stream", "slice", "timeout"
  };
  static const char WantLevel[RKG_VID_AV1_ST_COUNT] = { 'D', 'D', 'E', 'E', 'E', 'E', 'E', 'E' };
  RKG_VID_AV1_IRQ_ORDER St;
  RKG_VID_VSI_FAULT F;
  uint32_t Idx[RKG_VID_AV1_ST_COUNT];
  uint32_t N;
  uint32_t I;
  uint32_t ELines;

  Section("VID-PLAT-IRQ av1");

  // 1. swreg1 的认领判据：bit8 或 bit12～bit18 任一为 1 时认领；bit0（启动）、bit4（关中断）与 bit24（pic_inf）
  //    不是认领位
  Check(RKG_VID_AV1_SW1_CLAIM == 0x0007F100u && RKG_VID_AV1_SW1 == 0x004u,
        "av1 swreg1 at 0x004: the claim bits are bit8 and bit12..bit18 (mask 0x0007f100)");
  Check(RkgVidAv1IrqClaim(0u) == 0u, "[board] swreg1 = 0 (the power-on chain just wrote it): nothing to claim");
  Check(RkgVidAv1IrqClaim(0xFFFFFFFFu) == 1u,
        "swreg1 = 0xffffffff (unspecified reading) claims: the ISR clears the source and the DPC decodes");
  Check(RkgVidAv1IrqClaim(RKG_VID_AV1_SW1_IRQ_RAW) == 1u,
        "swreg1 bit8 alone (raw irq) claims");
  for (I = 12u; I <= 18u; I++) {
    Check(RkgVidAv1IrqClaim(1u << I) == 1u, "swreg1 bit%u alone claims (done or one of the six error bits)",
          (unsigned)I);
  }
  Check(RkgVidAv1IrqClaim(RKG_VID_AV1_SW1_START) == 0u && RkgVidAv1IrqClaim(RKG_VID_AV1_SW1_IRQ_DIS) == 0u &&
        RkgVidAv1IrqClaim(RKG_VID_AV1_SW1_PIC_INF) == 0u,
        "swreg1 bit0 (start), bit4 (irq disable) and bit24 (pic_inf) do not claim");

  // 2. swreg1 的解码表：8 个项按位号列出（bit8 原始中断、bit12 完成、bit13～bit18 六个错误位）；表外的位不解
  Check(RKG_VID_AV1_ST_COUNT == 8u && RkgVidAv1StBitNo[0] == 8u && RkgVidAv1StBitNo[1] == 12u &&
        RkgVidAv1StBitNo[2] == 13u && RkgVidAv1StBitNo[7] == 18u,
        "av1 decode table: 8 items, bit8 (raw irq) first, then bit12..bit18 (done and six errors)");
  N = RkgVidAv1StBits(0u, Idx);
  Check(N == 0u, "[board] swreg1 = 0 after the power-on chain: no decode item");
  N = RkgVidAv1StBits(0x00000104u, Idx);
  Check(N == 1u && Idx[0] == 0u,
        "swreg1 = 0x104: only bit8 decodes (item 0, raw irq); bit2 is outside the table");
  N = RkgVidAv1StBits(0x0007F100u, Idx);
  Check(N == 8u && Idx[0] == 0u && Idx[1] == 1u && Idx[7] == 7u,
        "swreg1 = 0x7f100: all eight items, raw irq first and timeout last");
  N = RkgVidAv1StBits(RKG_VID_AV1_SW1_ERR, Idx);
  Check(N == 6u && Idx[0] == 2u && Idx[5] == 7u,
        "swreg1 = 0x7e000 (the error mask): the six error items, bus first and timeout last");
  N = RkgVidAv1StBits(RKG_VID_AV1_SW1_DONE, Idx);
  Check(N == 1u && Idx[0] == 1u, "swreg1 = 0x1000: the done item only");
  N = RkgVidAv1StBits(RKG_VID_AV1_SW1_PIC_INF, Idx);
  Check(N == 0u, "swreg1 bit24 (pic_inf) does not decode: it stays visible in the pending word's raw read");
  N = RkgVidAv1StBits(0xFFFFFFFFu, Idx);
  Check(N == 8u && Idx[0] == 0u && Idx[7] == 7u,
        "swreg1 = 0xffffffff (unspecified reading): all eight items");

  // 3. 解码项的名称与日志级别（DPC 写 "status bit <n> (<名称>)" 一行所用）：先逐项对照期望表，并核对 E 级的项正好
  //    是完成判定的错误掩码；再按开发板实测的三个读数逐项核对。正常完成的作业不得写出 E 级行
  for (I = 0u; I < RKG_VID_AV1_ST_COUNT; I++) {
    Check(strcmp(RkgVidAv1StName[I], WantName[I]) == 0 && RkgVidAv1StLevel(I) == WantLevel[I],
          "av1 item %u (bit%u): name '%s' level %c, expect '%s' level %c", (unsigned)I, (unsigned)RkgVidAv1StBitNo[I],
          RkgVidAv1StName[I], RkgVidAv1StLevel(I), WantName[I], WantLevel[I]);
    Check((RkgVidAv1StLevel(I) == 'E') == (((1u << RkgVidAv1StBitNo[I]) & RKG_VID_AV1_SW1_ERR) != 0u),
          "av1 item %u (bit%u): level E exactly when the bit is in the job verdict's error mask 0x7e000",
          (unsigned)I, (unsigned)RkgVidAv1StBitNo[I]);
  }
  N = RkgVidAv1StBits(0x00001100u, Idx);
  Check(N == 2u && Idx[0] == 0u && Idx[1] == 1u,
        "[board] swreg1 = 0x00001100 (a normal av1 job): two items, bit8 (raw irq) and bit12 (done)");
  Check(RkgVidAv1StLevel(Idx[0]) == 'D' && strcmp(RkgVidAv1StName[Idx[0]], "raw irq") == 0,
        "[board] swreg1 = 0x00001100: bit8 (raw irq) is level D, got %c", RkgVidAv1StLevel(Idx[0]));
  Check(RkgVidAv1StLevel(Idx[1]) == 'D' && strcmp(RkgVidAv1StName[Idx[1]], "done") == 0,
        "[board] swreg1 = 0x00001100: bit12 (done) is level D, got %c", RkgVidAv1StLevel(Idx[1]));
  for (I = 0u, ELines = 0u; I < N; I++) {
    ELines += (RkgVidAv1StLevel(Idx[I]) == 'E') ? 1u : 0u;
  }
  Check(ELines == 0u, "[board] swreg1 = 0x00001100: a normal av1 job writes no E line, got %u", (unsigned)ELines);
  N = RkgVidAv1StBits(0x00002109u, Idx);
  Check(N == 2u && Idx[0] == 0u && Idx[1] == 2u,
        "[board] swreg1 = 0x00002109 (bus error): two items, bit8 (raw irq) and bit13 (bus); bit0 and bit3 are not "
        "in the table");
  Check(RkgVidAv1StLevel(Idx[0]) == 'D',
        "[board] swreg1 = 0x00002109: bit8 (raw irq) is level D, got %c", RkgVidAv1StLevel(Idx[0]));
  Check(RkgVidAv1StLevel(Idx[1]) == 'E' && strcmp(RkgVidAv1StName[Idx[1]], "bus") == 0,
        "[board] swreg1 = 0x00002109: bit13 (bus) is level E, got %c", RkgVidAv1StLevel(Idx[1]));
  N = RkgVidAv1StBits(0x00003101u, Idx);
  Check(N == 3u && Idx[0] == 0u && Idx[1] == 1u && Idx[2] == 2u && RkgVidAv1StLevel(Idx[0]) == 'D' &&
        RkgVidAv1StLevel(Idx[1]) == 'D' && RkgVidAv1StLevel(Idx[2]) == 'E',
        "[board] swreg1 = 0x00003101 (bus error with the done bit): raw irq D, done D, bus E");
  N = RkgVidAv1StBits(0xFFFFFFFFu, Idx);
  for (I = 0u, ELines = 0u; I < N; I++) {
    ELines += (RkgVidAv1StLevel(Idx[I]) == 'E') ? 1u : 0u;
  }
  Check(N == 8u && ELines == 6u,
        "swreg1 = 0xffffffff (unspecified reading): six E items (the error bits) and two D items, got %u of %u",
        (unsigned)ELines, (unsigned)N);

  // 4. VSI 0x384 的解码与认领：低 3 位是中断状态，含义没有资料，按位原样解（RkgVidVsiFault），ISR 认领的判据是
  //    低 3 位非 0，DPC 的清源值恒为 0
  Check(RKG_VID_VSI_IRQ_MASK == 7u && RKG_VID_AV1_MMU_KINDS == 3u,
        "av1 vsi status at 0x384: three bits, claimed as a group and counted per bit (meanings unknown)");
  RkgVidVsiFault(0u, 0u, &F);
  Check(F.Kind == 0u && F.Status == 0u && F.Clear == 0u,
        "[board] vsi 0x384 = 0 (cleared by the power-on chain): nothing to claim");
  RkgVidVsiFault(0x00000005u, 0x12345000u, &F);
  Check(F.Kind == 5u && F.Status == 5u && F.Iova == 0x12345000u && F.Clear == 0u,
        "vsi 0x384 = 0x5: bits 0 and 2 claim and count, the iova comes from 0x380, the clear value is 0");
  RkgVidVsiFault(0xFFFFFFFFu, 0x0000A000u, &F);
  Check(F.Kind == 7u && F.Clear == 0u,
        "vsi 0x384 = 0xffffffff (unspecified reading): the low three bits claim and count");
  RkgVidVsiFault(0x00000008u, 0u, &F);
  Check(F.Kind == 0u, "vsi 0x384 bit3 and above are outside the status mask: no claim");

  // 5. 标志、分页与 0x384 的先后（interrupts/design.md 的 AV1 一节）：上电链（打开分页 → 清 0x384 → 置标志）与
  //    下电链（清标志 → 关闭分页）逐步合法，不变量"标志为真时分页必已打开且 0x384 已清""关闭分页时标志必已清"
  //    在每一步之后成立；错序的组合判 0
  St.Running = 0u;
  St.Paging = 0u;
  St.StatusClear = 0u;
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_OPEN_PAGING, &St) == 1u && St.Paging == 1u &&
        St.StatusClear == 0u && St.Running == 0u,
        "order up step 1: paging on, the flag is still clear (interrupts in this window are not claimed)");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLEAR_STATUS, &St) == 1u && St.StatusClear == 1u &&
        St.Running == 0u,
        "order up step 2: 0x384 <- 0 so the first claimed interrupt is one that arrived after the flag");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_SET_RUNNING, &St) == 1u && St.Running == 1u,
        "order up step 3: set the flag last, the ISR starts reading both windows");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLEAR_RUNNING, &St) == 1u && St.Running == 0u &&
        St.Paging == 1u,
        "order down step 1: clear the flag while the paging is still open, the ISR in flight has finished");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLOSE_PAGING, &St) == 1u && St.Paging == 0u &&
        St.StatusClear == 0u && St.Running == 0u,
        "order down step 2: close the paging after the flag, then the power-off table runs");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_OPEN_PAGING, &St) == 1u && St.Paging == 1u &&
        St.StatusClear == 0u,
        "order: the next power-on chain opens the paging again and must clear 0x384 before the flag");
  St.Running = 0u;
  St.Paging = 0u;
  St.StatusClear = 0u;
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_SET_RUNNING, &St) == 0u && St.Running == 0u,
        "order: setting the flag with the paging closed is refused (the ISR would read a dead unit)");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLEAR_STATUS, &St) == 0u && St.StatusClear == 0u,
        "order: clearing 0x384 with the paging closed is refused");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLOSE_PAGING, &St) == 1u && St.Paging == 0u,
        "order: the failed chain's unwind closes the paging with the flag clear");
  St.Paging = 1u;
  St.StatusClear = 0u;
  St.Running = 0u;
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_SET_RUNNING, &St) == 0u && St.Running == 0u,
        "order: setting the flag before 0x384 is cleared is refused (the ISR would claim the stale status)");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLEAR_STATUS, &St) == 1u && St.StatusClear == 1u,
        "order: clear 0x384 after the paging is open");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_SET_RUNNING, &St) == 1u && St.Running == 1u,
        "order: the flag goes up only after 0x384 is cleared");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLOSE_PAGING, &St) == 0u && St.Running == 1u &&
        St.Paging == 1u,
        "order: closing the paging with the flag set is refused (the ISR would read a closing unit)");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLEAR_RUNNING, &St) == 1u && St.Running == 0u,
        "order: clear the flag first, then the paging may close");
  Check(RkgVidAv1IrqOrderStep(&St, RKG_VID_AV1_IRQ_EV_CLOSE_PAGING, &St) == 1u && St.Paging == 0u,
        "order: the paging closes after the flag is clear");
  Check(RkgVidAv1IrqOrderStep(&St, 5u, &St) == 0u,
        "order: an event outside the table changes nothing and is refused");
}

// =====================================================================================================================
// VID-PLAT-IRQ venc（编码核 0 的三路中断，header-only video_venc_calc.h）：0x02C 的认领判据（RkgVidVencIrqClaim）与
//   十项解码表（RkgVidVencStBits）、解码项的名称与日志级别（RkgVidVencStName、RkgVidVencStLevel）、看门狗屏蔽
//   （RkgVidVencWatchdogMask：0x024 ← 0x100）、两组 INT_STATUS 的解释（与 vdec0 同一函数 RkgVidMmuFault，编码核的
//   组基址在它的 IOMMU 组窗口 +0x00 与 +0x40）、标志与 0x020、两组 INT_MASK 的先后（按硬件入口实际调用的表走，
//   interrupts/design.md 的编码核一节）。0x02C 的读数取 0（上电链第 5 步清过的状态）、0xFFFFFFFF（未指定）与任意
//   非零值三类，另按厂商的错误掩码 0x1E0（bit5～bit8）与十位全置核对解码项与级别；0x02C 在开发板上还没有读到过
//   （编码核没有上过电）。两组 INT_STATUS 与 STATUS 的读数照 vdec0 的开发板读数 0 与 0x00000018 取参照。
//   ISR 分支本身（RkgVidVencIsr）不写日志、不等待、不分配：它只做寄存器读、寄存器写、InterlockedOr 与
//   DxgkCbQueueDpc，主机单测跑不到内核侧，这一条由代码核对。
// =====================================================================================================================

void
TestVidVencIrq (void)
{
  // 第 1 部分的期望：各解码项的名称与级别（下标同 RkgVidVencStBitNo）。bit0～bit3 是完成类，正常作业也置起，为 D；
  //   bit4～bit9 是溢出与五个错误位，为 E（溢出也走 E：本驱动把溢出判为失败）
  static const char *const WantName[RKG_VID_VENC_ST_COUNT] = {
    "done", "link node done", "safe clear done", "slice done", "stream overflow",
    "bus write full", "write bus error", "read bus error", "watchdog", "link error"
  };
  static const char WantLevel[RKG_VID_VENC_ST_COUNT] = { 'D', 'D', 'D', 'D', 'E', 'E', 'E', 'E', 'E', 'E' };
  RKG_VID_MMU_FAULT F;
  uint32_t Idx[RKG_VID_VENC_ST_COUNT];
  uint32_t N;
  uint32_t I;

  Section("VID-PLAT-IRQ venc");

  // 1. 控制段的四个寄存器与 0x02C 的位面：0x020 中断使能、0x024 中断屏蔽、0x028 中断清除、0x02C 状态；十位从
  //    bit0（完成）到 bit9（链表错）
  Check(RKG_VID_VENC_INTEN == 0x020u && RKG_VID_VENC_INTMASK == 0x024u && RKG_VID_VENC_INTCLR == 0x028u &&
        RKG_VID_VENC_CORE_STATUS == 0x02Cu,
        "encoder control registers: int enable 0x020, int mask 0x024, int clear 0x028, status 0x02c");
  Check(RKG_VID_VENC_ST_COUNT == 10u && RKG_VID_VENC_ST_MASK == 0x000003FFu && RkgVidVencStBitNo[0] == 0u &&
        RkgVidVencStBitNo[9] == 9u,
        "encoder status: ten bits, bit0 (done) through bit9 (link error), mask 0x000003ff");
  Check(RKG_VID_VENC_ST_SAFE == 0x00000004u && RKG_VID_VENC_ST_WDG == 0x00000100u &&
        RKG_VID_VENC_INTMASK_WD == RKG_VID_VENC_ST_WDG,
        "the safe clear bit is bit2 (the soft reset polls it) and the watchdog bit is bit8 (also the value written to 0x024)");

  // 2. 认领判据：0x02C 为 0 时不认领（厂商的 ISR 在读数为 0 时返回 IRQ_NONE），非 0 时认领；表外的高位也认领——
  //    读数原样写回 0x028 就能撤掉电平线，认领比丢掉安全
  Check(RkgVidVencIrqClaim(0u) == 0u, "[board] 0x02c = 0 (cleared by the power-on chain): nothing to claim");
  Check(RkgVidVencIrqClaim(0xFFFFFFFFu) == 1u, "0x02c = 0xffffffff (unspecified reading) claims");
  for (I = 0u; I < RKG_VID_VENC_ST_COUNT; I++) {
    Check(RkgVidVencIrqClaim(1u << I) == 1u, "0x02c bit%u alone claims", (unsigned)I);
  }
  Check(RkgVidVencIrqClaim(1u << 20) == 1u,
        "0x02c with a bit above the table claims too: the read value goes back to 0x028 and lowers the line");

  // 3. 看门狗屏蔽（看门狗触发之后编码核仍在计时，不屏蔽会反复进中断）：bit8 置起时写 0x024 ← 0x100，未置起时
  //    不写。0x024 是整字写的逐位屏蔽（1 = 屏蔽）：写 0x100 之后寄存器就是 0x100，bit8 置 1，其余九位写 0。作业路径已把 0x024 写 0，因此这
  //    一笔只改到 bit8；链上 0x020 为 0，其余九位即使解屏蔽也不产生中断；上电链第 5 步与下电链第 3 步会重写 0x3FF
  Check(RkgVidVencWatchdogMask(0u) == 0u, "[board] 0x02c = 0: the watchdog is not masked, nothing is written to 0x024");
  Check(RkgVidVencWatchdogMask(RKG_VID_VENC_ST_WDG) == 0x00000100u,
        "0x02c bit8 alone (watchdog): mask bit8 only, 0x024 <- 0x100, so the encoder cannot raise it again");
  Check(RkgVidVencWatchdogMask(RKG_VID_VENC_ST_WDG | RKG_VID_VENC_ST_DONE) == 0x00000100u,
        "0x02c = done and watchdog: the same single bit is masked");
  Check(RkgVidVencWatchdogMask(RKG_VID_VENC_ST_MASK & ~RKG_VID_VENC_ST_WDG) == 0u,
        "0x02c with the other nine bits set: no mask write, only the watchdog bit is masked here");
  Check(RkgVidVencWatchdogMask(0xFFFFFFFFu) == 0x00000100u,
        "0x02c = 0xffffffff (unspecified reading): the watchdog bit is masked as well");
  Check(RKG_VID_VENC_IRQ_ALL == 0x000003FFu,
        "the full mask 0x3ff (power-on step 5, power-off step 3) covers the same ten bits");

  // 4. 解码表：十项按位号列出，表外（bit10 以上）不解，读数原样留在待处理位里
  N = RkgVidVencStBits(0u, Idx);
  Check(N == 0u, "[board] 0x02c = 0: no decode item");
  N = RkgVidVencStBits(RKG_VID_VENC_ST_DONE, Idx);
  Check(N == 1u && Idx[0] == 0u, "0x02c bit0: the done item only");
  N = RkgVidVencStBits(RKG_VID_VENC_ST_SAFE | RKG_VID_VENC_ST_WDG, Idx);
  Check(N == 2u && Idx[0] == 2u && Idx[1] == 8u,
        "0x02c = 0x104: safe clear done (item 2) and watchdog (item 8)");
  N = RkgVidVencStBits(0x000001E0u, Idx);
  Check(N == 4u && Idx[0] == 5u && Idx[3] == 8u,
        "0x02c = 0x1e0 (the vendor error mask: bus write full, write bus error, read bus error, watchdog): four items");
  N = RkgVidVencStBits(RKG_VID_VENC_ST_ERR, Idx);
  Check(N == 6u && Idx[0] == 4u && Idx[5] == 9u,
        "0x02c = 0x3f0: the six E items, stream overflow first and link error last");
  N = RkgVidVencStBits(RKG_VID_VENC_ST_MASK, Idx);
  Check(N == 10u && Idx[0] == 0u && Idx[9] == 9u, "0x02c = 0x3ff: all ten items, done first and link error last");
  N = RkgVidVencStBits(0xFFFFFFFFu, Idx);
  Check(N == 10u && Idx[0] == 0u && Idx[9] == 9u, "0x02c = 0xffffffff (unspecified reading): all ten items");
  N = RkgVidVencStBits(1u << 10, Idx);
  Check(N == 0u, "0x02c bit10 is outside the table: no decode item, the read value stays in the pending word");

  // 5. 解码项的名称与日志级别（DPC 写 "venc status bit <n> (<名称>)" 一行所用）：先逐项对照期望表，并核对 E 级的项
  //    正好是溢出与五个错误位；bit2（安全清除完成）虽被软复位轮询，仍是完成类，走 D
  for (I = 0u; I < RKG_VID_VENC_ST_COUNT; I++) {
    Check(strcmp(RkgVidVencStName[I], WantName[I]) == 0 && RkgVidVencStLevel(I) == WantLevel[I],
          "venc item %u (bit%u): name '%s' level %c, expect '%s' level %c", (unsigned)I,
          (unsigned)RkgVidVencStBitNo[I], RkgVidVencStName[I], RkgVidVencStLevel(I), WantName[I], WantLevel[I]);
    Check((RkgVidVencStLevel(I) == 'E') == (((1u << RkgVidVencStBitNo[I]) & RKG_VID_VENC_ST_ERR) != 0u),
          "venc item %u (bit%u): level E exactly when the bit is in the overflow and error mask 0x3f0", (unsigned)I,
          (unsigned)RkgVidVencStBitNo[I]);
  }
  Check(RkgVidVencStLevel(RKG_VID_VENC_ST_COUNT) == 'E',
        "an index outside the table is written at E level (defensive)");

  // 6. 两组 IOMMU：组 0 在组窗口 +0x00、组 1 在 +0x40，寄存器组是编码核的（RKG_VID_SP_VENC_MMU）。组内偏移与
  //    vdec0 相同：INT_STATUS +0x20、PAGE_FAULT_ADDR +0x0c、STATUS +0x04；故障的解释与计数项用同一个函数
  Check(RkgVidVencMmuBase[0] == 0x000u && RkgVidVencMmuBase[1] == 0x040u &&
        RkgVidVencMmuBank.Space == RKG_VID_SP_VENC_MMU && RkgVidVencMmuBank.Base == RkgVidVencMmuBase,
        "the encoder iommu groups sit at +0x00 and +0x40 of its group window, in the venc iommu register space");
  Check(RkgVidVencMmuBase[0] + RKG_VID_MMU_INT_STATUS == 0x020u &&
        RkgVidVencMmuBase[1] + RKG_VID_MMU_INT_STATUS == 0x060u &&
        RkgVidVencMmuBase[0] + RKG_VID_MMU_PAGE_FAULT == 0x00Cu &&
        RkgVidVencMmuBase[1] + RKG_VID_MMU_STATUS == 0x044u,
        "group registers: INT_STATUS 0x020 and 0x060, PAGE_FAULT_ADDR 0x00c, STATUS 0x044");
  RkgVidMmuFault(0u, 0x00000018u, 0u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_NONE && F.Write == 0u && F.Clear == 0u,
        "[board] a group with INT_STATUS 0 and STATUS 0x00000018: no fault");
  RkgVidMmuFault(RKG_VID_MMU_INT_PAGE, 0x00000018u, 0x10200000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_PAGE && F.Write == 0u && F.Iova == 0x10200000u && F.Clear == RKG_VID_MMU_INT_PAGE,
        "page fault read: kind page, no write bit, the iova is kept and only the claimed bit is cleared");
  RkgVidMmuFault(RKG_VID_MMU_INT_PAGE, 0x00000038u, 0x10201000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_PAGE && F.Write == 1u &&
        RkgVidIrqFaultKinds(&F) == (1u << RKG_VID_IRQ_KIND_PAGE_WR),
        "page fault write (STATUS bit5): counted as the write item of that group");
  RkgVidMmuFault(RKG_VID_MMU_INT_BOTH, 0x00000018u, 0x10202000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_BOTH && RkgVidIrqFaultKinds(&F) ==
        ((1u << RKG_VID_IRQ_KIND_PAGE_RD) | (1u << RKG_VID_IRQ_KIND_BUS)),
        "page fault and bus error together: both kinds are counted for that group");

  // 7. 标志与屏蔽的先后：按硬件入口实际调用的表核对。下电链与复位入口的头四笔（RkgVidVencSeqChainDown）先把两组
  //    INT_MASK 写 0、再 0x020 ← 0、0x024 ← 0x3FF，此后才清"编码在运行"；复位入口其后的失败出口两组屏蔽保持为 0
  //    （0x000 核对失败的那一条），成功之后置回标志才写 3（RkgVidVencSeqChainIrqOn）
  {
    VID_SIM  Sim;
    RKG_VID_VENC_RST Rst;
    RKG_VID_SEQ_FAIL Fail;
    uint32_t Base;

    Check(VidVencRstSetupRunning(&Sim) == 1 &&
          Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON &&
          Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON,
          "order setup: the encoder runs with both iommu masks at 3");
    Base = Sim.NWr;
    memset(&Fail, 0, sizeof(Fail));
    Check(RkgVidVencSeqChainDown(&VidSimCb, &Sim, &Fail) == 1u && Sim.NWr - Base == 4u,
          "order: the mask head (power-off chain steps 1 to 3, also the reset entry) is four writes");
    Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK, 0u) &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK, 0u),
          "order: both iommu masks are written to 0 first, while the running flag is still set");
    Check(VidWrIs(&Sim, Base + 2u, RKG_VID_SP_VENC, RKG_VID_VENC_INTEN, 0u) &&
          VidWrIs(&Sim, Base + 3u, RKG_VID_SP_VENC, RKG_VID_VENC_INTMASK, RKG_VID_VENC_IRQ_ALL),
          "order: then 0x020 <- 0 and 0x024 <- 0x3ff; only after these four writes is the flag cleared");
    Sim.Vec[RKG_VID_VENC_CORE_ID / 4u] = 0u;
    memset(&Rst, 0, sizeof(Rst));
    Check(RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst) == 0u && Rst.Stage == RKG_VID_VENC_RST_READ &&
          Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_OFF &&
          Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_OFF,
          "order: a reset that fails after the mask head (0x000 reads 0) leaves both iommu masks at 0 with the flag clear");
    Sim.Vec[RKG_VID_VENC_CORE_ID / 4u] = VID_VENC_CHAIN_HWID;
    memset(&Rst, 0, sizeof(Rst));
    Check(RkgVidVencRstRun(VID_VENC_RST_DTE, &VidSimCb, &Sim, &Rst) == 1u &&
          Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_OFF,
          "order: a successful reset reopens paging with the masks still 0 (the flag is set again before unmasking)");
    Check(RkgVidVencSeqChainIrqOn(&VidSimCb, &Sim, &Fail) == 1u &&
          Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON &&
          Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON,
          "order: the masks go back to 3 last, after the flag is set");
  }
}

// =====================================================================================================================
// VID-PLAT-RST av1（AV1 的复位入口与整卡复位，header-only video_av1_calc.h）：复位表之后的失败分类
//   （RkgVidAv1RstKind）与"失效"规则（RkgVidAv1RstMarksBroken）、复位表的失败撤销（RkgVidAv1SeqReset 在
//   第 2～4 步失败时按第 4 步的写值撤销复位线，第 1～4 步失败时再按第 5 步的写值撤销空闲请求）与整卡复位的动作次序（每个引擎按自己的动作清单
//   复位自己的单元）。复位表本身的逐子步对照在 TestVidAv1 的复位用例，探测
//   模式 2 的复位段在 TestVidAv1Probe 的用例里。AV1 还没有在开发板上过电：失败点取 reset/design.md 的"失败
//   处理"表与复位表、VSI 打开分页的实际偏移，swreg0 的无效读数按 0 与 0xFFFFFFFF。
// =====================================================================================================================

void
TestVidAv1Rst (void)
{
  VID_SIM Sim;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_RST_RUN Run;
  uint32_t Base;
  uint32_t Res;
  uint32_t Kind;
  uint32_t I;

  Section("VID-PLAT-RST av1");

  // 1. 复位之后失败的分类（RkgVidAv1RstKind）：复位表的失败点在 PMU 或 CRU，swreg0 的核对在解码器窗口，
  //    VSI 的重新打开在 VSI 窗口；设备级空目录的表页分配失败没有失败步。分类决定"失效"：只有前面三类标失效，
  //    分配失败不标（分页已关闭、标志为假，下一次复位或上电重试）
  memset(&Fail, 0, sizeof(Fail));                    // 表页分配失败：两个出参都不填，没有失败步
  Kind = RkgVidAv1RstKind(&Fail);
  Check(Kind == RKG_VID_AV1_RST_FAIL_ALLOC && RkgVidAv1RstMarksBroken(Kind) == 0u,
        "no fail step (an empty vsi directory allocation failure) classifies as ALLOC and does not mark av1 broken");
  Check(RKG_VID_AV1_RST_FAIL_ALLOC == 0u && RKG_VID_AV1_RST_FAIL_TBL == 1u &&
        RKG_VID_AV1_RST_FAIL_READ == 2u && RKG_VID_AV1_RST_FAIL_MMU == 3u,
        "the four failure kinds are 0 alloc, 1 reset table, 2 swreg0 check, 3 vsi paging");
  Check(RkgVidAv1RstMarksBroken(RKG_VID_AV1_RST_FAIL_TBL) == 1u &&
        RkgVidAv1RstMarksBroken(RKG_VID_AV1_RST_FAIL_READ) == 1u &&
        RkgVidAv1RstMarksBroken(RKG_VID_AV1_RST_FAIL_MMU) == 1u,
        "a reset table, a swreg0 check or a vsi paging failure marks av1 broken until the device restarts");
  Fail.Step = 1u;                                    // 复位表第 1 步的应答轮询超时
  Fail.Space = RKG_VID_SP_PMU;
  Fail.Off = RKG_VID_PMU_ACK;
  Fail.Expect = RKG_VID_AV1_REQ_BIT;
  Fail.Last = 0u;                                    // [board] AV1 没有读数：请求之后应答不置位
  Kind = RkgVidAv1RstKind(&Fail);
  Check(Kind == RKG_VID_AV1_RST_FAIL_TBL,
        "a PMU poll timeout on reset table step 1 classifies as the reset table");
  Fail.Step = 2u;                                    // 复位表第 2 步的拉住写读回不符
  Fail.Space = RKG_VID_SP_CRU;
  Fail.Off = RKG_VID_CRU_RST68;
  Fail.Expect = RKG_VID_AV1_RST_LINES;
  Fail.Last = 0u;                                    // 拉住写之后两位没有置起（设想值）
  Check(RkgVidAv1RstKind(&Fail) == RKG_VID_AV1_RST_FAIL_TBL,
        "a CRU read-back mismatch on reset table step 2 classifies as the reset table");
  Fail.Step = 1u;                                    // 复位之后的 swreg0 核对：项 1、解码器窗口 0x000
  Fail.Space = RKG_VID_SP_AV1DEC;
  Fail.Off = 0x000u;
  Fail.Expect = 0u;
  Fail.Last = 0u;                                    // 读 0：单元没有回到可编程状态
  Check(RkgVidAv1RstKind(&Fail) == RKG_VID_AV1_RST_FAIL_READ,
        "the swreg0 check failure (read 0) classifies as the swreg0 check");
  Fail.Last = 0xFFFFFFFFu;                           // 读 0xFFFFFFFF：未指定
  Check(RkgVidAv1RstKind(&Fail) == RKG_VID_AV1_RST_FAIL_READ,
        "the swreg0 check failure (read 0xffffffff) classifies as the swreg0 check too");
  Fail.Step = 6u;                                    // VSI 打开分页的最后一步：0x388 的打开位轮询
  Fail.Space = RKG_VID_SP_VSI;
  Fail.Off = RKG_VID_VSI_CTRL;
  Fail.Expect = RKG_VID_VSI_EN_BIT;
  Fail.Last = 0u;
  Check(RkgVidAv1RstKind(&Fail) == RKG_VID_AV1_RST_FAIL_MMU,
        "a vsi paging reopen failure at 0x388 classifies as the vsi paging");

  // 2. 复位表的失败撤销（模拟寄存器）：vdec0 上电链 18 笔与 AV1 上电 5 笔之后跑复位表。成功 4 笔、5 µs 延时
  //    一次、复位线撤销、总线撤出空闲；第 2 步的拉住写读回不符时补写第 4、5 步的写值（4 笔），复位线与空闲请求
  //    都回到 0；第 6 步的等撤出超时时第 4、5 步已执行，不再补写（4 笔）
  if (VidAv1Init(&Sim)) {
    Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE, "av1 reset setup: the av1 power-on table completes (res %u)", Res);
    if (Res == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      Res = RkgVidAv1SeqReset(&VidSimCb, &Sim, &Fail);
      Check(Res == 1u && Sim.NWr - Base == 4u && Sim.Delay5 == 1u,
            "the av1 reset table completes with 4 writes and one 5us delay (res %u)", Res);
      VidCheckWr(&Sim, Base, VidAv1RstWr, 4u, "av1 reset");
      Check(Sim.Cru[RKG_VID_CRU_RST68 / 4u] == 0u &&
            (Sim.Pmu[RKG_VID_PMU_IDLE / 4u] & RKG_VID_AV1_REQ_BIT) == 0u,
            "after the reset: both reset lines released and the bus out of idle");
    }
  }
  if (VidAv1Init(&Sim)) {
    Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE, "av1 reset hold-failure setup: the av1 power-on table completes (res %u)", Res);
    if (Res == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      Sim.CorruptWr = Base + 2u;                     // 复位段的第 2 笔写 = 拉住两根复位线
      Sim.CorruptXor = RKG_VID_AV1_RST_LINES;
      Res = RkgVidAv1SeqReset(&VidSimCb, &Sim, &Fail);
      Check(Res == 0u && Fail.Step == 2u && Fail.Space == RKG_VID_SP_CRU && Fail.Off == RKG_VID_CRU_RST68 &&
            Fail.Expect == RKG_VID_AV1_RST_LINES && Fail.Last == 0u && Sim.NWr - Base == 4u,
            "a failed hold write stops at step 2 and adds the two release-on-failure writes (4 writes)");
      Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REQ) &&
            VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_HOLD) &&
            VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_REL) &&
            VidWrIs(&Sim, Base + 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL),
            "the release-on-failure writes are the fourth and the fifth steps' values, after the hold write");
      Check(Sim.Cru[RKG_VID_CRU_RST68 / 4u] == 0u && (Sim.Pmu[RKG_VID_PMU_REQ / 4u] & RKG_VID_AV1_REQ_BIT) == 0u,
            "the failed reset does not leave the unit held in reset nor the idle request asserted");
    }
  }
  if (VidAv1Init(&Sim)) {
    Res = RkgVidAv1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE, "av1 reset exit-timeout setup: the av1 power-on table completes (res %u)", Res);
    if (Res == RKG_VID_SEQ_DONE) {
      Base = Sim.NWr;
      VidSimFreeze(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_ACK, RKG_VID_AV1_REQ_BIT);   // 等撤出等不到
      Res = RkgVidAv1SeqReset(&VidSimCb, &Sim, &Fail);
      Check(Res == 0u && Fail.Step == 6u && Sim.NWr - Base == 4u,
            "a step-6 exit timeout adds no write (the release already read back at step 4): 4 writes, res %u", Res);
      Check(Sim.Cru[RKG_VID_CRU_RST68 / 4u] == 0u,
            "after the step-6 timeout the reset lines stay released");
    }
  }

  // 3. 整卡复位的次序：每个在运行的引擎按自己的动作清单复位，AV1 的单元复位是引擎 1 清单的第 2 步，不接在 vdec0 的
  //    复位里
  Run.Steps = RkgVidRstActions(RKG_VID_RST_WHY_ADAPTER, &Run);
  Check(Run.Steps == RKG_VID_RST_ACT_TOTAL && Run.Act[0] == RKG_VID_RST_ACT_QUEUE &&
        Run.Act[1] == RKG_VID_RST_ACT_UNIT && Run.Act[2] == RKG_VID_RST_ACT_MASK &&
        Run.Act[3] == RKG_VID_RST_ACT_SHAD && Run.Act[5] == RKG_VID_RST_ACT_PUMP && Run.Pf == 0u,
        "adapter reset: queue, unit reset (each engine resets its own unit), mask, shadow, unblock, pump");
  for (I = 0u; I < RKG_VID_RST_WHY_COUNT; I++) {
    RkgVidRstActionsEng(RKG_VID_ENGINE_AV1, I, &Run);
    if (Run.Act[1] != RKG_VID_RST_ACT_UNIT) {
      break;
    }
  }
  Check(I == RKG_VID_RST_WHY_COUNT,
        "every reset reason runs the av1 unit reset at step 2 of engine 1's own list, not inside the vdec0 reset");

  // 4. 探测模式的失败阶段（VID-PLAT-DIAG 的出参）：模式 2 追加 15（复位表或 swreg0 核对）与 16（VSI 重新
  //    打开分页）；表页分配失败只写 16、没有失败步。模式 2 的收下判据在 TestVidDiag 的 6e 用例
  Check(RKGPU_VID_PROBE_STAGE_AV1_RESET == 15u && RKGPU_VID_PROBE_STAGE_AV1_MMU == 16u,
        "probe stages 15 (av1 reset or the swreg0 check) and 16 (the vsi paging reopen) follow stage 14");
  Check(RKGPU_VID_PROBE_STAGE_VENC_PWRCHK == 17u && RKGPU_VID_PROBE_STAGE_VENC_UP == 18u &&
        RKGPU_VID_PROBE_STAGE_VENC_CHK1 == 19u && RKGPU_VID_PROBE_STAGE_VENC_UP1 == 20u &&
        RKGPU_VID_PROBE_STAGE_VENC_ACCCHK == 21u && RKGPU_VID_PROBE_STAGE_VENC_READ == 22u &&
        RKGPU_VID_PROBE_STAGE_VENC_DOWN1 == 23u && RKGPU_VID_PROBE_STAGE_VENC_DOWN0 == 24u &&
        RKGPU_VID_PROBE_STAGE_VENC_ROLLBACK == 25u,
        "probe stages 17..25 are the encoder units: power-on check, core 0 up, core 1 check, core 1 up, "
        "access check, read, core 1 down, core 0 down, rollback");
}

// =====================================================================================================================
// VID-PLAT-IRQ（中断分派）：两组 INT_MASK 的开关表、"屏蔽与标志的先后"的状态表、vdec0 的 0x380 状态位的解码与
//   故障的计数项（header-only video_calc.h；video_hw.c 的 RkgVidIsr 与 RkgVidDpc 用同一份纯代码；hw.c 的 ISR
//   与 DPC 经 video_hw.c 的 RkgVidIsrAll、RkgVidDpcAll 按次序表调到这两个函数）。规则见 docs\video\platform\interrupts\design.md。
//   真实输入取开发板读数：两组的 INT_STATUS 为 0、STATUS 为 0x00000018（没有中断、没有未处理的
//   页错误）；vdec0 的 0x380 在复位之后由硬复位的步骤表写 0。另加设想的页错误（读与写各一组）、总线读错误、
//   两位同时置起，以及 0x380 的就绪与软复位就绪。
// =====================================================================================================================

void
TestVidIrq (void)
{
  RKG_VID_IRQ_ORDER St;
  RKG_VID_MMU_FAULT F;
  uint32_t          Idx[RKG_VID_VDEC0_ST_COUNT];
  uint32_t          Ok;
  uint32_t          N;
  uint32_t          I;

  Section("VID-PLAT-IRQ");

  // 1. 两组 INT_MASK 的开关（design.md 的"屏蔽与标志的先后"）：上电链的第 9 步写页错误与总线错两位，下电链的第 1 步
  //    写 0；组 0 在窗口 0x71c、组 1 在 0x75c（组基址 +0x1c），每笔写入之后读回整字
  Check(RKG_VID_IRQ_MASK_ON == RKG_VID_MMU_INT_BOTH && RKG_VID_MMU_INT_BOTH == 3u && RKG_VID_IRQ_MASK_OFF == 0u,
        "mask values: 0 masks both bits, 3 is the page fault and bus error pair (RKG_VID_MMU_INT_BOTH)");
  Ok = 1u;
  for (I = 0u; I < RKG_VID_SEQ_IRQ_MASK_STEPS; I++) {
    if ((uint32_t)RkgVidSeqIrqOn[I].No != 9u || RkgVidSeqIrqOn[I].Op != RKG_VID_SEQ_WRITE ||
        RkgVidSeqIrqOn[I].Space != RKG_VID_SP_VDEC0 || RkgVidSeqIrqOn[I].IfRec0 != 0u ||
        RkgVidSeqIrqOn[I].Off != 0x71Cu + 0x40u * I || RkgVidSeqIrqOn[I].Val != RKG_VID_IRQ_MASK_ON ||
        RkgVidSeqIrqOn[I].Mask != 0xFFFFFFFFu || RkgVidSeqIrqOn[I].Expect != RKG_VID_IRQ_MASK_ON ||
        RkgVidSeqIrqOn[I].RdOff != 0u) {
      Ok = 0u;
    }
    if ((uint32_t)RkgVidSeqIrqOff[I].No != 1u || RkgVidSeqIrqOff[I].Op != RKG_VID_SEQ_WRITE ||
        RkgVidSeqIrqOff[I].Space != RKG_VID_SP_VDEC0 || RkgVidSeqIrqOff[I].IfRec0 != 0u ||
        RkgVidSeqIrqOff[I].Off != 0x71Cu + 0x40u * I || RkgVidSeqIrqOff[I].Val != 0u ||
        RkgVidSeqIrqOff[I].Mask != 0xFFFFFFFFu || RkgVidSeqIrqOff[I].Expect != 0u ||
        RkgVidSeqIrqOff[I].RdOff != 0u) {
      Ok = 0u;
    }
  }
  Check(RKG_VID_SEQ_IRQ_MASK_STEPS == RKG_VID_MMU_GROUPS && Ok == 1u,
        "mask tables: one row per group (0x71c then 0x75c), step 9 writes 3 and step 1 writes 0, read back the whole word");

  // 2. "屏蔽与标志的先后"的状态表：上电链（屏蔽 0 → 置标志 → 开两位）与下电链（屏蔽 0 → 清标志）逐步合法，不变量
  //    "屏蔽非 0 时标志必为真"在每一步之后成立
  St.Running = 0u;
  St.Mask = RKG_VID_IRQ_MASK_OFF;
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_OPEN_PAGING, &St) == 1u && St.Running == 0u &&
        St.Mask == RKG_VID_IRQ_MASK_OFF,
        "order up step 1: open paging writes the mask to 0, the flag is still clear");
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_SET_RUNNING, &St) == 1u && St.Running == 1u &&
        St.Mask == RKG_VID_IRQ_MASK_OFF,
        "order up step 2: set the running flag, the mask is still 0 so no video interrupt can arrive");
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_UNMASK, &St) == 1u && St.Running == 1u &&
        St.Mask == RKG_VID_IRQ_MASK_ON,
        "order up step 3: open the two bits last, every arriving interrupt is claimed by the ISR");
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_MASK, &St) == 1u && St.Running == 1u &&
        St.Mask == RKG_VID_IRQ_MASK_OFF,
        "order down step 1: mask both bits first, no new video interrupt after this");
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_CLEAR_RUNNING, &St) == 1u && St.Running == 0u &&
        St.Mask == RKG_VID_IRQ_MASK_OFF,
        "order down step 2: clear the flag after masking, the ISR in flight has already finished");
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_OPEN_PAGING, &St) == 1u && St.Running == 0u &&
        St.Mask == RKG_VID_IRQ_MASK_OFF,
        "order: the next power-on chain starts again from a masked, stopped unit");
  St.Running = 0u;
  St.Mask = RKG_VID_IRQ_MASK_OFF;
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_UNMASK, &St) == 0u && St.Mask == RKG_VID_IRQ_MASK_OFF,
        "order: opening the mask before the flag is refused (the interrupt would be dropped while the flag is clear)");
  St.Running = 1u;
  St.Mask = RKG_VID_IRQ_MASK_ON;
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_CLEAR_RUNNING, &St) == 0u && St.Running == 1u &&
        St.Mask == RKG_VID_IRQ_MASK_ON,
        "order: clearing the flag before masking is refused (the last interrupt before the mask would be dropped)");
  Check(RkgVidIrqOrderStep(&St, RKG_VID_IRQ_EV_OPEN_PAGING, &St) == 0u && St.Mask == RKG_VID_IRQ_MASK_ON,
        "order: reopening paging with the mask still open is refused");
  Check(RkgVidIrqOrderStep(&St, 5u, &St) == 0u && St.Running == 1u && St.Mask == RKG_VID_IRQ_MASK_ON,
        "order: an event outside the table changes nothing and is refused");

  // 3. vdec0 的 0x380 状态位（bit2～bit9）：复位之后读 0；就绪与 CABAC 完成两项；bit1～bit9 全置；只有 bit0、bit1
  //    时没有状态位（这两位只用来认领）
  Check(RKG_VID_VDEC0_ST_FIRST == 2u && RKG_VID_VDEC0_ST_COUNT == 8u && RKG_VID_VDEC0_ST_MASK == 0x000003FCu,
        "vdec0 status: eight bits, bit2 through bit9 (mask 0x000003fc)");
  N = RkgVidVdec0StBits(0x00000000u, Idx);
  Check(N == 0u, "[board] vdec0 status 0x380 = 0 after the reset: no status bit is set");
  N = RkgVidVdec0StBits(0x00000104u, Idx);
  Check(N == 2u && Idx[0] == 0u && Idx[1] == 6u,
        "vdec0 status: bit2 and bit8 -> ready (item 0) and CABAC end (item 6)");
  N = RkgVidVdec0StBits(0x000003FEu, Idx);
  Check(N == 8u && Idx[0] == 0u && Idx[7] == 7u,
        "vdec0 status: bit1 through bit9 -> all eight items, the ready item first");
  N = RkgVidVdec0StBits(0x00000003u, Idx);
  Check(N == 0u, "vdec0 status: bit0 and bit1 are the interrupt and its raw state, not status bits");

  // 4. 故障的计数项：页错误读、页错误写、总线读错误各一项；两位同时置起时两项都计
  RkgVidMmuFault(0u, 0x00000018u, 0u, &F);
  Check(RkgVidIrqFaultKinds(&F) == 0u,
        "[board] the board's idle reading (INT_STATUS 0, STATUS 0x00000018) counts no fault");
  RkgVidMmuFault(RKG_VID_MMU_INT_PAGE, 0x00000018u, 0x12345000u, &F);
  Check(RkgVidIrqFaultKinds(&F) == (1u << RKG_VID_IRQ_KIND_PAGE_RD),
        "counters: page fault without STATUS bit5 -> the read page fault counter only");
  RkgVidMmuFault(RKG_VID_MMU_INT_PAGE, 0x00000038u, 0x12345000u, &F);
  Check(RkgVidIrqFaultKinds(&F) == (1u << RKG_VID_IRQ_KIND_PAGE_WR),
        "counters: page fault with STATUS bit5 -> the write page fault counter only");
  RkgVidMmuFault(RKG_VID_MMU_INT_BUS, 0x00000018u, 0x0000A000u, &F);
  Check(RkgVidIrqFaultKinds(&F) == (1u << RKG_VID_IRQ_KIND_BUS),
        "counters: bus read error -> the bus error counter only");
  RkgVidMmuFault(RKG_VID_MMU_INT_BOTH, 0x00000018u, 0x0000B000u, &F);
  Check(RkgVidIrqFaultKinds(&F) == ((1u << RKG_VID_IRQ_KIND_PAGE_RD) | (1u << RKG_VID_IRQ_KIND_BUS)),
        "counters: both bits set with a read -> the read page fault and the bus error counters");
  RkgVidMmuFault(RKG_VID_MMU_INT_BOTH, 0x00000038u, 0x0000B000u, &F);
  Check(RkgVidIrqFaultKinds(&F) == ((1u << RKG_VID_IRQ_KIND_PAGE_WR) | (1u << RKG_VID_IRQ_KIND_BUS)),
        "counters: both bits set with a write -> the write page fault and the bus error counters");

  // 5. 视频中断的登记路数与登记行（video_hw.c 的 RkgVidIrqResource 逐路登记，RkgVidIrqResReport 按路数选写哪一行）：
  //    路数取已登记的最大索引加 1，四张表现出的路数是 2（只有 vdec0 的旧表）、4（并入编码核之前的表）、10
  //    （十路齐全，没有 vdec1 的表）与 12（再加 vdec1 的一对）；没有视频中断时不写，其余路数按表配漏写一行 W
  Check(RKG_VID_IRQ_RES_VDEC0 == 2u && RKG_VID_IRQ_RES_AV1 == 4u && RKG_VID_IRQ_RES_ALL == 10u &&
        RKG_VID_IRQ_RES_VDEC1 == 12u,
        "irq resources: the four counts of the tables are 2 (vdec0), 4 (with av1), 10 (ten in all) "
        "and 12 (with vdec1)");
  N = 0u;
  for (I = 0u; I <= 1u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == RKG_VID_IRQ_RES_VDEC0 && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_VDEC0,
        "irq resources: resources 1 and 2 (the older table) -> 2 entries, the two-way line");
  for (; I <= 3u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == RKG_VID_IRQ_RES_AV1 && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_AV1,
        "irq resources: resources 3 and 4 (av1) -> 4 entries, the four-way line");
  for (; I <= 9u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == RKG_VID_IRQ_RES_ALL && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_ALL,
        "irq resources: resources 5 through 10 (the encoders) -> 10 entries, the ten-way line");
  for (; I <= 11u; I++) {
    N = RkgVidIrqResCount(N, I);
  }
  Check(N == RKG_VID_IRQ_RES_VDEC1 && RkgVidIrqResLine(N) == RKG_VID_IRQ_LINE_VDEC1,
        "irq resources: resources 11 and 12 (vdec1, at the end of the table) -> 12 entries, the twelve-way line");
  Check(RkgVidIrqResCount(10u, 3u) == 10u && RkgVidIrqResLine(0u) == RKG_VID_IRQ_LINE_NONE &&
        RkgVidIrqResLine(1u) == RKG_VID_IRQ_LINE_BAD && RkgVidIrqResLine(8u) == RKG_VID_IRQ_LINE_BAD &&
        RkgVidIrqResLine(11u) == RKG_VID_IRQ_LINE_BAD && RkgVidIrqResLine(13u) == RKG_VID_IRQ_LINE_BAD,
        "irq resources: a later lower index does not shrink the count; 0 writes no line, 1, 8, 11 and 13 are reported");
}

// =====================================================================================================================
// VID-MMU-SHAD（影子页表）：头注见文件开头。表页与 GPU 页表的访问换成模拟回调，跑 video_calc.h 的同一份同步引擎。
//   模拟表页池 8 张（目录与页表页都从它拿），模拟 GPU 页表 6 张（按物理地址登记，没登记的地址读失败，等于物理
//   内存表里没有那张表页）。地址取开发板实测的一组：物理地址 0x44BF1D000 编码后是 0x4BF1D401、DTE_ADDR 读回
//   0x4BF1D400；预留区取板上实测的起点 0x200000、长度 256 MiB。
//   一个进程最多两份影子（第 2 版与 VSI）：同步计划与释放次序的用例用两个引擎跑同一组回调，核对两份的先后。
// =====================================================================================================================
RKG_VID_SHAD ShadS;
static RKG_VID_SHAD ShadS2;                      // 第二份影子（VSI）：释放次序的用例用
static uint32_t     ShadPg[SHAD_MOCK_PAGES][RKG_VID_SHAD_PT_ENTRIES];
static uint64_t     ShadPgPa[SHAD_MOCK_PAGES];
uint32_t     ShadPgUsed;
static uint32_t     ShadPgFreed;
static uint64_t     ShadFreePa[SHAD_MOCK_PAGES + 2u];   // 还页的次序（case 18 核对两份影子的先后）
static uint32_t     ShadFreeN;
static uint64_t     ShadTab[SHAD_MOCK_TABLES][RKG_VID_SHAD_GPU_ENTRIES];
static uint64_t     ShadTabPa[SHAD_MOCK_TABLES];

// 表页回调：从池里取一张（池空了就是分配失败，返回码按 STATUS_INSUFFICIENT_RESOURCES 记）
static uint32_t
ShadMockAlloc (void *Ctx, volatile uint32_t **Cpu, uint64_t *Pa, int32_t *Status)
{
  (void)Ctx;
  if (ShadPgUsed == SHAD_MOCK_PAGES) {
    if (Status != NULL) {
      *Status = (int32_t)0xC000009Au;                 // STATUS_INSUFFICIENT_RESOURCES
    }
    return 0u;
  }
  *Cpu = ShadPg[ShadPgUsed];
  *Pa = ShadPgPa[ShadPgUsed];
  ShadPgUsed++;
  return 1u;
}

// 释放回调：只记次数与次序（引擎本身不还表页；还给表页缓存发生在 vmmu.c 的释放里）
static void
ShadMockFree (void *Ctx, volatile uint32_t *Cpu, uint64_t Pa)
{
  (void)Ctx;
  (void)Cpu;
  if (ShadFreeN < (uint32_t)(sizeof(ShadFreePa) / sizeof(ShadFreePa[0]))) {
    ShadFreePa[ShadFreeN] = Pa;
  }
  ShadFreeN++;
  ShadPgFreed++;
}

// 读表回调：只认登记过的表页物理地址，其余按读失败（物理内存表里没有它）
static uint32_t
ShadMockRead (void *Ctx, uint64_t Pa, void *Buf)
{
  uint32_t I;

  (void)Ctx;
  for (I = 0u; I < SHAD_MOCK_TABLES; I++) {
    if (Pa != 0ull && ShadTabPa[I] == Pa) {
      memcpy(Buf, ShadTab[I], sizeof(ShadTab[I]));
      return 1u;
    }
  }
  return 0u;
}

// 登记一张模拟 GPU 页表，返回它在数组里的下标（表不够时回 SHAD_MOCK_TABLES）
static uint32_t
ShadMockTable (uint64_t Pa)
{
  uint32_t I;

  for (I = 0u; I < SHAD_MOCK_TABLES; I++) {
    if (ShadTabPa[I] == 0ull) {
      ShadTabPa[I] = Pa;
      memset(ShadTab[I], 0, sizeof(ShadTab[I]));
      return I;
    }
  }
  return SHAD_MOCK_TABLES;
}

// 清项的通知（video_calc.h 的 RKG_VID_SHAD.Zap）：同步引擎每清掉一项调一次，vmmu.c 在这里攒批、按 IOVA 清 TLB。
//   用例只记下收到的地址与次数
static uint64_t ShadZapSeen[8];
static uint32_t ShadZapN;

static void
ShadZapRecord (void *Ctx, uint64_t Va)
{
  (void)Ctx;
  if (ShadZapN < (uint32_t)(sizeof(ShadZapSeen) / sizeof(ShadZapSeen[0]))) {
    ShadZapSeen[ShadZapN] = Va;
  }
  ShadZapN++;
}

// 每个用例之前：清空模拟表与表页池，用池里第一张作目录重新初始化
void
ShadReset (void)
{
  RKG_VID_SHAD_OPS Ops;
  uint32_t         I;

  memset(ShadPg, 0, sizeof(ShadPg));
  memset(ShadTab, 0, sizeof(ShadTab));
  for (I = 0u; I < SHAD_MOCK_PAGES; I++) {
    ShadPgPa[I] = SHAD_DIR_PA + (uint64_t)I * RKG_VID_SHAD_PAGE;
  }
  for (I = 0u; I < SHAD_MOCK_TABLES; I++) {
    ShadTabPa[I] = 0ull;
  }
  ShadPgFreed = 0u;
  ShadFreeN = 0u;
  memset(ShadFreePa, 0, sizeof(ShadFreePa));
  Ops.Ctx = NULL;
  Ops.PageAlloc = ShadMockAlloc;
  Ops.PageFree = ShadMockFree;
  Ops.TableRead = ShadMockRead;
  ShadPgUsed = 1u;                                   // 目录占第一张
  memset(&ShadS, 0, sizeof(ShadS));
  memset(&ShadS2, 0, sizeof(ShadS2));
  RkgVidShadInit(&ShadS, ShadPg[0], SHAD_DIR_PA, &Ops);
}

// 叶表里的一项：有效页描述符（低 2 位是 3）
uint64_t
ShadPage (uint64_t Pa)
{
  return Pa | RKG_VID_SHAD_DESC_TYPE;
}

// 按一种表格式跑同一组 GPU 页表的首次填充、叶级、上级（重走）与释放，逐项核对影子里的编码。同一份输入与同一份
//   代码在两种格式下各跑一遍，期望值不同只在编码处：V2 的页表项把高 8 位拆成两个半字节（开发板实测的
//   0x4BF1D407 与 0x52641107），VSI 把 [39:32] 合成一个半字节放 [11:4]、属性位只有有效与可写
//   （docs\video\iommu\vsi-iommu\design.md 的"表项编码"：0x4BF1D045 与 0x52641015）。目录项指向的页表页都在
//   池里（0x91001000 起），两种格式的编码同值。
static void
ShadRunFmt (uint32_t Fmt)
{
  RKG_VID_SHAD_RES Res;
  uint64_t          Leaf[RKG_VID_SHAD_GPU_ENTRIES];
  uint32_t          T;
  uint32_t          I;
  uint32_t          Freed = 0u;
  uint32_t          PtBefore;
  const char       *Name = (Fmt == RKG_VID_SHAD_FMT_VSI) ? "VSI" : "V2";
  uint32_t          Fill = (Fmt == RKG_VID_SHAD_FMT_VSI) ? 0x4BF1D045u : 0x4BF1D407u;
  uint32_t          Board = (Fmt == RKG_VID_SHAD_FMT_VSI) ? 0x52641015u : 0x52641107u;
  uint32_t          UpperEnt = (Fmt == RKG_VID_SHAD_FMT_VSI) ? 0x4BF1E045u : 0x4BF1E407u;
  RKG_VID_SHAD_REL_PLAN Rel;

  ShadReset();
  ShadS.Fmt = Fmt;
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));

  // 1. 首次填充：根表起四级走到叶（与第 12 项同一组表），页表页取池里的第二张 0x91001000
  T = ShadMockTable(0x44BF0000ull);
  ShadTab[T][0] = ShadPage(0x44BF1000ull);
  T = ShadMockTable(0x44BF1000ull);
  ShadTab[T][0] = ShadPage(0x44BF2000ull);
  T = ShadMockTable(0x44BF2000ull);
  ShadTab[T][0] = ShadPage(0x44BF3000ull);
  T = ShadMockTable(0x44BF3000ull);
  ShadTab[T][0] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadFill(&ShadS, 0x44BF0000ull, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 1u && Res.Pages == 1u &&
        Res.Walked == 512u && ShadS.PtCount == 1u && ShadS.Pt[0] != NULL && ShadS.Pt[0][0] == Fill,
        "%s fill: the same four-level walk mirrors va 0 as 0x%08x (the format's page table entry)", Name, Fill);
  Check(ShadS.PtPa[0] == 0x91001000ull && ShadS.Dir[0] == 0x91001001ull,
        "%s fill: directory entry 0 points at the new page table page 0x91001000 as 0x91001001", Name);

  // 2. 叶级：开发板第一个作业的数据区第一页（描述符 0x60000152641f47，物理页 0x1_5264_1000）落在目录 64 /
  //    页表项 512
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = 0x60000152641F47ull;
  Check(RkgVidShadLeaf(&ShadS, 0x10200000ull, 0u, 1u, Leaf, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 1u &&
        Res.Pages == 1u && ShadS.PtCount == 2u && ShadS.Pt[64] != NULL && ShadS.Pt[64][512] == Board &&
        ShadS.Dir[64] == 0x91002001ull,
        "%s leaf: the board page 0x1_5264_1000 is mirrored at directory 64 / pte 512 as 0x%08x", Name, Board);

  // 3. 上级置有效（重走）：Level 1 的一项覆盖 2 MiB（首项的下标是 2），从它指向的叶表起重走
  T = ShadMockTable(0x44BF4000ull);
  ShadTab[T][0] = ShadPage(0x44BF1E000ull);
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[2] = ShadPage(0x44BF4000ull);
  Check(RkgVidShadUpper(&ShadS, 0x400000ull, 2u, 1u, 1u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Walked == 512u &&
        Res.Pages == 1u && ShadS.PtCount == 3u && ShadS.Pt[1][0] == UpperEnt && ShadS.Dir[1] == 0x91003001ull,
        "%s upper valid: the rewalk writes the same page as 0x%08x (directory 1 / pte 0)", Name, UpperEnt);

  // 4. 释放：按 RkgVidShadRelPlan 的两步还页（页表页、目录）；页数对得上、那一份回调收到每一张
  PtBefore = ShadS.PtCount;
  Rel = RkgVidShadRelPlan(1u, 0u);
  Freed = 0u;
  for (I = 0u; I < Rel.Count; I++) {
    RkgVidShadFreeStep(&ShadS, NULL, 0ull, Rel.Stage[I], &Freed);
  }
  Check(Freed == PtBefore && ShadPgFreed == Freed + 1u,
        "%s release: %u page table pages and the directory are returned (the two steps of the release table)", Name, Freed);
}

void
TestVidShad (void)
{
  RKG_VID_SHAD_RES       Res;
  RKG_VID_SHAD_PLAN      Plan;
  RKG_VID_SHAD_SET_PLAN  Sets;
  RKG_VID_SHAD_REL_PLAN  Rel;
  RKG_VID_SHAD_SLOT      Slot;
  uint64_t               Leaf[RKG_VID_SHAD_GPU_ENTRIES];
  volatile uint32_t     *Pta;
  uint32_t               Freed;
  uint32_t               T;
  uint32_t               I;

  Section("VID-MMU-SHAD");

  // 0. 表项的编码与解码：开发板实测的一组。写 0x4BF1D401 读回 0x4BF1D400（硬件只保存 [31:4]），解码回
  //    0x44BF1D000；影子的表项属性位一律置有效、可读与可写
  Check(RkgVidMmuEnt(0x44BF1D000ull, RKG_VID_MMU_ENT_VALID) == 0x4BF1D401u,
        "entry: the board address 0x4_4BF1_D000 with the valid bit is 0x4BF1D401 (what the board wrote into DTE_ADDR)");
  Check((RkgVidMmuEnt(0x44BF1D000ull, RKG_VID_MMU_ENT_VALID) & RKG_VID_MMU_DTE_RD_MASK) == 0x4BF1D400u &&
        RkgVidMmuEntPa(0x4BF1D400u) == 0x44BF1D000ull,
        "entry: the board reads 0x4BF1D400 back (only [31:4] is kept) and it decodes to the same physical address");
  Check(RkgVidMmuEnt(0x44BF1D000ull, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE) ==
        0x4BF1D407u && RkgVidMmuEntPa(0x4BF1D407u) == 0x44BF1D000ull,
        "entry: the shadow entry sets valid, readable and writable -> 0x4BF1D407 for the same address");

  // 1. 三条范围条件与槽号换算
  Check(RkgVidShadAllow(0ull, 0ull, 0ull) == 1u && RkgVidShadAllow(0xFFDFFFFFull, 0ull, 0ull) == 1u &&
        RkgVidShadAllow(0xFFE00000ull, 0ull, 0ull) == 0u && RkgVidShadAllow(0xFFFFFFFFull, 0ull, 0ull) == 0u &&
        RkgVidShadAllow(0x100000000ull, 0ull, 0ull) == 0u,
        "range: below 0xFFE00000 and below 4 GiB is allowed; the top 2 MiB and 4 GiB and above are not");
  Check(RkgVidShadAllow(SHAD_RESV_START - RKG_VID_SHAD_PAGE, SHAD_RESV_START, SHAD_RESV_SIZE) == 1u &&
        RkgVidShadAllow(SHAD_RESV_START, SHAD_RESV_START, SHAD_RESV_SIZE) == 0u &&
        RkgVidShadAllow(SHAD_RESV_START + SHAD_RESV_SIZE - RKG_VID_SHAD_PAGE, SHAD_RESV_START, SHAD_RESV_SIZE) == 0u &&
        RkgVidShadAllow(SHAD_RESV_START + SHAD_RESV_SIZE, SHAD_RESV_START, SHAD_RESV_SIZE) == 1u,
        "range: the reservation [0x200000, 0x10200000) is excluded at both ends (the board's 256 MiB)");
  Slot = RkgVidShadSlot(0xFFFFFFFFull);
  Check(Slot.Ok == 1u && Slot.Dir == 1023u && Slot.Pte == 1023u,
        "slot: va 0xFFFFFFFF (4 GiB - 1) is directory 1023 / pte 1023, the last slot of the directory");
  Slot = RkgVidShadSlot(0x3FFFFFFFull);
  Check(Slot.Ok == 1u && Slot.Dir == 255u && Slot.Pte == 1023u,
        "slot: va 0x3FFFFFFF (1 GiB - 1) is directory 255 / pte 1023; only 0xFFFFFFFF reaches 1023 / 1023");
  Slot = RkgVidShadSlot(0x100000000ull);
  Check(Slot.Ok == 0u, "slot: va 0x1_0000_0000 is outside the directory (Ok 0)");

  // 2. 同步计划：预留区把范围切成两段，0xFFE00000 与 4 GiB 各截断一次
  Check(RkgVidShadPlan(0x1FF000ull, 4u, SHAD_RESV_START, SHAD_RESV_SIZE, &Plan) == 1u && Plan.Parts == 1u &&
        Plan.Part[0].Index == 0u && Plan.Part[0].Count == 1u && Plan.Clipped == 0u,
        "plan: va 0x1FF000 + 4 entries across the reservation start -> one part, entry 0 only");
  Check(RkgVidShadPlan(0x1FF000ull, 4u, SHAD_RESV_START, 0x1000ull, &Plan) == 2u && Plan.Parts == 2u &&
        Plan.Part[0].Index == 0u && Plan.Part[0].Count == 1u && Plan.Part[1].Index == 2u && Plan.Part[1].Count == 2u,
        "plan: a 4 KiB reservation at 0x200000 splits the range into two parts (entry 0, then entries 2-3)");
  Check(RkgVidShadPlan(0xFFDFF000ull, 4u, 0ull, 0ull, &Plan) == 1u && Plan.Parts == 1u && Plan.Part[0].Count == 1u &&
        Plan.Clipped == 1u,
        "plan: va 0xFFDFF000 + 4 entries across 0xFFE00000 -> entry 0 only, clipped");
  Check(RkgVidShadPlan(0xFFE00000ull, 1u, 0ull, 0ull, &Plan) == 0u && Plan.Parts == 0u && Plan.Clipped == 1u,
        "plan: va 0xFFE00000 is the first page above the limit -> nothing to sync, clipped");
  Check(RkgVidShadPlan(0xFFFFF000ull, 4u, 0ull, 0ull, &Plan) == 0u && Plan.Parts == 0u && Plan.Clipped == 1u,
        "plan: va 0xFFFFF000 + 4 entries across 4 GiB -> nothing to sync, clipped");
  Check(RkgVidShadIdxOk(0x400000ull, 0u, 0u) == 1u && RkgVidShadIdxOk(0x400000ull, 2u, 0u) == 1u &&
        RkgVidShadIdxOk(0x4BF000ull, 0u, 5u) == 0u,
        "index: va 0x400000 agrees with start index 0 at level 0 and level 2; va 0x4BF000 does not agree with index 5");

  // 3. 叶级写入：512 项从 0x400000 起（叶表基址、起始下标 0），第 0 项有效、物理地址 0x44BF1D000
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 512u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Mismatch == 0u &&
        Res.Pages == 1u && Res.Cleared == 511u && ShadS.PtCount == 1u,
        "leaf: 512 entries from va 0x400000 (level 0, start index 0): 1 page written, 511 entries zeroed");
  Check(ShadS.PtCount == 1u && ShadS.Pt[1] != NULL && ShadS.Pt[1][0] == 0x4BF1D407u && ShadS.Pt[1][1] == 0u,
        "leaf: va 0x400000 lands in directory 1 / pte 0 as 0x4BF1D407; the next pte stays 0");
  Check(ShadS.Dir[1] == RkgVidMmuEnt(ShadS.PtPa[1], RKG_VID_MMU_ENT_VALID) &&
        ShadS.PtPa[1] == SHAD_DIR_PA + RKG_VID_SHAD_PAGE,
        "leaf: directory entry 1 points at the new page table page (the second page of the pool)");
  memset(&Res, 0, sizeof(Res));
  Leaf[0] = 0ull;
  Check(RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 512u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Pages == 0u &&
        Res.Cleared == 512u && ShadS.Pt[1][0] == 0u,
        "leaf, invalid entry: the same record with an invalid entry 0 writes 0 over the mapped page (no stale mapping)");

  // 3b. 范围越过叶表的 512 项：按 512 截断并置 Clipped（0x1FE000 是叶表的第 510 项，只剩两项）
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[510] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x1FE000ull, 510u, 4u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Clipped == 1u &&
        Res.Pages == 1u && Res.Cleared == 1u && ShadS.Pt[0] != NULL && ShadS.Pt[0][510] == 0x4BF1D407u &&
        ShadS.Pt[0][511] == 0u,
        "leaf clipped at 512: start index 510 with 4 entries keeps 2 (page written at pte 510, pte 511 zeroed)");

  // 3c. 开发板第一个作业的数据区第一页：叶级更新 "lvl 0 idx 0 n 11 va 10200000"，第 0 项是 pt_walk 读到的叶描述符
  //     0x60000152641f47（物理页 0x1_5264_1000，高位是属性位）。影子在目录 64 / 页表项 512 写 0x52641107
  //     （[35:32] = 1 进 [11:8]，有效、可读、可写），紧挨着预留区 [0x200000, 0x10200000) 的末端，仍在范围内
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = 0x60000152641F47ull;
  Check(RkgVidShadLeaf(&ShadS, 0x10200000ull, 0u, 11u, Leaf, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 1u &&
        Res.Pages == 1u && Res.Cleared == 10u && ShadS.Pt[64] != NULL && ShadS.Pt[64][512] == 0x52641107u &&
        ShadS.Dir[64] == RkgVidMmuEnt(ShadS.PtPa[64], RKG_VID_MMU_ENT_VALID),
        "leaf, board page: va 0x10200000 with descriptor 0x60000152641f47 -> directory 64 / pte 512 = 0x52641107, "
        "the directory entry points at the new page table page");

  // 4. 上级项置无效：Level 2 的一项覆盖 1 GiB，置无效时清掉覆盖范围内落在 4 GiB 以下的影子项，页表页保留
  ShadReset();
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 512u, Leaf, 0ull, 0ull, &Res);
  memset(&Res, 0, sizeof(Res));
  Leaf[0] = 0ull;
  Check(RkgVidShadUpper(&ShadS, 0x400000ull, 0u, 1u, 2u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Cleared == 1u &&
        ShadS.Pt[1][0] == 0u && ShadS.PtCount == 1u && Res.Cleared == 1u,
        "upper invalid: a level-2 entry set invalid clears the mapping below it (the page table page is kept)");

  // 5. 上级项置有效：从该项指向的子表起重走。Level 1 的一项覆盖 2 MiB，直接指向叶表
  ShadReset();
  T = ShadMockTable(0x44BF2000ull);
  ShadTab[T][0] = ShadPage(0x44BF1D000ull);
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[2] = ShadPage(0x44BF2000ull);
  Check(RkgVidShadUpper(&ShadS, 0x400000ull, 2u, 1u, 1u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Walked == 512u &&
        Res.Pages == 1u && Res.ReadFail == 0u && Res.Walked == 512u,
        "upper valid: a level-1 entry rewrites the 2 MiB leaf table from the GPU page table (512 pages walked, 1 mapped)");
  Check(ShadS.Pt[1] != NULL && ShadS.Pt[1][0] == 0x4BF1D407u && ShadS.Pt[1][1] == 0u,
        "upper valid: the rewalked mapping appears at directory 1 / pte 0 as 0x4BF1D407");

  // 6. 上级项置有效，两级之下：Level 2 → Level 1 表 → 叶表
  ShadReset();
  T = ShadMockTable(0x44BF1000ull);
  ShadTab[T][0] = ShadPage(0x44BF2000ull);
  T = ShadMockTable(0x44BF2000ull);
  ShadTab[T][0] = ShadPage(0x44BF1D000ull);
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1000ull);
  Check(RkgVidShadUpper(&ShadS, 0x400000ull, 0u, 1u, 2u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Walked == 512u &&
        Res.Pages == 1u && ShadS.Pt[1] != NULL && ShadS.Pt[1][0] == 0x4BF1D407u,
        "upper valid: a level-2 entry walks two levels down (level-1 table -> leaf table) and writes the same mapping");

  // 7. 上级项置有效，子表读失败：物理内存表里没有那张表页，读失败按不映射处理、只计数，不判整次失败
  ShadReset();
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 512u, Leaf, 0ull, 0ull, &Res);
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1000ull);
  Check(RkgVidShadUpper(&ShadS, 0x400000ull, 0u, 1u, 2u, Leaf, 0ull, 0ull, &Res) == 1u && Res.ReadFail == 1u &&
        Res.ReadFailPa == 0x44BF1000ull && Res.Walked == 0u,
        "upper valid, unreadable table: 0x44BF1000 is not in the physical memory table -> one read failure counted");
  Check(ShadS.Pt[1][0] == 0u && Res.Cleared == 1u,
        "upper valid, unreadable table: the old mapping is cleared (that range is treated as unmapped)");

  // 8. 跨预留区边界：0x1FF000（预留区之前的最后一页）同步；0x200000 起的四项全在预留区里，一项都不写
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[RKG_VID_SHAD_GPU_ENTRIES - 1u] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x1FF000ull, 511u, 1u, Leaf, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 1u &&
        Res.Pages == 1u && Res.Cleared == 0u && ShadS.Pt[0] != NULL && ShadS.Pt[0][511] == 0x4BF1D407u,
        "leaf across the reservation start: va 0x1FF000 is mirrored at directory 0 / pte 511");
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1E000ull);
  Leaf[1] = ShadPage(0x44BF1F000ull);
  Leaf[2] = ShadPage(0x44BF1F000ull);
  Leaf[3] = ShadPage(0x44BF1F000ull);
  Check(RkgVidShadLeaf(&ShadS, SHAD_RESV_START, 0u, 4u, Leaf, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 1u &&
        Res.Pages == 0u && Res.Cleared == 0u && ShadS.Pt[0][0] == 0u && ShadS.Pt[0][3] == 0u,
        "leaf across the reservation start: the four entries at 0x200000 are inside the reservation, nothing is written");

  // 9. 跨 0xFFE00000：0xFFDFF000 是最后一页进影子的页；0xFFE00000 起的一项不进，范围记一次截断
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[RKG_VID_SHAD_GPU_ENTRIES - 1u] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0xFFDFF000ull, 511u, 1u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Pages == 1u &&
        Res.Clipped == 0u && ShadS.Pt[1023] != NULL && ShadS.Pt[1023][511] == 0x4BF1D407u,
        "leaf below 0xFFE00000: va 0xFFDFF000 is mirrored at directory 1023 / pte 511 (the last leaf entry)");
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1E000ull);
  Check(RkgVidShadLeaf(&ShadS, 0xFFE00000ull, 0u, 1u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Pages == 0u &&
        Res.Clipped == 1u && ShadS.PtCount == 1u,
        "leaf above 0xFFE00000: nothing is written and the record counts as clipped");

  // 10. 跨 4 GiB：整段都在 4 GiB 以上，一项不写、一张页表页都不分配
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x100000000ull, 0u, 4u, Leaf, 0ull, 0ull, &Res) == 1u && Res.Pages == 0u &&
        Res.Clipped == 1u && ShadS.PtCount == 0u,
        "leaf across 4 GiB: va 0x1_0000_0000 and above are outside the directory, no page table page is allocated");

  // 10b. 提交时的地址核对：这一笔要用的地址在影子里有没有映射（RkgVidShadMapped / RkgVidShadUnmapped）。单元只能按
  //      这张 4 GiB 的目录寻址，写表里标了地址却没有映射的那一笔不能执行——执行时读到的是没映射的页（IOMMU 页错误，
  //      或者停在那里等不到完成），用户态一直等到超时也拿不到原因。条目口径与 RkgVidValidSubmit 第 7 步相同
  {
    RKG_VID_SUB_PRIV Priv;
    uint32_t          Idx = 0xFFFFFFFFu;
    uint32_t          BadReg = 0xFFFFFFFFu;
    uint32_t          BadVa = 0u;

    ShadReset();
    memset(&Res, 0, sizeof(Res));
    memset(Leaf, 0, sizeof(Leaf));
    Leaf[0] = ShadPage(0x44BF1D000ull);
    (void)RkgVidShadLeaf(&ShadS, 0x10200000ull, 0u, 1u, Leaf, SHAD_RESV_START, SHAD_RESV_SIZE, &Res);
    Check(RkgVidShadMapped(&ShadS, 0x10200000ull) == 1u && RkgVidShadMapped(&ShadS, 0x10201000ull) == 0u &&
          RkgVidShadMapped(&ShadS, 0x100000000ull) == 0u && RkgVidShadMapped(NULL, 0ull) == 0u,
          "mapped: va 0x10200000 is in the shadow; the next page, any va 4 GiB and above, and a null shadow are not");

    // 写表：单元 1、H.264。0x200 与 0x204 是地址寄存器（H.264 的地址表），0x028 是启动寄存器
    memset(&Priv, 0, sizeof(Priv));
    Priv.Magic = (uint32_t)RKG_VID_SUB_PRIV_MAGIC;
    Priv.Version = (uint16_t)RKG_VID_SUB_PRIV_VERSION;
    Priv.Unit = (uint16_t)RKG_VID_SUB_UNIT_VDPU381;
    Priv.Format = (uint16_t)RKG_VID_SUB_FMT_H264;
    Priv.Count = 2u;
    Priv.Entry[0].Reg = 0x200u;
    Priv.Entry[0].Flags = RKG_VID_REG_F_IOVA;
    Priv.Entry[0].Value = 0x10200000u;
    Priv.Entry[1].Reg = 0x204u;
    Priv.Entry[1].Flags = RKG_VID_REG_F_IOVA;
    Priv.Entry[1].Value = 0x400000u;
    Check(RkgVidShadUnmapped(&ShadS, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, RKG_VID_SUB_MAX_ENTRIES, &Idx,
                             &BadReg, &BadVa) == 1u && Idx == 1u && BadReg == 0x204u && BadVa == 0x400000u,
          "unmapped: entry 1 (reg 0x204, va 0x400000) has no mapping in the shadow and is reported with its index, "
          "register and value");
    Priv.Entry[1].Value = 0x10200000u;
    Check(RkgVidShadUnmapped(&ShadS, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, RKG_VID_SUB_MAX_ENTRIES, &Idx,
                             &BadReg, &BadVa) == 0u,
          "unmapped: with both addresses mapped nothing is reported");
    Priv.Entry[1].Value = 0u;
    Check(RkgVidShadUnmapped(&ShadS, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, RKG_VID_SUB_MAX_ENTRIES, &Idx,
                             &BadReg, &BadVa) == 0u,
          "unmapped: an address register written 0 is skipped (that buffer is unused; the kernel replaces the row "
          "buffer addresses at start)");
    Priv.Entry[1].Reg = 0x028u;
    Priv.Entry[1].Value = 0x40000000u;
    Check(RkgVidShadUnmapped(&ShadS, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, RKG_VID_SUB_MAX_ENTRIES, &Idx,
                             &BadReg, &BadVa) == 0u,
          "unmapped: a register outside the H.264 address table (0x028, start) never takes part, its value is not "
          "an address");
    Priv.Entry[1].Reg = 0x204u;
    Priv.Entry[1].Value = 0x400000u;
    Check(RkgVidShadUnmapped(&ShadS, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, 1u, &Idx, &BadReg, &BadVa) == 0u,
          "unmapped: the caller's entry limit is one -> only entry 0 is looked at (the bad entry 1 is out of range)");

    // 10b-2 第一条码流那一档不被拒（误拒的回归用例）：开发板实测的一帧（vdecprobe 的 job 32，同
    //   test/core/test_vid_job.c 的 k_vidJob32Table 与 test/kshim/test_kmd_video.c 的 k_vidBoardJob32），
    //   15 个地址寄存器的值都在 [0x10200000, 0x10504000)、紧挨着预留区末端。这些页在影子里都有映射时一条都不报；
    //   少映射一页就只报那一页（同一个写表，两次判定）
    {
      static const struct {
        uint16_t Reg;
        uint32_t Va;
      } Board[10] = {
        { 0x200u, 0x10503000u }, { 0x208u, 0x10244000u }, { 0x20Cu, 0x10260200u }, { 0x214u, 0x10209B80u },
        { 0x22Cu, 0x10208000u }, { 0x284u, 0x10201000u }, { 0x28Cu, 0x10205000u }, { 0x2D0u, 0x10206000u },
        { 0x314u, 0x10200000u }, { 0x238u, 0x1020C8C0u }
      };
      uint64_t Page[RKG_VID_SHAD_GPU_ENTRIES];
      uint32_t B;

      ShadReset();
      memset(&Priv, 0, sizeof(Priv));
      Priv.Magic = (uint32_t)RKG_VID_SUB_PRIV_MAGIC;
      Priv.Version = (uint16_t)RKG_VID_SUB_PRIV_VERSION;
      Priv.Unit = (uint16_t)RKG_VID_SUB_UNIT_VDPU381;
      Priv.Format = (uint16_t)RKG_VID_SUB_FMT_H264;
      Priv.Count = (uint16_t)(sizeof(Board) / sizeof(Board[0]));
      for (B = 0u; B < (uint32_t)Priv.Count; B++) {
        uint32_t Idx2 = (Board[B].Va >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_GPU_ENTRIES - 1u);
        RKG_VID_SHAD_RES Res2;

        Priv.Entry[B].Reg = Board[B].Reg;
        Priv.Entry[B].Flags = RKG_VID_REG_F_IOVA;
        Priv.Entry[B].Value = Board[B].Va;
        memset(&Res2, 0, sizeof(Res2));
        memset(Page, 0, sizeof(Page));
        Page[Idx2] = ShadPage(0x10200000ull + (uint64_t)B * RKG_VID_SHAD_PAGE);
        (void)RkgVidShadLeaf(&ShadS, (uint64_t)Board[B].Va, Idx2, 1u, Page, SHAD_RESV_START, SHAD_RESV_SIZE, &Res2);
      }
      Check(RkgVidShadUnmapped(&ShadS, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, RKG_VID_SUB_MAX_ENTRIES, &Idx,
                               &BadReg, &BadVa) == 0u && ShadS.PtCount >= 1u,
            "board frame: the ten address registers of the passing first stream (0x10200000..0x10503000) are all "
            "mapped in the shadow, so that frame is not refused");
      Priv.Entry[3].Value = 0x10240000u;           // 同一张页表页里的一页，但影子里没有映射
      Check(RkgVidShadUnmapped(&ShadS, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, RKG_VID_SUB_MAX_ENTRIES, &Idx,
                               &BadReg, &BadVa) == 1u && Idx == 3u && BadReg == 0x214u && BadVa == 0x10240000u,
            "board frame: pointing the fourth address (reg 0x214) at an unmapped page in the same 4 MiB window "
            "refuses exactly that one entry, the other nine stay accepted");
    }

  }

  // 11. 首项地址与起始下标不一致：一个都不写，计数并写一行 W（日志由 vmmu.c 按返回的 Mismatch 写）
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x4BF000ull, 5u, 1u, Leaf, 0ull, 0ull, &Res) == 0u && Res.Mismatch == 1u &&
        ShadS.PtCount == 0u,
        "mismatch: va 0x4BF000 with start index 5 -> nothing is written, the skip is counted");

  // 12. 首次填充：根表起四级走到叶，只写范围内的映射
  ShadReset();
  T = ShadMockTable(0x44BF0000ull);
  ShadTab[T][0] = ShadPage(0x44BF1000ull);
  T = ShadMockTable(0x44BF1000ull);
  ShadTab[T][0] = ShadPage(0x44BF2000ull);
  T = ShadMockTable(0x44BF2000ull);
  ShadTab[T][0] = ShadPage(0x44BF3000ull);
  T = ShadMockTable(0x44BF3000ull);
  ShadTab[T][0] = ShadPage(0x44BF1D000ull);
  memset(&Res, 0, sizeof(Res));
  Check(RkgVidShadFill(&ShadS, 0x44BF0000ull, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 1u && Res.NoRoot == 0u &&
        Res.Pages == 1u && Res.ReadFail == 0u && Res.Walked == 512u && ShadS.PtCount == 1u &&
        ShadS.Pt[0] != NULL && ShadS.Pt[0][0] == 0x4BF1D407u,
        "fill: the root table walks four levels and mirrors va 0 at directory 0 / pte 0 as 0x4BF1D407");
  memset(&Res, 0, sizeof(Res));
  Check(RkgVidShadFill(&ShadS, 0ull, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 0u && Res.NoRoot == 1u &&
        Res.Pages == 0u,
        "fill: without a root physical address the first fill is skipped and counted");

  // 13. 复制页表项：整张影子清空，页表页留着（之后由叶级写入补齐）
  ShadReset();
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Leaf[1] = ShadPage(0x44BF1E000ull);
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 2u, Leaf, 0ull, 0ull, &Res);
  memset(&Res, 0, sizeof(Res));
  Check(RkgVidShadClearAll(&ShadS, &Res) == 2u && Res.Cleared == 2u && ShadS.Pt[1][0] == 0u &&
        ShadS.Pt[1][1] == 0u && ShadS.PtCount == 1u && Res.Pages == 0u,
        "copy page table entries: the whole shadow below 4 GiB is cleared (2 entries), the page table page is kept");
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 2u, Leaf, 0ull, 0ull, &Res);
  Check(ShadS.Pt[1][0] == 0x4BF1D407u && ShadS.PtCount == 1u && ShadPgUsed == 2u,
        "copy page table entries: the next leaf write fills the same page table page again (no new allocation)");

  // 14. 页表页分配失败：这一页不写，计数并记下第一次的 VA（日志由 vmmu.c 写）
  ShadReset();
  ShadPgUsed = SHAD_MOCK_PAGES;
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 1u, Leaf, 0ull, 0ull, &Res) == 1u && Res.PageFail == 1u &&
        Res.PageFailVa == 0x400000ull && Res.PageFailSt == (int32_t)0xC000009Au && ShadS.Pt[1] == NULL,
        "allocation failure: the page is not written, counted once together with the va it was needed for");

  // 15. 两种表格式：同一组 GPU 页表按第 2 版与 VSI 各跑一遍首次填充、叶级、上级重走与释放（第 2 版的现有用例
  //     一项不改；VSI 的每一项按"表项编码"一节的值核对）
  ShadRunFmt(RKG_VID_SHAD_FMT_V2);
  ShadRunFmt(RKG_VID_SHAD_FMT_VSI);

  // 16. 页表页的物理地址 ≥ 4 GiB：VSI 的目录项只存 32 位，编不出——这一项不写、计数并记下原因（页还回去）；
  //     第 2 版照写，页表项与目录项都编 40 位（0x4BF1D407 与 0x2101）
  ShadReset();
  ShadS.Fmt = RKG_VID_SHAD_FMT_VSI;
  ShadPgPa[1] = 0x100002000ull;                      // 下一次分配（目录占第 0 张）
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 1u, Leaf, 0ull, 0ull, &Res) == 1u && Res.PageHigh == 1u &&
        Res.PageHighPa == 0x100002000ull && Res.PageHighVa == 0x400000ull && Res.PageFail == 0u &&
        Res.Pages == 0u && ShadS.PtCount == 0u && ShadS.Dir[1] == 0u && ShadPgFreed == 1u,
        "VSI page table page above 4 GiB: the directory entry is not written (the page is returned), counted once "
        "with the page physical address and the va it was needed for");
  ShadReset();
  ShadPgPa[1] = 0x100002000ull;
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Check(RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 1u, Leaf, 0ull, 0ull, &Res) == 1u && Res.PageHigh == 0u &&
        Res.Pages == 1u && ShadS.PtCount == 1u && ShadS.Pt[1][0] == 0x4BF1D407u && ShadS.Dir[1] == 0x2101u &&
        ShadPgFreed == 0u,
        "V2 page table page above 4 GiB: the directory entry keeps 40 bits (0x2101 for 0x1_0000_2000) and the page "
        "table entry is unchanged (0x4BF1D407)");

  // 17. 钩子对一份、两份的同步计划：有哪份同步哪份，次序固定（第 2 版在前、VSI 在后）
  Sets = RkgVidShadSetPlan(1u, 0u);
  Check(Sets.Count == 1u && Sets.Set[0] == RKG_VID_SHAD_SET_V2,
        "set plan: only the v2 shadow -> one set, the v2 shadow");
  Sets = RkgVidShadSetPlan(0u, 1u);
  Check(Sets.Count == 1u && Sets.Set[0] == RKG_VID_SHAD_SET_VSI,
        "set plan: only the vsi shadow -> one set, the vsi shadow");
  Sets = RkgVidShadSetPlan(1u, 1u);
  Check(Sets.Count == 2u && Sets.Set[0] == RKG_VID_SHAD_SET_V2 && Sets.Set[1] == RKG_VID_SHAD_SET_VSI,
        "set plan: both shadows -> two sets, v2 then vsi (the v2 log lines stay first)");
  Sets = RkgVidShadSetPlan(0u, 0u);
  Check(Sets.Count == 0u, "set plan: no shadow -> nothing to sync or release");

  // 18. 释放次序：由 RkgVidShadRelPlan 给出，用例按同一张表逐步调用 RkgVidShadFreeStep 还页，不再复制释放循环。
  //     两份影子各一页：第 2 版的页表页与目录先还，VSI 的页表页与目录随后，PTA 页最后（共 5 张）。
  ShadReset();
  memset(&Res, 0, sizeof(Res));
  memset(Leaf, 0, sizeof(Leaf));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  (void)RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 1u, Leaf, 0ull, 0ull, &Res);
  RkgVidShadInit(&ShadS2, ShadPg[2], ShadPgPa[2], &ShadS.Ops);
  ShadS2.Fmt = RKG_VID_SHAD_FMT_VSI;
  ShadPgUsed = 3u;
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadLeaf(&ShadS2, 0x400000ull, 0u, 1u, Leaf, 0ull, 0ull, &Res);
  Rel = RkgVidShadRelPlan(1u, 1u);
  Check(Rel.Count == 5u &&
        Rel.Set[0] == RKG_VID_SHAD_SET_V2 && Rel.Stage[0] == RKG_VID_SHAD_STEP_PT &&
        Rel.Set[1] == RKG_VID_SHAD_SET_V2 && Rel.Stage[1] == RKG_VID_SHAD_STEP_DIR &&
        Rel.Set[2] == RKG_VID_SHAD_SET_VSI && Rel.Stage[2] == RKG_VID_SHAD_STEP_PT &&
        Rel.Set[3] == RKG_VID_SHAD_SET_VSI && Rel.Stage[3] == RKG_VID_SHAD_STEP_DIR &&
        Rel.Set[4] == RKG_VID_SHAD_SET_VSI && Rel.Stage[4] == RKG_VID_SHAD_STEP_PTA,
        "release plan: v2 page table, v2 directory, vsi page table, vsi directory, then the vsi PTA page");
  Rel = RkgVidShadRelPlan(1u, 0u);
  Check(Rel.Count == 2u && Rel.Set[0] == RKG_VID_SHAD_SET_V2 && Rel.Stage[0] == RKG_VID_SHAD_STEP_PT &&
        Rel.Set[1] == RKG_VID_SHAD_SET_V2 && Rel.Stage[1] == RKG_VID_SHAD_STEP_DIR,
        "release plan: only the v2 shadow -> page tables then the directory, no PTA page");
  Rel = RkgVidShadRelPlan(0u, 1u);
  Check(Rel.Count == 3u && Rel.Set[0] == RKG_VID_SHAD_SET_VSI && Rel.Stage[0] == RKG_VID_SHAD_STEP_PT &&
        Rel.Set[1] == RKG_VID_SHAD_SET_VSI && Rel.Stage[1] == RKG_VID_SHAD_STEP_DIR &&
        Rel.Set[2] == RKG_VID_SHAD_SET_VSI && Rel.Stage[2] == RKG_VID_SHAD_STEP_PTA,
        "release plan: only the vsi shadow -> page tables, directory, then the PTA page");
  Check(RkgVidShadRelPlan(0u, 0u).Count == 0u, "release plan: no shadow -> nothing to release");
  Rel = RkgVidShadRelPlan(1u, 1u);
  ShadFreeN = 0u;
  memset(ShadFreePa, 0, sizeof(ShadFreePa));
  Freed = 0u;
  Pta = ShadPg[4];                                     // 模拟外壳里的 PTA 页字段
  for (I = 0u; I < Rel.Count; I++) {
    RKG_VID_SHAD *S = (Rel.Set[I] == RKG_VID_SHAD_SET_VSI) ? &ShadS2 : &ShadS;

    RkgVidShadFreeStep(S, (Rel.Set[I] == RKG_VID_SHAD_SET_VSI) ? &Pta : NULL, ShadPgPa[4], Rel.Stage[I], &Freed);
  }
  Check(Freed == 2u && Pta == NULL && ShadFreeN == 5u && ShadFreePa[0] == ShadPgPa[1] && ShadFreePa[1] == ShadPgPa[0] &&
        ShadFreePa[2] == ShadPgPa[3] && ShadFreePa[3] == ShadPgPa[2] && ShadFreePa[4] == ShadPgPa[4],
        "release order: v2 page table, v2 directory, vsi page table, vsi directory, then the vsi PTA page");

  // 19. 清项之后按 IOVA 清 TLB 的槽号：叶级同步那一页附近的四个 VA（第 1 项已核对范围条件与边界槽号）
  Slot = RkgVidShadSlot(0x00400000ull);
  Check(Slot.Ok == 1u && Slot.Dir == 1u && Slot.Pte == 0u, "slot: va 0x00400000 is directory 1 / pte 0");
  Slot = RkgVidShadSlot(0x10200000ull);
  Check(Slot.Ok == 1u && Slot.Dir == 64u && Slot.Pte == 512u, "slot: va 0x10200000 is directory 64 / pte 512");
  Slot = RkgVidShadSlot(0x10201000ull);
  Check(Slot.Ok == 1u && Slot.Dir == 64u && Slot.Pte == 513u, "slot: va 0x10201000 is directory 64 / pte 513");
  Slot = RkgVidShadSlot(0x10202000ull);
  Check(Slot.Ok == 1u && Slot.Dir == 64u && Slot.Pte == 514u, "slot: va 0x10202000 is directory 64 / pte 514");

  // 20. 清 TLB 的寄存器位置：各单元 IOMMU 的组基址加 ZAP_ONE_LINE（0x10），逐项核对窗口内偏移与物理地址。
  //     窗口基址取开发板实测的资源表基址（docs/install/acpi/gpu-node/reference.md 的 _CRS）
  Check(RkgVidMmuBankVdec0.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0x710u &&
        RkgVidMmuBankVdec0.Base[1] + RKG_VID_SHAD_ZAP_LINE == 0x750u &&
        0xFDC38000ull + RkgVidMmuBankVdec0.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDC38710ull &&
        0xFDC38000ull + RkgVidMmuBankVdec0.Base[1] + RKG_VID_SHAD_ZAP_LINE == 0xFDC38750ull,
        "zap: vdec0 writes 0xFDC38710 and 0xFDC38750 (groups at +0x700 and +0x740)");
  Check(RkgVidMmuBankVdec0.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0x710u &&
        0xFDC48000ull + RkgVidMmuBankVdec0.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDC48710ull &&
        0xFDC48000ull + RkgVidMmuBankVdec0.Base[1] + RKG_VID_SHAD_ZAP_LINE == 0xFDC48750ull,
        "zap: vdec1 shares the group offsets of vdec0 -> 0xFDC48710 and 0xFDC48750");
  Check(RkgVidVencMmuBank.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0x010u &&
        RkgVidVencMmuBank.Base[1] + RKG_VID_SHAD_ZAP_LINE == 0x050u &&
        0xFDBDF000ull + RkgVidVencMmuBank.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDBDF010ull &&
        0xFDBDF000ull + RkgVidVencMmuBank.Base[1] + RKG_VID_SHAD_ZAP_LINE == 0xFDBDF050ull &&
        0xFDBEF000ull + RkgVidVencMmuBank.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDBEF010ull &&
        0xFDBEF000ull + RkgVidVencMmuBank.Base[1] + RKG_VID_SHAD_ZAP_LINE == 0xFDBEF050ull,
        "zap: encoder core 0 writes 0xFDBDF010 and 0xFDBDF050, core 1 writes 0xFDBEF010 and 0xFDBEF050");
  Check(RkgVidMmuBankV121.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0x810u &&
        0xFDB50000ull + RkgVidMmuBankV121.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDB50810ull &&
        RkgVidMmuBankV121.Groups == 1u,
        "zap: VDPU121 has one group and writes 0xFDB50810");
  Check(RkgVidMmuBankJpgd.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0x490u &&
        0xFDB90000ull + RkgVidMmuBankJpgd.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDB90490ull &&
        RkgVidMmuBankJpgd.Groups == 1u,
        "zap: rkjpegd has one group and writes 0xFDB90490");
  Check(RkgVidMmuBankIep2.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0x810u &&
        0xFDBB0000ull + RkgVidMmuBankIep2.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDBB0810ull,
        "zap: IEP2 writes 0xFDBB0810");
  Check(RkgVidMmuBankRga30.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xF10u &&
        0xFDB60000ull + RkgVidMmuBankRga30.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDB60F10ull &&
        0xFDB70000ull + RkgVidMmuBankRga31.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDB70F10ull,
        "zap: RGA3 core 0 writes 0xFDB60F10 and core 1 writes 0xFDB70F10");
  Check(RkgVidMmuBankJpe0.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0x810u &&
        0xFDBA0000ull + RkgVidMmuBankJpe0.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDBA0810ull &&
        0xFDBA4000ull + RkgVidMmuBankJpe1.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDBA4810ull &&
        0xFDBAC000ull + RkgVidMmuBankJpe3.Base[0] + RKG_VID_SHAD_ZAP_LINE == 0xFDBAC810ull,
        "zap: the four JPEG encoder cores write 0xFDBA0810, 0xFDBA4810, 0xFDBA8810 and 0xFDBAC810");

  // 21. 一批 IOVA 的写序：组优先、组内按 IOVA 先后（与主线 rk_iommu_zap_lines 的两个循环同序）。vdec0 两组，
  //     三页共六笔；序号越界时不再写
  {
    uint32_t            Iova[3] = { 0x10200000u, 0x10201000u, 0x10202000u };
    RKG_VID_SHAD_ZAP_WR W[7];
    uint32_t            N;

    for (N = 0u; N < 7u; N++) {
      W[N] = RkgVidShadZapWrite(&RkgVidMmuBankVdec0, Iova, 3u, N);
    }
    Check(W[0].Off == 0x710u && W[0].Iova == 0x10200000u && W[1].Off == 0x710u && W[1].Iova == 0x10201000u &&
          W[2].Off == 0x710u && W[2].Iova == 0x10202000u && W[3].Off == 0x750u && W[3].Iova == 0x10200000u &&
          W[4].Off == 0x750u && W[4].Iova == 0x10201000u && W[5].Off == 0x750u && W[5].Iova == 0x10202000u &&
          W[6].Off == 0u && W[6].Iova == 0u,
          "zap order: group 0 takes the three iovas first (0x710), then group 1 (0x750); six writes, the seventh is past "
          "the end");
  }

  // 22. 判定 RkgVidShadZapPick：两个键都取开发板实测值——影子目录的物理地址（同第 0 项）与 VSI 的 PTA 页
  //     （docs/video/iommu/page-faults/testing.md 的读回诊断一例）
  {
    uint64_t DirPa = 0x44BF1D000ull;
    uint64_t PtaPa = 0x0E8CD000ull;

    Check(RkgVidShadZapPick(1u, DirPa, DirPa, 1u, 1u) == RKG_VID_SHAD_ZAP_YES,
          "pick: a running job under this shadow and a mapped group window -> zap");
    Check(RkgVidShadZapPick(0u, DirPa, DirPa, 1u, 1u) == RKG_VID_SHAD_ZAP_IDLE,
          "pick: no job is running -> idle (the next job clears the whole TLB)");
    Check(RkgVidShadZapPick(1u, PtaPa, DirPa, 1u, 1u) == RKG_VID_SHAD_ZAP_OTHER,
          "pick: the running job uses another shadow -> not this one");
    Check(RkgVidShadZapPick(1u, DirPa, DirPa, 0u, 1u) == RKG_VID_SHAD_ZAP_OFF,
          "pick: the unit is not running -> nothing is written");
    Check(RkgVidShadZapPick(1u, DirPa, DirPa, 1u, 0u) == RKG_VID_SHAD_ZAP_NOWIN,
          "pick: the group window is not mapped -> nothing is written");
    Check(RkgVidShadZapPick(1u, 0ull, 0ull, 1u, 1u) == RKG_VID_SHAD_ZAP_OTHER,
          "pick: a shadow without a physical address (key 0) is never zapped");
    Check(RkgVidShadZapPick(0u, 0ull, DirPa, 0u, 0u) == RKG_VID_SHAD_ZAP_IDLE,
          "pick: an empty queue is judged before the unit flags (idle)");
    Check(RkgVidShadZapPick(1u, PtaPa, PtaPa, 1u, 1u) == RKG_VID_SHAD_ZAP_YES,
          "pick: the same rule with the VSI PTA page as the key -> zap");
  }

  // 23. 攒批：一次持锁最多 RKG_VID_SHAD_ZAP_MAX 个 IOVA。整批数、余数与持锁次数（整批数 + 有余数时多一次）
  {
    static const uint32_t Counts[6] = { 1u, 63u, 64u, 65u, 128u, 1000u };
    static const uint32_t Whole[6] = { 0u, 0u, 1u, 1u, 2u, 15u };
    static const uint32_t Rest[6] = { 1u, 63u, 0u, 1u, 0u, 40u };
    static const uint32_t Locks[6] = { 1u, 1u, 1u, 2u, 2u, 16u };
    uint32_t              Case;

    for (Case = 0u; Case < 6u; Case++) {
      RKG_VID_SHAD_ZAP_RUN Run;
      uint32_t             Full = 0u;
      uint32_t             N;
      uint32_t             Locks2;

      memset(&Run, 0, sizeof(Run));
      for (N = 0u; N < Counts[Case]; N++) {
        if (RkgVidShadZapPush(&Run, 0x10200000ull + (uint64_t)N * RKG_VID_SHAD_PAGE) != 0u) {
          Full++;                                    // 满一批：调用者在这里清一批并把 Count 清 0
          Run.Count = 0u;
        }
      }
      Locks2 = Full + ((Run.Count != 0u) ? 1u : 0u);
      Check(Full == Whole[Case] && Run.Count == Rest[Case] && Locks2 == Locks[Case],
            "batch: %u stale iova(s) -> %u whole batch(es), %u left over, %u lock acquisition(s)", Counts[Case], Full,
            Run.Count, Locks2);
    }
    {
      RKG_VID_SHAD_ZAP_RUN Run;

      memset(&Run, 0, sizeof(Run));
      Check(RkgVidShadZapPush(&Run, 0x10200FFFull) == 0u && Run.Count == 1u && Run.Iova[0] == 0x10200000u,
            "batch: the address is kept at the page start (0x10200FFF -> 0x10200000)");
      Check(RKG_VID_SHAD_ZAP_MAX == 64u, "batch: one lock acquisition covers 64 iova(s)");
    }
  }

  // 24. 清项的通知：写成有效项不通知；清掉已经映射的项时按页首地址通知一次（vmmu.c 据此攒批、清 TLB）
  ShadReset();
  ShadS.Zap = ShadZapRecord;
  ShadS.ZapCtx = NULL;
  ShadZapN = 0u;
  memset(&Leaf, 0, sizeof(Leaf));
  memset(&Res, 0, sizeof(Res));
  Leaf[0] = ShadPage(0x44BF1D000ull);
  Leaf[1] = ShadPage(0x44BF1E000ull);
  (void)RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 2u, Leaf, 0ull, 0ull, &Res);
  Check(ShadZapN == 0u, "notify: writing two valid entries notifies nothing (no TLB line to clear)");
  memset(&Res, 0, sizeof(Res));
  Check(RkgVidShadClearSpan(&ShadS, 0x400000ull, 0x2000ull, &Res) == 2u && ShadZapN == 2u &&
        ShadZapSeen[0] == 0x400000ull && ShadZapSeen[1] == 0x401000ull,
        "notify: clearing a two-page span notifies both page addresses in address order");
  memset(&Leaf, 0, sizeof(Leaf));
  memset(&Res, 0, sizeof(Res));
  ShadZapN = 0u;
  (void)RkgVidShadLeaf(&ShadS, 0x400000ull, 0u, 2u, Leaf, 0ull, 0ull, &Res);
  Check(ShadZapN == 0u,
        "notify: the same record with invalid entries notifies nothing (those pages were already clear)");
  ShadS.Zap = NULL;
}

// ---- 影子页表的首次填充与分页执行的次序、扣留链（vmmu.c 用 video_calc.h 与 vidshadhold.h 的同一份代码） -------------
// 首次填充用的四级模拟表（与 TestVidShad 第 12 项同一组）：va 0 → 0x44BF1D000。返回叶表在模拟数组里的下标
static uint32_t
ShadHoldFillTables (void)
{
  uint32_t T;

  T = ShadMockTable(0x44BF0000ull);
  ShadTab[T][0] = ShadPage(0x44BF1000ull);
  T = ShadMockTable(0x44BF1000ull);
  ShadTab[T][0] = ShadPage(0x44BF2000ull);
  T = ShadMockTable(0x44BF2000ull);
  ShadTab[T][0] = ShadPage(0x44BF3000ull);
  T = ShadMockTable(0x44BF3000ull);
  ShadTab[T][0] = ShadPage(0x44BF1D000ull);
  return T;
}

void
TestVidShadHold (void)
{
  RKG_VID_SHAD_RES   Res;
  uint64_t           Leaf[RKG_VID_SHAD_GPU_ENTRIES];
  uint32_t           LeafT;
  int                ShadA, ShadB, ShadC2, ShadCv, ShadD2, ShadDv;   // 只用地址，代表几份影子
  RKG_VID_SHAD_HELD  H[8];
  RKG_VID_SHAD_HELD *Head = NULL;
  RKG_VID_SHAD_HELD *Out;
  uint32_t           Taken;

  Section("VID-MMU-SHAD hold");

  // 1. 填充之后、发布之前到达一条叶级 UPDATE（va 0x1000 新映射到 0x44BF1E000）。不串行时钩子看到影子还没发布就跳过：
  //    发布出去的影子缺这一项。在 PagingLock 内做填充与发布之后，这条 UPDATE 只能在填充之前（填充读到新值）或发布之后
  //    （钩子同步它）执行，两种次序影子都有这一项
  ShadReset();
  LeafT = ShadHoldFillTables();
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadFill(&ShadS, 0x44BF0000ull, SHAD_RESV_START, SHAD_RESV_SIZE, &Res);
  ShadTab[LeafT][1] = ShadPage(0x44BF1E000ull);      // UPDATE 写进 GPU 页表；钩子见影子未发布，直接返回
  Check(ShadS.Pt[0] != NULL && ShadS.Pt[0][0] == 0x4BF1D407u && ShadS.Pt[0][1] == 0u,
        "unserialized: an UPDATE between the fill and the publish is lost (va 0x1000 missing from the shadow)");
  ShadReset();
  LeafT = ShadHoldFillTables();
  ShadTab[LeafT][1] = ShadPage(0x44BF1E000ull);      // 持锁次序一：UPDATE 先执行
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadFill(&ShadS, 0x44BF0000ull, SHAD_RESV_START, SHAD_RESV_SIZE, &Res);
  Check(ShadS.Pt[0] != NULL && ShadS.Pt[0][1] == 0x4BF1E407u && Res.Pages == 2u,
        "serialized, UPDATE first: the fill reads the new entry (va 0x1000 -> 0x4BF1E407)");
  ShadReset();
  LeafT = ShadHoldFillTables();
  memset(&Res, 0, sizeof(Res));
  (void)RkgVidShadFill(&ShadS, 0x44BF0000ull, SHAD_RESV_START, SHAD_RESV_SIZE, &Res);
  ShadTab[LeafT][1] = ShadPage(0x44BF1E000ull);      // 持锁次序二：发布之后 UPDATE 执行，钩子同步叶表
  memset(Leaf, 0, sizeof(Leaf));
  memcpy(Leaf, ShadTab[LeafT], sizeof(Leaf));
  memset(&Res, 0, sizeof(Res));
  Check(RkgVidShadLeaf(&ShadS, 0x1000ull, 1u, 1u, Leaf, SHAD_RESV_START, SHAD_RESV_SIZE, &Res) == 1u &&
        ShadS.Pt[0][1] == 0x4BF1E407u,
        "serialized, UPDATE after the publish: the hook mirrors va 0x1000 as 0x4BF1E407");

  // 2. 两个进程先后被清（都在 vdec0）：链上两项，两份都交出（单槽时第二份会被立即归还）
  memset(H, 0, sizeof(H));
  H[0].EngIx = 0u; H[0].Fmt = RKG_VID_HELD_FMT_V2; H[0].Pid = 0x1A2Cu; H[0].VmSeq = 0x1A2Cu; H[0].Fence = 41u;
  H[1].EngIx = 0u; H[1].Fmt = RKG_VID_HELD_FMT_V2; H[1].Pid = 0x2B3Cu; H[1].VmSeq = 0x2B3Cu; H[1].Fence = 57u;
  RkgVidHeldPush(&Head, &H[0]);
  RkgVidHeldPush(&Head, &H[1]);
  Check(RkgVidHeldCountOn(Head, 0u) == 2u && RkgVidHeldCountOn(Head, 1u) == 0u &&
        RkgVidHeldCountOn(Head, RKG_VID_HELD_ENG_ALL) == 2u, "two processes purged on vdec0: two hold records, none on AV1");
  Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 0x1A2Cu, &ShadA) == 1u &&
        RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 0x2B3Cu, &ShadB) == 1u && H[0].Shad == &ShadA &&
        H[1].Shad == &ShadB, "both destroyed processes hand their v2 shadow over (no second-slot miss)");
  Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 0x1A2Cu, &ShadA) == 0u, "the same record is not taken twice");

  // 3. AV1 的队首被清：VSI 那一份交出，同一进程的第 2 版没被扣留、照常还
  H[2].EngIx = 1u; H[2].Fmt = RKG_VID_HELD_FMT_VSI; H[2].Pid = 0x3C4Du; H[2].VmSeq = 0x3C4Du; H[2].Fence = 9u;
  RkgVidHeldPush(&Head, &H[2]);
  Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 0x3C4Du, &ShadC2) == 0u &&
        RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_VSI, 0x3C4Du, &ShadCv) == 1u && H[2].Shad == &ShadCv,
        "AV1 head purged: the VSI shadow is held, the v2 shadow of the same process is returned as usual");

  // 4. 同一进程的两份影子分别在两个引擎上被扣留：各自交给自己的那一项；vdec0 停下只摘 vdec0 的项
  H[3].EngIx = 0u; H[3].Fmt = RKG_VID_HELD_FMT_V2; H[3].Pid = 0x4D5Eu; H[3].VmSeq = 0x4D5Eu; H[3].Fence = 70u;
  H[4].EngIx = 1u; H[4].Fmt = RKG_VID_HELD_FMT_VSI; H[4].Pid = 0x4D5Eu; H[4].VmSeq = 0x4D5Eu; H[4].Fence = 12u;
  RkgVidHeldPush(&Head, &H[3]);
  RkgVidHeldPush(&Head, &H[4]);
  Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 0x4D5Eu, &ShadD2) == 1u &&
        RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_VSI, 0x4D5Eu, &ShadDv) == 1u &&
        H[3].Shad == &ShadD2 && H[4].Shad == &ShadDv, "one process held on both engines: each shadow goes to its own record");
  Out = RkgVidHeldTake(&Head, 0u, &Taken);
  Check(Taken == 3u && Out == &H[3] && Out->Next == &H[1] && Out->Next->Next == &H[0] && Out->Next->Next->Next == NULL &&
        RkgVidHeldCountOn(Head, 0u) == 0u && RkgVidHeldCountOn(Head, 1u) == 2u,
        "vdec0 reset: only the three vdec0 records are taken (list order kept), the two AV1 records stay");

  // 5. 进程还没交出的项：摘下时 Shad 为空，调用方只撤掉登记；不认识的格式 2 不匹配任何项，引擎 2 上没有项
  H[5].EngIx = 1u; H[5].Fmt = RKG_VID_HELD_FMT_VSI; H[5].Pid = 0x5E6Fu; H[5].VmSeq = 0x5E6Fu; H[5].Fence = 3u;
  RkgVidHeldPush(&Head, &H[5]);
  Check(RkgVidHeldCountOn(Head, 2u) == 0u && RkgVidHeldHandOver(Head, 2u, 0x5E6Fu, &ShadA) == 0u,
        "no record on engine 2, and the unknown format 2 matches no record");
  Out = RkgVidHeldTake(&Head, 1u, &Taken);
  Check(Taken == 3u && Out == &H[5] && Out->Shad == NULL && Out->Next == &H[4] && Out->Next->Shad == &ShadDv &&
        Head == NULL, "AV1 reset: the record not handed over comes back with no shadow, the list is empty afterwards");
  Out = RkgVidHeldTake(&Head, RKG_VID_HELD_ENG_ALL, &Taken);
  Check(Out == NULL && Taken == 0u, "taking from an empty list returns nothing");

  // 6. 同一台虚拟机的两个来宾进程共用 vmmem 的进程号（gpu-paravirtualization.md:119-125），归属键不同：来宾 A 被清时
  //    登记的扣留只交给 A 的影子，B 的影子照常还
  {
    RKG_VID_SHAD_HELD G2[1];
    int               ShadGa = 0, ShadGb = 0;

    memset(G2, 0, sizeof(G2));
    G2[0].EngIx = 0u; G2[0].Fmt = RKG_VID_HELD_FMT_V2; G2[0].Pid = 0x1F04u; G2[0].VmSeq = 11u; G2[0].Fence = 5u;
    RkgVidHeldPush(&Head, &G2[0]);
    Check(RkgVidHeldHandOver(Head, 0u, 12u, &ShadGb) == 0u && G2[0].Shad == NULL,
          "two guests share pid 0x1f04: the hold of guest A (vm seq 11) is not handed to guest B (vm seq 12)");
    Check(RkgVidHeldHandOver(Head, 0u, 11u, &ShadGa) == 1u && G2[0].Shad == &ShadGa,
          "the hold of guest A goes to guest A's own shadow");
    Out = RkgVidHeldTake(&Head, RKG_VID_HELD_ENG_ALL, &Taken);
    Check(Out == &G2[0] && Taken == 1u && Head == NULL, "the guest hold record is taken back");
  }

  // 7. vdec0 与编码核 0 共用每进程那一份第 2 版影子：同一进程在引擎 0 与引擎 2 上各被清掉一个正在执行的队首。进程
  //    销毁时这一份交给两项；先停下的那个引擎只撤掉自己的项（Kept），另一个引擎停下之后才由它还页。只在编码核上被
  //    扣留时同样交出（改动之前第 2 版只配 vdec0，编码核登记的扣留交不出影子，影子照常还掉而单元可能仍在读）
  {
    RKG_VID_SHAD_HELD Sh[4];
    int               ShadE = 0, ShadF = 0, ShadFv = 0;

    memset(Sh, 0, sizeof(Sh));
    Sh[0].EngIx = 0u; Sh[0].Fmt = RKG_VID_HELD_FMT_V2; Sh[0].Pid = 0x6A70u; Sh[0].VmSeq = 21u; Sh[0].Fence = 88u;
    Sh[1].EngIx = 2u; Sh[1].Fmt = RKG_VID_HELD_FMT_V2; Sh[1].Pid = 0x6A70u; Sh[1].VmSeq = 21u; Sh[1].Fence = 14u;
    RkgVidHeldPush(&Head, &Sh[0]);
    RkgVidHeldPush(&Head, &Sh[1]);
    Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 21u, &ShadE) == 2u && Sh[0].Shad == &ShadE && Sh[1].Shad == &ShadE,
          "v2 shadow held on vdec0 and on the encoder: the process destroy hands it to both records");
    Check(RkgVidHeldRefs(Head, &ShadE) == 2u && RkgVidHeldRefs(Head, NULL) == 0u,
          "two records hold the shared shadow; a null shadow is never counted");
    Out = RkgVidHeldTake(&Head, 0u, &Taken);
    Check(Taken == 1u && Out == &Sh[0] && Out->Shad == NULL && Out->Kept == 1u && RkgVidHeldRefs(Head, &ShadE) == 1u,
          "vdec0 reset first: its record is dropped without returning the pages (the encoder may still read them)");
    Out = RkgVidHeldTake(&Head, 2u, &Taken);
    Check(Taken == 1u && Out == &Sh[1] && Out->Shad == &ShadE && Out->Kept == 0u && Head == NULL,
          "then the encoder stops: the last holder returns the shared shadow once");

    Sh[2].EngIx = 2u; Sh[2].Fmt = RKG_VID_HELD_FMT_V2; Sh[2].Pid = 0x7B81u; Sh[2].VmSeq = 22u; Sh[2].Fence = 3u;
    Sh[3].EngIx = 1u; Sh[3].Fmt = RKG_VID_HELD_FMT_VSI; Sh[3].Pid = 0x7B81u; Sh[3].VmSeq = 22u; Sh[3].Fence = 6u;
    RkgVidHeldPush(&Head, &Sh[2]);
    RkgVidHeldPush(&Head, &Sh[3]);
    Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 22u, &ShadF) == 1u && Sh[2].Shad == &ShadF &&
          RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_VSI, 22u, &ShadFv) == 1u && Sh[3].Shad == &ShadFv,
          "held only on the encoder: the v2 shadow goes to the engine 2 record (the VSI one to AV1)");
    Out = RkgVidHeldTake(&Head, RKG_VID_HELD_ENG_ALL, &Taken);
    Check(Taken == 2u && Out != NULL && Out->Shad != NULL && Out->Next != NULL && Out->Next->Shad != NULL &&
          Out->Shad != Out->Next->Shad && Head == NULL,
          "power off of every engine: two different shadows, each returned once");
  }

  // 8. 编码核 1 与另外三个引擎共用每进程那一份第 2 版：同一进程在引擎 4、2、3、0 上各被清掉一个正在执行的队首。
  //    进程销毁时这一份交给四项；按开发板上的下电次序（编码核 1 → 编码核 0 → vdec1 → vdec0）依次停下时，前三个只
  //    撤掉自己的项（Kept），最后一个才还页。进程号与栅栏号取开发板实测（故障一步的肇事进程与两个栅栏号），归属键
  //    用设想值
  {
    RKG_VID_SHAD_HELD Sh[8];
    int               ShadG = 0, ShadH = 0;

    memset(Sh, 0, sizeof(Sh));
    Sh[0].EngIx = 4u; Sh[0].Fmt = RKG_VID_HELD_FMT_V2; Sh[0].Pid = 0xB70u; Sh[0].VmSeq = 31u; Sh[0].Fence = 422u;
    Sh[1].EngIx = 2u; Sh[1].Fmt = RKG_VID_HELD_FMT_V2; Sh[1].Pid = 0xB70u; Sh[1].VmSeq = 31u; Sh[1].Fence = 431u;
    Sh[2].EngIx = 3u; Sh[2].Fmt = RKG_VID_HELD_FMT_V2; Sh[2].Pid = 0xB70u; Sh[2].VmSeq = 31u; Sh[2].Fence = 422u;
    Sh[3].EngIx = 0u; Sh[3].Fmt = RKG_VID_HELD_FMT_V2; Sh[3].Pid = 0xB70u; Sh[3].VmSeq = 31u; Sh[3].Fence = 431u;
    RkgVidHeldPush(&Head, &Sh[0]);
    RkgVidHeldPush(&Head, &Sh[1]);
    RkgVidHeldPush(&Head, &Sh[2]);
    RkgVidHeldPush(&Head, &Sh[3]);
    Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 31u, &ShadG) == 4u && Sh[0].Shad == &ShadG &&
          Sh[1].Shad == &ShadG && Sh[2].Shad == &ShadG && Sh[3].Shad == &ShadG,
          "records on venc1, venc0, vdec1 and vdec0 hold the shared v2 shadow: the process destroy hands it to all four");
    Out = RkgVidHeldTake(&Head, 4u, &Taken);
    Check(Taken == 1u && Out == &Sh[0] && Out->Shad == NULL && Out->Kept == 1u && RkgVidHeldRefs(Head, &ShadG) == 3u,
          "encoder core 1 stops first: its record is dropped without returning the pages (three engines still hold it)");
    Out = RkgVidHeldTake(&Head, 2u, &Taken);
    Check(Taken == 1u && Out == &Sh[1] && Out->Shad == NULL && Out->Kept == 1u && RkgVidHeldRefs(Head, &ShadG) == 2u,
          "then encoder core 0 stops: its record is dropped as well (two engines still hold it)");
    Out = RkgVidHeldTake(&Head, 3u, &Taken);
    Check(Taken == 1u && Out == &Sh[2] && Out->Shad == NULL && Out->Kept == 1u && RkgVidHeldRefs(Head, &ShadG) == 1u,
          "then vdec1 stops: its record is dropped as well (vdec0 still holds it)");
    Out = RkgVidHeldTake(&Head, 0u, &Taken);
    Check(Taken == 1u && Out == &Sh[3] && Out->Shad == &ShadG && Out->Kept == 0u && Head == NULL,
          "last, vdec0 stops: the last holder returns the shared shadow once");

    Sh[4].EngIx = 4u; Sh[4].Fmt = RKG_VID_HELD_FMT_V2; Sh[4].Pid = 0xB70u; Sh[4].VmSeq = 32u; Sh[4].Fence = 422u;
    RkgVidHeldPush(&Head, &Sh[4]);
    Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 32u, &ShadG) == 1u && Sh[4].Shad == &ShadG,
          "held only on encoder core 1: the v2 shadow goes to the engine 4 record");
    Out = RkgVidHeldTake(&Head, 4u, &Taken);
    Check(Taken == 1u && Out == &Sh[4] && Out->Shad != NULL && Out->Kept == 0u && Head == NULL,
          "encoder core 1 alone: it returns the shadow itself");

    Sh[5].EngIx = 4u; Sh[5].Fmt = RKG_VID_HELD_FMT_V2; Sh[5].Pid = 0xB70u; Sh[5].VmSeq = 33u; Sh[5].Fence = 431u;
    Sh[6].EngIx = 2u; Sh[6].Fmt = RKG_VID_HELD_FMT_V2; Sh[6].Pid = 0xB70u; Sh[6].VmSeq = 33u; Sh[6].Fence = 422u;
    RkgVidHeldPush(&Head, &Sh[5]);
    RkgVidHeldPush(&Head, &Sh[6]);
    Check(RkgVidHeldHandOver(Head, RKG_VID_HELD_FMT_V2, 33u, &ShadH) == 2u && Sh[5].Shad == &ShadH &&
          Sh[6].Shad == &ShadH, "held on encoder core 1 and encoder core 0: both records get the shared shadow");
    Out = RkgVidHeldTake(&Head, 2u, &Taken);
    Check(Taken == 1u && Out == &Sh[6] && Out->Shad == NULL && Out->Kept == 1u && RkgVidHeldRefs(Head, &ShadH) == 1u &&
          Head == &Sh[5],
          "encoder core 0 stops first: its record is dropped and the engine 4 record (its unit reset failed) keeps "
          "the shadow on the list");

    Sh[7].EngIx = 4u; Sh[7].Fmt = RKG_VID_HELD_FMT_V2; Sh[7].Pid = 0xB70u; Sh[7].VmSeq = 34u; Sh[7].Fence = 422u;
    RkgVidHeldTake(&Head, RKG_VID_HELD_ENG_ALL, &Taken);
    RkgVidHeldPush(&Head, &Sh[7]);
    Out = RkgVidHeldTake(&Head, 4u, &Taken);
    Check(Taken == 1u && Out == &Sh[7] && Out->Shad == NULL && Out->Kept == 0u && Head == NULL,
          "the process has not handed the shadow over yet: the engine 4 record is only dropped");
  }
}


void
TestVidPf (void)
{
  RKG_VID_MMU_FAULT F;
  uint32_t          Raised = 0xFFFFFFFFu;

  Section("VID-MMU-PF");

  // 1. 解码：开发板实测的现场（两组 STATUS 空闲 0x18、分页打开后 bit0 置起、页错误时 bit1；写访问是 bit5）
  RkgVidMmuFault(1u, 0x0000001Au, 0x004BF000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_PAGE && F.Write == 0u && F.Iova == 0x004BF000u && F.Clear == 1u,
        "INT_STATUS 1, STATUS 0x1a, address 0x004bf000: page fault, read, that address, clear the claimed bit");
  RkgVidMmuFault(1u, 0x0000003Au, 0x004BF000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_PAGE && F.Write == 1u,
        "the same with STATUS bit5 set (0x3a): the page fault came from a write");
  RkgVidMmuFault(2u, 0x0000001Au, 0x004BF000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_BUS && F.Write == 0u, "INT_STATUS 2: a bus read error, not a page fault");
  RkgVidMmuFault(3u, 0x0000003Au, 0x004BF000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_BOTH, "both bits at once: both kinds (they share one interrupt line)");
  RkgVidMmuFault(0u, 0x00000018u, 0u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_NONE,
        "the board's idle reading (STATUS 0x18: paging closed, bit3 idle, bit4 empty replay buffer) is no fault");
  RkgVidMmuFault(1u, 0x0000004Bu, 0x10200000u, &F);
  Check(F.Kind == RKG_VID_MMU_FLT_PAGE && F.Write == 0u && F.Iova == 0x10200000u && F.Clear == 1u &&
        (0x0000004Bu & RKG_VID_MMU_ST_FAULT) != 0u,
        "board reading of the first decode job (INT_STATUS 1, STATUS 0x4b: paging on, page fault active, idle, replay "
        "buffer not empty; address 0x10200000 = the stream block): a read page fault at that address");
  Check((0x80000003u & RKG_VID_MMU_GATE_B31) != 0u,
        "AUTO_GATING reads 0x80000003 on the board: bit31 is already set, opening paging leaves it alone");

  // 2. 动作（RkgVidPfAction，vdec0 的引擎描述 PfWaitEnd 为 0，队首没有"已判故障"）：有作业且没有在复位才上报；没有作业
  //    只记日志；复位期间只计数；没有中断恒不动作
  Check(RkgVidPfAction(0u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_REPORT,
        "a job at the head and no reset running: report DMA_PAGE_FAULTED");
  Check(RkgVidPfAction(0u, 1u, 0u, RKG_VID_MMU_FLT_BUS, 0u, 0u) == RKG_VID_PFA_REPORT,
        "a bus read error from the IOMMU is the same verdict: the engine has to be reset");
  Check(RkgVidPfAction(0u, 0u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_LOG,
        "no job in flight: only a log line (reporting would carry no faulted fence and bump the node's completion)");
  Check(RkgVidPfAction(0u, 1u, 1u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_COUNT,
        "a fault while the engine is being reset: counted only (it belongs to the next job)");
  Check(RkgVidPfAction(0u, 1u, 0u, RKG_VID_MMU_FLT_NONE, 0u, 0u) == RKG_VID_PFA_IGNORE &&
        RkgVidPfAction(0u, 0u, 1u, RKG_VID_MMU_FLT_NONE, 0u, 0u) == RKG_VID_PFA_IGNORE,
        "no interrupt at all is always ignored, whatever the other two inputs say");

  // 3. 栅栏号的单调性：肇事栅栏号低于节点 1 的最后上报值时改报后者
  Check(RkgVidPfFence(101u, 100u, &Raised) == 101u && Raised == 0u,
        "the faulting fence is ahead of the last reported value: reported as is");
  Check(RkgVidPfFence(42u, 100u, &Raised) == 100u && Raised == 1u,
        "the faulting fence 42 is below the last reported 100: report 100 instead (a lower number is 0x119 subtype 1)");
  Check(RkgVidPfFence(100u, 100u, &Raised) == 100u && Raised == 0u,
        "equal to the last reported value: reported as is, not raised");
  Check(RkgVidPfFence(42u, 100u, NULL) == 100u, "no out parameter: the same number");
  // 栅栏号回绕：高低按 (int32_t)(A - B) 判，与 wddmif.h 的 RkgFenceReportFaulted 同一口径；最后上报值为 0 时不改报
  Check(RkgVidPfFence(2u, 0xFFFFFFFEu, &Raised) == 2u && Raised == 0u,
        "wrapped: fence 2 comes after the last reported 0xFFFFFFFE: reported as is, not raised");
  Check(RkgVidPfFence(0xFFFFFFFEu, 2u, &Raised) == 2u && Raised == 1u,
        "wrapped: fence 0xFFFFFFFE comes before the last reported 2: report 2 instead");
  Check(RkgVidPfFence(0x80000005u, 0u, &Raised) == 0x80000005u && Raised == 0u,
        "nothing reported yet (last reported 0): reported as is, whatever the number");

  // 4. 故障地址本应有没有映射：三条范围条件（4 GiB、预留区、0xFFE00000）
  Check(RkgVidPfShouldMap(0x00100000ull, 0x200000ull, 0x10000000ull) == 1u,
        "0x00100000 is below the kernel reservation [0x200000, 0x10200000): this range is mapped, so the fault means "
        "the shadow table was not synced");
  Check(RkgVidPfShouldMap(0x004BF000ull, 0x200000ull, 0x10000000ull) == 0u,
        "0x004bf000 is inside the same reservation (0x200000 = 2 MiB is below it): it should never be mapped");
  Check(RkgVidPfShouldMap(0x00800000ull, 0x200000ull, 0x10000000ull) == 0u,
        "0x00800000 inside the kernel reservation [0x200000, 0x10200000): it should never be mapped");
  Check(RkgVidPfShouldMap(0xFFF00000ull, 0x200000ull, 0x10000000ull) == 0u,
        "0xfff00000 is above 0xFFE00000 (the top 2 MiB are the SRAM line buffer): it should never be mapped");
  Check(RkgVidPfShouldMap(0x3FFF0000ull, 0ull, 0ull) == 1u,
        "0x3fff0000 is still below 0xFFE00000, so with no reservation it is in range (the top 2 MiB start at "
        "0xFFE00000, not at 1 GiB)");
  Check(RkgVidPfShouldMap(0x100000000ull, 0ull, 0ull) == 0u,
        "4 GiB and above: one directory covers 4 GiB, so the shadow table never has it");
  Check(RkgVidPfShouldMap(0x004BF000ull, 0ull, 0ull) == 1u,
        "no reservation at all: any address below 0xFFE00000 is in range");
  Check(RkgVidShadSlot(0x004BF000ull).Dir == 1u && RkgVidShadSlot(0x004BF000ull).Pte == 0x0BFu,
        "the faulting address 0x004bf000 sits in directory entry 1 (4 MiB each), page table entry 0x0bf");

  // 5. 产品号：复位与页错误都不改它（开发板实测 0x53813F05，型号在 [31:16]）
  Check((0x53813F05u >> 16) == 0x5381u && (0x53813F05u & 0xFFFFu) == 0x3F05u,
        "the product id read after a reset is the board's 0x53813f05: the unit is back (model 0x5381)");

  // 6. 读回诊断的解码与判定（vid_reset.c 的 vidPfWalk 用同一对纯函数）。输入取开发板第一个作业：故障地址 0x10200000 与
  //    0x10200200，GPU 页表叶描述符 0x60000152641f47（pt_walk 的 desc[3]，物理页 0x1_5264_1000），影子页表项按
  //    影子的编码应为 0x52641107。影子目录项指向的页表页地址在日志里没有，这里设为目录的下一页 0x1_4E8C_D000
  {
    RKG_VID_PF_WALK W;
    const uint32_t  DirEnt = RkgVidMmuEnt(0x14E8CD000ull, RKG_VID_MMU_ENT_VALID);   /* 设想值 0x4E8CD101 */
    const uint32_t  PteEnt = 0x52641107u;
    const uint64_t  Leaf = 0x60000152641F47ull;
    const uint32_t  DteOk = RkgVidMmuDteSame(0x4E8CC101u, 0x4E8CC100u);
    uint32_t        V;
    int             NameOk = 1;

    Check(DirEnt == 0x4E8CD101u, "walk input: directory entry for page table 0x1_4E8C_D000 is 0x4E8CD101");
    RkgVidPfWalkDecode(0x10200000u, DirEnt, PteEnt, Leaf, &W);
    Check(W.Iova == 0x10200000u && W.DirIdx == 64u && W.PteIdx == 512u && W.DirValid == 1u &&
          W.PtPa == 0x14E8CD000ull && W.PteValid == 1u && W.PteFlags == 0x7u && W.ShadPa == 0x152641000ull,
          "walk decode 0x10200000: directory 64, pte 512, page table 0x1_4E8C_D000, shadow entry 0x52641107 -> pa "
          "0x1_5264_1000 with valid, read and write");
    Check(W.GpuMapped == 1u && W.GpuPa == 0x152641000ull && W.Same == 1u,
          "walk decode 0x10200000: GPU leaf 0x60000152641f47 -> pa 0x1_5264_1000, same page as the shadow");
    Check(RkgVidPfWalkJudge(DteOk, 1u, 0u, &W) == RKG_VID_PFW_AGREE,
          "walk judge: DTE_ADDR read 0x4E8CC100 for written 0x4E8CC101 and both tables agree -> registers and tables "
          "agree (TLB, switch order or table visibility)");
    Check(RkgVidPfWalkJudge(RkgVidMmuDteSame(0x4E8CC101u, 0x0C85B100u), 1u, 0u, &W) == RKG_VID_PFW_DTE,
          "walk judge: DTE_ADDR still reads the boot empty directory 0x0C85B100 -> directory switch, before any table");
    Check(RkgVidPfWalkJudge(DteOk, 0u, 0u, &W) == RKG_VID_PFW_READ,
          "walk judge: a table that could not be read -> incomplete");

    // 只有一组 IOMMU 的单元：快照把第二组填 0xFFFFFFFF。输入取开发板实测——RGA3 核 0 作业 13 写 0xF85A4401、组 0 读回
    //   0xF85A4400；IEP2 作业 1 写 0xF85A6401、读回 0xF85A6400。故障地址 0x129FEC00 的影子目录项 [74] 与 GPU 叶描述符都是 0
    Check(RkgVidPfDteOk(0xF85A4401u, 0xF85A4400u, 0xFFFFFFFFu, 1u) == 1u &&
          RkgVidPfDteOk(0xF85A6401u, 0xF85A6400u, 0xFFFFFFFFu, 1u) == 1u,
          "dte ok, one group (rga3 core 0 job 13, iep2 job 1 on the board): group 1 reads 0xffffffff and is not counted");
    Check(RkgVidPfDteOk(0xF85A4401u, 0xF85A4400u, 0xFFFFFFFFu, 2u) == 0u &&
          RkgVidPfDteOk(0x4E8CC101u, 0x4E8CC100u, 0x4E8CC100u, 2u) == 1u &&
          RkgVidPfDteOk(0x4E8CC101u, 0x4E8CC100u, 0x0C85B100u, 2u) == 0u,
          "dte ok, two groups: both read-backs must hold the job's directory");
    Check(RkgVidPfDteOk(0xF85A4401u, 0x0F06E100u, 0xFFFFFFFFu, 1u) == 0u &&
          RkgVidPfDteOk(0xF85A4401u, 0xF85A4400u, 0u, 0u) == 1u,
          "dte ok: group 0 still on the reset's empty directory 0x0f06e100 -> not ok; groups 0 counts group 0 only");
    {
      RKG_VID_PF_WALK W2;

      RkgVidPfWalkDecode(0x129FEC00u, 0u, 0u, 0ull, &W2);
      Check(W2.DirIdx == 74u && W2.PteIdx == 510u && W2.DirValid == 0u && W2.GpuMapped == 0u &&
            RkgVidPfWalkJudge(RkgVidPfDteOk(0xF85A4401u, 0xF85A4400u, 0xFFFFFFFFu, 1u), 1u, 0u, &W2) ==
              RKG_VID_PFW_GPU,
            "walk judge, rga3 job 13 at 0x129fec00 (directory 74, pte 510, nothing mapped on either side) -> GPU page "
            "table: the address lies outside every mapping, not a directory switch");
    }

    RkgVidPfWalkDecode(0x10200200u, DirEnt, PteEnt, Leaf, &W);
    Check(W.PteIdx == 512u && W.ShadPa == 0x152641200ull && W.GpuPa == 0x152641200ull && W.Same == 1u,
          "walk decode 0x10200200 (the second fault address): same page, offset 0x200 on both sides");

    RkgVidPfWalkDecode(0x10200000u, DirEnt, PteEnt, 0ull, &W);
    Check(W.GpuMapped == 0u && W.GpuPa == 0ull && W.Same == 0u && RkgVidPfWalkJudge(DteOk, 1u, 0u, &W) == RKG_VID_PFW_GPU,
          "walk judge: no GPU leaf (walk stopped above) -> GPU page table, residency");
    RkgVidPfWalkDecode(0x10200000u, 0u, PteEnt, Leaf, &W);
    Check(W.DirValid == 0u && W.PteValid == 0u && W.PteFlags == 0u && W.ShadPa == 0ull &&
          RkgVidPfWalkJudge(DteOk, 1u, 0u, &W) == RKG_VID_PFW_SHAD_DIR,
          "walk judge: directory entry 0 -> shadow directory entry invalid (the page table entry is ignored)");
    RkgVidPfWalkDecode(0x10200000u, DirEnt, 0u, Leaf, &W);
    Check(W.PteValid == 0u && W.ShadPa == 0ull && RkgVidPfWalkJudge(DteOk, 1u, 0u, &W) == RKG_VID_PFW_SHAD_PTE,
          "walk judge: page table entry 0 -> shadow page table entry invalid");
    RkgVidPfWalkDecode(0x10200000u, DirEnt, 0x52642107u, Leaf, &W);
    Check(W.ShadPa == 0x152642000ull && W.Same == 0u && RkgVidPfWalkJudge(DteOk, 1u, 0u, &W) == RKG_VID_PFW_SHAD_PA,
          "walk judge: shadow 0x1_5264_2000 against GPU 0x1_5264_1000 -> shadow and GPU page table differ");
    RkgVidPfWalkDecode(0x10200000u, DirEnt, 0x52641101u, Leaf, &W);
    Check(W.PteFlags == 0x1u && RkgVidPfWalkJudge(DteOk, 1u, 0u, &W) == RKG_VID_PFW_PERM,
          "walk judge: entry 0x52641101 (valid, no read bit) on a read fault -> permission bit clear");
    RkgVidPfWalkDecode(0x10200000u, DirEnt, 0x52641103u, Leaf, &W);
    Check(RkgVidPfWalkJudge(DteOk, 1u, 0u, &W) == RKG_VID_PFW_AGREE &&
          RkgVidPfWalkJudge(DteOk, 1u, 1u, &W) == RKG_VID_PFW_PERM,
          "walk judge: entry 0x52641103 (valid, read) agrees on a read fault and lacks the write bit on a write fault");
    RkgVidPfWalkDecode(0x10200000u, 0x4E8CD100u, PteEnt, Leaf, &W);
    Check(W.DirValid == 0u && W.PtPa == 0x14E8CD000ull,
          "walk decode: directory entry without the valid bit still decodes its address for the log line");

    for (V = 0u; V < RKG_VID_PFW_COUNT; V++) {
      const char *N = RkgVidPfWalkName(V);

      if (strcmp(N, "?") == 0 || strstr(N, " failed (") != NULL || strstr(N, "vdec: page fault group ") != NULL) {
        NameOk = 0;
      }
    }
    Check(NameOk == 1 && RKG_VID_PFW_COUNT == 8u && strcmp(RkgVidPfWalkName(RKG_VID_PFW_COUNT), "?") == 0,
          "walk names: eight verdicts with a name each, none contains the probe's failure-line keys; out of range '?'");
  }

  // 7. AV1 的故障归属（VID-MMU-PF 的 AV1 版本）：VSI 的 0x384 低 3 位解出种类与地址，故障属于读出这三位的引擎
  //    （引擎 1 → 节点 2），上报与否与 vdec0 同一张表。开发板上还没有 AV1 的读数：按 0、任意非零值与 0xFFFFFFFF
  //    三类输入（0xFFFFFFFF 的低 3 位为 7，三个状态位同时置起）。
  {
    RKG_VID_VSI_FAULT Vf;
    RKG_VID_PF_WALK   Wv;
    uint32_t          DteEnt = 0u;
    uint32_t          PteEnt;

    RkgVidVsiFault(0u, 0u, &Vf);
    Check(Vf.Kind == 0u && Vf.Iova == 0u && Vf.Status == 0u && Vf.Clear == 0u,
          "vsi 0x384 = 0: no interrupt, no fault address, nothing to clear");
    RkgVidVsiFault(1u, 0x10200000u, &Vf);
    Check(Vf.Kind == 1u && Vf.Iova == 0x10200000u && Vf.Status == 1u && Vf.Clear == 0u,
          "vsi 0x384 bit0 at 0x10200000 (the first decode allocation on the board): one fault kind, that address, "
          "clear by writing 0");
    RkgVidVsiFault(0xFFFFFFFFu, 0x004BF000u, &Vf);
    Check(Vf.Kind == 7u && Vf.Iova == 0x004BF000u,
          "vsi 0x384 = 0xffffffff: the low three bits (all three status bits) are the kind, the rest is ignored");
    // 归属：节点序按节点表由肇事引擎换算（vdec.c 的 vidJobNodeOf → RkgVidJobNodeOfEngine），动作按 RkgVidPfAction
    //   （AV1 与 vdec0 的引擎描述 PfWaitEnd 都为 0）
    Check(RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1) == RKG_VID_NODE_AV1 &&
          RkgVidPfAction(0u, 1u, 0u, 1u, 0u, 0u) == RKG_VID_PFA_REPORT,
          "a VSI fault with a job at the head of engine 1 and no reset running belongs to node 2 and is reported");
    Check(RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1) == RKG_VID_NODE_AV1 &&
          RkgVidPfAction(0u, 1u, 1u, 1u, 0u, 0u) == RKG_VID_PFA_COUNT,
          "a VSI fault while engine 1 is being reset is counted only (it belongs to the next job)");
    Check(RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_AV1) == RKG_VID_NODE_AV1 &&
          RkgVidPfAction(0u, 0u, 0u, 1u, 0u, 0u) == RKG_VID_PFA_LOG,
          "a VSI fault with no job in flight is logged only: there is no fence to attribute it to");
    Check(RkgVidJobNodeOfEngine(&g_vidNodes, RKG_VID_ENGINE_VDEC0) == RKG_VID_NODE_DECODE &&
          RkgVidPfAction(0u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_REPORT,
          "the same table on engine 0 still attributes to node 1: one engine's fault never speaks for the other");

    Check(RkgVidVsiDte(0x0E8CD000ull, &DteEnt) == 1u && DteEnt == 0x0E8CD001u,
          "vsi directory entry for page table 0x0_E8CD_000 is 0x0E8CD001 (32-bit address below 4 GiB, bit0 valid)");
    PteEnt = RkgVidVsiPte(0x152641000ull, RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE);
    Check(PteEnt == 0x52641015u && RkgVidVsiPtePa(PteEnt) == 0x152641000ull,
          "vsi page table entry 0x52641015: pa 0x1_5264_1000, valid and writable (the high 8 address bits sit at "
          "[11:4], unlike the second-generation table)");
    RkgVidPfWalkDecodeVsi(0x10200000u, DteEnt, PteEnt, 0x60000152641F47ull, &Wv);
    Check(Wv.DirIdx == 64u && Wv.PteIdx == 512u && Wv.DirValid == 1u && Wv.PtPa == 0x0E8CD000ull &&
          Wv.PteValid == 1u && Wv.PteFlags == 0x5u && Wv.ShadPa == 0x152641000ull && Wv.GpuMapped == 1u &&
          Wv.GpuPa == 0x152641000ull && Wv.Same == 1u &&
          RkgVidPfWalkJudgeVsi(1u, 1u, &Wv) == RKG_VID_PFW_AGREE,
          "vsi walk decode 0x10200000: directory 64, pte 512, page table 0x0_E8CD_000, entry 0x52641015 -> pa "
          "0x1_5264_1000, same page as the GPU leaf -> registers and tables agree");
    Check(RkgVidPfWalkJudgeVsi(0u, 1u, &Wv) == RKG_VID_PFW_DTE,
          "vsi walk judge: 0x38C does not read back the PTA page written for this job -> directory switch");
    RkgVidPfWalkDecodeVsi(0x10200000u, 0u, PteEnt, 0x60000152641F47ull, &Wv);
    Check(Wv.DirValid == 0u && Wv.PteValid == 0u && Wv.ShadPa == 0ull &&
          RkgVidPfWalkJudgeVsi(1u, 1u, &Wv) == RKG_VID_PFW_SHAD_DIR,
          "vsi walk judge: directory entry 0 -> the av1 shadow directory entry is invalid");
    RkgVidPfWalkDecodeVsi(0x10200000u, DteEnt, 0u, 0x60000152641F47ull, &Wv);
    Check(Wv.PteValid == 0u && RkgVidPfWalkJudgeVsi(1u, 1u, &Wv) == RKG_VID_PFW_SHAD_PTE,
          "vsi walk judge: page table entry 0 -> the av1 shadow page table entry is invalid");
    RkgVidPfWalkDecodeVsi(0x10200000u, DteEnt, 0x52641011u, 0x60000152641F47ull, &Wv);
    Check(Wv.PteFlags == 0x1u && RkgVidPfWalkJudgeVsi(1u, 1u, &Wv) == RKG_VID_PFW_AGREE,
          "vsi walk judge: entry 0x52641011 (valid, not writable) still agrees on a read fault: VSI has no read bit "
          "and the three status bits carry no direction");
    RkgVidPfWalkDecodeVsi(0x10200000u, DteEnt, PteEnt, 0ull, &Wv);
    Check(Wv.GpuMapped == 0u && RkgVidPfWalkJudgeVsi(1u, 1u, &Wv) == RKG_VID_PFW_GPU,
          "vsi walk judge: no GPU leaf -> the GPU page table has no mapping (residency)");
  }

  // 8. 编码核 0 的页错误（VID-MMU-PF 的编码版本）：两组的 INT_STATUS、PAGE_FAULT_ADDR 与 STATUS 各一组读数，故障归属
  //    到引擎 2 队首那个作业的进程与上下文。照厂商，故障的这一刻只把发生故障的那一组的 INT_MASK 写 0，作业照常执行
  //    到硬件看门狗（0x02C 的 bit8）或软件超时，之后才复位；复位期间（含等看门狗那一段）到达的故障只计数、不读寄存器。
  //    开发板上编码核还没有上过电：两组的 STATUS、DTE_ADDR 与 PAGE_FAULT_ADDR 按 0、0xFFFFFFFF 与任意非零值三类输入；
  //    同一版 IOMMU 的参照取 vdec0 的板读数 STATUS 0x00000018（空闲）与页错误的 0x0000004B；预留区
  //    [0x200000, 0x10200000)，命令缓冲地址 0x10000。
  {
    RKG_VID_NODE_TABLE T3;
    RKG_VID_MMU_FAULT  Fe;
    uint32_t           DirEnt;

    (void)RkgVidNodeLayout(1u, 1u, 1u, 0u, 0u, &T3);

    // 8.1 屏蔽的位置：ISR 在页错误时把两组的 INT_MASK（组基址 + 0x1C）写 0，与打开分页的第 6 子步同一个值
    Check(RkgVidVencMmuBase[0] + RKG_VID_MMU_INT_MASK == 0x01Cu && RkgVidVencMmuBase[1] + RKG_VID_MMU_INT_MASK == 0x05Cu &&
          RKG_VID_MMU_INT_MASK == 0x1Cu,
          "an encoder page fault masks both groups in the isr: group 0 at 0x01c, group 1 at 0x05c (group base + INT_MASK "
          "0x1c), value 0 as in rkvenc2_iommu_fault_handle");

    // 8.2 两组的读数解码：开发板上的编码核还没上过电，按三类输入；同版 IOMMU 的参照是 vdec0 的空闲 0x18 与页错误 0x4b
    RkgVidMmuFault(1u, 0x00000000u, 0x00000000u, &Fe);
    Check(Fe.Kind == RKG_VID_MMU_FLT_PAGE && Fe.Write == 0u && Fe.Iova == 0u,
          "group 0: INT_STATUS 1, STATUS 0, PAGE_FAULT_ADDR 0 (all three at their zero class) is still a read page "
          "fault at address 0 - the write table gave a zero address");
    RkgVidMmuFault(2u, 0xFFFFFFFFu, 0xFFFFFFFFu, &Fe);
    Check(Fe.Kind == RKG_VID_MMU_FLT_BUS && Fe.Write == 0u && Fe.Iova == 0xFFFFFFFFu,
          "group 1: INT_STATUS 2 with STATUS and the fault address at 0xffffffff (the all-ones class) is a bus error; "
          "the direction bit is only defined for page faults, so Write stays 0");
    RkgVidMmuFault(1u, 0x00000018u, 0x00010000u, &Fe);
    Check(Fe.Kind == RKG_VID_MMU_FLT_PAGE && Fe.Write == 0u && Fe.Iova == 0x00010000u,
          "a group page fault at the command buffer 0x10000 with the board's idle STATUS bits (0x18, the same IOMMU as "
          "vdec0) decodes as a read page fault: the idle bits play no part");
    RkgVidMmuFault(3u, 0x0000004Bu, 0x10200000u, &Fe);
    Check(Fe.Kind == RKG_VID_MMU_FLT_BOTH && Fe.Write == 0u && Fe.Iova == 0x10200000u,
          "the board's first decode page fault (STATUS 0x4b, address 0x10200000, the first allocation) on both bits: "
          "both kinds, a read; the encoder groups use the same decode");
    Check(RkgVidPfShouldMap(0x10000ull, 0x200000ull, 0x10000000ull) == 1u &&
          RkgVidPfShouldMap(0x200000ull, 0x200000ull, 0x10000000ull) == 0u &&
          RkgVidPfShouldMap(0x10200000ull, 0x200000ull, 0x10000000ull) == 1u,
          "the command buffer 0x10000 is below the kernel reservation [0x200000, 0x10200000) and the first allocation "
          "0x10200000 is the first address after it: both should be mapped, the reservation itself (0x200000) not");

    // 8.3 归属：故障属于读出这两组寄存器的引擎（引擎 2），节点序由节点表给出（三个单元都在时是节点 3）；进程号与
    //     上下文在 DPC 里从队首作业拷成值（vidJobDpcRun 的 Pid/Ctx），上报在工作项里
    //     （编码核的引擎描述 PfWaitEnd 为 1；这一组的队首都还没有"已判故障"）
    Check(RkgVidJobNodeOfEngine(&T3, RKG_VID_ENGINE_VENC0) == 3u &&
          RkgVidPfAction(1u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_REPORT,
          "an encoder page fault with a job at the head of engine 2 belongs to node 3 (the encoder node) and is "
          "reported against that job's fence, process and context");
    Check(RkgVidJobNodeOfEngine(&T3, RKG_VID_ENGINE_VENC0) == 3u &&
          RkgVidPfAction(1u, 1u, 0u, RKG_VID_MMU_FLT_BUS, 0u, 0u) == RKG_VID_PFA_REPORT,
          "an encoder bus error takes the same path as a page fault: the unit has to be reset");
    Check(RkgVidJobNodeOfEngine(&T3, RKG_VID_ENGINE_VENC0) == 3u &&
          RkgVidPfAction(1u, 1u, 1u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_COUNT,
          "an encoder fault while engine 2 is being reset is counted only");
    Check(RkgVidJobNodeOfEngine(&T3, RKG_VID_ENGINE_VENC0) == 3u &&
          RkgVidPfAction(1u, 0u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_LOG,
          "an encoder fault with no job in flight carries no fence: logged only, node 3's completion is not raised");

    // 8.4 故障之后做什么：第一次故障屏蔽该组、等看门狗或软件超时；已判过故障的作业等到 bit8 就收尾并按失败上报，
    //     随后复位；复位期间（含等看门狗那一段）只计数。没有中断恒不动作
    Check(RkgVidPfAction(1u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_REPORT,
          "first encoder page fault with a job in flight: record the scene, mask that group, let the job run to the "
          "watchdog or the 2 s software timeout (the vendor's order, unlike vdec0 which resets at once)");
    Check(RkgVidPfAction(1u, 1u, 1u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_COUNT,
          "a fault while the encoder is being reset: counted only - the reset owns the registers and its ISR does not "
          "read the core (the running flag is cleared first)");
    Check(RkgVidPfAction(1u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 1u, 0u) == RKG_VID_PFA_COUNT &&
          RkgVidPfAction(1u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 1u, 1u) == RKG_VID_PFA_END,
          "a second fault while the faulted job waits for the watchdog: counted only; when 0x02C bit8 (the watchdog) "
          "arrives the job is taken off the queue, reported failed and the reset follows");
    Check(RkgVidPfAction(1u, 0u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_LOG,
          "no job at the head: log only (there is no fence to attribute the fault to)");
    Check(RkgVidPfAction(1u, 0u, 0u, RKG_VID_MMU_FLT_NONE, 0u, 0u) == RKG_VID_PFA_IGNORE &&
          RkgVidPfAction(1u, 1u, 1u, RKG_VID_MMU_FLT_NONE, 1u, 1u) == RKG_VID_PFA_IGNORE,
          "no interrupt at all is never counted as a fault, whatever the other inputs say (a watchdog during a reset "
          "is left to the reset)");
    // 看门狗那一次中断不带 IOMMU 读数：ISR 在第一次故障时已把两组屏蔽写 0，之后的中断只有 0x02C。已判故障的作业等到
    //   bit8 就收尾，不能因为这一次没有故障种类而落进"没有中断"、只能等 2 秒的软件超时
    Check(RkgVidPfAction(1u, 1u, 0u, RKG_VID_MMU_FLT_NONE, 1u, 1u) == RKG_VID_PFA_END &&
          RkgVidPfAction(1u, 1u, 0u, RKG_VID_MMU_FLT_NONE, 1u, 0u) == RKG_VID_PFA_IGNORE,
          "the watchdog interrupt of a faulted encoder job carries no IOMMU reading (both groups are masked): it still "
          "ends the job; without the watchdog bit nothing happens");
    // 解码的两个引擎（WaitEnd 为 0）：第一次故障上报并立刻复位；已判故障的作业等复位，迟到的读数一律不动作；复位期间
    //   只计数；没有作业只记日志
    Check(RkgVidPfAction(0u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_REPORT &&
          RkgVidPfAction(0u, 0u, 0u, RKG_VID_MMU_FLT_BUS, 0u, 0u) == RKG_VID_PFA_LOG,
          "vdec0 and AV1: the first fault with a job is reported and reset at once, a fault with no job is logged "
          "only");
    Check(RkgVidPfAction(0u, 1u, 1u, RKG_VID_MMU_FLT_PAGE, 0u, 0u) == RKG_VID_PFA_COUNT &&
          RkgVidPfAction(0u, 1u, 0u, RKG_VID_MMU_FLT_PAGE, 1u, 1u) == RKG_VID_PFA_IGNORE &&
          RkgVidPfAction(0u, 1u, 1u, RKG_VID_MMU_FLT_PAGE, 1u, 1u) == RKG_VID_PFA_IGNORE,
          "vdec0 and AV1: a fault during a reset is counted only; once the job is marked faulted later readings are "
          "ignored, a timeout bit does not end it (only the reset does)");

    // 8.5 判定之前的前提：启动位已经写出且属于本作业。编码的启动序列里 0x020 在 0x028 之前写，那一段里 0x02C 上的
    //     位可能还是上一个作业留下的：T0 为 0（启动位还没写）时丢掉，不判给在飞作业
    Check(RkgVidVencJudgeGate(1u, 1u, 18446744073ull) == 1u,
          "a job that is at the head, being executed, and whose start bit has been written (T0 set before the last "
          "step) may be judged");
    Check(RkgVidVencJudgeGate(1u, 1u, 0ull) == 0u && RkgVidVencJudgeGate(0u, 1u, 18446744073ull) == 0u &&
          RkgVidVencJudgeGate(1u, 0u, 18446744073ull) == 0u,
          "no start bit yet (T0 = 0), no job being executed, or no job at the head: the bits are not this job's and "
          "are dropped - this closes the window where 0x020 is enabled and 0x028 has not cleared the old bits yet");

    // 8.6 读回诊断用的两组 DTE_ADDR：本作业的目录（第 2 版编码）与读回比较，空目录与 0 都不算一致
    DirEnt = RkgVidMmuEnt(0x14E8CD000ull, RKG_VID_MMU_ENT_VALID);
    Check(DirEnt == 0x4E8CD101u && RkgVidMmuDteSame(DirEnt, 0x4E8CD100u) != 0u &&
          RkgVidMmuDteSame(DirEnt, 0x0C85B100u) == 0u && RkgVidMmuDteSame(DirEnt, 0u) == 0u,
          "the encoder's DTE_ADDR holds the same page directory the job wrote (bit0 dropped by the read-back mask): a "
          "reading of the boot empty directory or of 0 means the switch did not happen");
  }
}
