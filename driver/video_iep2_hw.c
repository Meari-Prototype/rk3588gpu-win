// video_iep2_hw.c：IEP2（去隔行单元）的硬件侧——单元描述 RkgVidUnitDescIep2（快照表、两项判定、上电与下电的序列
//   函数、序列名与开关名都取自 video_iep2_calc.h）与按需探测（Escape VIDEO_PROBE）单元 9 的探测体。
//   窗口 0xFDBB0000 长 0x1000 的识别与映射在 video_calc.h 与 device.c（只建映射、不访问）；单元寄存器与它的一组
//   IOMMU 在同一窗口（IOMMU 组在 +0x800），用同一个寄存器组 RKG_VID_SP_IEP2。
//   探测经 VDPU 公共段与低速段的取放上电（RkgVidVdpuGet / RkgVidVdpuLowGet）：IEP2 的电源域是 PD_VDPU，没有自己的
//   电源域；它自己的三个门控（GATE_CON(45) 的 bit4～6）与三根复位线（SOFTRST_CON(45) 的 bit4～6）只服务它，写进
//   它自己的上电表与下电表；GATE_CON(44) 的 bit0、2 与选源属公共段，bit1、5 属低速段，本文件不写。
//   模式 0 不访问窗口；模式 1 在读之前写一行 D 并落盘，读 0x008、0x014、0x028、0x02C、0x054 与 IOMMU 组的 DTE_ADDR、
//   STATUS、INT_MASK、AUTO_GATING，全程只读；模式 2 先读 0x054 做通路核对（RkgVidIep2IdOk：[31:28] 必须是 2），
//   强制复位并打开一组分页指向设备级空页目录（记下强制复位完成的长轮询读 DTE_ADDR 的次数），读打开分页之后的 IOMMU
//   四个寄存器与软复位之前的 STATUS、DTE_ADDR，执行软复位表（记下轮询次数与结果；等不到只写一行 E，不改 Result），
//   读软复位之后的 STATUS、DTE_ADDR
//   与 IOMMU STATUS，执行 CRU 复位表，读 CRU 复位之后的 DTE_ADDR、IOMMU STATUS 与 0x054，关闭分页再下电。模式 2 的三处
//   关闭分页（打开失败后的补关、正常路径末尾、下电之前的补关）失败时把 IEP2 标为失效（以后不再上电），出参记为分页
//   阶段（已经记过更早的失败时不覆盖），随后照常下电并放两段：分页状态不明时更要断电。
//   视频单元任一在运行时按 STATUS_DEVICE_BUSY 拒绝，IEP2 已失效时按 STATUS_INVALID_DEVICE_STATE 拒绝。
//   上电链（RkgVidIep2ChainUp）、下电链（RkgVidIep2LifeDown）、中断分支（RkgVidIep2Isr）、单元复位入口
//   （RkgVidIep2Reset）与引擎侧的回调（RkgVidIep2Window / RkgVidIep2Switch / RkgVidIep2MaskOn /
//   RkgVidIep2EngUnitReset，本文件末尾的引擎描述 RkgVidEngDescIep2 引用它们）在本文件的后半段，单元描述里的两条链入口指向它们；运行时电源按组件
//   直接调用描述里的 ChainUp / ChainDown，整设备下电走 RkgVidLifeDown。上电链在 IEP2 节点按需上电时、下电链在整设备下电的最前调用，
//   两处都经公共段与低速段（RkgVidVdpuGet → 能否上电 →
//   RkgVidVdpuLowGet → 上电表 → 能否访问 → 通路核对 → 强制复位并打开一组分页 → 置"在运行" → 建本引擎的超时定时器与
//   复位工作项（RkgVidRstInit）→ 中断打开表 → 一组 INT_MASK 打开页错误与总线错两位），下电链先停超时定时器与复位
//   工作项（RkgVidRstDone），再写一组 INT_MASK ← 0、关中断（两笔都写成才清"在运行"），然后停单元
//   （RkgVidEngPowerDownStop）、关闭分页、还扣留（RkgVidShadReleaseHeldEng）、下电表、放低速段、放公共段，两段都放好
//   之后才计下电次数并写完成行。中断
//   是一路两源（单元与它的 IOMMU 共用 GSIV 149）：ISR 先按一组 IOMMU 处理，再读 INT_STS，认领之后写 INT_CLR ←
//   0xFFFFFFFF 并置待处理位；待处理位由 vdec.c 的 DPC 一段取走（RkgVidJobDpc 里的 vidIep2JobDpc），只有那一个取走者。
//   寄存器位与写协议见 docs\video\platform\power-clock\platform.md 的 IEP2 一节，步骤表与判定见同目录 design.md 的
//   IEP2 一节与 docs\video\platform\reset\design.md 的 IEP2 一节，探测的流程与日志行见
//   docs\video\platform\diagnostics\reference.md。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescIep2。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）

static BOOLEAN vidIep2ProbeBody(PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                                rkgpu_esc_video_probe_out *Out);
// 单元描述里的两条链（运行时电源按组件直接调用）：实现在本文件后部
static BOOLEAN vidIep2ChainUp(PGPU_DEVICE Dev);
static BOOLEAN vidIep2ChainDown(PGPU_DEVICE Dev);

// ---- IEP2 的单元描述 -------------------------------------------------------------------------------------------------
// 序列的四个回调、快照的读、判定拒绝的原因行、上电与下电的入口都是 video_hw.c 的公共实现，本单元只给出描述。
//   开关名与"何时上电"供上电链接线用（video_hw.c 的 RkgVidSwitchesRead 在读开关的那一步读到单元的 Enable）；两条链的入口
//   是本文件的上电链与下电链（不含开关读取），运行时电源按组件直接调用它们

static uint32_t
vidIep2CanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidIep2CanPowerOn(&S->Iep2, Chk);
}

static uint32_t
vidIep2CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidIep2CanAccess(&S->Iep2, Chk);
}

static uint32_t
vidIep2SeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  return RkgVidIep2SeqPowerOn(Cb, Ctx, Fail, Roll);
}

static uint32_t
vidIep2SeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidIep2SeqPowerOff(Cb, Ctx, Fail);
}

const RKG_VID_UNIT_DESC RkgVidUnitDescIep2 = {
  .Ix = RKG_VID_UNIT_IEP2,
  .Tag = "iep2 ", .Broken = "the iep2 unit is marked broken",
  .SeqUp = "iep2-power-on", .SeqDown = "iep2-power-off", .SeqRoll = "iep2-power-off",
  .ChkPowerOn = "iep2 power-on", .ChkAccess = "iep2 access", .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },
  .Names = RkgVidIep2SeqNames, .NameCount = RKG_VID_IEP2_SEQ_NAMES,
  .SnapRegs = RkgVidIep2SnapRegs, .SnapCount = RKG_VID_IEP2_SNAP_REGS,
  .CanPowerOn = vidIep2CanPowerOn, .CanAccess = vidIep2CanAccess,
  .SeqPowerOn = vidIep2SeqUp, .SeqPowerOff = vidIep2SeqDown,
  .ChainUp = vidIep2ChainUp, .ChainDown = vidIep2ChainDown,
  // IEP2 没有自己的 DPC 入口：待处理位只由 vdec.c 的 RkgVidJobDpc 里的 vidIep2JobDpc 取走
  .Isr = RkgVidIep2Isr, .Dpc = NULL, .LifeDown = RkgVidIep2LifeDown, .ReadCores = NULL,
  .SwName = L"VideoIep", .SwNameA = "VideoIep", .SwUnit = "the iep2 unit",
  // 缺省开：值不存在时按 1 处理，节点照报、第一次用到时上电。VideoIep 为 1 不代表这一次一定上电：资源表的视频
  //   中断路数不足、窗口没有映射或单元已失效时整条链不执行
  .SwOnWhen = "when the node is first used (a video context or the first submission)",
  .SwDefaultOn = 1u,
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION_IEP2, .ProbeVdec0 = FALSE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_IEP2, .ProbeHaveWin = NULL, .ProbeBody = vidIep2ProbeBody,
  .ProbeAfter = NULL,
};

// ---- 探测单元 9（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）------------------------------------------------------------
// 单元 9 的探测由 video_hw.c 的 RkgVidProbe 按本描述分发（ProbeVdec0 为 FALSE：不执行 vdec0 的上电表，经
//   RkgVidVdpuGet / RkgVidVdpuLowGet 取放公共段与低速段）。公共段做入口校验、开始行与上电前的 vdec0 快照，本文件做
//   其余的一切。窗口写与门控、复位位的写之前写一行 D 并落盘（上下电与复位表用 RkgVidSeqCbCru 的回调，窗口的写由
//   回调 vidSeqWr 落盘）；第一笔读窗口之前另落盘一次。

// 三项 CRU 读数（6 个寄存器）从快照结构抄进出参
static VOID
vidIep2FillCru (const RKG_VID_IEP2_SNAP *S, uint32_t *Dst)
{
  Dst[0] = S->Sel98;
  Dst[1] = S->Sel99;
  Dst[2] = S->Gate44;
  Dst[3] = S->Gate45;
  Dst[4] = S->Rst44;
  Dst[5] = S->Rst45;
}

// 读 IEP2 一组 IOMMU（+0x800，组 0）的四个寄存器：DTE_ADDR、STATUS、INT_MASK、AUTO_GATING。调用前提："能否访问
//   IEP2"判定已通过。只读
static VOID
vidIep2MmuRead (PGPU_DEVICE Dev, uint32_t *Dte, uint32_t *Status, uint32_t *IntMask, uint32_t *Gating)
{
  volatile UCHAR *Win = Dev->Vid->Iep2;
  uint32_t        Base = RKG_VID_IEP2_MMU_BASE + RKG_VID_IEP2_MMU_GROUP * 0x40u;

  *Dte = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
  *Status = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  *IntMask = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  *Gating = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_AUTO_GATING));
}

// 强制复位并打开一组分页（指向 Dte 的空页目录），并把强制复位四步里的长轮询读次数放进 *Polls。执行器在成功时也把
//   轮询点的读数次数填进 RkgVidSeqFail.Polls，但 RkgVidMmuOnRunBank 把整张表一次跑完之后这个数被后面步骤的 0 覆盖，
//   拿不到；因此把强制复位四步用执行器逐步执行（不改执行器），在第 13 步之后取它的 Polls，其余步骤仍一次跑完。
//   返回 RKG_VID_MMU_OK / _FAILED（一组时没有已打开的组要回退，不返回 _ROLLED/_BROKEN）
static uint32_t
vidIep2MmuOn (PGPU_DEVICE Dev, uint32_t Dte, RKG_VID_MMU_RUN *Run, uint32_t *Polls)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t         Rec[RKG_VID_MMU_REC_COUNT + 1u];
  uint32_t         Count;
  uint32_t         I;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-iommu-on", 0u);
  Count = RkgVidMmuOnTable(&RkgVidMmuBankIep2, RKG_VID_IEP2_MMU_GROUP, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  *Polls = 0u;
  for (I = 0u; I < RKG_VID_MMU_FR_STEPS; I++) {
    if (RkgVidSeqRun(&T[I], 1u, &RkgVidSeqCbCru, &Ctx, Rec, &Run->Seq) == 0u) {
      Run->Group = RKG_VID_IEP2_MMU_GROUP;
      return RKG_VID_MMU_FAILED;
    }
    if (T[I].No == RKG_VID_MMU_FR_NO_DONE) {
      *Polls = Run->Seq.Polls;                     // 第 13 步：长轮询读 DTE_ADDR 的次数
    }
  }
  if (RkgVidSeqRun(&T[RKG_VID_MMU_FR_STEPS], Count - RKG_VID_MMU_FR_STEPS, &RkgVidSeqCbCru, &Ctx, Rec,
                   &Run->Seq) == 0u) {
    Run->Group = RKG_VID_IEP2_MMU_GROUP;
    return RKG_VID_MMU_FAILED;
  }
  Run->Group = RKG_VID_IEP2_MMU_GROUP;
  return RKG_VID_MMU_OK;
}

// 关闭一组分页（模式 2 的收尾）。返回 RKG_VID_MMU_OK / _FAILED（分页状态不明）
static uint32_t
vidIep2MmuOff (PGPU_DEVICE Dev, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-iommu-off", 0u);
  return RkgVidMmuOffRunBank(&RkgVidSeqCbCru, &Ctx, &RkgVidMmuBankIep2, Run);
}

// IEP2 的上电入口（探测体与上电链共用）：判定、上电表与失败回退的次序与 RkgVidUnitPowerOn 相同，回调换成
//   RkgVidSeqCbCru——门控与复位位的每一笔写之前写一行 D 并落盘（两条调用路径都在 PASSIVE 级，写挂死时日志的最后一行
//   是这一笔）。返回 STATUS_SUCCESS / STATUS_DEVICE_NOT_READY / STATUS_INVALID_DEVICE_STATE / STATUS_IO_DEVICE_ERROR
static NTSTATUS
vidIep2UnitPowerOn (PGPU_DEVICE Dev, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2);
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[RKG_VID_UNIT_IEP2];
  RKG_VID_USNAP            Snap;
  RKG_VID_CHK              Chk;
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         FailUp;
  RKG_VID_SEQ_FAIL         FailRoll;
  uint32_t                 Res;

  RtlZeroMemory(Fail, sizeof(*Fail));
  RtlZeroMemory(Roll, sizeof(*Roll));
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: %spower-on refused: state is broken since the last failed sequence", U->Tag);
    }
    return STATUS_INVALID_DEVICE_STATE;
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    S->NoMapRefused++;
    if (S->NoMapRefused == 1u) {
      GpuLog('W', "video: %spower-on refused: PMU %p or CRU %p is not mapped", U->Tag, Dev->Pmu, Dev->Cru);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &Snap);
  if (RkgVidIep2CanPowerOn(&Snap.Iep2, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_IEP2, U->ChkPowerOn, &Chk);
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidPersistForSeq(Dev);
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, U->SeqUp, 0u);
  Ctx.Up = 1u;
  RtlZeroMemory(&FailUp, sizeof(FailUp));
  RtlZeroMemory(&FailRoll, sizeof(FailRoll));
  Res = RkgVidIep2SeqPowerOn(&RkgVidSeqCbCru, &Ctx, &FailUp, &FailRoll);
  if (Res == RKG_VID_SEQ_DONE) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFail(U->SeqUp, &FailUp);
  RkgVidUnitSeqFail(Dev, RKG_VID_UNIT_IEP2, &FailUp);      // 结论行写链条第几步与那一笔的期望与读数
  *Fail = FailUp;
  if (Res == RKG_VID_SEQ_BROKEN) {
    RkgVidSeqLogFail(U->SeqRoll, &FailRoll);
    *Roll = FailRoll;
    GpuLog('E', "video: %srollback failed; %s until the device restarts", U->Tag, U->Broken);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
  }
  return STATUS_IO_DEVICE_ERROR;
}

// IEP2 的下电入口（探测体与下电链共用）：判定与 RkgVidUnitPowerOff 同一套（失效时按 Flags 拒绝、PMU 或 CRU 没有映射
//   时拒绝、失败写行并标失效），回调换成 RkgVidSeqCbCru——下电表唯一的一笔是写 GATE_CON(45) 的 CRU 写，这一笔在
//   PASSIVE 级写之前必须有 D 行与落盘。探测与上电失败的回退带 RKG_VID_PWR_EVEN_BROKEN：那里的失效
//   只决定它以后能否再上电，下电表仍要执行
static NTSTATUS
vidIep2UnitPowerOff (PGPU_DEVICE Dev, ULONG Flags, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(RKG_VID_UNIT_IEP2);
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[RKG_VID_UNIT_IEP2];
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         FailDown;

  RtlZeroMemory(Fail, sizeof(*Fail));
  if (S->State == RKG_VID_ST_BROKEN && (Flags & RKG_VID_PWR_EVEN_BROKEN) == 0u) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: %spower-off refused: state is broken since the last failed sequence", U->Tag);
    }
    return STATUS_INVALID_DEVICE_STATE;
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    S->NoMapRefused++;
    if (S->NoMapRefused == 1u) {
      GpuLog('W', "video: %spower-off refused: PMU %p or CRU %p is not mapped", U->Tag, Dev->Pmu, Dev->Cru);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 探针与上电失败回退带 RKG_VID_PWR_EVEN_BROKEN，保持同步落盘；正常下电链随静默判据改异步
  if ((Flags & RKG_VID_PWR_EVEN_BROKEN) != 0u) {
    GpuLogPersist();
  } else {
    RkgVidPersistForSeq(Dev);
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, U->SeqDown, 0u);
  RtlZeroMemory(&FailDown, sizeof(FailDown));
  if (RkgVidIep2SeqPowerOff(&RkgVidSeqCbCru, &Ctx, &FailDown) == RKG_VID_SEQ_DONE) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFail(U->SeqDown, &FailDown);
  *Fail = FailDown;
  GpuLog('E', "video: %spower-off failed; %s until the device restarts", U->Tag, U->Broken);
  RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
  return STATUS_IO_DEVICE_ERROR;
}

// 失败进出参：阶段、步号填总的出参，IEP2 段也记一份
static VOID
vidIep2FillFail (rkgpu_esc_video_probe_out *Out, uint32_t Stage, const RKG_VID_SEQ_FAIL *F)
{
  Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
  RkgVidProbeFillFail(Out, Stage, F);
  Out->Iep2.FailStage = Stage;
  Out->Iep2.FailStep = F->Step;
}

static VOID
vidIep2FillChk (rkgpu_esc_video_probe_out *Out, uint32_t Stage, const RKG_VID_CHK *Chk, NTSTATUS St)
{
  Out->Result = (uint32_t)St;
  RkgVidProbeFillChk(Out, Stage, Chk);
  Out->Iep2.FailStage = Stage;
  Out->Iep2.FailStep = Chk->Item;
}

// 单元 9 的探测体（ProbeVdec0 为 FALSE：入口判定、取放公共段与低速段、上电与下电都在这里）。返回 TRUE = 状态不明
//   （上电表失败后的回退也失败）：不再下电、也不放两段的引用，电源状态由下一次探测的判定核对
static BOOLEAN
vidIep2ProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                  rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    V;         // IEP2 的快照（上电前、上电后、下电后；两项判定与 CRU 读数都用它）
  RKG_VID_USNAP    Vd;        // vdec0 的快照（出参 Snap 的上电后与下电后两行）
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_MMU_RUN  MmuRun;
  uint32_t         Dte;
  uint32_t         Polls;
  uint32_t         Ver;
  uint32_t         Res;
  NTSTATUS         St;
  BOOLEAN          LowOn = FALSE;    // 1 = 低速段的引用已在手
  BOOLEAN          PowOn = FALSE;    // 1 = IEP2 的上电表已完成
  BOOLEAN          Paging = FALSE;   // 1 = 一组分页已由本探测打开
  BOOLEAN          Failed = FALSE;   // 1 = 已经填过失败（后面的失败不再覆盖出参）

  UNREFERENCED_PARAMETER(Vdec0On);
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2", 0u);
  Out->Iep2.Path = 0u;
  // 上电前的 IEP2 快照：PMU 或 CRU 没有映射时整块清零，判定与出参的 CRU 读数都无从做起，不执行任何阶段
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &V);
  if (V.Iep2.Valid == 0u) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOPMU_IEP2, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_IEP2_PWRCHK;
    Out->FailStep = 1u;
    Out->Iep2.FailStage = RKGPU_VID_PROBE_STAGE_IEP2_PWRCHK;
    Out->Iep2.FailStep = 1u;
    return FALSE;
  }
  // 模式 1 与 2 要读写 IEP2 的窗口与它的 IOMMU：资源表里没有时不为一次必然失败的读写上电，不执行任何阶段
  if (In->mode != RKG_VID_PROBE_MODE_OFF && (Dev->Vid->HaveIep2 == FALSE || Dev->Vid->Iep2 == NULL)) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOWIN_IEP2, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    return FALSE;
  }
  // IEP2 已失效（上一次的回退、下电或复位失败）时按状态拒绝，不执行任何阶段
  if (Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State == RKG_VID_ST_BROKEN) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BROKEN_IEP2, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_INVALID_DEVICE_STATE;
    return FALSE;
  }
  // 视频单元任一在运行时三种模式都按"设备忙"拒绝：三种模式的前提都是 PD_VDPU 已断电，运行中的单元不能再上电一次
  if (RkgVidIsRunning(Dev) || Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running || Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGE2].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGE3].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running || Dev->Vid->Unit[RKG_VID_UNIT_RGA3_1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_IEP2, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
    return FALSE;
  }
  // 先取公共段（掩码为 0 时先做"能否上电"的五域判定、再执行公共段的上电表）。取失败整条不执行
  GpuLogPersist();                     // 序列开始前落盘（公共段与低速段的表写 PMU/CRU 的 D 行各自落盘）
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_IEP2, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    if (Roll.Step != 0u) {             // 公共段上电失败后的回退也失败：掩码保持 0，公共段标失效（E 行已写）
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_VDPU_ROLLBACK, &Roll);
    } else if (Fail.Step != 0u) {      // 公共段的上电表失败、回退完成
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_VDPU_UP, &Fail);
    } else {
      // 判定拒绝：用当前快照重算一次判定，把项、偏移与读数填进出参
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
      (VOID)RkgVidVdpuCanPowerOn(&Vd.Vdec0, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_IEP2_VDPU_PWRCHK, &Chk);
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    }
    Out->Iep2.FailStage = Out->FailStage;
    Out->Iep2.FailStep = Out->FailStep;
    return FALSE;
  }
  // 取公共段之后、取低速段之前的快照与 CRU 读数（出参的三组之一）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &V);
  vidIep2FillCru(&V.Iep2, Out->Iep2.CruPre);
  // "能否为 IEP2 上电"：公共段已上电，低速段还没取（取低速段的写要求公共段已上电，本判定核这一点）
  if (RkgVidIep2CanPowerOn(&V.Iep2, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_IEP2, RkgVidUnitDescIep2.ChkPowerOn, &Chk);
    vidIep2FillChk(Out, RKGPU_VID_PROBE_STAGE_IEP2_PWRCHK, &Chk, STATUS_DEVICE_NOT_READY);
    goto Put;
  }
  // 低速段的取（掩码由 0 变非 0 时执行上电表，打开 GATE_CON(44) 的 bit1、5）
  if (RkgVidVdpuLowGet(Dev, RKG_VID_UNIT_IEP2) != RKG_VID_SEQ_DONE) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_IEP2_LOW_GET;
    Out->FailStep = 0u;                // 失败的步号、偏移与读数在 vdpu-low-get 的失败行里
    Out->Iep2.FailStage = Out->FailStage;
    Out->Iep2.FailStep = 0u;
    goto Put;                          // 掩码不变：IEP2 一笔都没写
  }
  LowOn = TRUE;
  // IEP2 的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  St = vidIep2UnitPowerOn(Dev, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Out->Iep2.Path = 0u;
    if (St == STATUS_INVALID_DEVICE_STATE) {
      Out->Result = (uint32_t)St;
    } else if (Roll.Step != 0u) {      // 上电表失败后的回退也失败：IEP2 标失效（E 行已写），电源状态不明
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_ROLLBACK, &Roll);
      Out->Iep2.FailStage = RKGPU_VID_PROBE_STAGE_IEP2_ROLLBACK;
      Out->Iep2.FailStep = Roll.Step;
      return TRUE;                     // 不放两段的引用：状态不明时关父时钟会挂总线
    } else if (St == STATUS_DEVICE_NOT_READY) {
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &V);
      (VOID)RkgVidIep2CanPowerOn(&V.Iep2, &Chk);
      vidIep2FillChk(Out, RKGPU_VID_PROBE_STAGE_IEP2_PWRCHK, &Chk, STATUS_DEVICE_NOT_READY);
    } else {
      vidIep2FillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_UP, &Fail);
    }
    goto PowerOff;
  }
  PowOn = TRUE;
  Out->Iep2.Path = 1u;
  // 上电后的快照：三组 CRU 读数之二与 vdec0 的 Snap 行
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &V);
  vidIep2FillCru(&V.Iep2, Out->Iep2.CruUp);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_ON][0]);
  if (In->mode != RKG_VID_PROBE_MODE_OFF) {
    // "能否访问 IEP2"：不通过时不读也不写，整条下电。原因行与"能否为 IEP2 上电"的拒绝共用一个原因段
    if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_IEP2, NULL, &V, &Chk)) {
      vidIep2FillChk(Out, RKGPU_VID_PROBE_STAGE_IEP2_ACCCHK, &Chk, STATUS_DEVICE_NOT_READY);
      Failed = TRUE;
      goto PowerOff;
    }
    if (In->mode == RKG_VID_PROBE_MODE_READ) {
      // 模式 1 只读：第一笔读之前写一行 D 并落盘
      GpuLog('D', "video: %sprobe: reading window", RkgVidUnitDescIep2.Tag);
      GpuLogPersist();
      Out->Iep2.WorkMode = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_WORK_MODE));
      Out->Iep2.Status = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_STATUS));
      Out->Iep2.IntSts = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_INT_STS_REG));
      Out->Iep2.IntRaw = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_INT_RAW_REG));
      Out->Iep2.Version = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_VERSION));
      vidIep2MmuRead(Dev, &Out->Iep2.MmuPreDte, &Out->Iep2.MmuPreStatus, &Out->Iep2.MmuPreIntMask,
                     &Out->Iep2.MmuPreAutoGating);
      GpuLog('I', "video: probe unit %lu mode %lu readings: work 0x%08x status 0x%08x int_sts 0x%08x int_raw 0x%08x "
             "version 0x%08x mmu dte 0x%08x status 0x%08x int_mask 0x%08x gating 0x%08x", (ULONG)In->unit,
             (ULONG)In->mode, Out->Iep2.WorkMode, Out->Iep2.Status, Out->Iep2.IntSts, Out->Iep2.IntRaw,
             Out->Iep2.Version, Out->Iep2.MmuPreDte, Out->Iep2.MmuPreStatus, Out->Iep2.MmuPreIntMask,
             Out->Iep2.MmuPreAutoGating);
      goto PowerOff;
    }
    // 模式 2：通路核对 → 强制复位并打开一组分页 → 打开之后的 IOMMU 读数 → 软复位 → CRU 复位 → 关闭分页
    GpuLogPersist();                   // 第一笔读写 IEP2 窗口的寄存器之前落盘
    Ver = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_VERSION));
    Out->Iep2.Version = Ver;
    if (RkgVidIep2IdOk(Ver) == 0u) {
      GpuLog('W', "video: %sprobe: version 0x%08x is not a 2.x device (major %lu); the window path check is refused",
             RkgVidUnitDescIep2.Tag, Ver, (ULONG)(Ver >> 28));
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      Out->FailStage = RKGPU_VID_PROBE_STAGE_IEP2_PATH;
      Out->FailStep = 0u;
      Out->FailOffset = RKG_VID_IEP2_VERSION;
      Out->FailExpect = 0x20000000u;   // 手册的复位值（[31:28] 是主版本 2）
      Out->FailValue = Ver;
      Out->Iep2.FailStage = RKGPU_VID_PROBE_STAGE_IEP2_PATH;
      Out->Iep2.FailStep = 0u;
      Failed = TRUE;
      goto PowerOff;
    }
    GpuLog('I', "video: %sprobe mode 2: access guard and path check passed (version 0x%08x); force reset and open one "
           "iommu group", RkgVidUnitDescIep2.Tag, Ver);
    GpuLogPersist();
    St = RkgVidMmuDirDte(Dev, &Dte);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      Out->FailStage = RKGPU_VID_PROBE_STAGE_IEP2_MMU;
      Out->FailStep = 0u;
      Out->Iep2.FailStage = RKGPU_VID_PROBE_STAGE_IEP2_MMU;
      Out->Iep2.FailStep = 0u;
      Failed = TRUE;
      goto PowerOff;
    }
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidIep2MmuOn(Dev, Dte, &MmuRun, &Polls) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("iep2-iommu-on", MmuRun.Group, &MmuRun.Seq);
      vidIep2FillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_MMU, &MmuRun.Seq);
      Failed = TRUE;
      // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开：补关一次（分页没开时关闭表不发命令）
      if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
        RtlZeroMemory(&MmuRun, sizeof(MmuRun));
        if (vidIep2MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
          RkgVidSeqLogFailGroup("iep2-iommu-off", MmuRun.Group, &MmuRun.Seq);
          GpuLog('E', "video: %sprobe mode 2: closing the iommu group failed; the iep2 unit is marked broken until "
                 "the device restarts; the iep2 unit is still turned off (the paging state is unknown)",
                 RkgVidUnitDescIep2.Tag);
          RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
          if (!Failed) {
            vidIep2FillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_MMU, &MmuRun.Seq);
            Failed = TRUE;
          }
        }
      }
      goto PowerOff;
    }
    Paging = TRUE;
    Out->Iep2.ForceResetPolls = Polls;
    vidIep2MmuRead(Dev, &Out->Iep2.MmuOnDte, &Out->Iep2.MmuOnStatus, &Out->Iep2.MmuOnIntMask,
                   &Out->Iep2.MmuOnAutoGating);
    // 软复位之前：STATUS 与 IOMMU 的 DTE_ADDR
    Out->Iep2.StatusPreSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_STATUS));
    Out->Iep2.DtePreSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE +
                                                                   RKG_VID_IEP2_MMU_GROUP * 0x40u +
                                                                   RKG_VID_MMU_DTE_ADDR));
    // 软复位表：IEP_CONFIG0 ← bit21，再轮询 STATUS 的 bit0（上限 RKG_VID_IEP2_RST_POLLS）。轮询次数与结果都记下；
    //   等不到不算探测失败——判据要的就是这一次的读数
    RtlZeroMemory(&Fail, sizeof(Fail));
    Res = RkgVidIep2SeqSoftReset(&RkgVidSeqCbCru, &Ctx, &Fail);
    Out->Iep2.SoftPolls = Fail.Polls;
    Out->Iep2.SoftOk = (Res != 0u) ? 1u : 0u;
    if (Res == 0u) {
      // 软复位等不到只记轮询次数与结果并写一行 E：开发板判据要把"软复位能不能等到"记下来，任一结果都算通过，
      //   因此这里不改 Result、不填失败阶段（CRU 复位在它之后照做，读数照样进出参）
      RkgVidSeqLogFail("iep2-soft-reset", &Fail);
    }
    Out->Iep2.StatusPostSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_STATUS));
    Out->Iep2.DtePostSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE +
                                                                    RKG_VID_IEP2_MMU_GROUP * 0x40u +
                                                                    RKG_VID_MMU_DTE_ADDR));
    Out->Iep2.MmuStatusPostSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE +
                                                                          RKG_VID_IEP2_MMU_GROUP * 0x40u +
                                                                          RKG_VID_MMU_STATUS));
    // CRU 复位表（7 个子步）：拉住 A、H、CORE 三根复位线，延时 5 µs，再依次撤销
    RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-cru-reset", 0u);
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (RkgVidIep2SeqCruReset(&RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFail("iep2-cru-reset", &Fail);
      if (!Failed) {
        vidIep2FillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_MMU, &Fail);
        Failed = TRUE;
      }
    }
    Out->Iep2.DtePostRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE +
                                                                RKG_VID_IEP2_MMU_GROUP * 0x40u +
                                                                RKG_VID_MMU_DTE_ADDR));
    Out->Iep2.StatusPostRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE +
                                                                   RKG_VID_IEP2_MMU_GROUP * 0x40u +
                                                                   RKG_VID_MMU_STATUS));
    Out->Iep2.VerPostRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_VERSION));
    GpuLog('I', "video: %sprobe mode 2 readings: force reset done after %lu dte polls; soft reset %lu poll(s) ok %u; "
           "before the cru reset dte 0x%08x status 0x%08x, after it dte 0x%08x status 0x%08x version 0x%08x",
           RkgVidUnitDescIep2.Tag, (ULONG)Polls, (ULONG)Out->Iep2.SoftPolls, Out->Iep2.SoftOk,
           Out->Iep2.DtePreSoftRst, Out->Iep2.MmuStatusPostSoftRst, Out->Iep2.DtePostRst, Out->Iep2.StatusPostRst,
           Out->Iep2.VerPostRst);
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidIep2MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
      // 关闭分页失败：IEP2 标为失效（以后不再上电），出参记为分页阶段（已经记过更早的失败时不覆盖），
      //   之后照现状下电并放两段。CRU 复位若已清掉分页，关闭表读到"没开"就只写 INT_MASK 与 DTE_ADDR 两笔
      RkgVidSeqLogFailGroup("iep2-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: %sprobe mode 2: closing the iommu group failed; the iep2 unit is marked broken until "
             "the device restarts; the iep2 unit is still turned off (the paging state is unknown)",
             RkgVidUnitDescIep2.Tag);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
      if (!Failed) {
        vidIep2FillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_MMU, &MmuRun.Seq);
        Failed = TRUE;
      }
    }
    Paging = FALSE;
  }
PowerOff:
  // 分页没关掉就走到这里（正常路径在上面的末尾已关）：补关一次，失败时与上面同一处理——标失效、记分页阶段
  //   （已经记过更早的失败时不覆盖），按已关闭继续下电
  if (Paging != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidIep2MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("iep2-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: %sprobe mode 2: closing the iommu group failed; the iep2 unit is marked broken until "
             "the device restarts; the iep2 unit is still turned off (the paging state is unknown)",
             RkgVidUnitDescIep2.Tag);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
      if (!Failed) {
        vidIep2FillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_MMU, &MmuRun.Seq);
        Failed = TRUE;
      }
    }
    Paging = FALSE;
  }
  // 下电表（判定拒绝、通路核对失败与模式 2 的复位失败也整条下电；下电任一步失败即停，IEP2 标失效）
  if (PowOn != FALSE) {
    St = vidIep2UnitPowerOff(Dev, RKG_VID_PWR_EVEN_BROKEN, &Fail);
    if (!NT_SUCCESS(St)) {
      if (!Failed) {
        vidIep2FillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_DOWN, &Fail);
        Failed = TRUE;
      }
      goto After;                      // 下电失败：低速段与公共段的引用不放（IEP2 仍上电）
    }
    PowOn = FALSE;
    RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &V);
    vidIep2FillCru(&V.Iep2, Out->Iep2.CruDown);
  }
  if (LowOn != FALSE) {                // 放低速段（在下电表之后：本单元的时钟先关、父时钟后关）
    if (RkgVidVdpuLowPut(Dev, RKG_VID_UNIT_IEP2) != RKG_VID_SEQ_DONE) {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      Out->FailStage = RKGPU_VID_PROBE_STAGE_IEP2_LOW_PUT;
      Out->FailStep = 0u;
      if (!Failed) {
        Out->Iep2.FailStage = Out->FailStage;
        Out->Iep2.FailStep = 0u;
        Failed = TRUE;
      }
      goto After;                      // 掩码不变：低速段仍持有，公共段不能先断
    }
    LowOn = FALSE;
  }
Put:
  // 放公共段（掩码清到 0 时执行公共段的下电表；失败把 IEP2 标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_IEP2, &Fail) != RKG_VID_SEQ_DONE) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_IEP2_VDPU_DOWN, &Fail);
    if (!Failed) {
      Out->Iep2.FailStage = Out->FailStage;
      Out->Iep2.FailStep = Out->FailStep;
      Failed = TRUE;
    }
  }
After:
  // 下电后的快照（下电失败也把实际状态读进出参；没有执行到上电的失败在快照里如实反映）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &V);
  if (Out->Iep2.CruDown[0] == 0u && Out->Iep2.CruDown[1] == 0u && Out->Iep2.CruDown[2] == 0u &&
      Out->Iep2.CruDown[3] == 0u && Out->Iep2.CruDown[4] == 0u && Out->Iep2.CruDown[5] == 0u) {
    vidIep2FillCru(&V.Iep2, Out->Iep2.CruDown);   // 没走到下电：下电后的一组按实际读数填
  }
  return FALSE;
}

// ---- 上电链与下电链（VID-PLAT-PWR 的 IEP2 部分；调用点是整设备下电的 RkgVidLifeDown 与运行时电源
//      按单元调用的 ChainUp / ChainDown）--------------------------------------------------------------
// 上电链在 IEP2 节点按需上电时执行；
//   下电链由 ChainDown 与整设备下电的 RkgVidLifeDown 在最前调（上电的反序）。两处都在 PASSIVE_LEVEL、持 CtlLock。
//   失败只关 IEP2：别的单元的门控、电源位、分页与"在运行"标志不受影响，设备启动与回到 D0 不因此失败。
// 上电链的次序：取公共段引用（RkgVidVdpuGet：掩码为 0 时公共段单独上电，VideoEnable 为 0 的
//   独立路径走这一支；vdec0 已占着时只置位、不产生写）→ 重读快照、"能否为 IEP2 上电"判定（不通过时放引用、写一行 W、
//   结束）→ 取低速段（RkgVidVdpuLowGet：掩码由 0 变非 0 时打开 GATE_CON(44) 的 bit1、5）→ IEP2 的上电表 → 重读快照、
//   "能否访问 IEP2" → 通路核对（读 0x054 交给 RkgVidIep2IdOk）→ 设备级空页目录、强制复位并打开一组分页（打开的第 6
//   子步写 INT_MASK ← 0）→ 写一行 I → 置"IEP2 在运行" → 建本引擎的超时定时器与复位工作项（RkgVidRstInit）→ 中断
//   打开表（先清 INT_CLR ← 0xFFFFFFFF，再打开 INT_EN ← 0x33）。
//   置标志在建定时器与打开中断之前：链上还没有作业，标志为真之后 ISR 才会认领，而打开使能之前不会有 IEP2 的中断；
//   中断打开表的第一笔还把上一次留下的状态清掉。与 video_rga3_hw.c、video_v121_hw.c 的链尾同一层次。
// "能否为 IEP2 上电"放在取公共段之后、取低速段之前：判定要求公共段已上电（GATE_CON(44) 的 bit0、2 与选源），取低速段
//   的写又要求同一状态；判定失败时只放公共段，低速段的掩码不动。
// 下电链的次序：先停本引擎的超时定时器与复位工作项（RkgVidRstDone，在清标志之前：上一次上电留下的那一套同样要停，
//   复位工作项若在清标志之后才跑会把标志置回 1）→ 清"IEP2 在运行"（ISR 此后不读窗口）→ 关中断 → 停单元
//   （RkgVidEngPowerDownStop：清本引擎的整队，清掉了已启动的队首或本引擎还有扣留时先复位单元）→ 关闭一组分页 → 还本
//   引擎的扣留（RkgVidShadReleaseHeldEng，关闭分页之前不还）→ 下电表 → 放低速段 → 放公共段。
//   先清标志再关中断（与 RGA3 的同一做法）：关中断写不进时窗口已不可读，标志为假让 ISR 不再读它，最后的下电表关门控
//   也停掉了中断源。

// 一组 INT_MASK 的一笔写与读回：实现在引擎回调一节，上电链的末步与回退也用它
static uint32_t vidIep2EngIrqMask(PGPU_DEVICE Dev, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail);

// 上电链的失败阶段（收尾按它决定要关什么；W 行写出阶段与 NTSTATUS）
#define VID_IEP2_UP_VDPU       1u   // 取公共段失败：IEP2 的一笔都没写，引用也没有取到
#define VID_IEP2_UP_PWRCHK     2u   // "能否为 IEP2 上电"判定拒绝：引用要放回，IEP2 没有上电
#define VID_IEP2_UP_LOW        3u   // 取低速段失败：低速段的掩码不变，放公共段即可
#define VID_IEP2_UP_PWRSEQ     4u   // 上电表失败：入口已回退到断电，低速段与公共段要放
#define VID_IEP2_UP_ROLL       5u   // 上电表失败且回退也失败：IEP2 已标失效、电源状态不明，两段引用保留
#define VID_IEP2_UP_ACCCHK     6u   // "能否访问 IEP2"判定拒绝：已上电，按下电表与两段引用反序回退
#define VID_IEP2_UP_PATH       7u   // 通路核对不通过（0x054 的 [31:28] 不是 2）
#define VID_IEP2_UP_MMU        8u   // 空页目录取不到，或打开一组分页失败（第 8、9 步失败时已补关一次）
#define VID_IEP2_UP_MMU_BROKEN 9u   // 关闭已打开的分页失败（含打开失败后的补关失败）：分页状态不明，两段引用保留
#define VID_IEP2_UP_IRQ        10u  // 中断打开表失败：先关中断，再反序回退（第 10 步的定时器与复位工作项留给下一次下电链停）
#define VID_IEP2_UP_MASK       11u  // 一组 INT_MASK 的屏蔽写入读回不符：先把屏蔽写回 0、关中断，再反序回退

// 复位入口的内部失败段（Stage 出参的取值）
#define VID_IEP2_RST_CRU       2u   // 软复位没有完成之后的 CRU 复位表失败
#define VID_IEP2_RST_DIR       3u   // 设备级空页目录取不到
#define VID_IEP2_RST_MMU       4u   // 强制复位与打开一组分页失败
#define VID_IEP2_RST_IRQ       5u   // 中断打开表失败

// 上电链的链体（不含开关读取：中断路数、窗口、失效与已在运行这些前置条件都在链里判）。运行时电源按组件直接
//   调用本函数（单元描述的 ChainUp），只在这次启动设备已经为 IEP2 上过电、上报了节点时才有组件，因此开关为 0 的那一
//   支到不了这里；到不了也就不存在"链因为开关为 0 而不做事、被运行时电源记成失败"的情形
VOID
RkgVidIep2ChainUp (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_IEP2];
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SEQ_FAIL FailMmu;
  RKG_VID_MMU_RUN  MmuRun;
  RKG_VID_MMU_RUN  MmuClose;
  RKG_VID_SEQ_CTX  Ctx;
  uint32_t         Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t         Dte;
  uint32_t         Polls;
  uint32_t         Ver;
  uint32_t         Stage = 0u;
  uint32_t         Res;
  BOOLEAN          VdpuHeld = FALSE;     // 1 = 公共段的引用已在手
  BOOLEAN          LowHeld = FALSE;      // 1 = 低速段的引用已在手
  BOOLEAN          PowOn = FALSE;        // 1 = IEP2 的上电表已完成
  BOOLEAN          MmuOpen = FALSE;      // 1 = 一组分页已由本链打开
  BOOLEAN          KeepRun = FALSE;      // 1 = 屏蔽写回 0 失败：标志留到关闭分页之后
  BOOLEAN          RefsKept;             // 1 = 收尾保留两段引用（回退失败、分页关不掉）
  NTSTATUS         St = STATUS_SUCCESS;

  // 资源表的视频中断少于 RKG_VID_IRQ_RES_IEP2 路（没有 IEP2 的那一路）时整条不执行：认领与清除它的中断做不到，上电并
  //   打开使能之后中断无人认领、电平线保持。原因行只在第一次写，之后只计数（与 VDPU121、RGA3 的同一做法）
  if (Dev->Vid->IrqResCount < RKG_VID_IRQ_RES_IEP2) {
    Dev->Vid->Iep2IrqRefused++;
    if (Dev->Vid->Iep2IrqRefused == 1u) {
      GpuLog('W', "video: iep2 power-on chain skipped: the resource table has fewer than %lu video interrupt lines (irq "
             "lines %lu); the iep2 unit stays off", (ULONG)RKG_VID_IRQ_RES_IEP2, Dev->Vid->IrqResCount);
    }
    return;
  }
  // 窗口没有映射与状态为失效两项各写一行 W（同一原因只在第一次写，之后只计数）；已在运行（重复的 D0）静默返回
  if (Dev->Vid->HaveIep2 == FALSE || Dev->Vid->Iep2 == NULL) {
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: iep2 power-on chain skipped: the iep2 window is not mapped (window 0x%08llx, mapped %p); the "
             "iep2 unit stays off", (unsigned long long)Dev->Vid->Iep2Phys.QuadPart, Dev->Vid->Iep2);
    }
    return;
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: iep2 power-on chain skipped: state is broken since the last failed sequence");
    }
    return;
  }
  if (S->Running != FALSE) {
    return;
  }
  // 1：取公共段的引用（先取再判定：判定要求公共段已上电，见本段头注）
  RkgVidPersistForSeq(Dev);
  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&Roll, sizeof(Roll));
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_IEP2, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    St = (Roll.Step != 0u || Fail.Step != 0u) ? STATUS_IO_DEVICE_ERROR : STATUS_DEVICE_NOT_READY;
    Stage = VID_IEP2_UP_VDPU;
    goto Unwind;
  }
  VdpuHeld = TRUE;
  // 2：重读快照做"能否为 IEP2 上电"判定。不通过时放引用、写一行 W、结束
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &Snap);
  if (RkgVidIep2CanPowerOn(&Snap.Iep2, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_IEP2, RkgVidUnitDescIep2.ChkPowerOn, &Chk);
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_IEP2_UP_PWRCHK;
    goto Unwind;
  }
  // 3：取低速段（掩码由 0 变非 0 时执行上电表，打开 GATE_CON(44) 的 bit1、5）
  if (RkgVidVdpuLowGet(Dev, RKG_VID_UNIT_IEP2) != RKG_VID_SEQ_DONE) {
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_IEP2_UP_LOW;             // 失败的步号、偏移与读数在 vdpu-low-get 的失败行里
    goto Unwind;
  }
  LowHeld = TRUE;
  // 4：IEP2 的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  RtlZeroMemory(&Roll, sizeof(Roll));
  St = vidIep2UnitPowerOn(Dev, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (Roll.Step != 0u) ? VID_IEP2_UP_ROLL
            : ((St == STATUS_DEVICE_NOT_READY) ? VID_IEP2_UP_PWRCHK : VID_IEP2_UP_PWRSEQ);
    goto Unwind;
  }
  PowOn = TRUE;
  // 5：重读快照做"能否访问 IEP2"判定；不通过时不读也不写窗口，整条反序回退
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_IEP2, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_IEP2, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_IEP2_UP_ACCCHK;
    goto Unwind;
  }
  // 6：通路核对（读 IEP_VERSION_INFO 一次）。这是第一笔读 IEP2 窗口的寄存器，读之前落盘一次
  RkgVidPersistForSeq(Dev);
  Ver = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_VERSION));
  if (RkgVidIep2IdOk(Ver) == 0u) {
    GpuLog('W', "video: iep2 power-on chain: version 0x%08x is not a 2.x device (major %lu); the window path check is "
           "refused", Ver, (ULONG)(Ver >> 28));
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_IEP2_UP_PATH;
    goto Unwind;
  }
  // 7：设备级空页目录（与 vdec0、编码核、VDPU121、rkjpegd、VEPU121、RGA3 共用一张）→ 强制复位并打开一组分页
  //    （打开的第 6 子步写 INT_MASK ← 0）。取不到目录时一笔 IOMMU 寄存器都不写
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    Stage = VID_IEP2_UP_MMU;
    goto Unwind;
  }
  Polls = 0u;
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidIep2MmuOn(Dev, Dte, &MmuRun, &Polls) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("iep2-iommu-on", MmuRun.Group, &MmuRun.Seq);
    // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开、状态不明：照探测模式 2 的同一支补关一次。
    //   补关成功时 MmuOpen 仍为假（分页已关，收尾不再关第二次）；补关也失败时标失效、保留两段引用
    if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
      RtlZeroMemory(&MmuClose, sizeof(MmuClose));
      if (vidIep2MmuOff(Dev, &MmuClose) != RKG_VID_MMU_OK) {
        RkgVidSeqLogFailGroup("iep2-iommu-off", MmuClose.Group, &MmuClose.Seq);
        GpuLog('E', "video: paging close failed; the iep2 unit is marked broken until the device restarts");
        RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
        St = STATUS_IO_DEVICE_ERROR;
        Stage = VID_IEP2_UP_MMU_BROKEN;
        goto Unwind;
      }
    }
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_IEP2_UP_MMU;
    goto Unwind;
  }
  MmuOpen = TRUE;
  // 8：写一行 I（版本号与强制复位完成的长轮询读 DTE_ADDR 次数）
  GpuLog('I', "video: iep2 power-on chain done: version 0x%08x, force-reset polls %lu", Ver, (ULONG)Polls);
  // 9：置"IEP2 在运行"（经同步例程置：在途的 ISR 读完之后才改）。此后 ISR 才读写 IEP2 的窗口
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, TRUE);
  // 10：本引擎（RKG_VID_ENGINE_IEP2）的超时定时器、DPC 与复位工作项在这里建立，与下电链最前的 RkgVidRstDone 成对：
  //    工作项与 DPC 只在标志为真时动硬件。第 11 步失败走回退时不另停：下一次下电链的最前停掉（与 RGA3 同一做法）
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_IEP2);
  // 11：中断打开表（先清 INT_CLR ← 0xFFFFFFFF，再打开 INT_EN ← 0x33）。标志已置，中断到来时 ISR 一定认领
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-irq-mask-on", 0u);
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidSeqRun(RkgVidIep2SeqIrqOn, RKG_VID_IEP2_IRQ_ON_COUNT, &RkgVidSeqCbCru, &Ctx, Rec, &Fail) == 0u) {
    RkgVidSeqLogFail("iep2-irq-mask-on", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_IEP2_UP_IRQ;
    goto Unwind;
  }
  // 12：一组 INT_MASK ← 页错误与总线错两位，写后读回核对。打开分页的第 6 子步把它写成 0，不写回时页错误不产生中断，
  //    出错的作业只能等硬件超时结束，页错误不被上报。与 rkjpegd、VDPU121、vdec1 的链尾同一次序：在置"在运行"之后
  //    打开，中断到来时 ISR 一定认领
  if (vidIep2EngIrqMask(Dev, "iep2-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail("iep2-irq-mask-on", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_IEP2_UP_MASK;
    goto Unwind;
  }
  S->UpCount++;
  S->CheckRefused = 0u;                  // 判定拒绝与读数无效共用的原因段在这里结束
  return;

Unwind:
  // 失败只关 IEP2，顺序固定：屏蔽写回 0（第 12 步失败过时）→ 关中断（第 11、12 步失败过时）→ 清标志 → 关闭已打开的
  //   分页 → 下电表 → 放低速段 → 放公共段。
  //   上电表的失败（第 4 步）入口已回退到断电，取公共段失败（第 1 步）与判定拒绝（第 2 步）没有上过电，这几支只放
  //   （或保留）引用；回退也失败与分页关不掉的两支电源状态不明，两段引用保留、不再写任何寄存器
  RefsKept = (Stage == VID_IEP2_UP_ROLL || Stage == VID_IEP2_UP_MMU_BROKEN) ? TRUE : FALSE;
  GpuLog('W', "video: iep2 power-on chain failed at stage %lu (0x%08x): turning the iep2 unit off again (close the "
         "paging group %u, power off %u, put the low-speed segment %u, put the common segment %u)", Stage, St,
         (unsigned)((!RefsKept && MmuOpen) ? 1u : 0u), (unsigned)((!RefsKept && PowOn) ? 1u : 0u),
         (unsigned)((!RefsKept && LowHeld) ? 1u : 0u), (unsigned)((!RefsKept && VdpuHeld) ? 1u : 0u));
  if (Stage == VID_IEP2_UP_ROLL) {
    GpuLog('E', "video: the iep2 unit is marked broken and its two segment references are kept (the power state is "
           "unknown); a device restart clears it");
    return;
  }
  if (Stage == VID_IEP2_UP_MMU_BROKEN) {
    GpuLog('E', "video: the iep2 unit keeps its two segment references because the paging state is unknown; a device "
           "restart clears it");
    return;
  }
  if (Stage == VID_IEP2_UP_MASK) {
    // 第 12 步失败过：一组的屏蔽可能已经写了 3，先写回 0。写 0 也失败时标志保留到关闭分页之后（那一步的第 3 子步会再
    //   写一次 0）：屏蔽不明而单元仍带电，标志为真时 ISR 一直认领这一路并清源，电平线不会无人撤
    RtlZeroMemory(&FailMmu, sizeof(FailMmu));
    if (vidIep2EngIrqMask(Dev, "iep2-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &FailMmu) == 0u) {
      RkgVidSeqLogFail("iep2-irq-mask-off", &FailMmu);
      KeepRun = TRUE;
    }
  }
  if (Stage == VID_IEP2_UP_IRQ || Stage == VID_IEP2_UP_MASK) {
    // 第 11 步失败过（或第 12 步失败、第 11 步已完成）：INT_CLR 可能已经写了、INT_EN 可能已经打开，先关一次使能（写 0
    //   失败只写一行，接下来的关闭分页第 3 子步会再写一次 INT_MASK ← 0）
    RtlZeroMemory(&FailMmu, sizeof(FailMmu));
    RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-irq-mask-off", 0u);
    if (RkgVidSeqRun(RkgVidIep2SeqIrqOff, RKG_VID_IEP2_IRQ_OFF_COUNT, &RkgVidSeqCbCru, &Ctx, Rec, &FailMmu) == 0u) {
      RkgVidSeqLogFail("iep2-irq-mask-off", &FailMmu);
    }
  }
  // 标志按"可能为真"清一次（本链的次序里标志在第 9 步置起、第 11 或 12 步失败时才走到这里）：经同步例程清，在途的
  //   ISR 读完并返回；此后 ISR 不读窗口。屏蔽写回 0 失败时留到关闭分页之后再清。第 10 步建立的定时器与复位工作项
  //   不在这里停：下一次下电链的最前停掉
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, FALSE);
  }
  if (MmuOpen != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidIep2MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("iep2-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: iep2 power-on chain unwind: closing the paging group failed; the iep2 unit stays broken "
             "until the device restarts");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
      return;                            // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电，ISR 继续认领并清源
    }
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  if (PowOn != FALSE) {
    // 上电表的失败已把 IEP2 标为失效：同样执行下电表（单元由上电表带到上电，下电表只关门控）
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (!NT_SUCCESS(vidIep2UnitPowerOff(Dev, RKG_VID_PWR_EVEN_BROKEN, &Fail))) {
      GpuLog('E', "video: iep2 power-on chain unwind: the power-off sequence failed; the iep2 unit stays broken");
    }
  }
  if (LowHeld != FALSE) {
    // 放低速段在下电表之后（本单元的时钟先关、父时钟后关）。失败时低速段的掩码仍持有，公共段不能先断
    if (RkgVidVdpuLowPut(Dev, RKG_VID_UNIT_IEP2) != RKG_VID_SEQ_DONE) {
      GpuLog('E', "video: iep2 power-on chain unwind: releasing the low-speed segment failed; the common-segment "
             "reference is kept");
      return;
    }
  }
  // 放公共段的引用（掩码清到 0 时执行公共段的下电表——VideoEnable 为 0 的独立路径里这就是 PD_VDPU 断电；失败把 IEP2
  //   标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_IEP2, &Fail) != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: iep2 power-on chain unwind: releasing the common segment failed; the iep2 unit stays broken "
           "until the device restarts");
  }
}

// IEP2 的下电链的链体（不含开关读取；运行时电源按组件直接调用它）。次序：停本引擎的超时定时器与复位工作项
//   （RkgVidRstDone，在"在运行"的判断之前）→ 一组 IOMMU 的 INT_MASK ← 0（带读回）→ 关中断（INT_EN ← 0）→ 这两步都
//   写好才置"IEP2 在运行"为 0 → 停单元（RkgVidEngPowerDownStop：清整队，清掉了已启动的队首或还有扣留时先复位单元）→
//   关闭一组分页 → 还本引擎的扣留（RkgVidShadReleaseHeldEng）→ 下电表 → 放低速段 → 放公共段 → 计下电次数并写完成行。
//   完成行与计数只在两段都放好之后才成立：低速段放失败时掩码仍记在本单元名下、公共段不放，公共段放失败时引用位已清而
//   PD_VDPU 可能仍上着电，两种情形都写一行 E 并把 IEP2 标为失效，不让下一次上电在电源状态不明时执行。
//   屏蔽的两笔写好之后才清"在运行"：ISR 在标志为假时不认领，先清标志再写屏蔽的话，这两笔之间到来的页错误中断没有
//   人清源，电平线一直保持。任一笔没写成时标志保留，ISR 继续认领并清源，改由关闭分页的第 3 子步再写一次
//   INT_MASK ← 0，关闭分页成功之后才清标志。停单元失败（单元可能仍在访存）时不关闭分页、不下电、两段引用留着；
//   下电表失败时把 IEP2 标为失效、两段引用留着；关闭分页失败时同样标失效、不动下电表与两段引用。"在运行"为假时
//   一笔寄存器都不写
VOID
RkgVidIep2ChainDown (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_IEP2];
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  MmuRun;
  uint32_t         Rec[RKG_VID_REC_COUNT + 1u];
  BOOLEAN          KeepRun = FALSE;      // 1 = 两笔屏蔽有一步没写成：标志留到关闭分页之后
  uint32_t         Res;
  NTSTATUS         St;

  // 0：先停本引擎（RKG_VID_ENGINE_IEP2）的超时定时器与复位工作项（置"停止中"、取消定时器、等"已排队"归零之后释放
  //    工作项）：之后不再有新的超时，也不会有工作项在本单元断电之后才开始复位。在"在运行"的判断之前：上一次上电留下
  //    的那一套同样要停（与 RGA3 的下电链同一位置）；清标志之前停掉，复位工作项就不会把标志置回 1
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_IEP2);
  if (S->Running == FALSE) {
    return;                              // IEP2 没有上电（链没有成功，或已经下电）：一笔寄存器都不写
  }
  // 窗口已经解映射：关中断、停单元、关闭分页与下电表都要访问窗口，一笔都不写，只清标志（ISR 另判窗口为空），写一行
  //   原因。清掉标志之后本次加载期间不会再进这个分支（上电链要求窗口已映射），这一行至多写一次
  if (Dev->Vid->HaveIep2 == FALSE || Dev->Vid->Iep2 == NULL) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, FALSE);
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: iep2 power-off chain skipped: the iep2 window is not mapped (window 0x%08llx, mapped %p); "
             "the unit is left as it is and its power state is checked by the next power-on check",
             (unsigned long long)Dev->Vid->Iep2Phys.QuadPart, Dev->Vid->Iep2);
    }
    return;
  }
  // 1：一组 INT_MASK ← 0，写后读回核对。此后这一组不再产生页错误与总线错中断
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidIep2EngIrqMask(Dev, "iep2-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
    RkgVidSeqLogFail("iep2-irq-mask-off", &Fail);
    KeepRun = TRUE;                      // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
    GpuLog('W', "video: iep2 power-off chain step 1 (mask the paging interrupts) failed; the iep2 unit keeps running "
           "until its paging is closed, so the isr keeps claiming and clearing its interrupts");
  }
  // 2：关中断（INT_EN ← 0）。同样，写不进时标志保留：使能还开着而标志为假，中断持续到来而没有人撤电平线
  RtlZeroMemory(&Fail, sizeof(Fail));
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-irq-mask-off", 0u);
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  if (RkgVidSeqRun(RkgVidIep2SeqIrqOff, RKG_VID_IEP2_IRQ_OFF_COUNT, &RkgVidSeqCbCru, &Ctx, Rec, &Fail) == 0u) {
    RkgVidSeqLogFail("iep2-irq-mask-off", &Fail);
    KeepRun = TRUE;
    GpuLog('W', "video: iep2 power-off chain step 2 (disable the interrupt) failed; the iep2 unit keeps running until "
           "its paging is closed, so the isr keeps claiming and clearing its interrupts");
  }
  // 3：两笔屏蔽都写好之后才经同步例程清"IEP2 在运行"，在途的 ISR 已经读完并返回；此后 ISR 不再读 IEP2 的窗口，
  //    下电表关门控之后也不会再有新的 IEP2 中断（中断源随门控一起停）
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, FALSE);
  }
  // 4：停单元（vid_reset.c 的 RkgVidEngPowerDownStop，与 vdec0、AV1、编码核、VDPU121、rkjpegd、VEPU121、RGA3 的下电链同一
  //    段）：清本引擎的整队（被中止的作业按失败上报完成）；清掉了已经启动、还没报完成的队首，或本引擎还有扣留时，
  //    先复位本单元（引擎描述的 UnitReset，即 RkgVidIep2Reset——它把复位做完、把"在运行"恢复成进入时的值：第 3 步
  //    清过时为 0，屏蔽没写成而保留着时为 1）。复位失败时本单元可能仍在访存：不关闭分页、不下电、两段引用不放，
  //    原因行由它写
  if (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_IEP2, "iep2 power off") == RKG_VID_DOWN_FAIL) {
    return;
  }
  // 5：关闭一组分页（它的第 3 子步再写一次 INT_MASK ← 0）。失败：IEP2 仍带电、分页状态不明，标失效，不动下电表与
  //    两段引用；屏蔽没写成的那一支标志保留，ISR 继续认领并清源
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidIep2MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("iep2-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: iep2 power-off chain step 5 (close the paging group) failed; the iep2 unit stays powered and "
           "broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
    return;
  }
  if (KeepRun) {
    // 6：屏蔽没写成的那一支到这里才清标志：关闭分页的第 3 子步已把 INT_MASK 写回 0，此后这一组不再产生中断
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, FALSE);
  }
  // 7：还本引擎的扣留：一组分页已经关掉，本单元不会再按扣住的第 2 版影子访存（关闭分页之前不还）。没有扣留时空操作
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_IEP2);
  // 8：IEP2 的下电表（一笔关门控）。失败：入口写失败行并标失效；两段的引用不放（IEP2 仍上电）
  RtlZeroMemory(&Fail, sizeof(Fail));
  St = vidIep2UnitPowerOff(Dev, 0u, &Fail);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: iep2 power-off chain step 8 (power off) failed 0x%08x; the iep2 unit stays broken until the "
           "device restarts", St);
    return;
  }
  // 9：放低速段（在下电表之后：本单元的时钟先关、父时钟后关）。失败时掩码仍记在本单元名下，公共段不能先断：
  //    不放下电表之后的那个引用，写行并标失效——父时钟的状态不明，下一次上电不得在电源状态不明时执行
  if (RkgVidVdpuLowPut(Dev, RKG_VID_UNIT_IEP2) != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: iep2 power-off chain step 9 (release the low-speed segment) failed; the common-segment "
           "reference is kept and the iep2 unit is marked broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
    return;
  }
  // 10：放公共段的引用（掩码清到 0 时执行公共段的下电表）。失败：引用位已在上一步清掉而 PD_VDPU 可能仍上着电，
  //    单元还没标失效时在这里补标（公共段的下电表失败时放引用已标过），E 行已由它写
  RtlZeroMemory(&Fail, sizeof(Fail));
  Res = RkgVidVdpuPut(Dev, RKG_VID_UNIT_IEP2, &Fail);
  if (Res != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: iep2 power-off chain step 10 (release the common segment) failed (result %lu); the vdpu "
           "reference bit is cleared while the common segment may still be powered and the iep2 unit is marked "
           "broken until the device restarts", (unsigned long)Res);
    if (S->State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
    }
    return;
  }
  // 两段都放好之后才计下电次数并写完成行：完成行与 down 计数只在这时成立，失败的那两支写到 E 行为止
  S->DownCount++;
  // I 行带中断的认领次数（ISR 认领这一路的次数）；DPC 一侧只有页错误计数（IrqIep2MmuCount），不在这一行
  GpuLog('I', "video: iep2 power-off chain done (chains up %lu, down %lu; irq isr %lu)", S->UpCount, S->DownCount,
         Dev->Vid->IrqIep2IsrCount);
}

// 对外入口（video_hw.c 的 RkgVidLifeDown 按 RkgVidDownOrder 经单元描述的 LifeDown 槽调它，排第一）：下电链不读开关（下电只看"在运行"与已标的状态），直接转链体
VOID
RkgVidIep2LifeDown (struct _GPU_DEVICE *Dev)
{
  RkgVidIep2ChainDown(Dev);
}

// 单元描述里的两条链（运行时的节点上电与下电）：指向不含开关读取的链体，照 video_rga3_hw.c 的同一约定。上电完成 =
//   "IEP2 在运行"为真；下电完成 = 它不在运行且没有标为失效。组件只在这次启动设备已为 IEP2 上过电、上报了节点时建立，
//   所以"开关为 0"不会走到这里；走到时链照常上电并按结果返回，不会把"开关为 0"记成失败
static BOOLEAN
vidIep2ChainUp (PGPU_DEVICE Dev)
{
  RkgVidIep2ChainUp(Dev);
  return (Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running != FALSE) ? TRUE : FALSE;
}

static BOOLEAN
vidIep2ChainDown (PGPU_DEVICE Dev)
{
  RkgVidIep2ChainDown(Dev);
  return ((Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE) &&
          (Dev->Vid->Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;
}

// ---- 复位入口（VID-PLAT-RST，docs\video\platform\reset\design.md 的 IEP2 一节）----------------------------------------
// 次序：记下进入时的"IEP2 在运行"并把它置为 0 → 软复位表（IEP_CONFIG0 ← bit21，轮询 STATUS 的 bit0，上限
//   RKG_VID_IEP2_RST_POLLS）→ 失败时 CRU 复位表（SOFTRST_CON(45) 的 A、H、CORE 三根线，拉住、延时 5 µs、撤销）→ 关闭
//   一组分页（失败只写行，随后的强制复位重新确定分页状态）→ 设备级空页目录 → 强制复位并打开一组分页 → 中断打开表
//   （INT_CLR 与 INT_EN ← 0x33）→ 把"IEP2 在运行"恢复成进入时的值（与 RGA3 的复位入口同一做法：引擎的复位工作项进入时
//   为真，复位完成后 ISR 继续认领；下电链的停单元进入时已是 0，保持为 0，随后的关闭分页与下电表期间 ISR 不读窗口）。
//   日志写明走了哪一种复位与轮询次数。任一步失败（关闭分页除外）把 IEP2 标为失效、写一行 W 并返回；失败时"在运行"
//   为 0，ISR 不再读 IEP2 的窗口。
// 不做"能否访问 IEP2"判定、不重读开关、不重做"能否上电"（复位时电源与时钟都在，判定只核访问条件）：与 VDPU121、
//   RGA3 的复位入口同一约定。调用者是引擎的复位工作项与下电链的停单元，都在 PASSIVE_LEVEL、持 CtlLock（重新打开分页的
//   强制复位带约 100 ms 的长轮询，KeDelayExecutionThread 只能在 PASSIVE 用），两条调用路径都保证单元已上电；入口只在
//   窗口没有映射时拒绝。Stage 填内部失败段（可为 NULL），Fail 填失败点（可为 NULL），Done 填走过哪一路
//   （RKG_VID_IEP2_DONE_SOFT / _CRU，可为 NULL）
NTSTATUS
RkgVidIep2Reset (struct _GPU_DEVICE *Dev, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk, uint32_t *Done)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_IEP2];
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL FailRst;
  RKG_VID_SEQ_FAIL FailMmu;
  RKG_VID_MMU_RUN  Mmu;
  uint32_t         Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t         Dte = 0u;
  uint32_t         Polls = 0u;
  BOOLEAN          KeepRun;
  NTSTATUS         St;

  if (Stage != NULL) {
    *Stage = 0u;
  }
  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Chk != NULL) {
    RtlZeroMemory(Chk, sizeof(*Chk));
  }
  if (Done != NULL) {
    *Done = 0u;
  }
  if (Dev->Vid->HaveIep2 == FALSE || Dev->Vid->Iep2 == NULL) {
    // 窗口：软复位与重新打开分页都要写它。没有映射时不写任何寄存器，也不标失效（主机的资源问题）
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: iep2 reset refused: the iep2 window is not mapped (window 0x%08llx, mapped %p); not a single "
             "register is written", (unsigned long long)Dev->Vid->Iep2Phys.QuadPart, Dev->Vid->Iep2);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 1：记下进入时的"在运行"（结束时恢复成它），再置为 0（经同步例程；在途的 ISR 已经读完并返回，此后 ISR 不再读
  //    窗口）。下电链的停单元进入时标志已是 0：单元仍带电、时钟与分页都在，照样复位
  KeepRun = (S->Running != FALSE) ? TRUE : FALSE;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, FALSE);
  GpuLog('I', "video: iep2 reset start: soft reset, the cru reset if the status bit never reads back 1, then one iommu "
         "group reopened after a force reset");
  GpuLogPersist();                     // 第一笔写 IEP2 窗口的寄存器之前落盘
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  // 2：软复位（轮询上限 RKG_VID_IEP2_RST_POLLS）
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-soft-reset", 0u);
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidIep2SeqSoftReset(&RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
    // 3：软复位没有完成：拉 CRU 的复位线（表内已按次序撤销，复位线不留在拉着）
    RkgVidSeqLogFail("iep2-soft-reset", &FailRst);
    GpuLog('W', "video: iep2 reset: the soft reset did not finish in %lu poll(s); the cru reset table runs",
           (ULONG)FailRst.Polls);
    RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-cru-reset", 0u);
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    if (RkgVidIep2SeqCruReset(&RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
      RkgVidSeqLogFail("iep2-cru-reset", &FailRst);
      if (Stage != NULL) {
        *Stage = VID_IEP2_RST_CRU;
      }
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('W', "video: iep2 reset failed at stage %lu (cru): the unit is marked broken until the device restarts",
             (ULONG)VID_IEP2_RST_CRU);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
      return STATUS_IO_DEVICE_ERROR;
    }
    if (Done != NULL) {
      *Done |= RKG_VID_IEP2_DONE_CRU;
    }
    GpuLog('I', "video: iep2 reset: the cru reset table done");
  } else {
    if (Done != NULL) {
      *Done |= RKG_VID_IEP2_DONE_SOFT;
    }
    GpuLog('I', "video: iep2 reset: soft reset done (%lu poll(s))", (ULONG)FailRst.Polls);
  }
  // 4：关闭一组分页。失败只写一行：下面的强制复位会把分页状态重新确定下来
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  if (vidIep2MmuOff(Dev, &Mmu) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("iep2-iommu-off", Mmu.Group, &Mmu.Seq);
    GpuLog('W', "video: iep2 reset: closing the iommu group failed; the force reset that follows reopens it");
  }
  // 5：设备级空页目录（与 vdec0、编码核、VDPU121、rkjpegd、VEPU121、RGA3 共用一张）。分配失败标失效
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    if (Stage != NULL) {
      *Stage = VID_IEP2_RST_DIR;
    }
    GpuLog('W', "video: iep2 reset: the device level empty page directory is not available 0x%08x; the unit is marked "
           "broken until the device restarts", St);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
    return St;
  }
  // 6：强制复位并打开一组分页
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  if (vidIep2MmuOn(Dev, Dte, &Mmu, &Polls) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("iep2-iommu-on", Mmu.Group, &Mmu.Seq);
    if (Stage != NULL) {
      *Stage = VID_IEP2_RST_MMU;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    GpuLog('W', "video: iep2 reset failed at stage %lu (mmu): the unit is marked broken until the device restarts",
           (ULONG)VID_IEP2_RST_MMU);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 7：中断打开表（先清 INT_CLR，再打开 INT_EN ← 0x33）。复位把中断使能清掉，这里重新打开
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, "iep2-irq-mask-on", 0u);
  RtlZeroMemory(&FailMmu, sizeof(FailMmu));
  if (RkgVidSeqRun(RkgVidIep2SeqIrqOn, RKG_VID_IEP2_IRQ_ON_COUNT, &RkgVidSeqCbCru, &Ctx, Rec, &FailMmu) == 0u) {
    RkgVidSeqLogFail("iep2-irq-mask-on", &FailMmu);
    if (Stage != NULL) {
      *Stage = VID_IEP2_RST_IRQ;
    }
    if (Fail != NULL) {
      *Fail = FailMmu;
    }
    GpuLog('W', "video: iep2 reset failed at stage %lu (irq): the unit is marked broken until the device restarts and "
           "stays out of the interrupt path", (ULONG)VID_IEP2_RST_IRQ);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_IEP2);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 8：把"IEP2 在运行"恢复成进入时的值（经同步例程）。为真之后 ISR 才读写 IEP2 的窗口；为假（下电链的停单元）保持
  //    为假，标志由下电链自己管
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_IEP2, KeepRun);
  GpuLog('I', "video: iep2 reset done; paging opened on one iommu group (dte 0x%08x, force-reset polls %lu)", Dte,
         (ULONG)Polls);
  S->CheckRefused = 0u;                // 判定拒绝与读数无效共用的原因段在复位成功时结束
  return STATUS_SUCCESS;
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 IEP2 一节）------------------------------------
// 一路电平中断（SPI 117，索引 26），同时是 IEP2 与它的 IOMMU 的中断。video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经
//   单元描述的 Isr 槽调用 RkgVidIep2Isr，排在 RGA3 的两路之后、表的最后。"IEP2 在运行"为假或窗口没有映射时立即返回 FALSE、一笔寄存器都不读；为真时
//   先按一组 IOMMU 的 Bank 调 RkgVidMmuIsrGroup（读 INT_STATUS、记下故障地址与状态、按现行规则屏蔽与清除），再读
//   INT_STS：RkgVidIep2Claim（0x33）为真时存下读数、把读数写回 INT_CLR（写 1 清，只清这次读到的位）、把读数并进
//   待处理位；RkgVidIep2Pend（0x31）为真时置起"有待处理"位。两个来源任一认领即认领这一路，计数后返回 TRUE。认领照
//   厂商的 iep2_irq：先读 INT_STS、再写 INT_CLR，只有 0x31 的位为 0 才不算有效中断（本驱动把 0x33 里的 bit1 OSD_MAX
//   也算认领，因为它已经清了源；0x31 只决定作业的结束）。清除与厂商不同：厂商写 0xffffffff；bit1 不结束作业，只有
//   bit1 的一次中断里，读与写之间置起的 bit0（帧完成）会被一并清掉，作业等到软件超时。写回读数时新置起的位留在
//   寄存器里，电平线保持，下一次进 ISR 认领（与主线 RGA3 驱动写回 INT_RAW 读数同一写法）
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:649-662]
//   [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rga/rga3-hw.c:293-302]。
// 待处理位的取走者只有一个（接入引擎之后是 vdec.c 的 DPC 一段，接入之前没有取走者，只计数）。ISR 不取锁、不等待、
//   不分配、不写日志。
// RkgVidMmuIsrGroup 在页错误分支按 RKG_VID_MMU_GROUPS 写每一组的 INT_MASK，它会读 Bases[1]：IEP2 只有一组，表按
//   RKG_VID_MMU_GROUPS 项各填同一组（第二遍是对同一个 0x81C 的写 0，幂等，不碰 +0x840 起的下一组）
static const uint16_t vidIep2MmuIsrBase[RKG_VID_MMU_GROUPS] = {
  RKG_VID_IEP2_MMU_BASE, RKG_VID_IEP2_MMU_BASE
};
RKGPU_W_STATIC_ASSERT(sizeof(vidIep2MmuIsrBase) / sizeof(vidIep2MmuIsrBase[0]) == RKG_VID_MMU_GROUPS,
                      "vidIep2MmuIsrBase has one entry per RKG_VID_MMU_GROUPS: RkgVidMmuIsrGroup reads Bases[H] for "
                      "every group when a page fault is claimed");

BOOLEAN
RkgVidIep2Isr (PGPU_DEVICE Dev)
{
  uint32_t St;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE || Dev->Vid->Iep2 == NULL) {
    return FALSE;                                  // IEP2 没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  // 先处理 IOMMU 一组：故障地址与状态只能从它读，先读它故障信息不丢
  if (RkgVidMmuIsrGroup(Dev->Vid->Iep2, vidIep2MmuIsrBase, RKG_VID_IEP2_MMU_GROUP, &Dev->Vid->IrqPendIep2Mmu,
                        &Dev->Vid->IrqIep2Iova, &Dev->Vid->IrqIep2Status) != 0u) {
    Claimed = 1u;
  }
  // 再读 INT_STS：认领时存下原值（ISR 清源之后读不回），把读数写回 INT_CLR 撤电平线（只清读到的位）；只有 0x31 的位
  //   才置待处理位
  St = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_INT_STS_REG));
  if (RkgVidIep2Claim(St) != 0u) {
    Dev->Vid->IrqIep2IntSts = St;
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_INT_CLR_REG), St);
    if (RkgVidIep2Pend(St) != 0u) {
      InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendIep2, (LONG)St);
    }
    Claimed = 1u;
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 两个来源都是 0：不是 IEP2 的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqIep2IsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// ---- 引擎回调（本文件末尾的引擎描述 RkgVidEngDescIep2 引用）---------------------------------------------------------
// IEP2 是一个主引擎（RKG_VID_ENGINE_IEP2）与一个视频处理节点 "IEP2"：窗口、切换页目录、屏蔽补写与单元复位在这里，
//   作业路径的日志行在本文件末尾的引擎适配段，故障解码在 vdec.c（vidEngIep2Fault；VID_ENG_LOG 的行文读 ISR 存下的
//   读数，不读窗口）。作业描述 RkgVidJobIep2 在
//   video_iep2_calc.h；待处理位的取走者只有一个（vdec.c 的 RkgVidJobDpc 里的 vidIep2JobDpc）。

// 窗口回调：本单元的窗口映射。不在运行或窗口没有映射时返回 NULL：启动作业的第一道判定因此不写任何寄存器（VDPU121、
//   rkjpegd、VEPU121 四核与 RGA3 两核的同一做法），探测与上电链的窗口访问走各自的前提判定，不经这里
volatile UCHAR *
RkgVidIep2Window (PGPU_DEVICE Dev)
{
  if (Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE || Dev->Vid->HaveIep2 == FALSE || Dev->Vid->Iep2 == NULL) {
    return NULL;
  }
  return Dev->Vid->Iep2;
}

// 一组 INT_MASK 的一笔写与读回（打开 RKG_VID_IRQ_MASK_ON / 屏蔽 RKG_VID_IRQ_MASK_OFF）。上电链的末步、它的回退与复位
//   之后的补写（RkgVidIep2MaskOn）共用。写经 RkgVidSeqCbCru：这一笔写窗口的 D 行由 vidSeqWr 写。
//   返回 1 = 写好并读回；0 = 读回不符，Fail 填步号、窗口内偏移、期望值与最后读数
static uint32_t
vidIep2EngIrqMask (PGPU_DEVICE Dev, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX Ctx;
  uint32_t        Off = RKG_VID_IEP2_MMU_BASE + RKG_VID_IEP2_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_MASK;
  uint32_t        Rd;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_IEP2, Seq, 0u);
  RtlZeroMemory(Fail, sizeof(*Fail));
  RkgVidSeqCbCru.Wr(&Ctx, RKG_VID_SP_IEP2, Off, Val);
  Rd = RkgVidSeqCbCru.Rd(&Ctx, RKG_VID_SP_IEP2, Off);
  if (Rd != Val) {
    Fail->Step = 1u;
    Fail->Space = RKG_VID_SP_IEP2;
    Fail->Off = Off;
    Fail->Expect = Val;
    Fail->Last = Rd;
    Fail->Polls = 1u;
    return 0u;
  }
  return 1u;
}

// 切换页目录：与 vdec0、VDPU121、rkjpegd、VEPU121、RGA3 同一张切换表，用 IEP2 的一组 Bank。DirPa 是提交时记下的第 2 版
//   影子目录物理地址（与 vdec0、编码核、VDPU121、rkjpegd、VEPU121、RGA3 共用每进程那一份），上下文 Quiet：启动可能在
//   DPC 里，不写逐笔 D 行
uint32_t
RkgVidIep2Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  RkgVidSeqCtxInit(&Sc, Dev, RKG_VID_UNIT_IEP2, "switch", 0u);
  Sc.Quiet = 1u;
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCbCru, &Sc, &RkgVidMmuBankIep2, Dte, Out);
}

// 复位之后的一笔屏蔽补写（引擎描述的 MaskOn）：一组 INT_MASK ← 页错误与总线错两位，写后读回核对。复位入口重新打开
//   分页时把这一组写成 0（打开表的第 6 子步），这里写回屏蔽。不在运行或窗口没有映射时不写；读回不符写一行 E
NTSTATUS
RkgVidIep2MaskOn (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_FAIL Fail;

  if (Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE || Dev->Vid->HaveIep2 == FALSE || Dev->Vid->Iep2 == NULL) {
    return STATUS_DEVICE_NOT_READY;
  }
  if (vidIep2EngIrqMask(Dev, "iep2-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail("iep2-irq-mask-on", &Fail);
    return STATUS_IO_DEVICE_ERROR;
  }
  return STATUS_SUCCESS;
}

// 单元复位（引擎描述的 UnitReset）：软复位，等不到时按 CRU 复位表再试；之后关闭一组分页、强制复位并重新打开、重新
//   打开中断（RkgVidIep2Reset）。失败时入口按失败的种类标失效。PASSIVE、持 CtlLock，调用者是引擎的复位工作项与下电链
//   的停单元。计数按走过的那一路分别累加（与 vdec1 的同一口径）：软复位完成记软复位，CRU 复位表完成记硬复位
NTSTATUS
RkgVidIep2EngUnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  uint32_t Done = 0u;
  NTSTATUS St = RkgVidIep2Reset(Dev, NULL, NULL, NULL, &Done);

  if ((Done & RKG_VID_IEP2_DONE_SOFT) != 0u) {
    InterlockedIncrement(&E->VidRecoverSoft);
  }
  if ((Done & RKG_VID_IEP2_DONE_CRU) != 0u) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// ---- 检测结果的读回（共享头的检测结果段；Escape 0xE0C）------------------------------------------------------------------------
// 一个作业的检测结果：0x400～0x434 的 14 个统计（[10] 是 0x428 的 OSD 区数），区 i 的 0x440 + 8i 与 0x444 + 8i（只读
//   前 min(区数, 8) 个区），0x480～0x4EC 的 28 个运动向量直方字。每个作业 14 + 2 × min(区数, 8) + 28 = 42～58 个读。
//   厂商在作业结束之后、下一个作业之前读它们，只读前 dect_osd_cnt 个区、数组是 8 个
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:698-760]
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h（RO_PD_TCNT～RO_MV_HIST_BIN 的偏移）]
// 调用的前提是 Read 为真（DPC 判定了在飞作业）与 IEP2 在运行、窗口已映射；任一不成立就一笔寄存器都不读，只填判定与
//   ReadOk = 0（与编码核的结果读回同一口径）。DPC 里调用：不取 CtlLock、不等待、不分配、不写日志。
#define VID_IEP2_DECT_COUNT   14u      // 0x400～0x434
#define VID_IEP2_OSD_BASE     0x440u   // 区 i 的 X 在 0x440 + 8i、Y 在 0x444 + 8i
#define VID_IEP2_OSD_STRIDE   8u
#define VID_IEP2_OSD_AREAS    8u       // 硬件最多报 8 个区
#define VID_IEP2_MV_BASE      0x480u   // 0x480～0x4EC 的 28 个字

RKGPU_W_STATIC_ASSERT(VID_IEP2_DECT_COUNT == (uint32_t)RKGPU_VIEP_DECT_COUNT,
                      "the readback reads one word per Dect[] entry");
RKGPU_W_STATIC_ASSERT(VID_IEP2_OSD_AREAS == (uint32_t)RKGPU_VIEP_OSD_AREAS,
                      "the readback caps the OSD areas at the shared-header count");
RKGPU_W_STATIC_ASSERT(VID_IEP2_OSD_AREAS * 2u == (uint32_t)RKGPU_VIEP_OSD_COUNT,
                      "two registers per OSD area fill the Osd[] array");
RKGPU_W_STATIC_ASSERT(RKG_VID_IEP2_DECT_BASE + VID_IEP2_DECT_COUNT * 4u <= VID_IEP2_OSD_BASE,
                      "the 14 detection words fit before the OSD area block");

VOID
RkgVidIepResultSnap (PGPU_DEVICE Dev, uint32_t Fence, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus,
                     rkgpu_video_iep_result *Out)
{
  volatile UCHAR *Win;
  uint32_t        Dect[RKGPU_VIEP_DECT_COUNT];
  uint32_t        Osd[RKGPU_VIEP_OSD_COUNT];
  uint32_t        Mv[RKGPU_VIEP_MV_COUNT];
  uint32_t        N;
  uint32_t        I;

  if (Out == NULL) {
    return;
  }
  Win = RkgVidIep2Window(Dev);
  if ((Read == 0u) || (Win == NULL)) {
    // 没有执行、IEP2 不在运行或窗口没有映射：一笔寄存器都不读，只填判定（Status 也为 0）
    RkgpuViepResultFill(Out, Fence, Verdict, 0u, 0u, NULL, NULL, NULL);
    return;
  }
  RtlZeroMemory(Dect, sizeof(Dect));
  RtlZeroMemory(Osd, sizeof(Osd));
  RtlZeroMemory(Mv, sizeof(Mv));
  for (I = 0u; I < VID_IEP2_DECT_COUNT; I++) {
    Dect[I] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_IEP2_DECT_BASE + I * 4u));
  }
  N = RkgpuViepOsdReads(Dect[10]);                 // 0x428 的 OSD 区数，超过 8 按 8 算
  for (I = 0u; I < N; I++) {
    Osd[I] = READ_REGISTER_ULONG((volatile ULONG *)(Win + VID_IEP2_OSD_BASE + (I / 2u) * VID_IEP2_OSD_STRIDE +
                                                    (I % 2u) * 4u));
  }
  for (I = 0u; I < (uint32_t)RKGPU_VIEP_MV_COUNT; I++) {
    Mv[I] = READ_REGISTER_ULONG((volatile ULONG *)(Win + VID_IEP2_MV_BASE + I * 4u));
  }
  // Status 是 ISR 认领中断时存下的 INT_STS：ISR 已写 INT_CLR 清源，此时再读 0x028 得到 0；没有 ISR 读数（软件超时、
  //   清队列）时填 0。RkgpuViepResultFill 只取 RkgpuViepOsdReads(Dect[10]) 个 OSD 字，其余项为 0
  RkgpuViepResultFill(Out, Fence, Verdict, 1u, (IsrStatus != NULL) ? *IsrStatus : 0u, Dect, Osd, Mv);
}





// ---- 引擎适配（VID-ENG-JOB）：IEP2（引擎 13）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

// IEP2 的页错误行与事件的状态字段：它的 ISR 记下的那一组 STATUS（只有一组）
static uint32_t
vidEngIep2PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid->IrqIep2Status;
}

// IEP2 的窗口缺失（在运行标志为真而窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者因此不再
//   补写"page directory switch, no step was written"
static uint32_t
vidEngIep2NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: iep2 job %u failed (window): pid %p, dir %llx: the window (0xFDBB0000) is not mapped (%p); no "
           "register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, (PVOID)Dev->Vid->Iep2, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

// IEP2 的结果环写入回调（引擎 13；≤ DISPATCH_LEVEL）：
//   判定之后、上报之前经 RkgVidIepResultSnap（video_iep2_hw.c）读回检测寄存器并按用户序号写进所属上下文的结果环。
//   Read 为真、IEP2 在运行且窗口已映射时每作业读 42～58 个检测寄存器（0x400～0x434、2 × min(区数, 8) 个 OSD 寄存器、
//   0x480～0x4EC），否则一笔寄存器都不读、ReadOk 为 0（判定照填）。不取 CtlLock：读的是本单元窗口，写的是内存里的环。
//   未包含用户序号（提交私有数据不足 16408 字节）或 UserSeq 为 0 时照旧写环（序号 0 的项查不到），与编码一侧相同。
static VOID
vidEngIep2ResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus)
{
  rkgpu_video_iep_result Res;

  RtlZeroMemory(&Res, sizeof(Res));
  RkgVidIepResultSnap(Dev, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, &Res);
  RkgVidIepResPut(Dev, J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
}

// ---- IEP2（引擎 13）的日志行：状态读数是 0x028 的 INT_STS（ISR 在清源之前存下的值），组只有一组（窗口内 +0x800）。
//      页错误之后不立刻复位（描述的 PfWaitEnd 为 TRUE，照厂商）：两组屏蔽由 ISR 写 0，作业执行到硬件超时之后按失败
//      上报，再复位；因此写"记录现场"与"硬件看门狗结束作业"两行（与编码核同一支）。越界与上报两行与 vdec0 共用
//      （行文不读窗口，组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套
static VOID
vidEngIep2MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_IEP2].Running == FALSE) || (Dev->Vid->Iep2 == NULL)) {
    return;
  }
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR));
}

static VOID
vidLogIep2Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: iep2 job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x raw 0x%08x mask 0x%08x dte 0x%08x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogIep2SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: iep2 job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not "
         "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogIep2Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: iep2 job %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging "
         "was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 INT_STS 的读数（ISR 存下的）、置起的错误位与那一组 IOMMU 的读数。IEP2 没有可读的出错状态字
static VOID
vidLogIep2Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: iep2 job %u failed (%s): pid %p, int_sts 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw "
         "0x%08x mask 0x%08x fault addr 0x%08x; the iep2 unit is reset before the next job", S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0]);
}

// 页错误之后不立刻复位（PfWaitEnd 为 TRUE）：一组的 INT_MASK 已由 ISR 写 0，作业照常执行到硬件超时（每个作业都写了
//   0x83FFFFFF），之后按失败上报并复位。这一行写现场，与编码核的同一支同形
static VOID
vidLogIep2PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                   uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: iep2 page fault group %lu addr 0x%08x%s (STATUS 0x%08x, int_sts 0x%08x): pid %p ctx %p fence "
         "%u; the group is masked and the job is left to the hardware timeout, then the iep2 unit is reset",
         (ULONG)Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, Status, (PVOID)(ULONG_PTR)S->Pid,
         S->Ctx, S->FenceId);
}

static VOID
vidLogIep2PfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group, ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: iep2 job %u ended by the hardware timeout after a page fault (int_sts 0x%08x, group %lu addr "
         "0x%08x): pid %p; reported failed, the iep2 unit is reset before the next job and the page fault is "
         "reported after that", S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid);
}

static VOID
vidLogIep2PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: iep2 iommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence "
         "to attribute it to); the iep2 unit is reset to reopen paging and unmask the group", Group, F->Iova);
}

static VOID
vidLogIep2PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "video: iep2 iommu group %u addr 0x%08x while the iep2 unit is being reset: counted, not reported",
         Group, F->Iova);
}

// IEP2 的日志行：开始、切换失败与切换完成、失败、页错误的现场/结束/没有作业/复位期间各行用本单元自己的（vidLogIep2*）；
//   越界与上报两行与 vdec0 共用（行文不读窗口，组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套。队列就绪
//   一行在本单元没有上电时不写（与编码核、VDPU121、rkjpegd、VEPU121、RGA3 同一做法）
static const VID_ENG_LOG vidLogIep2 = {
  .ShadWord = "dir ", .Start = vidLogIep2Start, .SwFail = vidLogIep2SwFail, .Switched = vidLogIep2Switched,
  .Fail = vidLogIep2Fail, .PfHit = NULL, .PfNoJob = vidLogIep2PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogIep2PfScene, .PfInReset = vidLogIep2PfInReset, .PfEnd = vidLogIep2PfEnd,
  .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// ---- IEP2（引擎 13）-----------------------------------------------------------------------------------------------------------
//   IEP2 是去隔行单元，主引擎是它自己（"IEP2" 视频处理节点，节点类型 PROC，接在 RGA3 节点之后）。单元号 8；窗口
//   0xFDBB0000 与它的一组 IOMMU（同一窗口 +0x800）均由本描述提供，窗口回调在单元不在运行或未映射时返回 NULL。作业
//   描述是 video_iep2_calc.h 的 RkgVidJobIep2（固定三笔 WORK_MODE ← 1、TIMEOUT_CFG ← 0x83FFFFFF、INT_EN ← 0x33，
//   60 个配置寄存器，启动笔 0x000 ← 1；判定的结束位 0x31、完成位 bit0、错误位 bit4/5、硬件超时 bit5）。切换页目录
//   用一组的 Bank（RkgVidMmuBankIep2）；单元复位是 video_iep2_hw.c 的 RkgVidIep2Reset，屏蔽补写是 RkgVidIep2MaskOn。
//   复位原因名用 RkgVidProcRstWhyName 与 vidProcRstPurgeWhy：错误位一档写 unit error，不写解码单元的 decoder error。
//   PfMasked 与 PfWaitEnd 取 TRUE（ISR 屏蔽这一组的中断，作业由硬件超时收尾之后再复位，
//   与编码核相同）；JudgeAfterStart 取 FALSE（用户段不写启动寄存器，启动前没有残留的启动位）。结果环照编码核：
//   UserSeqOff 是 RKG_VID_SUB_ENC_PRIV.UserSeq 的偏移（16400，单元 8 与编码共用提交私有数据），ResultPut 是
//   vidEngIep2ResultPut——判定之后读检测寄存器（0x400～0x4EC），填一项 rkgpu_video_iep_result 写进上下文的结果环，
//   用户态按用户的序号经 Escape 0xE0C 取（共享头 rk3588gpu_wddm.h）。没有 SRAM 行缓冲；Sys 写 process、日志行首 "video: iep2 "
const RKG_VID_ENG_DESC RkgVidEngDescIep2 = {
  .Unit = RKG_VID_SUB_UNIT_IEP2, .PwrUnit = RKG_VID_UNIT_IEP2, .Window = RkgVidIep2Window,
  .Job = &RkgVidJobIep2,
  .SwitchDir = RkgVidIep2Switch, .UnitReset = RkgVidIep2EngUnitReset,
  .MaskOn = RkgVidIep2MaskOn, .MmuSnap = vidEngIep2MmuSnap, .RstLine = "video: iep2 engine reset",
  .RstWhyName = RkgVidProcRstWhyName, .RstPurgeWhy = vidProcRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqIep2IsrCount),
  .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqIep2MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: iep2", .FaultDecode = vidEngIep2Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = TRUE, .NoWindow = vidEngIep2NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL,
  .ResultPut = vidEngIep2ResultPut,
  .PfStatus = vidEngIep2PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogIep2, .Sys = &RkgVidEngSysIep2, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 去隔行的节点没有 SRAM
};
