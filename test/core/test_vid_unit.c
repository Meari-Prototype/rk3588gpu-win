// test_vid_unit.c：hosttest_core 的用例之一，覆盖视频各单元共用的上下电执行——VDPU121、rkjpegd、VEPU121、RGA3、
//   IEP2 的快照、判定与步骤表的模拟执行。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// VID-PLAT-PWR unit iep2（IEP2 的纯逻辑：快照、两项判定、上下电表、软复位与 CRU 复位表、版本核对、中断表与一组 IOMMU
//   的 Bank）：由 TestVidUnitShared 在同一节里调用，函数体在那一节之后
static void TestVidIep2Shared(void);
// VDPU121 的表用的副本：BeforeMask 多一位 CRU，CRU 的门控与复位位也在每一笔写之前调 BeforeWr
const RKG_VID_SEQ_CB VidSimCbCru = { VidSimRd, VidSimWr, VidSimDelayUs, VidSimNotify, RKG_VID_SEQ_BEFORE_CRU };

// 同上，但先放过 FrSkip 次匹配的读再冻结：用在"序列的前几次读要按真值通过、之后才出故障"的用例
void
VidSimFreezeSkip (VID_SIM *S, uint32_t Space, uint32_t Off, uint32_t Val, uint32_t FrSkip)
{
  VidSimFreezeN(S, Space, Off, Val, 0xFFFFFFFFu);
  S->FrSkip = FrSkip;
}

// =====================================================================================================================
// VID-PLAT-PWR-SEQ 单元描述的公共部分（video_calc.h、video_av1_calc.h、video_venc_calc.h）：三个单元的快照按各自的寄存器
//   表读（RkgVidSnapRdTab），写前通知的序列名按各自的"步骤表 → 序列名"表取（RkgVidSeqStepName），编码核 0 的上电与
//   下电入口（RkgVidVenc0SeqPowerOn / RkgVidVenc0SeqPowerOff）。驱动的 video_hw.c 用同一组函数，三个单元的描述引用同一组
//   表。用例逐项对照合并之前各单元自己的写法：序列名的旧规则按原样写成参照函数，逐张步骤表、逐个子步比较；编码核 0
//   的上电与下电与 RkgVidVencUnitUp(0) / RkgVidVencSeqPowerOff(0) 在同一组输入上逐笔比较写序列与失败点。输入取编码核
//   的开发板读数组（VidVencBoardIn，Windows 运行中），故障用写翻转与读冻结注入
// =====================================================================================================================

// 快照的模拟读：读数编成"寄存器组 << 16 | 偏移"，读出的字段因此直接说明它是从哪个寄存器读来的
static uint32_t
VidTagRd (void *Ctx, uint32_t Space, uint32_t Off)
{
  (void)Ctx;
  return (Space << 16) | Off;
}

static void
VidTagWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val)
{
  (void)Ctx;
  (void)Space;
  (void)Off;
  (void)Val;
}

static void
VidTagDelay (void *Ctx, uint32_t Us)
{
  (void)Ctx;
  (void)Us;
}

static void
VidTagNotify (void *Ctx, const RKG_VID_SEQ_STEP *Step)
{
  (void)Ctx;
  (void)Step;
}

static const RKG_VID_SEQ_CB VidTagCb = { VidTagRd, VidTagWr, VidTagDelay, VidTagNotify, RKG_VID_SEQ_BEFORE_MASK };

#define VID_TAG(Sp, Off) ((((uint32_t)(Sp)) << 16) | (uint32_t)(Off))

// 合并之前 vdec0 与 AV1 的写前通知取名：上下文的序列名是上电序列名、步骤落在下电表里时改称回退，其余用上下文的名字
static const char *
VidOldNameDown (const RKG_VID_SEQ_STEP *Down, uint32_t DownCount, const char *UpName, const char *RollName,
                const RKG_VID_SEQ_STEP *Step, const char *Seq)
{
  if (strcmp(Seq, UpName) == 0 && Step >= Down && Step < Down + DownCount) {
    return RollName;
  }
  return Seq;
}

// 合并之前编码核的写前通知取名（video_venc_hw.c 的 vidVencSeqName）
static const char *
VidOldNameVenc (const RKG_VID_SEQ_STEP *Step, uint32_t Up)
{
  if (Step >= RkgVidVenc0SeqUp && Step < RkgVidVenc0SeqUp + RKG_VID_VENC0_SEQ_UP_COUNT) {
    return "venc0-power-on";
  }
  if (Step >= RkgVidVenc1SeqUp && Step < RkgVidVenc1SeqUp + RKG_VID_VENC1_SEQ_UP_COUNT) {
    return "venc1-power-on";
  }
  if (Step >= RkgVidVenc0SeqDown && Step < RkgVidVenc0SeqDown + RKG_VID_VENC0_SEQ_DOWN_COUNT) {
    return (Up != 0u) ? "venc0-rollback" : "venc0-power-off";
  }
  if (Step >= RkgVidVenc1SeqDown && Step < RkgVidVenc1SeqDown + RKG_VID_VENC1_SEQ_DOWN_COUNT) {
    return (Up != 0u) ? "venc1-rollback" : "venc1-power-off";
  }
  return "venc";
}

// 一张步骤表在一个序列名下逐个子步比较新旧两种取名，返回不一致的子步数。Up 按驱动的规则：上下文是上电序列时为 1
static uint32_t
VidNameDiff (const RKG_VID_SEQ_NAME *Names, uint32_t NameCount, const RKG_VID_SEQ_STEP *Down, uint32_t DownCount,
             const char *UpName, const char *RollName, const RKG_VID_SEQ_STEP *T, uint32_t Count, const char *Seq)
{
  uint32_t I;
  uint32_t Bad = 0u;
  uint32_t Up = (strcmp(Seq, UpName) == 0) ? 1u : 0u;

  for (I = 0u; I < Count; I++) {
    if (strcmp(RkgVidSeqStepName(Names, NameCount, &T[I], Up, Seq),
               VidOldNameDown(Down, DownCount, UpName, RollName, &T[I], Seq)) != 0) {
      Bad++;
    }
  }
  return Bad;
}

// 编码核 0 的上电：同一组输入各跑一次 RkgVidVencUnitUp(0) 与 RkgVidVenc0SeqPowerOn，逐笔比较写序列、返回值与失败点
static void
VidVenc0UpSame (const char *Name, uint32_t CorruptWr, uint32_t FrSpace, uint32_t FrOff, uint32_t FrVal)
{
  RKG_VID_VENC_SNAP In;
  RKG_VID_VENC_RUN  Run;
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_SEQ_FAIL  Roll;
  VID_SIM           A;
  VID_SIM           B;
  uint32_t          OkA;
  uint32_t          Res;
  uint32_t          ExpRes;
  uint32_t          I;
  uint32_t          Same;

  VidVencBoardIn(&In);
  VidVencSimInit(&A, &In);
  VidVencSimInit(&B, &In);
  if (CorruptWr != 0u) {
    A.CorruptWr = CorruptWr;
    B.CorruptWr = CorruptWr;
  }
  if (FrSpace != 0xFFFFFFFFu) {
    VidSimFreezeN(&A, FrSpace, FrOff, FrVal, 0xFFFFFFFFu);
    VidSimFreezeN(&B, FrSpace, FrOff, FrVal, 0xFFFFFFFFu);
  }
  memset(&Fail, 0, sizeof(Fail));
  memset(&Roll, 0, sizeof(Roll));
  OkA = RkgVidVencUnitUp(0u, &VidSimCb, &A, &Run);
  Res = RkgVidVenc0SeqPowerOn(&VidSimCb, &B, &Fail, &Roll);
  ExpRes = (OkA != 0u) ? RKG_VID_SEQ_DONE :
           (Run.Fail == RKG_VID_VENC_RUN_ROLLBACK) ? RKG_VID_SEQ_BROKEN : RKG_VID_SEQ_FAILED;
  Same = (A.NWr == B.NWr && A.Notify == B.Notify) ? 1u : 0u;
  for (I = 0u; Same != 0u && I < A.NWr && I < VID_SIM_JOURNAL; I++) {
    if (A.J[I].Space != B.J[I].Space || A.J[I].Off != B.J[I].Off || A.J[I].Val != B.J[I].Val) {
      Same = 0u;
    }
  }
  Check(Same == 1u, "%s: venc core 0 power-on writes the same %u register(s) in the same order as unit 3's power-on "
        "(unit 3 %u writes)", Name, B.NWr, A.NWr);
  Check(Res == ExpRes, "%s: venc core 0 power-on result %u matches unit 3's power-on (ok %u, fail %u)", Name, Res, OkA,
        Run.Fail);
  if (OkA == 0u) {
    Check(memcmp(&Fail, &Run.Seq, sizeof(Fail)) == 0,
          "%s: the failure point is the same (step %u, offset 0x%03x, last 0x%08x)", Name, Fail.Step, Fail.Off,
          Fail.Last);
  }
  if (Res == RKG_VID_SEQ_BROKEN) {
    Check(memcmp(&Roll, &Run.Roll, sizeof(Roll)) == 0,
          "%s: the rollback failure point is the same (step %u, offset 0x%03x)", Name, Roll.Step, Roll.Off);
  }
}

// 模拟寄存器 → VDPU121 的快照（VDPU121 的表与两项判定用；读的寄存器与 RkgVidV121SnapRegs 同一组）
void
VidV121Snap (const VID_SIM *S, RKG_VID_V121_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Sel98 = S->Cru[RKG_VID_CRU_SEL98 / 4u];
  Out->Sel99 = S->Cru[RKG_VID_CRU_SEL99 / 4u];
  Out->Gate44 = S->Cru[RKG_VID_CRU_GATE44 / 4u];
  Out->Gate45 = S->Cru[RKG_VID_CRU_GATE45 / 4u];
  Out->Rst44 = S->Cru[RKG_VID_CRU_RST44 / 4u];
  Out->Rst45 = S->Cru[RKG_VID_CRU_RST45 / 4u];
}

// 模拟寄存器 → rkjpegd 的快照（rkjpegd 的表与两项判定用；读的寄存器与 RkgVidJpgdSnapRegs 同一组）
void
VidJpgdSnap (const VID_SIM *S, RKG_VID_JPGD_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Sel98 = S->Cru[RKG_VID_CRU_SEL98 / 4u];
  Out->Sel99 = S->Cru[RKG_VID_CRU_SEL99 / 4u];
  Out->Gate44 = S->Cru[RKG_VID_CRU_GATE44 / 4u];
  Out->Gate45 = S->Cru[RKG_VID_CRU_GATE45 / 4u];
  Out->Rst44 = S->Cru[RKG_VID_CRU_RST44 / 4u];
  Out->Rst45 = S->Cru[RKG_VID_JPGD_RST45 / 4u];
}

// 模拟寄存器 → VEPU121 四核的快照（四核共用一份；读的寄存器与 RkgVidJpeSnapRegs 同一组）
void
VidJpeSnap (const VID_SIM *S, RKG_VID_JPE_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Sel98 = S->Cru[RKG_VID_CRU_SEL98 / 4u];
  Out->Gate44 = S->Cru[RKG_VID_CRU_GATE44 / 4u];
  Out->Gate45 = S->Cru[RKG_VID_CRU_GATE45 / 4u];
  Out->Rst44 = S->Cru[RKG_VID_CRU_RST44 / 4u];
  Out->Rst45 = S->Cru[RKG_VID_JPEGE_RST45 / 4u];
}

// 模拟寄存器 → RGA3 两核的快照（两核共用一份；读的寄存器与 RkgVidRga3SnapRegs 同一组）。PMU 第二组的 pwr 与 mem_pwr
//   也在模拟寄存器里（0x150、0x1A4）
void
VidRga3Snap (const VID_SIM *S, RKG_VID_RGA3_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Req = S->Pmu[RKG_VID_PMU_REQ / 4u];
  Out->Ack = S->Pmu[RKG_VID_PMU_ACK / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Pwr = S->Pmu[RKG_VID_PMU_PWR / 4u];
  Out->Pwr1 = S->Pmu[RKG_VID_PMU_PWR1 / 4u];
  Out->Chain = S->Pmu[RKG_VID_PMU_CHAIN / 4u];
  Out->MemStatus = S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u];
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Sel98 = S->Cru[RKG_VID_CRU_SEL98 / 4u];
  Out->Sel100 = S->Cru[RKG_VID_CRU_SEL100 / 4u];
  Out->Sel174 = S->Cru[RKG_VID_CRU_SEL174 / 4u];
  Out->Gate44 = S->Cru[RKG_VID_CRU_GATE44 / 4u];
  Out->Gate45 = S->Cru[RKG_VID_CRU_GATE45 / 4u];
  Out->Gate76 = S->Cru[RKG_VID_CRU_GATE76 / 4u];
  Out->Rst44 = S->Cru[RKG_VID_CRU_RST44 / 4u];
  Out->Rst45 = S->Cru[RKG_VID_CRU_RST45 / 4u];
  Out->Rst76 = S->Cru[RKG_VID_CRU_RST76 / 4u];
  Out->GpllCon0 = S->Cru[RKG_VID_CRU_GPLL_CON0 / 4u];
  Out->GpllCon1 = S->Cru[RKG_VID_CRU_GPLL_CON1 / 4u];
  Out->GpllCon2 = S->Cru[RKG_VID_CRU_GPLL_CON2 / 4u];
  Out->ModeCon0 = S->Cru[RKG_VID_CRU_MODE_CON0 / 4u];
}

// RGA3 用例的模拟寄存器起点：把一份 RGA3 快照的读数搬进 VID_SIM 的 PMU（含第二组）与 CRU。RGA3 的表只写这两个
//   寄存器组；两核的窗口由中断开关表用到（Rga3 两块窗口在 VidSimInit 与 VidRga3SimInit 里清零）
void
VidRga3SimInit (VID_SIM *S, const RKG_VID_RGA3_SNAP *In)
{
  memset(S, 0, sizeof(*S));
  S->Pmu[RKG_VID_PMU_REQ / 4u] = In->Req;
  S->Pmu[RKG_VID_PMU_ACK / 4u] = In->Ack;
  S->Pmu[RKG_VID_PMU_IDLE / 4u] = In->Idle;
  S->Pmu[RKG_VID_PMU_PWR / 4u] = In->Pwr;
  S->Pmu[RKG_VID_PMU_PWR1 / 4u] = In->Pwr1;
  S->Pmu[RKG_VID_PMU_CHAIN / 4u] = In->Chain;
  S->Pmu[RKG_VID_PMU_MEMSTATUS / 4u] = In->MemStatus;
  S->Pmu[RKG_VID_PMU_REPAIR / 4u] = In->Repair;
  S->Cru[RKG_VID_CRU_SEL98 / 4u] = In->Sel98;
  S->Cru[RKG_VID_CRU_SEL100 / 4u] = In->Sel100;
  S->Cru[RKG_VID_CRU_SEL174 / 4u] = In->Sel174;
  S->Cru[RKG_VID_CRU_GATE44 / 4u] = In->Gate44;
  S->Cru[RKG_VID_CRU_GATE45 / 4u] = In->Gate45;
  S->Cru[RKG_VID_CRU_GATE76 / 4u] = In->Gate76;
  S->Cru[RKG_VID_CRU_RST44 / 4u] = In->Rst44;
  S->Cru[RKG_VID_CRU_RST45 / 4u] = In->Rst45;
  S->Cru[RKG_VID_CRU_RST76 / 4u] = In->Rst76;
  S->Cru[RKG_VID_CRU_GPLL_CON0 / 4u] = In->GpllCon0;
  S->Cru[RKG_VID_CRU_GPLL_CON1 / 4u] = In->GpllCon1;
  S->Cru[RKG_VID_CRU_GPLL_CON2 / 4u] = In->GpllCon2;
  S->Cru[RKG_VID_CRU_MODE_CON0 / 4u] = In->ModeCon0;
}

// 模拟寄存器 → IEP2 的快照（IEP2 的表与两项判定用；读的寄存器与 RkgVidIep2SnapRegs 同一组）。GPLL 的四个寄存器取自
//   CRU：它们与 vdec0、vdec1、AV1、RGA3 的快照同一组
void
VidIep2Snap (const VID_SIM *S, RKG_VID_IEP2_SNAP *Out)
{
  memset(Out, 0, sizeof(*Out));
  Out->Valid = 1u;
  Out->Repair = S->Pmu[RKG_VID_PMU_REPAIR / 4u];
  Out->Idle = S->Pmu[RKG_VID_PMU_IDLE / 4u];
  Out->Sel98 = S->Cru[RKG_VID_CRU_SEL98 / 4u];
  Out->Sel99 = S->Cru[RKG_VID_CRU_SEL99 / 4u];
  Out->Gate44 = S->Cru[RKG_VID_CRU_GATE44 / 4u];
  Out->Gate45 = S->Cru[RKG_VID_CRU_GATE45 / 4u];
  Out->Rst44 = S->Cru[RKG_VID_CRU_RST44 / 4u];
  Out->Rst45 = S->Cru[RKG_VID_IEP2_RST45 / 4u];
  Out->GpllCon0 = S->Cru[RKG_VID_CRU_GPLL_CON0 / 4u];
  Out->GpllCon1 = S->Cru[RKG_VID_CRU_GPLL_CON1 / 4u];
  Out->GpllCon2 = S->Cru[RKG_VID_CRU_GPLL_CON2 / 4u];
  Out->ModeCon0 = S->Cru[RKG_VID_CRU_MODE_CON0 / 4u];
}

// IEP2 用例的模拟寄存器起点：VID_SNAP_IN 的一整组读数搬进 VID_SIM，含 GPLL 的四个（VidSimInit 只搬 PMU 与十个 CRU
//   寄存器，IEP2 的判定要用 GPLL）。单元的窗口由 VidSimInit 清零
void
VidIep2SimInit (VID_SIM *S, const VID_SNAP_IN *In)
{
  VidSimInit(S, In);
  S->Cru[RKG_VID_CRU_GPLL_CON0 / 4u] = In->GpllCon0;
  S->Cru[RKG_VID_CRU_GPLL_CON1 / 4u] = In->GpllCon1;
  S->Cru[RKG_VID_CRU_GPLL_CON2 / 4u] = In->GpllCon2;
  S->Cru[RKG_VID_CRU_MODE_CON0 / 4u] = In->ModeCon0;
}

void
TestVidUnitShared (void)
{
  RKG_VID_SNAP      Vd;
  RKG_VID_AV1_SNAP  Av;
  RKG_VID_VENC_SNAP Ve;
  RKG_VID_VENC_SNAP In;
  RKG_VID_SEQ_STEP  Outside;
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_SEQ_FAIL  FailOld;
  VID_SIM           A;
  VID_SIM           B;
  uint32_t          Bad;
  uint32_t          I;
  uint32_t          N;
  uint32_t          OkOld;
  uint32_t          Res;
  static const char *const Vdec0Seq[] = {
    "power-on", "power-off", "reset-soft", "reset-hard", "mmu-on", "mmu-off", "irq-mask-on", "irq-mask-off"
  };
  static const char *const Av1Seq[] = { "av1-power-on", "av1-power-off", "av1-reset" };
  static const struct { uint32_t Space; uint32_t Off; } FreezeAt[] = {
    { RKG_VID_SP_PMU, RKG_VID_PMU_ACK }, { RKG_VID_SP_PMU, RKG_VID_PMU_IDLE }, { RKG_VID_SP_PMU, RKG_VID_PMU_PWR },
    { RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS }, { RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR },
    { RKG_VID_SP_CRU, RKG_VID_CRU_GATE47 }, { RKG_VID_SP_CRU, RKG_VID_CRU_RST47 },
  };
  char Name[64];

  Section("VID-PLAT-PWR unit");
  // 1. 快照：三张寄存器表按结构的声明次序读，Valid 置 1
  memset(&Vd, 0, sizeof(Vd));
  RkgVidSnapRdTab(&VidTagCb, NULL, RkgVidSnapRegs, RKG_VID_SNAP_REGS, (uint32_t *)(void *)&Vd);
  Check(Vd.Valid == 1u && Vd.Req == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REQ) &&
        Vd.Ack == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_ACK) && Vd.Idle == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_IDLE) &&
        Vd.Pwr == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_PWR) && Vd.Status == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_STATUS) &&
        Vd.MemPwr == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR) &&
        Vd.Chain == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN) &&
        Vd.MemStatus == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS) &&
        Vd.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR),
        "vdec0 snapshot table: the 9 pmu registers land in their own fields");
  Check(Vd.Sel89 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL89) && Vd.Sel90 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL90) &&
        Vd.Sel91 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL91) && Vd.Sel98 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL98) &&
        Vd.Sel99 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL99) &&
        Vd.Gate40 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE40) &&
        Vd.Gate44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE44) &&
        Vd.Gate45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE45) &&
        Vd.Rst40 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST40) && Vd.Rst44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST44) &&
        Vd.GpllCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0) &&
        Vd.GpllCon1 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1) &&
        Vd.GpllCon2 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2) &&
        Vd.ModeCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0),
        "vdec0 snapshot table: the 14 cru registers land in their own fields");
  memset(&Av, 0, sizeof(Av));
  RkgVidSnapRdTab(&VidTagCb, NULL, RkgVidAv1SnapRegs, RKG_VID_AV1_SNAP_REGS, (uint32_t *)(void *)&Av);
  Check(Av.Valid == 1u && Av.Req == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REQ) &&
        Av.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR) &&
        Av.Sel163 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL163) &&
        Av.Gate44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE44) &&
        Av.Gate68 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE68) && Av.Rst68 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST68) &&
        Av.GpllCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0) &&
        Av.ModeCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0),
        "av1 snapshot table: pmu, the four av1 cru registers and gpll land in their own fields");
  memset(&Ve, 0, sizeof(Ve));
  RkgVidVencSnapRd(&VidTagCb, NULL, &Ve);
  Check(Ve.Valid == 1u && Ve.Req == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REQ) &&
        Ve.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR) &&
        Ve.Sel102 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL102) &&
        Ve.Sel104 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL104) &&
        Ve.Gate47 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE47) &&
        Ve.Gate48 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE48) &&
        Ve.Rst47 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST47) && Ve.Rst48 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST48) &&
        Ve.GpllCon2 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2) &&
        Ve.ModeCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0),
        "venc snapshot (RkgVidVencSnapRd reads through the shared table): pmu, the six venc cru registers and gpll");
  VidVencBoardIn(&In);
  VidVencSimInit(&A, &In);
  memset(&Ve, 0, sizeof(Ve));
  RkgVidVencSnapRd(&VidSimCb, &A, &Ve);
  Check(memcmp(&Ve, &In, sizeof(Ve)) == 0, "[board] the venc snapshot read back from the board readings is the readings");

  // 2. 写前通知的序列名：vdec0 与 AV1 的旧规则（上电序列里执行到的下电表改称回退），逐张表、逐个序列名、逐个子步
  memset(&Outside, 0, sizeof(Outside));
  for (I = 0u; I < (uint32_t)(sizeof(Vdec0Seq) / sizeof(Vdec0Seq[0])); I++) {
    Bad = VidNameDiff(RkgVidVdec0SeqNames, RKG_VID_VDEC0_SEQ_NAMES, RkgVidSeqDown, RKG_VID_SEQ_DOWN_COUNT,
                      "power-on", "rollback", RkgVidSeqUp, RKG_VID_SEQ_UP_COUNT, Vdec0Seq[I]);
    Bad += VidNameDiff(RkgVidVdec0SeqNames, RKG_VID_VDEC0_SEQ_NAMES, RkgVidSeqDown, RKG_VID_SEQ_DOWN_COUNT,
                       "power-on", "rollback", RkgVidSeqDown, RKG_VID_SEQ_DOWN_COUNT, Vdec0Seq[I]);
    Bad += VidNameDiff(RkgVidVdec0SeqNames, RKG_VID_VDEC0_SEQ_NAMES, RkgVidSeqDown, RKG_VID_SEQ_DOWN_COUNT,
                       "power-on", "rollback", &Outside, 1u, Vdec0Seq[I]);
    Check(Bad == 0u, "vdec0 step names under \"%s\" are the same as before the merge for every step of the power-on "
          "and power-off tables (%u differ)", Vdec0Seq[I], Bad);
  }
  for (I = 0u; I < (uint32_t)(sizeof(Av1Seq) / sizeof(Av1Seq[0])); I++) {
    Bad = VidNameDiff(RkgVidAv1SeqNames, RKG_VID_AV1_SEQ_NAMES, RkgVidAv1SeqDown, RKG_VID_AV1_SEQ_DOWN_COUNT,
                      "av1-power-on", "av1-rollback", RkgVidAv1SeqUp, RKG_VID_AV1_SEQ_UP_COUNT, Av1Seq[I]);
    Bad += VidNameDiff(RkgVidAv1SeqNames, RKG_VID_AV1_SEQ_NAMES, RkgVidAv1SeqDown, RKG_VID_AV1_SEQ_DOWN_COUNT,
                       "av1-power-on", "av1-rollback", RkgVidAv1SeqDown, RKG_VID_AV1_SEQ_DOWN_COUNT, Av1Seq[I]);
    Bad += VidNameDiff(RkgVidAv1SeqNames, RKG_VID_AV1_SEQ_NAMES, RkgVidAv1SeqDown, RKG_VID_AV1_SEQ_DOWN_COUNT,
                       "av1-power-on", "av1-rollback", &Outside, 1u, Av1Seq[I]);
    Check(Bad == 0u, "av1 step names under \"%s\" are the same as before the merge for every step of the power-on "
          "and power-off tables (%u differ)", Av1Seq[I], Bad);
  }
  // vdec1 的写前通知名（video_vdec1_calc.h 的 RkgVidVdec1SeqNames，video_vdec1_hw.c 的单元描述引用同一份）：
  //   上电序列里执行到的下电表子步改称 vdec1-rollback，下电序列里保持 vdec1-power-off，表外的子步用上下文的
  //   序列名；同一规则逐个子步对照"旧规则"的参照实现（VidNameDiff 内的 VidOldNameDown）
  {
    static const char *const Vdec1Seq[] = { "vdec1-power-on", "vdec1-power-off" };

    for (I = 0u; I < (uint32_t)(sizeof(Vdec1Seq) / sizeof(Vdec1Seq[0])); I++) {
      Bad = VidNameDiff(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, RkgVidVdec1SeqDown, RKG_VID_VDEC1_SEQ_DOWN_COUNT,
                        "vdec1-power-on", "vdec1-rollback", RkgVidVdec1SeqUp, RKG_VID_VDEC1_SEQ_UP_COUNT, Vdec1Seq[I]);
      Bad += VidNameDiff(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, RkgVidVdec1SeqDown, RKG_VID_VDEC1_SEQ_DOWN_COUNT,
                         "vdec1-power-on", "vdec1-rollback", RkgVidVdec1SeqDown, RKG_VID_VDEC1_SEQ_DOWN_COUNT,
                         Vdec1Seq[I]);
      Bad += VidNameDiff(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, RkgVidVdec1SeqDown, RKG_VID_VDEC1_SEQ_DOWN_COUNT,
                         "vdec1-power-on", "vdec1-rollback", &Outside, 1u, Vdec1Seq[I]);
      Check(Bad == 0u, "vdec1 step names under \"%s\" follow the shared rule (power-off steps of the power-on trip "
            "are \"vdec1-rollback\") for every substep of the two tables (%u differ)", Vdec1Seq[I], Bad);
    }
    Check(strcmp(RkgVidSeqStepName(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, &RkgVidVdec1SeqDown[0], 1u,
                         "vdec1-power-on"), "vdec1-rollback") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidVdec1SeqNames, RKG_VID_VDEC1_SEQ_NAMES, &RkgVidVdec1SeqDown[0], 0u,
                         "vdec1-power-off"), "vdec1-power-off") == 0,
          "vdec1: the first power-off substep is \"vdec1-rollback\" while powering on and \"vdec1-power-off\" "
          "while powering off");
  }
  Check(strcmp(RkgVidSeqStepName(RkgVidVdec0SeqNames, RKG_VID_VDEC0_SEQ_NAMES, &RkgVidSeqDown[0], 1u, "power-on"),
               "rollback") == 0 &&
        strcmp(RkgVidSeqStepName(RkgVidVdec0SeqNames, RKG_VID_VDEC0_SEQ_NAMES, &RkgVidSeqDown[0], 0u, "power-off"),
               "power-off") == 0,
        "vdec0: the first power-off step is \"rollback\" while powering on and \"power-off\" while powering off");
  // 编码核：四张表按核号与上下电取名，表外的子步用上下文的序列名（"venc"）
  for (N = 0u; N < 2u; N++) {
    const RKG_VID_SEQ_STEP *Tabs[4] = { RkgVidVenc0SeqUp, RkgVidVenc1SeqUp, RkgVidVenc0SeqDown, RkgVidVenc1SeqDown };
    const uint32_t Counts[4] = { RKG_VID_VENC0_SEQ_UP_COUNT, RKG_VID_VENC1_SEQ_UP_COUNT, RKG_VID_VENC0_SEQ_DOWN_COUNT,
                                 RKG_VID_VENC1_SEQ_DOWN_COUNT };
    uint32_t T;
    uint32_t K;

    Bad = 0u;
    for (T = 0u; T < 4u; T++) {
      for (K = 0u; K < Counts[T]; K++) {
        if (strcmp(RkgVidSeqStepName(RkgVidVencSeqNames, RKG_VID_VENC_SEQ_NAMES, &Tabs[T][K], N, "venc"),
                   VidOldNameVenc(&Tabs[T][K], N)) != 0) {
          Bad++;
        }
      }
    }
    if (strcmp(RkgVidSeqStepName(RkgVidVencSeqNames, RKG_VID_VENC_SEQ_NAMES, &Outside, N, "venc"),
               VidOldNameVenc(&Outside, N)) != 0) {
      Bad++;
    }
    Check(Bad == 0u, "venc step names with up = %u are the same as before the merge for every step of the four "
          "tables (%u differ)", N, Bad);
  }

  // 3. 编码核 0 的上电入口：与单元 3 的上电（RkgVidVencUnitUp(0)）逐笔相同。板读数组上成功一次；每一笔写各翻转一次
  //    （读回核对失败，回退执行）；七个寄存器各冻结一次（轮询不到，回退也可能失败）
  VidVenc0UpSame("[board] success", 0u, 0xFFFFFFFFu, 0u, 0u);
  for (I = 1u; I <= 6u; I++) {
    snprintf(Name, sizeof(Name), "[board] write %u flipped", I);
    VidVenc0UpSame(Name, I, 0xFFFFFFFFu, 0u, 0u);
  }
  for (I = 0u; I < (uint32_t)(sizeof(FreezeAt) / sizeof(FreezeAt[0])); I++) {
    snprintf(Name, sizeof(Name), "[board] %s 0x%03x frozen at 0", (FreezeAt[I].Space == RKG_VID_SP_PMU) ? "pmu" : "cru",
             FreezeAt[I].Off);
    VidVenc0UpSame(Name, 0u, FreezeAt[I].Space, FreezeAt[I].Off, 0u);
    snprintf(Name, sizeof(Name), "[board] %s 0x%03x frozen at 0xffffffff",
             (FreezeAt[I].Space == RKG_VID_SP_PMU) ? "pmu" : "cru", FreezeAt[I].Off);
    VidVenc0UpSame(Name, 0u, FreezeAt[I].Space, FreezeAt[I].Off, 0xFFFFFFFFu);
  }

  // 4. 编码核 0 的下电入口：与 RkgVidVencSeqPowerOff(0) 逐笔相同（板读数组上先上电，再下电；第 2 笔写翻转时失败）
  for (I = 0u; I < 2u; I++) {
    VidVencBoardIn(&In);
    VidVencSimInit(&A, &In);
    VidVencSimInit(&B, &In);
    (void)RkgVidVenc0SeqPowerOn(&VidSimCb, &A, &Fail, &FailOld);
    (void)RkgVidVenc0SeqPowerOn(&VidSimCb, &B, &Fail, &FailOld);
    if (I != 0u) {
      A.CorruptWr = A.NWr + 2u;
      B.CorruptWr = B.NWr + 2u;
    }
    memset(&Fail, 0, sizeof(Fail));
    memset(&FailOld, 0, sizeof(FailOld));
    OkOld = RkgVidVencSeqPowerOff(0u, &VidSimCb, &A, &FailOld);
    Res = RkgVidVenc0SeqPowerOff(&VidSimCb, &B, &Fail);
    Bad = (A.NWr == B.NWr) ? 0u : 1u;
    for (N = 0u; Bad == 0u && N < A.NWr && N < VID_SIM_JOURNAL; N++) {
      Bad = (A.J[N].Space != B.J[N].Space || A.J[N].Off != B.J[N].Off || A.J[N].Val != B.J[N].Val) ? 1u : 0u;
    }
    Check(Bad == 0u && Res == ((OkOld != 0u) ? RKG_VID_SEQ_DONE : RKG_VID_SEQ_BROKEN) &&
          memcmp(&Fail, &FailOld, sizeof(Fail)) == 0,
          "[board] venc core 0 power-off (%s) writes and reports the same as the core 0 power-off table (res %u)",
          (I == 0u) ? "success" : "second write flipped", Res);
  }

  // 5. VDPU121 与低速段（纯逻辑 video_v121_calc.h 与 video_calc.h 的低速段一段）：快照表、两项判定、
  //    上电 / 下电 / CRU 复位 / 软复位 / 通路核对五张表、一组 IOMMU 的 Bank、低速段的两张表与取放判定。
  //    模拟寄存器用 VID_SIM；要看门控的终值，CRU 的写按高 16 位写使能只改那几位（CruEn = 1），起点取开发板实测的
  //    Windows 运行中读数（GATE_CON(44)、SOFTRST_CON(44) 为 0，0x290 = 0xffff8003、0x120 = 0x00000ffe）
  {
    static const struct { uint32_t Mask; uint32_t Bit; uint32_t Get; uint32_t NewMask; uint32_t Act; } LowCase[] = {
      /* 掩码、单元位、取 / 放、新掩码、要执行的表；0x20 = VDPU121 的位（单元号 5），0x40 与 0x80 是两个合成单元 */
      { 0x00u, 0x20u, 1u, 0x20u, RKG_VID_VDPU_LOW_UP },
      { 0x20u, 0x20u, 1u, 0x20u, RKG_VID_VDPU_LOW_NONE },
      { 0x20u, 0x40u, 1u, 0x60u, RKG_VID_VDPU_LOW_NONE },
      { 0x60u, 0x20u, 0u, 0x40u, RKG_VID_VDPU_LOW_NONE },
      { 0x40u, 0x40u, 0u, 0x00u, RKG_VID_VDPU_LOW_DOWN },
      { 0x00u, 0x20u, 0u, 0x00u, RKG_VID_VDPU_LOW_NONE },
      { 0xC0u, 0x20u, 0u, 0xC0u, RKG_VID_VDPU_LOW_NONE },
      { 0x20u, 0x20u, 0u, 0x00u, RKG_VID_VDPU_LOW_DOWN },
    };
    VID_SIM           Sim;
    VID_SNAP_IN       Win;
    RKG_VID_V121_SNAP V;
    RKG_VID_CHK       Chk;
    RKG_VID_SEQ_FAIL  Roll;
    RKG_VID_SEQ_STEP  Mmu[RKG_VID_MMU_ON_STEPS_MAX];
    uint32_t          Rec[RKG_VID_REC_COUNT + 1u];
    uint32_t          Base;
    uint32_t          New;
    uint32_t          Act;

    // 5.1 快照：Valid 之后是 0x290、0x120 与六个 CRU 寄存器，按结构的声明次序读
    memset(&V, 0, sizeof(V));
    RkgVidSnapRdTab(&VidTagCb, NULL, RkgVidV121SnapRegs, RKG_VID_V121_SNAP_REGS, (uint32_t *)(void *)&V);
    Check(V.Valid == 1u && V.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR) &&
          V.Idle == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_IDLE) &&
          V.Sel98 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL98) &&
          V.Sel99 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL99) &&
          V.Gate44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE44) &&
          V.Gate45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE45) &&
          V.Rst44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST44) &&
          V.Rst45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST45) &&
          sizeof(RKG_VID_V121_SNAP) == 9u * sizeof(uint32_t) && RKG_VID_V121_SNAP_REGS == 8u,
          "vdp121 snapshot table: the two pmu and six cru registers land in their own fields");

    // 5.2 上电表三笔、下电表一笔（都是 CRU 的写）。这里用通用 CB（BeforeMask 只含 PMU 与 vdec0）：这三笔不调
    //     BeforeWr；VDPU121 实际用的 RkgVidSeqCbCru 在 5.12 核对
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Res = RkgVidV121SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 3u && Sim.Notify == 0u,
          "vdp121 power-on: 3 cru writes and no before-write notify (res %u)", Res);
    Check(VidWrIs(&Sim, 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000300u) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000000u) &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x03000000u),
          "vdp121 power-on table: GATE_CON(44) close 0x03000300, open 0x03000000, then SOFTRST_CON(44) 0x03000000");
    Res = RkgVidV121SeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 4u &&
          VidWrIs(&Sim, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x03000300u),
          "vdp121 power-off table: one GATE_CON(44) write closing bits 8, 9 (res %u)", Res);

    // 5.3 CRU 复位表：拉住、延时 5 µs、撤销
    Base = Sim.NWr;
    Rec[0] = 0u;
    Rec[RKG_VID_REC_VDPU] = 0u;
    Rec[RKG_VID_REC_RKVDEC0] = 0u;
    Sim.Delay5 = 0u;
    Res = RkgVidV121SeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 2u && Sim.Delay5 == 1u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x03000300u) &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x03000000u),
          "vdp121 cru reset table: hold 0x03000300, delay 5 us, release 0x03000000");
    // 5.3a 拉住的读回不符（第 1 步）与撤销的读回不符（第 3 步）：入口补写一笔撤销 0x03000000，bit8、9 回到 0
    Base = Sim.NWr;
    Sim.CorruptWr = Base + 1u;
    Sim.CorruptXor = RKG_VID_V121_RST_BITS;
    Res = RkgVidV121SeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 1u && Fail.Off == RKG_VID_CRU_RST44 && Sim.NWr == Base + 2u &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, RKG_VID_V121_RST_REL) &&
          (Sim.Cru[RKG_VID_CRU_RST44 / 4u] & RKG_VID_V121_RST_BITS) == 0u,
          "vdp121 cru reset: a failed hold read-back stops at step 1 and adds one release write (bits 8, 9 back to 0)");
    Base = Sim.NWr;
    Sim.CorruptWr = Base + 2u;
    Sim.CorruptXor = RKG_VID_V121_RST_BITS;
    Res = RkgVidV121SeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 3u && Fail.Off == RKG_VID_CRU_RST44 && Sim.NWr == Base + 3u &&
          VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, RKG_VID_V121_RST_REL) &&
          (Sim.Cru[RKG_VID_CRU_RST44 / 4u] & RKG_VID_V121_RST_BITS) == 0u,
          "vdp121 cru reset: a failed release read-back stops at step 3 and adds one release write (bits 8, 9 back "
          "to 0)");
    Sim.CorruptWr = 0u;

    // 5.4 软复位表：清启动与中断、启动软复位、等它读回 0；读回一直为 1 时停在轮询那一步
    Base = Sim.NWr;
    Res = RkgVidSeqRun(RkgVidV121SeqSoftRst, RKG_VID_V121_SOFT_RST_STEPS, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 3u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_VDPU121, RKG_VID_V121_DEC_EN, 0x00000000u) &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_VDPU121, RKG_VID_V121_INT, 0x00000000u) &&
          VidWrIs(&Sim, Base + 2u, RKG_VID_SP_VDPU121, RKG_VID_V121_SOFT, 0x00000001u) &&
          Sim.V121[RKG_VID_V121_SOFT / 4u] == 0u,
          "vdp121 soft reset table: DEC_EN 0, DEC_INT 0, SOFT_RESET 1, the poll reads 0");
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    VidSimFreeze(&Sim, RKG_VID_SP_VDPU121, RKG_VID_V121_SOFT, 0x00000001u);
    Res = RkgVidSeqRun(RkgVidV121SeqSoftRst, RKG_VID_V121_SOFT_RST_STEPS, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res == 0u && Fail.Step == 4u && Fail.Space == RKG_VID_SP_VDPU121 && Fail.Off == RKG_VID_V121_SOFT &&
          Fail.Expect == 0u && Fail.Last == 0x00000001u && Fail.Polls == RKG_VID_SEQ_POLLS,
          "vdp121 soft reset: a 0x4e8 stuck at 1 fails at step 4 (%u polls)", Fail.Polls);

    // 5.5 通路核对表：0x4dc 读出全 1 时失败，读 0 时通过
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Sim.V121[RKG_VID_V121_INT / 4u] = 0xFFFFFFFFu;
    Res = RkgVidSeqRun(RkgVidV121SeqRstGuard, RKG_VID_V121_ACCESS_STEPS, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res == 0u && Fail.Step == 1u && Fail.Space == RKG_VID_SP_VDPU121 && Fail.Off == RKG_VID_V121_INT &&
          Fail.Expect == 0xFFFFFFFFu && Fail.Last == 0xFFFFFFFFu && Fail.Polls == 1u,
          "vdp121 access guard: a 0x4dc reading of all ones fails the guard");
    Sim.V121[RKG_VID_V121_INT / 4u] = 0u;
    Res = RkgVidSeqRun(RkgVidV121SeqRstGuard, RKG_VID_V121_ACCESS_STEPS, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u, "vdp121 access guard: a 0x4dc reading of 0 passes");

    // 5.6 [board] Windows 运行中的读数：PD_VDPU 断电时"能否上电"拒绝；CLKSEL_CON(98) 与 GATE_CON(44) 两项本身符合。
    //    四个位逐个换掉，各自由对应的项拒绝；"能否访问"在 SOFTRST_CON(44) bit9 置起时拒绝
    memset(&V, 0, sizeof(V));
    V.Valid = 1u;
    V.Repair = 0xFFFF8003u;
    V.Idle = 0x00000FFEu;
    V.Sel98 = 0x00000021u;
    V.Sel99 = 0x00000160u;
    Check(RkgVidV121CanPowerOn(&V, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
          Chk.Off == RKG_VID_PMU_REPAIR && Chk.Val == 0xFFFF8003u,
          "[board] vdp121 power-on: 0x290 = 0xffff8003 has bit9 clear, refused at the pmu repair item first");
    Check((V.Sel98 & RKG_VID_V121_SEL98_MUX) == 0u && (V.Gate44 & RKG_VID_V121_ROOT_GATES) == 0u,
          "[board] vdp121 power-on: the CLKSEL_CON(98) = 0x21 and GATE_CON(44) = 0 items of the same readings hold");
    V.Repair = 0xFFFF8201u;
    Check(RkgVidV121CanPowerOn(&V, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_PMU_IDLE &&
          Chk.Val == 0x00000FFEu,
          "[board] vdp121 power-on: 0x120 = 0x00000ffe has bit8 set, refused at the pmu idle item");
    V.Repair = 0xFFFF8003u;
    V.Idle = 0x00000EFEu;
    Check(RkgVidV121CanPowerOn(&V, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_PMU_REPAIR,
          "vdp121 power-on: PD_VDPU off with the bus not idle is refused at the pmu repair item");
    V.Repair = 0xFFFF8201u;
    V.Gate44 = 0x00000004u;
    Check(RkgVidV121CanPowerOn(&V, &Chk) == 0u && Chk.Item == 3u && Chk.Off == RKG_VID_CRU_GATE44 &&
          Chk.Val == 0x00000004u,
          "vdp121 power-on: GATE_CON(44) bit2 closed is refused at the gate item");
    V.Gate44 = 0u;
    V.Sel98 = 0x00000080u;
    Check(RkgVidV121CanPowerOn(&V, &Chk) == 0u && Chk.Item == 4u && Chk.Off == RKG_VID_CRU_SEL98 &&
          Chk.Val == 0x00000080u,
          "vdp121 power-on: CLKSEL_CON(98) = 0x0080 selects another source and is refused at the select item");
    V.Sel98 = 0x00000021u;
    V.Rst44 = 0x00000300u;
    Check(RkgVidV121CanAccess(&V, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_CRU_RST44 && Chk.Val == 0x00000300u,
          "vdp121 access: SOFTRST_CON(44) bit9 held is refused, the reading 0x300 is written out");
    V.Rst44 = 0u;
    Check(RkgVidV121CanAccess(&V, &Chk) == 1u,
          "vdp121 access passes when the parent chain gates are open and no reset line is held");

    // 5.7 接上：[board] Windows 读数先跑公共段上电表（10 笔），此后低速段还没取；再跑 VDPU121 的上电表；
    //    最后按"低速段上电 → VDPU121 上电 → VDPU121 下电 → 低速段下电"的次序看每一步的门控终值
    Win = VidSnapWinRunning;
    VidSimInit(&Sim, &Win);
    Sim.CruEn = 1u;
    Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu,
          "[board] vdp121 setup: the common segment powers up from the windows readings (10 writes), "
          "GATE_CON(44) low half 0xfcaa");
    VidV121Snap(&Sim, &V);
    Check(RkgVidV121CanPowerOn(&V, &Chk) == 1u,
          "after the common segment alone the vdp121 power-on check passes");
    Check(RkgVidV121CanAccess(&V, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_CRU_GATE44,
          "the common segment alone leaves bits 1, 5 closed: access refused at GATE_CON(44) 0xfcaa");
    Res = RkgVidV121SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 13u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu,
          "vdp121 up without the low-speed segment leaves GATE_CON(44) at 0xfcaa");
    VidV121Snap(&Sim, &V);
    Check(RkgVidV121CanPowerOn(&V, &Chk) == 1u,
          "the power-on check still passes: it does not look at the low-speed bits");
    Check(RkgVidV121CanAccess(&V, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_CRU_GATE44,
          "access is still refused at GATE_CON(44): the closed bits are 1, 5, 8 and 9");
    Base = Sim.NWr;
    Res = RkgVidSeqRun(RkgVidVdpuLowSeqUp, RKG_VID_VDPU_LOW_SEQ_UP_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 1u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u) &&
          Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
          "low-speed up: one write 0x00220000, GATE_CON(44) becomes 0xfc88");
    Res = RkgVidV121SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
          "vdp121 up after the low-speed up keeps GATE_CON(44) at 0xfc88");
    VidV121Snap(&Sim, &V);
    Check(RkgVidV121CanAccess(&V, &Chk) == 1u,
          "after both segments are up the vdp121 registers pass the access check");
    Res = RkgVidV121SeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFF88u,
          "vdp121 down closes bits 8, 9 only: GATE_CON(44) becomes 0xff88, the low-speed gates stay held");
    Res = RkgVidSeqRun(RkgVidVdpuLowSeqDown, RKG_VID_VDPU_LOW_SEQ_DOWN_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFFAAu &&
          VidWrIs(&Sim, Sim.NWr - 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u),
          "the last low-speed put closes bits 1, 5: GATE_CON(44) becomes 0xffaa, bits 0 and 2 stay open");

    // 5.8 低速段的两张表各一笔；取放判定的八个输入
    Check(RKG_VID_VDPU_LOW_SEQ_UP_COUNT == 1u && RKG_VID_VDPU_LOW_SEQ_DOWN_COUNT == 1u &&
          RkgVidVdpuLowSeqUp[0].No == 1u && RkgVidVdpuLowSeqUp[0].Op == RKG_VID_SEQ_WRITE &&
          RkgVidVdpuLowSeqUp[0].Space == RKG_VID_SP_CRU && RkgVidVdpuLowSeqUp[0].Off == RKG_VID_CRU_GATE44 &&
          RkgVidVdpuLowSeqUp[0].Val == 0x00220000u && RkgVidVdpuLowSeqDown[0].Val == 0x00220022u,
          "low-speed tables: one GATE_CON(44) write each, open 0x00220000 and close 0x00220022");
    for (N = 0u; N < (uint32_t)(sizeof(LowCase) / sizeof(LowCase[0])); N++) {
      New = 0xFFFFFFFFu;
      Act = RkgVidVdpuLowStep(LowCase[N].Mask, LowCase[N].Bit, LowCase[N].Get, &New);
      Check(Act == LowCase[N].Act && New == LowCase[N].NewMask,
            "low-speed step %u: mask 0x%x %s 0x%x -> mask 0x%x table %u", N + 1u, LowCase[N].Mask,
            (LowCase[N].Get != 0u) ? "get" : "put", LowCase[N].Bit, New, Act);
    }

    // 5.9 写前通知的序列名：VDPU121 的下电表在上电这一趟里改称 v121-rollback；低速段的两张表各有名字
    Check(strcmp(RkgVidSeqStepName(RkgVidV121SeqNames, RKG_VID_V121_SEQ_NAMES, &RkgVidV121SeqDown[0], 1u,
                         "v121-power-on"), "v121-rollback") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidV121SeqNames, RKG_VID_V121_SEQ_NAMES, &RkgVidV121SeqDown[0], 0u,
                         "v121-power-off"), "v121-power-off") == 0,
          "vdp121: the power-off substep is \"v121-rollback\" while powering on and \"v121-power-off\" while "
          "powering off");
    Check(strcmp(RkgVidSeqStepName(RkgVidVdpuLowSeqNames, RKG_VID_VDPU_LOW_SEQ_NAMES, &RkgVidVdpuLowSeqUp[0], 0u,
                         "vdpu-low"), "vdpu-low-get") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidVdpuLowSeqNames, RKG_VID_VDPU_LOW_SEQ_NAMES, &RkgVidVdpuLowSeqDown[0], 0u,
                         "vdpu-low"), "vdpu-low-put") == 0,
          "low-speed: the get table is named \"vdpu-low-get\" and the put table \"vdpu-low-put\"");

    // 5.10 IOMMU 的 Bank：一组在 +0x800、强制复位；按它生成的打开分页表以强制复位四步开头，偏移都在组窗口内
    Check(RkgVidMmuBankV121.Space == RKG_VID_SP_VDPU121 && RkgVidMmuBankV121.Groups == 1u &&
          RkgVidMmuBankV121.ForceReset == 1u && RkgVidMmuBankV121.Base[0] == RKG_VID_V121_MMU_BASE,
          "vdp121 iommu bank: one group at +0x800, force reset before the open table");
    N = RkgVidMmuOnTable(&RkgVidMmuBankV121, RKG_VID_V121_MMU_GROUP, 0x1234u, Mmu);
    Check(N == RKG_VID_MMU_ON_STEPS_MAX && Mmu[0].No == RKG_VID_MMU_FR_NO_DUMMY &&
          Mmu[1].No == RKG_VID_MMU_FR_NO_CHECK && Mmu[2].No == RKG_VID_MMU_FR_NO_CMD &&
          Mmu[3].No == RKG_VID_MMU_FR_NO_DONE && Mmu[1].Op == RKG_VID_SEQ_POLL &&
          Mmu[3].Op == RKG_VID_SEQ_POLL_LONG && Mmu[0].Val == RKG_VID_MMU_FR_DUMMY &&
          Mmu[2].Val == RKG_VID_MMU_CMD_FORCE_RST && Mmu[0].Off == 0x800u && Mmu[1].Off == 0x800u &&
          Mmu[2].Off == 0x808u && Mmu[3].Off == 0x800u,
          "vdp121 iommu bank: the open table starts with the four force-reset steps (%u substeps)", N);
    for (N = 0u; N < RKG_VID_MMU_FR_STEPS; N++) {
      Check(Mmu[N].Space == RKG_VID_SP_VDPU121 && Mmu[N].Off >= 0x800u && Mmu[N].Off < 0x840u,
            "vdp121 iommu bank: force-reset substep %u is in the group window (offset 0x%03x)", N + 1u, Mmu[N].Off);
    }

    // 5.11 低速段的取与放（video_calc.h 的 RkgVidVdpuLowRun，video_hw.c 的 RkgVidVdpuLowGet / RkgVidVdpuLowPut 用
    //    同一份）：掩码 0 → VDPU121 取 → 再取 → 放 → 再放，另一组是合成单元先取、VDPU121 再取、VDPU121 先放、
    //    合成单元后放。动作、新掩码与写数逐个对照；表里的写值是上电与下电的两张表（上电一笔 0x00220000、下电一笔
    //    0x00220022），门控终值用 VID_SIM 的 CRU 写使能模型核
    {
      static const struct { uint32_t Mask; uint32_t Bit; uint32_t Get; uint32_t NewMask; uint32_t Act; uint32_t Writes; } RunCase[] = {
        /* 掩码、单元位、取 / 放、新掩码、要执行的动作、这一次的写数；0x20 = VDPU121，0x40 与 0x80 是合成单元 */
        { 0x00u, 0x20u, 1u, 0x20u, RKG_VID_VDPU_LOW_UP,   1u },
        { 0x20u, 0x20u, 1u, 0x20u, RKG_VID_VDPU_LOW_NONE, 0u },
        { 0x20u, 0x20u, 0u, 0x00u, RKG_VID_VDPU_LOW_DOWN, 1u },
        { 0x00u, 0x20u, 0u, 0x00u, RKG_VID_VDPU_LOW_NONE, 0u },
        { 0x00u, 0x40u, 1u, 0x40u, RKG_VID_VDPU_LOW_UP,   1u },
        { 0x40u, 0x20u, 1u, 0x60u, RKG_VID_VDPU_LOW_NONE, 0u },
        { 0x60u, 0x20u, 0u, 0x40u, RKG_VID_VDPU_LOW_NONE, 0u },
        { 0x40u, 0x40u, 0u, 0x00u, RKG_VID_VDPU_LOW_DOWN, 1u },
      };
      RKG_VID_VDPU_LOW_RUN Run;
      uint32_t             Mask = 0u;
      uint32_t             WrBase;

      VidSimInit(&Sim, &VidSnapWinRunning);
      Sim.CruEn = 1u;
      for (N = 0u; N < (uint32_t)(sizeof(RunCase) / sizeof(RunCase[0])); N++) {
        WrBase = Sim.NWr;
        memset(&Run, 0, sizeof(Run));
        Res = RkgVidVdpuLowRun(&VidSimCb, &Sim, Mask, RunCase[N].Bit, RunCase[N].Get, &Run);
        Check(Res == 1u && Run.Action == RunCase[N].Act && Run.Mask == RunCase[N].NewMask &&
              Sim.NWr == WrBase + RunCase[N].Writes,
              "low-speed run %u: mask 0x%x %s 0x%x -> mask 0x%x action %u, %u write(s)", N + 1u, Mask,
              (RunCase[N].Get != 0u) ? "get" : "put", RunCase[N].Bit, Run.Mask, Run.Action,
              Sim.NWr - WrBase);
        if (RunCase[N].Act == RKG_VID_VDPU_LOW_UP) {
          Check(VidWrIs(&Sim, WrBase, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u),
                "low-speed run %u: the get table writes GATE_CON(44) <- 0x00220000", N + 1u);
        } else if (RunCase[N].Act == RKG_VID_VDPU_LOW_DOWN) {
          Check(VidWrIs(&Sim, WrBase, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u),
                "low-speed run %u: the put table writes GATE_CON(44) <- 0x00220022", N + 1u);
        }
        Mask = Run.Mask;
      }
      // 上电表的写回核对失败（数据 bit1 翻成 1，读回不是期望的 0）：返回失败，掩码保持取之前的 0；失败点是第 1 步
      VidSimInit(&Sim, &VidSnapWinRunning);
      Sim.CruEn = 1u;
      Sim.CorruptWr = 1u;
      Sim.CorruptXor = 0x00000002u;
      memset(&Run, 0, sizeof(Run));
      Check(RkgVidVdpuLowRun(&VidSimCb, &Sim, 0u, 0x20u, 1u, &Run) == 0u && Run.Mask == 0u &&
            Run.Action == RKG_VID_VDPU_LOW_UP && Run.Seq.Step == 1u && Run.Seq.Space == RKG_VID_SP_CRU &&
            Run.Seq.Off == RKG_VID_CRU_GATE44 && Run.Seq.Expect == 0u,
            "low-speed run: a failed up table keeps the mask at 0 and reports step 1 of GATE_CON(44)");

      // 5.12 写前通知的 CB 选择：VDPU121 实际用的 RkgVidSeqCbCru（BeforeMask 多一位 CRU）在上电表的三笔、下电表
      //    的一笔与低速段上电表的一笔写之前各调一次 BeforeWr；NotifyPos 记的是通知时已完成的写数，0、1、2 证明
      //    通知在每一笔写之前。通用 VidSimCb 的同三笔仍是 0 次（5.2 已核）
      VidSimInit(&Sim, &VidSnapWinRunning);
      Sim.CruEn = 1u;
      Res = RkgVidV121SeqPowerOn(&VidSimCbCru, &Sim, &Fail, &Roll);
      Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 3u && Sim.Notify == 3u &&
            Sim.NotifyPos[0] == 0u && Sim.NotifyPos[1] == 1u && Sim.NotifyPos[2] == 2u,
            "vdp121 cr cb: the three power-on writes each get one before-write notify (notify at writes 0, 1, 2; "
            "%u notify, %u write)", Sim.Notify, Sim.NWr);
      Base = Sim.NWr;
      Res = RkgVidV121SeqPowerOff(&VidSimCbCru, &Sim, &Fail);
      Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == Base + 1u && Sim.Notify == 4u && Sim.NotifyPos[3] == Base,
            "vdp121 cr cb: the single power-off write gets one before-write notify (res %u, notify %u)", Res,
            Sim.Notify);
      VidSimInit(&Sim, &VidSnapWinRunning);
      Sim.CruEn = 1u;
      memset(&Run, 0, sizeof(Run));
      Res = RkgVidVdpuLowRun(&VidSimCbCru, &Sim, 0u, 0x20u, 1u, &Run);
      Check(Res == 1u && Run.Action == RKG_VID_VDPU_LOW_UP && Sim.NWr == 1u && Sim.Notify == 1u &&
            Sim.NotifyPos[0] == 0u,
            "low-speed cr cb: the single up-table write gets one before-write notify (notify %u)", Sim.Notify);
    }
  }

  // 6. rkjpegd（纯逻辑 video_jpgd_calc.h）：快照表、两项判定、产品号判定、上电与下电两张表、软复位表与 CRU 复位表、
  //    一组 IOMMU 的 Bank、写前通知的序列名。模拟寄存器用 VID_SIM 的 Jpg 窗口（0x004、0x008）与 CRU；CRU 的写按高
  //    16 位写使能只改那几位（CruEn = 1），起点取开发板实测的 Windows 运行中读数（GATE_CON(44)、GATE_CON(45)、
  //    SOFTRST_CON(44)、SOFTRST_CON(45) 为 0，0x290 = 0xffff8003、0x120 = 0x00000ffe、CLKSEL_CON(99) = 0x0160）
  {
    RKG_VID_JPGD_SNAP J;
    RKG_VID_V121_SNAP V;
    VID_SIM           Sim;
    RKG_VID_CHK       Chk;
    RKG_VID_SEQ_FAIL  Roll;
    RKG_VID_SEQ_STEP  Mmu[RKG_VID_MMU_ON_STEPS_MAX];
    uint32_t          Rec[RKG_VID_REC_JPGD + 1u];
    uint32_t          Base;

    // 6.1 快照：Valid 之后是 0x290、0x120 与六个 CRU 寄存器，按结构的声明次序读
    memset(&J, 0, sizeof(J));
    RkgVidSnapRdTab(&VidTagCb, NULL, RkgVidJpgdSnapRegs, RKG_VID_JPGD_SNAP_REGS, (uint32_t *)(void *)&J);
    Check(J.Valid == 1u && J.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR) &&
          J.Idle == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_IDLE) &&
          J.Sel98 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL98) &&
          J.Sel99 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL99) &&
          J.Gate44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE44) &&
          J.Gate45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE45) &&
          J.Rst44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST44) &&
          J.Rst45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_JPGD_RST45) &&
          sizeof(RKG_VID_JPGD_SNAP) == 9u * sizeof(uint32_t) && RKG_VID_JPGD_SNAP_REGS == 8u,
          "rkjpegd snapshot table: the two pmu and six cru registers land in their own fields");

    // 6.2 上电表五笔、下电表两笔（都是 CRU 的写）。通用 CB 的 BeforeMask 只含 PMU 与 vdec0：这三组表不调 BeforeWr
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Res = RkgVidJpgdSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 5u && Sim.Notify == 0u,
          "rkjpegd power-on: 5 cru writes and no before-write notify (res %u)", Res);
    Check(VidWrIs(&Sim, 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880088u) &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880000u) &&
          VidWrIs(&Sim, 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C0000u) &&
          VidWrIs(&Sim, 4u, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, 0x000C0000u),
          "rkjpegd power-on table: gate 45 close 0x000c000c, gate 44 close 0x00880088, gate 44 open 0x00880000, "
          "gate 45 open 0x000c0000, then SOFTRST_CON(45) 0x000c0000");
    Res = RkgVidJpgdSeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 7u &&
          VidWrIs(&Sim, 5u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x000C000Cu) &&
          VidWrIs(&Sim, 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00880088u),
          "rkjpegd power-off table: two writes closing bits 2, 3 (the unit) and then bits 3, 7 (the parents) "
          "(res %u)", Res);

    // 6.3 CRU 复位表：拉住、延时 5 µs、撤销、清 0x004
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Rec[0] = 0u;
    Rec[RKG_VID_REC_JPGD] = 0u;
    Sim.Delay5 = 0u;
    Res = RkgVidJpgdSeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res != 0u && Sim.NWr == 3u && Sim.Delay5 == 1u &&
          VidWrIs(&Sim, 0u, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, 0x000C000Cu) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, 0x000C0000u) &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0x00000000u),
          "rkjpegd cru reset table: hold 0x000c000c, delay 5 us, release 0x000c0000, then 0x004 <- 0");
    // 6.3a 拉住的读回不符（第 1 步）与撤销的读回不符（第 3 步）：入口补写一笔撤销 0x000C0000，bit2、3 回到 0，
    //      不再写 0x004
    Base = Sim.NWr;
    Sim.CorruptWr = Base + 1u;
    Sim.CorruptXor = RKG_VID_JPGD_RST45_BITS;
    Res = RkgVidJpgdSeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 1u && Fail.Off == RKG_VID_JPGD_RST45 && Sim.NWr == Base + 2u &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, RKG_VID_JPGD_RST45_REL) &&
          (Sim.Cru[RKG_VID_JPGD_RST45 / 4u] & RKG_VID_JPGD_RST45_BITS) == 0u,
          "rkjpegd cru reset: a failed hold read-back stops at step 1 and adds one release write (bits 2, 3 back "
          "to 0)");
    Base = Sim.NWr;
    Sim.CorruptWr = Base + 2u;
    Sim.CorruptXor = RKG_VID_JPGD_RST45_BITS;
    Res = RkgVidJpgdSeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 3u && Fail.Off == RKG_VID_JPGD_RST45 && Sim.NWr == Base + 3u &&
          VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_JPGD_RST45, RKG_VID_JPGD_RST45_REL) &&
          (Sim.Cru[RKG_VID_JPGD_RST45 / 4u] & RKG_VID_JPGD_RST45_BITS) == 0u,
          "rkjpegd cru reset: a failed release read-back stops at step 3 and adds one release write (bits 2, 3 back "
          "to 0)");
    Sim.CorruptWr = 0u;

    // 6.4 软复位：0x004 读 0（单元空闲），第 3 次轮询读起 bit14 为 1。两个 1 µs 延时证明轮询读了 3 次
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    VidSimFreezeSkip(&Sim, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_RDY, 4u);
    Res = RkgVidJpgdSeqSoftReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 1u && Sim.NWr == 3u && Sim.Delay1 == 2u &&
          VidWrIs(&Sim, 0u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_SYS, RKG_VID_JPGD_FORCE_RST) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_EN) &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0x00000000u) &&
          Sim.Jpg[RKG_VID_JPGD_INT / 4u] == 0u,
          "rkjpegd soft reset: idle unit gets 0x008 <- 0x00020000, 0x004 <- 0x20, 3 poll reads, then 0x004 <- 0");

    // 6.5 软复位：0x004 读 0x1（单元正在运行），0x008 一笔都不写，0x004 ← 0x21
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Sim.Jpg[RKG_VID_JPGD_INT / 4u] = RKG_VID_JPGD_START;
    VidSimFreezeSkip(&Sim, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_RDY, 2u);
    Res = RkgVidJpgdSeqSoftReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 1u && Sim.NWr == 2u &&
          VidWrIs(&Sim, 0u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_START | RKG_VID_JPGD_SOFT_EN) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0x00000000u) &&
          Sim.Jpg[RKG_VID_JPGD_SYS / 4u] == 0u,
          "rkjpegd soft reset: a running unit (0x004 bit0 set) skips 0x008 and writes 0x004 <- 0x21");

    // 6.6 软复位：bit14 一直为 0，停在轮询那一步，上限 100 次；失败之后补写收尾的 0x004 ← 0
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Res = RkgVidJpgdSeqSoftReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 4u && Fail.Space == RKG_VID_SP_JPEGD && Fail.Off == RKG_VID_JPGD_INT &&
          Fail.Expect == RKG_VID_JPGD_SOFT_RDY && Fail.Last == RKG_VID_JPGD_SOFT_EN &&
          Fail.Polls == RKG_VID_JPGD_RST_POLLS && Sim.NWr == 3u &&
          VidWrIs(&Sim, 0u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_SYS, RKG_VID_JPGD_FORCE_RST) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_SOFT_EN) &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0x00000000u) &&
          Sim.Jpg[RKG_VID_JPGD_INT / 4u] == 0u,
          "rkjpegd soft reset: bit14 never set fails at step 4 after %u polls; the entry then writes the closing "
          "0x004 <- 0 (3 writes, the failure step is kept)", Fail.Polls);

    // 6.6a 单元正在运行（0x004 读 0x1）且 bit14 一直为 0：0x008 一笔都不写，0x004 ← 0x21，失败之后补写 0x004 ← 0
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Sim.Jpg[RKG_VID_JPGD_INT / 4u] = RKG_VID_JPGD_START;
    Res = RkgVidJpgdSeqSoftReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 4u && Sim.NWr == 2u &&
          VidWrIs(&Sim, 0u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, RKG_VID_JPGD_START | RKG_VID_JPGD_SOFT_EN) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0x00000000u) &&
          Sim.Jpg[RKG_VID_JPGD_SYS / 4u] == 0u && Sim.Jpg[RKG_VID_JPGD_INT / 4u] == 0u,
          "rkjpegd soft reset: a running unit times out at step 4 too, and the closing 0x004 <- 0 is written "
          "(2 writes, 0x008 untouched)");

    // 6.7 产品号判定：同族且小于 0xdb1f0006 的收，其余拒
    {
      static const struct { uint32_t Id; uint32_t Ok; } IdCase[] = {
        { 0xDB1F0005u, 1u }, { 0xDB1F0004u, 1u }, { 0xDB1F0006u, 0u }, { 0xDB1F0100u, 0u },
        { 0xFFFFFFFFu, 0u }, { 0x00000000u, 0u }, { 0xDB1E0005u, 0u },
      };

      Bad = 0u;
      for (N = 0u; N < (uint32_t)(sizeof(IdCase) / sizeof(IdCase[0])); N++) {
        if (RkgVidJpgdIdOk(IdCase[N].Id) != IdCase[N].Ok) {
          Bad++;
        }
      }
      Check(Bad == 0u, "rkjpegd product number: 0xdb1f0005 and 0xdb1f0004 accepted; 0xdb1f0006, 0xdb1f0100, "
            "0xffffffff, 0 and 0xdb1e0005 refused (%u differ)", Bad);
    }

    // 6.8 [board] Windows 运行中的读数：PD_VDPU 断电时"能否上电"拒绝；PD_VDPU 上电且撤出空闲之后，
    //    CLKSEL_CON(99) = 0x0160（SPLL ÷1 = 702 MHz）由选源那一项拒绝。"能否访问"在两根复位线置起时各拒绝一次
    memset(&J, 0, sizeof(J));
    J.Valid = 1u;
    J.Repair = 0xFFFF8003u;
    J.Idle = 0x00000FFEu;
    J.Sel98 = 0x00000021u;
    J.Sel99 = 0x00000160u;
    Check(RkgVidJpgdCanPowerOn(&J, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
          Chk.Off == RKG_VID_PMU_REPAIR && Chk.Val == 0xFFFF8003u,
          "[board] rkjpegd power-on: 0x290 = 0xffff8003 has bit9 clear, refused at the pmu repair item first");
    J.Repair = 0xFFFF8201u;
    J.Idle = 0x00000EFEu;
    Check(RkgVidJpgdCanPowerOn(&J, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_CRU_SEL99 && Chk.Val == 0x00000160u,
          "[board] rkjpegd power-on: with PD_VDPU up and out of idle, CLKSEL_CON(99) = 0x0160 is refused at the "
          "select item");
    J.Sel99 = 0x00000101u;
    J.Gate44 = 0x00000004u;
    Check(RkgVidJpgdCanPowerOn(&J, &Chk) == 0u && Chk.Item == 3u && Chk.Off == RKG_VID_CRU_GATE44 &&
          Chk.Val == 0x00000004u,
          "rkjpegd power-on: GATE_CON(44) bit2 closed is refused at the gate item");
    J.Gate44 = 0u;
    J.Rst45 = 0x00000008u;
    Check(RkgVidJpgdCanAccess(&J, &Chk) == 0u && Chk.Item == 5u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_JPGD_RST45 && Chk.Val == 0x00000008u,
          "rkjpegd access: SOFTRST_CON(45) bit3 held is refused, the reading 0x8 is written out");
    J.Rst45 = 0u;
    J.Rst44 = 0x00000080u;
    Check(RkgVidJpgdCanAccess(&J, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_CRU_RST44 && Chk.Val == 0x00000080u,
          "rkjpegd access: SOFTRST_CON(44) bit7 held is refused, the reading 0x80 is written out");
    J.Rst44 = 0u;
    Check(RkgVidJpgdCanAccess(&J, &Chk) == 1u,
          "rkjpegd access passes when the parent chain gates are open and no reset line is held");

    // 6.9 接上：[board] Windows 读数先跑公共段上电表，此后"能否上电"通过而"能否访问"在 GATE_CON(44) bit3 拒绝；
    //    再跑 rkjpegd 的上电表与下电表，看两组门控的终值
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu && Sim.Cru[RKG_VID_CRU_SEL99 / 4u] == 0x0101u,
          "[board] rkjpegd setup: the common segment powers up from the windows readings, GATE_CON(44) 0xfcaa, "
          "GATE_CON(45) 0x01bf, CLKSEL_CON(99) 0x0101");
    VidJpgdSnap(&Sim, &J);
    Check(RkgVidJpgdCanPowerOn(&J, &Chk) == 1u,
          "after the common segment alone the rkjpegd power-on check passes");
    Check(RkgVidJpgdCanAccess(&J, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_CRU_GATE44,
          "the common segment alone leaves bits 3, 7 closed: access refused at GATE_CON(44) 0xfcaa");
    Res = RkgVidJpgdSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC22u &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01B3u,
          "rkjpegd up clears its four gates: GATE_CON(44) 0xfc22, GATE_CON(45) 0x01b3");
    VidJpgdSnap(&Sim, &J);
    Check(RkgVidJpgdCanAccess(&J, &Chk) == 1u,
          "after its own up table the rkjpegd registers pass the access check");
    Res = RkgVidJpgdSeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu,
          "rkjpegd down closes its four gates again: GATE_CON(44) 0xfcaa, GATE_CON(45) 0x01bf");

    // 6.10 接上：公共段之后先取低速段、再跑 VDPU121 的上电表，再跑 rkjpegd 的上电表与下电表：
    //     GATE_CON(44) 0xfc88 → 0xfc00 → 0xfc88，VDPU121 的"能否访问"在两步之后都通过
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    (void)RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Base = Sim.NWr;
    Rec[0] = 0u;
    Rec[RKG_VID_REC_VDPU] = 0u;
    Rec[RKG_VID_REC_RKVDEC0] = 0u;
    Res = RkgVidSeqRun(RkgVidVdpuLowSeqUp, RKG_VID_VDPU_LOW_SEQ_UP_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 1u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
          "rkjpegd setup with the low-speed segment: one write 0x00220000, GATE_CON(44) 0xfc88");
    Res = RkgVidV121SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
          "vdp121 up after the low-speed up keeps GATE_CON(44) at 0xfc88");
    VidV121Snap(&Sim, &V);
    Check(RkgVidV121CanAccess(&V, &Chk) == 1u,
          "the vdp121 registers pass the access check before the rkjpegd gates open");
    Res = RkgVidJpgdSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC00u &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01B3u,
          "rkjpegd up with vdp121 up: GATE_CON(44) 0xfc00, GATE_CON(45) 0x01b3");
    VidV121Snap(&Sim, &V);
    Check(RkgVidV121CanAccess(&V, &Chk) == 1u,
          "with the rkjpegd gates open the vdp121 registers still pass the access check");
    VidJpgdSnap(&Sim, &J);
    Check(RkgVidJpgdCanAccess(&J, &Chk) == 1u,
          "with the vdp121 and low-speed gates open the rkjpegd registers pass the access check");
    Res = RkgVidJpgdSeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu,
          "rkjpegd down leaves the vdp121 and low-speed gates alone: GATE_CON(44) 0xfc88, GATE_CON(45) 0x01bf");

    // 6.11 一组 IOMMU 的 Bank：一组在 +0x480、强制复位；按它生成的打开分页表以强制复位四步开头，偏移都在组窗口内
    Check(RkgVidMmuBankJpgd.Space == RKG_VID_SP_JPEGD && RkgVidMmuBankJpgd.Groups == 1u &&
          RkgVidMmuBankJpgd.ForceReset == 1u && RkgVidMmuBankJpgd.Base[0] == RKG_VID_JPGD_MMU_BASE,
          "rkjpegd iommu bank: one group at +0x480, force reset before the open table");
    N = RkgVidMmuOnTable(&RkgVidMmuBankJpgd, RKG_VID_JPGD_MMU_GROUP, 0x1234u, Mmu);
    Check(N == RKG_VID_MMU_ON_STEPS_MAX && Mmu[0].No == RKG_VID_MMU_FR_NO_DUMMY &&
          Mmu[1].No == RKG_VID_MMU_FR_NO_CHECK && Mmu[2].No == RKG_VID_MMU_FR_NO_CMD &&
          Mmu[3].No == RKG_VID_MMU_FR_NO_DONE && Mmu[1].Op == RKG_VID_SEQ_POLL &&
          Mmu[3].Op == RKG_VID_SEQ_POLL_LONG && Mmu[0].Val == RKG_VID_MMU_FR_DUMMY &&
          Mmu[2].Val == RKG_VID_MMU_CMD_FORCE_RST && Mmu[0].Off == 0x480u && Mmu[1].Off == 0x480u &&
          Mmu[2].Off == 0x488u && Mmu[3].Off == 0x480u,
          "rkjpegd iommu bank: the open table starts with the four force-reset steps (%u substeps)", N);
    for (N = 0u; N < RKG_VID_MMU_FR_STEPS; N++) {
      Check(Mmu[N].Space == RKG_VID_SP_JPEGD && Mmu[N].Off >= 0x480u && Mmu[N].Off < 0x4C0u,
            "rkjpegd iommu bank: force-reset substep %u is in the group window (offset 0x%03x)", N + 1u, Mmu[N].Off);
    }

    // 6.12 写前通知的序列名：下电表在上电这一趟里改称 jpgd-rollback，下电序列里保持 jpgd-power-off
    Check(strcmp(RkgVidSeqStepName(RkgVidJpgdSeqNames, RKG_VID_JPGD_SEQ_NAMES, &RkgVidJpgdSeqDown[0], 1u,
                         "jpgd-power-on"), "jpgd-rollback") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidJpgdSeqNames, RKG_VID_JPGD_SEQ_NAMES, &RkgVidJpgdSeqDown[0], 0u,
                         "jpgd-power-off"), "jpgd-power-off") == 0,
          "rkjpegd: the power-off substeps are \"jpgd-rollback\" while powering on and \"jpgd-power-off\" while "
          "powering off");
  }

  // 7. VEPU121 四核（纯逻辑 video_jpege_calc.h）：按核号的表、快照、两项判定、每核的上下电表与 CRU 复位表、
  //    通路核对、四组 IOMMU 的 Bank 与中断认领判定。模拟寄存器用 VID_SIM 的 Jpe 四块窗口与 CRU；CRU 的写按高
  //    16 位写使能只改那几位（CruEn = 1），起点取开发板实测的 Windows 运行中读数（GATE_CON(44)、GATE_CON(45)、
  //    SOFTRST_CON(44)、SOFTRST_CON(45) 为 0，0x290 = 0xffff8003、0x120 = 0x00000ffe、CLKSEL_CON(98) = 0x21）
  {
    static const struct {
      uint32_t Core; uint32_t GateReg; uint32_t GateClose; uint32_t GateOpen; uint32_t RstReg; uint32_t RstOpen;
    } UpCase[RKG_VID_JPEGE_CORES] = {
      /* 核、门控寄存器、关门控写值、开门控写值、复位寄存器、撤销复位写值 */
      { 0u, RKG_VID_CRU_GATE44, 0x0C000C00u, 0x0C000000u, RKG_VID_CRU_RST44, 0x0C000000u },
      { 1u, RKG_VID_CRU_GATE44, 0x30003000u, 0x30000000u, RKG_VID_CRU_RST44, 0x30000000u },
      { 2u, RKG_VID_CRU_GATE44, 0xC000C000u, 0xC0000000u, RKG_VID_CRU_RST44, 0xC0000000u },
      { 3u, RKG_VID_CRU_GATE45, 0x00030003u, 0x00030000u, RKG_VID_JPEGE_RST45, 0x00030000u },
    };
    static const struct { uint32_t Status; uint32_t Claim; } ClaimCase[] = {
      /* 0x1B4 的读数、是否认领 */
      { 0x00000000u, 0u }, { 0x00001400u, 0u }, { 0x00001403u, 1u }, { 0x00011405u, 1u },
      { 0x00001441u, 1u }, { 0x00000001u, 1u },
    };
    static const char *const RollNames[RKG_VID_JPEGE_CORES] = {
      "jpe0-rollback", "jpe1-rollback", "jpe2-rollback", "jpe3-rollback"
    };
    static const uint32_t UpG44[RKG_VID_JPEGE_CORES] = { 0xF088u, 0xC088u, 0x0088u, 0x0088u };
    VID_SIM           Sim;
    VID_SNAP_IN       Win;
    RKG_VID_JPE_SNAP  J;
    RKG_VID_CHK       Chk;
    RKG_VID_SEQ_FAIL  Roll;
    RKG_VID_SEQ_STEP  Mmu[RKG_VID_MMU_ON_STEPS_MAX];
    uint32_t          Rec[RKG_VID_REC_COUNT + 1u];
    uint32_t          G44;
    uint32_t          G45;
    uint32_t          Want44;
    uint32_t          Want45;
    uint32_t          Base;
    uint32_t          K;
    char              Tag[16];

    // 7.1 按核号的表：四个寄存器组、本核的门控与复位寄存器及其掩码、两路中断索引、日志单元名与四张表的子步数；
    //    掩码两两不相交，与公共段 0x0005、低速段 0x0022、VDPU121 0x0300、rkjpegd 0x0088（GATE_CON(44)）与
    //    0x000C（GATE_CON(45)）也不相交
    Check(RKG_VID_JPEGE_CORES == 4u && RKG_VID_SP_JPEGE0 == RKG_VID_SP_JPEGD + 1u &&
          RKG_VID_SP_JPEGE3 == RKG_VID_SP_JPEGE0 + 3u,
          "the four cores take register groups 10 to 13, right after rkjpegd's group 9");
    G44 = 0x0005u | 0x0022u | 0x0300u | 0x0088u;
    G45 = 0x000Cu;
    Bad = 0u;
    for (N = 0u; N < RKG_VID_JPEGE_CORES; N++) {
      const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[N];

      snprintf(Tag, sizeof(Tag), "jpe%u ", N);
      Want44 = (C->GateReg == RKG_VID_CRU_GATE44) ? C->GateMask : 0u;
      Want45 = (C->GateReg == RKG_VID_CRU_GATE45) ? C->GateMask : 0u;
      if (C->Space != RKG_VID_SP_JPEGE0 + N || C->GateReg != UpCase[N].GateReg ||
          C->GateMask != (UpCase[N].GateClose & 0xFFFFu) || C->RstReg != UpCase[N].RstReg ||
          C->RstMask != C->GateMask || C->Irq != 16u + 2u * N || C->IrqMmu != 17u + 2u * N ||
          strcmp(C->Tag, Tag) != 0 || C->SeqUpCount != RKG_VID_JPEGE_SEQ_UP_STEPS ||
          C->SeqDownCount != RKG_VID_JPEGE_SEQ_DOWN_STEPS || C->SeqGuardCount != RKG_VID_JPEGE_GUARD_STEPS ||
          C->SeqCruRstCount != RKG_VID_JPEGE_CRU_RST_STEPS ||
          (G44 & Want44) != 0u || (G45 & Want45) != 0u ||
          C->AccGate44 != (0x0005u | 0x0022u | Want44) || C->AccGate45 != Want45 ||
          C->AccRst44 != (0x0070u | Want44) || C->AccRst45 != Want45) {
        Bad++;
      }
      G44 |= Want44;
      G45 |= Want45;
    }
    Check(Bad == 0u && G44 == 0xFFAFu && G45 == 0x000Fu,
          "the per-core table: four register groups, own gates 0x%04x and 0x%04x, irq 16/18/20/22, tags jpe0..3;"
          " masks pairwise disjoint and disjoint from the common, low-speed, vdp121 and jpegd bits (%u differ)",
          G44, G45, Bad);

    // 7.2 快照：Valid 之后是 0x290、0x120 与四个 CRU 寄存器，按结构的声明次序读
    memset(&J, 0, sizeof(J));
    RkgVidSnapRdTab(&VidTagCb, NULL, RkgVidJpeSnapRegs, RKG_VID_JPEGE_SNAP_REGS, (uint32_t *)(void *)&J);
    Check(J.Valid == 1u && J.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR) &&
          J.Idle == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_IDLE) &&
          J.Sel98 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL98) &&
          J.Gate44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE44) &&
          J.Gate45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE45) &&
          J.Rst44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST44) &&
          J.Rst45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_JPEGE_RST45) &&
          sizeof(RKG_VID_JPE_SNAP) == 8u * sizeof(uint32_t) && RKG_VID_JPEGE_SNAP_REGS == 7u,
          "jpe snapshot table: the two pmu and five cru registers land in their own fields");

    // 7.3 每核的上电表三笔、下电表一笔（都是 CRU 的写）。这里用通用 CB（BeforeMask 只含 PMU 与 vdec0）：
    //    这些写不调 BeforeWr
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    for (N = 0u; N < RKG_VID_JPEGE_CORES; N++) {
      Base = Sim.NWr;
      Res = RkgVidJpeSeqPowerOn(N, &VidSimCb, &Sim, &Fail, &Roll);
      Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == Base + 3u &&
            VidWrIs(&Sim, Base, RKG_VID_SP_CRU, UpCase[N].GateReg, UpCase[N].GateClose) &&
            VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, UpCase[N].GateReg, UpCase[N].GateOpen) &&
            VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, UpCase[N].RstReg, UpCase[N].RstOpen),
            "core %u power-on table: 0x%03x <- 0x%08x, <- 0x%08x, then 0x%03x <- 0x%08x", N, UpCase[N].GateReg,
            UpCase[N].GateClose, UpCase[N].GateOpen, UpCase[N].RstReg, UpCase[N].RstOpen);
      Base = Sim.NWr;
      Res = RkgVidJpeSeqPowerOff(N, &VidSimCb, &Sim, &Fail);
      Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == Base + 1u &&
            VidWrIs(&Sim, Base, RKG_VID_SP_CRU, UpCase[N].GateReg, UpCase[N].GateClose),
            "core %u power-off table: one write closing its two gates (0x%08x)", N, UpCase[N].GateClose);
    }

    // 7.4 核 1 的 CRU 复位表：0x19C <- 0、延时 5 µs、0xAB0 <- 0x30003000、延时 5 µs、0xAB0 <- 0x30000000、
    //    0x1B4 <- 0x00000200。写窗口的两笔用核 1 的寄存器组，CRU 两笔只覆盖 bit12、13
    Base = Sim.NWr;
    Sim.Delay5 = 0u;
    Res = RkgVidJpeSeqCruReset(1u, &VidSimCbCru, &Sim, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 4u && Sim.Delay5 == 2u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_JPEGE1, RKG_VID_JPEGE_ENC_EN, 0x00000000u) &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x30003000u) &&
          VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x30000000u) &&
          VidWrIs(&Sim, Base + 3u, RKG_VID_SP_JPEGE1, RKG_VID_JPEGE_INT, 0x00000200u),
          "core 1 cru reset table: 0x19c <- 0, 5 us, 0xab0 <- 0x30003000, 5 us, 0xab0 <- 0x30000000,"
          " 0x1b4 <- 0x200");
    // 7.4a 拉住的读回不符（第 3 步）与撤销的读回不符（第 5 步）：入口按第 5 步的写值补写一笔撤销 0x30000000，
    //      bit12、13 回到 0，不再写 0x1B4
    Base = Sim.NWr;
    Sim.CorruptWr = Base + 2u;
    Sim.CorruptXor = 0x00003000u;
    Res = RkgVidJpeSeqCruReset(1u, &VidSimCbCru, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 3u && Fail.Off == RKG_VID_CRU_RST44 && Sim.NWr == Base + 3u &&
          VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x30000000u) &&
          (Sim.Cru[RKG_VID_CRU_RST44 / 4u] & 0x00003000u) == 0u,
          "core 1 cru reset: a failed hold read-back stops at step 3 and adds one release write (bits 12, 13 back "
          "to 0)");
    Base = Sim.NWr;
    Sim.CorruptWr = Base + 3u;
    Sim.CorruptXor = 0x00003000u;
    Res = RkgVidJpeSeqCruReset(1u, &VidSimCbCru, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 5u && Fail.Off == RKG_VID_CRU_RST44 && Sim.NWr == Base + 4u &&
          VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_RST44, 0x30000000u) &&
          (Sim.Cru[RKG_VID_CRU_RST44 / 4u] & 0x00003000u) == 0u,
          "core 1 cru reset: a failed release read-back stops at step 5 and adds one release write (bits 12, 13 "
          "back to 0)");
    Sim.CorruptWr = 0u;

    // 7.5 通路核对表：0x1B4 读出全 1 时失败，读 0 时通过
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.Jpe[1u][RKG_VID_JPEGE_INT / 4u] = 0xFFFFFFFFu;
    Res = RkgVidJpeSeqGuard(1u, &VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 1u && Fail.Space == RKG_VID_SP_JPEGE1 && Fail.Off == RKG_VID_JPEGE_INT &&
          Fail.Last == 0xFFFFFFFFu && Fail.Polls == 1u,
          "core 1 access guard: a 0x1b4 reading of all ones fails the guard");
    Sim.Jpe[1u][RKG_VID_JPEGE_INT / 4u] = 0u;
    Check(RkgVidJpeSeqGuard(1u, &VidSimCb, &Sim, &Fail) != 0u,
          "core 1 access guard: a 0x1b4 reading of 0 passes");

    // 7.6 [board] Windows 运行中的读数：PD_VDPU 断电时"能否上电"拒绝，第一个字段是 0x290 bit9；四个项逐个
    //    换掉，各自由对应的项拒绝
    memset(&J, 0, sizeof(J));
    J.Valid = 1u;
    J.Repair = 0xFFFF8003u;
    J.Idle = 0x00000FFEu;
    J.Sel98 = 0x00000021u;
    Check(RkgVidJpeCanPowerOn(&J, &Chk) == 0u && Chk.Item == 2u && Chk.Space == RKG_VID_SP_PMU &&
          Chk.Off == RKG_VID_PMU_REPAIR && Chk.Val == 0xFFFF8003u,
          "[board] jpe power-on: 0x290 = 0xffff8003 has bit9 clear, refused at the pmu repair item first");
    Check((J.Sel98 & RKG_VID_JPEGE_SEL98_MUX) == 0u && (J.Gate44 & RKG_VID_JPEGE_ROOT_GATES) == 0u,
          "[board] jpe power-on: the CLKSEL_CON(98) = 0x21 and GATE_CON(44) = 0 items of the same readings hold");
    J.Repair = 0xFFFF8201u;
    Check(RkgVidJpeCanPowerOn(&J, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_PMU_IDLE &&
          Chk.Val == 0x00000FFEu,
          "[board] jpe power-on: 0x120 = 0x00000ffe has bit8 set, refused at the pmu idle item");
    J.Repair = 0xFFFF8003u;
    J.Idle = 0x00000EFEu;
    Check(RkgVidJpeCanPowerOn(&J, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_PMU_REPAIR,
          "jpe power-on: PD_VDPU off with the bus not idle is refused at the pmu repair item");
    J.Repair = 0xFFFF8201u;
    J.Gate44 = 0x00000004u;
    Check(RkgVidJpeCanPowerOn(&J, &Chk) == 0u && Chk.Item == 3u && Chk.Off == RKG_VID_CRU_GATE44 &&
          Chk.Val == 0x00000004u,
          "jpe power-on: GATE_CON(44) bit2 closed is refused at the gate item");
    J.Gate44 = 0u;
    J.Sel98 = 0x00000080u;
    Check(RkgVidJpeCanPowerOn(&J, &Chk) == 0u && Chk.Item == 4u && Chk.Off == RKG_VID_CRU_SEL98 &&
          Chk.Val == 0x00000080u,
          "jpe power-on: CLKSEL_CON(98) = 0x0080 selects another source and is refused at the select item");

    // 7.7 接上：[board] Windows 读数先跑公共段上电表，此后低速段还没取；再取低速段，然后依次跑核 0～3 的上电表；
    //    跑一次 VDPU121 的上电与下电（新表只写 bit8、9），最后核 3～0 下电、低速段下电
    Win = VidSnapWinRunning;
    VidSimInit(&Sim, &Win);
    Sim.CruEn = 1u;
    Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u &&
          Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu,
          "[board] jpe setup: the common segment powers up from the windows readings (10 writes),"
          " GATE_CON(44) low half 0xfcaa, GATE_CON(45) 0x01bf");
    VidJpeSnap(&Sim, &J);
    Check(RkgVidJpeCanPowerOn(&J, &Chk) == 1u,
          "after the common segment alone the jpe power-on check passes");
    Check(RkgVidJpeCanAccess(&J, 0u, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_CRU_GATE44 &&
          Chk.Val == 0xFCAAu,
          "the common segment alone leaves bits 1, 5 closed: core 0 refused at GATE_CON(44) 0xfcaa");
    Base = Sim.NWr;
    Res = RkgVidSeqRun(RkgVidVdpuLowSeqUp, RKG_VID_VDPU_LOW_SEQ_UP_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 1u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220000u) &&
          Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
          "low-speed up: one write 0x00220000, GATE_CON(44) becomes 0xfc88");
    VidJpeSnap(&Sim, &J);
    Check(RkgVidJpeCanAccess(&J, 0u, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_CRU_GATE44 &&
          Chk.Val == 0xFC88u,
          "after the low-speed up core 0 is still refused, first closed bit 10 of GATE_CON(44) 0xfc88");
    for (N = 0u; N < RKG_VID_JPEGE_CORES; N++) {
      Res = RkgVidJpeSeqPowerOn(N, &VidSimCb, &Sim, &Fail, &Roll);
      VidJpeSnap(&Sim, &J);
      Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == UpG44[N] &&
            RkgVidJpeCanAccess(&J, N, &Chk) == 1u,
            "core %u up: GATE_CON(44) 0x%04x, its parent chain passes", N, Sim.Cru[RKG_VID_CRU_GATE44 / 4u]);
    }
    Check(Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BCu,
          "after core 3 up GATE_CON(45) 0x01bc: its two gates open, rkjpegd's bits 2, 3 stay closed");
    Res = RkgVidV121SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    VidJpeSnap(&Sim, &J);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0x0088u &&
          RkgVidJpeCanAccess(&J, 0u, &Chk) == 1u,
          "vdp121 up (bits 8, 9 close then open) keeps GATE_CON(44) at 0x0088; core 0 stays accessible");
    Res = RkgVidV121SeqPowerOff(&VidSimCb, &Sim, &Fail);
    VidJpeSnap(&Sim, &J);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0x0388u &&
          RkgVidJpeCanAccess(&J, 0u, &Chk) == 1u,
          "vdp121 down closes bits 8, 9 only: GATE_CON(44) 0x0388, core 0 still accessible");
    for (N = RKG_VID_JPEGE_CORES; N-- > 0u;) {
      Check(RkgVidJpeSeqPowerOff(N, &VidSimCb, &Sim, &Fail) == RKG_VID_SEQ_DONE,
            "core %u down table completes", N);
    }
    Check(Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFF88u && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu,
          "cores down (3..0): GATE_CON(44) 0xff88, GATE_CON(45) 0x01bf");
    Res = RkgVidSeqRun(RkgVidVdpuLowSeqDown, RKG_VID_VDPU_LOW_SEQ_DOWN_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFFAAu &&
          VidWrIs(&Sim, Sim.NWr - 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE44, 0x00220022u),
          "the last low-speed put closes bits 1, 5: GATE_CON(44) becomes 0xffaa, bits 0 and 2 stay open");

    // 7.8 "能否访问"：核 3 的 SOFTRST_CON(45) bit0 置起、核 0 的 SOFTRST_CON(44) bit5 置起时各由对应的项拒绝，
    //    读数写出整字的原值
    VidSimInit(&Sim, &VidSnapWinRunning);
    Sim.CruEn = 1u;
    VidJpeSnap(&Sim, &J);
    J.Gate44 = 0u;
    J.Gate45 = 0u;
    J.Rst44 = 0u;
    J.Rst45 = 0x00000001u;
    Check(RkgVidJpeCanAccess(&J, 3u, &Chk) == 0u && Chk.Item == 5u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_JPEGE_RST45 && Chk.Val == 0x00000001u,
          "core 3 access: SOFTRST_CON(45) bit0 held is refused, the reading 0x1 is written out");
    J.Rst45 = 0u;
    J.Rst44 = 0x00000020u;
    Check(RkgVidJpeCanAccess(&J, 0u, &Chk) == 0u && Chk.Item == 4u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_CRU_RST44 && Chk.Val == 0x00000020u,
          "core 0 access: SOFTRST_CON(44) bit5 held is refused, the reading 0x20 is written out");
    J.Rst44 = 0u;
    Check(RkgVidJpeCanAccess(&J, 3u, &Chk) == 1u,
          "core 3 access passes when its parent chain gates are open and no reset line is held");

    // 7.9 每核一组 IOMMU 的 Bank：Groups 1、ForceReset 1，组基址 0x800；按它生成的打开分页表以强制复位四步开头，
    //    偏移都在 0x800～0x83F、寄存器组是本核的
    for (N = 0u; N < RKG_VID_JPEGE_CORES; N++) {
      const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[N];

      Check(C->Bank->Groups == 1u && C->Bank->ForceReset == 1u && C->Bank->Base[0] == RKG_VID_JPEGE_MMU_BASE &&
            C->Bank->Space == C->Space,
            "core %u iommu bank: one group at +0x800, force reset before the open table", N);
      K = RkgVidMmuOnTable(C->Bank, RKG_VID_JPEGE_MMU_GROUP, 0x1234u, Mmu);
      Check(K == RKG_VID_MMU_ON_STEPS_MAX && Mmu[0].No == RKG_VID_MMU_FR_NO_DUMMY &&
            Mmu[1].No == RKG_VID_MMU_FR_NO_CHECK && Mmu[2].No == RKG_VID_MMU_FR_NO_CMD &&
            Mmu[3].No == RKG_VID_MMU_FR_NO_DONE && Mmu[2].Val == RKG_VID_MMU_CMD_FORCE_RST,
            "core %u iommu bank: the open table starts with the four force-reset steps", N);
      Bad = 0u;
      for (K = 0u; K < RKG_VID_MMU_FR_STEPS; K++) {
        if (Mmu[K].Space != C->Space || Mmu[K].Off < 0x800u || Mmu[K].Off >= 0x840u) {
          Bad++;
        }
      }
      Check(Bad == 0u, "core %u iommu bank: the force-reset steps are in its own group window (%u differ)", N, Bad);
    }

    // 7.10 中断认领判定：只有 0x1B4 的 bit0 置起才认领
    Bad = 0u;
    for (N = 0u; N < (uint32_t)(sizeof(ClaimCase) / sizeof(ClaimCase[0])); N++) {
      if (RkgVidJpeIrqClaimed(ClaimCase[N].Status) != ClaimCase[N].Claim) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "ISR claim: only status bit0 claims; 0x1400 is not claimed, 0x1403, 0x11405, 0x1441 and 0x1 are (%u differ)",
          Bad);

    // 7.11 写前通知的序列名：每核的下电表在上电这一趟里改称 jpe<n>-rollback，下电序列里保持上下文的序列名
    Check(RKG_VID_JPEGE_SEQ_NAMES == 4u,
          "the sequence-name table lists the four cores' power-off tables");
    for (N = 0u; N < RKG_VID_JPEGE_CORES; N++) {
      Check(strcmp(RkgVidSeqStepName(RkgVidJpeSeqNames, RKG_VID_JPEGE_SEQ_NAMES, RkgVidJpeCore[N].SeqDown, 1u,
                                    "jpe-power-on"), RollNames[N]) == 0 &&
            strcmp(RkgVidSeqStepName(RkgVidJpeSeqNames, RKG_VID_JPEGE_SEQ_NAMES, RkgVidJpeCore[N].SeqDown, 0u,
                                    "jpe-power-off"), "jpe-power-off") == 0,
            "core %u: the power-off substep is \"%s\" while powering on and \"jpe-power-off\" while powering off",
            N, RollNames[N]);
    }

    // 7.12 四个单元描述要接的按核数据（单元描述对象在 driver/video_jpege_hw.c）：主机单测不链接驱动的 .c（与
    //    VDPU121、rkjpegd 的既有做法相同），描述本身的 Ix、Tag 与 ProbeVdec0/ChainUp/ChainDown/ProbeVersion 由验收的
    //    代码核对；这里逐项核描述按核取的那张表：单元下标、日志核名、快照表、序列名表、中断索引，以及四核的
    //    上电/下电/通路核对/CRU 复位表与 IOMMU Bank 两两不同
    Check(VID_JPEGE_UNIT0 == 7u && VID_JPEGE_UNIT3 == 10u && RKG_VID_JPEGE_CORES == 4u,
          "the four descriptors take unit indices 7..10 (video.h RKG_VID_UNIT_JPEGE0..3)");
    Bad = 0u;
    for (N = 0u; N < RKG_VID_JPEGE_CORES; N++) {
      snprintf(Tag, sizeof(Tag), "jpe%u ", N);
      if (strcmp(RkgVidJpeCore[N].Tag, Tag) != 0) {
        Bad++;
      }
    }
    Check(Bad == 0u,
          "the per-core table carries the descriptor tags \"jpe0 \"..\"jpe3 \" (%u differ)", Bad);
    Check(RKG_VID_JPEGE_SNAP_REGS == 7u && RkgVidJpeSnapRegs[0].Space == RKG_VID_SP_PMU &&
          RkgVidJpeSnapRegs[0].Off == RKG_VID_PMU_REPAIR &&
          RkgVidJpeSnapRegs[RKG_VID_JPEGE_SNAP_REGS - 1u].Space == RKG_VID_SP_CRU &&
          RkgVidJpeSnapRegs[RKG_VID_JPEGE_SNAP_REGS - 1u].Off == RKG_VID_JPEGE_RST45,
          "the four descriptors share one snapshot table of 7 registers (PMU 0x290 first, SOFTRST_CON(45) last)");
    Bad = 0u;
    for (N = 0u; N < RKG_VID_JPEGE_SEQ_NAMES; N++) {
      snprintf(Tag, sizeof(Tag), "jpe%u-rollback", N);
      if (strcmp(RkgVidJpeSeqNames[N].RollName, Tag) != 0) {
        Bad++;
      }
    }
    Check(Bad == 0u && RKG_VID_JPEGE_SEQ_NAMES == 4u,
          "the shared sequence-name table lists the four cores' rollback names (%u differ)", Bad);
    Bad = 0u;
    for (N = 0u; N < RKG_VID_JPEGE_CORES; N++) {
      for (K = N + 1u; K < RKG_VID_JPEGE_CORES; K++) {
        if (RkgVidJpeCore[N].SeqUp == RkgVidJpeCore[K].SeqUp ||
            RkgVidJpeCore[N].SeqDown == RkgVidJpeCore[K].SeqDown ||
            RkgVidJpeCore[N].SeqGuard == RkgVidJpeCore[K].SeqGuard ||
            RkgVidJpeCore[N].SeqCruRst == RkgVidJpeCore[K].SeqCruRst ||
            RkgVidJpeCore[N].Bank == RkgVidJpeCore[K].Bank) {
          Bad++;
        }
      }
    }
    Check(Bad == 0u,
          "each core has its own power-on, power-off, guard, CRU-reset tables and iommu bank (%u shared)", Bad);
    Check(RKGPU_VIDEO_PROBE_VERSION_JPEGE == 7u && RKG_VID_PROBE_UNIT_JPEGE == 7u &&
          RKG_VID_JPEGE_MMU_BASE == 0x800u && RKG_VID_JPEGE_MMU_GROUP == 0u,
          "unit 7's probe version is 7 and its single iommu group sits at +0x800");
  }

  // 8. RGA3 两核（纯逻辑 video_rga3_calc.h）：按核号的表、21 个寄存器的快照、每核两项判定、五张上下电表与回退、
  //    两张 CRU 复位表、中断开关与认领、通路核对、两组 IOMMU 的 Bank 与序列名。模拟寄存器用 VID_SIM 的 PMU（含第二组
  //    0x150、0x1A4）、CRU 与 Rga3 两块窗口。真实输入取 platform.md 的"Windows 运行中"与"Linux 空闲时"读数；
  //    Windows 的 0x150 取开发板补取的读数（0，即固件留着 PD_RGA31 上电），0x290 另用补取的一组 0xFFFF8283 核对核 1
  //    的判定结果相同
  {
    static const struct { uint32_t V; uint32_t Ok; } IdCase[] = {
      /* 版本号、是否收（第一个是 Armbian hw_version:3.0.76831 的换算） */
      { 0x30076831u, 1u }, { 0x30000000u, 1u }, { 0x300FFFFFu, 1u }, { 0x31076831u, 0u },
      { 0x20076831u, 0u }, { 0xFFFFFFFFu, 0u }, { 0x00000000u, 0u }, { 0x03263318u, 0u },
    };
    static const struct { uint32_t Raw; uint32_t Claim; } ClaimCase[] = {
      /* INT_RAW 的读数、是否认领 */
      { 0x00000001u, 1u }, { 0x00000008u, 1u }, { 0x00000002u, 1u }, { 0x00000010u, 0u },
      { 0x00002000u, 0u }, { 0x00000110u, 0u }, { 0x80000000u, 0u }, { 0x00002011u, 1u },
    };
    VID_SIM           Sim;
    RKG_VID_RGA3_SNAP Wb;
    RKG_VID_RGA3_SNAP Lx;
    RKG_VID_RGA3_SNAP J;
    RKG_VID_CHK       RgChk;
    RKG_VID_SEQ_FAIL  RgFail;
    RKG_VID_SEQ_FAIL  RgRoll;
    RKG_VID_SEQ_STEP  Mmu[RKG_VID_MMU_ON_STEPS_MAX];
    uint32_t          RgFw;
    uint32_t          RgBase;
    uint32_t          RgRes;
    uint32_t          RgK;
    uint32_t          RgN;
    uint32_t          RgBad;

    // 真实输入：Windows 运行中（platform.md 的表，0x150 取补取的 0）与 Linux 空闲时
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
    memset(&Lx, 0, sizeof(Lx));
    Lx.Valid = 1u;
    Lx.Req = 0x000013FFu;
    Lx.Ack = 0x00081FFFu;
    Lx.Idle = 0x00081FFFu;
    Lx.Pwr = 0x0000FFFFu;
    Lx.Pwr1 = 0x00000441u;
    Lx.Chain = 0xBE0000F1u;
    Lx.MemStatus = 0x41FFFF0Eu;
    Lx.Repair = 0xFEDF0001u;
    Lx.Sel98 = 0x00000021u;
    Lx.Sel100 = 0x00002121u;
    Lx.Sel174 = 0x00004221u;
    Lx.Gate44 = 0x0000FFAAu;
    Lx.Gate45 = 0x00001FFFu;
    Lx.Gate76 = 0x00000073u;
    Lx.GpllCon0 = 0x000000C6u;
    Lx.GpllCon1 = 0x00000042u;
    Lx.GpllCon2 = 0xFFFF0000u;
    Lx.ModeCon0 = 0x00000544u;

    // 8.1 按核号的表：两个寄存器组、门控与复位的寄存器与掩码、选源、电源域的两个寄存器与位、握手位、中断索引、日志
    //    单元名、五张表与两张中断表的子步数、两项判定的函数与各一张 Bank；核 0 在 GATE_CON(45) 的位与公共段、VEPU121
    //    核 3、rkjpegd、IEP2、RGA2 的位都不相交
    Check(RKG_VID_RGA3_CORES == 2u && RKG_VID_SP_RGA3_0 == 14u && RKG_VID_SP_RGA3_1 == 15u,
          "the two cores take register groups 14 and 15, after the four VEPU121 cores");
    Check(RKG_VID_PMU_PWR1 == 0x150u && RKG_VID_PMU_MEMPWR1 == 0x1A4u && RKG_VID_CRU_SEL100 == 0x490u &&
          RKG_VID_CRU_SEL174 == 0x5B8u && RKG_VID_CRU_GATE76 == 0x930u && RKG_VID_CRU_RST76 == 0xB30u &&
          RKG_VID_CRU_RST45 == 0xAB4u,
          "the second pmu group at 0x150/0x1a4 and the four RGA3 cru registers are at their documented offsets");
    {
      const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[0];

      Check(C->Space == RKG_VID_SP_RGA3_0 && C->GateReg == RKG_VID_CRU_GATE45 && C->GateAll == 0x00001C00u &&
            C->GateSw == 0x00000C00u && C->GateCore == 0x00001000u && C->RstReg == RKG_VID_CRU_RST45 &&
            C->RstMask == 0x00001C00u && C->SelReg == RKG_VID_CRU_SEL100 && C->SelWr == 0xFF000100u &&
            C->PwrReg == RKG_VID_PMU_PWR && C->PwrOn == 0x08000000u && C->PwrOff == 0x08000800u &&
            C->RepairBit == RKG_VID_RGA3_PD30_REPAIR && C->MemBit == RKG_VID_RGA3_MEM30 &&
            C->MemPwrReg == RKG_VID_PMU_MEMPWR && C->ReqBit == 0u && C->Irq == 24u &&
            strcmp(C->Tag, "rga0 ") == 0 && C->SeqUpCount == 14u && C->SeqUpFw == NULL &&
            C->SeqDownCount == 4u && C->SeqCruRstCount == 9u && C->SeqIrqOnCount == 2u && C->SeqIrqOffCount == 1u &&
            C->CanPowerOn == RkgVidRga3CanPowerOn0 && C->CanAccess == RkgVidRga3CanAccess0 &&
            C->Bank == &RkgVidMmuBankRga30,
            "core 0: group 14, gate45 bits 10..12, clksel100 <- 0xff000100, pd_rga30 in the first pmu group without"
            " an idle handshake, irq 24, tag \"rga0 \", tables 14/4/9, no firmware-on table");
      Check(C->RollGateNo == 3u && C->RollPwrNo == 2u,
            "core 0 rollback slices start at its power-off step 3 (gate close) and step 2 (pd_rga30 off)");
    }
    {
      const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[1];

      Check(C->Space == RKG_VID_SP_RGA3_1 && C->GateReg == RKG_VID_CRU_GATE76 && C->GateAll == 0x00000073u &&
            C->GateSw == 0x00000033u && C->GateCore == 0x00000040u && C->RstReg == RKG_VID_CRU_RST76 &&
            C->RstMask == 0x00000070u && C->SelReg == RKG_VID_CRU_SEL174 && C->SelWr == 0xFFFF0201u &&
            C->PwrReg == RKG_VID_PMU_PWR1 && C->PwrOn == 0x00010000u && C->PwrOff == 0x00010001u &&
            C->RepairBit == RKG_VID_RGA3_PD31_REPAIR && C->MemBit == RKG_VID_RGA3_MEM31 &&
            C->MemPwrReg == RKG_VID_PMU_MEMPWR1 && C->ReqBit == RKG_VID_RGA3_PD31_IDLE && C->Irq == 25u &&
            strcmp(C->Tag, "rga1 ") == 0 && C->SeqUpCount == 17u && C->SeqUpFwCount == 8u &&
            C->SeqDownCount == 7u && C->SeqCruRstCount == 9u && C->SeqIrqOnCount == 2u && C->SeqIrqOffCount == 1u &&
            C->CanPowerOn == RkgVidRga3CanPowerOn1 && C->CanAccess == RkgVidRga3CanAccess1 &&
            C->Bank == &RkgVidMmuBankRga31,
            "core 1: group 15, gate76 bits 0,1,4,5,6, clksel174 <- 0xffff0201, pd_rga31 in the second pmu group with"
            " an idle handshake on bit 12, irq 25, tag \"rga1 \", tables 17/7/8/9");
      Check(C->RollGateNo == 4u && C->RollPwrNo == 3u,
            "core 1 rollback slices start at its power-off step 4 (gate close) and step 3 (pd_rga31 off)");
    }
    Check((RKG_VID_RGA3_C0_GATE_ALL & (0x01BFu | 0x0003u | 0x000Cu | 0x0070u | 0x0380u)) == 0u &&
          (RKG_VID_RGA3_C0_RST & 0x0050u) == 0u &&
          (RKG_VID_RGA3_C1_GATE_ALL & 0x0000000Cu) == 0u,
          "core 0's gate45 and softrst45 bits do not touch the common segment (0x01bf), VEPU121 core 3, rkjpegd,"
          " IEP2 or RGA2; core 1 never writes gate76 bits 2, 3 (the BIU gates)");

    // 8.2 快照：Valid 之后是 8 个 PMU 与 13 个 CRU 寄存器，按结构的声明次序读（21 个）
    memset(&J, 0, sizeof(J));
    RkgVidSnapRdTab(&VidTagCb, NULL, RkgVidRga3SnapRegs, RKG_VID_RGA3_SNAP_REGS, (uint32_t *)(void *)&J);
    Check(J.Valid == 1u && J.Req == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REQ) &&
          J.Ack == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_ACK) && J.Idle == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_IDLE) &&
          J.Pwr == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_PWR) &&
          J.Pwr1 == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_PWR1) &&
          J.Chain == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_CHAIN) &&
          J.MemStatus == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_MEMSTATUS) &&
          J.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR) &&
          J.Sel98 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL98) &&
          J.Sel100 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL100) &&
          J.Sel174 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL174) &&
          J.Gate44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE44) &&
          J.Gate45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE45) &&
          J.Gate76 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE76) &&
          J.Rst44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST44) &&
          J.Rst45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST45) &&
          J.Rst76 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST76) &&
          J.GpllCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0) &&
          J.GpllCon1 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1) &&
          J.GpllCon2 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2) &&
          J.ModeCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0) &&
          sizeof(RKG_VID_RGA3_SNAP) == 22u * sizeof(uint32_t) && RKG_VID_RGA3_SNAP_REGS == 21u,
          "rga3 snapshot table: 8 pmu and 13 cru registers land in their own fields");

    // 8.3 核 0 上电表（0x1F8 bit19 为 1：内存已断电，没有内存复位的子步）：6 笔写，写值与笔序同 design.md 的核 0 一列
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqPowerOn(0u, 0u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == RgBase + 6u && Sim.Delay20 == 0u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x1C001C00u) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL100, 0xFF000100u) &&
          VidWrIs(&Sim, RgBase + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x0C000000u) &&
          VidWrIs(&Sim, RgBase + 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x08000000u) &&
          VidWrIs(&Sim, RgBase + 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x10000000u) &&
          VidWrIs(&Sim, RgBase + 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x1C000000u),
          "core 0 power-on (memory off): gate45 0x1c001c00, clksel100 0xff000100, gate45 0x0c000000,"
          " pmu pwr 0x08000000, gate45 0x10000000, softrst45 0x1c000000; no memory reset");

    // 8.4 核 0 上电表（0x1F8 bit19 为 0：内存仍上电）：第 6 步的六个子步出现，0x1A0 写 0x08000800 与 0x08000000
    Sim.Pmu[RKG_VID_PMU_MEMSTATUS / 4u] &= ~RKG_VID_RGA3_MEM30;
    Sim.Pmu[RKG_VID_PMU_CHAIN / 4u] |= RKG_VID_RGA3_MEM30;
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqPowerOn(0u, 0u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == RgBase + 8u && Sim.Delay20 == 1u &&
          VidWrIs(&Sim, RgBase + 4u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x08000800u) &&
          VidWrIs(&Sim, RgBase + 5u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR, 0x08000000u) &&
          VidWrIs(&Sim, RgBase + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x10000000u) &&
          VidWrIs(&Sim, RgBase + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x1C000000u),
          "core 0 power-on (memory on): the six memory-reset substeps appear, 0x1a0 <- 0x08000800 then 0x08000000");

    // 8.5 核 1 完整上电表（Linux 空闲：PD_RGA31 断电、内存已断电）：7 笔写，不需要内存复位
    VidRga3SimInit(&Sim, &Lx);
    Sim.CruEn = 1u;
    RgBase = Sim.NWr;
    Sim.Delay20 = 0u;
    RgRes = RkgVidRga3SeqPowerOn(1u, 0u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == RgBase + 7u && Sim.Delay20 == 0u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00730073u) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL174, 0xFFFF0201u) &&
          VidWrIs(&Sim, RgBase + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00330000u) &&
          VidWrIs(&Sim, RgBase + 3u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR1, 0x00010000u) &&
          VidWrIs(&Sim, RgBase + 4u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x10000000u) &&
          VidWrIs(&Sim, RgBase + 5u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00400000u) &&
          VidWrIs(&Sim, RgBase + 6u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00700000u),
          "[board] core 1 full power-on from the linux idle readings: 7 writes, no memory reset");
    Check(Sim.Cru[RKG_VID_CRU_GATE76 / 4u] == 0u && Sim.Cru[RKG_VID_CRU_SEL174 / 4u] == 0x0201u &&
          Sim.Cru[RKG_VID_CRU_RST76 / 4u] == 0u,
          "core 1 full power-on: gate76 0, clksel174 0x0201, softrst76 0");
    VidRga3Snap(&Sim, &J);
    Check(RkgVidRga3CanAccess(&J, 1u, &RgChk) == 1u,
          "core 1 is accessible after the full power-on table");

    // 8.6 核 1 完整上电表（内存仍上电、域已断电：Linux 空闲读数把 0x1F8 bit24 清 0）：9 笔写，含 0x1A4 的两笔
    J = Lx;
    J.MemStatus &= ~RKG_VID_RGA3_MEM31;
    VidRga3SimInit(&Sim, &J);
    Sim.CruEn = 1u;
    RgBase = Sim.NWr;
    Sim.Delay20 = 0u;
    RgRes = RkgVidRga3SeqPowerOn(1u, 0u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == RgBase + 9u && Sim.Delay20 == 1u &&
          VidWrIs(&Sim, RgBase + 4u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR1, 0x00010001u) &&
          VidWrIs(&Sim, RgBase + 5u, RKG_VID_SP_PMU, RKG_VID_PMU_MEMPWR1, 0x00010000u) &&
          VidWrIs(&Sim, RgBase + 6u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x10000000u) &&
          VidWrIs(&Sim, RgBase + 7u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00400000u) &&
          VidWrIs(&Sim, RgBase + 8u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00700000u),
          "core 1 full power-on (memory on): the memory reset writes 0x1a4 <- 0x00010001 then 0x00010000");

    // 8.7 核 1 固件已上电表（Windows：0x150 = 0、0x290 bit15 为 1、0x120 bit12 为 0）：8 个子步 6 笔写，
    //    不写 pwr、不做内存复位
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqPowerOn(1u, 1u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == RgBase + 6u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00730073u) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL174, 0xFFFF0201u) &&
          VidWrIs(&Sim, RgBase + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00330000u) &&
          VidWrIs(&Sim, RgBase + 3u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x10000000u) &&
          VidWrIs(&Sim, RgBase + 4u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00400000u) &&
          VidWrIs(&Sim, RgBase + 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00700000u),
          "[board] core 1 firmware-on table: 6 writes, no pwr write and no memory reset");
    Check(Sim.Cru[RKG_VID_CRU_GATE76 / 4u] == 0u && Sim.Cru[RKG_VID_CRU_RST76 / 4u] == 0u,
          "[board] core 1 after the firmware-on table: gate76 0, softrst76 0");

    // 8.8 两核的下电表。核 0 3 笔写；核 1 4 笔写，0x150 低 16 位最后为 1
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqPowerOff(0u, &VidSimCbCru, &Sim, &RgFail);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == RgBase + 3u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x0C000000u) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR, 0x08000800u) &&
          VidWrIs(&Sim, RgBase + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x1C001C00u),
          "core 0 power-off table: gate45 0x0c000000, pmu pwr 0x08000800, gate45 0x1c001c00");
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    (void)RkgVidRga3SeqPowerOn(1u, 1u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqPowerOff(1u, &VidSimCbCru, &Sim, &RgFail);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == RgBase + 4u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00330000u) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_PMU, RKG_VID_PMU_REQ, 0x10001000u) &&
          VidWrIs(&Sim, RgBase + 2u, RKG_VID_SP_PMU, RKG_VID_PMU_PWR1, 0x00010001u) &&
          VidWrIs(&Sim, RgBase + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00730073u),
          "core 1 power-off table: gate76 0x00330000, req 0x10001000, pwr1 0x00010001, gate76 0x00730073");
    VidRga3Snap(&Sim, &J);
    Check((Sim.Cru[RKG_VID_CRU_GATE76 / 4u] == 0x0073u) && ((Sim.Pmu[RKG_VID_PMU_PWR1 / 4u] & 0xFFFFu) == 1u) &&
          ((Sim.Pmu[RKG_VID_PMU_REQ / 4u] & 0xFFFFu) == 0x1000u) &&
          RkgVidRga3Pd31State(&J) == RKG_VID_RGA3_PD31_OFF,
          "[board] core 1 after the full power-off: gate76 0x0073, 0x150 low half 0x0001, 0x10c bit12 set,"
          " pd_rga31 reports off");
    Check(RkgVidRga3CanPowerOn(&J, 1u, &RgFw, &RgChk) == 1u && RgFw == 0u,
          "[board] after the full power-off core 1 asks for the full power-on table");

    // 8.9 核 1 下电表：0x120 bit12 一直为 0 时失败停在第 2 步的轮询，没有写 0x150
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    (void)RkgVidRga3SeqPowerOn(1u, 1u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    VidSimFreeze(&Sim, RKG_VID_SP_PMU, RKG_VID_PMU_IDLE, 0x00000000u);
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqPowerOff(1u, &VidSimCbCru, &Sim, &RgFail);
    RgBad = 0u;
    for (RgN = RgBase; RgN < Sim.NWr; RgN++) {
      if (Sim.J[RgN].Space == (uint8_t)RKG_VID_SP_PMU && Sim.J[RgN].Off == RKG_VID_PMU_PWR1) {
        RgBad++;
      }
    }
    Check(RgRes == RKG_VID_SEQ_BROKEN && RgFail.Step == 2u && RgFail.Space == RKG_VID_SP_PMU &&
          RgFail.Off == RKG_VID_PMU_IDLE && RgFail.Expect == RKG_VID_RGA3_PD31_IDLE &&
          RgFail.Polls == RKG_VID_SEQ_POLLS && Sim.NWr == RgBase + 2u && RgBad == 0u,
          "core 1 power-off with 0x120 bit12 stuck at 0: fails at step 2 (idle poll), 2 writes, 0x150 is never written");

    // 8.9b 核 1 完整上电表第 1～3 步失败：让第 1 步写 GATE_CON(76) 之后的第一次读回返回 0（核对不符）。回退按失败
    //    步号从下电表第 4 步起切片，只补关本核门控一笔 0x00730073；没有 0x10C、0x150 的写，回退完成（返回 FAILED，
    //    不是 BROKEN）
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    VidSimFreezeN(&Sim, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00000000u, 1u);
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqPowerOn(1u, 0u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    RgBad = 0u;
    for (RgN = RgBase; RgN < Sim.NWr; RgN++) {
      if (Sim.J[RgN].Space == (uint8_t)RKG_VID_SP_PMU &&
          (Sim.J[RgN].Off == RKG_VID_PMU_REQ || Sim.J[RgN].Off == RKG_VID_PMU_PWR1)) {
        RgBad++;
      }
    }
    Check(RgRes == RKG_VID_SEQ_FAILED && RgFail.Step == 1u && Sim.NWr == RgBase + 2u && RgBad == 0u &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE76, 0x00730073u),
          "core 1 full power-on failing at gate76 step 1: the rollback completes with one gate76 <- 0x00730073"
          " write (result failed, not broken), no 0x10c or 0x150 write");

    // 8.10 两张 CRU 复位表：每核 9 个子步（6 笔写与 3 次 1 µs 延时），次序 core、axi、ahb
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    RgBase = Sim.NWr;
    Sim.Delay1 = 0u;
    RgRes = RkgVidRga3SeqCruReset(0u, &VidSimCbCru, &Sim, &RgFail);
    Check(RgRes != 0u && Sim.NWr == RgBase + 6u && Sim.Delay1 == 3u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x10001000u) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x10000000u) &&
          VidWrIs(&Sim, RgBase + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x08000800u) &&
          VidWrIs(&Sim, RgBase + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x08000000u) &&
          VidWrIs(&Sim, RgBase + 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x04000400u) &&
          VidWrIs(&Sim, RgBase + 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST45, 0x04000000u),
          "core 0 cru reset: softrst45 <- 0x10001000, 0x10000000, 0x08000800, 0x08000000, 0x04000400, 0x04000000;"
          " 3 x 1 us");
    RgBase = Sim.NWr;
    Sim.Delay1 = 3u;
    RgRes = RkgVidRga3SeqCruReset(1u, &VidSimCbCru, &Sim, &RgFail);
    Check(RgRes != 0u && Sim.NWr == RgBase + 6u && Sim.Delay1 == 6u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00400040u) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00400000u) &&
          VidWrIs(&Sim, RgBase + 2u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00200020u) &&
          VidWrIs(&Sim, RgBase + 3u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00200000u) &&
          VidWrIs(&Sim, RgBase + 4u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00100010u) &&
          VidWrIs(&Sim, RgBase + 5u, RKG_VID_SP_CRU, RKG_VID_CRU_RST76, 0x00100000u),
          "core 1 cru reset: softrst76 <- 0x00400040, 0x00400000, 0x00200020, 0x00200000, 0x00100010, 0x00100000;"
          " 3 x 1 us");

    // 8.11 中断开关表：打开两笔（INT_CLR、INT_EN <- 0x3F3FCEEF），关闭一笔（INT_EN <- 0）
    VidRga3SimInit(&Sim, &Wb);
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqIrqOn(0u, &VidSimCb, &Sim, &RgFail);
    Check(RgRes != 0u && Sim.NWr == RgBase + 2u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_CLR, 0x3F3FCEEFu) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_EN, 0x3F3FCEEFu),
          "core 0 interrupt on: int_clr then int_en <- 0x3f3fceef");
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqIrqOff(0u, &VidSimCb, &Sim, &RgFail);
    Check(RgRes != 0u && Sim.NWr == RgBase + 1u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_RGA3_0, RKG_VID_RGA3_INT_EN, 0x00000000u),
          "core 0 interrupt off: one write int_en <- 0");
    RgBase = Sim.NWr;
    RgRes = RkgVidRga3SeqIrqOn(1u, &VidSimCb, &Sim, &RgFail);
    Check(RgRes != 0u && Sim.NWr == RgBase + 2u &&
          VidWrIs(&Sim, RgBase, RKG_VID_SP_RGA3_1, RKG_VID_RGA3_INT_CLR, 0x3F3FCEEFu) &&
          VidWrIs(&Sim, RgBase + 1u, RKG_VID_SP_RGA3_1, RKG_VID_RGA3_INT_EN, 0x3F3FCEEFu),
          "core 1 interrupt on: the same two writes in its own register group");

    // 8.12 通路核对与认领判定
    RgBad = 0u;
    for (RgN = 0u; RgN < (uint32_t)(sizeof(IdCase) / sizeof(IdCase[0])); RgN++) {
      if (RkgVidRga3IdOk(IdCase[RgN].V) != IdCase[RgN].Ok) {
        RgBad++;
      }
    }
    Check(RgBad == 0u,
          "version check: [31:20] = 0x300 is accepted (0x30076831, 0x30000000, 0x300fffff), 0x31076831,"
          " 0x20076831, all ones, 0 and 0x03263318 are refused (%u differ)", RgBad);
    RgBad = 0u;
    for (RgN = 0u; RgN < (uint32_t)(sizeof(ClaimCase) / sizeof(ClaimCase[0])); RgN++) {
      if (RkgVidRga3Claim(ClaimCase[RgN].Raw) != ClaimCase[RgN].Claim) {
        RgBad++;
      }
    }
    Check(RgBad == 0u,
          "ISR claim: INT_RAW bits 0, 3, 1 and 12 claim; 4, 13, 8, 31 do not (%u differ)", RgBad);

    // 8.13 [board] Linux 空闲时：核 0"能否上电"拒绝（0x290 bit9）；核 1 给出完整表；核 1"能否访问"拒绝（0x290 bit15）
    Check(RkgVidRga3CanPowerOn(&Lx, 0u, &RgFw, &RgChk) == 0u && RgChk.Item == 2u && RgChk.Space == RKG_VID_SP_PMU &&
          RgChk.Off == RKG_VID_PMU_REPAIR && RgChk.Val == 0xFEDF0001u,
          "[board] rga3 linux idle: core 0 power-on refused at pd_vdpu (0x290 = 0xfedf0001 has bit9 clear)");
    Check(RkgVidRga3CanPowerOn(&Lx, 1u, &RgFw, &RgChk) == 1u && RgFw == 0u,
          "[board] rga3 linux idle: core 1 is off, so the full power-on table is selected");
    Check(RkgVidRga3CanAccess(&Lx, 1u, &RgChk) == 0u && RgChk.Item == 1u && RgChk.Off == RKG_VID_PMU_REPAIR &&
          RgChk.Val == 0xFEDF0001u,
          "[board] rga3 linux idle: core 1 access refused at 0x290 bit15");

    // 8.14 [board] Windows 运行中：核 0 拒绝（0x290 bit9）、核 1 给出固件已上电表；0x150 改 0x441 或 1 时过渡中
    Check(RkgVidRga3CanPowerOn(&Wb, 0u, &RgFw, &RgChk) == 0u && RgChk.Item == 2u && RgChk.Off == RKG_VID_PMU_REPAIR &&
          RgChk.Val == 0xFFFF8003u,
          "[board] rga3 windows: core 0 power-on refused at 0x290 bit9 (0xffff8003)");
    Check(RkgVidRga3CanPowerOn(&Wb, 1u, &RgFw, &RgChk) == 1u && RgFw == 1u,
          "[board] rga3 windows: 0x150 = 0, 0x290 bit15 = 1, 0x120 bit12 = 0 -> core 1 takes the firmware-on table");
    J = Wb;
    J.Pwr1 = 0x00000441u;
    Check(RkgVidRga3CanPowerOn(&J, 1u, &RgFw, &RgChk) == 0u && RgChk.Item == 2u && RgChk.Off == RKG_VID_PMU_PWR1 &&
          RgChk.Val == 0x00000441u,
          "[board] rga3 windows with 0x150 = 0x00000441: core 1 power-on refused, pd_rga31 is in transition");
    J.Pwr1 = 0x00000001u;
    Check(RkgVidRga3CanPowerOn(&J, 1u, &RgFw, &RgChk) == 0u && RgChk.Item == 2u && RgChk.Off == RKG_VID_PMU_PWR1,
          "[board] rga3 windows with 0x150 = 1: core 1 power-on refused, pd_rga31 is in transition");
    // 开发板补取的一组 0x290 = 0xFFFF8283（bit9 为 1：PD_VDPU 上着电）：核 1 的判定仍为固件已上电；核 0 的
    //   第一处不符换成 CLKSEL_CON(98)（公共段还没取，选源仍是 0x21）。
    //   这一组是混合输入：0x290、0x1F0/0x1F8 取开发板补取的读数，0x14C（Pwr）与 GATE_CON(44)（Gate44）沿用 Wb 的
    //   Windows 一表（0xFFF8、0），不是补取读数的原值。它只用于核 1 的判定（第 1、2 项不读这两位）与核 0 的
    //   第 3 项（CLKSEL_CON(98) 的第一处不符）
    J = Wb;
    J.Idle = 0x00000EBEu;
    J.Ack = 0x00000EBEu;
    J.Repair = 0xFFFF8283u;
    J.MemStatus = 0x00FAF800u;
    Check(RkgVidRga3CanPowerOn(&J, 1u, &RgFw, &RgChk) == 1u && RgFw == 1u,
          "[board] rga3 windows with 0x290 = 0xffff8283: core 1 still takes the firmware-on table");
    Check(RkgVidRga3CanPowerOn(&J, 0u, &RgFw, &RgChk) == 0u && RgChk.Item == 3u &&
          RgChk.Off == RKG_VID_CRU_SEL98 && RgChk.Val == 0x00000021u,
          "[board] rga3 windows with 0x290 = 0xffff8283: core 0 is refused at clksel98 (0x21 before the common"
          " segment)");

    // 8.15 接上：Windows 读数先跑公共段上电表，此后核 0"能否上电"通过、"能否访问"拒绝（0x290 bit10）；
    //    再跑核 0 上电表，GATE_CON(45) 回到 0x01BF、CLKSEL_CON(100) 低半 0x0121、"能否访问"通过；
    //    下电之后 GATE_CON(45) 0x1DBF
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    RgRes = RkgVidVdpuSeqPowerOn(&VidSimCbCru, &Sim, &RgFail, &RgRoll);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.NWr == 10u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu,
          "[board] rga3 core 0 walk: the common segment powers up from the windows readings (10 writes),"
          " GATE_CON(44) 0xfcaa, GATE_CON(45) 0x01bf");
    VidRga3Snap(&Sim, &J);
    Check(RkgVidRga3CanPowerOn(&J, 0u, &RgFw, &RgChk) == 1u,
          "[board] after the common segment core 0 power-on passes");
    Check(RkgVidRga3CanAccess(&J, 0u, &RgChk) == 0u && RgChk.Item == 2u && RgChk.Off == RKG_VID_PMU_REPAIR &&
          (RgChk.Val & RKG_VID_RGA3_PD30_REPAIR) == 0u,
          "[board] before the core 0 power-on table access is refused at 0x290 bit10 (pd_rga30 off)");
    RgRes = RkgVidRga3SeqPowerOn(0u, 0u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    VidRga3Snap(&Sim, &J);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01BFu &&
          (Sim.Cru[RKG_VID_CRU_SEL100 / 4u] & 0xFFFFu) == 0x0121u && RkgVidRga3CanAccess(&J, 0u, &RgChk) == 1u,
          "[board] core 0 up: GATE_CON(45) 0x01bf, CLKSEL_CON(100) low half 0x0121, its parent chain passes");
    RgRes = RkgVidRga3SeqPowerOff(0u, &VidSimCbCru, &Sim, &RgFail);
    VidRga3Snap(&Sim, &J);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x1DBFu &&
          ((Sim.Pmu[RKG_VID_PMU_PWR / 4u] & RKG_VID_RGA3_PD30_PWR) != 0u) &&
          ((Sim.Pmu[RKG_VID_PMU_REPAIR / 4u] & RKG_VID_RGA3_PD30_REPAIR) == 0u) &&
          RkgVidRga3CanPowerOn(&J, 0u, &RgFw, &RgChk) == 1u,
          "[board] core 0 down: GATE_CON(45) 0x1dbf, pd_rga30 off, power-on passes again");

    // 8.16 接上：Windows 状态 → 核 1 固件已上电表 → 下电表 → 完整上电表
    VidRga3SimInit(&Sim, &Wb);
    Sim.CruEn = 1u;
    RgRes = RkgVidRga3SeqPowerOn(1u, 1u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    VidRga3Snap(&Sim, &J);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE76 / 4u] == 0u &&
          (Sim.Cru[RKG_VID_CRU_SEL174 / 4u] & 0xFFFFu) == 0x0201u &&
          (Sim.Cru[RKG_VID_CRU_RST76 / 4u] & 0xFFFFu) == 0u && RkgVidRga3CanAccess(&J, 1u, &RgChk) == 1u,
          "[board] rga3 core 1 walk: firmware-on table, gate76 0, clksel174 0x0201, softrst76 0, access passes");
    RgRes = RkgVidRga3SeqPowerOff(1u, &VidSimCbCru, &Sim, &RgFail);
    VidRga3Snap(&Sim, &J);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE76 / 4u] == 0x0073u &&
          (Sim.Pmu[RKG_VID_PMU_PWR1 / 4u] & 0xFFFFu) == 0x0001u &&
          (Sim.Pmu[RKG_VID_PMU_REQ / 4u] & 0xFFFFu) == 0x1000u && RkgVidRga3Pd31State(&J) == RKG_VID_RGA3_PD31_OFF,
          "[board] rga3 core 1 walk: full down, gate76 0x0073, 0x150 low half 0x0001, 0x10c bit12 set, pd off");
    Check(RkgVidRga3CanPowerOn(&J, 1u, &RgFw, &RgChk) == 1u && RgFw == 0u,
          "[board] rga3 core 1 walk: after the down the full power-on table is selected");
    RgRes = RkgVidRga3SeqPowerOn(1u, 0u, &VidSimCbCru, &Sim, &RgFail, &RgRoll);
    VidRga3Snap(&Sim, &J);
    Check(RgRes == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE76 / 4u] == 0u &&
          RkgVidRga3CanAccess(&J, 1u, &RgChk) == 1u,
          "[board] rga3 core 1 walk: full power-on (memory still on runs the memory reset) ends with gate76 0 and access");

    // 8.17 每核一组 IOMMU 的 Bank：Groups 1、ForceReset 1、组基址 0xF00；按它生成的打开分页表以强制复位四步开头，
    //    偏移都在 0xF00～0xF27、寄存器组是本核的
    Check(RkgVidMmuBankRga30.Space == RKG_VID_SP_RGA3_0 && RkgVidMmuBankRga30.Groups == 1u &&
          RkgVidMmuBankRga30.ForceReset == 1u && RkgVidMmuBankRga30.Base[0] == RKG_VID_RGA3_MMU_BASE &&
          RkgVidMmuBankRga31.Space == RKG_VID_SP_RGA3_1 && RkgVidMmuBankRga31.Groups == 1u &&
          RkgVidMmuBankRga31.ForceReset == 1u && RkgVidMmuBankRga31.Base[0] == RKG_VID_RGA3_MMU_BASE,
          "rga3 iommu banks: one group at +0xf00 on each core, force reset before the open table");
    for (RgN = 0u; RgN < RKG_VID_RGA3_CORES; RgN++) {
      const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[RgN];

      RgK = RkgVidMmuOnTable(C->Bank, RKG_VID_RGA3_MMU_GROUP, 0x1234u, Mmu);
      Check(RgK == RKG_VID_MMU_ON_STEPS_MAX && Mmu[0].No == RKG_VID_MMU_FR_NO_DUMMY &&
            Mmu[1].No == RKG_VID_MMU_FR_NO_CHECK && Mmu[2].No == RKG_VID_MMU_FR_NO_CMD &&
            Mmu[3].No == RKG_VID_MMU_FR_NO_DONE && Mmu[2].Val == RKG_VID_MMU_CMD_FORCE_RST,
            "core %u iommu bank: the open table starts with the four force-reset steps", RgN);
      RgBad = 0u;
      for (RgK = 0u; RgK < RKG_VID_MMU_FR_STEPS; RgK++) {
        if (Mmu[RgK].Space != C->Space || Mmu[RgK].Off < 0xF00u || Mmu[RgK].Off >= 0xF28u) {
          RgBad++;
        }
      }
      Check(RgBad == 0u, "core %u iommu bank: the force-reset steps are in its own 0xf00 group window (%u differ)",
            RgN, RgBad);
    }

    // 8.18 写前通知的序列名（RkgVidRga3SeqNames）：两张上电表、固件已上电表与两张 CRU 复位表各有名字；下电表在上电
    //    这一趟里改称 rga<RgN>-rollback
    Check(RKG_VID_RGA3_SEQ_NAMES == 7u, "the sequence-name table lists the 7 RGA3 tables");
    Check(strcmp(RkgVidSeqStepName(RkgVidRga3SeqNames, RKG_VID_RGA3_SEQ_NAMES, &RkgVidRga30SeqUp[0], 0u, "x"),
                 "rga0-power-on") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidRga3SeqNames, RKG_VID_RGA3_SEQ_NAMES, &RkgVidRga30SeqDown[0], 1u, "x"),
                 "rga0-rollback") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidRga3SeqNames, RKG_VID_RGA3_SEQ_NAMES, &RkgVidRga30SeqDown[0], 0u, "x"),
                 "x") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidRga3SeqNames, RKG_VID_RGA3_SEQ_NAMES, &RkgVidRga31SeqUpFw[0], 0u, "x"),
                 "rga1-power-on-fw") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidRga3SeqNames, RKG_VID_RGA3_SEQ_NAMES, &RkgVidRga31SeqDown[0], 1u, "x"),
                 "rga1-rollback") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidRga3SeqNames, RKG_VID_RGA3_SEQ_NAMES, &RkgVidRga31SeqCruRst[0], 0u, "x"),
                 "rga1-cru-reset") == 0,
          "rga3 sequence names: rga0-power-on, rga0-rollback, rga1-power-on-fw, rga1-rollback, rga1-cru-reset");

    // 8.19 两个单元描述要接的按核数据（单元描述对象在 driver/video_rga3_hw.c，后续小单）：单元下标 11、12
    Check(VID_RGA3_UNIT0 == 11u && VID_RGA3_UNIT1 == 12u && RKG_VID_RGA3_CORES == 2u,
          "the two descriptors take unit indices 11 and 12 (video.h RKG_VID_UNIT_RGA3_0..1)");
  }

  TestVidIep2Shared();   // 第 9 组：IEP2 的纯逻辑（函数体在下面，本节的标题不重复打开）
}

// =====================================================================================================================
// VID-PLAT-PWR unit iep2（IEP2 的纯逻辑，header-only video_iep2_calc.h）：由上面一节的末尾调用，Check 记在同一节。
//   快照、两项判定、上下电表、软复位与 CRU 复位表、版本核对、中断表、一组 IOMMU 的 Bank 与序列名。
//   起点读数是 Windows 运行中的开发板实测（0x290 = 0xffff8283、0x120 = 0x00000ebe、
//   GATE_CON(44) = 0xfcaa、GATE_CON(45) = 0x01bf），另有一组"公共段与低速段"的串接。
// =====================================================================================================================

static void
TestVidIep2Shared (void)
{
  // 9. IEP2（PD_VDPU 下的去隔行单元）：快照、两项判定、上下电表、软复位与 CRU 复位表、版本核对、中断表、一组 IOMMU
  //    的 Bank 与序列名。起点读数见上一段注释。
  {
    VID_SIM            Sim;
    VID_SNAP_IN        In;
    RKG_VID_IEP2_SNAP  Ie;
    RKG_VID_CHK        Chk;
    RKG_VID_SEQ_FAIL   Fail;
    RKG_VID_SEQ_FAIL   Roll;
    RKG_VID_SEQ_STEP   Mmu[RKG_VID_MMU_ON_STEPS_MAX];
    uint32_t           Rec[RKG_VID_REC_COUNT + 1u];
    uint32_t           N;
    uint32_t           Base;
    uint32_t           Res;

    // 9.1 快照：Valid 之后按 RkgVidIep2SnapRegs 的次序读 12 个（单元自己的 8 个与 GPLL 的 4 个）
    memset(&Ie, 0, sizeof(Ie));
    RkgVidSnapRdTab(&VidTagCb, NULL, RkgVidIep2SnapRegs, RKG_VID_IEP2_SNAP_REGS, (uint32_t *)(void *)&Ie);
    Check(Ie.Valid == 1u && Ie.Repair == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_REPAIR) &&
          Ie.Idle == VID_TAG(RKG_VID_SP_PMU, RKG_VID_PMU_IDLE) &&
          Ie.Sel98 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL98) &&
          Ie.Sel99 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_SEL99) &&
          Ie.Gate44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE44) &&
          Ie.Gate45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GATE45) &&
          Ie.Rst44 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_RST44) &&
          Ie.Rst45 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_IEP2_RST45) &&
          Ie.GpllCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON0) &&
          Ie.GpllCon1 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON1) &&
          Ie.GpllCon2 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_GPLL_CON2) &&
          Ie.ModeCon0 == VID_TAG(RKG_VID_SP_CRU, RKG_VID_CRU_MODE_CON0) &&
          sizeof(RKG_VID_IEP2_SNAP) == 13u * sizeof(uint32_t) && RKG_VID_IEP2_SNAP_REGS == 12u,
          "iep2 snapshot table: the two pmu, six cru and four gpll registers land in their own fields");

    // 9.2 窗口偏移与寄存器组：SP 的第 17 个取值、0x000 启动、0x004 配置 0、0x008 工作模式、0x014 状态、
    //    0x020～0x02C 的四个中断寄存器、0x050 超时配置、0x054 版本号、0x400 检测结果与 IOMMU 的 0x800
    Check(RKG_VID_SP_IEP2 == 16u && RKG_VID_IEP2_FRM_START == 0x000u && RKG_VID_IEP2_CONFIG0 == 0x004u &&
          RKG_VID_IEP2_WORK_MODE == 0x008u && RKG_VID_IEP2_STATUS == 0x014u &&
          RKG_VID_IEP2_INT_EN_REG == 0x020u && RKG_VID_IEP2_INT_CLR_REG == 0x024u &&
          RKG_VID_IEP2_INT_STS_REG == 0x028u && RKG_VID_IEP2_INT_RAW_REG == 0x02Cu &&
          RKG_VID_IEP2_TIMEOUT_CFG == 0x050u && RKG_VID_IEP2_VERSION == 0x054u &&
          RKG_VID_IEP2_DECT_BASE == 0x400u && RKG_VID_IEP2_MMU_BASE == 0x800u &&
          RKG_VID_IEP2_INT_EN == 0x00000033u && RKG_VID_IEP2_INT_VALID == 0x00000031u &&
          RKG_VID_IEP2_RST_POLLS == 100u,
          "iep2 register set: offsets 0x000..0x054 and 0x400, the iommu group at 0x800, INT_EN 0x33, INT_VALID 0x31");

    // 9.3 上电表 4 笔：关门控、写核心时钟的选源与分频、开门控、撤销三根复位线。起点是公共段与低速段都取到之后、
    //     IEP2 还没有上电的状态（11-18 的 GATE_CON(45) = 0x01bf 与 CLKSEL_CON(99) = 0x0101）
    In = VidSnapWinRunning;
    In.Repair = 0xFFFF8203u;
    In.Idle = 0x00000EFEu;
    In.Gate44 = 0x0000FC88u;
    In.Gate45 = 0x000001BFu;
    In.Rst44 = 0x00000000u;
    In.Sel98 = 0x00000001u;
    In.Sel99 = 0x00000101u;
    VidIep2SimInit(&Sim, &In);
    Sim.CruEn = 1u;
    Res = RkgVidIep2SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 4u &&
          VidWrIs(&Sim, 0u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u) &&
          VidWrIs(&Sim, 1u, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99, 0x1F800100u) &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700000u) &&
          VidWrIs(&Sim, 3u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00700000u) &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x018Fu &&
          (Sim.Cru[RKG_VID_CRU_SEL99 / 4u] & RKG_VID_IEP2_SEL99_BITS) == RKG_VID_IEP2_SEL99_VAL,
          "[board] iep2 power-on: res %u, %u writes (gate close, sel99 0x1f800100, gate open, reset release), "
          "GATE_CON(45) 0x%04x, CLKSEL_CON(99) 0x%04x", Res, Sim.NWr, Sim.Cru[RKG_VID_CRU_GATE45 / 4u],
          Sim.Cru[RKG_VID_CRU_SEL99 / 4u]);

    // 9.4 下电表 1 笔：关门控
    Base = Sim.NWr;
    Res = RkgVidIep2SeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == Base + 1u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u) &&
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01FFu,
          "iep2 power-off: res %u, %u write(s), GATE_CON(45) 0x%04x (bits 4..6 closed)", Res, Sim.NWr - Base,
          Sim.Cru[RKG_VID_CRU_GATE45 / 4u]);

    // 9.5 CRU 复位表 7 个子步：A、H、CORE 依次拉住、延时 5 µs、再依次撤销
    Base = Sim.NWr;
    Res = RkgVidIep2SeqCruReset(&VidSimCb, &Sim, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 6u && Sim.Delay5 == 1u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00200020u) &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00100010u) &&
          VidWrIs(&Sim, Base + 2u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00400040u) &&
          VidWrIs(&Sim, Base + 3u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00200000u) &&
          VidWrIs(&Sim, Base + 4u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00100000u) &&
          VidWrIs(&Sim, Base + 5u, RKG_VID_SP_CRU, RKG_VID_IEP2_RST45, 0x00400000u) &&
          Sim.Cru[RKG_VID_IEP2_RST45 / 4u] == 0u,
          "iep2 cru reset: res %u, %u writes, %u five-us delays, SOFTRST_CON(45) 0x%04x", Res, Sim.NWr - Base,
          Sim.Delay5, Sim.Cru[RKG_VID_IEP2_RST45 / 4u]);

    // 9.6 软复位表：IEP_CONFIG0 ← bit21，轮询 STATUS 的 bit0 变成 1
    VidIep2SimInit(&Sim, &In);
    Base = Sim.NWr;
    Res = RkgVidIep2SeqSoftReset(&VidSimCb, &Sim, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 1u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_IEP2, RKG_VID_IEP2_CONFIG0, RKG_VID_IEP2_SOFT_RST_BIT) &&
          (Sim.Iep[RKG_VID_IEP2_STATUS / 4u] & RKG_VID_IEP2_STATUS_DONE) != 0u,
          "iep2 soft reset: IEP_CONFIG0 <- 0x00200000, the poll sees STATUS bit0 set");

    // 9.7 软复位表：STATUS 的 bit0 一直为 0 时停在第 2 步，轮询正好 RKG_VID_IEP2_RST_POLLS 次
    VidIep2SimInit(&Sim, &In);
    VidSimFreeze(&Sim, RKG_VID_SP_IEP2, RKG_VID_IEP2_STATUS, 0u);
    Res = RkgVidIep2SeqSoftReset(&VidSimCb, &Sim, &Fail);
    Check(Res == 0u && Fail.Step == 2u && Fail.Space == RKG_VID_SP_IEP2 && Fail.Off == RKG_VID_IEP2_STATUS &&
          Fail.Expect == RKG_VID_IEP2_STATUS_DONE && Fail.Last == 0u && Fail.Polls == RKG_VID_IEP2_RST_POLLS,
          "iep2 soft reset: a status stuck at 0 fails at step 2 after %u polls (limit %u)", Fail.Polls,
          RKG_VID_IEP2_RST_POLLS);

    // 9.8 上电第 2 步失败（写选源之后读回不对）：回退只补关门控一笔
    VidIep2SimInit(&Sim, &In);
    Sim.CruEn = 1u;
    VidSimFreeze(&Sim, RKG_VID_SP_CRU, RKG_VID_CRU_SEL99, 0x0000u);
    Res = RkgVidIep2SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_FAILED && Fail.Step == 2u && Sim.NWr == 3u &&
          VidWrIs(&Sim, 2u, RKG_VID_SP_CRU, RKG_VID_CRU_GATE45, 0x00700070u),
          "iep2 power-on step 2 failure: the rollback closes the gates only (one more write, %u total)", Sim.NWr);

    // 9.9 [board] "能否为 IEP2 上电"：11-18 的 Windows 读数四项都满足；GATE_CON(44) 与 GPLL 的三项各换一次
    memset(&Ie, 0, sizeof(Ie));
    Ie.Valid = 1u;
    Ie.Repair = 0xFFFF8283u;
    Ie.Idle = 0x00000EBEu;
    Ie.Gate44 = 0x0000FCAAu;
    Ie.Gate45 = 0x000001BFu;
    Ie.GpllCon0 = 0x000000C6u;
    Ie.GpllCon1 = 0x00000042u;
    Ie.GpllCon2 = 0xFFFF0000u;
    Ie.ModeCon0 = 0x00000544u;
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 1u,
          "[board] iep2 power-on passes on the 11-18 windows readings (GPLL 1188 MHz)");
    Ie.Gate44 = 0x0000FCABu;
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_CRU_GATE44 && Chk.Val == 0x0000FCABu,
          "iep2 power-on: GATE_CON(44) bit0 closed is refused at the gate item");
    Ie.Gate44 = 0x0000FCAAu;
    Ie.ModeCon0 = 0x00000100u;
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 0u && Chk.Item == 4u && Chk.Off == RKG_VID_CRU_MODE_CON0 &&
          Chk.Val == 0x00000100u,
          "iep2 power-on: MODE_CON0 saying the oscillator is refused at the gpll item");
    Ie.ModeCon0 = 0x00000544u;
    Ie.GpllCon2 = 0xFFFF0001u;
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 0u && Chk.Item == 4u && Chk.Off == RKG_VID_CRU_GPLL_CON2 &&
          Chk.Val == 0xFFFF0001u,
          "iep2 power-on: a fractional GPLL part is refused, the reading 0xffff0001 is written out");
    Ie.GpllCon2 = 0xFFFF0000u;
    Ie.GpllCon0 = 0x000000C7u;
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 0u && Chk.Item == 4u && Chk.Off == RKG_VID_CRU_GPLL_CON0 &&
          Chk.Val == 0x000000C7u,
          "iep2 power-on: GPLL not at 1188 MHz is refused at the gpll frequency item");
    Ie.GpllCon0 = 0x000000C6u;
    Ie.Idle = 0x00000FBEu;
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_PMU_IDLE &&
          Chk.Val == 0x00000FBEu,
          "iep2 power-on: the bus still idle is refused at the pmu idle item");
    Ie.Idle = 0x00000EBEu;
    Ie.Valid = 0u;
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 0u && Chk.Item == 1u,
          "iep2 power-on: an invalid snapshot is refused at item 1");

    // 9.10 [board] "能否访问 IEP2"：11-18 的 Windows 读数在 GATE_CON(44) & 0x27 = 0x22 处拒绝；0x290 换成文档
    //     一表（platform.md 的 0xffff8003）时先在 PMU 的 repair 位拒绝
    memset(&Ie, 0, sizeof(Ie));
    Ie.Valid = 1u;
    Ie.Repair = 0xFFFF8283u;
    Ie.Idle = 0x00000EBEu;
    Ie.Gate44 = 0x0000FCAAu;
    Ie.Gate45 = 0x000001BFu;
    Check(RkgVidIep2CanAccess(&Ie, &Chk) == 0u && Chk.Item == 3u && Chk.Space == RKG_VID_SP_CRU &&
          Chk.Off == RKG_VID_CRU_GATE44 && Chk.Val == 0x0000FCAAu,
          "[board] iep2 access: the 11-18 windows readings are refused at GATE_CON(44) & 0x27 = 0x22");
    Ie.Repair = 0xFFFF8003u;
    Check(RkgVidIep2CanAccess(&Ie, &Chk) == 0u && Chk.Item == 2u && Chk.Off == RKG_VID_PMU_REPAIR &&
          Chk.Val == 0xFFFF8003u,
          "[board] iep2 access: 0x290 = 0xffff8003 has bit9 clear, refused at the pmu repair item first");

    // 9.11 接上：公共段与低速段取到之后 → 上电表 → 下电表。上电前"能否上电"通过、"能否访问"在 GATE_CON(45) & 0x70
    //     = 0x30 处拒绝；上电后 GATE_CON(45) = 0x018f、CLKSEL_CON(99) = 0x0101、访问通过；下电后 0x01ff
    In = VidSnapWinRunning;
    VidIep2SimInit(&Sim, &In);
    Sim.CruEn = 1u;
    Res = RkgVidVdpuSeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.NWr == 10u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFCAAu,
          "iep2 setup: the common segment powers up from the windows readings (10 writes), GATE_CON(44) 0xfcaa");
    Rec[0] = 0u;
    Rec[RKG_VID_REC_VDPU] = 0u;
    Rec[RKG_VID_REC_RKVDEC0] = 0u;
    Res = RkgVidSeqRun(RkgVidVdpuLowSeqUp, RKG_VID_VDPU_LOW_SEQ_UP_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.Cru[RKG_VID_CRU_GATE44 / 4u] == 0xFC88u,
          "iep2 setup: the low-speed segment opens GATE_CON(44) bits 1, 5, the value becomes 0xfc88");
    VidIep2Snap(&Sim, &Ie);
    Check(RkgVidIep2CanPowerOn(&Ie, &Chk) == 1u,
          "after the common and low-speed segments the iep2 power-on check passes");
    Check(RkgVidIep2CanAccess(&Ie, &Chk) == 0u && Chk.Item == 4u && Chk.Off == RKG_VID_CRU_GATE45 &&
          Chk.Val == 0x000001BFu,
          "access is refused while the iep2 gates are closed: GATE_CON(45) & 0x70 = 0x30");
    Res = RkgVidIep2SeqPowerOn(&VidSimCb, &Sim, &Fail, &Roll);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x018Fu &&
          Sim.Cru[RKG_VID_CRU_SEL99 / 4u] == 0x0101u,
          "after the iep2 up table GATE_CON(45) = 0x018f and CLKSEL_CON(99) = 0x0101 (GPLL / 3)");
    VidIep2Snap(&Sim, &Ie);
    Check(RkgVidIep2CanAccess(&Ie, &Chk) == 1u,
          "after the iep2 up table the window passes the access check");
    Res = RkgVidIep2SeqPowerOff(&VidSimCb, &Sim, &Fail);
    Check(Res == RKG_VID_SEQ_DONE && Sim.Cru[RKG_VID_CRU_GATE45 / 4u] == 0x01FFu,
          "after the iep2 down table GATE_CON(45) = 0x01ff (bits 4..6 closed)");

    // 9.12 能否访问的次序：GATE_CON(45)、SOFTRST_CON(44)、SOFTRST_CON(45) 各换一次
    memset(&Ie, 0, sizeof(Ie));
    Ie.Valid = 1u;
    Ie.Repair = 0xFFFF8283u;
    Ie.Idle = 0x00000EBEu;
    Ie.Gate44 = 0x0000FC88u;
    Ie.Gate45 = 0x000001BFu;
    Check(RkgVidIep2CanAccess(&Ie, &Chk) == 0u && Chk.Item == 4u && Chk.Off == RKG_VID_CRU_GATE45,
          "iep2 access lists GATE_CON(45) as the item after GATE_CON(44)");
    Ie.Gate45 = 0x0000018Fu;
    Ie.Rst44 = 0x00000070u;
    Check(RkgVidIep2CanAccess(&Ie, &Chk) == 0u && Chk.Item == 5u && Chk.Off == RKG_VID_CRU_RST44,
          "iep2 access lists SOFTRST_CON(44) after GATE_CON(45)");
    Ie.Rst44 = 0u;
    Ie.Rst45 = 0x00000070u;
    Check(RkgVidIep2CanAccess(&Ie, &Chk) == 0u && Chk.Item == 6u && Chk.Off == RKG_VID_IEP2_RST45,
          "iep2 access lists SOFTRST_CON(45) last");

    // 9.13 版本核对：主版本（[31:28]）为 2 才收
    {
      static const struct { uint32_t Val; uint32_t Ok; } Ver[] = {
        { 0x20000000u, 1u }, { 0x2FFFFFFFu, 1u }, { 0x20001234u, 1u }, { 0x10000000u, 0u },
        { 0x30000000u, 0u }, { 0xFFFFFFFFu, 0u }, { 0x00000000u, 0u }, { 0x30076831u, 0u },
      };

      for (N = 0u; N < (uint32_t)(sizeof(Ver) / sizeof(Ver[0])); N++) {
        Check(RkgVidIep2IdOk(Ver[N].Val) == Ver[N].Ok, "iep2 version 0x%08x -> %s", Ver[N].Val,
              (Ver[N].Ok != 0u) ? "accept" : "refuse");
      }
    }

    // 9.14 认领与待处理判定：INT_STS & 0x33 认领、& 0x31 才置待处理位（bit1 只认领、不置起）
    {
      static const struct { uint32_t Sts; uint32_t Claim; uint32_t Pend; } Irs[] = {
        { 0x00000001u, 1u, 1u }, { 0x00000002u, 1u, 0u }, { 0x00000003u, 1u, 1u }, { 0x00000010u, 1u, 1u },
        { 0x00000020u, 1u, 1u }, { 0x00000040u, 0u, 0u }, { 0x00000000u, 0u, 0u }, { 0x80000000u, 0u, 0u },
      };

      for (N = 0u; N < (uint32_t)(sizeof(Irs) / sizeof(Irs[0])); N++) {
        Check(RkgVidIep2Claim(Irs[N].Sts) == Irs[N].Claim && RkgVidIep2Pend(Irs[N].Sts) == Irs[N].Pend,
              "iep2 irq 0x%08x -> claim %u, pending %u", Irs[N].Sts, RkgVidIep2Claim(Irs[N].Sts),
              RkgVidIep2Pend(Irs[N].Sts));
      }
    }

    // 9.15 中断开关表：打开两笔（清中断、开使能 0x33），关闭一笔（INT_EN ← 0）
    VidIep2SimInit(&Sim, &In);
    Base = Sim.NWr;
    memset(Rec, 0, sizeof(Rec));
    Res = RkgVidSeqRun(RkgVidIep2SeqIrqOn, RKG_VID_IEP2_IRQ_ON_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 2u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_CLR_REG, 0xFFFFFFFFu) &&
          VidWrIs(&Sim, Base + 1u, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, 0x00000033u),
          "iep2 irq on: INT_CLR <- 0xffffffff then INT_EN <- 0x33");
    Base = Sim.NWr;
    Res = RkgVidSeqRun(RkgVidIep2SeqIrqOff, RKG_VID_IEP2_IRQ_OFF_COUNT, &VidSimCb, &Sim, Rec, &Fail);
    Check(Res != 0u && Sim.NWr == Base + 1u &&
          VidWrIs(&Sim, Base, RKG_VID_SP_IEP2, RKG_VID_IEP2_INT_EN_REG, 0x00000000u),
          "iep2 irq off: one INT_EN <- 0 write");

    // 9.16 GATE_CON(45) 的本单元掩码 0x0070 与其余单元不相交（VEPU121 核 3 的 bit0、1，rkjpegd 的 bit2、3，
    //     RGA2 的 bit7～9，RGA3 核 0 的 bit10～12）
    {
      static const struct { const char *Name; uint32_t Mask; } Others[] = {
        { "vepu121 core 3", 0x00000003u }, { "rkjpegd", 0x0000000Cu },
        { "rga2", 0x00000380u }, { "rga3 core 0", 0x00001C00u },
      };

      for (N = 0u; N < (uint32_t)(sizeof(Others) / sizeof(Others[0])); N++) {
        Check((RKG_VID_IEP2_GATE45_BITS & Others[N].Mask) == 0u,
              "iep2 gate bits 0x%04x do not overlap %s 0x%04x", RKG_VID_IEP2_GATE45_BITS, Others[N].Name,
              Others[N].Mask);
      }
    }

    // 9.17 一组 IOMMU 的 Bank：Groups 1、ForceReset 1、组基址 0x800；按它生成的打开分页表以强制复位四步开头，
    //     偏移都在 0x800～0x827、寄存器组是 RKG_VID_SP_IEP2
    Check(RkgVidMmuBankIep2.Space == RKG_VID_SP_IEP2 && RkgVidMmuBankIep2.Groups == 1u &&
          RkgVidMmuBankIep2.ForceReset == 1u && RkgVidMmuBankIep2.Base[0] == RKG_VID_IEP2_MMU_BASE,
          "iep2 iommu bank: one group at +0x800, force reset before the open table");
    N = RkgVidMmuOnTable(&RkgVidMmuBankIep2, RKG_VID_IEP2_MMU_GROUP, 0x1234u, Mmu);
    Check(N == RKG_VID_MMU_ON_STEPS_MAX && Mmu[0].No == RKG_VID_MMU_FR_NO_DUMMY &&
          Mmu[1].No == RKG_VID_MMU_FR_NO_CHECK && Mmu[2].No == RKG_VID_MMU_FR_NO_CMD &&
          Mmu[3].No == RKG_VID_MMU_FR_NO_DONE && Mmu[2].Val == RKG_VID_MMU_CMD_FORCE_RST,
          "iep2 iommu bank: the open table starts with the four force-reset steps (%u substeps)", N);
    for (N = 0u; N < RKG_VID_MMU_FR_STEPS; N++) {
      Check(Mmu[N].Space == RKG_VID_SP_IEP2 && Mmu[N].Off >= 0x800u && Mmu[N].Off < 0x828u,
            "iep2 iommu bank: force-reset substep %u is in the group window (offset 0x%03x)", N + 1u, Mmu[N].Off);
    }

    // 9.18 序列名：上电、下电、CRU 复位与软复位四张表各有一个名字；下电表在回退那一趟里也叫 iep2-power-off
    Check(RKG_VID_IEP2_SEQ_NAMES == 4u,
          "the iep2 sequence-name table lists the four tables (power-on, power-off, cru reset, soft reset)");
    Check(strcmp(RkgVidSeqStepName(RkgVidIep2SeqNames, RKG_VID_IEP2_SEQ_NAMES, &RkgVidIep2SeqUp[0], 0u, "x"),
                 "iep2-power-on") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidIep2SeqNames, RKG_VID_IEP2_SEQ_NAMES, &RkgVidIep2SeqDown[0], 0u, "x"),
                 "iep2-power-off") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidIep2SeqNames, RKG_VID_IEP2_SEQ_NAMES, &RkgVidIep2SeqDown[0], 1u, "x"),
                 "iep2-power-off") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidIep2SeqNames, RKG_VID_IEP2_SEQ_NAMES, &RkgVidIep2SeqCruRst[0], 0u, "x"),
                 "iep2-cru-reset") == 0 &&
          strcmp(RkgVidSeqStepName(RkgVidIep2SeqNames, RKG_VID_IEP2_SEQ_NAMES, &RkgVidIep2SeqSoftRst[0], 0u, "x"),
                 "iep2-soft-reset") == 0,
          "iep2 sequence names: iep2-power-on, iep2-power-off (also during the rollback), iep2-cru-reset, "
          "iep2-soft-reset");
  }
}
