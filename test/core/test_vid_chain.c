// test_vid_chain.c：hosttest_core 的用例之一，覆盖视频各单元的上电链与下电链——编码核 0/1、AV1、vdec1、VDPU121、
//   rkjpegd、VEPU121、RGA3、IEP2，以及编码核与 AV1 的探测单元。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// VID-PLAT-DIAG venc probe（探测单元 3、4）：入参判定（单元号收 0、2、3、4）、读数表与读数判定、读数进出参的映射、
//   编码 CRU 的平铺，以及"两张表串接"的模拟执行（核 0 段与核 1 段各失败一次的回退）。纯逻辑在 video_venc_calc.h
//   （RkgVidVencProbeReadOff、RkgVidVencProbeReadsOk、RkgVidVencProbeFillOut、RkgVidVencCruFlatten、
//   RkgVidVencUnitUp、RkgVidVencUnitDown）；video_venc_hw.c 的探测体调同一组函数，escape.c 按单元号分流。
//   模拟寄存器用 VID_SIM（PMU 与 CRU）。真实输入取 Windows 运行中的一组读数（VidVencBoardIn，platform.md 的
//   "Windows 运行中"）；编码核的 0x000、0x02C 与两组 IOMMU 的 DTE_ADDR、STATUS 还没有板上读数，按
//   三类输入（0、0xFFFFFFFF、任意非零），STATUS 另用 vdec0 的开发板读数 0x00000018 作同一 IP 的参照。
// =====================================================================================================================

void
TestVidVencProbe (void)
{
  VID_SIM             Sim;
  RKG_VID_VENC_SNAP   In;
  RKG_VID_VENC_SNAP   Snap;
  RKG_VID_VENC_RUN    Run;
  RKG_VID_CHK         Chk;
  rkgpu_esc_video_probe_in Pin;
  uint32_t            Vals[RKG_VID_VENC_PROBE_READ_COUNT];
  uint32_t            Mmu[10];
  uint32_t            HwId;
  uint32_t            Why;
  uint32_t            Val;
  uint32_t            Base;
  uint32_t            I;
  uint32_t            Bad;
  int                 Ok;

  Section("VID-PLAT-DIAG venc probe");

  // 1. 入参判定：单元 3（编码核 0）、4（编码核 1）与原有的 0、1（vdec1）、2 都收，模式 0、1、2 都收（单元 3、4 的
  //    模式 2 由探测体自己拒，见 video_venc_hw.c）；单元 9 收（IEP2），单元 10 与模式 3 拒，Val 是收到的取值（单元 5 是
  //    VDPU121、单元 6 是 rkjpegd、单元 7 是 VEPU121 四核、单元 8 是 RGA3 两核、单元 9 是 IEP2）
  Check(RKG_VID_PROBE_UNIT_VENC0 == 3u && RKG_VID_PROBE_UNIT_VENC1 == 4u,
        "encoder units are 3 (core 0) and 4 (core 1)");
  memset(&Pin, 0, sizeof(Pin));
  for (I = 0u; I < 3u; I++) {
    Pin.unit = RKG_VID_PROBE_UNIT_VENC0;
    Pin.mode = I;
    Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 1u,
          "unit 3 mode %u passes the entry check (the mode-2 refusal is the encoder probe body's)", I);
    Pin.unit = RKG_VID_PROBE_UNIT_VENC1;
    Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 1u, "unit 4 mode %u passes the entry check", I);
  }
  Pin.unit = RKG_VID_PROBE_UNIT_VDEC0;
  Pin.mode = 0u;
  Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 1u, "unit 0 still passes (vdec0 is unchanged)");
  Pin.unit = RKG_VID_PROBE_UNIT_AV1;
  Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 1u, "unit 2 still passes (av1 is unchanged)");
  Pin.unit = RKG_VID_PROBE_UNIT_VDEC1;
  Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 1u,
        "unit 1 passes the entry check (probe unit 1 has always been reserved for vdec1; its unit index is 3)");
  Pin.unit = 8u;
  Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 1u, "unit 8 (rga3, two cores) passes the entry check");
  Pin.unit = 9u;
  Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 1u, "unit 9 (iep2) passes the entry check");
  Pin.unit = 10u;
  Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 0u && Why == RKG_VID_PROBE_REF_UNIT && Val == 10u,
        "unit 10 is refused with the received value 10 (unit 9 is IEP2, which took the number this check used to refuse)");
  Pin.unit = RKG_VID_PROBE_UNIT_VENC0;
  Pin.mode = 3u;
  Check(RkgVidProbeInOk(&Pin, &Why, &Val) == 0u && Why == RKG_VID_PROBE_REF_MODE && Val == 3u,
        "mode 3 is refused with the received value 3");

  // 2. 读数表：6 个寄存器，编码核窗口内 0x000、0x02C，IOMMU 组窗口内组 0 的 0x000、0x004 与组 1 的 0x040、
  //    0x044（每组 0x40 字节；组内 DTE_ADDR 在 +0x00、STATUS 在 +0x04）
  Check(RKG_VID_VENC_PROBE_READ_COUNT == 6u && RKG_VID_SP_VENC == 5u && RKG_VID_SP_VENC_MMU == 6u,
        "mode 1 reads 6 registers; space 5 is the encoder core window, 6 is its iommu group window");
  Check(RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_HWID].Win == RKG_VID_SP_VENC &&
        RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_HWID].Off == 0x000u &&
        RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_STAT].Win == RKG_VID_SP_VENC &&
        RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_STAT].Off == 0x02Cu,
        "the encoder core window reads are 0x000 (id) and 0x02c (status)");
  Check(RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_DTE0].Win == RKG_VID_SP_VENC_MMU &&
        RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_DTE0].Off == 0x000u &&
        RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_ST0].Off == 0x004u &&
        RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_DTE1].Off == 0x040u &&
        RkgVidVencProbeReadOff[RKG_VID_VENC_PROBE_READ_ST1].Off == 0x044u,
        "iommu group 0 reads dte 0x000 / status 0x004, group 1 reads 0x040 / 0x044");

  // 3. 读数 → 出参：HwId 收 0x000，Mmu[g][0]、Mmu[g][1] 收组 g 的 DTE_ADDR 与 STATUS，其余 6 格 0
  for (I = 0u; I < RKG_VID_VENC_PROBE_READ_COUNT; I++) {
    Vals[I] = 0x10u + I;
  }
  RkgVidVencProbeFillOut(Vals, &HwId, Mmu);
  Bad = 0u;
  if (HwId != 0x10u || Mmu[0] != 0x12u || Mmu[1] != 0x13u || Mmu[5] != 0x14u || Mmu[6] != 0x15u) {
    Bad = 1u;
  }
  for (I = 2u; I < 10u; I++) {
    if (I != 5u && I != 6u && Mmu[I] != 0u) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u,
        "readings map to HwId = id, Mmu[0] = group 0 dte/status, Mmu[5] = group 1 dte/status, 6 cells stay 0");

  // 4. 读数判定：0x000 为 0 或 0xFFFFFFFF 无效，任一组 STATUS 为 0xFFFFFFFF 无效（与单元 0 同一判据），
  //    0x02C 与两组 DTE_ADDR 不判。三类输入：0、0xFFFFFFFF、任意非零；STATUS 的非零取 vdec0 的开发板读数
  //    0x00000018（同一 IP 的参照）
  for (I = 0u; I < RKG_VID_VENC_PROBE_READ_COUNT; I++) {
    Vals[I] = 0u;
  }
  Check(RkgVidVencProbeReadsOk(Vals, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_VENC &&
        Chk.Off == 0x000u && Chk.Val == 0u,
        "all-zero readings fail at item 1 (id 0 invalid), encoder core offset 0x000");
  for (I = 0u; I < RKG_VID_VENC_PROBE_READ_COUNT; I++) {
    Vals[I] = 0xFFFFFFFFu;
  }
  Check(RkgVidVencProbeReadsOk(Vals, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_VENC &&
        Chk.Off == 0x000u && Chk.Val == 0xFFFFFFFFu,
        "all-one readings fail at item 1 (id 0xffffffff invalid)");
  for (I = 0u; I < RKG_VID_VENC_PROBE_READ_COUNT; I++) {
    Vals[I] = 0u;
  }
  Vals[RKG_VID_VENC_PROBE_READ_HWID] = 0x00000001u;   // 编码核还没有板上读数：任意非零
  Vals[RKG_VID_VENC_PROBE_READ_STAT] = 0u;            // 空闲的编码核 0x02c 读 0，不判
  Vals[RKG_VID_VENC_PROBE_READ_DTE0] = 0u;            // 分页未打开时 DTE_ADDR 可以是 0，不判
  Vals[RKG_VID_VENC_PROBE_READ_ST0] = 0x00000018u;    // vdec0 的 STATUS 开发板实测 0x00000018（同一 IP）
  Vals[RKG_VID_VENC_PROBE_READ_DTE1] = 0x7F0E1000u;   // 任意非零
  Vals[RKG_VID_VENC_PROBE_READ_ST1] = 0x00000018u;
  Check(RkgVidVencProbeReadsOk(Vals, &Chk) == 1u,
        "a non-zero id with status 0x18 (the vdec0 board reading) and a zero 0x02c / dte passes");
  Vals[RKG_VID_VENC_PROBE_READ_ST0] = 0xFFFFFFFFu;
  Check(RkgVidVencProbeReadsOk(Vals, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_VENC_MMU &&
        Chk.Off == 0x004u && Chk.Val == 0xFFFFFFFFu,
        "group 0 status 0xffffffff fails at item 2, iommu group offset 0x004");
  Vals[RKG_VID_VENC_PROBE_READ_ST0] = 0x00000018u;
  Vals[RKG_VID_VENC_PROBE_READ_ST1] = 0xFFFFFFFFu;
  Check(RkgVidVencProbeReadsOk(Vals, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_VENC_MMU &&
        Chk.Off == 0x044u && Chk.Val == 0xFFFFFFFFu,
        "group 1 status 0xffffffff fails at item 3, iommu group offset 0x044");
  Vals[RKG_VID_VENC_PROBE_READ_HWID] = 0xFFFFFFFFu;
  Vals[RKG_VID_VENC_PROBE_READ_ST1] = 0x00000018u;
  Check(RkgVidVencProbeReadsOk(Vals, &Chk) == 0u && Chk.Item == 1u &&
        Chk.Off == 0x000u && Chk.Val == 0xFFFFFFFFu,
        "the id is judged before both status registers (0xffffffff id wins over valid status)");
  Vals[RKG_VID_VENC_PROBE_READ_HWID] = 0xFFFFFFFEu;   // 任意非零（非 0xffffffff）
  Check(RkgVidVencProbeReadsOk(Vals, &Chk) == 1u,
        "an id of 0xfffffffe is not 0 or 0xffffffff and passes (no board reading for the id yet)");

  // 5. 编码 CRU 的平铺（探测出参的 SnapVenc 三行）：6 个寄存器按声明顺序，Valid 不平铺
  VidVencBoardIn(&In);
  memset(&Snap, 0, sizeof(Snap));
  Snap.Valid = 0x5A5A5A5Au;
  Snap.Sel102 = 0x00000208u;
  Snap.Sel104 = 0x00000209u;
  Snap.Gate47 = 0x00000073u;
  Snap.Gate48 = 0x0000007Fu;
  Snap.Rst47 = 0x0000007Cu;
  Snap.Rst48 = 0x0000003Cu;
  Vals[0] = 0u;
  RkgVidVencCruFlatten(&Snap, Mmu);
  Check(Mmu[0] == 0x00000208u && Mmu[1] == 0x00000209u && Mmu[2] == 0x00000073u &&
        Mmu[3] == 0x0000007Fu && Mmu[4] == 0x0000007Cu && Mmu[5] == 0x0000003Cu,
        "the venc cru flatten writes sel102, sel104, gate47, gate48, rst47, rst48 (declaration order)");

  // 6. 单元 3 的两张表串接：上电表 6 笔（板读数组，内存复位跳过），下电表 3 笔，收尾回到"能为编码单元上电"
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Check(RkgVidVencCanPowerOn(&In, &Chk) == 1u, "[board] unit 3 starts from a state that may power on");
  Base = Sim.NWr;
  Ok = (int)RkgVidVencUnitUp(0u, &VidSimCb, &Sim, &Run);
  Check(Ok == 1 && Sim.NWr - Base == 6u && Run.Fail == RKG_VID_VENC_RUN_OK && Run.Core0On == 1u &&
        Run.Core1On == 0u && Run.Unit == 0u,
        "[board] unit 3 powers core 0 on with 6 writes and leaves core 1 untouched (res %d)", Ok);
  VidCheckWr(&Sim, Base, VidVencUp0Wr, 6u, "venc unit 3 up");
  Base = Sim.NWr;
  Ok = (int)RkgVidVencUnitDown(0u, &VidSimCb, &Sim, &Run);
  Check(Ok == 1 && Sim.NWr - Base == 3u && Run.Core0On == 0u && Run.Fail == RKG_VID_VENC_RUN_OK,
        "[board] unit 3 powers core 0 off with 3 writes (res %d)", Ok);
  VidCheckWr(&Sim, Base, VidVencDown0Wr, 3u, "venc unit 3 down");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 1u,
        "[board] after the unit-3 probe the state may power on again");

  // 7. 单元 4：上电 12 笔（核 0 的 6 笔 + 核 1 的 6 笔），下电反序 6 笔（先核 1、再核 0）
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Base = Sim.NWr;
  Ok = (int)RkgVidVencUnitUp(1u, &VidSimCb, &Sim, &Run);
  Check(Ok == 1 && Sim.NWr - Base == 12u && Run.Core0On == 1u && Run.Core1On == 1u,
        "[board] unit 4 powers core 0 then core 1 on with 12 writes (res %d)", Ok);
  VidCheckWr(&Sim, Base, VidVencUp0Wr, 6u, "venc unit 4 up (core 0)");
  VidCheckWr(&Sim, Base + 6u, VidVencUp1Wr, 6u, "venc unit 4 up (core 1)");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 1u && RkgVidVencCanAccess1(&Snap, &Chk) == 1u,
        "[board] after the two up tables both cores pass the access check");
  Base = Sim.NWr;
  Ok = (int)RkgVidVencUnitDown(1u, &VidSimCb, &Sim, &Run);
  Check(Ok == 1 && Sim.NWr - Base == 6u && Run.Core1On == 0u && Run.Core0On == 0u,
        "[board] unit 4 powers core 1 then core 0 off with 6 writes (reverse order, res %d)", Ok);
  VidCheckWr(&Sim, Base, VidVencDown1Wr, 3u, "venc unit 4 down (core 1)");
  VidCheckWr(&Sim, Base + 3u, VidVencDown0Wr, 3u, "venc unit 4 down (core 0)");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanPowerOn(&Snap, &Chk) == 1u,
        "[board] after the unit-4 probe both domains are off and may power on again");

  // 8. 核 0 段失败：上电的第 1 笔写（GATE_CON(47) 关门控）读回不符，回退只补下电表第 3 步的 1 笔（电源没动）
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Sim.CorruptWr = 1u;
  Sim.CorruptXor = 1u;
  Ok = (int)RkgVidVencUnitUp(1u, &VidSimCb, &Sim, &Run);
  Check(Ok == 0 && Sim.NWr == 2u && Run.Fail == RKG_VID_VENC_RUN_UP0 && Run.Core0On == 0u &&
        Run.Core1On == 0u,
        "a core-0 up failure stops at once: the rollback is the single gate close of down step 3 (2 writes)");
  Check(Run.Seq.Step == 1u && Run.Seq.Space == RKG_VID_SP_CRU && Run.Seq.Off == RKG_VID_CRU_GATE47 &&
        Run.Seq.Expect == 0x00000073u && Run.Seq.Last == 0x00000072u,
        "the failure point is up step 1: cru 0x8bc expect 0x73 got 0x72");
  Check(VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE47, 0x00730073u),
        "the write after the failure is the rollback's gate47 close");
  for (I = 0u; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Off == RKG_VID_CRU_GATE48 || Sim.J[I].Off == RKG_VID_CRU_SEL104) {
      break;
    }
  }
  Check(I == Sim.NWr, "no core 1 register (gate48/sel104) is written when the core 0 segment fails");

  // 9. 核 1 段失败：上电的第 7 笔写（GATE_CON(48) 关门控，核 1 的第 1 笔）读回不符，回退是核 1 下电表第 3 步的
  //    1 笔，之后核 0 的整条下电表（3 笔）——反序收尾不受核 1 段失败的影响
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  Sim.CorruptWr = 7u;
  Sim.CorruptXor = 1u;
  Ok = (int)RkgVidVencUnitUp(1u, &VidSimCb, &Sim, &Run);
  Check(Ok == 0 && Sim.NWr == 11u && Run.Fail == RKG_VID_VENC_RUN_UP1 && Run.FailCore == 1u &&
        Run.Core0On == 0u && Run.Core1On == 0u,
        "a core-1 up failure rolls back one gate write and then powers core 0 off (11 writes)");
  Check(Run.Seq.Step == 1u && Run.Seq.Space == RKG_VID_SP_CRU && Run.Seq.Off == RKG_VID_CRU_GATE48 &&
        Run.Seq.Expect == 0x0000007Fu && Run.Seq.Last == 0x0000007Eu,
        "the failure point is core 1 up step 1: cru 0x8c0 expect 0x7f got 0x7e");
  VidCheckWr(&Sim, 0u, VidVencUp0Wr, 6u, "venc unit 4 up (core 0) before the core 1 failure");
  Check(VidWrIs(&Sim, 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE48, 0x007F007Fu),
        "the write after the failure is the core 1 rollback's gate48 close");
  VidCheckWr(&Sim, 8u, VidVencDown0Wr, 3u, "venc unit 4 down (core 0) after the core 1 failure");

  // 10. 核 1 的前提判定不通过：核 0 上电之后 0x290 的 bit5 读不到（冻结读数），判定在第 5 项拒绝，核 0 关回
  //     断电（3 笔），核 1 的门控一笔不写
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  VidSimFreezeSkip(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8003u, 1u);  // 放过上电表第 7 步的那次读
  Ok = (int)RkgVidVencUnitUp(1u, &VidSimCb, &Sim, &Run);
  Check(Ok == 0 && Run.Fail == RKG_VID_VENC_RUN_CHK1 && Run.Chk.Item == 5u && Run.Chk.Off == 0x290u &&
        Run.Chk.Val == 0xFFFF8003u && Run.Core0On == 0u,
        "the core-1 power-on check refuses at item 5 when 0x290 bit 5 reads 0, and core 0 is powered off");
  Check(Sim.NWr == 9u, "the check refusal writes 6 up + 3 down = 9 registers (no core 1 write)");
  VidCheckWr(&Sim, 6u, VidVencDown0Wr, 3u, "venc unit 4 down (core 0) after the core 1 check refusal");

  // 11. 核 1 的前提判定拒绝之后关核 0 也失败：与第 10 例同样的冻结，另在核 0 下电第 1 笔（空闲请求 0x10C 的写）
  //     翻转 bit4 的数据位，0x118 的应答位随之等不到（10000 次轮询超时）。段保持 CHK1、Chk 保留判定的项、偏移
  //     与读数，RollFail 置 1、Roll 指出关核 0 的失败步，核 0 仍记为上电
  VidVencBoardIn(&In);
  VidVencSimInit(&Sim, &In);
  VidSimFreezeSkip(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR, 0xFFFF8003u, 1u);  // 放过上电表第 7 步的那次读
  Sim.CorruptWr = 7u;                       // 核 0 下电第 1 步的 0x10C 写（上电表的 6 笔之后）
  Sim.CorruptXor = RKG_VID_VENC0_IDLE_BIT;
  Ok = (int)RkgVidVencUnitUp(1u, &VidSimCb, &Sim, &Run);
  Check(Ok == 0 && Run.Fail == RKG_VID_VENC_RUN_CHK1 && Run.RollFail == 1u && Run.FailCore == 0u &&
        Run.Core0On == 1u,
        "a failed core-0 power-off keeps the CHK1 segment, sets RollFail and leaves core 0 marked on");
  Check(Run.Chk.Item == 5u && Run.Chk.Space == RKG_VID_SP_PMU && Run.Chk.Off == 0x290u &&
        Run.Chk.Val == 0xFFFF8003u,
        "the refusal reason in Chk survives the failed rollback: item 5, pmu 0x290 reads 0xFFFF8003");
  Check(Run.Roll.Step == 1u && Run.Roll.Space == RKG_VID_SP_PMU && Run.Roll.Off == RKG_VID_PMU_ACK &&
        Run.Roll.Expect == RKG_VID_VENC0_IDLE_BIT && (Run.Roll.Last & RKG_VID_VENC0_IDLE_BIT) == 0u &&
        Run.Roll.Polls == RKG_VID_SEQ_POLLS,
        "the rollback failure is core 0 down step 1: pmu 0x118 bit 4 never rises (10000 polls)");
  Check(Sim.NWr == 7u && VidWrIs(&Sim, 6u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x00100010u),
        "the failed rollback writes only the core-0 idle request after the 6 up writes (7 writes total)");
}

// =====================================================================================================================
// VID-PLAT-PWR venc chain（编码核 0 按需上电的上电链与整设备下电的下电链）：开关 Parameters\VideoEnc 的换算、四项前置
//   条件、上电链失败之后要关什么、0x000 的读数核对，以及链上的表串起来的整条写序列（header-only
//   video_venc_calc.h；video_venc_hw.c 的 RkgVidVencLifeUp、RkgVidVencLifeDown 与 video_hw.c 的 vidEncSwitchRead
//   用同一份）。规则见 docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-EN 的编码一节与
//   docs\video\encode\kernel\design.md 的"上电链与下电链"。
//   真实输入取 Windows 运行中的一组读数（VidVencBoardIn，platform.md 的"Windows 运行中"）：PD_VCODEC 上电、两核
//   都断电，PD_VDPU（bit10）与 PD_AV1（bit12）也断电——vdec0 与 AV1 的链没有执行过，编码的链仍然完成。编码核还没
//   在开发板上过电：0x000、0x02C、两组 STATUS 与 DTE_ADDR 按 0、0xFFFFFFFF 与任意非零值三类输入；开关按不设、0、
//   1、2、空串与其他取值各判一次。
// =====================================================================================================================

// 链用例的空页目录编码值：与 vdec0 的用例同一个地址（VID_MMU_DTE 的取值），低 4 位由硬件忽略；DTE 的读回值按
//   RKG_VID_MMU_DTE_RD_MASK 掩掉低 4 位（开发板实测 DTE_ADDR 不保存低 4 位）
#define VID_VENC_CHAIN_DTE    0x80000001u
#define VID_VENC_CHAIN_DTE_RD (VID_VENC_CHAIN_DTE & RKG_VID_MMU_DTE_RD_MASK)
// 上电链第 5 步的三笔写（0x024 ← 0x3FF、0x020 ← 0、0x028 ← 0xFFFFFFFF），写值手算
static const VID_WR_EXP VidVencChainPreWr[3] = {
  { 5, RKG_VID_SP_VENC, RKG_VID_VENC_INTMASK, RKG_VID_VENC_IRQ_ALL },
  { 5, RKG_VID_SP_VENC, RKG_VID_VENC_INTEN,   0x00000000u },
  { 5, RKG_VID_SP_VENC, RKG_VID_VENC_INTCLR,  0xFFFFFFFFu },
};

// 上电链第 6 步的两笔写：清中断（0x028 ← 0xFFFFFFFF）与清状态（0x02C ← 0）。不做软复位：没有 0x014 的写，也没有
//   等 0x02C bit2 的轮询（开发板实测：这一步的轮询在空闲的编码核上 1000 次都不置位）
static const VID_WR_EXP VidVencChainClrWr[2] = {
  { 6, RKG_VID_SP_VENC, RKG_VID_VENC_INTCLR,      0xFFFFFFFFu },
  { 6, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000000u },
};

// 上电链第 10 步的两笔写：两组的 INT_MASK ← 3（组 0 在 +0x1C、组 1 在 +0x5C）
static const VID_WR_EXP VidVencChainIrqWr[2] = {
  { 10, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON },
  { 10, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON },
};

// 下电链的前四笔：两组的 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF
static const VID_WR_EXP VidVencChainHeadWr[4] = {
  { 1, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK, 0x00000000u },
  { 1, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK, 0x00000000u },
  { 2, RKG_VID_SP_VENC,     RKG_VID_VENC_INTEN,   0x00000000u },
  { 3, RKG_VID_SP_VENC,     RKG_VID_VENC_INTMASK, RKG_VID_VENC_IRQ_ALL },
};

void
TestVidVencChain (void)
{
  static const wchar_t Want[] = L"VideoEnc";
  // 上电链失败之后要关什么：阶段 → {MaskOff, Groups, PowerOff}
  static const uint32_t PlanW[11][3] = {
    { 0u, 0u, 0u },   // 0  没有失败
    { 0u, 0u, 0u },   // 1  能否为编码单元上电：一笔寄存器都没写
    { 0u, 0u, 0u },   // 2  上电表：入口已回退到断电
    { 0u, 0u, 1u },   // 3  能否访问编码核 0
    { 0u, 0u, 1u },   // 4  读 0x000
    { 0u, 0u, 1u },   // 5  0x024、0x020、0x028 三笔
    { 0u, 0u, 1u },   // 6  清中断与清状态两笔
    { 0u, 0u, 1u },   // 7  两组打开分页：已打开的组由入口倒序关掉
    { 0u, 2u, 1u },   // 8  读两组的 STATUS、DTE_ADDR（只读，不会失败）
    { 0u, 2u, 1u },   // 9  置"编码在运行"（不会失败）
    { 1u, 2u, 1u },   // 10 两组 INT_MASK ← 3
  };
  const wchar_t  *Name = RKG_VID_SW_ENC_REG_NAME;
  RKG_VID_VENC_SNAP In;
  RKG_VID_VENC_SNAP Snap;
  RKG_VID_VENC_RUN  Run;
  RKG_VID_MMU_RUN   MmuRun;
  RKG_VID_VENC_UP_FAIL Plan;
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_CHK       Chk;
  RKG_VID_SW        Sw;
  VID_SIM           Sim;
  uint32_t          I;
  uint32_t          R;
  uint32_t          Same;
  uint32_t          Bad;
  int               Ok;

  Section("VID-PLAT-PWR venc chain");

  // 1. 开关的值名：Parameters 子键下的 DWORD，启动设备与每次回到 D0 时读（取值语义与 VideoEnable 同一纯函数）
  Same = 1u;
  for (I = 0u; I < sizeof(Want) / sizeof(Want[0]); I++) {
    if (Name[I] != Want[I]) {
      Same = 0u;
      break;
    }
  }
  Check(Same == 1u, "venc switch name is Parameters\\VideoEnc (DWORD, read at start device and at every D0)");

  // 2. 取值换算：不设、0、1、2（写回与刷新都成功、写回失败、刷新失败（后者与开关读失败的情形同判））、其它值
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "no value (default): the encoder stays off, nothing is written back and no line is logged");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "value 0: the encoder stays off, nothing is written back, no line is logged");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "value 1: power encoder core 0 at start device and at every D0, the registry value is left alone");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "value 2: write 0 back and flush first, then power the encoder once");
  Check(RkgVidSwitchPlan(1u, 2u, 0u, 0u, &Sw) == RKG_VID_SW_R_ONCE_SET && Sw.On == 0u && Sw.WriteBack == 1u,
        "value 2 with the write-back of 0 failed: the encoder stays off and the failed step is the write-back");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 0u, &Sw) == RKG_VID_SW_R_ONCE_FLUSH && Sw.On == 0u && Sw.WriteBack == 1u,
        "value 2 with the flush failed: the encoder stays off (the written 0 reaches the disk with the lazy flush)");
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u && Sw.WriteBack == 0u,
        "value 3 is not 0, 1 or 2: treated as 0, the encoder stays off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "value 0xffffffff (unspecified) is treated as 0, the encoder stays off");
  // 缺省开（VideoEnable、VideoAv1、VideoEnc 的单元描述 SwDefaultOn = 1）：只有"没有这个值"改按 1，其余取值与上面相同
  Check(RkgVidSwitchPlanDef(0u, 0u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_DEFAULT_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "default on, no value: power the unit, nothing is written back");
  Check(RkgVidSwitchPlanDef(0u, 0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "default off, no value: the unit stays off (same as RkgVidSwitchPlan)");
  Check(RkgVidSwitchPlanDef(1u, 0u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u,
        "default on, value 0: an explicit 0 keeps the unit off");
  Check(RkgVidSwitchPlanDef(1u, 1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u,
        "default on, value 1: power the unit");
  Check(RkgVidSwitchPlanDef(1u, 2u, 1u, 1u, 0u, &Sw) == RKG_VID_SW_R_ONCE_FLUSH && Sw.On == 0u && Sw.WriteBack == 1u,
        "default on, value 2 with the flush failed: the unit stays off for this start device or D0");
  Check(RkgVidSwitchPlanDef(1u, 3u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "default on, value 3: treated as 0, the unit stays off");
  Check(RkgVidSwitchPlanDef(0u, 0u, 1u, 1u, 1u, NULL) == RKG_VID_SW_R_DEFAULT_ON,
        "default on, no value, no output struct: the reason is still returned");

  // 3. 值存在但读不出来：空串（REG_SZ、长度为 0）与其它读失败都不是缺省情形——按 0 处理并写一行原因；只有
  //    "值不存在"（0xC0000034）才是缺省、不记日志。区别由 RkgVidVencSwitchReadReason 换算
  Check(RkgVidVencSwitchReadReason(0xC0000034u) == RKG_VID_SW_R_OFF,
        "the value is absent (STATUS_OBJECT_NAME_NOT_FOUND): default, the encoder stays off and no line is logged");
  Check(RkgVidVencSwitchReadReason(0xC0000024u) == RKG_VID_SW_R_READ,
        "an empty string value (REG_SZ, STATUS_OBJECT_TYPE_MISMATCH): not a REG_DWORD, treated as 0 with one reason line");
  Check(RkgVidVencSwitchReadReason(0xC0000022u) == RKG_VID_SW_R_READ,
        "the key cannot be read (STATUS_ACCESS_DENIED): treated as 0 with one reason line");

  // 4. 四项有效前置条件：整条不执行时返回第一个不满足的项，顺序是 窗口 → 失效 → 在运行 → 只计算变体；
  //    混合调度下 HwSch 不再跳过编码上电（保留参数位与 RKG_VID_VENC_SKIP_HWSCH 常量值 4）。各项都不看 vdec0 与 AV1
  Check(RkgVidVencChainSkip(1u, 0u, 0u, 0u, 0u) == RKG_VID_VENC_SKIP_NONE,
        "all preconditions hold (HwSch=0): the power-on chain runs");
  Check(RkgVidVencChainSkip(1u, 0u, 0u, 1u, 0u) == RKG_VID_VENC_SKIP_NONE,
        "all preconditions hold under hardware scheduling (HwSch=1): mixed scheduling does not skip the encoder chain");
  Check(RkgVidVencChainSkip(0u, 1u, 1u, 1u, 1u) == RKG_VID_VENC_SKIP_WIN,
        "the core 0 window or its iommu group window is not mapped: the chain is skipped (first item)");
  Check(RkgVidVencChainSkip(1u, 1u, 1u, 1u, 1u) == RKG_VID_VENC_SKIP_BROKEN,
        "the encoder state is broken: the chain is skipped until the device restarts");
  Check(RkgVidVencChainSkip(1u, 0u, 1u, 1u, 1u) == RKG_VID_VENC_SKIP_ON,
        "the encoder is already on (repeated D0): the chain is skipped");
  Check(RkgVidVencChainSkip(1u, 0u, 0u, 1u, 1u) == RKG_VID_VENC_SKIP_MCDM,
        "compute-only variant (RKG_MCDM) with HwSch=1: still skipped as MCDM");
  Check(RkgVidVencChainSkip(1u, 0u, 0u, 0u, 1u) == RKG_VID_VENC_SKIP_MCDM,
        "compute-only variant (RKG_MCDM): the encoder node is not reported, the chain is skipped");
  Bad = 0u;
  for (I = 0u; I < 32u; I++) {
    // bit0 = 窗口已映射，bit1 = 失效，bit2 = 在运行，bit3 = HwSch（不跳过），bit4 = 只计算变体：
    //   bit0 为 1 且 bit1/bit2/bit4 为 0（I == 1 或 I == 9）时可以执行
    R = RkgVidVencChainSkip((I & 1u) ? 1u : 0u, (I & 2u) ? 1u : 0u, (I & 4u) ? 1u : 0u, (I & 8u) ? 1u : 0u,
                            (I & 16u) ? 1u : 0u);
    if ((R == RKG_VID_VENC_SKIP_NONE) != (I == 1u || I == 9u)) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "32 combinations of preconditions: the chain runs for both HwSch=0 and HwSch=1 whenever win/broken/on/mcdm allow");

  // 5. 上电链各阶段失败之后要关什么：第 1、2 步没有要收的（第 2 步的失败由入口回退），第 3～7 步只下电，
  //    第 8、9 步还要关两组分页，第 10 步先把两组的屏蔽写回 0。结构里只有编码自己的四项：没有 vdec0 与 AV1 的
  //    门控、电源位或标志
  Bad = 0u;
  for (I = 0u; I < 11u; I++) {
    RkgVidVencUpFailPlan(I, &Plan);
    if (Plan.Stage != I || Plan.MaskOff != PlanW[I][0] || Plan.Groups != PlanW[I][1] ||
        Plan.PowerOff != PlanW[I][2]) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "every stage 0..10 maps to its unwind plan (mask off, groups to close, power off)");
  RkgVidVencUpFailPlan(RKG_VID_VENC_UP_STAGE_CLR, &Plan);
  Check(Plan.MaskOff == 0u && Plan.Groups == 0u && Plan.PowerOff == 1u,
        "a failure at step 6 (clear interrupts and status) only powers core 0 off: no paging is open yet");
  Check(sizeof(RKG_VID_VENC_UP_FAIL) == 16u && offsetof(RKG_VID_VENC_UP_FAIL, Stage) == 0u &&
        offsetof(RKG_VID_VENC_UP_FAIL, MaskOff) == 4u && offsetof(RKG_VID_VENC_UP_FAIL, Groups) == 8u &&
        offsetof(RKG_VID_VENC_UP_FAIL, PowerOff) == 12u,
        "the unwind plan carries the encoder's four words only: no vdec0 or av1 field");

  // 6. 上电链第 4 步的读数核对：0 与 0xFFFFFFFF 无效，其余（含开发板上还没有的任意非零值）通过；离群值按
  //    编码核窗口的 0x000 写进原因
  Check(RkgVidVencChainHwIdOk(0u, &Chk) == 0u && Chk.Item == 1u && Chk.Space == RKG_VID_SP_VENC &&
        Chk.Off == RKG_VID_VENC_CORE_ID && Chk.Val == 0u,
        "hwid 0x00000000 is invalid: item 1, encoder window 0x000, the reading is written to the reason");
  Check(RkgVidVencChainHwIdOk(0xFFFFFFFFu, &Chk) == 0u && Chk.Val == 0xFFFFFFFFu,
        "hwid 0xffffffff (bus reads as all ones) is invalid");
  Check(RkgVidVencChainHwIdOk(VID_VENC_CHAIN_HWID, &Chk) == 1u && RkgVidVencChainHwIdOk(0x00000001u, &Chk) == 1u,
        "any other reading passes (the encoder has not been powered on the board yet)");

  // 7. 整条上电链的写序列逐笔：核 0 上电表 6 笔 → 0x024、0x020、0x028 3 笔 → 清中断与清状态
  //    2 笔（不做软复位）→ 两组打开分页 10 笔 → 两组 INT_MASK ← 3 的 2 笔，共 23 笔。起点是开发板读数：PD_VCODEC
  //    上电、两核都断电；0x02C 冻结在开发板实测的 0x00000000（安全清除不会完成），链照样走完
  VidVencBoardIn(&In);
  Check((In.Pwr & (1u << 10)) != 0u && (In.Pwr & RKG_VID_AV1_PWR_BIT) != 0u,
        "[board] the starting readings have PD_VDPU (bit10) and PD_AV1 (bit12) powered off: the vdec0 and av1 chains "
        "did not run, and the encoder chain still completes");
  VidVencSimInit(&Sim, &In);
  Sim.Vec[0x000u / 4u] = VID_VENC_CHAIN_HWID;
  Sim.VecMmu[0x004u / 4u] = 0x00000018u;       // 组 0 的 STATUS：与 vdec0 的开发板读数同一套（空闲、分页未开）
  Sim.VecMmu[0x044u / 4u] = 0x00000018u;       // 组 1
  Sim.VecMmu[0x024u / 4u] = 0x80000003u;       // 组 0 的 AUTO_GATING
  Sim.VecMmu[0x064u / 4u] = 0x80000003u;       // 组 1
  VidSimFreeze(&Sim, RKG_VID_SP_VENC, RKG_VID_VENC_CORE_STATUS, 0x00000000u);   // 开发板实测：上电后 0x02C 恒为 0
  memset(&Run, 0, sizeof(Run));
  memset(&Fail, 0, sizeof(Fail));
  memset(&MmuRun, 0, sizeof(MmuRun));
  Check(RkgVidVencCanPowerOn(&In, &Chk) == 1u, "[board] step 1: the encoder power-on check passes");
  Ok = (int)RkgVidVencUnitUp(0u, &VidSimCb, &Sim, &Run);
  Check(Ok == 1 && Run.Core0On == 1u && Run.Core1On == 0u && Sim.NWr == 6u,
        "step 2: the core 0 power-on table completes with 6 writes and core 1 is not powered (res %d)", Ok);
  VidCheckWr(&Sim, 0u, VidVencUp0Wr, 6u, "venc chain step 2");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanAccess0(&Snap, &Chk) == 1u, "step 3: after the power-on table the access check passes");
  Check(RkgVidVencSeqChainPre(&VidSimCb, &Sim, &Fail) == 1u && Sim.NWr == 9u,
        "step 5: the three interrupt writes complete (mask all, int enable 0, clear all)");
  VidCheckWr(&Sim, 6u, VidVencChainPreWr, 3u, "venc chain step 5");
  R = Sim.Delay5;
  Check(RkgVidVencSeqChainClr(&VidSimCb, &Sim, &Fail) == 1u && Sim.NWr == 11u && Sim.Delay5 == R,
        "[board] step 6: clear interrupts and status (2 writes), no soft reset, no 5 us delay, with 0x02c stuck at 0");
  VidCheckWr(&Sim, 9u, VidVencChainClrWr, 2u, "venc chain step 6");
  Check(RKG_VID_VENC_UP_STAGE_CLR == 6u && RKG_VID_VENC_SEQ_CLR_STEPS == 2u &&
        RkgVidVencSeqClr[0].Op == RKG_VID_SEQ_WRITE && RkgVidVencSeqClr[1].Op == RKG_VID_SEQ_WRITE &&
        RkgVidVencSeqClr[0].Mask == 0u && RkgVidVencSeqClr[1].Mask == 0u,
        "the power-on chain step 6 table has two plain writes and no poll step (the soft reset is not part of it)");
  Check(RkgVidMmuOnRunBank(&VidSimCb, &Sim, &RkgVidVencMmuBank, VID_VENC_CHAIN_DTE, &MmuRun) == RKG_VID_MMU_OK &&
        Sim.NWr == 21u, "step 7: both iommu groups open with the empty page directory (5 writes each)");
  Check(VidWrIs(&Sim, 11u, RKG_VID_SP_VENC_MMU, 0x000u, VID_VENC_CHAIN_DTE) &&
        VidWrIs(&Sim, 13u, RKG_VID_SP_VENC_MMU, 0x01Cu, 0u) &&
        VidWrIs(&Sim, 15u, RKG_VID_SP_VENC_MMU, 0x008u, RKG_VID_MMU_CMD_ON) &&
        VidWrIs(&Sim, 16u, RKG_VID_SP_VENC_MMU, 0x040u, VID_VENC_CHAIN_DTE) &&
        VidWrIs(&Sim, 18u, RKG_VID_SP_VENC_MMU, 0x05Cu, 0u) &&
        VidWrIs(&Sim, 20u, RKG_VID_SP_VENC_MMU, 0x048u, RKG_VID_MMU_CMD_ON),
        "step 7: group 0 first then group 1, each with dte, zap, int mask 0, auto gating and enable paging");
  Check(Sim.VecMmu[0x000u / 4u] == VID_VENC_CHAIN_DTE_RD && Sim.VecMmu[0x040u / 4u] == VID_VENC_CHAIN_DTE_RD,
        "step 7: both groups hold the page directory's [31:4] in dte_addr (the low 4 bits are not stored)");
  Check(RkgVidVencSeqChainIrqOn(&VidSimCb, &Sim, &Fail) == 1u && Sim.NWr == 23u,
        "step 10: both groups' INT_MASK <- 3 (page fault and bus error), two writes");
  VidCheckWr(&Sim, 21u, VidVencChainIrqWr, 2u, "venc chain step 10");
  Bad = 0u;
  for (I = 0u; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_VENC && Sim.J[I].Off == RKG_VID_VENC_CLEAR) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "the power-on chain never writes 0x014 (no safe clear request: the vendor does not soft reset at "
        "power-on)");
  Check(Sim.Vec[RKG_VID_VENC_INTMASK / 4u] == RKG_VID_VENC_IRQ_ALL && Sim.Vec[RKG_VID_VENC_INTEN / 4u] == 0u &&
        Sim.Vec[RKG_VID_VENC_INTCLR / 4u] == 0xFFFFFFFFu && Sim.Vec[RKG_VID_VENC_CORE_STATUS / 4u] == 0u &&
        Sim.VecMmu[0x01Cu / 4u] == RKG_VID_IRQ_MASK_ON && Sim.VecMmu[0x05Cu / 4u] == RKG_VID_IRQ_MASK_ON,
        "the chain ends with mask 0x3ff and int enable 0 on the core, INT_MASK 3 on both groups");

  // 8. 链只写编码自己的寄存器：编码链不写 vdec0 与 AV1 的窗口，也不写它们的门控、电源位与 VSI 分页。写序列里
  //    出现别的寄存器组或别的 CRU/PMU 偏移时这里失败（"编码失败时 vdec0 与 AV1 保持运行"的代码侧判据）
  Bad = 0u;
  for (I = 0u; I < Sim.NWr; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_VDEC0 || Sim.J[I].Space == RKG_VID_SP_AV1DEC ||
        Sim.J[I].Space == RKG_VID_SP_VSI) {
      Bad = 1u;
    }
    if (Sim.J[I].Space == RKG_VID_SP_CRU && Sim.J[I].Off != RKG_VID_CRU_SEL102 &&
        Sim.J[I].Off != RKG_VID_CRU_GATE47) {
      Bad = 1u;
    }
    if (Sim.J[I].Space == RKG_VID_SP_PMU && Sim.J[I].Off != RKG_VID_PMU_PWR && Sim.J[I].Off != RKG_VID_PMU_REQ) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "all %u writes stay inside the encoder: no vdec0 or av1 window, gate, power bit or vsi write",
        Sim.NWr);

  // 9. 下电链的写序列：两组的 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF 4 笔 → 两组关闭分页 10 笔
  //    → 核 0 的下电表 3 笔，共 17 笔。清零写日志之后逐笔核对
  Sim.NWr = 0u;
  memset(&Fail, 0, sizeof(Fail));
  Check(RkgVidVencSeqChainDown(&VidSimCb, &Sim, &Fail) == 1u && Sim.NWr == 4u,
        "down step 1..3: both masks 0, int enable 0 and the core's mask written to 0x3ff (4 writes)");
  VidCheckWr(&Sim, 0u, VidVencChainHeadWr, 4u, "venc power-off chain head");
  Check(RkgVidMmuOffRunBank(&VidSimCb, &Sim, &RkgVidVencMmuBank, &MmuRun) == RKG_VID_MMU_OK && Sim.NWr == 14u,
        "down step 6: both groups close, group 1 first (5 writes each)");
  Check(VidWrIs(&Sim, 4u, RKG_VID_SP_VENC_MMU, 0x048u, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, 6u, RKG_VID_SP_VENC_MMU, 0x05Cu, 0u) &&
        VidWrIs(&Sim, 11u, RKG_VID_SP_VENC_MMU, 0x01Cu, 0u) &&
        VidWrIs(&Sim, 13u, RKG_VID_SP_VENC_MMU, 0x008u, RKG_VID_MMU_CMD_UNSTALL),
        "down step 6: group 1 first then group 0, each leaves INT_MASK 0 and no paging");
  Check(RkgVidVencSeqPowerOff(0u, &VidSimCb, &Sim, &Fail) == 1u && Sim.NWr == 17u,
        "down step 7: the core 0 power-off table completes with 3 writes");
  VidCheckWr(&Sim, 14u, VidVencDown0Wr, 3u, "venc power-off chain step 7");
  Check((Sim.Pmu[RKG_VID_PMU_PWR / 4u] & 0x00000040u) != 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000020u) == 0u &&
        Sim.Cru[RKG_VID_CRU_GATE47 / 4u] == 0x0073u &&
        (Sim.VecMmu[0x004u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u &&
        (Sim.VecMmu[0x044u / 4u] & RKG_VID_MMU_ST_PAGING) == 0u,
        "after the down chain: PD_VENC0 off (pwr bit6 set, repair bit5 clear), five gates closed, paging off");
}

// =====================================================================================================================
// VID-ENC-KERN 编码核 1 的上电链与下电链：开关 Parameters\VideoEnc1 的换算（与 VideoEnc 同一份 RkgVidSwitchPlan）、
//   四项前置条件（核 0 已上电、核 1 的窗口、失效与已在运行）、核 1 单独的上电与下电表（RkgVidVenc1SeqPowerOn /
//   RkgVidVenc1SeqPowerOff）、复位入口按核 1 的 CRU 复位表（RkgVidVencRstRunCore），以及失败之后要关什么
//   （RkgVidVenc1UpFailPlan）。header-only video_venc_calc.h；video_venc_hw.c 的 RkgVidVenc1LifeUp / LifeDown /
//   RkgVidVenc1Reset 用同一份。
//   真实输入取 Windows 运行中的编码读数（VidVencBoardIn）再把编码核 0 置为"已上电、已撤出空闲"：PD_VENC0 的 pwr 与
//   repair 位、0x120 的空闲位按 platform.md 的表；核 1 仍是断电（pwr bit7 为 1、repair bit6 为 0）。这组读数是核 1
//   的上电链在核 0 的链完成之后的起点。核 1 的 0x000、0x02C 与两组 STATUS 还没有板上读数，按 0、0xFFFFFFFF 与任意
//   非零值三类输入。
// =====================================================================================================================

// 核 1 上电链的起点：板读数按"编码核 0 已上电、已撤出空闲"构造（核 1 仍断电）。PD_VENC0 的 pwr 位清 0、repair 位置 1，
//   0x120 的空闲位清 0；核 1 的 pwr 位（bit7）保持 1、repair 位（bit6）保持 0
static void
VidVenc1Core0OnIn (RKG_VID_VENC_SNAP *S)
{
  VidVencBoardIn(S);
  S->Pwr &= ~RKG_VID_VENC0_PWR_BIT;
  S->Repair |= RKG_VID_VENC0_REPAIR_BIT;
  S->Idle &= ~RKG_VID_VENC0_IDLE_BIT;
}

// 失败计划：阶段 → {MaskOff, Groups, PowerOff}
static const uint32_t VidVenc1PlanW[8][3] = {
  { 0u, 0u, 0u },   // 0 没有失败
  { 0u, 0u, 0u },   // 1 能否为核 1 上电：一笔寄存器都没写
  { 0u, 0u, 0u },   // 2 核 1 的上电表：入口已回退到核 1 断电
  { 0u, 0u, 1u },   // 3 能否访问核 1：已上电
  { 0u, 0u, 1u },   // 4 读 0x000
  { 0u, 0u, 1u },   // 5 复位入口：它已关闭自己打开的组
  { 0u, 2u, 1u },   // 6 读两组的 STATUS、置"在运行"
  { 1u, 2u, 1u },   // 7 两组 INT_MASK ← 3：先写回 0，再关分页与下电
};

// 写日志里的次序标记（定义在 VID-PLAT-PWR vdec1 chain 一节；vdec1 与编码核 1 的下电链共用，只记标记在写序列里的位置）
static void VidVdec1SimMark(VID_SIM *S, uint32_t Mark);

// 编码核 1 下电链的次序标记（与 vdec1 的 0xEE 不同）：单元复位、还扣留各一笔，都不是寄存器写
#define VID_VENC1_SIM_UNIT_RESET 0xEDu
#define VID_VENC1_SIM_SHAD_REL   0xECu

// 编码核 1 下电链的模拟执行（RkgVidVenc1LifeDown 的次序）：停复位工作项（不写寄存器，模拟里没有这一步）→ 屏蔽 →
//   停单元（RkgVidEngPowerDownStop：DroppedBusy 模拟"清队列清掉了已启动的队首"，Held 模拟"引擎 4 还有扣留"，经
//   RkgVidDownStopPlan 定计划；计划为复位时记一笔"单元复位"标记，ResetFails 为 1 模拟复位失败，回 RKG_VID_DOWN_FAIL
//   并停在这里；成功时把模拟的两组 INT_MASK 直接置 3——复位入口的末两笔不写日志——再写一次四笔屏蔽）→ 清"编码核 1 在
//   运行" → 两组关闭分页 → 还扣留（不写寄存器）→ 核 1 的下电表。返回停单元一段的结果（RKG_VID_DOWN_*）
static uint32_t
VidVenc1DownSim (VID_SIM *S, uint32_t *Running, uint32_t DroppedBusy, uint32_t Held, uint32_t ResetFails)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  Mmu;
  uint32_t         Plan;

  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidVencSeqChainDown(&VidSimCb, S, &Fail);   // 1～3：两组的 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF
  Plan = RkgVidDownStopPlan(DroppedBusy, Held);        // 4：清队列之后按计划先复位单元
  if (Plan == RKG_VID_DOWN_RESET) {
    VidVdec1SimMark(S, VID_VENC1_SIM_UNIT_RESET);
    if (ResetFails != 0u) {
      return RKG_VID_DOWN_FAIL;                        // 复位失败：不关闭分页、不下电、不还扣留
    }
    S->VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK) / 4u] = RKG_VID_IRQ_MASK_ON;
    S->VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK) / 4u] = RKG_VID_IRQ_MASK_ON;
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVencSeqChainDown(&VidSimCb, S, &Fail); // 复位过之后重写这三笔屏蔽
  }
  *Running = 0u;                                       // 5：清"编码核 1 在运行"（模拟同步例程的直接改）
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCb, S, &RkgVidVencMmuBank, &Mmu);   // 6：两组关闭分页
  VidVdec1SimMark(S, VID_VENC1_SIM_SHAD_REL);          // 还引擎 4 的扣留（不写寄存器）
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidVenc1SeqPowerOff(&VidSimCb, S, &Fail);   // 7：核 1 的下电表
  return Plan;
}

void
TestVidVenc1Chain (void)
{
  static const wchar_t Want[] = L"VideoEnc1";
  const wchar_t   *Name = RKG_VID_SW_ENC1_REG_NAME;
  RKG_VID_VENC_SNAP In;
  RKG_VID_VENC_SNAP Snap;
  RKG_VID_VENC_RUN  Run;
  RKG_VID_VENC_RST  Rst;
  RKG_VID_VENC_UP_FAIL Plan;
  RKG_VID_MMU_RUN   MmuRun;
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_SEQ_FAIL  Roll;
  RKG_VID_CHK       Chk;
  RKG_VID_SW        Sw;
  VID_SIM           Sim;
  uint32_t          I;
  uint32_t          R;
  uint32_t          Same;
  uint32_t          Bad;
  uint32_t          Base;
  uint32_t          Running;
  uint32_t          Case;
  uint32_t          DownPlan;
  uint32_t          Cru47 = 0u;
  uint32_t          Cru48 = 0u;
  int               Ok;

  Section("VID-ENC-KERN venc1 chain");

  // 1. 开关的值名与换算：VideoEnc1 与 VideoEnc、VideoAv1 用同一份纯函数（值名 VideoEnc1 在 video_venc_calc.h；
  //    单元描述里的 VideoEnc1 与核 1 的上电链由验收的代码核对）
  Same = 1u;
  for (I = 0u; I < sizeof(Want) / sizeof(Want[0]); I++) {
    if (Name[I] != Want[I]) {
      Same = 0u;
      break;
    }
  }
  Check(Same == 1u, "venc1 switch name is Parameters\\VideoEnc1 (DWORD, read at start device and at every D0)");
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoEnc1 absent (default): encoder core 1 stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoEnc1 = 0: encoder core 1 stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoEnc1 = 1: power encoder core 1 after the core 0 chain, the registry value is left alone");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoEnc1 = 2: write 0 back and flush first, then power encoder core 1 once");
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoEnc1 = 3 is not 0, 1 or 2: treated as 0, encoder core 1 stays off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoEnc1 = 0xffffffff (unspecified) is treated as 0, encoder core 1 stays off");

  // 2. 四项前置条件：顺序是 核 0 已上电 → 窗口 → 失效 → 已在运行。核 0 没有上电时最先跳过（它的表以核 0 已上电
  //    为前提）；硬件调度与只计算变体由核 0 的链先跳过（核 0 不在，这里第 0 项即拒绝）
  Check(RkgVidVenc1ChainSkip(0u, 1u, 0u, 0u) == RKG_VID_VENC1_SKIP_CORE0,
        "encoder core 0 is not powered: the core 1 chain is skipped (first item) and writes one W line");
  Check(RkgVidVenc1ChainSkip(1u, 0u, 0u, 0u) == RKG_VID_VENC1_SKIP_WIN,
        "the core 1 window or its iommu group window is not mapped: the chain is skipped");
  Check(RkgVidVenc1ChainSkip(1u, 1u, 1u, 0u) == RKG_VID_VENC1_SKIP_BROKEN,
        "encoder core 1 is broken since an earlier failed sequence: the chain is skipped");
  Check(RkgVidVenc1ChainSkip(1u, 1u, 0u, 1u) == RKG_VID_VENC1_SKIP_ON,
        "encoder core 1 is already running (repeated D0): the chain is skipped");
  Check(RkgVidVenc1ChainSkip(1u, 1u, 0u, 0u) == RKG_VID_VENC1_SKIP_NONE,
        "all four preconditions hold: the core 1 chain runs");
  Bad = 0u;
  for (I = 0u; I < 16u; I++) {
    R = RkgVidVenc1ChainSkip((I & 1u) ? 1u : 0u, (I & 2u) ? 1u : 0u, (I & 4u) ? 1u : 0u, (I & 8u) ? 1u : 0u);
    if ((R == RKG_VID_VENC1_SKIP_NONE) != (I == 3u)) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "16 combinations of the four preconditions: the chain runs only when all four hold");

  // 3. 失败之后要关什么：第 1、2 段没有要收的（第 2 段的入口已回退，第 5 段由复位入口自己关分页），第 6 段关两组
  //    分页，第 7 段还先把屏蔽写回 0。核 0 的上电链与它的分页不在本结构里
  Bad = 0u;
  for (I = 0u; I < 8u; I++) {
    RkgVidVenc1UpFailPlan(I, &Plan);
    if (Plan.Stage != I || Plan.MaskOff != VidVenc1PlanW[I][0] || Plan.Groups != VidVenc1PlanW[I][1] ||
        Plan.PowerOff != VidVenc1PlanW[I][2]) {
      Bad = 1u;
    }
  }
  Check(Bad == 0u, "every stage 0..7 of the core 1 chain maps to its unwind plan (mask off, groups, power off)");
  RkgVidVenc1UpFailPlan(RKG_VID_VENC1_UP_STAGE_RESET, &Plan);
  Check(Plan.MaskOff == 0u && Plan.Groups == 0u && Plan.PowerOff == 1u,
        "a failure at the reset entry closes no paging here (the entry closes what it opened) and powers core 1 off");

  // 4. 起点：核 0 已上电、已撤出空闲、核 1 断电时"能否为编码核 1 上电"通过；核 1 的上电表 6 笔（板读数下内存复位
  //    跳过），之后"能否访问编码核 1"通过、核 1 的下电表 3 笔
  VidVenc1Core0OnIn(&In);
  Check(RkgVidVencCanPowerOn1(&In, &Chk) == 1u,
        "[board] the core 0 readings with PD_VENC0 powered and out of idle pass the core 1 power-on check");
  VidVencSimInit(&Sim, &In);
  memset(&Run, 0, sizeof(Run));
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  Ok = (int)RkgVidVenc1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Check(Ok == (int)RKG_VID_SEQ_DONE && Sim.NWr == 6u, "core 1 power-on table: 6 writes with the board readings (memory reset skipped) (res %d, writes %u)", Ok, Sim.NWr);
  VidCheckWr(&Sim, 0u, VidVencUp1Wr, 6u, "venc1 power-on table");
  VidVencSimSnap(&Sim, &Snap);
  Check(RkgVidVencCanAccess1(&Snap, &Chk) == 1u, "after the core 1 power-on table the access check passes");
  Sim.NWr = 0u;
  Ok = (int)RkgVidVenc1SeqPowerOff(&VidSimCb, &Sim, &Fail);
  Check(Ok == (int)RKG_VID_SEQ_DONE && Sim.NWr == 3u, "core 1 power-off table: 3 writes (idle request, power off, seven gates) (res %d, writes %u)", Ok, Sim.NWr);
  VidCheckWr(&Sim, 0u, VidVencDown1Wr, 3u, "venc1 power-off table");

  // 5. 核 1 的复位入口前半段按核 1 的 CRU 复位表：软复位（0x014 的写让模拟置起 bit2）→ 读 0x000 核对 → 两组打开
  //    分页。软复位成功时不拉复位线；两组分页都打开，读回的分页位为 1
  VidVenc1Core0OnIn(&In);
  VidVencSimInit(&Sim, &In);
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  (void)RkgVidVenc1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Sim.Vec[RKG_VID_VENC_CORE_ID / 4u] = VID_VENC_CHAIN_HWID;
  Sim.VecMmu[0x004u / 4u] = 0x00000018u;
  Sim.VecMmu[0x044u / 4u] = 0x00000018u;
  memset(&Rst, 0, sizeof(Rst));
  Ok = (int)RkgVidVencRstRunCore(1u, VID_VENC_CHAIN_DTE, &VidSimCb, &Sim, &Rst);
  Check(Ok == 1 && Rst.Cru == 0u && Rst.Groups == 2u && Rst.HwId == VID_VENC_CHAIN_HWID,
        "core 1 reset: soft reset completes, the id check passes and both iommu groups open (cru 0)");
  Check(Sim.VecMmu[0x000u / 4u] == VID_VENC_CHAIN_DTE_RD && Sim.VecMmu[0x040u / 4u] == VID_VENC_CHAIN_DTE_RD,
        "core 1 reset: both groups hold the empty page directory's [31:4] in dte_addr");
  Bad = 0u;
  Cru47 = 0u;
  Cru48 = 0u;
  for (I = 0u; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_CRU && Sim.J[I].Off == RKG_VID_CRU_RST47) {
      Cru47++;
    }
    if (Sim.J[I].Space == RKG_VID_SP_CRU && Sim.J[I].Off == RKG_VID_CRU_RST48) {
      Cru48++;
    }
  }
  Check(Cru47 == 0u && Cru48 == 0u, "core 1 reset with a completed soft reset touches neither cru reset line");

  // 6. 安全清除等不到（0x02C 冻结为 0）：核 1 的复位改走 SOFTRST_CON(48) 的两笔，不碰核 0 的 SOFTRST_CON(47)
  Sim.CorruptWr = 0u;
  Sim.FrSpace = RKG_VID_SP_VENC;
  Sim.FrOff = RKG_VID_VENC_CORE_STATUS;
  Sim.FrVal = 0x00000000u;
  Sim.FrLeft = 6u;
  Sim.FrSkip = 0u;
  Sim.NWr = 0u;
  memset(&Rst, 0, sizeof(Rst));
  Ok = (int)RkgVidVencRstRunCore(1u, VID_VENC_CHAIN_DTE, &VidSimCb, &Sim, &Rst);
  Cru47 = 0u;
  Cru48 = 0u;
  for (I = 0u; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_CRU && Sim.J[I].Off == RKG_VID_CRU_RST47) {
      Cru47++;
    }
    if (Sim.J[I].Space == RKG_VID_SP_CRU && Sim.J[I].Off == RKG_VID_CRU_RST48) {
      Cru48++;
    }
  }
  Check(Ok == 1 && Rst.Cru == 1u && Rst.Stage == RKG_VID_VENC_RST_NONE && Rst.Groups == 2u,
        "[board] core 1 reset with 0x02c stuck at 0 (the safe clear never completes): cru reset, then paging opens");
  Check(Cru48 == 2u && Cru47 == 0u, "the core 1 cru reset writes SOFTRST_CON(48) twice (hold, release) and not (47)");

  // 7. 同一次冻结下核 0 的复位仍走 SOFTRST_CON(47)：RkgVidVencRstRun 与按核入口的参数一致。核 0 的 write 序列没变
  VidVenc1Core0OnIn(&In);
  VidVencSimInit(&Sim, &In);
  (void)RkgVidVenc0SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Sim.Vec[RKG_VID_VENC_CORE_ID / 4u] = VID_VENC_CHAIN_HWID;
  Sim.FrSpace = RKG_VID_SP_VENC;
  Sim.FrOff = RKG_VID_VENC_CORE_STATUS;
  Sim.FrVal = 0x00000000u;
  Sim.FrLeft = 6u;
  Sim.FrSkip = 0u;
  Sim.NWr = 0u;
  memset(&Rst, 0, sizeof(Rst));
  Ok = (int)RkgVidVencRstRun(VID_VENC_CHAIN_DTE, &VidSimCb, &Sim, &Rst);
  Check(Ok == 1 && Rst.Cru == 1u, "the core 0 reset entry (RkgVidVencRstRun) takes the same cru path under the same "
        "frozen 0x02c");
  Bad = 0u;
  Cru47 = 0u;
  Cru48 = 0u;
  for (I = 0u; I < Sim.NWr && I < VID_SIM_JOURNAL; I++) {
    if (Sim.J[I].Space == RKG_VID_SP_CRU && Sim.J[I].Off == RKG_VID_CRU_RST47) {
      Cru47++;
    }
    if (Sim.J[I].Space == RKG_VID_SP_CRU && Sim.J[I].Off == RKG_VID_CRU_RST48) {
      Cru48++;
    }
  }
  Check(Cru47 == 2u && Cru48 == 0u, "RkgVidVencRstRun still writes the core 0 cru reset table (47) twice");

  // 8. 下电链的次序（设计判断第 1 表）：屏蔽四笔 → 停单元（复位时多一笔"单元复位"标记，成功之后重写四笔屏蔽）→
  //    清"编码核 1 在运行" → 两组关闭分页 10 笔 → 还扣留 → 核 1 的下电表 3 笔。起点是核 1 上电表之后的"在运行"：
  //    两组分页按上电链打开之后的状态（STATUS 的 bit0 置起），关闭分页的停顿与退出停顿两步才执行
  for (Case = 0u; Case < 3u; Case++) {
    VidVenc1Core0OnIn(&In);
    VidVencSimInit(&Sim, &In);
    memset(&Fail, 0, sizeof(Fail));
    memset(&Roll, 0, sizeof(Roll));
    (void)RkgVidVenc1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_STATUS) / 4u] = RKG_VID_MMU_ST_PAGING;
    Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_STATUS) / 4u] = RKG_VID_MMU_ST_PAGING;
    Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK) / 4u] = RKG_VID_IRQ_MASK_ON;
    Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK) / 4u] = RKG_VID_IRQ_MASK_ON;
    Base = Sim.NWr;
    Running = 1u;
    DownPlan = VidVenc1DownSim(&Sim, &Running, (Case == 0u) ? 0u : 1u, (Case == 2u) ? 1u : 0u, 0u);
    Check(DownPlan == ((Case == 0u) ? RKG_VID_DOWN_IDLE : RKG_VID_DOWN_RESET) && Running == 0u,
          "%s: no unit reset is needed or it completes, the running flag is cleared; plan %u",
          (Case == 0u) ? "board measured (all core 1 jobs done at stop)" :
          (Case == 1u) ? "running head purged, nothing held" : "head not started, a held shadow table", DownPlan);
    if (Case == 0u) {
      Check(Sim.NWr - Base == 18u,
            "the idle down chain adds 18 entries: 4 masks, 10 paging-off writes, the held release and 3 power-off "
            "writes; entries %u", Sim.NWr - Base);
      VidCheckWr(&Sim, Base + 0u, VidVencChainHeadWr, 4u, "venc1 power-off chain head");
      Check(VidWrIs(&Sim, Base + 4u, RKG_VID_SP_VENC_MMU, 0x048u, RKG_VID_MMU_CMD_STALL) &&
            VidWrIs(&Sim, Base + 6u, RKG_VID_SP_VENC_MMU, 0x05Cu, 0u) &&
            VidWrIs(&Sim, Base + 11u, RKG_VID_SP_VENC_MMU, 0x01Cu, 0u) &&
            VidWrIs(&Sim, Base + 13u, RKG_VID_SP_VENC_MMU, 0x008u, RKG_VID_MMU_CMD_UNSTALL),
            "no unit reset: paging closes right after the four masks, group 1 first then group 0");
      Check(VidWrIs(&Sim, Base + 14u, VID_VENC1_SIM_SHAD_REL, 0u, 0u),
            "the held shadow table is released after both groups' paging is closed, before the power-off table");
      VidCheckWr(&Sim, Base + 15u, VidVencDown1Wr, 3u, "venc1 power-off table");
    } else {
      Check(Sim.NWr - Base == 23u,
            "the resetting down chain adds 23 entries: 4 masks, the unit reset, 4 masks again, 10 paging-off writes, "
            "the held release and 3 power-off writes; entries %u", Sim.NWr - Base);
      VidCheckWr(&Sim, Base + 0u, VidVencChainHeadWr, 4u, "venc1 power-off chain head");
      Check(VidWrIs(&Sim, Base + 4u, VID_VENC1_SIM_UNIT_RESET, 0u, 0u),
            "the unit reset mark sits between the first mask write and the second one");
      VidCheckWr(&Sim, Base + 5u, VidVencChainHeadWr, 4u, "venc1 power-off chain head after the unit reset");
      Check(VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_INT_MASK, 0u) &&
            VidWrIs(&Sim, Base + 6u, RKG_VID_SP_VENC_MMU, RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_INT_MASK, 0u) &&
            VidWrIs(&Sim, Base + 9u, RKG_VID_SP_VENC_MMU, 0x048u, RKG_VID_MMU_CMD_STALL),
            "the reset entry leaves both masks at 3; the chain writes them back to 0 before the first paging-off write");
      Check(VidWrIs(&Sim, Base + 19u, VID_VENC1_SIM_SHAD_REL, 0u, 0u),
            "the held shadow table is released after both groups' paging is closed");
      VidCheckWr(&Sim, Base + 20u, VidVencDown1Wr, 3u, "venc1 power-off table");
    }
  }
  // 复位失败：只有四笔屏蔽与"单元复位"标记，没有关闭分页、还扣留与下电表的项；两组分页仍打开、PD_VENC1 仍上电、
  //    "编码核 1 在运行"保留（实际的下电链在这里直接返回）
  VidVenc1Core0OnIn(&In);
  VidVencSimInit(&Sim, &In);
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  (void)RkgVidVenc1SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
  Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_STATUS) / 4u] = RKG_VID_MMU_ST_PAGING;
  Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_STATUS) / 4u] = RKG_VID_MMU_ST_PAGING;
  Base = Sim.NWr;
  Running = 1u;
  DownPlan = VidVenc1DownSim(&Sim, &Running, 1u, 0u, 1u);
  Check(DownPlan == RKG_VID_DOWN_FAIL && Sim.NWr - Base == 5u && Running == 1u,
        "running head purged and the unit reset fails: only the four masks and the reset mark, no paging-off, held "
        "release or power-off write; plan %u, entries %u", DownPlan, Sim.NWr - Base);
  VidCheckWr(&Sim, Base + 0u, VidVencChainHeadWr, 4u, "venc1 power-off chain head");
  Check(VidWrIs(&Sim, Base + 4u, VID_VENC1_SIM_UNIT_RESET, 0u, 0u) &&
        (Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP0 + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Sim.VecMmu[(RKG_VID_VENC_MMU_GROUP1 + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VENC1_REPAIR_BIT) != 0u,
        "after the failed unit reset: both groups keep paging and pd_venc1 stays on");

  (void)MmuRun;
}

// =====================================================================================================================
// VID-PLAT-DIAG av1 probe（探测单元 2 的两张表串接）：探测（video_hw.c 的 RkgVidProbe 公共段加 video_av1_hw.c 的 vidAv1ProbeBody）在模拟寄存器上
//   的执行次序——vdec0 的上电表 →"能否为 AV1 上电"判定 → AV1 的上电表 →（模式 1 的"能否访问 AV1"判定与 5 个
//   读数走 MMIO，模拟寄存器里没有这一步）→ AV1 的下电表 → vdec0 的下电表。串接跑的是探测体调用的同一组纯
//   函数（video_calc.h 与 video_av1_calc.h 的表、video_seq_calc.h 的执行器），探测体改变次序时下面的写数断言会点名。
//   模拟寄存器用 VID-PLAT-PWR seq 的 VID_SIM，起点是板冷启动（VidSnapColdPmuLxCru，与 VID-PLAT-PWR av1 同一
//   组）：PD_AV1 断电、内存已断电（AV1 上电表跳过第 6 步，5 笔写）、AV1 的六个门控全关。
//   覆盖：全部成功（vdec0 上电 18 笔 + AV1 上电 5 笔 + AV1 下电 3 笔 + vdec0 下电 10 笔，四段逐笔核对，收尾
//   PD_AV1 与 PD_VDPU 都断电、六个门控全关）；vdec0 段失败（首笔写读回不符，回退只有下电第 7 步的 3 笔，AV1
//   段一笔不写）；AV1 段失败（上电首笔读回不符，回退是下电第 3 步的一笔，之后 vdec0 整条下电）；"能否为 AV1
//   上电"判定不通过（PD_AV1 已上电的设想状态，判定第 3 项拒绝，AV1 段一笔不写，vdec0 整条下电）。
// =====================================================================================================================

// 探测单元 2 的纯表部分（video_hw.c 的 RkgVidProbe 公共段加 video_av1_hw.c 的 vidAv1ProbeBody 的执行次序，模式 1 与 2 的读数除外）。
//   Mode 是探测的模式（RKG_VID_PROBE_MODE_*）：模式 2 在 AV1 上电之后执行复位段（video_av1_hw.c 的
//   RkgVidAv1Reset 的次序；探测的标志为假，模拟里没有标志的清与置），成功时读数之后关闭 VSI 分页（1 笔）。
//   模拟里 swreg0 的读数由调用者预先写进 S->Av1[0]（模式 2 的复位段要核对它）。Stage 出参：0 = vdec0 段失败
//   （回退切片由 RkgVidSeqPowerOn 内部完成），1 = "能否为 AV1 上电"判定拒绝，2 = AV1 上电失败（回退切片由
//   RkgVidAv1SeqPowerOn 内部完成），3 = 全部成功；Rst 出参：0 = 本模式没有复位段，1 = 复位段成功，2 = 复位段
//   失败（探测继续整条下电）。Chk 只在 Stage 1 时有效
// 探测用例的设想 PTA 页地址：4 KiB 对齐、4 GiB 以下（与链条用例的 VID_AV1_CHAIN_PTA 同一口径，两节各用各的，
//   互不依赖取值）
#define VID_AV1_PROBE_PTA   0x00030000u

static void
VidAv1ProbeSim (VID_SIM *S, uint32_t Mode, uint32_t *Stage, RKG_VID_CHK *Chk, uint32_t *Rst)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_AV1_SNAP ASnap;
  uint32_t HwId;
  uint32_t Base;

  *Stage = 3u;
  *Rst = 0u;
  // 1. vdec0 的整张上电表（探测体调 video_hw.c 的 RkgVidUnitPowerOn：判定、表与回退；模拟里只跑表与回退）
  Base = S->NWr;
  if (RkgVidSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    *Stage = 0u;
    return;                                      // vdec0 段失败：探测直接收尾，AV1 段一笔不写
  }
  Check(S->NWr - Base == 18u, "av1 probe sim: the vdec0 power-on table is 18 writes (%u)", S->NWr - Base);
  // 2. "能否为 AV1 上电"判定（探测体用 vdec0 上电之后的 AV1 快照）
  VidAv1SimSnap(S, &ASnap);
  if (RkgVidAv1CanPowerOn(&ASnap, Chk) == 0u) {
    *Stage = 1u;
    RkgVidSeqPowerOff(&VidSimCb, S, &Fail);          // 判定失败：整条下电，AV1 段一笔不写
    return;
  }
  // 3. AV1 的上电表（失败时内部已按切片回退到断电）
  if (RkgVidAv1SeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    *Stage = 2u;
    RkgVidSeqPowerOff(&VidSimCb, S, &Fail);          // AV1 段失败：vdec0 整条下电
    return;
  }
  // 4. 模式 2 的复位段（RkgVidAv1Reset 的次序，探测的标志为假所以没有标志的清与置）：复位表 → swreg0 核对 →
  //    swreg1 ← 0 → VSI 关闭分页 → 打开分页（设备级空目录在模拟里直接用传入的 PTA 页地址）→ 清 0x384
  if (Mode == RKG_VID_PROBE_MODE_RESET) {
    *Rst = 1u;
    if (RkgVidAv1SeqReset(&VidSimCb, S, &Fail) == 0u) {
      *Rst = 2u;                                 // 复位失败：不读数，探测继续整条下电
    } else {
      HwId = S->Av1[RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off / 4u];
      if (HwId == 0u || HwId == 0xFFFFFFFFu) {
        *Rst = 2u;
      } else {
        S->Av1[RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_SW1].Off / 4u] = 0u;
        (void)RkgVidVsiOff(&VidSimCb, S, &Fail);
        if (RkgVidVsiOn(&VidSimCb, S, VID_AV1_PROBE_PTA, &Fail) == 0u) {
          *Rst = 2u;
          (void)RkgVidVsiOff(&VidSimCb, S, &Fail);   // 分页状态不明：先写 0x388 ← 0（与复位入口同一做法）
        } else {
          S->Vsi[RKG_VID_VSI_STATUS / 4u] = 0u;      // 清 0x384（模拟窗口直写，与链体同一写法）
        }
      }
    }
  }
  // 5. 模式 2 的读数之后关闭 VSI 分页（复位成功才有分页可关）
  if (*Rst == 1u) {
    (void)RkgVidVsiOff(&VidSimCb, S, &Fail);
  }
  // 6、7. 反序下电：AV1 的下电表、vdec0 的下电表（模式 0、1 与 2 都做）
  RkgVidAv1SeqPowerOff(&VidSimCb, S, &Fail);
  RkgVidSeqPowerOff(&VidSimCb, S, &Fail);
}

void
TestVidAv1Probe (void)
{
  VID_SIM Sim;
  RKG_VID_CHK Chk;
  uint32_t Stage;
  uint32_t Rst;
  uint32_t N;

  Section("VID-PLAT-DIAG av1 probe");

  // 1. 全部成功：四段写逐笔核对（vdec0 上电 18、AV1 上电 5、AV1 下电 3、vdec0 下电 10），收尾 PD_AV1 与
  //    PD_VDPU 都断电、AV1 的六个门控全关、选源与分频保持上电表写的目标
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  VidAv1ProbeSim(&Sim, RKG_VID_PROBE_MODE_READ, &Stage, &Chk, &Rst);
  Check(Stage == 3u && Sim.NWr == 36u,
        "the full unit-2 probe completes with 36 writes (18 vdec0 up, 5 av1 up, 3 av1 down, 10 vdec0 down); stage %u",
        Stage);
  VidCheckWr(&Sim, 18u, VidAv1UpWr0, 5u, "av1 up");
  VidCheckWr(&Sim, 23u, VidAv1DownWr, 3u, "av1 down");
  VidCheckWr(&Sim, 26u, VidDownWr, 10u, "vdec0 down");
  Check((Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_AV1_PWR_BIT) != 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_AV1_REPAIR_BIT) == 0u &&
        (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & 0x00000400u) != 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000200u) == 0u,
        "the teardown leaves pd_av1 and pd_vdpu powered off (pwr bits set, repair bits clear)");
  Check(Sim.Cru[RKG_VID_CRU_GATE68 / 4u] == 0x3Fu && Sim.Cru[RKG_VID_CRU_SEL163 / 4u] == 0x02u,
        "the teardown closes the six av1 gates and keeps the target sel/div written by the power-on table");

  // 2. vdec0 段失败：探测的第 1 笔写（GATE_CON(40) 关门控）读回不符，回退只有下电第 7 步的 3 笔，AV1 段
  //    一笔不写（vdec0 段失败时探测直接收尾）
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Sim.CorruptWr = 1u;                            // 探测的第 1 笔写
  VidAv1ProbeSim(&Sim, RKG_VID_PROBE_MODE_READ, &Stage, &Chk, &Rst);
  Check(Stage == 0u && Sim.NWr == 4u,
        "a vdec0 power-on failure stops before the av1 segment (the rollback is the 3 writes of down step 7); stage %u",
        Stage);
  Check(VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE40, 0x03FF03FFu),
        "the write after the failure is the rollback's gate40 close");
  for (N = 0u; N < Sim.NWr && N < VID_SIM_JOURNAL; N++) {
    if (Sim.J[N].Off == RKG_VID_CRU_GATE68 || Sim.J[N].Off == RKG_VID_CRU_SEL163) {
      break;
    }
  }
  Check(N == Sim.NWr,
        "no av1 register (gate68/sel163) is written when the vdec0 segment fails");

  // 3. AV1 段失败：AV1 上电的首笔写（GATE_CON(68) 关门控）读回不符，回退是下电第 3 步的一笔，之后 vdec0
  //    整条下电——反序收尾不受 AV1 段失败的影响
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Sim.CorruptWr = 19u;                           // 探测的第 19 笔写 = AV1 上电的第 1 笔
  VidAv1ProbeSim(&Sim, RKG_VID_PROBE_MODE_READ, &Stage, &Chk, &Rst);
  Check(Stage == 2u && Sim.NWr == 30u,
        "an av1 power-on failure rolls back one gate write and then powers vdec0 off (30 writes); stage %u", Stage);
  Check(VidWrIs(&Sim, 18u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu) &&
        VidWrIs(&Sim, 19u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu),
        "the failed av1 write and the rollback's first write are both gate68 close");
  VidCheckWr(&Sim, 20u, VidDownWr, 10u, "vdec0 down");

  // 4. "能否为 AV1 上电"判定不通过：PD_AV1 已上电的设想状态（0x14C bit12 为 0、0x290 bit11 为 1），判定的
  //    第 3 项拒绝，AV1 段一笔不写，收尾是 vdec0 的整条下电
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Sim.Pmu[RKG_VID_PMU_PWR / 4u] &= ~RKG_VID_AV1_PWR_BIT;
  Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] |= RKG_VID_AV1_REPAIR_BIT;
  VidAv1ProbeSim(&Sim, RKG_VID_PROBE_MODE_READ, &Stage, &Chk, &Rst);
  Check(Stage == 1u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_PMU && Chk.Off == RKG_VID_PMU_PWR,
        "pd_av1 already powered (a made-up state) refuses the power-on check at item 3; stage %u", Stage);
  Check(Sim.NWr == 28u,
        "the check failure skips the av1 segment and the teardown is the 10 writes of the vdec0 down table");
  VidCheckWr(&Sim, 18u, VidDownWr, 10u, "vdec0 down");

  // 5. 模式 2 全部成功（复位随 VID-PLAT-RST av1 接入）：AV1 段在上电 5 笔之后加复位段 11 笔（复位表 4 + VSI
  //    关闭 1 + 打开 6；swreg1 ← 0 与 0x384 ← 0 是模拟窗口直写，不进执行器日志），读数（模拟里没有这一段）
  //    之后关闭 VSI 分页 1 笔，再两条下电表（3 + 10）：共 48 笔；分页收尾关闭、0x384 已清、swreg1 已清
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Sim.Av1[0] = 0x98180001u;                      // 模式 2 的复位段核对 swreg0（设想读数；板上还没有读数）
  Sim.Vsi[RKG_VID_VSI_STATUS / 4u] = RKG_VID_VSI_IRQ_MASK;   // 打开分页之前残留的中断状态（设想值）
  VidAv1ProbeSim(&Sim, RKG_VID_PROBE_MODE_RESET, &Stage, &Chk, &Rst);
  Check(Stage == 3u && Rst == 1u && Sim.NWr == 48u,
        "the mode-2 probe completes with 48 writes (18 up + 5 av1 up + 11 reset + 1 vsi close + 3 + 10 down); "
        "stage %u, reset %u", Stage, Rst);
  Check(VidWrIs(&Sim, 23u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u) &&
        VidWrIs(&Sim, 24u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_HOLD) &&
        VidWrIs(&Sim, 25u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_REL) &&
        VidWrIs(&Sim, 26u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL) &&
        VidWrIs(&Sim, 27u, RKG_VID_SP_VSI, RKG_VID_VSI_CTRL, 0u) &&
        VidWrIs(&Sim, 28u, RKG_VID_SP_VSI, RKG_VID_VSI_PTA, VID_AV1_PROBE_PTA),
        "the reset segment follows the av1 power-on table: idle request, hold, release, release idle, vsi close, "
        "pta");
  Check(VidWrIs(&Sim, 34u, RKG_VID_SP_VSI, RKG_VID_VSI_CTRL, 0u) &&
        VidWrIs(&Sim, 35u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u),
        "after the readings the vsi paging closes (one write) and the av1 down table follows");
  Check(Sim.Vsi[RKG_VID_VSI_CTRL / 4u] == 0u && Sim.Vsi[RKG_VID_VSI_STATUS / 4u] == 0u &&
        Sim.Av1[RKG_VID_AV1_SW1 / 4u] == 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_AV1_REPAIR_BIT) == 0u,
        "the mode-2 teardown leaves the vsi paging closed, 0x384 clear, swreg1 clear and pd_av1 off");
  Check(Sim.Cru[RKG_VID_CRU_RST68 / 4u] == 0u, "the reset lines end released after the mode-2 probe");

  // 6. 模式 2 的复位段失败（复位表拉住一写的读回不符）：复位段 4 笔（请求、拉住、按第 4、5 步写值撤销复位线与
  //    空闲请求），不读数、不打开分页，两条下电表照走（3 + 10）：共 40 笔；复位线收尾撤销、六个门控全关、分页保持关闭
  VidSimInit(&Sim, &VidSnapColdPmuLxCru);
  Sim.Av1[0] = 0x98180001u;
  Sim.CorruptWr = 25u;                           // 探测的第 25 笔写 = 复位表拉住两根线的写（读回核对翻转）
  Sim.CorruptXor = RKG_VID_AV1_RST_LINES;
  VidAv1ProbeSim(&Sim, RKG_VID_PROBE_MODE_RESET, &Stage, &Chk, &Rst);
  Check(Stage == 3u && Rst == 2u && Sim.NWr == 40u,
        "a failed mode-2 reset stops the segment (4 writes: request, hold, release, release idle) and still powers "
        "both units off (40 writes); reset %u", Rst);
  Check(VidWrIs(&Sim, 23u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u) &&
        VidWrIs(&Sim, 24u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_HOLD) &&
        VidWrIs(&Sim, 25u, RKG_VID_SP_CRU, RKG_VID_CRU_RST68, RKG_VID_AV1_RST68_REL) &&
        VidWrIs(&Sim, 26u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_AV1_REQ_REL),
        "the failed hold write is followed by the two release-on-failure writes (the lines are not left held and "
        "the idle request is withdrawn)");
  Check(Sim.Cru[RKG_VID_CRU_RST68 / 4u] == 0u && Sim.Cru[RKG_VID_CRU_GATE68 / 4u] == 0x3Fu &&
        Sim.Vsi[RKG_VID_VSI_CTRL / 4u] == 0u,
        "the teardown releases the reset lines, closes the six gates and leaves the vsi paging closed");
}

// =====================================================================================================================
// VID-PLAT-PWR av1 chain（AV1 的上电链与下电链）：开关 VideoAv1 的值名与换算（照 VideoEnable 的同一纯函数）、
//   上电链失败点的回退表（RkgVidAv1UpFailPlan，header-only video_av1_calc.h）与链条在模拟寄存器上的执行次序
//   （video_av1_hw.c 的 RkgVidAv1LifeUp 调用的同一组纯函数；链体改变次序时下面的写数断言会点名）。
//   起点是板冷启动（VidSnapColdPmuLxCru），先跑完 vdec0 的上电链（18 笔，vdec0 保持运行），再按链的次序执行
//   AV1 段：上电表（5 笔）→ 能否访问（快照判定）→ swreg0（模拟解码器窗口读，按 0、0xFFFFFFFF 与设想读数三类
//   输入）→ swreg1 ← 0（模拟窗口直写，不进执行器日志——与链体同一做法）→ VSI 打开分页（6 笔写 + 读回）。
//   覆盖：全部成功（0x388 bit0 = 1、0x38C 收 PTA 页的地址、swreg1 = 0）；上电表首笔失败（入口回退一笔，链条
//   无额外关闭）；"能否访问"拒绝（按下电表 3 笔回退）；swreg0 为 0 与 0xFFFFFFFF（同上）；打开分页失败（先关
//   VSI 再下电表）；下电链（关 VSI 1 笔 + 下电表 3 笔）。空目录的表页分配失败不经过执行器，回退由回退表的
//   用例核对（第 4 阶段关下电、不关分页）。每个失败用例都核对 vdec0 的门控与 PMU 读数保持上电链成功时的值。
// =====================================================================================================================

// 链条用例的设想 PTA 页地址：4 KiB 对齐、4 GiB 以下（AV1 未在板上过电，实际地址还没有实测）
#define VID_AV1_CHAIN_PTA   0x00020000u

// AV1 上电链的模拟执行（RkgVidAv1LifeUp 的次序）。IdlePoke = 1 在上电表之后、能否访问判定之前把 0x120 的
//   bit9 置起（总线未撤出空闲的设想状态）。Stage 出参：0 = 全部成功，其余为 RKG_VID_AV1_UP_STAGE_*；
//   Chk 只在判定与读数拒绝的用例里有效。Running 出参模拟"AV1 在运行"：1 = 链成功、0x384 已清、标志已置
//   （链体的第 6、7 步）；链失败时保持 0
static void
VidAv1ChainSim (VID_SIM *S, uint32_t Pta, uint32_t IdlePoke, uint32_t *Stage, RKG_VID_CHK *Chk, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_AV1_SNAP ASnap;
  uint32_t CloseVsi;
  uint32_t PowerOff;
  uint32_t HwId;

  *Running = 0u;

  // 1：AV1 的上电表（判定拒绝与序列失败都在入口内部，回退切片已执行）
  if (RkgVidAv1SeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    *Stage = RKG_VID_AV1_UP_STAGE_PWRSEQ;
    RkgVidAv1UpFailPlan(*Stage, &CloseVsi, &PowerOff);      // (0, 0)：入口已回退，链条无额外关闭
    return;
  }
  // 2：重读快照做"能否访问 AV1"判定
  if (IdlePoke != 0u) {
    S->Pmu[RKG_VID_PMU_IDLE / 4u] |= RKG_VID_AV1_REQ_BIT;   // 总线未撤出空闲的设想状态
  }
  VidAv1SimSnap(S, &ASnap);
  if (RkgVidAv1CanAccess(&ASnap, Chk) == 0u) {
    *Stage = RKG_VID_AV1_UP_STAGE_ACCCHK;
    RkgVidAv1UpFailPlan(*Stage, &CloseVsi, &PowerOff);
    if (PowerOff != 0u) {
      (void)RkgVidAv1SeqPowerOff(&VidSimCb, S, &Fail);      // 单元已上电：按下电表回退
    }
    return;
  }
  // 3：读 swreg0 核对不为 0 与 0xFFFFFFFF
  HwId = S->Av1[RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off / 4u];
  if (HwId == 0u || HwId == 0xFFFFFFFFu) {
    RkgVidChkFail(Chk, 1u, RKG_VID_SP_AV1DEC,
                  RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off, HwId);
    *Stage = RKG_VID_AV1_UP_STAGE_READ;
    RkgVidAv1UpFailPlan(*Stage, &CloseVsi, &PowerOff);
    if (PowerOff != 0u) {
      (void)RkgVidAv1SeqPowerOff(&VidSimCb, S, &Fail);
    }
    return;
  }
  // 4：swreg1 ← 0（模拟窗口直写）
  S->Av1[RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_SW1].Off / 4u] = 0u;
  // 5：VSI 打开分页（空目录的分配在模拟里没有表页缓存：打开分页直接用传入的 PTA 页地址）
  if (RkgVidVsiOn(&VidSimCb, S, Pta, &Fail) == 0u) {
    *Stage = RKG_VID_AV1_UP_STAGE_MMU;
    RkgVidAv1UpFailPlan(*Stage, &CloseVsi, &PowerOff);
    if (CloseVsi != 0u) {
      (void)RkgVidVsiOff(&VidSimCb, S, &Fail);              // 分页状态不明：先写 0x388 ← 0
    }
    if (PowerOff != 0u) {
      (void)RkgVidAv1SeqPowerOff(&VidSimCb, S, &Fail);
    }
    return;
  }
  // 6：清 VSI 的中断状态（0x384 ← 0，模拟窗口直写——与链体经 MMIO 写回调的那一笔同一写法，不经执行器日志）
  S->Vsi[RKG_VID_VSI_STATUS / 4u] = 0u;
  // 7：置"AV1 在运行"（模拟同步例程：直接改标志）
  *Running = 1u;
  *Stage = 0u;
}

// vdec0 专属的 PMU 位掩码（AV1 段会改同一批寄存器里 AV1 的位，比较时排除）：0x14C 的 bit2、8、9、10
//   （PD_VCODEC、PD_RKVDEC1、PD_RKVDEC0、PD_VDPU），0x290 的 bit7、9（两个域已上电且修复完成），
//   0x10C/0x118/0x120 的 bit6、8（两个域的空闲请求、应答与状态）
#define VID_AV1_VDEC0_PWR_MASK     0x00000704u
#define VID_AV1_VDEC0_REPAIR_MASK  0x00000280u
#define VID_AV1_VDEC0_REQ_MASK     0x00000140u

// vdec0 的门控、选源与电源位是否保持链成功时的值（AV1 各步失败时 vdec0 保持运行的断言；CRU 的
//   GATE_CON(40)/(44)/(45) 与 CLKSEL_CON(89)/(90)/(91)/(98)/(99) 整字比，PMU 的三个寄存器只比 vdec0 的位）
static int
VidAv1ChainVdec0Ok (const VID_SIM *S, const VID_SIM *Ref)
{
  static const uint32_t CruOff[8] = {
    RKG_VID_CRU_GATE40, RKG_VID_CRU_GATE44, RKG_VID_CRU_GATE45,
    RKG_VID_CRU_SEL89,  RKG_VID_CRU_SEL90,  RKG_VID_CRU_SEL91,
    RKG_VID_CRU_SEL98,  RKG_VID_CRU_SEL99,
  };
  uint32_t I;

  for (I = 0u; I < 8u; I++) {
    if (S->Cru[CruOff[I] / 4u] != Ref->Cru[CruOff[I] / 4u]) {
      return 0;
    }
  }
  if (((S->Pmu[RKG_VID_PMU_PWR / 4u] ^ Ref->Pmu[RKG_VID_PMU_PWR / 4u]) & VID_AV1_VDEC0_PWR_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_REPAIR / 4u] ^ Ref->Pmu[RKG_VID_PMU_REPAIR / 4u]) & VID_AV1_VDEC0_REPAIR_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_REQ / 4u] ^ Ref->Pmu[RKG_VID_PMU_REQ / 4u]) & VID_AV1_VDEC0_REQ_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_ACK / 4u] ^ Ref->Pmu[RKG_VID_PMU_ACK / 4u]) & VID_AV1_VDEC0_REQ_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_IDLE / 4u] ^ Ref->Pmu[RKG_VID_PMU_IDLE / 4u]) & VID_AV1_VDEC0_REQ_MASK) != 0u) {
    return 0;
  }
  return 1;
}

void
TestVidAv1Chain (void)
{
  VID_SIM Sim;
  VID_SIM Ref;
  RKG_VID_CHK Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SW Sw;
  const wchar_t *Name = RKG_VID_SW_AV1_REG_NAME;
  static const wchar_t Want[] = L"VideoAv1";
  uint32_t Base;
  uint32_t Stage;
  uint32_t CloseVsi;
  uint32_t PowerOff;
  uint32_t I;
  uint32_t Same;
  uint32_t Running;

  Section("VID-PLAT-PWR av1 chain");

  // 1. 开关的值名与换算：VideoAv1 用 VideoEnable 的同一纯函数（RkgVidSwitchPlan），取值语义相同
  Same = 1u;
  for (I = 0u; I < sizeof(Want) / sizeof(Want[0]); I++) {
    if (Name[I] != Want[I]) {
      Same = 0u;
      break;
    }
  }
  Check(Same == 1u, "av1 switch name is Parameters\\VideoAv1 (DWORD, read at start device and at every D0)");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoAv1 = 0 (default): the av1 unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoAv1 = 1: power the av1 unit after the vdec0 power-on chain, the registry value is left alone");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoAv1 = 2: write 0 back and flush first, then power the av1 unit once");
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoAv1 = 3 is not 0, 1 or 2: treated as 0, the av1 unit stays off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoAv1 = 0xffffffff (unspecified) is treated as 0, the av1 unit stays off");

  // 2. 上电链失败点的回退表（design.md 的"AV1 的上电链"）：上电表的失败不再关（入口已回退），判定、读数与
  //    空目录分配失败只下电，打开分页失败先关 VSI 再下电
  RkgVidAv1UpFailPlan(0u, &CloseVsi, &PowerOff);
  Check(CloseVsi == 0u && PowerOff == 0u, "no failure: nothing to turn off");
  RkgVidAv1UpFailPlan(RKG_VID_AV1_UP_STAGE_PWRSEQ, &CloseVsi, &PowerOff);
  Check(CloseVsi == 0u && PowerOff == 0u,
        "stage 1 (av1 power-on table): the entry's rollback slice already powered it off, nothing more");
  RkgVidAv1UpFailPlan(RKG_VID_AV1_UP_STAGE_ACCCHK, &CloseVsi, &PowerOff);
  Check(CloseVsi == 0u && PowerOff == 1u, "stage 2 (access check): the power-off table is left to run");
  RkgVidAv1UpFailPlan(RKG_VID_AV1_UP_STAGE_READ, &CloseVsi, &PowerOff);
  Check(CloseVsi == 0u && PowerOff == 1u, "stage 3 (swreg0 readings): the power-off table is left to run");
  RkgVidAv1UpFailPlan(RKG_VID_AV1_UP_STAGE_VSIDIR, &CloseVsi, &PowerOff);
  Check(CloseVsi == 0u && PowerOff == 1u,
        "stage 4 (empty vsi directory): no vsi register was written, only the power-off table");
  RkgVidAv1UpFailPlan(RKG_VID_AV1_UP_STAGE_MMU, &CloseVsi, &PowerOff);
  Check(CloseVsi == 1u && PowerOff == 1u,
        "stage 5 (paging on): close the vsi paging first, then the power-off table");

  // 3. 全部成功：vdec0 的上电链（18 笔）之后 AV1 段加 11 笔执行器写（上电表 5 + 打开分页 6；第 4 步的 swreg1 ← 0
  //    与第 6 步的 0x384 ← 0 是模拟窗口直写，不进执行器日志），0x388 bit0 = 1、0x38C 收 PTA 页的地址、打开分页
  //    之前残留的 0x384 状态被清掉、"AV1 在运行"置位，vdec0 的门控与 PMU 读数不变
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;                                  // 18
  Sim.Av1[RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off / 4u] = 0x98180001u;
  Sim.Vsi[RKG_VID_VSI_STATUS / 4u] = RKG_VID_VSI_IRQ_MASK;   // 打开分页之前残留的中断状态（设想值）
  Ref = Sim;                                       // 链成功与各失败用例都跟这一份比 vdec0 的读数
  VidAv1ChainSim(&Sim, VID_AV1_CHAIN_PTA, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Sim.NWr - Base == 11u,
        "the all-success av1 chain adds 11 executor writes (5 power-on + 6 vsi-on); stage %u", Stage);
  Check(VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VSI, 0x38Cu, VID_AV1_CHAIN_PTA) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_VSI, 0x1ACu, RKG_VID_VSI_OOB_BIT) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_VSI, 0x380u, RKG_VID_VSI_EN_BIT) &&
        VidWrIs(&Sim, Base + 8u, RKG_VID_SP_VSI, 0x388u, RKG_VID_VSI_EN_BIT) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_VSI, 0x184u, RKG_VID_VSI_FLUSH_BIT) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_VSI, 0x184u, 0u),
        "paging on: 0x38c = the pta page's address, then bit28, ahb exception, enable, and the tlb flush pair");
  Check(Sim.Vsi[0x388u / 4u] == RKG_VID_VSI_EN_BIT && Sim.Vsi[0x38Cu / 4u] == VID_AV1_CHAIN_PTA &&
        Sim.Vsi[0x184u / 4u] == 0u && Sim.Vsi[0x380u / 4u] == RKG_VID_VSI_EN_BIT &&
        Sim.Vsi[0x1ACu / 4u] == RKG_VID_VSI_OOB_BIT,
        "after paging on: 0x388 bit0 = 1, the flush ends with 0, 0x380/0x1ac keep their bits");
  Check(Sim.Av1[RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_SW1].Off / 4u] == 0u &&
        Sim.Vsi[RKG_VID_VSI_STATUS / 4u] == 0u,
        "swreg1 is 0 after the chain (the startup and interrupt status is cleared) and the stale 0x384 "
        "status is cleared before the flag goes up");
  Check(Running == 1u, "the chain sets \"av1 running\" only after the paging is open and 0x384 is cleared");
  Check(VidAv1ChainVdec0Ok(&Sim, &Ref),
        "the vdec0 chain's gate and pmu readings are untouched by the av1 segment");

  // 4. AV1 上电表的首笔写失败（GATE_CON(68) 关门控读回不符）：入口回退一笔关门控，链条无额外关闭，分页没有
  //    打开，vdec0 不受影响
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  Ref = Sim;
  Sim.Av1[0] = 0x98180001u;
  Sim.CorruptWr = Base + 1u;                       // AV1 上电表的第一笔
  VidAv1ChainSim(&Sim, VID_AV1_CHAIN_PTA, 0u, &Stage, &Chk, &Running);
  Check(Stage == RKG_VID_AV1_UP_STAGE_PWRSEQ && Sim.NWr - Base == 2u,
        "a failed av1 power-on write stops the chain after the entry's rollback (2 writes: the failed gate close "
        "and the rollback's); stage %u", Stage);
  Check(VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu),
        "the rollback's write closes the six av1 gates again");
  Check(Sim.Vsi[0x388u / 4u] == 0u, "no vsi register is written when the power-on table fails");
  Check(Running == 0u, "the flag stays clear when the power-on table fails");
  Check(VidAv1ChainVdec0Ok(&Sim, &Ref),
        "vdec0 keeps the power-on chain's gate and pmu readings");

  // 5. "能否访问 AV1"判定拒绝（0x120 bit9 未撤出的设想状态）：按下电表回退 3 笔，最后一笔关门控
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  Ref = Sim;
  Sim.Av1[0] = 0x98180001u;
  VidAv1ChainSim(&Sim, VID_AV1_CHAIN_PTA, 1u, &Stage, &Chk, &Running);
  Check(Stage == RKG_VID_AV1_UP_STAGE_ACCCHK && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
        Chk.Off == RKG_VID_PMU_IDLE,
        "the access check refuses at item 2 (0x120 bit9 not released); stage %u", Stage);
  Check(Sim.NWr - Base == 8u, "the refusal runs the power-off table (5 + 3 writes); nwr delta %u", Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 5u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x10001000u) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu),
        "the rollback is the av1 down table: idle request, power off, close the gates");
  Check((Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_AV1_REPAIR_BIT) == 0u &&
        Sim.Cru[RKG_VID_CRU_GATE68 / 4u] == 0x3Fu,
        "pd_av1 is powered off again and the six gates are closed");
  Check(Running == 0u, "the flag stays clear when the access check refuses");
  Check(VidAv1ChainVdec0Ok(&Sim, &Ref), "vdec0 keeps the power-on chain's gate and pmu readings");

  // 6. swreg0 的读数无效（0 与 0xFFFFFFFF 两类边界输入，判据与探测模式 1 的第 1 项一致）：按下电表回退
  for (I = 0u; I < 2u; I++) {
    if (!VidAv1Init(&Sim)) {
      return;
    }
    Base = Sim.NWr;
    Ref = Sim;
    Sim.Av1[RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off / 4u] = (I == 0u) ? 0u : 0xFFFFFFFFu;
    VidAv1ChainSim(&Sim, VID_AV1_CHAIN_PTA, 0u, &Stage, &Chk, &Running);
    Check(Stage == RKG_VID_AV1_UP_STAGE_READ && Chk.Item == 1u && Chk.Space == RKG_VID_SP_AV1DEC &&
          Chk.Off == RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off && Chk.Val == ((I == 0u) ? 0u : 0xFFFFFFFFu),
          "swreg0 0x%08x fails the read check at item 1, av1 offset 0x000; stage %u",
          (I == 0u) ? 0u : 0xFFFFFFFFu, Stage);
    Check(Sim.NWr - Base == 8u, "the invalid reading runs the power-off table (5 + 3 writes)");
    Check(VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu),
          "the rollback ends with the six gates closed");
    Check(Running == 0u, "the flag stays clear when the swreg0 reading is invalid");
    Check(VidAv1ChainVdec0Ok(&Sim, &Ref), "vdec0 keeps the power-on chain's gate and pmu readings");
  }

  // 7. 打开分页失败（0x388 的读回等不到 bit0）：先写 0x388 ← 0 关分页，再按下电表回退，共 5 + 6 + 1 + 3 笔
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  Ref = Sim;
  Sim.Av1[0] = 0x98180001u;
  VidSimFreeze(&Sim, RKG_VID_SP_VSI, 0x388u, 0u);  // 0x388 的读数恒 0：打开分页的末步轮询超时
  VidAv1ChainSim(&Sim, VID_AV1_CHAIN_PTA, 0u, &Stage, &Chk, &Running);
  Check(Stage == RKG_VID_AV1_UP_STAGE_MMU && Sim.NWr - Base == 15u,
        "a paging-on failure closes the vsi paging and runs the power-off table (5 + 6 + 1 + 3 writes); stage %u",
        Stage);
  Check(VidWrIs(&Sim, Base + 11u, RKG_VID_SP_VSI, 0x388u, 0u),
        "the unwind's first write is the vsi paging close (0x388 <- 0)");
  Check(VidWrIs(&Sim, Base + 12u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u) &&
        VidWrIs(&Sim, Base + 14u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu),
        "the power-off table follows: idle request ... close the gates");
  Check(Sim.Vsi[0x388u / 4u] == 0u, "the vsi paging ends closed");
  Check(Running == 0u, "the flag stays clear when the paging on fails (the unwind closes it with the flag clear)");
  Check(VidAv1ChainVdec0Ok(&Sim, &Ref), "vdec0 keeps the power-on chain's gate and pmu readings");

  // 8. 下电链（RkgVidAv1LifeDown 的次序：清"AV1 在运行"（经同步例程）→ 关闭分页 → 下电表）：从全部成功出发加
  //    4 笔，收尾 0x388 = 0、六个门控全关、PD_AV1 断电，vdec0 不受影响；标志在关闭分页的第一笔之前已经清掉
  //    （模拟同步例程的直接改），清过的 0x384 保持 0
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  Ref = Sim;
  Sim.Av1[0] = 0x98180001u;
  VidAv1ChainSim(&Sim, VID_AV1_CHAIN_PTA, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u, "the down-chain case starts from the all-success chain with the flag set");
  Base = Sim.NWr;
  Running = 0u;                                    // 下电链的第一步：清"AV1 在运行"（模拟同步例程的直接改）
  Check(RkgVidVsiOff(&VidSimCb, &Sim, &Fail) != 0u && RkgVidAv1SeqPowerOff(&VidSimCb, &Sim, &Fail) == RKG_VID_SEQ_DONE,
        "the av1 down chain: clear the flag, close the vsi paging, then the av1 down table");
  Check(Sim.NWr - Base == 4u, "the down chain adds 4 writes (1 vsi close + 3 down table)");
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VSI, 0x388u, 0u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x02000200u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x10001000u) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE68, 0x003F003Fu),
        "the down chain: 0x388 <- 0, idle request, power off, close the gates");
  Check(Sim.Vsi[0x388u / 4u] == 0u && Sim.Vsi[RKG_VID_VSI_STATUS / 4u] == 0u &&
        Sim.Cru[RKG_VID_CRU_GATE68 / 4u] == 0x3Fu &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_AV1_REPAIR_BIT) == 0u,
        "after the down chain: paging closed, 0x384 still clear, gates closed, pd_av1 off");
  Check(VidAv1ChainVdec0Ok(&Sim, &Ref), "vdec0 keeps the power-on chain's gate and pmu readings");

  (void)Roll;                                      // 链条用例只看写序列与失败阶段
}

// =====================================================================================================================
// VID-PLAT-PWR vdec1 chain（vdec1 的上电链与下电链）：开关 VideoDec1 的换算（照 VideoAv1 的同一组期望，RkgVidSwitchPlan
//   同一份纯函数）、中断路数不是十二路（没有 vdec1 的一对）时的跳过与链条在模拟寄存器上的执行次序（video_vdec1_hw.c
//   的 RkgVidVdec1LifeUp / RkgVidVdec1LifeDown 调用的同一组纯函数；链体改变次序时下面的写数断言会点名）。
//   开发前计划补取的 vdec1 读数未取回，输入用两组开发板实测读数的组合（PMU 取 Windows 冷启动、vdec1 专用
//   的 CRU 与 ID 取组合值，见 TestVidVdec1 一节的头注；上电链的整机判据归开发板判据第 3～5 步）。ID 的组合输入取
//   vdec0 的开发板实测产品号 0x53813F05（同一 IP，vdec1 的读数待第一次上板后回填）；空页目录地址取设想值。
//   起点是板冷启动先跑完 vdec0 的上电链（18 笔，vdec0 保持运行、公共段已上电），再按链的次序执行 vdec1 段：取公共段
//   （掩码已有 vdec0，0 笔写）→ "能否为 vdec1 上电"判定 → 上电表（7 笔：板冷启动的 0x1F8 bit17 为 1，内存复位跳过）
//   → "能否访问"判定 → 读 ID → 复位入口的软复位（3 笔）与两组打开分页（10 笔，每组 5 笔：冷启动组未开分页、无未
//   处理页错误，停顿、退出停顿与"页错误已处理"三步条件不成立；INT_MASK ← 0 在内）→ 置标志 → 两组 INT_MASK ← 3
//   （2 笔）。下电链：屏蔽（2 笔）→ 停单元（按 RkgVidDownStopPlan 复位时记一笔"单元复位"标记；复位失败停在这里）→
//   两组关闭分页（10 笔，先组 1 后组 0，每组 5 笔）→ 下电表（4 笔）。
//   "PD_RKVDEC1 已上电"的判定拒绝（设想把 0x290 的 bit8 置起）0 笔写。
// =====================================================================================================================

// 链条用例的设想空页目录地址：4 KiB 对齐（vdec1 未在板上过电，实际地址还没有实测）
#define VID_D1_CHAIN_DTE   0x00030000u

// 链条用例的模拟阶段：跳过（前置条件不满足，一笔寄存器都不写）与"能否为 vdec1 上电"的判定拒绝
#define VID_D1C_SKIP       0xFFu
#define VID_D1C_PWRCHK     2u

// vdec0 专属的 PMU 位掩码（vdec1 段会改同一批寄存器里 PD_RKVDEC1 的位，比较时排除；对照 AV1 一节的
//   VID_AV1_VDEC0_* 掩码去掉 bit9）：0x14C 的 bit2、8、10（PD_VCODEC、PD_RKVDEC0、PD_VDPU），0x290 的 bit7、9
//   （两个域已上电且修复完成），0x10C/0x118/0x120 的 bit6、8（两个域的空闲请求、应答与状态）
#define VID_D1_VDEC0_PWR_MASK     0x00000504u
#define VID_D1_VDEC0_REPAIR_MASK  0x00000280u
#define VID_D1_VDEC0_REQ_MASK     0x00000140u

// vdec0 的门控、选源与电源位是否保持链成功时的值（vdec1 各步失败或下电时 vdec0 保持运行的断言；CRU 的
//   GATE_CON(40)/(44)/(45) 与 CLKSEL_CON(89)/(90)/(91)/(98)/(99) 整字比，PMU 的三个寄存器只比 vdec0 的位）
static int
VidVdec1ChainVdec0Ok (const VID_SIM *S, const VID_SIM *Ref)
{
  static const uint32_t CruOff[8] = {
    RKG_VID_CRU_GATE40, RKG_VID_CRU_GATE44, RKG_VID_CRU_GATE45,
    RKG_VID_CRU_SEL89,  RKG_VID_CRU_SEL90,  RKG_VID_CRU_SEL91,
    RKG_VID_CRU_SEL98,  RKG_VID_CRU_SEL99,
  };
  uint32_t I;

  for (I = 0u; I < 8u; I++) {
    if (S->Cru[CruOff[I] / 4u] != Ref->Cru[CruOff[I] / 4u]) {
      return 0;
    }
  }
  if (((S->Pmu[RKG_VID_PMU_PWR / 4u] ^ Ref->Pmu[RKG_VID_PMU_PWR / 4u]) & VID_D1_VDEC0_PWR_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_REPAIR / 4u] ^ Ref->Pmu[RKG_VID_PMU_REPAIR / 4u]) & VID_D1_VDEC0_REPAIR_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_REQ / 4u] ^ Ref->Pmu[RKG_VID_PMU_REQ / 4u]) & VID_D1_VDEC0_REQ_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_ACK / 4u] ^ Ref->Pmu[RKG_VID_PMU_ACK / 4u]) & VID_D1_VDEC0_REQ_MASK) != 0u ||
      ((S->Pmu[RKG_VID_PMU_IDLE / 4u] ^ Ref->Pmu[RKG_VID_PMU_IDLE / 4u]) & VID_D1_VDEC0_REQ_MASK) != 0u) {
    return 0;
  }
  return 1;
}

// vdec1 上电链的模拟执行（RkgVidVdec1LifeUp 的次序）。HaveIrq = 0 模拟资源表只有十路中断（没有 vdec1 的一对）：链在
//   取公共段之前跳过、一笔寄存器都不写（W 行由链体写，模拟不记日志）。PwrBad = 1 在取公共段之后把 0x290 的 bit8
//   置起（PD_RKVDEC1 已上电的设想状态）。Running 出参模拟"vdec1 在运行"；链体用同步例程置，模拟直接改
static void
VidVdec1ChainSim (VID_SIM *S, uint32_t HaveIrq, uint32_t PwrBad, uint32_t *Stage, RKG_VID_CHK *Chk, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_SEQ_FAIL   Roll;
  RKG_VID_VDEC1_SNAP Snap;
  RKG_VID_MMU_BANK   Bank;
  RKG_VID_MMU_RUN    Mmu;
  uint32_t           G;
  uint32_t           HwId;

  *Running = 0u;
  // 前置条件：中断路数不是十二路时整条不执行（窗口、失效与已在运行的检查在模拟里恒成立）
  if (HaveIrq == 0u) {
    *Stage = VID_D1C_SKIP;
    return;
  }
  // 1：取公共段（模拟的掩码里已有 vdec0 的位：取只置位，0 笔写；该行为已由 VID-PLAT-PWR vdpu 的用例核对）
  // 2：重读快照，"能否为 vdec1 上电"
  if (PwrBad != 0u) {
    S->Pmu[RKG_VID_PMU_REPAIR / 4u] |= RKG_VID_VDEC1_REPAIR_BIT;
  }
  VidVdec1SimSnap(S, &Snap);
  if (RkgVidVdec1CanPowerOn(&Snap, Chk) == 0u) {
    *Stage = VID_D1C_PWRCHK;
    return;                                      // 放公共段（掩码清位，不产生写）
  }
  // 3：vdec1 的上电表
  if (RkgVidVdec1SeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    *Stage = VID_D1C_PWRCHK + 1u;
    return;
  }
  // 4：重读快照，"能否访问 vdec1"
  VidVdec1SimSnap(S, &Snap);
  if (RkgVidVdec1CanAccess(&Snap, Chk) == 0u) {
    *Stage = VID_D1C_PWRCHK + 2u;
    return;
  }
  // 5：读 ID 核对（窗口里的 ID 由调用者放进 Vd1）
  HwId = S->Vd1[RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID] / 4u];
  if (HwId == 0u || HwId == 0xFFFFFFFFu) {
    *Stage = VID_D1C_PWRCHK + 3u;
    return;
  }
  // 6：复位入口的软复位与两组打开分页（模拟里软复位必成、ID 必对：写入模型按厂商序列的完成条件置就绪位）
  if (RkgVidVdec1SeqSoftReset(&VidSimCb, S, &Fail) == 0u) {
    *Stage = VID_D1C_PWRCHK + 4u;
    return;
  }
  Bank.Base = RkgVidMmuBase;
  Bank.Space = RKG_VID_SP_VDEC1;
  Bank.Groups = 2u;
  Bank.ForceReset = 0u;
  Bank.GateNoCheck = 0u;
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCb, S, &Bank, VID_D1_CHAIN_DTE, &Mmu) != RKG_VID_MMU_OK) {
    *Stage = VID_D1C_PWRCHK + 4u;
    return;
  }
  // 8：置"vdec1 在运行"（模拟同步例程：直接改）
  *Running = 1u;
  // 9：两组 INT_MASK ← 3（经模拟的写回调：与链体经 MMIO 写回调的那两笔同一写法，进写日志）
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    VidSimWr(S, RKG_VID_SP_VDEC1, RkgVidMmuBase[G] + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON);
  }
  *Stage = 0u;
}

// 下电链"停单元"一段与"还扣留"的次序标记：写日志里记一项 Space 为本值的条目（不是寄存器写，只记标记在写序列里的
//   位置）。vdec1 与编码核 1 的下电链共用这个辅助函数，各自的标记值见各自的用例。模拟不执行复位入口的寄存器写：
//   复位入口的写序列由各单元的复位用例核对
#define VID_D1_SIM_UNIT_RESET  0xEEu

static void
VidVdec1SimMark (VID_SIM *S, uint32_t Mark)
{
  if (S->NWr < VID_SIM_JOURNAL) {
    S->J[S->NWr].Space = (uint8_t)Mark;
    S->J[S->NWr].Off = 0u;
    S->J[S->NWr].Val = 0u;
  }
  S->NWr++;
}

// vdec1 下电链的模拟执行（RkgVidVdec1LifeDown 的次序）：停复位工作项（不写寄存器，模拟里没有这一步）→ 屏蔽 → 清标志
//   → 停单元（RkgVidEngPowerDownStop：DroppedBusy 模拟"清队列清掉了已启动的队首"，Held 模拟"本引擎还有扣留"，经
//   RkgVidDownStopPlan 定计划；计划为复位时记一笔"单元复位"标记，ResetFails 为 1 模拟复位失败，回 RKG_VID_DOWN_FAIL
//   并停在这里）→ 两组关闭分页 → 还扣留（不写寄存器）→ 下电表。放公共段在掩码里还有 vdec0 时不产生写（模拟不记
//   掩码，行为已由 VID-PLAT-PWR vdpu 的用例核对）。返回停单元一段的结果（RKG_VID_DOWN_*）
static uint32_t
VidVdec1DownSim (VID_SIM *S, uint32_t *Running, uint32_t DroppedBusy, uint32_t Held, uint32_t ResetFails)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_BANK Bank;
  RKG_VID_MMU_RUN  Mmu;
  uint32_t         G;
  uint32_t         Plan;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {    // 两组 INT_MASK ← 0（经模拟的写回调：进写日志）
    VidSimWr(S, RKG_VID_SP_VDEC1, RkgVidMmuBase[G] + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF);
  }
  *Running = 0u;                                 // 清"vdec1 在运行"（模拟同步例程的直接改）
  Plan = RkgVidDownStopPlan(DroppedBusy, Held);  // 停单元：清队列之后按计划先复位单元
  if (Plan == RKG_VID_DOWN_RESET) {
    VidVdec1SimMark(S, VID_D1_SIM_UNIT_RESET);
    if (ResetFails != 0u) {
      return RKG_VID_DOWN_FAIL;                  // 复位失败：不关闭分页、不下电、不放公共段
    }
  }
  Bank.Base = RkgVidMmuBase;
  Bank.Space = RKG_VID_SP_VDEC1;
  Bank.Groups = 2u;
  Bank.ForceReset = 0u;
  Bank.GateNoCheck = 0u;
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCb, S, &Bank, &Mmu);   // 两组关闭分页
  (void)RkgVidVdec1SeqPowerOff(&VidSimCb, S, &Fail);      // 还扣留（不写寄存器）之后，vdec1 的下电表
  return Plan;
}

void
TestVidVdec1Chain (void)
{
  VID_SIM Sim;
  VID_SIM Ref;
  RKG_VID_CHK Chk;
  RKG_VID_SW Sw;
  uint32_t Base;
  uint32_t Stage;
  uint32_t Running;
  uint32_t G;
  uint32_t Plan;
  uint32_t Case;
  uint32_t Same;
  VID_SIM_WR Down[16];

  Section("VID-PLAT-PWR vdec1 chain");

  // 1. 开关 VideoDec1 的值名与换算：照 VideoAv1 的同一组期望（RkgVidSwitchPlan 同一份纯函数；值名 VideoDec1 在
  //    video_vdec1_hw.c 的 RKG_VID_SW_DEC1_REG_NAME，主机单测不含驱动的 .c，与 RkgVidUnitDescVdec1 的核对交给
  //    VID-PLAT-DIAG 的探测用例与验收的代码核对）
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoDec1 absent (default): the vdec1 unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoDec1 = 0: the vdec1 unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoDec1 = 1: power the vdec1 unit after the vdec0 and av1 chains, the registry value is left alone");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoDec1 = 2: write 0 back and flush first, then power the vdec1 unit once");
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoDec1 = 3 is not 0, 1 or 2: treated as 0, the vdec1 unit stays off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoDec1 = 0xffffffff (unspecified) is treated as 0, the vdec1 unit stays off");

  // 2. 中断路数不是十二路（没有 vdec1 的一对）时链在取公共段之前跳过：一笔寄存器都不写，"vdec1 在运行"不置位
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  VidVdec1ChainSim(&Sim, 0u, 0u, &Stage, &Chk, &Running);
  Check(Stage == VID_D1C_SKIP && Sim.NWr == Base && Running == 0u,
        "irq lines 10 (no vdec1 pair in the table): the chain is skipped before the common segment is taken, "
        "not a single register is written and the flag stays clear");

  // 3. 全部成功：vdec0 的上电链（18 笔）之后 vdec1 段按链的次序加 22 笔执行器写（上电表 7 + 软复位 3 + 打开分页
  //    10：冷启动分页没有打开、也没有未处理的页错误，打开表第 2 步的"页错误已处理"与第 3、9 步的停顿命令不执行，
  //    每组 5 笔 + 两组 INT_MASK ← 3 的 2 笔），九个门控全开、两组分页打开且屏蔽为 0、末笔是组 1 的 INT_MASK ← 3、
  //    "vdec1 在运行"置位，vdec0 的门控与 PMU 读数不变
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  Sim.Vd1[RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID] / 4u] = 0x53813F05u;   // 组合输入：vdec0 的板上实测产品号
  Ref = Sim;                                       // 链成功与判定拒绝用例都跟这一份比 vdec0 的读数
  VidVdec1ChainSim(&Sim, 1u, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Sim.NWr - Base == 22u,
        "the all-success vdec1 chain adds 22 executor writes (7 power-on + 3 soft reset + 10 paging on + "
        "2 irq mask); stage %u", Stage);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, 0x01FF01FFu) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL93, RKG_VID_VDEC1_SEL93_WR) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL94, RKG_VID_VDEC1_SEL94_WR) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_SW) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_ON) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_VDEC1_REQ_REL) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_OPEN),
        "the power-on table's 7 writes: gates closed, both sel writes, the switch gates, power on, idle "
        "released, gates open (the memory reset is skipped at 0x1f8 bit17 = 1)");
  Check(VidWrIs(&Sim, Base + 7u, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0u) &&
        VidWrIs(&Sim, Base + 8u, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_SOFT, RKG_VID_VDEC1_SOFT_EN) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_VDEC1, RKG_VID_VDEC1_RSTS, 0u),
        "the soft reset's 3 writes clear 0x480, start bit20 at 0x12c and clear 0x480 again");
  Check(VidWrIs(&Sim, Base + 10u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_DTE_ADDR, VID_D1_CHAIN_DTE) &&
        VidWrIs(&Sim, Base + 11u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, Base + 12u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 13u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_AUTO_GATING, RKG_VID_MMU_GATE_B31) &&
        VidWrIs(&Sim, Base + 14u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON),
        "group 0 opens with 5 writes: the empty directory, zap, int mask 0, auto gating, on (the stall, "
        "unstall and fault-done steps are conditional: the group is fresh, no pending page fault)");
  Check(VidWrIs(&Sim, Base + 15u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_DTE_ADDR, VID_D1_CHAIN_DTE) &&
        VidWrIs(&Sim, Base + 16u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, Base + 17u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 18u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_AUTO_GATING, RKG_VID_MMU_GATE_B31) &&
        VidWrIs(&Sim, Base + 19u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON),
        "group 1 opens the same way after group 0 (directory, zap, mask, gating, on)");
  Check(VidWrIs(&Sim, Base + 20u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON) &&
        VidWrIs(&Sim, Base + 21u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON),
        "the last two writes are the irq masks (page fault and bus error) after the flag goes up");
  Check(Sim.Cru[RKG_VID_CRU_GATE41 / 4u] == 0u && Sim.Vd1[(RkgVidMmuBase[0] + RKG_VID_MMU_STATUS) / 4u] ==
        RKG_VID_MMU_ST_PAGING && Sim.Vd1[(RkgVidMmuBase[1] + RKG_VID_MMU_STATUS) / 4u] == RKG_VID_MMU_ST_PAGING &&
        Sim.Vd1[(RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON &&
        Sim.Vd1[(RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON,
        "after the chain: the nine gates are open, both groups are paging with the irq masks at 3");
  Check(Running == 1u, "the chain sets \"vdec1 running\" after the paging is open and before the irq masks");
  Check((Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VDEC1_REPAIR_BIT) != 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VDEC1_VDPU_REPAIR_BIT) != 0u,
        "pd_rkvdec1 and pd_vdpu are both on after the chain");
  Check(VidVdec1ChainVdec0Ok(&Sim, &Ref), "the vdec0 chain's gate and pmu readings are untouched by the vdec1 segment");

  // 4. "能否为 vdec1 上电"判定拒绝（设想 PD_RKVDEC1 已上电：0x290 的 bit8 置起）：取公共段之后 0 笔写，
  //    "vdec1 在运行"不置位，拒绝项是第 3 项（repair 位）
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Base = Sim.NWr;
  VidVdec1ChainSim(&Sim, 1u, 1u, &Stage, &Chk, &Running);
  Check(Stage == VID_D1C_PWRCHK && Sim.NWr == Base && Running == 0u,
        "pd_rkvdec1 already on: the power-on check refuses after the common segment is taken, not a single "
        "register is written");
  Check(Chk.Item == 3u && Chk.Space == RKG_VID_SP_PMU && Chk.Off == RKG_VID_PMU_REPAIR,
        "the refusal is item 3 (the pd_rkvdec1 repair bit at pmu 0x290)");

  // 5. 下电链（屏蔽 → 清标志 → 停单元 → 两组关闭分页 → 下电表）加 16 笔：两组的屏蔽写回 0，收尾关门控与断电，
  //    "vdec1 在运行"在关闭分页的第一笔之前已经清掉。起点重新跑到链成功（与第 3 例同一状态）
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.Vd1[RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID] / 4u] = 0x53813F05u;
  VidVdec1ChainSim(&Sim, 1u, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u, "the down-chain case starts from the all-success chain with the flag set");
  Base = Sim.NWr;
  // 输入取开发板实测：段末停止设备时 vdec1 的作业都已完成（I 行 "vdec1 6 0 0 0 0 0 6 0"：就绪 6 次、其余 0），
  //   清队列没有清掉已启动的队首、引擎 3 也没有扣留——停单元一段不复位，写序与没有这一段时逐笔相同
  Plan = VidVdec1DownSim(&Sim, &Running, 0u, 0u, 0u);
  Check(Plan == RKG_VID_DOWN_IDLE, "board measured (all vdec1 jobs done at stop): no unit reset before the paging "
        "is closed; plan %u", Plan);
  Check(Running == 0u && Sim.NWr - Base == 16u,
        "the down chain adds 16 writes (2 irq masks + 10 paging off + 4 down table)");
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_OFF) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_DTE_ADDR, 0u) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_UNSTALL),
        "the down chain: both masks to 0 first, then group 1 closes (stall, off, mask, dte 0, unstall)");
  Check(VidWrIs(&Sim, Base + 7u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_DTE_ADDR, 0u) &&
        VidWrIs(&Sim, Base + 12u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_SW) &&
        VidWrIs(&Sim, Base + 13u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, RKG_VID_VDEC1_REQ_REQ) &&
        VidWrIs(&Sim, Base + 14u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, RKG_VID_VDEC1_PWR_OFF) &&
        VidWrIs(&Sim, Base + 15u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE41, RKG_VID_VDEC1_GATE41_CLOSE),
        "group 0 closes after group 1, then the down table: switch gates, idle request, power off, gates closed");
  Check(Sim.Cru[RKG_VID_CRU_GATE41 / 4u] == RKG_VID_VDEC1_GATES &&
        Sim.Vd1[(RkgVidMmuBase[0] + RKG_VID_MMU_STATUS) / 4u] == 0u &&
        Sim.Vd1[(RkgVidMmuBase[1] + RKG_VID_MMU_STATUS) / 4u] == 0u &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VDEC1_REPAIR_BIT) == 0u &&
        (Sim.Pmu[RKG_VID_PMU_REQ / 4u] & RKG_VID_VDEC1_REQ_BIT) != 0u,
        "after the down chain: gates closed, both groups' paging off, pd_rkvdec1 off, the idle request kept");
  Check(VidVdec1ChainVdec0Ok(&Sim, &Ref), "the vdec0 chain's gate and pmu readings are still untouched after the "
        "down chain");

  // 6～8. 停单元一段要复位的两种输入（清掉了已启动的队首、没有扣留；队首未启动、有扣留）：屏蔽两笔之后、关闭分页
  //    第一笔之前多一笔"单元复位"标记，其余 16 笔与第 5 例逐笔相同（下标后移一位）；复位失败（队首已启动）只有屏蔽
  //    两笔与标记，没有关闭分页与下电表的写，分页仍开、pd_rkvdec1 仍上电
  for (G = 0u; G < 16u; G++) {                     // 第 5 例的写日志（Base 起 16 笔）作对照
    Down[G] = Sim.J[Base + G];
  }
  for (Case = 0u; Case < 2u; Case++) {
    if (!VidAv1Init(&Sim)) {
      return;
    }
    Sim.Vd1[RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID] / 4u] = 0x53813F05u;
    VidVdec1ChainSim(&Sim, 1u, 0u, &Stage, &Chk, &Running);
    Base = Sim.NWr;
    Plan = VidVdec1DownSim(&Sim, &Running, (Case == 0u) ? 1u : 0u, (Case == 0u) ? 0u : 1u, 0u);
    Same = 1u;
    for (G = 0u; G < 16u; G++) {                   // 屏蔽两笔下标不变，其后各笔后移一位（标记占下标 2）
      if (!VidWrIs(&Sim, Base + ((G < 2u) ? G : G + 1u), Down[G].Space, Down[G].Off, Down[G].Val)) {
        Same = 0u;
      }
    }
    Check(Plan == RKG_VID_DOWN_RESET && Running == 0u && Sim.NWr - Base == 17u &&
          VidWrIs(&Sim, Base + 2u, VID_D1_SIM_UNIT_RESET, 0u, 0u) && Same != 0u,
          "%s: the unit reset mark sits after the two irq masks and before the first paging-off write, the other 16 "
          "writes match the idle down chain; plan %u, writes %u", (Case == 0u) ? "running head purged, nothing held" :
          "head not started, a held shadow table", Plan, Sim.NWr - Base);
  }
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.Vd1[RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID] / 4u] = 0x53813F05u;
  VidVdec1ChainSim(&Sim, 1u, 0u, &Stage, &Chk, &Running);
  Base = Sim.NWr;
  Plan = VidVdec1DownSim(&Sim, &Running, 1u, 0u, 1u);
  Check(Plan == RKG_VID_DOWN_FAIL && Sim.NWr - Base == 3u &&
        VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VDEC1, RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VDEC1, RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 2u, VID_D1_SIM_UNIT_RESET, 0u, 0u),
        "running head purged and the unit reset fails: only the two irq masks and the reset mark, no paging-off and "
        "no power-off write; plan %u, writes %u", Plan, Sim.NWr - Base);
  Check(Sim.Vd1[(RkgVidMmuBase[0] + RKG_VID_MMU_STATUS) / 4u] == RKG_VID_MMU_ST_PAGING &&
        Sim.Vd1[(RkgVidMmuBase[1] + RKG_VID_MMU_STATUS) / 4u] == RKG_VID_MMU_ST_PAGING &&
        (Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_VDEC1_REPAIR_BIT) != 0u,
        "after the failed unit reset: both groups keep paging and pd_rkvdec1 stays on");
}

// =====================================================================================================================
// VID-PLAT-PWR v121 chain（VDPU121 的上电链与下电链）：开关 VideoLegacy 的换算（照 VideoDec1 的同一组期望，
//   RkgVidSwitchPlan 同一份纯函数）、公共段已有使用者与公共段引用为 0 两条路径的上电链与下电链的次序与两段掩码
//   （video_v121_hw.c 的 RkgVidV121LifeUp / RkgVidV121LifeDown 调用的同一组纯函数；链体改变次序时下面的写数断言会
//   点名）。模拟寄存器用 VID_SIM，CRU 的写按高 16 位写使能只改那几位（CruEn = 1）。两条路径的起点：
//   1. 公共段已由 vdec0 取得：vdec0 的上电表先跑完（18 笔，PD_VDPU 已上电）。
//   2. 公共段引用为 0：Windows 运行中的读数（PD_VDPU 断电），公共段的上电表由 VDPU121 的链自己执行（10 笔）。
//   空页目录地址取设想值（VDPU121 还没有在开发板上过电）；PD_VDPU 与低速段的两条判定取开发板实测的读数组合。
// =====================================================================================================================

#define VID_V121_CHAIN_DTE   0x00040000u   // 设想值：4 KiB 对齐的设备级空页目录地址
#define VID_V121_CHAIN_BIT   0x20u         // 掩码里 VDPU121 的位（单元号 5）
#define VID_V121_UNIT        5u            // VDPU121 的电源单元号（video.h 的 RKG_VID_UNIT_VDPU121，主机单测不含内核头）
#define VID_V121_REF(U)      (1u << (U))   // 公共段掩码里一个单元的位（video.h 的 RKG_VID_VDPU_REF）
#define VID_V121C_PWRCHK     2u            // 注入"能否为 VDPU121 上电"的拒绝时停在的阶段
#define VID_V121C_ACCCHK     6u            // 注入"能否访问 VDPU121"的拒绝时停在的阶段
#define VID_V121C_SKIP       0xF0u         // 资源表的视频中断不够（没有 VDPU121 的一对）时链整条不执行

static int VidV121ChainInitWin (VID_SIM *S);

// 给定资源表路数的同一段链（下面的 VidV121ChainSim 传 RKG_VID_IRQ_RES_VDPU121）：路数不够时整条不执行，一笔寄存器都不
//   写、两段的掩码不变（与 vdec1 的同一前置条件）
static void
VidV121ChainSimLines (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t IrqLines, uint32_t FailAt,
                      uint32_t *Stage, RKG_VID_CHK *Chk, uint32_t *Running);

// VDPU121 上电链的模拟执行（RkgVidV121LifeUp 的次序）。VdpuRefs / LowRefs 是两段的引用掩码（调用者给起点，函数按链路
//   更新）。FailAt 注入失败：0 = 无，1 = 公共段之后 GATE_CON(44) 的 bit2 被置起（"能否上电"拒绝），
//   2 = 上电表之后 SOFTRST_CON(44) 的 bit8 被置起（"能否访问"拒绝）。失败时按实际的收尾反序：关闭已打开的分页 →
//   下电表 → 放低速段 → 放公共段
static void
VidV121ChainSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t FailAt, uint32_t *Stage,
                 RKG_VID_CHK *Chk, uint32_t *Running)
{
  VidV121ChainSimLines(S, VdpuRefs, LowRefs, RKG_VID_IRQ_RES_VDPU121, FailAt, Stage, Chk, Running);
}

static void
VidV121ChainSimLines (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t IrqLines, uint32_t FailAt,
                      uint32_t *Stage, RKG_VID_CHK *Chk, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL     Fail;
  RKG_VID_SEQ_FAIL     Roll;
  RKG_VID_SNAP         Vd;
  RKG_VID_V121_SNAP    V;
  RKG_VID_MMU_RUN      Mmu;
  RKG_VID_VDPU_LOW_RUN Low;
  uint32_t             Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t             PowerUp;
  uint32_t             PowerDown;
  int                  PowOn = 0;
  int                  MmuOpen = 0;
  int                  LowHeld = 0;

  *Stage = 0u;
  *Running = 0u;
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  // 0：资源表的视频中断少于 RKG_VID_IRQ_RES_VDPU121 路时整条不执行（与 vdec1 的同一前置条件）
  if (IrqLines < RKG_VID_IRQ_RES_VDPU121) {
    *Stage = VID_V121C_SKIP;
    return;
  }
  // 1：取公共段（掩码为 0 时先做判定、再执行公共段的上电表；已有使用者时只置位，不产生写）
  *VdpuRefs = RkgVidVdpuGetPlan(*VdpuRefs, VID_V121_UNIT, &PowerUp);
  if (PowerUp != 0u) {
    VidSimSnap(S, &Vd);
    if (RkgVidCanPowerOn(&Vd, Chk) == 0u) {
      *Stage = 1u;
      return;
    }
    if (RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
      *Stage = 1u;
      return;
    }
  }
  // 2：重读快照做"能否为 VDPU121 上电"判定（注入时先把 GATE_CON(44) 的 bit2 置起）
  if (FailAt == 1u) {
    S->Cru[RKG_VID_CRU_GATE44 / 4u] |= 0x00000004u;
  }
  VidV121Snap(S, &V);
  if (RkgVidV121CanPowerOn(&V, Chk) == 0u) {
    *Stage = VID_V121C_PWRCHK;
    goto Unwind;                        // 放公共段（掩码清位，不产生写）
  }
  // 3：取低速段（掩码由 0 变非 0 时执行上电表）
  if (RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, VID_V121_CHAIN_BIT, 1u, &Low) != 1u) {
    *Stage = 3u;
    goto Unwind;
  }
  *LowRefs = Low.Mask;
  LowHeld = 1;
  // 4：VDPU121 的上电表
  if (RkgVidV121SeqPowerOn(&VidSimCbCru, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    *Stage = 4u;
    goto Unwind;
  }
  PowOn = 1;
  // 5：重读快照做"能否访问 VDPU121"判定（注入时先把 SOFTRST_CON(44) 的 bit8 拉起来）
  if (FailAt == 2u) {
    S->Cru[RKG_VID_CRU_RST44 / 4u] |= 0x00000100u;
  }
  VidV121Snap(S, &V);
  if (RkgVidV121CanAccess(&V, Chk) == 0u) {
    *Stage = VID_V121C_ACCCHK;
    goto Unwind;
  }
  // 6：通路核对表
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidSeqRun(RkgVidV121SeqRstGuard, RKG_VID_V121_ACCESS_STEPS, &VidSimCbCru, S, Rec, &Fail) == 0u) {
    *Stage = 6u;
    goto Unwind;
  }
  // 7：软复位；等不到 0x4E8 归 0 时按 CRU 复位表
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidSeqRun(RkgVidV121SeqSoftRst, RKG_VID_V121_SOFT_RST_STEPS, &VidSimCbCru, S, Rec, &Fail) == 0u) {
    memset(&Fail, 0, sizeof(Fail));
    if (RkgVidV121SeqCruReset(&VidSimCbCru, S, &Fail) == 0u) {
      *Stage = 7u;
      goto Unwind;
    }
  }
  // 8：已打开分页的一组先关闭，再强制复位并打开一组分页（与复位入口同一做法）
  if ((S->V121[(RKG_VID_V121_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u) {
    memset(&Mmu, 0, sizeof(Mmu));
    if (RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankV121, &Mmu) != RKG_VID_MMU_OK) {
      *Stage = 8u;
      goto Unwind;
    }
  }
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCbCru, S, &RkgVidMmuBankV121, VID_V121_CHAIN_DTE, &Mmu) != RKG_VID_MMU_OK) {
    *Stage = 8u;
    goto Unwind;
  }
  MmuOpen = 1;
  // 10：置"VDPU121 在运行"，再打开一组 INT_MASK 的两位
  *Running = 1u;
  VidSimWr(S, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON);
  return;

Unwind:
  if (MmuOpen != 0) {                    // 反序：关闭分页在关闭上电表之前
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankV121, &Mmu);
  }
  if (PowOn != 0) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidV121SeqPowerOff(&VidSimCbCru, S, &Fail);
  }
  if (LowHeld != 0) {
    memset(&Low, 0, sizeof(Low));
    (void)RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, VID_V121_CHAIN_BIT, 0u, &Low);
    *LowRefs = Low.Mask;
  }
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, VID_V121_UNIT, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
}

// VDPU121 下电链的模拟执行（RkgVidV121LifeDown 的次序）：屏蔽 → 清标志 → 关闭分页 → 下电表 → 放低速段 → 放公共段
static void
VidV121DownSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL     Fail;
  RKG_VID_MMU_RUN      Mmu;
  RKG_VID_VDPU_LOW_RUN Low;
  uint32_t             PowerDown;

  if (*Running == 0u) {
    return;
  }
  VidSimWr(S, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF);
  *Running = 0u;
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankV121, &Mmu);
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidV121SeqPowerOff(&VidSimCbCru, S, &Fail);
  memset(&Low, 0, sizeof(Low));
  (void)RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, VID_V121_CHAIN_BIT, 0u, &Low);
  *LowRefs = Low.Mask;
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, VID_V121_UNIT, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
}

void
TestVidV121Chain (void)
{
  VID_SIM   Sim;
  RKG_VID_CHK Chk;
  RKG_VID_SW  Sw;
  uint32_t  Base;
  uint32_t  Stage;
  uint32_t  Running;
  uint32_t  VdpuRefs;
  uint32_t  LowRefs;

  Section("VID-PLAT-PWR v121 chain");

  // 1. 开关 VideoLegacy 的值名与换算：照 VideoDec1 的同一组期望（RkgVidSwitchPlan 同一份纯函数；值名 VideoLegacy 在
  //    RkgVidUnitDescVdpu121 的 SwName，主机单测不含驱动的 .c，与描述的核对交给验收的代码核对）
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoLegacy absent (default): the vdp121 unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoLegacy = 0: the vdp121 unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoLegacy = 1: power the vdp121 unit after the vdec0, av1 and vdec1 chains, the registry value is left alone");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoLegacy = 2: write 0 back and flush first, then power the vdp121 unit once");
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoLegacy = 3 is not 0, 1 or 2: treated as 0, the vdp121 unit stays off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoLegacy = 0xffffffff (unspecified) is treated as 0, the vdp121 unit stays off");

  // 2. 公共段已由 vdec0 取得：取引用不写公共段；低速段掩码由 0 变 VDPU121 位并执行上电表；链共 15 笔
  //    （低速段 1 + 上电表 3 + 软复位 3 + 强制复位与打开分页 7 + 屏蔽 1），末笔是一组 INT_MASK ← 3
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  VdpuRefs = VID_V121_REF(0);
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidV121ChainSim(&Sim, &VdpuRefs, &LowRefs, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u && Sim.NWr - Base == 15u,
        "the vdec0-held chain adds 15 writes with the vdp121 unit running; stage %u, writes %u", Stage, Sim.NWr - Base);
  Check(VdpuRefs == (VID_V121_REF(0) | VID_V121_REF(5)) && LowRefs == VID_V121_CHAIN_BIT,
        "after the chain: the common mask adds the vdp121 bit and the low-speed mask holds it; refs 0x%02x/0x%02x",
        VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000300u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000000u) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x03000000u),
        "the chain's first four writes: the low-speed up (0x00220000), then the vdp121 power-on table's three");
  Check(VidWrIs(&Sim, Base + 4u, RKG_VID_SP_VDPU121, RKG_VID_V121_DEC_EN, 0u) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VDPU121, RKG_VID_V121_INT, 0u) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_VDPU121, RKG_VID_V121_SOFT, 1u),
        "then the soft reset's three writes (the guard table is read-only)");
  Check(VidWrIs(&Sim, Base + 7u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_DTE_ADDR,
                RKG_VID_MMU_FR_DUMMY) &&
        VidWrIs(&Sim, Base + 8u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_FORCE_RST) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_DTE_ADDR, VID_V121_CHAIN_DTE) &&
        VidWrIs(&Sim, Base + 13u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON),
        "the force reset writes the dummy address and command 6, then the group opens on the empty directory");
  Check(VidWrIs(&Sim, Base + 14u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON),
        "the last write is the irq mask (page fault and bus error) after the flag goes up");
  Check(Sim.V121[(RKG_VID_V121_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] == RKG_VID_MMU_ST_PAGING &&
        Sim.V121[(RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON &&
        Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
        "after the chain: the group pages with the irq mask at 3 and the low-speed gates are open (GATE_CON(44) = "
        "0xfc88)");

  // 3. 下电链（屏蔽 → 清标志 → 关闭分页 → 下电表 → 放低速段 → 放公共段）：8 笔，放公共段不产生写（vdec0 还占着）。
  //    下电表的关门控在放低速段的关门控之前
  Base = Sim.NWr;
  VidV121DownSim(&Sim, &VdpuRefs, &LowRefs, &Running);
  Check(Running == 0u && Sim.NWr - Base == 8u, "the down chain adds 8 writes; writes %u", Sim.NWr - Base);
  Check(VdpuRefs == VID_V121_REF(0) && LowRefs == 0u,
        "after the down chain: the common mask is back to the vdec0 bit and the low-speed mask is 0");
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_VDPU121, RKG_VID_V121_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_UNSTALL) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000300u) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u),
        "the down chain: the irq mask first, then the group closes, then the vdp121 gates, then the low-speed "
        "gates (the unit's clock is closed before its parent)");
  Check(Sim.V121[(RKG_VID_V121_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] == 0u &&
        Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFFAAu,
        "after the down chain: the group is closed, bits 1, 5, 8 and 9 are closed, bits 0 and 2 stay open "
        "(GATE_CON(44) = 0xffaa)");

  // 4. 公共段引用为 0（Windows 运行中的读数，PD_VDPU 断电）：公共段上电表 10 笔 → 低速段上电表 1 笔 → 上电表 3 笔
  //    → 软复位 3 笔 → 强制复位与打开分页 7 笔 → 屏蔽 1 笔，共 25 笔
  if (!VidV121ChainInitWin(&Sim)) {   // Windows 读数 + 公共段未上电
    return;
  }
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidV121ChainSim(&Sim, &VdpuRefs, &LowRefs, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u && Sim.NWr - Base == 25u,
        "the standalone chain adds 25 writes (10 common segment + 5 chain + 10 paging); stage %u, writes %u", Stage,
        Sim.NWr - Base);
  Check(VdpuRefs == VID_V121_REF(5) && LowRefs == VID_V121_CHAIN_BIT,
        "the standalone chain holds both segments alone; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u) &&
        VidWrIs(&Sim, Base + 11u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000300u),
        "the standalone chain: the common segment's 10 writes, then the low-speed up, then the vdp121 power-on");
  Check(Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
        "after the standalone chain: the common gates stay open, the low-speed and the vdp121 gates are open "
        "(GATE_CON(44) = 0xfc88)");

  // 5. 下电链的公共段收尾：下电表 → 低速段下电表 → 公共段下电表，共 14 笔（屏蔽 1 + 关闭分页 5 + 下电表 1 +
  //    放低速段 1 + 公共段 6）
  Base = Sim.NWr;
  VidV121DownSim(&Sim, &VdpuRefs, &LowRefs, &Running);
  Check(Running == 0u && Sim.NWr - Base == 14u, "the standalone down chain adds 14 writes; writes %u", Sim.NWr - Base);
  Check(VdpuRefs == 0u && LowRefs == 0u,
        "after the standalone down chain: both masks are 0, PD_VDPU is off again");
  Check(VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000300u) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) &&
        VidWrIs(&Sim, Base + 8u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the standalone down chain: the vdp121 gates close before the low-speed gates, and the common segment's "
        "power-off table runs last");
  Check((Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000200u) == 0u,
        "after the standalone down chain: PD_VDPU is off (0x290 bit9 clear)");

  // 6. 链在"能否为 VDPU121 上电"失败：放公共段、低速段的掩码不变；公共段已有 vdec0 时一笔寄存器都不写
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  VdpuRefs = VID_V121_REF(0);
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidV121ChainSim(&Sim, &VdpuRefs, &LowRefs, 1u, &Stage, &Chk, &Running);
  Check(Stage == VID_V121C_PWRCHK && Running == 0u && Sim.NWr == Base,
        "the power-on check refuses: not a single register is written and the flag stays clear; stage %u", Stage);
  Check(VdpuRefs == VID_V121_REF(0) && LowRefs == 0u,
        "the refusal releases the common segment and never takes the low-speed segment; refs 0x%02x/0x%02x", VdpuRefs,
        LowRefs);
  Check(Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU && Chk.Off == RKG_VID_CRU_GATE44,
        "the refusal is item 3 (GATE_CON(44) bit2 closed)");

  // 7. 链在"能否访问 VDPU121"失败：上电表已执行的三笔按反序关闭、放低速段、放公共段；公共段引用为 0 时
  //    整条回退 8 笔（下电表 1 + 低速段下电表 1 + 公共段下电表 6），两段掩码回 0
  if (!VidV121ChainInitWin(&Sim)) {    // 见下：Windows 读数、两段引用为 0
    return;
  }
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidV121ChainSim(&Sim, &VdpuRefs, &LowRefs, 2u, &Stage, &Chk, &Running);
  Check(Stage == VID_V121C_ACCCHK && Running == 0u && Sim.NWr - Base == 22u,
        "the access check refuses after the power-on table: 14 writes up to the refusal, then the 8-write unwind; "
        "stage %u, writes %u", Stage, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 14u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000300u) &&
        VidWrIs(&Sim, Base + 15u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) &&
        VidWrIs(&Sim, Base + 16u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the unwind closes the vdp121 gates, then the low-speed gates, then the common segment");
  Check(VdpuRefs == 0u && LowRefs == 0u,
        "after the unwound chain: both masks are 0; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);
  Check(Chk.Item == 3u && Chk.Off == RKG_VID_CRU_RST44,
        "the refusal is item 3 (SOFTRST_CON(44) bit8 held)");

  // 8. 资源表只有十二路（没有 VDPU121 的一对）：链在开关之后、取公共段之前整条不执行，一笔寄存器都不写、两段掩码不变。
  //    设备侧的 V121IrqRefused 加 1 与那一行 W 在链体里（主机单测不含 GPU_DEVICE，这一条由验收的代码核对）
  Check(RKG_VID_IRQ_RES_VDPU121 == 14u && RKG_VID_IRQ_RES_VDEC1 == 12u && RKG_VID_IRQ_RES_JPEGD == 16u,
        "the interrupt-line counts: the vdp121 chain needs 14 lines (12 plus its pair), below 16");
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  VdpuRefs = VID_V121_REF(0);
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidV121ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_VDEC1, 0u, &Stage, &Chk, &Running);
  Check(Stage == VID_V121C_SKIP && Running == 0u && Sim.NWr == Base,
        "a 12-line resource table (no vdp121 pair): the chain is skipped before the common segment is taken, not a "
        "single register is written and the flag stays clear; stage 0x%02x", Stage);
  Check(VdpuRefs == VID_V121_REF(0) && LowRefs == 0u,
        "the skipped chain leaves both masks alone; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);

  // 9. 原有各单元的链与 ISR 用例（VID-PLAT-PWR vdec1 chain、VID-PLAT-IRQ 各节的既有断言）不改即过；本节的链模拟
  //    只调纯函数与步骤表，没有改它们的表与写序
  Check(RKG_VID_VDPU_LOW_SEQ_UP_COUNT == 1u && RKG_VID_VDPU_LOW_SEQ_DOWN_COUNT == 1u,
        "the vdp121 chain uses the two one-step low-speed tables unchanged");
}

// 链用例的两个起点（见 TestVidV121Chain 的头注）：公共段引用为 0 时的起点是 Windows 运行中的读数（两段都未取）
static int
VidV121ChainInitWin (VID_SIM *S)
{
  VidSimInit(S, &VidSnapWinRunning);
  S->CruEn = 1u;
  return 1;
}

// =====================================================================================================================
// VID-PLAT-PWR jpgd chain（rkjpegd 的上电链与下电链，header-only video_jpgd_calc.h）：开关 Parameters\VideoJpeg 的换算
//   （RkgVidSwitchPlan 同一份纯函数）、公共段已有使用者与公共段引用为 0 两条路径的上电链与下电链的次序与掩码、两种
//   判定失败（"能否为 rkjpegd 上电"、"能否访问 rkjpegd"）与通路核对失败的反序回退、资源表路数不足时的跳过、与
//   VDPU121 共用公共段时放引用的次序。链体在 driver\video_jpgd_hw.c 的 RkgVidJpgdLifeUp / RkgVidJpgdLifeDown，主机单测
//   不含那个 .c，因此下面的模拟按链的次序调同一组纯函数与步骤表；链体改变次序时下面的写数与写序断言会点名。
//   两条路径的起点与 VDPU121 的链同一组：公共段已由 vdec0 取得（vdec0 的上电表先跑完），或公共段引用为 0（Windows
//   运行中的读数，公共段的上电表由 rkjpegd 的链自己执行）。软复位的完成位由 VidSimFreezeSkip 给出（前两次读按真值，
//   之后读到 bit14）；空页目录地址取设想值（rkjpegd 还没有在开发板上过电），PD_VDPU 与选源的判定取开发板实测的读数
//   组合。产品号取开发板实测的 0xdb1f0005，通路核对失败的一例换成 0xdb1f0006。
// =====================================================================================================================

#define VID_JPGD_CHAIN_DTE   0x00080000u   // 设想值：4 KiB 对齐的设备级空页目录地址
#define VID_JPGD_CHAIN_BIT   0x40u         // 掩码里 rkjpegd 的位（单元号 6）
#define VID_JPGD_UNIT        6u            // rkjpegd 的电源单元号（video.h 的 RKG_VID_UNIT_JPEGD）
#define VID_JPGD_REF(U)      (1u << (U))   // 公共段掩码里一个单元的位（video.h 的 RKG_VID_VDPU_REF）
#define VID_JPGDC_PWRCHK     2u            // 注入"能否为 rkjpegd 上电"的拒绝时停在的阶段
#define VID_JPGDC_ACCCHK     6u            // 注入"能否访问 rkjpegd"的拒绝时停在的阶段
#define VID_JPGDC_PATH       9u            // 通路核对读到 0xdb1f0006（高于本驱动支持的版本）时停在的阶段
#define VID_JPGDC_SKIP       0xF0u         // 资源表的视频中断不够（没有 rkjpegd 的一对）时链整条不执行

static int VidJpgdChainInitWin (VID_SIM *S);

// rkjpegd 上电链的模拟执行（RkgVidJpgdLifeUp 的次序）。VdpuRefs 是公共段的引用掩码（调用者给起点，函数按链路更新）。
//   FailAt 注入失败：0 = 无，1 = 取公共段之后 GATE_CON(44) 的 bit3 被置起（"能否上电"拒绝），2 = 上电表之后
//   SOFTRST_CON(44) 的 bit7 被置起（"能否访问"拒绝），3 = 产品号换成 0xdb1f0006（通路核对拒绝）。失败时按实际的
//   收尾反序：关闭已打开的分页 → 下电表 → 放公共段
static void
VidJpgdChainSimLines (VID_SIM *S, uint32_t *VdpuRefs, uint32_t IrqLines, uint32_t FailAt, uint32_t *Stage,
                      RKG_VID_CHK *Chk, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_SEQ_FAIL  Roll;
  RKG_VID_SNAP      Vd;
  RKG_VID_JPGD_SNAP V;
  RKG_VID_MMU_RUN   Mmu;
  uint32_t          PowerUp;
  uint32_t          PowerDown;
  int               PowOn = 0;
  int               MmuOpen = 0;

  *Stage = 0u;
  *Running = 0u;
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  // 0：资源表的视频中断少于 RKG_VID_IRQ_RES_JPEGD 路时整条不执行（与 VDPU121 的同一前置条件）
  if (IrqLines < RKG_VID_IRQ_RES_JPEGD) {
    *Stage = VID_JPGDC_SKIP;
    return;
  }
  // 1：取公共段（掩码为 0 时先做判定、再执行公共段的上电表；已有使用者时只置位，不产生写）
  *VdpuRefs = RkgVidVdpuGetPlan(*VdpuRefs, VID_JPGD_UNIT, &PowerUp);
  if (PowerUp != 0u) {
    VidSimSnap(S, &Vd);
    if (RkgVidCanPowerOn(&Vd, Chk) == 0u) {
      *Stage = 1u;
      return;
    }
    if (RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
      *Stage = 1u;
      return;
    }
  }
  // 2：重读快照做"能否为 rkjpegd 上电"判定（注入时先把 GATE_CON(44) 的 bit2 置起）
  if (FailAt == 1u) {
    S->Cru[RKG_VID_CRU_GATE44 / 4u] |= 0x00000004u;
  }
  VidJpgdSnap(S, &V);
  if (RkgVidJpgdCanPowerOn(&V, Chk) == 0u) {
    *Stage = VID_JPGDC_PWRCHK;
    goto Unwind;                        // 放公共段（掩码清位，不产生写）
  }
  // 3：rkjpegd 的上电表（五笔 CRU）
  if (RkgVidJpgdSeqPowerOn(&VidSimCbCru, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    *Stage = 3u;
    goto Unwind;
  }
  PowOn = 1;
  // 4：重读快照做"能否访问 rkjpegd"判定（注入时先把 SOFTRST_CON(44) 的 bit7 拉起来）
  if (FailAt == 2u) {
    S->Cru[RKG_VID_CRU_RST44 / 4u] |= 0x00000080u;
  }
  VidJpgdSnap(S, &V);
  if (RkgVidJpgdCanAccess(&V, Chk) == 0u) {
    *Stage = VID_JPGDC_ACCCHK;
    goto Unwind;
  }
  // 5：通路核对（读 0x000 的产品号；注入时换成 0xdb1f0006）
  if (FailAt == 3u) {
    S->Jpg[RKG_VID_JPGD_ID / 4u] = 0xDB1F0006u;
  }
  if (RkgVidJpgdIdOk(S->Jpg[RKG_VID_JPGD_ID / 4u]) == 0u) {
    *Stage = VID_JPGDC_PATH;
    goto Unwind;
  }
  // 6：软复位（前两次读 0x004 按真值，之后的轮询读到 bit14），等不到时按 CRU 复位表
  VidSimFreezeSkip(S, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_RDY, 2u);
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidJpgdSeqSoftReset(&VidSimCbCru, S, &Fail) == 0u) {
    memset(&Fail, 0, sizeof(Fail));
    if (RkgVidJpgdSeqCruReset(&VidSimCbCru, S, &Fail) == 0u) {
      *Stage = 7u;
      goto Unwind;
    }
  }
  // 7：已打开分页的一组先关闭（刚上电的单元没有），再强制复位并打开一组分页
  if ((S->Jpg[(RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u) {
    memset(&Mmu, 0, sizeof(Mmu));
    if (RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankJpgd, &Mmu) != RKG_VID_MMU_OK) {
      *Stage = 8u;
      goto Unwind;
    }
  }
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCbCru, S, &RkgVidMmuBankJpgd, VID_JPGD_CHAIN_DTE, &Mmu) != RKG_VID_MMU_OK) {
    *Stage = 8u;
    goto Unwind;
  }
  MmuOpen = 1;
  // 9：置"rkjpegd 在运行"，再打开一组 INT_MASK 的两位
  *Running = 1u;
  VidSimWr(S, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON);
  return;

Unwind:
  if (MmuOpen != 0) {                    // 反序：关闭分页在关闭上电表之前
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankJpgd, &Mmu);
  }
  if (PowOn != 0) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidJpgdSeqPowerOff(&VidSimCbCru, S, &Fail);
  }
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, VID_JPGD_UNIT, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
}

static void
VidJpgdChainSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t FailAt, uint32_t *Stage, RKG_VID_CHK *Chk,
                 uint32_t *Running)
{
  VidJpgdChainSimLines(S, VdpuRefs, RKG_VID_IRQ_RES_JPEGD, FailAt, Stage, Chk, Running);
}

// rkjpegd 下电链的模拟执行（RkgVidJpgdLifeDown 的次序）：屏蔽 → 清标志 → 关闭分页 → 下电表 → 放公共段
static void
VidJpgdDownSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  Mmu;
  uint32_t         PowerDown;

  if (*Running == 0u) {
    return;
  }
  VidSimWr(S, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF);
  *Running = 0u;
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankJpgd, &Mmu);
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidJpgdSeqPowerOff(&VidSimCbCru, S, &Fail);
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, VID_JPGD_UNIT, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
}

void
TestVidJpgdChain (void)
{
  VID_SIM     Sim;
  RKG_VID_CHK Chk;
  RKG_VID_SW  Sw;
  uint32_t    Base;
  uint32_t    Stage;
  uint32_t    Running;
  uint32_t    VdpuRefs;
  uint32_t    LowRefs;

  Section("VID-PLAT-PWR jpgd chain");

  // 1. 开关 VideoJpeg 的值名与换算：照 VideoLegacy 的同一组期望（RkgVidSwitchPlan 同一份纯函数；值名 VideoJpeg 在
  //    RkgVidUnitDescJpegd 的 SwName，主机单测不含驱动的 .c，与描述的核对交给验收的代码核对）
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoJpeg absent (default): the jpegd unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoJpeg = 0: the jpegd unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoJpeg = 1: power the jpegd unit after the vdec0, av1, vdec1, vdp121 and encoder chains, the registry "
        "value is left alone");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoJpeg = 2: write 0 back and flush first, then power the jpegd unit once");
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoJpeg = 3 is not 0, 1 or 2: treated as 0, the jpegd unit stays off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoJpeg = 0xffffffff (unspecified) is treated as 0, the jpegd unit stays off");

  // 2. 公共段已由 vdec0 取得：取引用不写公共段；链共 16 笔（上电表 5 + 软复位 3 + 强制复位与打开分页 7 + 屏蔽 1），
  //    末笔是一组 INT_MASK ← 3
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  Sim.Jpg[RKG_VID_JPGD_ID / 4u] = 0xDB1F0005u;
  VdpuRefs = VID_JPGD_REF(0);
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpgdChainSim(&Sim, &VdpuRefs, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u && Sim.NWr - Base == 16u,
        "the vdec0-held chain adds 16 writes with the jpegd unit running; stage %u, writes %u", Stage, Sim.NWr - Base);
  Check(VdpuRefs == (VID_JPGD_REF(0) | VID_JPGD_REF(6)),
        "after the chain: the common mask adds the jpegd bit; refs 0x%02x", VdpuRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880088u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880000u) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C0000u) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, 0x000C0000u),
        "the chain's first five writes are the jpegd power-on table (gate 45 close, gate 44 close, gate 44 open, "
        "gate 45 open, SOFTRST_CON(45) release)");
  Check(VidWrIs(&Sim, Base + 5u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_SYS, RKG_VID_JPGD_FORCE_RST) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_EN) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0x00000000u),
        "then the soft reset's three writes (0x008 <- bit17, 0x004 <- 0x20, 0x004 <- 0)");
  Check(VidWrIs(&Sim, Base + 8u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_DTE_ADDR,
                RKG_VID_MMU_FR_DUMMY) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_FORCE_RST) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_DTE_ADDR,
                VID_JPGD_CHAIN_DTE) &&
        VidWrIs(&Sim, Base + 14u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON),
        "the force reset writes the dummy address and command 6, then the group opens on the empty directory");
  Check(VidWrIs(&Sim, Base + 15u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON),
        "the last write is the irq mask (page fault and bus error) after the flag goes up");
  Check(Sim.Jpg[(RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] == RKG_VID_MMU_ST_PAGING &&
        Sim.Jpg[(RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON &&
        Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC22u && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01B3u,
        "after the chain: the group pages with the irq mask at 3, GATE_CON(44) = 0xfc22 and GATE_CON(45) = 0x01b3");

  // 3. 下电链（屏蔽 → 清标志 → 关闭分页 → 下电表 → 放公共段）：8 笔，放公共段不产生写（vdec0 还占着）
  Base = Sim.NWr;
  VidJpgdDownSim(&Sim, &VdpuRefs, &Running);
  Check(Running == 0u && Sim.NWr - Base == 8u, "the down chain adds 8 writes; writes %u", Sim.NWr - Base);
  Check(VdpuRefs == VID_JPGD_REF(0), "after the down chain: the common mask is back to the vdec0 bit; refs 0x%02x",
        VdpuRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_UNSTALL) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880088u),
        "the down chain: the irq mask first, then the group closes, then the jpegd gates close (unit, then parents)");
  Check(Sim.Jpg[(RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] == 0u &&
        Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu,
        "after the down chain: the group is closed and the common segment's gates are left open (GATE_CON(44) = "
        "0xfcaa, GATE_CON(45) = 0x01bf)");

  // 4. 公共段引用为 0（Windows 运行中的读数，PD_VDPU 断电）：公共段上电表 10 笔 → rkjpegd 的上电表 5 笔 → 软复位 3
  //    笔 → 强制复位与打开分页 7 笔 → 屏蔽 1 笔，共 26 笔
  if (!VidJpgdChainInitWin(&Sim)) {
    return;
  }
  VdpuRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpgdChainSim(&Sim, &VdpuRefs, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u && Sim.NWr - Base == 26u,
        "the standalone chain adds 26 writes (10 common segment + 16 chain); stage %u, writes %u", Stage,
        Sim.NWr - Base);
  Check(VdpuRefs == VID_JPGD_REF(6), "the standalone chain holds the common segment alone; refs 0x%02x", VdpuRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu),
        "the standalone chain: the common segment's 10 writes, then the jpegd power-on table");
  Check(Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC22u,
        "after the standalone chain: the common gates stay open and the jpegd gates are open (GATE_CON(44) = 0xfc22)");

  // 5. 下电链的公共段收尾：下电表 → 公共段下电表，共 14 笔（屏蔽 1 + 关闭分页 5 + 下电表 2 + 公共段 6）
  Base = Sim.NWr;
  VidJpgdDownSim(&Sim, &VdpuRefs, &Running);
  Check(Running == 0u && Sim.NWr - Base == 14u, "the standalone down chain adds 14 writes; writes %u", Sim.NWr - Base);
  Check(VdpuRefs == 0u, "after the standalone down chain: the common mask is 0, PD_VDPU is off again");
  Check(VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880088u) &&
        VidWrIs(&Sim, Base + 8u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the standalone down chain: the jpegd gates close before the common segment's power-off table runs last");
  Check((Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000200u) == 0u,
        "after the standalone down chain: PD_VDPU is off (0x290 bit9 clear)");

  // 6. 链在"能否为 rkjpegd 上电"失败：放公共段；公共段已有 vdec0 时一笔寄存器都不写
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  Sim.Jpg[RKG_VID_JPGD_ID / 4u] = 0xDB1F0005u;
  VdpuRefs = VID_JPGD_REF(0);
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpgdChainSim(&Sim, &VdpuRefs, 1u, &Stage, &Chk, &Running);
  Check(Stage == VID_JPGDC_PWRCHK && Running == 0u && Sim.NWr == Base,
        "the power-on check refuses: not a single register is written and the flag stays clear; stage %u", Stage);
  Check(VdpuRefs == VID_JPGD_REF(0), "the refusal releases the common segment; refs 0x%02x", VdpuRefs);
  Check(Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU && Chk.Off == RKG_VID_CRU_GATE44,
        "the refusal is item 3 (GATE_CON(44) bit2 closed)");

  // 7. 链在"能否访问 rkjpegd"失败：公共段引用为 0 时整条回退 8 笔（下电表 2 + 公共段下电表 6），掩码回 0
  if (!VidJpgdChainInitWin(&Sim)) {
    return;
  }
  VdpuRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpgdChainSim(&Sim, &VdpuRefs, 2u, &Stage, &Chk, &Running);
  Check(Stage == VID_JPGDC_ACCCHK && Running == 0u && Sim.NWr - Base == 23u,
        "the access check refuses after the power-on table: 15 writes up to the refusal, then the 8-write unwind; "
        "stage %u, writes %u", Stage, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 15u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu) &&
        VidWrIs(&Sim, Base + 16u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880088u) &&
        VidWrIs(&Sim, Base + 17u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the unwind closes the jpegd gates, then the common segment");
  Check(VdpuRefs == 0u, "after the unwound chain: the mask is 0; refs 0x%02x", VdpuRefs);
  Check(Chk.Item == 4u && Chk.Off == RKG_VID_CRU_RST44,
        "the refusal is item 4 (SOFTRST_CON(44) bit7 held)");

  // 8. 链在通路核对失败（产品号 0xdb1f0006，高于本驱动支持的版本）：上电表的五笔按反序关闭、放公共段
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  Sim.Jpg[RKG_VID_JPGD_ID / 4u] = 0xDB1F0005u;
  VdpuRefs = VID_JPGD_REF(0);
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpgdChainSim(&Sim, &VdpuRefs, 3u, &Stage, &Chk, &Running);
  Check(Stage == VID_JPGDC_PATH && Running == 0u && Sim.NWr - Base == 7u,
        "the path check refuses on 0xdb1f0006: 5 power-on writes, then the 2-write power-off table; stage %u, "
        "writes %u", Stage, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 5u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880088u),
        "the unwind writes the jpegd power-off table (both gate registers close)");
  Check(VdpuRefs == VID_JPGD_REF(0), "after the refused path check: the common mask is back to the vdec0 bit; refs "
        "0x%02x", VdpuRefs);
  Check(RkgVidJpgdIdOk(0xDB1F0005u) == 1u && RkgVidJpgdIdOk(0xDB1F0006u) == 0u,
        "[board] the product id 0xdb1f0005 passes the path check, 0xdb1f0006 is refused");

  // 9. 资源表只有十四路（没有 rkjpegd 的一对）：链在开关之后、取公共段之前整条不执行，一笔寄存器都不写、掩码不变。
  //    设备侧的 JpgdIrqRefused 加 1 与那一行 W 在链体里（主机单测不含 GPU_DEVICE，这一条由验收的代码核对）
  Check(RKG_VID_IRQ_RES_JPEGD == 16u && RKG_VID_IRQ_RES_VDPU121 == 14u,
        "the interrupt-line counts: the jpegd chain needs 16 lines, one pair more than the vdp121 chain's 14");
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  Sim.Jpg[RKG_VID_JPGD_ID / 4u] = 0xDB1F0005u;
  VdpuRefs = VID_JPGD_REF(0);
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpgdChainSimLines(&Sim, &VdpuRefs, RKG_VID_IRQ_RES_VDPU121, 0u, &Stage, &Chk, &Running);
  Check(Stage == VID_JPGDC_SKIP && Running == 0u && Sim.NWr == Base,
        "a 14-line resource table (no jpegd pair): the chain is skipped before the common segment is taken, not a "
        "single register is written and the flag stays clear; stage 0x%02x", Stage);
  Check(VdpuRefs == VID_JPGD_REF(0), "the skipped chain leaves the mask alone; refs 0x%02x", VdpuRefs);

  // 10. VDPU121 与 rkjpegd 都持有公共段、vdec0 不在：先放 rkjpegd 不写公共段，再放 VDPU121 时执行公共段的下电表
  if (!VidJpgdChainInitWin(&Sim)) {
    return;
  }
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidV121ChainSim(&Sim, &VdpuRefs, &LowRefs, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u && VdpuRefs == VID_JPGD_REF(5),
        "the vdp121 chain goes up first and holds the common segment alone; refs 0x%02x", VdpuRefs);
  {
    uint32_t V121Run = Running;

    VidJpgdChainSim(&Sim, &VdpuRefs, 0u, &Stage, &Chk, &Running);
    Check(Stage == 0u && Running == 1u && VdpuRefs == (VID_JPGD_REF(5) | VID_JPGD_REF(6)),
          "the jpegd chain takes a reference on the already powered common segment; refs 0x%02x", VdpuRefs);
    Base = Sim.NWr;
    VidJpgdDownSim(&Sim, &VdpuRefs, &Running);
    Check(VdpuRefs == VID_JPGD_REF(5) && Sim.NWr - Base == 8u,
          "releasing the jpegd unit writes nothing in the common segment and leaves the vdp121 bit; refs 0x%02x, "
          "writes %u", VdpuRefs, Sim.NWr - Base);
    Base = Sim.NWr;
    VidV121DownSim(&Sim, &VdpuRefs, &LowRefs, &V121Run);
    Check(VdpuRefs == 0u && LowRefs == 0u,
          "releasing the vdp121 unit afterwards runs the common segment's power-off table; refs 0x%02x/0x%02x",
          VdpuRefs, LowRefs);
    Check(VidWrIs(&Sim, Sim.NWr - 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
          "the common segment's power-off table is the last six writes of the scenario");
  }

  // 11. 原有各单元的链用例（VID-PLAT-PWR v121 chain、vdec1 chain 等）不改即过；本节的链模拟只调纯函数与步骤表
  Check(RKG_VID_JPGD_SEQ_UP_COUNT == 5u && RKG_VID_JPGD_SEQ_DOWN_COUNT == 2u &&
        RKG_VID_JPGD_SOFT_RST_STEPS == 5u && RKG_VID_JPGD_CRU_RST_STEPS == 4u,
        "the jpegd chain uses the five-step power-on, two-step power-off, five-step soft reset and four-step cru "
        "reset tables");
}

// rkjpegd 链用例的起点：Windows 运行中的读数（公共段与 rkjpegd 都未取），产品号取开发板实测值
static int
VidJpgdChainInitWin (VID_SIM *S)
{
  VidSimInit(S, &VidSnapWinRunning);
  S->CruEn = 1u;
  S->Jpg[RKG_VID_JPGD_ID / 4u] = 0xDB1F0005u;
  return 1;
}

// =====================================================================================================================
// VID-PLAT-PWR jpege chain（VEPU121 四核的上电链与下电链，header-only video_jpege_calc.h）：开关 Parameters\VideoJpege
//   的换算、公共段与低速段已由 VDPU121 取得与两段引用为 0 两条路径的上电链与下电链的次序与掩码、通路核对失败的反序
//   回退、资源表路数不足时的跳过、两个核共用两段时的放引用次序，以及 ISR 只读"在运行"为真的核。链体在
//   driver\video_jpege_hw.c 的 vidJpeCoreChainUp / vidJpeCoreChainDown（上电由单元描述的 ChainUp 宏 vidJpe0..3ChainUp
//   调链体，下电由 RkgVidJpegeLifeDown 按核 3～0 调链体），主机单测不含那个 .c，因此下面的模拟按链的
//   次序调同一组纯函数与步骤表；链体改变次序时下面的写数与写序断言会点名。空页目录地址取设想值（四核还没有在开发板
//   上过电），两段的判定取开发板实测的读数组合（与 VDPU121 的链用例同一组）。
// =====================================================================================================================

// 一个核的上电链的模拟执行（vidJpeCoreChainUp 的次序）。VdpuRefs / LowRefs 是两段的引用掩码
//   （调用者给起点，函数按链路更新）。FailAt 注入失败：0 = 无，1 = 公共段之后 GATE_CON(44) 的 bit2 被置起（"能否
//   上电"拒绝），2 = 上电表之后 SOFTRST_CON(44) 的 bit4 被置起（"能否访问"拒绝），3 = 通路核对读到全 1。失败时按
//   实际的收尾反序：关闭已打开的分页 → 下电表 → 放低速段 → 放公共段
static void
VidJpeChainSimLines (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t Core, uint32_t IrqLines,
                     uint32_t FailAt, uint32_t *Stage, RKG_VID_CHK *Chk, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL     Fail;
  RKG_VID_SEQ_FAIL     Roll;
  RKG_VID_SNAP         Vd;
  RKG_VID_JPE_SNAP     V;
  RKG_VID_MMU_RUN      Mmu;
  RKG_VID_VDPU_LOW_RUN Low;
  uint32_t             Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t             PowerUp;
  uint32_t             PowerDown;
  uint32_t             Unit = VID_JPEGE_UNIT0 + Core;
  uint32_t             Bit = VID_JPEGEC_REF(Unit);
  uint32_t             Space = RkgVidJpeCore[Core].Space;
  int                  PowOn = 0;
  int                  MmuOpen = 0;
  int                  LowHeld = 0;

  *Stage = 0u;
  *Running = 0u;
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  // 0：资源表的视频中断少于 RKG_VID_IRQ_RES_JPEGE 路时整条不执行
  if (IrqLines < RKG_VID_IRQ_RES_JPEGE) {
    *Stage = VID_JPEGEC_SKIP;
    return;
  }
  // 1：取公共段（掩码为 0 时先判定、再执行公共段的上电表；已有使用者时只置位，不产生写）
  *VdpuRefs = RkgVidVdpuGetPlan(*VdpuRefs, Unit, &PowerUp);
  if (PowerUp != 0u) {
    VidSimSnap(S, &Vd);
    if (RkgVidCanPowerOn(&Vd, Chk) == 0u) {
      *Stage = 1u;
      return;
    }
    if (RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
      *Stage = 1u;
      return;
    }
  }
  // 2：重读快照做"能否为核 n 上电"判定（注入时先把 GATE_CON(44) 的 bit2 置起）
  if (FailAt == 1u) {
    S->Cru[RKG_VID_CRU_GATE44 / 4u] |= 0x00000004u;
  }
  VidJpeSnap(S, &V);
  if (RkgVidJpeCanPowerOn(&V, Chk) == 0u) {
    *Stage = VID_JPEGEC_PWRCHK;
    goto Unwind;                        // 放公共段（掩码清位，不产生写）
  }
  // 3：取低速段（掩码由 0 变非 0 时执行上电表）；本核占掩码一位
  if (RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, Bit, 1u, &Low) != 1u) {
    *Stage = 3u;
    goto Unwind;
  }
  *LowRefs = Low.Mask;
  LowHeld = 1;
  // 4：本核的上电表
  if (RkgVidJpeSeqPowerOn(Core, &VidSimCbCru, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
    *Stage = 4u;
    goto Unwind;
  }
  PowOn = 1;
  // 5：重读快照做"能否访问核 n"判定（注入时先把 SOFTRST_CON(44) 的 bit4 拉起来：BIU 的复位线，在本核的掩码里）
  if (FailAt == 2u) {
    S->Cru[RKG_VID_CRU_RST44 / 4u] |= 0x00000010u;
  }
  VidJpeSnap(S, &V);
  if (RkgVidJpeCanAccess(&V, Core, Chk) == 0u) {
    *Stage = VID_JPEGEC_ACCCHK;
    goto Unwind;
  }
  // 6：通路核对表（读 0x1B4；注入时换成全 1）
  if (FailAt == 3u) {
    S->Jpe[Core][RKG_VID_JPEGE_INT / 4u] = 0xFFFFFFFFu;
  }
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidJpeSeqGuard(Core, &VidSimCbCru, S, &Fail) == 0u) {
    *Stage = VID_JPEGEC_GUARD;
    goto Unwind;
  }
  // 7：0x1B4 ← 0x00000200
  VidSimWr(S, Space, RKG_VID_JPEGE_INT, RKG_VID_JPEGE_INT_CLEAR);
  // 8：已打开分页的一组先关闭，再强制复位并打开一组分页
  if ((S->Jpe[Core][(RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u) {
    memset(&Mmu, 0, sizeof(Mmu));
    if (RkgVidMmuOffRunBank(&VidSimCbCru, S, RkgVidJpeCore[Core].Bank, &Mmu) != RKG_VID_MMU_OK) {
      *Stage = 8u;
      goto Unwind;
    }
  }
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCbCru, S, RkgVidJpeCore[Core].Bank, VID_JPEGEC_DTE, &Mmu) != RKG_VID_MMU_OK) {
    *Stage = 8u;
    goto Unwind;
  }
  MmuOpen = 1;
  // 9、10：置"核 n 在运行"，再打开一组 INT_MASK 的两位
  *Running = 1u;
  VidSimWr(S, Space, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON);
  return;

Unwind:
  if (MmuOpen != 0) {                    // 反序：关闭分页在关闭上电表之前
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, RkgVidJpeCore[Core].Bank, &Mmu);
  }
  if (PowOn != 0) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidJpeSeqPowerOff(Core, &VidSimCbCru, S, &Fail);
  }
  if (LowHeld != 0) {
    memset(&Low, 0, sizeof(Low));
    (void)RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, Bit, 0u, &Low);
    *LowRefs = Low.Mask;
  }
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, Unit, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
}

static void
VidJpeChainSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t Core, uint32_t FailAt, uint32_t *Stage,
                RKG_VID_CHK *Chk, uint32_t *Running)
{
  VidJpeChainSimLines(S, VdpuRefs, LowRefs, Core, RKG_VID_IRQ_RES_JPEGE, FailAt, Stage, Chk, Running);
}

// 一个核的下电链的模拟执行（vidJpeCoreChainDown 的次序）：屏蔽 → 清标志 → 关闭分页 → 下电表 → 放低速段 → 放公共段
static void
VidJpeDownSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t Core, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL     Fail;
  RKG_VID_MMU_RUN      Mmu;
  RKG_VID_VDPU_LOW_RUN Low;
  uint32_t             PowerDown;
  uint32_t             Unit = VID_JPEGE_UNIT0 + Core;
  uint32_t             Bit = VID_JPEGEC_REF(Unit);

  if (*Running == 0u) {
    return;
  }
  VidSimWr(S, RkgVidJpeCore[Core].Space, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF);
  *Running = 0u;
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, RkgVidJpeCore[Core].Bank, &Mmu);
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidJpeSeqPowerOff(Core, &VidSimCbCru, S, &Fail);
  memset(&Low, 0, sizeof(Low));
  (void)RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, Bit, 0u, &Low);
  *LowRefs = Low.Mask;
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, Unit, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
}

// 两段引用为 0 的起点：Windows 运行中的读数（PD_VDPU 断电），公共段的上电表由本核的链自己执行
int
VidJpeChainInitWin (VID_SIM *S)
{
  VidSimInit(S, &VidSnapWinRunning);
  S->CruEn = 1u;
  return 1;
}

void
TestVidJpegeChain (void)
{
  VID_SIM     Sim;
  RKG_VID_CHK Chk;
  RKG_VID_SW  Sw;
  uint32_t    Base;
  uint32_t    Stage;
  uint32_t    Run0;
  uint32_t    Run2;
  uint32_t    VdpuRefs;
  uint32_t    LowRefs;

  Section("VID-PLAT-PWR jpege chain");

  // 1. 开关 VideoJpege 的换算：照 VideoAv1、VideoLegacy 的同一组期望（RkgVidSwitchPlan 同一份纯函数；值名 VideoJpege
  //    在四个描述的 SwName，主机单测不含驱动的 .c，与描述的核对交给验收的代码核对）
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoJpege absent (default): the jpege cores stay off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoJpege = 0: the jpege cores stay off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoJpege = 1: power the cores selected by VideoJpegeCores after the jpegd chain, the registry value is left "
        "alone");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoJpege = 2: write 0 back and flush first, then power the selected cores once");
  Check(RkgVidSwitchPlan(1u, 3u, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoJpege = 3 is not 0, 1 or 2: treated as 0, the jpege cores stay off");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoJpege = 0xffffffff (unspecified) is treated as 0, the jpege cores stay off");

  // 2. 公共段与低速段都已由 VDPU121 取得：两次取用都不写，核 0 的链只写上电表、状态清、七笔分页与屏蔽，共 12 笔
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  Sim.Cru[RKG_VID_CRU_GATE44 / 4u] &= ~0x0022u;   // 公共段的上电表关掉低速段两位；VDPU121 的链已把它们打开
  VdpuRefs = VID_JPEGEC_REF(5);
  LowRefs = VID_JPEGEC_REF(5);
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpeChainSim(&Sim, &VdpuRefs, &LowRefs, 0u, 0u, &Stage, &Chk, &Run0);
  Check(Stage == 0u && Run0 == 1u && Sim.NWr - Base == 12u,
        "with both segments held by vdp121 the core 0 chain adds 12 writes; stage %u, writes %u", Stage, Sim.NWr - Base);
  Check(VdpuRefs == (VID_JPEGEC_REF(5) | VID_JPEGEC_REF(7)) && LowRefs == (VID_JPEGEC_REF(5) | VID_JPEGEC_REF(7)),
        "after the chain both masks add the jpege core 0 bit; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000000u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x0C000000u),
        "the chain starts with core 0's power-on table: gate close 0x0c000c00, gate open 0x0c000000, reset release "
        "0x0c000000");
  Check(VidWrIs(&Sim, Base + 3u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_INT, RKG_VID_JPEGE_INT_CLEAR),
        "then 0x1b4 <- 0x00000200 (the last write of the vendor reset)");
  Check(VidWrIs(&Sim, Base + 4u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_DTE_ADDR,
                RKG_VID_MMU_FR_DUMMY) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_FORCE_RST) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_DTE_ADDR, VID_JPEGEC_DTE) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON),
        "the force reset writes the dummy address and command 6, then core 0's group opens on the empty directory");
  Check(VidWrIs(&Sim, Base + 11u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_INT_MASK,
                RKG_VID_IRQ_MASK_ON) &&
        Sim.Jpe[0][(RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] == RKG_VID_MMU_ST_PAGING &&
        Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xF088u,
        "the last write is the irq mask (page fault and bus error) after the flag goes up; GATE_CON(44) = 0xf088");

  // 3. 下电链（屏蔽 → 清标志 → 关闭分页 → 下电表 → 放低速段 → 放公共段）：7 笔，两段仍由 VDPU121 占着，放不写
  Base = Sim.NWr;
  VidJpeDownSim(&Sim, &VdpuRefs, &LowRefs, 0u, &Run0);
  Check(Run0 == 0u && Sim.NWr - Base == 7u, "the down chain adds 7 writes; writes %u", Sim.NWr - Base);
  Check(VdpuRefs == VID_JPEGEC_REF(5) && LowRefs == VID_JPEGEC_REF(5),
        "after the down chain both masks are back to the vdp121 bit; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_JPEGE0, RKG_VID_JPEGE_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_UNSTALL) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u),
        "the down chain: the irq mask first, then the group closes, then core 0's gates close");

  // 4. 两段引用为 0（Windows 运行中的读数，PD_VDPU 断电）：公共段上电表 10 笔 → 低速段上电表 1 笔 → 上电表 3 笔 →
  //    状态清 1 笔 → 强制复位与打开分页 7 笔 → 屏蔽 1 笔，共 23 笔
  if (!VidJpeChainInitWin(&Sim)) {
    return;
  }
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpeChainSim(&Sim, &VdpuRefs, &LowRefs, 0u, 0u, &Stage, &Chk, &Run0);
  Check(Stage == 0u && Run0 == 1u && Sim.NWr - Base == 23u,
        "the standalone chain adds 23 writes (10 common segment + 5 core chain + 7 paging); stage %u, writes %u",
        Stage, Sim.NWr - Base);
  Check(VdpuRefs == VID_JPEGEC_REF(7) && LowRefs == VID_JPEGEC_REF(7),
        "the standalone chain holds both segments alone; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u) &&
        VidWrIs(&Sim, Base + 11u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u),
        "the standalone chain: the common segment's 10 writes, then the low-speed up, then core 0's power-on table");
  Check(Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xF088u,
        "after the standalone chain: the common gates stay open, the low-speed and core 0 gates are open "
        "(GATE_CON(44) = 0xf088)");

  // 5. 下电链的公共段收尾：下电表 → 低速段下电表 → 公共段下电表，共 14 笔（屏蔽 1 + 关闭分页 5 + 下电表 1 +
  //    放低速段 1 + 公共段 6）
  Base = Sim.NWr;
  VidJpeDownSim(&Sim, &VdpuRefs, &LowRefs, 0u, &Run0);
  Check(Run0 == 0u && Sim.NWr - Base == 14u, "the standalone down chain adds 14 writes; writes %u", Sim.NWr - Base);
  Check(VdpuRefs == 0u && LowRefs == 0u,
        "after the standalone down chain both masks are 0, PD_VDPU is off again");
  Check(VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) &&
        VidWrIs(&Sim, Base + 8u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the standalone down chain: core 0's gates close before the low-speed gates, and the common segment's "
        "power-off table runs last");
  Check((Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & 0x00000200u) == 0u,
        "after the standalone down chain: PD_VDPU is off (0x290 bit9 clear)");

  // 6. 核 0 与核 2 都持有两段（两段引用从 0 起，两条链各取一次）：放核 0 不写两段，放核 2 时依次执行低速段与公共段
  //    的下电表
  if (!VidJpeChainInitWin(&Sim)) {
    return;
  }
  VdpuRefs = 0u;
  LowRefs = 0u;
  memset(&Chk, 0, sizeof(Chk));
  VidJpeChainSim(&Sim, &VdpuRefs, &LowRefs, 0u, 0u, &Stage, &Chk, &Run0);
  VidJpeChainSim(&Sim, &VdpuRefs, &LowRefs, 2u, 0u, &Stage, &Chk, &Run2);
  Check(Run0 == 1u && Run2 == 1u && VdpuRefs == (VID_JPEGEC_REF(7) | VID_JPEGEC_REF(9)) &&
        LowRefs == (VID_JPEGEC_REF(7) | VID_JPEGEC_REF(9)),
        "cores 0 and 2 up from a cold start: refs 0x%02x/0x%02x", VdpuRefs, LowRefs);
  Base = Sim.NWr;
  VidJpeDownSim(&Sim, &VdpuRefs, &LowRefs, 0u, &Run0);
  Check(Sim.NWr - Base == 7u && VdpuRefs == VID_JPEGEC_REF(9) && LowRefs == VID_JPEGEC_REF(9),
        "releasing core 0 writes nothing in either segment; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);
  Base = Sim.NWr;
  VidJpeDownSim(&Sim, &VdpuRefs, &LowRefs, 2u, &Run2);
  Check(Sim.NWr - Base == 14u && VdpuRefs == 0u && LowRefs == 0u,
        "releasing core 2 afterwards runs the low-speed and the common segment's power-off tables; writes %u, "
        "refs 0x%02x/0x%02x", Sim.NWr - Base, VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Sim.NWr - 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the common segment's power-off table is the last six writes of that scenario");

  // 7. 链在通路核对失败（0x1B4 读到全 1）：上电表、状态清与两段都按反序收尾，共 14 + 8 笔，两段掩码回 0
  if (!VidJpeChainInitWin(&Sim)) {
    return;
  }
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpeChainSim(&Sim, &VdpuRefs, &LowRefs, 0u, 3u, &Stage, &Chk, &Run0);
  Check(Stage == VID_JPEGEC_GUARD && Run0 == 0u && Sim.NWr - Base == 22u,
        "the guard refuses after 0x1b4 reads all ones: 14 writes up to the refusal, then the 8-write unwind; "
        "stage %u, writes %u", Stage, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 14u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x0C000C00u) &&
        VidWrIs(&Sim, Base + 15u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) &&
        VidWrIs(&Sim, Base + 16u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the unwind closes core 0's gates, then the low-speed gates, then the common segment");
  Check(VdpuRefs == 0u && LowRefs == 0u,
        "after the unwound chain both masks are 0; refs 0x%02x/0x%02x", VdpuRefs, LowRefs);

  // 8. 资源表只有十六路（没有 VEPU121 的八路）：链在开关之后、取公共段之前整条不执行，一笔寄存器都不写、两段掩码
  //    不变。设备侧的 vidJpeIrqRefused 与那一行 W 在链体里（主机单测不含 GPU_DEVICE，这一条由验收的代码核对）
  Check(RKG_VID_IRQ_RES_JPEGE == 24u && RKG_VID_IRQ_RES_JPEGD == 16u,
        "the interrupt-line counts: the jpege chain needs 24 lines, eight more than the jpegd chain's 16");
  if (!VidAv1Init(&Sim)) {
    return;
  }
  Sim.CruEn = 1u;
  VdpuRefs = VID_JPEGEC_REF(5);
  LowRefs = VID_JPEGEC_REF(5);
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidJpeChainSimLines(&Sim, &VdpuRefs, &LowRefs, 0u, RKG_VID_IRQ_RES_JPEGD, 0u, &Stage, &Chk, &Run0);
  Check(Stage == VID_JPEGEC_SKIP && Run0 == 0u && Sim.NWr == Base && VdpuRefs == VID_JPEGEC_REF(5) &&
        LowRefs == VID_JPEGEC_REF(5),
        "a 16-line resource table (no jpege pairs): the chain is skipped before the common segment is taken and not a "
        "single register is written; stage 0x%02x", Stage);

  // 9. ISR 只读"在运行"为真的核：核 0 与核 2 在运行，状态 0x1403 认领并把 0x1B4 写 0（ISR 的同一判据），核 2 的
  //    0x1400 不认领；未在运行的核 1、3 的读数一笔都不碰（ISR 在 .c 里，这里按它的判据核对同一条规则）
  {
    uint32_t RunMask = (1u << 0) | (1u << 2);
    uint32_t Cl[4] = { 0x00001403u, 0x00001403u, 0x00001400u, 0x00001403u };
    uint32_t Claims = 0u;
    uint32_t C;

    for (C = 0u; C < RKG_VID_JPEGE_CORES; C++) {
      if ((RunMask & (1u << C)) == 0u) {
        continue;
      }
      if (RkgVidJpeIrqClaimed(Cl[C])) {
        Cl[C] = 0u;
        Claims++;
      }
    }
    Check(Claims == 1u && Cl[0] == 0u && Cl[1] == 0x00001403u && Cl[2] == 0x00001400u && Cl[3] == 0x00001403u,
          "ISR claim: only running cores are read; core 0's 0x1403 claims and clears 0x1b4, core 2's 0x1400 does not, "
          "cores 1 and 3 are untouched (%u claims)", Claims);
  }

  // 10. 原有各单元的链与 ISR 用例不改即过；本节的链模拟只调纯函数与步骤表，没有改它们的表与写序
  Check(RKG_VID_JPEGE_SEQ_UP_STEPS == 3u && RKG_VID_JPEGE_SEQ_DOWN_STEPS == 1u &&
        RKG_VID_JPEGE_GUARD_STEPS == 1u && RKG_VID_JPEGE_CRU_RST_STEPS == 6u,
        "the jpege chain uses the three-step power-on, one-step power-off, one-step guard and six-step cru reset "
        "tables");
}


// =====================================================================================================================
// VID-PLAT-PWR rga3 chain 与 VID-PLAT-IRQ rga3（按上电链、下电链、复位入口与 ISR 的入口次序调用 RGA3 组的纯逻辑表与
//   执行器的模拟）：主机单测不含驱动的 .c（它依赖 WDK），主机侧也不执行 video_rga3_hw.c；这里按这几处的入口次序在
//   本测试里调用同一组纯函数与执行器，在 VID_SIM 的 PMU（含第二组）、CRU 与两核窗口上核对写序、写的值、标志的先后与
//   ISR 存下的读数。核对的只是这一份模拟的写序：真实次序由静态代码核对与开发板判据第 3、4 步覆盖，本测试不证明驱
//   动里的先后。真实输入取 platform.md"Windows 运行中"的读数（VidRga3SimInit 与 Wb 同一组，0x150 = 0，固件留着
//   PD_RGA31 上电）。
// =====================================================================================================================

// 上电链的模拟：按上电链的入口次序调用，主机侧不执行 video_rga3_hw.c。返回阶段（0 = 完成、100 = 前置条件跳过、
//   其余同驱动侧的 VID_RGA3_UP_*）。IrqLines 是资源表的视频中断路数，HwSch 是硬件调度是否生效，HaveWin 是本核窗口
//   是否已映射；FailAt 是注入的失败点（1 = "能否为上电"判定、3 = 通路核对、9 = 核 0 上电表第 9 步写不进去）
#define VID_RGA3C_SKIP   100u
#define VID_RGA3C_DTE    0x4BF1D000u
#define VID_RGA3C_REF(Unit) (1u << (Unit))
#define VID_RGA3C_FWON   0x10u

static uint32_t
VidRga3UpSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t Core, uint32_t IrqLines, uint32_t HwSch, uint32_t HaveWin,
              uint32_t FailAt, uint32_t *FwOut, uint32_t *Running, uint32_t *StageOut, uint32_t *VdpuOffRuns)
{
  RKG_VID_RGA3_SNAP  Snap;
  RKG_VID_SNAP       Vd;
  RKG_VID_CHK        Chk;
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_SEQ_FAIL   Roll;
  RKG_VID_MMU_RUN    Mmu;
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  uint32_t           Unit = VID_RGA3_UNIT0 + Core;
  uint32_t           PowerUp = 0u;
  uint32_t           PowerDown = 0u;
  uint32_t           Fw = 0u;
  uint32_t           Ver;
  uint32_t           K;
  int                PowOn = 0;
  int                MmuOpen = 0;
  int                CommonHeld = 0;

  *Running = 0u;
  *FwOut = 0u;
  *StageOut = 0u;
  (void)HwSch;
  // 前置条件：路数、窗口（两项都不写寄存器；混合调度下 HwSch 不再跳过 RGA3 上电）
  if (IrqLines < RKG_VID_IRQ_RES_RGA3 || HaveWin == 0u) {
    *StageOut = VID_RGA3C_SKIP;
    return VID_RGA3C_SKIP;
  }
  // 1：核 0 取公共段（掩码为 0 时先判定、再执行公共段的上电表）；核 1 是顶层域，不取
  if (C->Common != 0u) {
    *VdpuRefs = RkgVidVdpuGetPlan(*VdpuRefs, Unit, &PowerUp);
    CommonHeld = 1;
    if (PowerUp != 0u) {
      VidSimSnap(S, &Vd);
      if (RkgVidCanPowerOn(&Vd, &Chk) == 0u) {
        *StageOut = 1u;
        goto Unwind;
      }
      memset(&Fail, 0, sizeof(Fail));
      memset(&Roll, 0, sizeof(Roll));
      if (RkgVidVdpuSeqPowerOn(&VidSimCbCru, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
        *StageOut = 1u;
        goto Unwind;
      }
    }
  }

  // 2："能否为核 n 上电"（注入：先把 GATE_CON(44) 的 bit2 置起）
  if (FailAt == 1u) {
    S->Cru[RKG_VID_CRU_GATE44 / 4u] |= 0x00000004u;
  }
  VidRga3Snap(S, &Snap);
  if (RkgVidRga3CanPowerOn(&Snap, Core, &Fw, &Chk) == 0u) {
    *StageOut = 2u;
    goto Unwind;
  }
  // 3：本核的上电表（注入第 9 步：核 0 的 6 笔表里第 5 笔（下标 4）写 GATE_CON(45) ← 0x10000000 之前、读回核对的位）
  if (FailAt == 9u) {
    S->CorruptWr = S->NWr + 5u;
    S->CorruptXor = 0x00001000u;
  }
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  K = RkgVidRga3SeqPowerOn(Core, Fw, &VidSimCbCru, S, &Fail, &Roll);
  if (K != RKG_VID_SEQ_DONE) {
    *StageOut = (K == RKG_VID_SEQ_BROKEN) ? 4u : 3u;
    goto Unwind;
  }
  PowOn = 1;
  *FwOut = Fw;
  // 4："能否访问核 n"（注入：先让 0x290 bit10 为 0）
  VidRga3Snap(S, &Snap);
  if (RkgVidRga3CanAccess(&Snap, Core, &Chk) == 0u) {
    *StageOut = 5u;
    goto Unwind;
  }
  // 5：通路核对（注入：版本号读成全 1）
  if (FailAt == 3u) {
    S->Rga3[Core][RKG_VID_RGA3_VERSION / 4u] = 0xFFFFFFFFu;
  }
  Ver = S->Rga3[Core][RKG_VID_RGA3_VERSION / 4u];
  if (RkgVidRga3IdOk(Ver) == 0u) {
    *StageOut = 6u;
    goto Unwind;
  }
  // 6：关闭已打开的一组（按 STATUS 的分页位判）、强制复位并打开一组分页
  if ((S->Rga3[Core][(RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u) {
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, C->Bank, &Mmu);
  }
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCbCru, S, C->Bank, VID_RGA3C_DTE, &Mmu) != RKG_VID_MMU_OK) {
    *StageOut = 7u;
    goto Unwind;
  }
  MmuOpen = 1;
  // 7、8：置"在运行"，再打开中断（INT_CLR 与 INT_EN）
  *Running = 1u;
  (void)RkgVidRga3SeqIrqOn(Core, &VidSimCbCru, S, &Fail);
  // 9：一组 INT_MASK ← 页错误与总线错两位（打开分页的第 6 子步把它写成 0，链尾写回）
  VidSimCbCru.Wr(S, C->Space, RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_MASK,
                 RKG_VID_IRQ_MASK_ON);
  *StageOut = 0u;
  return 0u;

Unwind:
  if (MmuOpen != 0) {
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, C->Bank, &Mmu);
  }
  if (PowOn != 0) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidRga3SeqPowerOff(Core, &VidSimCbCru, S, &Fail);
  }
  *VdpuRefs = (CommonHeld != 0) ? RkgVidVdpuPutPlan(*VdpuRefs, Unit, &PowerDown) : *VdpuRefs;
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
    if (VdpuOffRuns != NULL) {
      (*VdpuOffRuns)++;
    }
  }
  return *StageOut;
}

// 下电链的标记（写日志里的 Space 值，不写寄存器）：RkgVidRstDone 在最前、单元复位在停单元一段里
#define VID_RGA3_SIM_RST_DONE    0xE0u
#define VID_RGA3_SIM_UNIT_RESET  0xE1u
#define VID_RGA3_SIM_SHAD_REL    0xE2u

static void
VidRga3SimMark (VID_SIM *S, uint32_t Mark)
{
  if (S->NWr < VID_SIM_JOURNAL) {
    S->J[S->NWr].Space = (uint8_t)Mark;
    S->J[S->NWr].Off = 0u;
    S->J[S->NWr].Val = 0u;
  }
  S->NWr++;
}

// 下电链的模拟（接入引擎之后的次序）：停复位工作项（记标记，不写寄存器）→ 清"在运行" → 关中断 → 停单元
//   （RkgVidDownStopPlan 定计划：DroppedBusy 模拟"清队列清掉了已启动的队首"，Held 模拟"本核引擎还有扣留"；计划为
//   复位时记一笔"单元复位"标记，ResetFails 为 1 模拟复位失败，回 RKG_VID_DOWN_FAIL 并停在这里）→ 关闭分页 → 还扣留
//   （记标记，不写寄存器）→ 下电表 → （核 0）放公共段。主机侧不执行 video_rga3_hw.c：这个先后是本模拟自己写的，
//   真实次序由静态代码核对与开发板判据第 3 步覆盖。返回停单元一段的结果（RKG_VID_DOWN_*）
static uint32_t
VidRga3DownSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t Core, uint32_t *Running, uint32_t DroppedBusy,
                uint32_t Held, uint32_t ResetFails)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  Mmu;
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  uint32_t         Unit = VID_RGA3_UNIT0 + Core;
  uint32_t         PowerDown = 0u;
  uint32_t         Plan;

  if (*Running == 0u) {
    return RKG_VID_DOWN_IDLE;
  }
  VidRga3SimMark(S, VID_RGA3_SIM_RST_DONE);   // 停复位工作项（RkgVidRstDone，"在运行"的判断之前）
  *Running = 0u;                      // 先清标志，再写窗口
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidRga3SeqIrqOff(Core, &VidSimCbCru, S, &Fail);
  Plan = RkgVidDownStopPlan(DroppedBusy, Held);   // 停单元：清队列之后按计划先复位本核
  if (Plan == RKG_VID_DOWN_RESET) {
    VidRga3SimMark(S, VID_RGA3_SIM_UNIT_RESET);
    if (ResetFails != 0u) {
      return RKG_VID_DOWN_FAIL;                  // 复位失败：不关闭分页、不下电、核 0 不放公共段
    }
  }
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, C->Bank, &Mmu);
  VidRga3SimMark(S, VID_RGA3_SIM_SHAD_REL);   // 还扣留（RkgVidShadReleaseHeldEng，关闭分页之后、下电表之前）
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidRga3SeqPowerOff(Core, &VidSimCbCru, S, &Fail);
  if (C->Common != 0u) {
    *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, Unit, &PowerDown);
    if (PowerDown != 0u) {
      memset(&Fail, 0, sizeof(Fail));
      (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
    }
  }
  return Plan;
}

// 复位入口的模拟：按该入口的次序清"在运行" → CRU 复位表 → 关闭分页 → 强制复位并打开分页 → 中断打开 → 置"在运行"。
//   主机侧不执行 video_rga3_hw.c：这个先后是本模拟自己写的，真实次序由静态代码核对与开发板判据第 3、4 步覆盖
static uint32_t
VidRga3ResetSim (VID_SIM *S, uint32_t Core, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_MMU_RUN    Mmu;
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];

  if (*Running == 0u) {
    return 1u;                        // 不在运行时拒绝
  }
  *Running = 0u;
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidRga3SeqCruReset(Core, &VidSimCbCru, S, &Fail);
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, C->Bank, &Mmu);
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOnRunBank(&VidSimCbCru, S, C->Bank, VID_RGA3C_DTE, &Mmu);
  (void)RkgVidRga3SeqIrqOn(Core, &VidSimCbCru, S, &Fail);
  *Running = 1u;
  return 0u;
}

// ISR 的模拟：按 ISR 入口的次序，本核"在运行"为假时不读窗口；为真时先处理 IOMMU 一组、再读 INT_RAW。Order 的第 0
//   位在 IOMMU 认领时置 1，第 1 位在 IOMMU 之后读 INT_RAW 时置 1（用来核对这份模拟里的"故障地址先于 INT_RAW 的读"）。
//   主机侧不执行 video_rga3_hw.c：ISR 里的真实次序由静态代码核对与开发板判据第 4 步覆盖
static uint32_t
VidRga3IsrSim (VID_SIM *S, uint32_t Core, uint32_t Running, uint32_t *Pend, uint32_t *PendMmu, uint32_t *Status0,
               uint32_t *Iova, uint32_t *Claim, uint32_t *Isr, uint32_t *Order)
{
  uint32_t Space = RKG_VID_SP_RGA3_0 + Core;
  uint32_t Ist;
  uint32_t St;
  uint32_t MmU = 0u;
  uint32_t I;

  *Order = 0u;
  if (Running == 0u) {
    return 0u;                        // 不读窗口
  }
  Ist = VidSimRd(S, Space, RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_STATUS);
  if (Ist != 0u) {
    *Iova = VidSimRd(S, Space, RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u + RKG_VID_MMU_PAGE_FAULT);
    if ((Ist & RKG_VID_MMU_INT_PAGE) != 0u) {
      for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
        VidSimWr(S, Space, RKG_VID_RGA3_MMU_BASE + I * 0x40u + RKG_VID_MMU_INT_MASK, 0u);
      }
      VidSimWr(S, Space, RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u + RKG_VID_MMU_COMMAND,
               RKG_VID_MMU_CMD_ZAP);
    }
    VidSimWr(S, Space, RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_CLEAR, Ist);
    *PendMmu |= Ist;
    MmU = 1u;
    *Order |= 0x1u;
  }
  St = VidSimRd(S, Space, RKG_VID_RGA3_INT_RAW);
  if ((*Order & 0x1u) != 0u) {
    *Order |= 0x2u;                   // 这一读发生在 IOMMU 一组之后
  }
  if (RkgVidRga3Claim(St) != 0u) {
    *Status0 = VidSimRd(S, Space, RKG_VID_RGA3_STATUS0);
    VidSimWr(S, Space, RKG_VID_RGA3_INT_CLR, RKG_VID_RGA3_INT_ALL);
    *Pend |= St;
  }
  if (MmU != 0u || RkgVidRga3Claim(St) != 0u) {
    (*Claim)++;
    (*Isr)++;
    return 1u;
  }
  return 0u;
}

void
TestVidRga3Chain (void)
{
  VID_SIM     Sim;
  RKG_VID_RGA3_SNAP Wb;
  RKG_VID_SW  Sw;
  RKG_VID_CHK Chk;
  uint32_t    Base;
  uint32_t    VdpuRefs;
  uint32_t    Running;
  uint32_t    Fw;
  uint32_t    Stage;
  uint32_t    VdpuOff;
  uint32_t    Pend;
  uint32_t    PendMmu;
  uint32_t    Status0;
  uint32_t    Iova;
  uint32_t    Claim;
  uint32_t    Isr;
  uint32_t    Order;
  uint32_t    Plan;
  uint32_t    K;
  uint32_t    I;

  Section("VID-PLAT-PWR rga3 chain");

  // 0. 运行中的单元复位用厂商的软复位：SYS_CTRL 写 CCLK_SRESET | ACLK_SRESET（厂商头 bit4、bit3），完成位是 RO_SRST[5:0]
  //    有一位为 1（厂商 rga3_soft_reset 的判法），读上限 1000 次（RGA_RESET_TIMEOUT）。RO_SRST 的取值按"未定"的各种情形
  //    各输入一遍：复位值 0、单一位、全部六位、只有保留位
  Check(RKG_VID_RGA3_SRST_REQ == ((1u << 4) | (1u << 3)) && RKG_VID_RGA3_SRST_REL == 0u &&
        RKG_VID_RGA3_SRST_DONE == 0x3Fu && RKG_VID_RGA3_SRST_POLLS == 1000u,
        "rga3 soft reset: SYS_CTRL 0x18 to request, 0 to release, RO_SRST[5:0] done, 1000 reads");
  Check(RkgVidRga3SoftRstDone(0u) == 0u && RkgVidRga3SoftRstDone(0x01u) == 1u && RkgVidRga3SoftRstDone(0x20u) == 1u &&
        RkgVidRga3SoftRstDone(0x3Fu) == 1u && RkgVidRga3SoftRstDone(0xFFFFFFC0u) == 0u &&
        RkgVidRga3SoftRstDone(0xFFFFFFFFu) == 1u,
        "rga3 soft reset done: any of RO_SRST[5:0] set (reset value 0 and reserved bits alone are not done)");
  Check((RKG_VID_RGA3_SRST_REQ & RKG_VID_RGA3_JOB_START) == 0u && (RKG_VID_RGA3_JOB_SYS_CTRL & 0x2u) == 0u,
        "rga3 soft reset request does not carry the start bit; the next job writes SYS_CTRL 0x804 again (slave mode)");

  // 1. 开关 VideoRga 的换算（RkgVidSwitchPlan 同一份纯函数；值名 VideoRga 在描述的 SwName，核对交给验收）
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoRga absent (default): both cores stay off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoRga = 1: power the cores VideoRgaCores selects after the VEPU121 chain");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoRga = 2: write 0 back and flush first, then power the selected cores once");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoRga = 0xffffffff (unspecified) is treated as 0, both cores stay off");

  // 2. 前置条件（模拟自己判，不读驱动）：路数 24、本核窗口未映射两种各不写任何寄存器、阶段为"跳过"；
  //    混合调度下 HwSch = 1 不再跳过（与驱动 video_rga3_hw.c 同口径）
  VidRga3SimInit(&Sim, &Wb);
  Base = Sim.NWr;
  VdpuRefs = 0u;
  Stage = 0u;
  (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_JPEGE, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
  Check(Stage == VID_RGA3C_SKIP && Running == 0u && Sim.NWr == Base && VdpuRefs == 0u && Sim.Delay1 == 0u && Sim.Delay20 == 0u,
        "simulated chain: 24 video interrupt lines (no rga3 pair), the chain does not run and writes nothing");
  Base = Sim.NWr;
  (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 0u, 0u, &Fw, &Running, &Stage, NULL);
  Check(Stage == VID_RGA3C_SKIP && Running == 0u && Sim.NWr == Base,
        "simulated chain: the core window is not mapped, the chain does not run and writes nothing");
  VidRga3SimInit(&Sim, &Wb);
  VdpuRefs = 0u;
  (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 1u, 1u, 0u, &Fw, &Running, &Stage, NULL);
  Check(Stage != VID_RGA3C_SKIP,
        "simulated chain: HwSch = 1 no longer skips the rga3 power-on chain (stage %u)", Stage);

  // 3. [board] 核 0 的链（Windows 运行中 → 公共段单独上电 → 核 0 的上电表、通路核对、强制复位与打开分页、中断打开）：
  //    这是模拟的调用次序（主机侧不执行 video_rga3_hw.c）：公共段的 10 笔在核 0 的上电表之前；最后一笔是 INT_EN；
  //    "在运行"为 1。驱动里的真实次序由静态代码核对与开发板判据第 3 步覆盖
  {
    memset(&Wb, 0, sizeof(Wb));
    Wb.Valid = 1u;
    Wb.Req = 0x00000000u;
    Wb.Ack = 0x00000FFEu;
    Wb.Idle = 0x00000FFEu;
    Wb.Pwr = 0x0000FFF8u;
    Wb.Pwr1 = 0x00000000u;
    Wb.Chain = 0xFF0007FFu;
    Wb.MemStatus = 0x00FFF800u;
    Wb.Repair = 0xFFFF8003u;
    Wb.Sel98 = 0x00000021u;
    Wb.Sel100 = 0x00002121u;
    Wb.Sel174 = 0x00004221u;
    Wb.GpllCon0 = 0x000000C6u;
    Wb.GpllCon1 = 0x00000042u;
    Wb.GpllCon2 = 0xFFFF0000u;
    Wb.ModeCon0 = 0x00000544u;
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[0][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    Base = Sim.NWr;
    VdpuRefs = 0u;
    Stage = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
    Check(Stage == 0u && Running == 1u && Fw == 0u && VdpuRefs == VID_RGA3C_REF(VID_RGA3_UNIT0),
          "[board] simulated core 0 chain: stage 0, running 1, the full table, the common segment reference taken");
    Check(VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu) &&
          VidWrIs(&Sim, Base + 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x1C001C00u),
          "simulated core 0 chain, the write order of this test: the common segment table first (10 writes, gate45 "
          "0x01bf01bf), then core 0's own gates (gate45 0x1c001c00)");
    Check(Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu && (Sim.Cru[RKG_VID_CRU_RST45 / 4u] & 0x1C00u) == 0u &&
          (Sim.Rga3[0][(RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
          Sim.Rga3[0][RKG_VID_RGA3_INT_EN / 4u] == RKG_VID_RGA3_INT_ALL &&
          Sim.NWr >= 3u && VidWrIs(&Sim, Sim.NWr - 3u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_CLR, RKG_VID_RGA3_INT_ALL) &&
          VidWrIs(&Sim, Sim.NWr - 2u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_EN, RKG_VID_RGA3_INT_ALL) &&
          VidWrIs(&Sim, Sim.NWr - 1u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_INT_MASK,
                  RKG_VID_IRQ_MASK_ON),
          "[board] simulated core 0 chain ends with int_clr then int_en 0x3f3fceef after the paging group is opened, "
          "then the iommu int_mask 0xf1c <- 3; gate45 0x01bf. The host does not run video_rga3_hw.c: the real order "
          "comes from the static code check and the board criteria step 3");
  }

  // 4. 模拟核 0 的第 9 步失败：上电表的回退是整张核 0 下电表（3 笔），收尾再放公共段（公共段的下电表执行一次）
  {
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[0][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    Base = Sim.NWr;
    VdpuRefs = 0u;
    VdpuOff = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 9u, &Fw, &Running, &Stage, &VdpuOff);
    Check(Stage == 3u && Running == 0u && VdpuRefs == 0u && VdpuOff == 1u,
          "simulated core 0 fails at its step 9 (the core clock gate): stage 3, not running, the common segment "
          "released once");
    K = 0u;
    {
      uint32_t N;
      for (N = Base + 15u; N < Sim.NWr; N++) {
        if (VidWrIs(&Sim, N, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x0C000000u)) {
          K++;
        }
      }
    }
    Check(K == 1u && VidWrIs(&Sim, Base + 16u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x08000800u) &&
          (Sim.Cru[RKG_VID_CRU_GATE45 / 4u] & 0x1C00u) == 0x1C00u &&
          (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_RGA3_PD30_PWR) != 0u,
          "the simulated rollback runs core 0's whole power-off table once (gate45 0x0c000000, pwr 0x08000800) before"
          " the common segment is released (k %u base16 %08x %08x, gate45 %08x, pwr %08x)", K,
          (Sim.NWr > Base + 16u) ? Sim.J[Base + 16u].Space : 0u, (Sim.NWr > Base + 16u) ? Sim.J[Base + 16u].Val : 0u,
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u], Sim.Pmu[RKG_VID_PMU_PWR / 4u]);
  }

  // 5. [board] 核 1 的链（Windows 状态，模拟的调用次序）：选固件已上电表、不取公共段；最后一笔是 INT_EN
  {
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[1][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    Base = Sim.NWr;
    VdpuRefs = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 1u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
    Check(Stage == 0u && Running == 1u && Fw == 1u && VdpuRefs == 0u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0u,
          "[board] simulated core 1 chain from the windows state: firmware-on table, no common segment, gate44 "
          "untouched");
    Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00730073u) &&
          VidWrIs(&Sim, Base + 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x10000000u) &&
          VidWrIs(&Sim, Base + 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00400000u) &&
          VidWrIs(&Sim, Sim.NWr - 2u, RKG_VID_SP_RGA3_1, RKG_VID_RGA3_INT_EN, RKG_VID_RGA3_INT_ALL) &&
          VidWrIs(&Sim, Sim.NWr - 1u, RKG_VID_SP_RGA3_1, RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_INT_MASK,
                  RKG_VID_IRQ_MASK_ON),
          "the simulated core 1 firmware-on table (gate76 close, release the idle request, open the core clock) "
          "then the interrupts and the iommu int_mask 0xf1c <- 3");
  }

  // 6. 下电链的模拟：这份模拟先清"在运行"再写窗口；核 0 的下电表在关闭分页之后，最后放公共段（公共段的下电表
  //    执行一次）。驱动里的真实次序由静态代码核对与开发板判据第 3 步覆盖
  {
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[0][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    VdpuRefs = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
    Base = Sim.NWr;
    VdpuOff = 0u;
    Plan = VidRga3DownSim(&Sim, &VdpuRefs, 0u, &Running, 0u, 0u, 0u);
    // 下电的模拟先写 INT_EN ← 0；用写日志核对第一笔确实是关中断（标志的清零发生在它之前，见上面的函数头），
    //    三个标记的次序是停复位工作项在最前、单元复位与还扣留都在标记位（空闲时后两个不出现）
    Check(Plan == RKG_VID_DOWN_IDLE && Running == 0u && VdpuRefs == 0u &&
          Sim.J[Base + 0u].Space == VID_RGA3_SIM_RST_DONE &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_EN, 0u) &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x1DBFu &&
          (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_RGA3_PD30_PWR) != 0u,
          "the simulated down chain stops the reset work item first (mark before the first write), clears the flag, "
          "disables the interrupt, closes the paging, releases the hold, powers off and releases the common segment "
          "(gate45 0x1dbf, pd_rga30 off; no unit reset in the idle case). The host does not run video_rga3_hw.c: the"
          " real order comes from the static code check and the board criteria step 3");
    // 核 1 的下电：无公共段，最后 PWR1 低半为 1、GATE76 0x73
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[1][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    VdpuRefs = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 1u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
    Base = Sim.NWr;
    (void)VidRga3DownSim(&Sim, &VdpuRefs, 1u, &Running, 0u, 0u, 0u);
    Check(Running == 0u && VdpuRefs == 0u && Sim.Cru[RKG_VID_CRU_GATE76 / 4u] == 0x0073u &&
          (Sim.Pmu[RKG_VID_PMU_PWR1 / 4u] & 0xFFFFu) == 0x0001u,
          "[board] simulated core 1 down chain: gate76 0x0073, pd_rga31 off, no common segment");
  }

  // 6a. 停单元一段的四种输入（照 VidVdec1DownSim 的写法）：队首未启动且没有扣留（不复位）；队首已启动（复位标记在
  //     关中断之后、关闭分页之前）；有扣留（同样复位）；复位失败（只有标记，没有关闭分页与下电表的写，分页仍开、
  //     pd_rga30 仍上电）。核 0 的上电链照第 3 例重新跑到链成功
  {
    uint32_t Case;
    uint32_t IdleWrites;

    // 空闲的下电链（第 6 例核 0 那一份）作对照：数一下它的日志条数
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[0][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    VdpuRefs = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
    Base = Sim.NWr;
    (void)VidRga3DownSim(&Sim, &VdpuRefs, 0u, &Running, 0u, 0u, 0u);
    IdleWrites = Sim.NWr - Base;
    for (Case = 0u; Case < 2u; Case++) {
      VidRga3SimInit(&Sim, &Wb);
      Sim.CruEn = 1u;
      Sim.Rga3[0][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
      VdpuRefs = 0u;
      (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
      Base = Sim.NWr;
      Plan = VidRga3DownSim(&Sim, &VdpuRefs, 0u, &Running, (Case == 0u) ? 1u : 0u, (Case == 0u) ? 0u : 1u, 0u);
      Check(Plan == RKG_VID_DOWN_RESET && Running == 0u && VdpuRefs == 0u && Sim.NWr - Base == IdleWrites + 1u,
            "%s: the stop segment runs the unit reset once (plan %u), %u more journal entries than the idle down chain",
            (Case == 0u) ? "running head purged, nothing held" : "head not started, a held shadow table", Plan,
            Sim.NWr - Base - IdleWrites);
      /* 写序：停复位工作项的标记在最前、关中断一笔（INT_EN ← 0）在它之后，单元复位的标记在关中断之后、
         关闭分页的第一笔之前，还扣留的标记在关闭分页的最后一笔之后、下电表的第一笔之前 */
      Check(Sim.J[Base + 0u].Space == VID_RGA3_SIM_RST_DONE &&
            VidWrIs(&Sim, Base + 1u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_EN, 0u),
            "case %u: the rst-done mark sits first and the irq-off write follows it", Case);
      K = 0u;
      for (I = 0u; I < Sim.NWr; I++) {
        if (Sim.J[I].Space == VID_RGA3_SIM_UNIT_RESET) {
          K = I;                           // 单元复位标记的下标
        }
      }
      Check(K != 0u && Sim.J[K].Space == VID_RGA3_SIM_UNIT_RESET && K > Base + 1u && K < Base + IdleWrites + 1u,
            "case %u: the unit-reset mark sits after the irq-off write", Case);
      {
        uint32_t Rel = 0u;
        uint32_t Fst = 0u;

        for (I = 0u; I < Sim.NWr; I++) {
          if (Sim.J[I].Space == VID_RGA3_SIM_SHAD_REL) {
            Rel = I;
          }
        }
        for (I = K + 1u; I < Sim.NWr; I++) {
          if (Sim.J[I].Space < 0xE0u) {
            Fst = I;                       // 单元复位之后的下一笔寄存器写（关闭分页的第一笔）
            break;
          }
        }
        Check(Rel != 0u && Fst != 0u && Rel > Fst,
              "case %u: the hold-release mark sits after the paging close and before the power-off table", Case);
      }
    }
    // 复位失败（队首已启动）：只有停复位工作项的标记、关中断两笔与单元复位标记，没有关闭分页与下电表的写，
    //    分页仍开、pd_rga30 仍上电，返回 RKG_VID_DOWN_FAIL
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[0][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    VdpuRefs = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
    Base = Sim.NWr;
    Plan = VidRga3DownSim(&Sim, &VdpuRefs, 0u, &Running, 1u, 0u, 1u);
    Check(Plan == RKG_VID_DOWN_FAIL && Running == 0u && Sim.NWr - Base == 3u &&
          Sim.J[Base + 0u].Space == VID_RGA3_SIM_RST_DONE &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_EN, 0u) &&
          Sim.J[Base + 2u].Space == VID_RGA3_SIM_UNIT_RESET,
          "running head purged and the unit reset fails: only the rst-done mark, the irq-off write and the "
          "reset mark; no paging-off and no power-off write; plan %u, journal %u", Plan, Sim.NWr - Base);
    /* PMU PWR 的 PD_RGA30 位是"下电请求"：1 = 已请求断电。上电链把它清成 0（本核供电），复位失败的下电链没有
       执行下电表，这一位仍是 0 —— 与 VID-PLAT-PWR 用例里"下电表执行之后该位为 1"同一 polarity */
    Check((Sim.Rga3[0][(RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] & RKG_VID_MMU_ST_PAGING) != 0u &&
          (Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_RGA3_PD30_PWR) == 0u,
          "after the failed unit reset: the paging group keeps its paging bit (status 0x%08x) and pd_rga30 keeps its "
          "power (the power-down request bit stays 0, pwr 0x%08x)",
          Sim.Rga3[0][(RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_STATUS) / 4u], Sim.Pmu[RKG_VID_PMU_PWR / 4u]);
  }

  // 7. ISR 的模拟：INT_RAW = 1，IOMMU 的 INT_STATUS 为 0 → 认领、存值、INT_CLR ← 0x3F3FCEEF
  Pend = 0u;
  PendMmu = 0u;
  Status0 = 0u;
  Iova = 0u;
  Claim = 0u;
  Isr = 0u;
  Order = 0u;
  VidRga3SimInit(&Sim, &Wb);
  Sim.Rga3[0][RKG_VID_RGA3_INT_RAW / 4u] = 0x00000001u;
  Sim.Rga3[0][RKG_VID_RGA3_STATUS0 / 4u] = 0x12345678u;
  Check(VidRga3IsrSim(&Sim, 0u, 1u, &Pend, &PendMmu, &Status0, &Iova, &Claim, &Isr, &Order) == 1u &&
        Pend == 1u && Status0 == 0x12345678u && Claim == 1u && Isr == 1u &&
        Sim.Rga3[0][RKG_VID_RGA3_INT_CLR / 4u] == 0x3F3FCEEFu,
        "simulated isr: INT_RAW 1 is claimed, status0 and the raw value are stored, INT_CLR <- 0x3f3fceef");
  // 8. ISR 的模拟：INT_RAW = 2，IOMMU 的 INT_STATUS 有页错误 → 认领；故障地址先于 INT_RAW 的读是这份模拟自己的次序
  Pend = 0u;
  PendMmu = 0u;
  Iova = 0u;
  Claim = 0u;
  Isr = 0u;
  Order = 0u;
  VidRga3SimInit(&Sim, &Wb);
  Sim.Rga3[0][RKG_VID_RGA3_INT_RAW / 4u] = 0x00000002u;
  Sim.Rga3[0][(RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_INT_STATUS) / 4u] = RKG_VID_MMU_INT_PAGE;
  Sim.Rga3[0][(RKG_VID_RGA3_MMU_BASE + RKG_VID_MMU_PAGE_FAULT) / 4u] = 0x12345000u;
  Check(VidRga3IsrSim(&Sim, 0u, 1u, &Pend, &PendMmu, &Status0, &Iova, &Claim, &Isr, &Order) == 1u &&
        PendMmu == RKG_VID_MMU_INT_PAGE && Iova == 0x12345000u && Order == 0x3u && Claim == 1u,
        "simulated isr: the iommu page fault and INT_RAW bit1 are claimed; in this test's call order the fault "
        "address is read before INT_RAW (order 0x3). The host does not run video_rga3_hw.c: the real order comes "
        "from the static code check and the board criteria step 4");
  // 9. ISR 的模拟：INT_RAW = 0x2010（bit4 与 bit13 都不在认领掩码里）、IOMMU 为 0 → 不认领、不写 INT_CLR
  Pend = 0u;
  PendMmu = 0u;
  Claim = 0u;
  Isr = 0u;
  Order = 0u;
  VidRga3SimInit(&Sim, &Wb);
  Sim.Rga3[0][RKG_VID_RGA3_INT_RAW / 4u] = 0x00002010u;
  Check(VidRga3IsrSim(&Sim, 0u, 1u, &Pend, &PendMmu, &Status0, &Iova, &Claim, &Isr, &Order) == 0u &&
        Pend == 0u && Claim == 0u && Sim.Rga3[0][RKG_VID_RGA3_INT_CLR / 4u] == 0u,
        "simulated isr: INT_RAW 0x2010 (bits 4 and 13 are outside the mask) is not claimed and INT_CLR is not written");
  // 10. ISR 的模拟："在运行"为 0 → 不读窗口、不认领（窗口里留着 INT_RAW 也不清）
  Pend = 0u;
  Claim = 0u;
  Isr = 0u;
  Order = 0u;
  VidRga3SimInit(&Sim, &Wb);
  Sim.Rga3[1][RKG_VID_RGA3_INT_RAW / 4u] = 0x00000001u;
  Check(VidRga3IsrSim(&Sim, 1u, 0u, &Pend, &PendMmu, &Status0, &Iova, &Claim, &Isr, &Order) == 0u &&
        Pend == 0u && Sim.Rga3[1][RKG_VID_RGA3_INT_CLR / 4u] == 0u,
        "simulated isr: the core is not running, the window is not read and nothing is claimed");

  // 11. 复位入口的模拟：清"在运行" → CRU 复位表（6 笔与 3 次 1 µs）→ 关闭分页 → 强制复位并打开 → 中断打开 → 置
  //     "在运行"。CRU 复位在关闭分页之前、中断打开在最后，都是这份模拟自己的次序；真实次序由静态代码核对与开发板
  //     判据第 3、4 步覆盖
  {
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    Sim.Rga3[0][RKG_VID_RGA3_VERSION / 4u] = 0x30076831u;
    VdpuRefs = 0u;
    (void)VidRga3UpSim(&Sim, &VdpuRefs, 0u, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Fw, &Running, &Stage, NULL);
    Base = Sim.NWr;
    Sim.Delay1 = 0u;
    (void)VidRga3ResetSim(&Sim, 0u, &Running);
    Check(Running == 1u && Sim.Delay1 == 3u &&
          VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x10001000u) &&
          VidWrIs(&Sim, Base + 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x04000000u) &&
          Sim.Rga3[0][RKG_VID_RGA3_INT_EN / 4u] == RKG_VID_RGA3_INT_ALL &&
          VidWrIs(&Sim, Sim.NWr - 1u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_EN, RKG_VID_RGA3_INT_ALL),
          "simulated reset entry: the flag drops first, the cru reset table runs (6 writes, 3 x 1 us) before the "
          "paging close and the force-reset open, and the interrupts are reopened at the end. The host does not run "
          "video_rga3_hw.c: the real order comes from the static code check and the board criteria steps 3 and 4");
  }

  // 12. 描述的 ChainUp / ChainDown 要接的两条链与两个开关（描述对象在 driver/video_rga3_hw.c，核对交给验收）
  Check(RkgVidRga3CanPowerOn(&Wb, 1u, &Fw, &Chk) == 1u && Fw == 1u,
        "[board] the windows state selects the firmware-on table for core 1");
}

// VID-PLAT-PWR iep2 chain（IEP2 的上电链、下电链、ISR 分支与复位入口）：开关 Parameters\VideoIep 的换算（RkgVidSwitchPlan
//   同一份纯函数）、上电链的前置条件（硬件调度、资源表的视频中断路数、窗口）、公共段与低速段引用为 0 的起点的上电链与
//   下电链次序、上电表失败后的反序回退、一路两源的 ISR 分支与复位入口。链体在 driver\video_iep2_hw.c 的
//   RkgVidIep2ChainUp / RkgVidIep2ChainDown（整设备下电入口 RkgVidIep2LifeDown 转调它） / RkgVidIep2Isr /
//   RkgVidIep2Reset，主机单测不含那个 .c，因此下面的模拟按链的
//   次序调同一组纯函数、步骤表与执行器；链体改变次序时下面的写数与写序断言会点名。起点取 platform.md 的"Windows 运行
//   中"读数（VidSnapWinRunning，PD_VDPU 断电、公共段的上电表由本链自己执行）；空页目录地址取设想值（IEP2 还没有在开发
//   板上跑过作业），版本号取手册的复位值 0x20000000。
// =====================================================================================================================

#define VID_IEP2C_DTE   0x00100000u   // 设想值：4 KiB 对齐的设备级空页目录地址
#define VID_IEP2C_BIT   0x2000u       // 掩码里 IEP2 的位（单元号 13，video.h 的 RKG_VID_UNIT_IEP2）
#define VID_IEP2C_UNIT  13u           // IEP2 的电源单元号（主机单测不包含 video.h）
#define VID_IEP2C_SKIP  0xF0u         // 前置条件不满足（中断路数、HwSch、窗口）时链整条不执行
#define VID_IEP2C_VER   0x20000000u   // 手册的复位值：[31:28] 是主版本 2
// 上电链模拟的失败注入点（只用来选在哪一步注入，不是驱动里的阶段号）
#define VID_IEP2C_PWRCHK  1u          // 公共段之后 GATE_CON(44) 的 bit2 被置起（"能否上电"拒绝）
#define VID_IEP2C_ACCCHK  2u          // 上电表之后 SOFTRST_CON(45) 的 bit4 被拉起（"能否访问"拒绝）
#define VID_IEP2C_PATH    3u          // 版本号换成 1.x（通路核对拒绝）
#define VID_IEP2C_UPSTEP3 4u          // 上电表第 3 步的读回核对失败（回退执行整张下电表）
#define VID_IEP2C_MASK    5u          // 链尾一组 INT_MASK 的屏蔽写入读回不符（写成 2，读回不是 3）
#define VID_IEP2C_MASK0   6u          // 同上，回退里把屏蔽写回 0 也读回不符（写成 1）："在运行"留到关闭分页之后
// 链里复位设施的标记（写日志里的 Space 值，不写寄存器）：RkgVidRstInit 在置"在运行"之后、中断打开表之前；
//   RkgVidRstDone 在下电链的最前；RkgVidEngPowerDownStop 的单元复位在停单元一段里；RkgVidShadReleaseHeldEng 在
//   关闭分页之后、下电表之前
#define VID_IEP2C_RST_INIT   0xE4u
#define VID_IEP2C_RST_DONE   0xE5u
#define VID_IEP2C_STOP_RESET 0xE6u
#define VID_IEP2C_SHAD_REL   0xE7u
// 上电链回退时"在运行"留到关闭分页之后才清（屏蔽写回 0 失败的那一支）：清标志的那一刻记一笔标记
#define VID_IEP2C_RUN_CLR    0xE8u

static void
VidIep2SimMark (VID_SIM *S, uint32_t Mark)
{
  if (S->NWr < VID_SIM_JOURNAL) {
    S->J[S->NWr].Space = (uint8_t)Mark;
    S->J[S->NWr].Off = 0u;
    S->J[S->NWr].Val = 0u;
  }
  S->NWr++;
}

// IEP2 上电链的模拟执行（RkgVidIep2ChainUp 的次序）。VdpuRefs / LowRefs 是两段的引用掩码（调用者给起点，函数按链路更新）。
//   前置条件按 IrqLines（资源表的视频中断路数）、HwSch（硬件调度是否生效）、HaveWin（窗口是否已映射）判；不满足时整条
//   不执行、一笔寄存器都不写。失败时按实际的收尾反序：屏蔽写回 0（链尾的屏蔽写入失败过时）→ 关中断（中断打开表或
//   屏蔽写入失败过时）→ 清标志（屏蔽写回 0 也失败时留到关闭分页之后）→ 关闭已打开的分页 → 下电表 → 放低速段 →
//   放公共段
static void
VidIep2ChainSimLines (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t IrqLines, uint32_t HwSch,
                      uint32_t HaveWin, uint32_t FailAt, uint32_t *Stage, RKG_VID_CHK *Chk, uint32_t *Running)
{
  RKG_VID_SEQ_FAIL     Fail;
  RKG_VID_SEQ_FAIL     Roll;
  RKG_VID_SNAP         Vd;
  RKG_VID_IEP2_SNAP    V;
  RKG_VID_MMU_RUN      Mmu;
  RKG_VID_VDPU_LOW_RUN Low;
  uint32_t             Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t             PowerUp;
  uint32_t             PowerDown;
  uint32_t             K;
  int                  PowOn = 0;
  int                  MmuOpen = 0;
  int                  LowHeld = 0;
  int                  KeepRun = 0;

  *Stage = 0u;
  *Running = 0u;
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  (void)HwSch;
  // 0：前置条件（路数、窗口两项都不写寄存器；混合调度下 HwSch 不再跳过 IEP2 上电）
  if (IrqLines < RKG_VID_IRQ_RES_IEP2 || HaveWin == 0u) {
    *Stage = VID_IEP2C_SKIP;
    return;
  }
  // 1：取公共段（掩码为 0 时先做判定、再执行公共段的上电表；已有使用者时只置位，不产生写）
  *VdpuRefs = RkgVidVdpuGetPlan(*VdpuRefs, VID_IEP2C_UNIT, &PowerUp);
  if (PowerUp != 0u) {
    VidSimSnap(S, &Vd);
    if (RkgVidCanPowerOn(&Vd, Chk) == 0u) {
      *Stage = 1u;
      return;
    }
    if (RkgVidVdpuSeqPowerOn(&VidSimCb, S, &Fail, &Roll) != RKG_VID_SEQ_DONE) {
      *Stage = 1u;
      return;
    }
  }
  // 2：重读快照做"能否为 IEP2 上电"判定（注入时先把 GATE_CON(44) 的 bit2 置起）
  if (FailAt == VID_IEP2C_PWRCHK) {
    S->Cru[RKG_VID_CRU_GATE44 / 4u] |= 0x00000004u;
  }
  VidIep2Snap(S, &V);
  if (RkgVidIep2CanPowerOn(&V, Chk) == 0u) {
    *Stage = 2u;
    goto Unwind;                        // 放公共段（掩码清位，不产生写）
  }
  // 3：取低速段（掩码由 0 变非 0 时执行上电表，打开 GATE_CON(44) 的 bit1、5）
  if (RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, VID_IEP2C_BIT, 1u, &Low) != 1u) {
    *Stage = 3u;
    goto Unwind;
  }
  *LowRefs = Low.Mask;
  LowHeld = 1;
  // 4：IEP2 的上电表（注入第 3 步：写 GATE45 打开三个门控的那一笔按写使能翻转 bit6，读回核对失败）
  if (FailAt == VID_IEP2C_UPSTEP3) {
    S->CorruptWr = S->NWr + 3u;
    S->CorruptXor = 0x00000040u;
  }
  K = RkgVidIep2SeqPowerOn(&VidSimCbCru, S, &Fail, &Roll);
  if (K != RKG_VID_SEQ_DONE) {
    // 上电表失败：FAILED 表示回退（整张下电表）完成，BROKEN 表示回退也失败
    *Stage = (K == RKG_VID_SEQ_BROKEN) ? 5u : 4u;
    S->CorruptWr = 0u;
    S->CorruptXor = 0u;
    goto Unwind;
  }
  PowOn = 1;
  S->CorruptWr = 0u;
  S->CorruptXor = 0u;
  // 5：重读快照做"能否访问 IEP2"判定（注入时先把 SOFTRST_CON(45) 的 bit4 拉起来）
  if (FailAt == VID_IEP2C_ACCCHK) {
    S->Cru[RKG_VID_IEP2_RST45 / 4u] |= 0x00000010u;
  }
  VidIep2Snap(S, &V);
  if (RkgVidIep2CanAccess(&V, Chk) == 0u) {
    *Stage = 6u;
    S->Cru[RKG_VID_IEP2_RST45 / 4u] &= ~0x00000010u;   // 复原注入：收尾的关闭分页与下电表不受它影响
    goto Unwind;
  }
  // 6：通路核对（读 0x054；注入时换成 1.x 的版本号）
  if (FailAt == VID_IEP2C_PATH) {
    S->Iep[RKG_VID_IEP2_VERSION / 4u] = 0x10000000u;
  }
  if (RkgVidIep2IdOk(S->Iep[RKG_VID_IEP2_VERSION / 4u]) == 0u) {
    *Stage = 7u;
    goto Unwind;
  }
  // 7：设备级空页目录（与 vdec0、编码核、VDPU121、rkjpegd、VEPU121、RGA3 共用一张）→ 强制复位并打开一组分页。
  //    驱动不先关闭已打开的分页：强制复位把整组寄存器清掉（第 10～13 子步），打开表的第 1～3 步按"分页没开"走
  memset(&Mmu, 0, sizeof(Mmu));
  if (RkgVidMmuOnRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, VID_IEP2C_DTE, &Mmu) != RKG_VID_MMU_OK) {
    *Stage = 8u;
    goto Unwind;
  }
  MmuOpen = 1;
  // 8、9：置"在运行"（第 9 步建本引擎的超时定时器与复位工作项，记一笔标记），再中断打开表（先清 INT_CLR，再打开
  //    INT_EN）。链尾的次序与 video_rga3_hw.c、video_v121_hw.c 相同：标志在打开使能与屏蔽之前
  *Running = 1u;
  VidIep2SimMark(S, VID_IEP2C_RST_INIT);
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  memset(&Fail, 0, sizeof(Fail));
  if (RkgVidSeqRun(RkgVidIep2SeqIrqOn, RKG_VID_IEP2_IRQ_ON_COUNT, &VidSimCbCru, S, Rec, &Fail) == 0u) {
    *Stage = 10u;
    goto Unwind;
  }
  // 10：一组 INT_MASK ← 页错误与总线错两位，写后读回核对（驱动的 vidIep2EngIrqMask：一笔写、一笔读；注入时这一笔
  //    按 bit0 翻转）
  if (FailAt == VID_IEP2C_MASK || FailAt == VID_IEP2C_MASK0) {
    S->CorruptWr = S->NWr + 1u;
    S->CorruptXor = 0x00000001u;
  }
  VidSimWr(S, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON);
  S->CorruptWr = 0u;
  S->CorruptXor = 0u;
  if (VidSimRd(S, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) != RKG_VID_IRQ_MASK_ON) {
    *Stage = 11u;
    goto Unwind;
  }
  return;

Unwind:
  if (*Stage == 11u) {
    // 屏蔽写回 0，写后读回核对（注入 VID_IEP2C_MASK0 时这一笔按 bit0 翻转、读回 1）；不符时标志留到关闭分页之后
    if (FailAt == VID_IEP2C_MASK0) {
      S->CorruptWr = S->NWr + 1u;
      S->CorruptXor = 0x00000001u;
    }
    VidSimWr(S, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF);
    S->CorruptWr = 0u;
    S->CorruptXor = 0u;
    if (VidSimRd(S, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) != RKG_VID_IRQ_MASK_OFF) {
      KeepRun = 1;
    }
  }
  if (*Stage == 10u || *Stage == 11u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidSeqRun(RkgVidIep2SeqIrqOff, RKG_VID_IEP2_IRQ_OFF_COUNT, &VidSimCbCru, S, Rec, &Fail);
  }
  if (KeepRun == 0) {
    *Running = 0u;
  }
  if (MmuOpen != 0) {
    memset(&Mmu, 0, sizeof(Mmu));
    (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, &Mmu);
  }
  if (KeepRun != 0) {
    // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志（记一笔标记，用例按它的位置核对次序）
    VidIep2SimMark(S, VID_IEP2C_RUN_CLR);
    *Running = 0u;
  }
  if (PowOn != 0) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidIep2SeqPowerOff(&VidSimCbCru, S, &Fail);
  }
  if (LowHeld != 0) {
    memset(&Low, 0, sizeof(Low));
    (void)RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, VID_IEP2C_BIT, 0u, &Low);
    *LowRefs = Low.Mask;
  }
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, VID_IEP2C_UNIT, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
}

// IEP2 下电链的模拟执行（RkgVidIep2LifeDown 的次序）：停超时定时器与复位工作项（RkgVidRstDone，记一笔标记，在
//   "在运行"的判断之前）→ 清"在运行" → 关中断 → 停单元（RkgVidDownStopPlan 定计划：DroppedBusy 模拟"清队列清掉了
//   已启动的队首"，Held 模拟"本引擎还有扣留"；计划为复位时记一笔"单元复位"标记，ResetFails 为 1 模拟复位失败，回
//   RKG_VID_DOWN_FAIL 并停在这里）→ 关闭一组分页 → 还扣留（记一笔标记）→ 下电表 → 放低速段 → 放公共段。主机侧不执行
//   video_iep2_hw.c：这个先后是本模拟自己写的，真实次序由静态代码核对与开发板判据覆盖。返回停单元一段的结果
static uint32_t
VidIep2DownSim (VID_SIM *S, uint32_t *VdpuRefs, uint32_t *LowRefs, uint32_t *Running, uint32_t DroppedBusy,
                uint32_t Held, uint32_t ResetFails)
{
  RKG_VID_SEQ_FAIL     Fail;
  RKG_VID_MMU_RUN      Mmu;
  RKG_VID_VDPU_LOW_RUN Low;
  uint32_t             Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t             PowerDown;
  uint32_t             Plan;

  VidIep2SimMark(S, VID_IEP2C_RST_DONE);   // 停复位工作项（RkgVidRstDone，"在运行"的判断之前）
  if (*Running == 0u) {
    return RKG_VID_DOWN_IDLE;
  }
  *Running = 0u;                        // 先清标志，之后才有窗口写
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidSeqRun(RkgVidIep2SeqIrqOff, RKG_VID_IEP2_IRQ_OFF_COUNT, &VidSimCbCru, S, Rec, &Fail);
  Plan = RkgVidDownStopPlan(DroppedBusy, Held);
  if (Plan == RKG_VID_DOWN_RESET) {
    VidIep2SimMark(S, VID_IEP2C_STOP_RESET);
    if (ResetFails != 0u) {
      return RKG_VID_DOWN_FAIL;        // 复位失败：不关闭分页、不下电、两段引用留着
    }
  }
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, &Mmu);
  VidIep2SimMark(S, VID_IEP2C_SHAD_REL);   // 还扣留（关闭分页之后、下电表之前）
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidIep2SeqPowerOff(&VidSimCbCru, S, &Fail);
  memset(&Low, 0, sizeof(Low));
  (void)RkgVidVdpuLowRun(&VidSimCbCru, S, *LowRefs, VID_IEP2C_BIT, 0u, &Low);
  *LowRefs = Low.Mask;
  *VdpuRefs = RkgVidVdpuPutPlan(*VdpuRefs, VID_IEP2C_UNIT, &PowerDown);
  if (PowerDown != 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidVdpuSeqPowerOff(&VidSimCb, S, &Fail);
  }
  return RKG_VID_DOWN_IDLE;
}

// IEP2 复位入口的模拟执行（RkgVidIep2Reset 的次序）：记下进入时的"在运行"并清掉 → 软复位（等不到时 CRU 复位）→
//   关闭一组分页 → 强制复位并打开一组分页 → 中断打开表 → 把"在运行"恢复成进入时的值（下电链的停单元进入时为 0，
//   保持为 0）。SoftOk 填软复位的结果（1 = 完成）
static uint32_t
VidIep2ResetSim (VID_SIM *S, uint32_t *Running, uint32_t *SoftOk)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  Mmu;
  uint32_t         Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t         KeepRun = *Running;

  *Running = 0u;
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  memset(&Fail, 0, sizeof(Fail));
  *SoftOk = RkgVidIep2SeqSoftReset(&VidSimCbCru, S, &Fail);
  if (*SoftOk == 0u) {
    memset(&Fail, 0, sizeof(Fail));
    (void)RkgVidIep2SeqCruReset(&VidSimCbCru, S, &Fail);
  }
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOffRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, &Mmu);
  memset(&Mmu, 0, sizeof(Mmu));
  (void)RkgVidMmuOnRunBank(&VidSimCbCru, S, &RkgVidMmuBankIep2, VID_IEP2C_DTE, &Mmu);
  memset(&Fail, 0, sizeof(Fail));
  (void)RkgVidSeqRun(RkgVidIep2SeqIrqOn, RKG_VID_IEP2_IRQ_ON_COUNT, &VidSimCbCru, S, Rec, &Fail);
  *Running = KeepRun;
  return 0u;
}

// IEP2 的 ISR 模拟（RkgVidIep2Isr 的次序）："在运行"为假时不读窗口；为真时先处理一组 IOMMU，再读 INT_STS，
//   RkgVidIep2Claim 为真时存下原值、把读数写回 INT_CLR，RkgVidIep2Pend 为真时置待处理位。Order 在 INT_STS 的读
//   之前已处理过 IOMMU 时置 1。返回 1 = 认领了这一路
static uint32_t
VidIep2IsrSim (VID_SIM *S, uint32_t Running, uint32_t *Pend, uint32_t *PendMmu, uint32_t *IntSts, uint32_t *Iova,
               uint32_t *Status, uint32_t *Isr, uint32_t *Order)
{
  uint32_t Base = RKG_VID_IEP2_MMU_BASE + RKG_VID_IEP2_MMU_GROUP * 0x40u;
  uint32_t Ist;
  uint32_t St;
  uint32_t Mm = 0u;
  uint32_t H;

  *Order = 0u;
  if (Running == 0u) {
    return 0u;                        // 不读窗口
  }
  Ist = VidSimRd(S, RKG_VID_SP_IEP2, Base + RKG_VID_MMU_INT_STATUS);
  if (Ist != 0u) {
    *Iova = VidSimRd(S, RKG_VID_SP_IEP2, Base + RKG_VID_MMU_PAGE_FAULT);
    *Status = VidSimRd(S, RKG_VID_SP_IEP2, Base + RKG_VID_MMU_STATUS);
    if ((Ist & RKG_VID_MMU_INT_PAGE) != 0u) {
      for (H = 0u; H < RKG_VID_MMU_GROUPS; H++) {
        // 驱动的组基址表两项都指同一组（0x800）：两遍写同一个 0x81C，幂等
        VidSimWr(S, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u);
      }
      VidSimWr(S, RKG_VID_SP_IEP2, Base + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP);
    }
    VidSimWr(S, RKG_VID_SP_IEP2, Base + RKG_VID_MMU_INT_CLEAR, Ist);
    *PendMmu |= Ist;
    Mm = 1u;
    *Order = 0x1u;
  }
  St = VidSimRd(S, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_STS_REG);
  if (RkgVidIep2Claim(St) != 0u) {
    *IntSts = St;
    VidSimWr(S, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_CLR_REG, St);
    if (RkgVidIep2Pend(St) != 0u) {
      *Pend |= St;
    }
    Mm = 1u;
  }
  if (Mm != 0u) {
    (*Isr)++;
    return 1u;
  }
  return 0u;
}

void
TestVidIep2Chain (void)
{
  VID_SIM      Sim;
  VID_SNAP_IN  In;
  RKG_VID_SW   Sw;
  RKG_VID_CHK  Chk;
  uint32_t     Base;
  uint32_t     VdpuRefs;
  uint32_t     LowRefs;
  uint32_t     Running;
  uint32_t     Stage;
  uint32_t     Soft;
  uint32_t     Pend;
  uint32_t     PendMmu;
  uint32_t     IntSts;
  uint32_t     Iova;
  uint32_t     Status;
  uint32_t     Isr;
  uint32_t     Order;
  uint32_t     K;

  Section("VID-PLAT-PWR iep2 chain");

  // 1. 开关 VideoIep 的换算（RkgVidSwitchPlan 同一份纯函数；值名 VideoIep 在描述的 SwName，与描述的核对交给验收）
  Check(RkgVidSwitchPlan(0u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoIep absent (default): the iep2 unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 0u, 1u, 1u, &Sw) == RKG_VID_SW_R_OFF && Sw.On == 0u && Sw.WriteBack == 0u,
        "VideoIep = 0: the iep2 unit stays off, nothing is written back");
  Check(RkgVidSwitchPlan(1u, 1u, 1u, 1u, &Sw) == RKG_VID_SW_R_ON && Sw.On == 1u && Sw.WriteBack == 0u,
        "VideoIep = 1: power the iep2 unit after all other video units");
  Check(RkgVidSwitchPlan(1u, 2u, 1u, 1u, &Sw) == RKG_VID_SW_R_ONCE_ON && Sw.On == 1u && Sw.WriteBack == 1u,
        "VideoIep = 2: write 0 back and flush first, then power the iep2 unit once");
  Check(RkgVidSwitchPlan(1u, 0xFFFFFFFFu, 1u, 1u, &Sw) == RKG_VID_SW_R_BAD && Sw.On == 0u,
        "VideoIep = 0xffffffff (unspecified) is treated as 0, the iep2 unit stays off");

  // 2. 前置条件：资源表 26 路、窗口未映射两种各不写任何寄存器、阶段为"跳过"；混合调度下 HwSch = 1 不再跳过
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  Base = Sim.NWr;
  VdpuRefs = 0u;
  LowRefs = 0u;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_RGA3, 0u, 1u, 0u, &Stage, &Chk, &Running);
  Check(Stage == VID_IEP2C_SKIP && Running == 0u && Sim.NWr == Base && VdpuRefs == 0u && LowRefs == 0u,
        "26 video interrupt lines (no iep2 line): the chain does not run and writes nothing");
  Base = Sim.NWr;
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 0u, 0u, &Stage, &Chk, &Running);
  Check(Stage == VID_IEP2C_SKIP && Running == 0u && Sim.NWr == Base,
        "the iep2 window is not mapped: the chain does not run and writes nothing");
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 1u, 1u, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u,
        "HwSch = 1: mixed scheduling runs the iep2 power-on chain to completion (stage %u, running %u)", Stage, Running);

  // 3. 两段引用为 0 的链（Windows 读数）：公共段 10 笔 → 低速段 1 笔 → IEP2 上电表 4 笔 → 通路核对（只读）→ 强制复位
  //    并打开一组分页 7 笔 → 置"在运行" → 建定时器与复位工作项（标记，不写寄存器）→ 中断打开表 2 笔 → 一组 INT_MASK
  //    ← 3 一笔，共 25 笔寄存器写加一笔标记；"在运行"为 1，两段掩码各是 IEP2 的位
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, 0u, &Stage, &Chk, &Running);
  Check(Stage == 0u && Running == 1u && Sim.NWr - Base == 26u,
        "the standalone chain adds 25 register writes (10 common + 1 low + 4 iep2 + 7 paging + 2 irq + 1 iommu mask) "
        "and one rst-init mark, and leaves the unit running; stage %u, journal %u", Stage, Sim.NWr - Base);
  Check(VdpuRefs == VID_IEP2C_BIT && LowRefs == VID_IEP2C_BIT,
        "the standalone chain holds both segments alone; refs 0x%04x/0x%04x", VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAFFCAFu) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x01BF01BFu) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u),
        "the chain starts with the common segment's 10 writes, then the low-speed up (GATE_CON(44) bits 1, 5)");
  Check(VidWrIs(&Sim, Base + 11u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u) &&
        VidWrIs(&Sim, Base + 12u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99, 0x1F800100u) &&
        VidWrIs(&Sim, Base + 13u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700000u) &&
        VidWrIs(&Sim, Base + 14u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00700000u),
        "then the iep2 power-on table: close, core clock GPLL/3, open, release the three resets");
  Check(VidWrIs(&Sim, Base + 15u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR,
                RKG_VID_MMU_FR_DUMMY) &&
        VidWrIs(&Sim, Base + 16u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND,
                RKG_VID_MMU_CMD_FORCE_RST) &&
        VidWrIs(&Sim, Base + 17u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR, VID_IEP2C_DTE) &&
        VidWrIs(&Sim, Base + 18u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, Base + 21u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ON),
        "the paging group is force reset, then opened on the device level empty directory");
  Check(Sim.J[Base + 22u].Space == VID_IEP2C_RST_INIT &&
        VidWrIs(&Sim, Base + 23u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_CLR_REG, 0xFFFFFFFFu) &&
        VidWrIs(&Sim, Base + 24u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, RKG_VID_IEP2_INT_EN),
        "the flag goes up and the timeout timer and reset work item are established (one mark) before the last two "
        "writes, INT_CLR then INT_EN = 0x33 (the same tail order as video_rga3_hw.c and video_v121_hw.c)");
  // 开发板实测（上电链的日志）：打开分页写 0x81c <= 0x00000000，之后只有 0x024、0x020 两笔，没有写回屏蔽，一次页错误
  //   因此不产生中断。现在链尾多一笔 0x81c <= 0x00000003，在置"在运行"之后（与 rkjpegd、VDPU121、vdec1 的链尾同一次序）
  Check(VidWrIs(&Sim, Base + 25u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_ON) &&
        RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK == 0x81Cu && RKG_VID_IRQ_MASK_ON == 0x00000003u &&
        Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u] == RKG_VID_IRQ_MASK_ON,
        "the last write of the chain opens the page fault and bus error interrupts of the iommu group "
        "(0x81c <= 0x00000003, after the flag and INT_EN); INT_MASK reads 0x%08x",
        Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u]);
  Check(Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x018Fu &&
        Sim.Cru[RKG_VID_CRU_SEL99 / 4u] == 0x0101u &&
        Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] == RKG_VID_MMU_ST_PAGING &&
        Sim.Iep[RKG_VID_IEP2_INT_EN_REG / 4u] == RKG_VID_IEP2_INT_EN,
        "after the chain: GATE_CON(44) 0x%04x, GATE_CON(45) 0x%04x, CLKSEL_CON(99) 0x%04x, the group pages and "
        "INT_EN is 0x33", Sim.Cru[RKG_VID_CRU_GATE44 / 4u], Sim.Cru[RKG_VID_CRU_GATE45 / 4u],
        Sim.Cru[RKG_VID_CRU_SEL99 / 4u]);

  // 3b. 链尾的屏蔽写入读回不符（注入：那一笔 0x81c 按 bit0 翻转，写成 2、读回 2 不是 3）：阶段 11，回退先把屏蔽
  //    写回 0、再关 INT_EN，随后才关闭分页（第一笔是停顿命令）、下电表、放两段；"在运行"为 0，两段掩码回 0
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, VID_IEP2C_MASK, &Stage, &Chk,
                       &Running);
  Check(Stage == 11u && Running == 0u && VdpuRefs == 0u && LowRefs == 0u,
        "the iommu mask write reads back wrong: stage 11, the flag is cleared and both segments are released; stage "
        "%u, refs 0x%04x/0x%04x", Stage, VdpuRefs, LowRefs);
  Check(VidWrIs(&Sim, Base + 26u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, RKG_VID_IRQ_MASK_OFF) &&
        VidWrIs(&Sim, Base + 27u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, 0u) &&
        VidWrIs(&Sim, Base + 28u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL) &&
        Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u] == 0u,
        "the unwind writes the mask back to 0, disables INT_EN, then closes the paging group; INT_MASK ends at 0x%08x",
        Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u]);

  // 3c. 屏蔽写入读回不符、回退里写回 0 也读回不符（注入：那一笔写成 1）：INT_EN 照样关掉；"在运行"不在关中断之后清，
  //    而是等关闭分页（第一笔停顿命令，其第 3 子步再写一次 INT_MASK ← 0）全部写完才清（标记 RUN_CLR 排在关闭分页
  //    各笔之后、下电表之前）；最终 INT_MASK 为 0，"在运行"为 0，两段掩码回 0
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, VID_IEP2C_MASK0, &Stage, &Chk,
                       &Running);
  {
    uint32_t ClrAt = 0u;
    uint32_t MaskZeroAt = 0u;
    uint32_t J;

    for (J = Base + 29u; J < Sim.NWr && J < VID_SIM_JOURNAL; J++) {
      if (Sim.J[J].Space == VID_IEP2C_RUN_CLR && ClrAt == 0u) {
        ClrAt = J;
      }
      if (ClrAt == 0u && MaskZeroAt == 0u &&
          VidWrIs(&Sim, J, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u)) {
        MaskZeroAt = J;
      }
    }
    Check(Stage == 11u && Running == 0u && VdpuRefs == 0u && LowRefs == 0u &&
          VidWrIs(&Sim, Base + 26u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK,
                  RKG_VID_IRQ_MASK_OFF) &&
          VidWrIs(&Sim, Base + 27u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, 0u) &&
          VidWrIs(&Sim, Base + 28u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND,
                  RKG_VID_MMU_CMD_STALL),
          "the mask cannot be written back to 0 either: INT_EN is still disabled and the paging group is closed; "
          "stage %u, refs 0x%04x/0x%04x", Stage, VdpuRefs, LowRefs);
    Check(MaskZeroAt != 0u && ClrAt > MaskZeroAt && Sim.J[ClrAt + 1u].Space == RKG_VID_SP_CRU &&
          Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u] == 0u,
          "the running flag is cleared only after the paging close (its INT_MASK <= 0 at journal %u, flag cleared at "
          "%u), before the power-off table; INT_MASK ends at 0x%08x", MaskZeroAt - Base, ClrAt - Base,
          Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK) / 4u]);
  }
  // 3b 的那一支（写回 0 成功）没有这笔标记：标志在关中断之后、关闭分页之前就清
  {
    uint32_t J;
    uint32_t Marks = 0u;

    VidIep2SimInit(&Sim, &In);
    Sim.CruEn = 1u;
    Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
    VdpuRefs = 0u;
    LowRefs = 0u;
    Base = Sim.NWr;
    VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, VID_IEP2C_MASK, &Stage, &Chk,
                         &Running);
    for (J = Base; J < Sim.NWr && J < VID_SIM_JOURNAL; J++) {
      Marks += (Sim.J[J].Space == VID_IEP2C_RUN_CLR) ? 1u : 0u;
    }
    Check(Stage == 11u && Running == 0u && Marks == 0u,
          "when the mask is written back to 0 the flag is cleared right after INT_EN, with no late-clear mark");
  }

  // 4. 上电表第 3 步失败：入口的回退执行整张 IEP2 下电表（关门控一笔），收尾再放低速段与公共段（两段的下电表各执行
  //    一次），两段掩码回 0
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  Base = Sim.NWr;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, VID_IEP2C_UPSTEP3, &Stage, &Chk,
                       &Running);
  Check(Stage == 4u && Running == 0u && Sim.NWr - Base == 22u,
        "the iep2 power-on table fails at step 3: 14 writes up to the failure, then the rollback and the two segment "
        "releases (22 writes in all); stage %u, writes %u", Stage, Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 14u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u) &&
        VidWrIs(&Sim, Base + 15u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) &&
        VidWrIs(&Sim, Base + 16u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the rollback closes the iep2 gates, then the low-speed gates, then the common segment");
  Check(VdpuRefs == 0u && LowRefs == 0u,
        "after the failed chain: both masks are 0; refs 0x%04x/0x%04x", VdpuRefs, LowRefs);

  // 5. "能否访问 IEP2"拒绝：上电表已执行，反序回退（下电表 1 笔、低速段下电表 1 笔、公共段下电表 6 笔）
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, VID_IEP2C_ACCCHK, &Stage, &Chk,
                       &Running);
  Check(Stage == 6u && Running == 0u && VdpuRefs == 0u && LowRefs == 0u,
        "the access check refuses after the iep2 power-on table: the chain unwinds fully; stage %u", Stage);
  Check(Chk.Item == 6u && Chk.Space == RKG_VID_SP_CRU && Chk.Off == RKG_VID_IEP2_RST45 &&
        (Chk.Val & 0x00000010u) != 0u,
        "the refusal is item 6 (SOFTRST_CON(45) bit4 held)");

  // 6. 通路核对拒绝：版本号换成 1.x，按反序回退
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, VID_IEP2C_PATH, &Stage, &Chk,
                       &Running);
  Check(Stage == 7u && Running == 0u && VdpuRefs == 0u && LowRefs == 0u,
        "the version check refuses 0x10000000 (major 1): the chain unwinds fully; stage %u", Stage);

  // 7. 下电链（停复位工作项 → 清标志 → 关中断 → 停单元 → 关闭一组分页 → 还扣留 → 下电表 → 放低速段 → 放公共段）：
  //    14 笔寄存器写加两笔标记（停定时器与工作项、还扣留）。第一笔是停复位工作项的标记（在"在运行"的判断与清标志
  //    之前），随后是关中断；最后一组的次序是下电表、低速段、公共段
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, 0u, &Stage, &Chk, &Running);
  Base = Sim.NWr;
  Check(VidIep2DownSim(&Sim, &VdpuRefs, &LowRefs, &Running, 0u, 0u, 0u) == RKG_VID_DOWN_IDLE &&
        Running == 0u && Sim.NWr - Base == 16u,
        "the down chain adds 14 register writes and two marks (rst-done, shard release); journal %u",
        Sim.NWr - Base);
  Check(VdpuRefs == 0u && LowRefs == 0u,
        "after the down chain both masks are 0 (PD_VDPU is off); refs 0x%04x/0x%04x", VdpuRefs, LowRefs);
  Check(Sim.J[Base + 0u].Space == VID_IEP2C_RST_DONE &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, 0u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL) &&
        Sim.J[Base + 7u].Space == VID_IEP2C_SHAD_REL &&
        VidWrIs(&Sim, Base + 8u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u) &&
        VidWrIs(&Sim, Base + 9u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u) &&
        VidWrIs(&Sim, Base + 10u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0xFCAF0000u),
        "the down chain stops the reset work item first, disables the interrupt, closes the group, releases the held "
        "shadow tables, closes the iep2 gates, closes the low-speed gates and finally powers the common segment down");
  Check((Sim.Cru[RKG_VID_CRU_GATE44 / 4u] & 0x0063u) == 0x0023u,
        "after the down chain GATE_CON(44) has bits 0, 1 and 5 closed (the common segment and the low-speed gates) "
        "and bits 4, 6 still open; value 0x%04x", Sim.Cru[RKG_VID_CRU_GATE44 / 4u]);

  // 7b～7d. 停单元一段的三种：清队列清掉了已启动的队首（先复位单元）、本引擎还有扣留（先复位单元）、复位失败
  //    （不关闭分页、不下电、两段引用留着）
  {
    uint32_t Case;

    for (Case = 0u; Case < 2u; Case++) {
      VidIep2SimInit(&Sim, &In);
      Sim.CruEn = 1u;
      Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
      VdpuRefs = 0u;
      LowRefs = 0u;
      memset(&Chk, 0, sizeof(Chk));
      VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, 0u, &Stage, &Chk, &Running);
      Base = Sim.NWr;
      Check(VidIep2DownSim(&Sim, &VdpuRefs, &LowRefs, &Running, (Case == 0u) ? 1u : 0u, (Case == 0u) ? 0u : 1u, 0u) ==
            RKG_VID_DOWN_IDLE && Running == 0u && Sim.NWr - Base == 17u && Sim.J[Base + 2u].Space == VID_IEP2C_STOP_RESET,
            "case %u (%s): the unit reset mark sits after the rst-done mark and the irq-off write, before the paging "
            "close and the power-off table; journal %u", Case,
            (Case == 0u) ? "running head purged" : "a shadow table is still held", Sim.NWr - Base);
    }
    VidIep2SimInit(&Sim, &In);
    Sim.CruEn = 1u;
    Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
    VdpuRefs = 0u;
    LowRefs = 0u;
    memset(&Chk, 0, sizeof(Chk));
    VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, 0u, &Stage, &Chk, &Running);
    Base = Sim.NWr;
    Check(VidIep2DownSim(&Sim, &VdpuRefs, &LowRefs, &Running, 1u, 0u, 1u) == RKG_VID_DOWN_FAIL &&
          Running == 0u && Sim.NWr - Base == 3u && Sim.J[Base + 0u].Space == VID_IEP2C_RST_DONE &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, 0u) &&
          Sim.J[Base + 2u].Space == VID_IEP2C_STOP_RESET && VdpuRefs == VID_IEP2C_BIT && LowRefs == VID_IEP2C_BIT,
          "unit reset fails: only the rst-done mark, the irq-off write and the reset mark; no paging close, no "
          "power-off table, both segment references kept");
  }

  // 8. ISR：INT_STS = 1（帧完成），IOMMU 为 0 → 认领、存值、把读数写回 INT_CLR、待处理位置起
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.Iep[RKG_VID_IEP2_INT_STS_REG / 4u] = 0x00000001u;
  Pend = 0u;
  PendMmu = 0u;
  IntSts = 0u;
  Iova = 0u;
  Status = 0u;
  Isr = 0u;
  Base = Sim.NWr;
  Check(VidIep2IsrSim(&Sim, 1u, &Pend, &PendMmu, &IntSts, &Iova, &Status, &Isr, &Order) == 1u &&
        Pend == 0x00000001u && PendMmu == 0u && IntSts == 0x00000001u && Isr == 1u && Order == 0u &&
        Sim.NWr - Base == 1u && VidWrIs(&Sim, Base, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_CLR_REG, 0x00000001u),
        "ISR, INT_STS = 0x1 and no iommu interrupt: the source is claimed (stored 0x1), INT_CLR gets the read value "
        "0x1 and the pending bit goes up");

  // 9. ISR：INT_STS = 2（只有 OSD_MAX）→ 认领并清除，但待处理位不置起（厂商只认 bit0、4、5 为有效中断）
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.Iep[RKG_VID_IEP2_INT_STS_REG / 4u] = 0x00000002u;
  Pend = 0u;
  PendMmu = 0u;
  IntSts = 0u;
  Isr = 0u;
  Base = Sim.NWr;
  Check(VidIep2IsrSim(&Sim, 1u, &Pend, &PendMmu, &IntSts, &Iova, &Status, &Isr, &Order) == 1u &&
        Pend == 0u && IntSts == 0x00000002u &&
        VidWrIs(&Sim, Base, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_CLR_REG, 0x00000002u),
        "ISR, INT_STS = 0x2 (only OSD_MAX): claimed and only bit 1 cleared, but the pending bit stays clear");
  {
    // 9a. 只有 OSD_MAX 的那一次中断里，读 INT_STS 之后帧完成（bit0）置起：INT_CLR 只写读到的 0x2，bit0 留在寄存器里，
    //     下一次进 ISR 认领并置起待处理位（原先写 0xffffffff 会把 bit0 一并清掉，作业等到软件超时）
    uint32_t Written = Sim.Iep[RKG_VID_IEP2_INT_CLR_REG / 4u];          // 上一例 ISR 写进 INT_CLR 的值
    uint32_t Next = (0x00000002u | 0x00000001u) & ~Written;              // 写 1 清：读之后到来的 bit0 不在写值里

    Sim.Iep[RKG_VID_IEP2_INT_STS_REG / 4u] = Next;
    Pend = 0u;
    Check(Written == 0x00000002u && Next == 0x00000001u &&
          VidIep2IsrSim(&Sim, 1u, &Pend, &PendMmu, &IntSts, &Iova, &Status, &Isr, &Order) == 1u &&
          Pend == 0x00000001u && IntSts == 0x00000001u,
          "ISR, bit 0 arriving after the OSD_MAX-only read survives the clear (int_clr 0x%x) and is claimed by the next "
          "ISR entry (pending 0x%x)", Written, Pend);
  }

  // 10. ISR：INT_STS = 0，IOMMU 的 INT_STATUS 有页错误 → 认领；IOMMU 一组的故障地址与状态记下，INT_STATUS 被清
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.Iep[RKG_VID_IEP2_INT_STS_REG / 4u] = 0u;
  Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_STATUS) / 4u] = RKG_VID_MMU_INT_PAGE;
  Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_PAGE_FAULT) / 4u] = 0x12346000u;
  Sim.Iep[(RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS) / 4u] = RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT |
                                                                RKG_VID_MMU_ST_FAULT_WR;
  Pend = 0u;
  PendMmu = 0u;
  IntSts = 0u;
  Iova = 0u;
  Status = 0u;
  Isr = 0u;
  Base = Sim.NWr;
  Check(VidIep2IsrSim(&Sim, 1u, &Pend, &PendMmu, &IntSts, &Iova, &Status, &Isr, &Order) == 1u &&
        Pend == 0u && PendMmu == RKG_VID_MMU_INT_PAGE && Iova == 0x12346000u &&
        (Status & RKG_VID_MMU_ST_FAULT_WR) != 0u && Isr == 1u && Order == 0x1u,
        "ISR, INT_STS = 0 and a page fault in the iommu group: the fault address and status are recorded and the "
        "line is claimed by the iommu source");
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK, 0u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_CLEAR,
                RKG_VID_MMU_INT_PAGE),
        "the page fault masks the group (two idempotent writes on the single group), zaps the tlb and clears only the "
        "claimed status bits");

  // 11. ISR："在运行"为假 → 不读窗口、不认领
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.Iep[RKG_VID_IEP2_INT_STS_REG / 4u] = 0x00000001u;
  Base = Sim.NWr;
  K = Sim.IepReads;
  Isr = 0u;
  Pend = 0u;
  Check(VidIep2IsrSim(&Sim, 0u, &Pend, &PendMmu, &IntSts, &Iova, &Status, &Isr, &Order) == 0u && Isr == 0u &&
        Sim.NWr == Base && Sim.IepReads == K,
        "ISR while the unit is not running: not a single iep2 register is read and nothing is claimed");

  // 12. 复位入口：软复位成功（模拟寄存器写 CONFIG0 之后 STATUS 的 bit0 置 1）→ 关闭分页 → 强制复位并打开 → 中断
  //     打开 → 置"在运行"。共 15 笔：软复位 1、关闭分页 5、打开分页 7、中断 2
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, 0u, &Stage, &Chk, &Running);
  Base = Sim.NWr;
  Soft = 0u;
  (void)VidIep2ResetSim(&Sim, &Running, &Soft);
  Check(Running == 1u && Soft == 1u && Sim.NWr - Base == 15u,
        "reset entry, soft reset finishes at once: 15 writes (1 soft reset, 5 paging close, 7 paging open, 2 irq); "
        "writes %u", Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_IEP2, RKG_VID_IEP2_CONFIG0, RKG_VID_IEP2_SOFT_RST_BIT) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL) &&
        VidWrIs(&Sim, Base + 13u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_CLR_REG, 0xFFFFFFFFu) &&
        VidWrIs(&Sim, Base + 14u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, RKG_VID_IEP2_INT_EN),
        "reset entry, soft reset path: the soft reset bit first, no cru write, the paging group reopened and the "
        "interrupts reopened last");

  // 13. 复位入口：软复位等不到（STATUS 的 bit0 一直为 0）→ CRU 复位表六笔（拉住三根、延时 5 µs、撤销三根）在关闭
  //     分页之前，共 21 笔
  In = VidSnapWinRunning;
  VidIep2SimInit(&Sim, &In);
  Sim.CruEn = 1u;
  Sim.Iep[RKG_VID_IEP2_VERSION / 4u] = VID_IEP2C_VER;
  VdpuRefs = 0u;
  LowRefs = 0u;
  memset(&Chk, 0, sizeof(Chk));
  VidIep2ChainSimLines(&Sim, &VdpuRefs, &LowRefs, RKG_VID_IRQ_RES_IEP2, 0u, 1u, 0u, &Stage, &Chk, &Running);
  Base = Sim.NWr;
  Soft = 0u;
  Sim.Delay5 = 0u;
  VidSimFreeze(&Sim, RKG_VID_SP_IEP2, RKG_VID_IEP2_STATUS, 0u);
  (void)VidIep2ResetSim(&Sim, &Running, &Soft);
  Sim.FrLeft = 0u;
  Check(Running == 1u && Soft == 0u && Sim.NWr - Base == 21u && Sim.Delay5 == 1u,
        "reset entry, the soft reset never finishes: the status bit stays 0 through all 100 polls, the cru reset "
        "table runs (21 writes in all, one 5 us delay); writes %u", Sim.NWr - Base);
  Check(VidWrIs(&Sim, Base + 0u, RKG_VID_SP_IEP2, RKG_VID_IEP2_CONFIG0, RKG_VID_IEP2_SOFT_RST_BIT) &&
        VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00200020u) &&
        VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00100010u) &&
        VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00400040u) &&
        VidWrIs(&Sim, Base + 4u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00200000u) &&
        VidWrIs(&Sim, Base + 5u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00100000u) &&
        VidWrIs(&Sim, Base + 6u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00400000u) &&
        VidWrIs(&Sim, Base + 7u, RKG_VID_SP_IEP2, RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_STALL),
        "the cru reset pulls A, H and CORE, then releases them (5 us between), and both the soft and the cru reset "
        "happen before the paging group is closed");

  // 14. 复位入口在"在运行"为假时（下电链清过标志之后经停单元调用）照样复位，结束时标志保持为假：写序与第 12 例相同
  //     （软复位这时已能完成），共 15 笔。原先这一支拒绝复位，停单元因此失败，下电链不关分页、不下电而回答已下电
  Base = Sim.NWr;
  Running = 0u;
  Soft = 0u;
  Check(VidIep2ResetSim(&Sim, &Running, &Soft) == 0u && Running == 0u && Sim.NWr - Base == 15u,
        "reset entry from the power-off chain (running flag already 0): the reset runs (15 writes) and the flag stays "
        "0; writes %u", Sim.NWr - Base);

  // 15. 现有各单元的链、ISR 与开关用例（VID-PLAT-PWR v121 chain、jpgd chain、rga3 chain 与 VID-PLAT-IRQ 各节的既有
  //     断言）不改即过；本节的模拟只调纯函数与步骤表，没有改它们的表与写序
  Check(RKG_VID_IEP2_SEQ_UP_COUNT == 4u && RKG_VID_IEP2_SEQ_DOWN_COUNT == 1u &&
        RKG_VID_IEP2_IRQ_ON_COUNT == 2u && RKG_VID_IEP2_IRQ_OFF_COUNT == 1u &&
        RKG_VID_IRQ_RES_IEP2 == 27u && RKG_VID_IEP2_RST_POLLS == 100u,
        "the iep2 tables and the interrupt line count are unchanged: 4 power-on steps, 1 power-off step, 2 irq-on "
        "writes, 1 irq-off write, 27 video interrupt lines, 100 soft-reset polls");
}
