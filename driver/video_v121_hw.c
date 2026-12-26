// video_v121_hw.c：VDPU121（旧格式解码单元）的硬件侧——单元描述 RkgVidUnitDescVdpu121（快照表、两项判定、上电与
//   下电的序列函数、序列名与开关名都取自 video_v121_calc.h）、按需探测（Escape VIDEO_PROBE）单元 5 的探测体、按需
//   上电的上电链与整设备下电的下电链（RkgVidV121LifeUp、RkgVidV121LifeDown，开关 VideoLegacy 的读取在 video_hw.c 的
//   RkgVidSwitchesRead）、复位入口（RkgVidV121Reset）与 VDPU121 的中断分支（RkgVidV121Isr，DPC 一侧在 RkgVidV121Dpc）。
//   窗口 0xFDB50000 的识别与映射在 video_calc.h 与 device.c（只建映射、不访问）。
//   探测经 VDPU 公共段与低速段取放上电：先取公共段（RkgVidVdpuGet）、再取低速段（RkgVidVdpuLowGet，打开
//   GATE_CON(44) 的 bit1、5），然后跑本单元的上电表。VDPU121 不以 vdec0 在运行为前提，公共段单独上电的路径就是
//   VideoEnable 为 0 时的这一支。探测体自己做入口判定、上电与下电，不夹在 vdec0 的上下电之间。
//   上电链与下电链同样经公共段与低速段，次序见本文件"上电链与下电链"一段；VDPU121 的链完成之后它有"在运行"标志与两路
//   中断，上电链末尾为引擎 5 建立超时定时器与复位工作项（RkgVidRstInit），下电链开头停掉（RkgVidRstDone）；作业的启动、
//   完成判定与复位按本文件末尾的引擎描述 RkgVidEngDescV121 与作业描述（video_v121_calc.h 的 RkgVidJobV121 / RkgVidJobV121NoClr）。
//   模式 0 不访问窗口；模式 1 只读固定段（0x4DC、0x4E8、0x500）、强制复位之前的 IOMMU 四个寄存器与清缓存寄存器
//   0xC10（读 0xC10 之前写一行 D 并落盘）；模式 2 先读通路核对表，再强制复位并打开一组分页指向设备级空页目录，
//   记下强制复位完成的长轮询读次数，读打开分页之后的 IOMMU 四个寄存器、软复位前后的 DTE_ADDR 与
//   0x4E8 ← 1 之后每 1 µs 一次的 10 次读，关闭分页再下电。
//   视频单元任一在运行时按 STATUS_DEVICE_BUSY 拒绝（VDPU121 的上电链已上电，或 vdec0、vdec1 在运行），VDPU121
//   已失效时按 STATUS_INVALID_DEVICE_STATE 拒绝。日志行见 docs\video\platform\diagnostics\reference.md。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescV121。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）
#include "video_v121_calc.h"  // RKG_VID_SP_VDPU121、五张步骤表、快照表、两项判定、序列名与一组 IOMMU 的 Bank

// 软复位的轮询读次数（0x4E8 ← 1 之后每 1 µs 读一次）
#define VID_V121_SOFT_READS 10u

// 复位入口的分页失败分段（模式 2 的收尾按它决定还能不能下电）：0 = 强制复位四步失败（没有分页打开），1 = 打开分页
//   之后的分页状态不明（关不掉），2 = 分页已关或从来没有打开
#define VID_V121_MMU_FR       0u
#define VID_V121_MMU_BROKEN   1u
#define VID_V121_MMU_CLOSED   2u

static BOOLEAN vidV121ProbeBody(PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                                rkgpu_esc_video_probe_out *Out);
// 单元描述里的两条链（运行时的 VDPU121 节点上电与下电）：实现在 RkgVidV121LifeUp / LifeDown 之后
static BOOLEAN vidV121ChainUp(PGPU_DEVICE Dev);
static BOOLEAN vidV121ChainDown(PGPU_DEVICE Dev);

// ---- VDPU121 的单元描述 ----------------------------------------------------------------------------------------------
// 序列的四个回调、快照的读、判定拒绝的原因行、上电与下电的入口都是 video_hw.c 的公共实现，本单元只给出描述。
//   开关名与"何时上电"供上电链接线用（video_hw.c 的 RkgVidSwitchesRead 在 VDPU121 的链接入之后读取）

static uint32_t
vidV121CanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidV121CanPowerOn(&S->V121, Chk);
}

static uint32_t
vidV121CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidV121CanAccess(&S->V121, Chk);
}

static uint32_t
vidV121SeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  return RkgVidV121SeqPowerOn(Cb, Ctx, Fail, Roll);
}

static uint32_t
vidV121SeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidV121SeqPowerOff(Cb, Ctx, Fail);
}

const RKG_VID_UNIT_DESC RkgVidUnitDescVdpu121 = {
  .Ix = RKG_VID_UNIT_VDPU121,
  .Tag = "v121 ", .Broken = "the vdp121 unit is marked broken",
  .SeqUp = "v121-power-on", .SeqDown = "v121-power-off", .SeqRoll = "v121-rollback",
  .ChkPowerOn = "v121 power-on", .ChkAccess = "v121 access", .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },
  .Names = RkgVidV121SeqNames, .NameCount = RKG_VID_V121_SEQ_NAMES,
  .SnapRegs = RkgVidV121SnapRegs, .SnapCount = RKG_VID_V121_SNAP_REGS,
  .CanPowerOn = vidV121CanPowerOn, .CanAccess = vidV121CanAccess,
  .SeqPowerOn = vidV121SeqUp, .SeqPowerOff = vidV121SeqDown,
  .ChainUp = vidV121ChainUp, .ChainDown = vidV121ChainDown,
  .Isr = RkgVidV121Isr, .Dpc = RkgVidV121Dpc, .LifeDown = RkgVidV121LifeDown, .ReadCores = NULL,
  .SwName = L"VideoLegacy", .SwNameA = "VideoLegacy", .SwUnit = "the vdp121 unit",
  // 缺省开：值不存在时按 1 处理，节点照报、第一次用到时上电。VideoLegacy 为 1 不代表这一次一定上电：VDPU121 的
  //   窗口没有映射或单元已失效时整条链不执行
  .SwOnWhen = "when the node is first used (a video context or the first submission); the chain runs after the vdec0, av1 and vdec1 chains",
  .SwDefaultOn = 1u,
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION_V121, .ProbeVdec0 = FALSE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_VDPU121, .ProbeHaveWin = NULL, .ProbeBody = vidV121ProbeBody,
  .ProbeAfter = NULL,
};

// ---- 探测单元 5（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）------------------------------------------------------------
// 单元 5 的探测由 video_hw.c 的 RkgVidProbe 按本描述分发（ProbeVdec0 为 FALSE：不执行 vdec0 的上电表，经
//   RkgVidVdpuGet / RkgVidVdpuLowGet 取两段）。公共段做入口校验、开始行与上电前的 vdec0 快照，本文件的探测体做
//   其余的一切。窗口写的 D 行由驱动的 MMIO 写回调做（行首是上下文的序列名）；第一笔写窗口之前另落盘一次。

// 三项 CRU 读数（6 个寄存器）从快照结构抄进出参
static VOID
vidV121FillCru (const RKG_VID_V121_SNAP *S, uint32_t *Clksel98, uint32_t *Clksel99, uint32_t *Gate44,
                uint32_t *Gate45, uint32_t *Rst44, uint32_t *Rst45)
{
  *Clksel98 = S->Sel98;
  *Clksel99 = S->Sel99;
  *Gate44 = S->Gate44;
  *Gate45 = S->Gate45;
  *Rst44 = S->Rst44;
  *Rst45 = S->Rst45;
}

// 读 IOMMU 组（+0x800，组 0）的四个寄存器：DTE_ADDR、STATUS、INT_MASK、AUTO_GATING。调用前提："能否访问 VDPU121"
//   判定已通过。只读
static VOID
vidV121MmuRead (PGPU_DEVICE Dev, uint32_t *Dte, uint32_t *Status, uint32_t *IntMask, uint32_t *Gating)
{
  volatile UCHAR *Win = Dev->Vid->Vdpu121;
  uint32_t        Base = RKG_VID_V121_MMU_BASE + RKG_VID_V121_MMU_GROUP * 0x40u;

  *Dte = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
  *Status = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  *IntMask = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  *Gating = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_AUTO_GATING));
}

// 强制复位并打开一组分页（指向 Dte 的空页目录），并把强制复位四步里的长轮询读次数放进 *Polls（B6）。
//   执行器在成功时也把轮询点的读数次数填进 RkgVidSeqFail.Polls，但 RkgVidMmuOnRunBank 把整张表一次跑完之后这个数
//   被后面步骤的 0 覆盖，拿不到；因此把强制复位四步用执行器逐步执行（不改执行器），在第 13 步之后取它的 Polls，
//   其余步骤仍一次跑完。返回 RKG_VID_MMU_OK / _FAILED（一组时没有已打开的组要回退，不返回 _ROLLED/_BROKEN）
static uint32_t
vidV121MmuOn (PGPU_DEVICE Dev, uint32_t Dte, RKG_VID_MMU_RUN *Run, uint32_t *Polls)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t         Rec[RKG_VID_MMU_REC_COUNT + 1u];
  uint32_t         Count;
  uint32_t         I;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDPU121, "v121-iommu-on", 0u);
  Count = RkgVidMmuOnTable(&RkgVidMmuBankV121, RKG_VID_V121_MMU_GROUP, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  *Polls = 0u;
  for (I = 0u; I < RKG_VID_MMU_FR_STEPS; I++) {
    if (RkgVidSeqRun(&T[I], 1u, &RkgVidSeqCbCru, &Ctx, Rec, &Run->Seq) == 0u) {
      Run->Group = RKG_VID_V121_MMU_GROUP;
      return RKG_VID_MMU_FAILED;
    }
    if (T[I].No == RKG_VID_MMU_FR_NO_DONE) {
      *Polls = Run->Seq.Polls;                     // 第 13 步：长轮询读 DTE_ADDR 的次数
    }
  }
  if (RkgVidSeqRun(&T[RKG_VID_MMU_FR_STEPS], Count - RKG_VID_MMU_FR_STEPS, &RkgVidSeqCbCru, &Ctx, Rec,
                   &Run->Seq) == 0u) {
    Run->Group = RKG_VID_V121_MMU_GROUP;
    return RKG_VID_MMU_FAILED;
  }
  Run->Group = RKG_VID_V121_MMU_GROUP;
  return RKG_VID_MMU_OK;
}

// 关闭一组分页（模式 2 的收尾）。返回 1 = 关掉了，0 = 失败（分页状态不明）
static uint32_t
vidV121MmuOff (PGPU_DEVICE Dev, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDPU121, "v121-iommu-off", 0u);
  return RkgVidMmuOffRunBank(&RkgVidSeqCbCru, &Ctx, &RkgVidMmuBankV121, Run);
}
// 单元 5 的探测体（ProbeVdec0 为 FALSE：入口判定、取放两段、上电与下电都在这里）。返回 TRUE = 模式 2 的关闭分页
//   失败：不再下电、也不放两段的引用（分页状态不明，断电之前还要读它），电源状态由下一次探测的判定核对
static BOOLEAN
vidV121ProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                  rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    V;         // VDPU121 的快照（上电前、上电后、下电后；三项判定与 CRU 读数都用它）
  RKG_VID_USNAP    Vd;        // vdec0 的快照（出参 Snap 的上电后与下电后两行）
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_MMU_RUN  MmuRun;
  uint32_t         Dte;
  uint32_t         Polls;
  uint32_t         Soft[VID_V121_SOFT_READS];
  uint32_t         Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t         Res;
  uint32_t         I;
  NTSTATUS         St;
  BOOLEAN          LowOn = FALSE;    // 1 = 低速段的引用已在手
  BOOLEAN          PowOn = FALSE;    // 1 = VDPU121 的上电表已完成
  BOOLEAN          RstBroken = FALSE;// 1 = 失败已把 VDPU121 标为失效：下电带 RKG_VID_PWR_EVEN_BROKEN

  UNREFERENCED_PARAMETER(Vdec0On);
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDPU121, "v121", 0u);
  // 上电前的 VDPU121 快照：PMU 或 CRU 没有映射时整块清零，判定与出参的 CRU 读数都无从做起，不执行任何阶段
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &V);
  if (V.V121.Valid == 0u) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOPMU_VDPU121, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_V121_PWRCHK;
    Out->FailStep = 1u;
    return FALSE;
  }
  // 模式 1 与 2 要读写 VDPU121 的窗口：资源表里没有时不为一次必然失败的读写上电，不执行任何阶段
  if (In->mode != RKG_VID_PROBE_MODE_OFF && Dev->Vid->HaveVdpu121 == FALSE) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOWIN_VDPU121, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    return FALSE;
  }
  // VDPU121 已失效（上一次的回退、下电或复位失败）时按状态拒绝，不执行任何阶段
  if (Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].State == RKG_VID_ST_BROKEN) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BROKEN_VDPU121, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_INVALID_DEVICE_STATE;
    return FALSE;
  }
  // 视频单元任一在运行时三种模式都按"设备忙"拒绝：三种模式的前提都是 PD_VDPU 已断电，运行中的单元不能再上电一次
  if (RkgVidIsRunning(Dev) || Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_VDPU121, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
    return FALSE;
  }
  // 先取公共段（掩码为 0 时先做"能否上电"的五域判定、再执行公共段的上电表）。取失败整条不执行
  GpuLogPersist();                     // 序列开始前落盘（公共段与低速段的表写 PMU/CRU 的 D 行各自落盘）
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_VDPU121, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    if (Roll.Step != 0u) {             // 公共段上电失败后的回退也失败：掩码保持 0，公共段标失效（E 行已写）
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_VDPU_ROLLBACK, &Roll);
    } else if (Fail.Step != 0u) {      // 公共段的上电表失败、回退完成
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_VDPU_UP, &Fail);
    } else {
      // 判定拒绝：用当前快照重算一次判定，把项、偏移与读数填进出参
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
      (VOID)RkgVidVdpuCanPowerOn(&Vd.Vdec0, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_V121_VDPU_PWRCHK, &Chk);
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    }
    return FALSE;
  }
  // 取公共段之后、取低速段之前的 CRU 读数（出参的三组之一）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &V);
  vidV121FillCru(&V.V121, &Out->V121CruPreClksel98, &Out->V121CruPreClksel99, &Out->V121CruPreGate44,
                 &Out->V121CruPreGate45, &Out->V121CruPreRst44, &Out->V121CruPreRst45);
  // "能否为 VDPU121 上电"：公共段已上电，低速段还没取（取低速段的写要求公共段已上电，本判定核这一点）
  if (RkgVidV121CanPowerOn(&V.V121, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDPU121, RkgVidUnitDescVdpu121.ChkPowerOn, &Chk);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_V121_PWRCHK, &Chk);
    goto Put;
  }
  // 低速段的取（掩码由 0 变非 0 时执行上电表，打开 GATE_CON(44) 的 bit1、5）
  if (RkgVidVdpuLowGet(Dev, RKG_VID_UNIT_VDPU121) != RKG_VID_SEQ_DONE) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_V121_LOW_GET;
    Out->FailStep = 0u;                // 失败的步号、偏移与读数在 vdpu-low-get 的失败行里
    goto Put;                          // 掩码不变：VDPU121 一笔都没写
  }
  LowOn = TRUE;
  // VDPU121 的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VDPU121, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    if (St == STATUS_INVALID_DEVICE_STATE) {
      Out->Result = (uint32_t)St;
    } else if (Roll.Step != 0u) {      // 上电表失败后的回退也失败：VDPU121 标失效（E 行已写），电源状态不明
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_ROLLBACK, &Roll);
      RstBroken = TRUE;
      goto AfterBroken;                // 不放两段的引用：状态不明时关父时钟会挂总线
    } else if (St == STATUS_DEVICE_NOT_READY) {
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &V);
      (VOID)RkgVidV121CanPowerOn(&V.V121, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_V121_PWRCHK, &Chk);
      Out->Result = (uint32_t)St;
    } else {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_UP, &Fail);
    }
    goto PowerOff;
  }
  PowOn = TRUE;
  // 上电后的快照：出参的三组 CRU 读数之二与 vdec0 的 Snap 行
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &V);
  vidV121FillCru(&V.V121, &Out->V121CruUpClksel98, &Out->V121CruUpClksel99, &Out->V121CruUpGate44,
                 &Out->V121CruUpGate45, &Out->V121CruUpRst44, &Out->V121CruUpRst45);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_ON][0]);
  if (In->mode != RKG_VID_PROBE_MODE_OFF) {
    // "能否访问 VDPU121"：不通过时不读也不写，整条下电。原因行与"能否为 VDPU121 上电"的拒绝共用一个原因段
    if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VDPU121, NULL, &V, &Chk)) {
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_V121_ACCCHK, &Chk);
      goto PowerOff;
    }
    if (In->mode == RKG_VID_PROBE_MODE_READ) {
      // 模式 1 只读：固定段（0x4DC、0x4E8、0x500）的三个寄存器与强制复位之前的 IOMMU 四个寄存器。第一笔读之前落盘
      GpuLog('I', "video: probe unit %lu mode %lu: reading the vdp121 registers", (ULONG)In->unit, (ULONG)In->mode);
      GpuLogPersist();
      Out->V121IntStatus = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_INT));
      Out->V121SoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_SOFT));
      Out->V121StrmBase = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_STRM));
      vidV121MmuRead(Dev, &Out->V121MmuPreFrDte, &Out->V121MmuPreFrStatus, &Out->V121MmuPreFrIntMask,
                     &Out->V121MmuPreFrAutoGating);
      // 清缓存寄存器 0xC10 的含义不明（读它若挂死总线，最后一行 D 能指出是这一步）：由探测体自己写一行 D 并落盘
      GpuLog('D', "video: v121 probe: reading 0xc10");
      GpuLogPersist();
      Out->V121ClrCache = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_CLR_CACHE));
      GpuLog('I', "video: probe unit %lu mode %lu readings: int 0x%08x soft 0x%08x strm 0x%08x mmu dte 0x%08x status "
             "0x%08x int_mask 0x%08x gating 0x%08x clr_cache 0x%08x", (ULONG)In->unit, (ULONG)In->mode,
             Out->V121IntStatus, Out->V121SoftRst, Out->V121StrmBase, Out->V121MmuPreFrDte, Out->V121MmuPreFrStatus,
             Out->V121MmuPreFrIntMask, Out->V121MmuPreFrAutoGating, Out->V121ClrCache);
      goto PowerOff;
    }
    // 模式 2：通路核对表 → 强制复位并打开一组分页 → 打开之后的 IOMMU 读数 → 软复位前后的 DTE_ADDR 与 10 次读
    GpuLog('I', "video: probe unit %lu mode %lu: access guard, then force reset and open one iommu group",
           (ULONG)In->unit, (ULONG)In->mode);
    GpuLogPersist();                   // 第一笔写 VDPU121 窗口的寄存器之前落盘
    RtlZeroMemory(&Fail, sizeof(Fail));
    Rec[0] = 0u;
    Rec[RKG_VID_REC_VDPU] = 0u;
    Rec[RKG_VID_REC_RKVDEC0] = 0u;
    if (RkgVidSeqRun(RkgVidV121SeqRstGuard, RKG_VID_V121_ACCESS_STEPS, &RkgVidSeqCbCru, &Ctx, Rec, &Fail) == 0u) {
      RkgVidSeqLogFail("v121-guard", &Fail);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_GUARD, &Fail);
      goto PowerOff;
    }
    // 设备级空页目录（与 vdec0、编码核共用一张）；分配失败不写任何 IOMMU 寄存器
    St = RkgVidMmuDirDte(Dev, &Dte);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      Out->FailStage = RKGPU_VID_PROBE_STAGE_V121_MMU;
      Out->FailStep = 0u;
      goto PowerOff;
    }
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidV121MmuOn(Dev, Dte, &MmuRun, &Polls) != RKG_VID_MMU_OK) {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_MMU, &MmuRun.Seq);
      // 强制复位四步失败（步号 10～13）时没有打开分页；打开分页的命令（第 8 步）之后失败时分页状态不明，先尝试关闭
      if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
        RtlZeroMemory(&MmuRun, sizeof(MmuRun));
        if (vidV121MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
          RkgVidSeqLogFailGroup("v121-iommu-off", MmuRun.Group, &MmuRun.Seq);
          GpuLog('E', "video: vdp121 probe mode 2: closing the iommu group failed; the vdp121 unit is marked broken "
                 "until the device restarts");
          RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
          RstBroken = TRUE;
          goto AfterBroken;
        }
      }
      goto PowerOff;
    }
    Out->V121ForceResetPolls = Polls;
    vidV121MmuRead(Dev, &Out->V121MmuPostOnDte, &Out->V121MmuPostOnStatus, &Out->V121MmuPostOnIntMask,
                   &Out->V121MmuPostOnAutoGating);
    // 软复位之前的 DTE_ADDR、0x4E8 ← 1 之后每 1 µs 读一次（共 10 次）与软复位之后的 DTE_ADDR
    Out->V121DtePreSoftRst = Out->V121MmuPostOnDte;
    RkgVidSeqCbCru.Wr(&Ctx, RKG_VID_SP_VDPU121, RKG_VID_V121_SOFT, 1u);
    for (I = 0u; I < VID_V121_SOFT_READS; I++) {
      Soft[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_SOFT));
      if (I + 1u < VID_V121_SOFT_READS) {
        RkgVidSeqCbCru.DelayUs(&Ctx, 1u);
      }
    }
    Out->V121SoftRstRead0 = Soft[0];
    Out->V121SoftRstRead1 = Soft[1];
    Out->V121SoftRstRead2 = Soft[2];
    Out->V121SoftRstRead3 = Soft[3];
    Out->V121SoftRstRead4 = Soft[4];
    Out->V121SoftRstRead5 = Soft[5];
    Out->V121SoftRstRead6 = Soft[6];
    Out->V121SoftRstRead7 = Soft[7];
    Out->V121SoftRstRead8 = Soft[8];
    Out->V121SoftRstRead9 = Soft[9];
    Out->V121DtePostSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_MMU_BASE +
                                                                  RKG_VID_V121_MMU_GROUP * 0x40u +
                                                                  RKG_VID_MMU_DTE_ADDR));
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidV121MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("v121-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: paging close failed; the vdp121 unit is marked broken until the device restarts");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_MMU, &MmuRun.Seq);
      RstBroken = TRUE;
      goto AfterBroken;                // 关闭分页失败：不下电、不放引用（分页状态不明）
    }
  }
PowerOff:
  // 下电表（判定拒绝、读数无效与模式 2 的复位失败也整条下电；下电任一步失败即停，VDPU121 标失效）
  if (PowOn) {
    GpuLogPersist();
    RtlZeroMemory(&Fail, sizeof(Fail));
    St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDPU121, RstBroken ? RKG_VID_PWR_EVEN_BROKEN : 0u, &Fail);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_DOWN, &Fail);
      goto After;                      // 下电失败：低速段与公共段的引用不放（VDPU121 仍上电）
    }
    PowOn = FALSE;
    RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &V);
    vidV121FillCru(&V.V121, &Out->V121CruDownClksel98, &Out->V121CruDownClksel99, &Out->V121CruDownGate44,
                   &Out->V121CruDownGate45, &Out->V121CruDownRst44, &Out->V121CruDownRst45);
  }
  if (LowOn) {                         // 放低速段（在下电表之后：本单元的时钟先关、父时钟后关）
    if (RkgVidVdpuLowPut(Dev, RKG_VID_UNIT_VDPU121) != RKG_VID_SEQ_DONE) {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      Out->FailStage = RKGPU_VID_PROBE_STAGE_V121_LOW_PUT;
      Out->FailStep = 0u;
      goto After;                      // 掩码不变：低速段仍持有，公共段不能先断
    }
    LowOn = FALSE;
  }
Put:
  // 放公共段（掩码清到 0 时执行公共段的下电表；失败把 VDPU121 标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_VDPU121, &Fail) != RKG_VID_SEQ_DONE) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_V121_VDPU_DOWN, &Fail);
  }
After:
  // 下电后的快照（下电失败也把实际状态读进出参；没有执行到上电的失败在快照里如实反映）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &V);
  if (Out->V121CruDownClksel98 == 0u && Out->V121CruDownClksel99 == 0u && Out->V121CruDownGate44 == 0u &&
      Out->V121CruDownGate45 == 0u && Out->V121CruDownRst44 == 0u && Out->V121CruDownRst45 == 0u) {
    // 没走到下电：下电后的一组按实际读数填
    vidV121FillCru(&V.V121, &Out->V121CruDownClksel98, &Out->V121CruDownClksel99, &Out->V121CruDownGate44,
                   &Out->V121CruDownGate45, &Out->V121CruDownRst44, &Out->V121CruDownRst45);
  }
  return FALSE;
AfterBroken:
  // 状态不明：不下电、不放两段的引用，电源状态由下一次探测的判定核对；下电后的一组 CRU 读数按实际状态填
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &V);
  vidV121FillCru(&V.V121, &Out->V121CruDownClksel98, &Out->V121CruDownClksel99, &Out->V121CruDownGate44,
                 &Out->V121CruDownGate45, &Out->V121CruDownRst44, &Out->V121CruDownRst45);
  return TRUE;
}

// ---- 上电链与下电链（VID-PLAT-PWR-EN 的 VDPU121 部分；调用点是整设备下电的 RkgVidLifeDown 与运行时电源的 ChainUp / ChainDown）-------
// 上电链在 VDPU121 节点按需上电时执行；下电链由 ChainDown 与整设备下电的 RkgVidLifeDown 调（上电的反序）。两处都在
//   PASSIVE_LEVEL、持 CtlLock。失败只关 VDPU121：vdec0、AV1、vdec1 与编码的门控、电源位、分页与"在运行"标志不受影响，
//   设备启动与回到 D0 不因此失败。
// 上电链的次序：取公共段引用（RkgVidVdpuGet：掩码为 0 时公共段单独上电，VideoEnable 为 0 的独立
//   路径走这一支；vdec0 已占着时只置位、不产生写）→ 重读快照、"能否为 VDPU121 上电"判定（不通过时放引用、写一行 E、
//   结束）→ 取低速段（RkgVidVdpuLowGet：掩码由 0 变非 0 时打开 GATE_CON(44) 的 bit1、5）→ 上电表 → 重读快照、"能否
//   访问 VDPU121" → 通路核对表 → 软复位（等不到就绪时按 CRU 复位表拉住再撤销）→ 设备级空页目录、已打开分页的一组先
//   关闭、强制复位并打开一组分页（打开的第 6 子步写 INT_MASK ← 0）→ 写一行 I → 置"VDPU121 在运行" → 一组 INT_MASK
//   打开页错误与总线错两位。
//   置标志在打开屏蔽之前：标志为假期间到来的中断会被 ISR 丢掉，靠打开分页写死的 INT_MASK ← 0 保证它不会到来。
// "能否为 VDPU121 上电"放在取公共段之后、取低速段之前：判定要求公共段已上电（GATE_CON(44) 的 bit0、2 与选源），
//   取低速段的写又要求同一状态；判定失败时只放公共段，低速段的掩码不动。
// 下电链的次序：一组 INT_MASK ← 0 → 清"VDPU121 在运行" → 关闭分页 → 下电表 → 放低速段 → 放公共段引用。先屏蔽再清
//   标志：屏蔽之前的最后一路中断由标志为真的 ISR 认领并清源。屏蔽写 0 失败时清标志推到关闭分页之后（关闭分页的第 3
//   子步会再写一次 0），在此之前标志仍为真，不会形成中断风暴（与 vdec0、vdec1 的下电链同一规则）。

// 上电链的失败阶段（E 行写它，收尾按它决定要关什么）
#define VID_V121_UP_VDPU       1u   // 取公共段失败：VDPU121 的一笔都没写，引用也没有取到
#define VID_V121_UP_PWRCHK     2u   // "能否为 VDPU121 上电"判定拒绝：引用要放回，VDPU121 没有上电
#define VID_V121_UP_LOW        3u   // 取低速段失败：低速段的掩码不变，放公共段即可
#define VID_V121_UP_PWRSEQ     4u   // 上电表失败：入口已回退到断电，低速段与公共段要放
#define VID_V121_UP_ROLL       5u   // 上电表失败且回退也失败：VDPU121 已标失效、电源状态不明，两段引用保留
#define VID_V121_UP_ACCCHK     6u   // "能否访问 VDPU121"判定拒绝：已上电，按下电表与两段引用反序回退
#define VID_V121_UP_GUARD      7u   // 通路核对表失败：同上
#define VID_V121_UP_SOFTRST    8u   // 软复位与 CRU 复位都失败：同上
#define VID_V121_UP_MMU        9u   // 空页目录取不到与打开一组分页失败（第 8、9 步失败时已补关一次）
#define VID_V121_UP_MMU_BROKEN 10u  // 关闭已打开的分页失败（含打开失败后的补关失败）：分页状态不明，两段引用保留
#define VID_V121_UP_IRQ        11u  // 一组 INT_MASK ← 3 失败：屏蔽写回 0，再反序回退

// 复位入口的内部失败段（Stage 出参的取值）。1～4 与 5 都把 VDPU121 标为失效；段 5（已打开的一组关不掉）分页状态
//   不明，调用者不下电、不放两段引用；段 4 的失败分页已关（或从来没有打开），照常反序回退
#define VID_V121_RST_SOFT       1u   // 软复位表的步骤失败（等 0x4E8 归 0 超时）
#define VID_V121_RST_CRU        2u   // 软复位没有完成之后的 CRU 复位表失败（表内已补撤销，复位线不留在拉着）
#define VID_V121_RST_GUARD      3u   // 复位之后的通路核对表失败（0x4DC 读到全 1）
#define VID_V121_RST_MMU        4u   // 关闭已打开的一组或强制复位加打开一组分页失败
#define VID_V121_RST_MMU_BROKEN 5u   // 关闭已打开的一组也失败：分页状态不明，调用者不下电、不放两段引用

// 一组 INT_MASK 的一笔写与读回（打开 RKG_VID_IRQ_MASK_ON / 屏蔽 RKG_VID_IRQ_MASK_OFF；对照 vdec0 的两张屏蔽表）。
//   写经 RkgVidSeqCbCru 的写回调：VDPU121 窗口的每一笔写之前写一行 D 并落盘（vidSeqWr）。返回 1 = 写好并读回；
//   0 = 读回不符，Fail 填步号、窗口内偏移、期望值与最后读数
static uint32_t
vidV121IrqMask (PGPU_DEVICE Dev, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX Ctx;
  uint32_t        Off = RKG_VID_V121_MMU_BASE + RKG_VID_V121_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_MASK;
  uint32_t        Rd;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDPU121, Seq, 0u);
  RtlZeroMemory(Fail, sizeof(*Fail));
  RkgVidSeqCbCru.Wr(&Ctx, RKG_VID_SP_VDPU121, Off, Val);
  Rd = RkgVidSeqCbCru.Rd(&Ctx, RKG_VID_SP_VDPU121, Off);
  if (Rd != Val) {
    Fail->Step = 1u;
    Fail->Space = RKG_VID_SP_VDPU121;
    Fail->Off = Off;
    Fail->Expect = Val;
    Fail->Last = Rd;
    Fail->Polls = 1u;
    return 0u;
  }
  return 1u;
}

// 强制复位并打开一组分页（上电链与复位入口共用；指向 Dte 的空页目录）。表由 Bank 生成，一组时没有已打开的组要回退，
//   不返回 _ROLLED/_BROKEN。返回 RKG_VID_MMU_OK / _FAILED（失败的一组与失败步在 Run 里）
static uint32_t
vidV121MmuOpen (PGPU_DEVICE Dev, uint32_t Dte, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDPU121, "v121-iommu-on", 0u);
  return RkgVidMmuOnRunBank(&RkgVidSeqCbCru, &Ctx, &RkgVidMmuBankV121, Dte, Run);
}

// 已打开分页的一组先关闭（上电链与复位入口共用）。按 STATUS 的分页位判：刚上电的单元没有打开分页，关闭表第 1 步的
//   停顿命令以"分页已打开"为前提，一笔关闭都不写。返回 1 = 没有要关的或已关掉，0 = 关不掉（分页状态不明）
static uint32_t
vidV121MmuCloseIfOpen (PGPU_DEVICE Dev, RKG_VID_MMU_RUN *Run)
{
  volatile UCHAR *Win = Dev->Vid->Vdpu121;

  if ((READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_V121_MMU_BASE + RKG_VID_V121_MMU_GROUP * 0x40u +
                                               RKG_VID_MMU_STATUS)) & RKG_VID_MMU_ST_PAGING) == 0u) {
    return 1u;                         // 这一组没有打开分页：没有要关的
  }
  RtlZeroMemory(Run, sizeof(*Run));
  return (vidV121MmuOff(Dev, Run) == RKG_VID_MMU_OK) ? 1u : 0u;
}

// 开关 VideoLegacyClrCache（适配器键的 DWORD，缺省 1）：上电链读一次，换算结果存进单元状态，作业生成时按它选作业描述
//   （1 = RkgVidJobV121 写清缓存一笔，0 = RkgVidJobV121NoClr 不写）。取值不是 0 或 1 时按 1 处理，同一取值只在第一次写
//   一行 W。值读不出来（键打不开或类型不对）与值不存在一样按缺省 1：这个开关只影响一条作业笔，不值得拒绝上电链
static VOID
vidV121ClrCacheRead (PGPU_DEVICE Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VDPU121];
  HANDLE           Key = NULL;
  ULONG            Value = 0ul;
  ULONG            Have = 0ul;
  uint32_t         Warn = 0u;
  NTSTATUS         St;

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (NT_SUCCESS(St) && Key != NULL) {
    Have = NT_SUCCESS(GpuRegQueryULong(Key, L"VideoLegacyClrCache", &Value)) ? 1ul : 0ul;
    ZwClose(Key);
  }
  S->ClrCache = RkgVidV121ClrCachePlan(Have, Value, &Warn);
  if (Warn != 0u && S->ClrCacheShown != Value) {
    S->ClrCacheShown = Value;
    GpuLog('W', "video: switch %lu from Parameters\\VideoLegacyClrCache is not 0 or 1: the clear-cache write stays on "
           "(0 leaves it out, 1 or absent writes it; the same value is only written once)", Value);
  }
}

VOID
RkgVidV121LifeUp (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VDPU121];
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_MMU_RUN  MmuRun;
  RKG_VID_MMU_RUN  MmuClose;
  RKG_VID_SEQ_CTX  Ctx;
  uint32_t         Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t         Dte;
  uint32_t         Status;
  uint32_t         Stage = 0u;
  uint32_t         Res;
  BOOLEAN          VdpuHeld = FALSE;     // 1 = 公共段的引用已在手
  BOOLEAN          LowHeld = FALSE;      // 1 = 低速段的引用已在手
  BOOLEAN          PowOn = FALSE;        // 1 = VDPU121 的上电表已完成
  BOOLEAN          MmuOpen = FALSE;      // 1 = 一组分页已由本链打开
  BOOLEAN          KeepRun = FALSE;      // 1 = 屏蔽写回 0 失败：标志留到关闭分页之后
  BOOLEAN          RefsKept;            // 1 = 收尾保留两段引用（回退失败、分页关不掉）：失败行的四个数按 0 显示
  NTSTATUS         St = STATUS_SUCCESS;

  if (S->Enable == 0u) {
    return;                              // 开关为 0（显式关闭）：不为 VDPU121 上电，一句日志都不记（值不存在时按缺省 1）
  }
  // 作业描述的开关：读一次存进单元状态（不写寄存器、不判硬件）。作业路径在运行期间按它选作业描述
  vidV121ClrCacheRead(Dev);
  // 资源表的视频中断少于 RKG_VID_IRQ_RES_VDPU121 路（旧的十二路表没有 VDPU121 的一对）时整条不执行：认领与清除它的两路
  //   中断做不到，上电并打开屏蔽之后中断无人认领、电平线保持。原因行只在第一次写，之后只计数（与 vdec1 的同一做法）
  if (Dev->Vid->IrqResCount < RKG_VID_IRQ_RES_VDPU121) {
    Dev->Vid->V121IrqRefused++;
    if (Dev->Vid->V121IrqRefused == 1u) {
      GpuLog('W', "video: v121 power-on chain skipped: the resource table has no vdp121 interrupt pair (irq lines %lu, "
             "need %lu); the vdp121 unit stays off", Dev->Vid->IrqResCount, (ULONG)RKG_VID_IRQ_RES_VDPU121);
    }
    return;
  }
  // 窗口没有映射与状态为失效两项各写一行 W（同一原因只在第一次写，之后只计数）；已在运行（重复的 D0）静默返回、
  //   不写日志（与 vdec1 相同）
  if (Dev->Vid->HaveVdpu121 == FALSE || Dev->Vid->Vdpu121 == NULL) {
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: v121 power-on chain skipped: the vdp121 window is not mapped (window 0x%08llx, mapped %p); "
             "the vdp121 unit stays off", (unsigned long long)Dev->Vid->Vdpu121Phys.QuadPart, Dev->Vid->Vdpu121);
    }
    return;
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: v121 power-on chain skipped: state is broken since the last failed sequence");
    }
    return;
  }
  if (S->Running != FALSE) {
    return;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDPU121, "v121-power-on", 0u);
  // 1：取公共段的引用（先取再判定：判定要求公共段已上电，见本段头注）
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_VDPU121, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    St = (Roll.Step != 0u || Fail.Step != 0u) ? STATUS_IO_DEVICE_ERROR : STATUS_DEVICE_NOT_READY;
    Stage = VID_V121_UP_VDPU;
    goto Unwind;
  }
  VdpuHeld = TRUE;
  // 2：重读快照做"能否为 VDPU121 上电"判定。不通过时放引用、写一行 E、结束
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &Snap);
  if (RkgVidV121CanPowerOn(&Snap.V121, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDPU121, RkgVidUnitDescVdpu121.ChkPowerOn, &Chk);
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_V121_UP_PWRCHK;
    goto Unwind;
  }
  // 3：取低速段（掩码由 0 变非 0 时执行上电表，打开 GATE_CON(44) 的 bit1、5）
  if (RkgVidVdpuLowGet(Dev, RKG_VID_UNIT_VDPU121) != RKG_VID_SEQ_DONE) {
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_V121_UP_LOW;             // 失败的步号、偏移与读数在 vdpu-low-get 的失败行里
    goto Unwind;
  }
  LowHeld = TRUE;
  // 4：VDPU121 的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VDPU121, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (Roll.Step != 0u) ? VID_V121_UP_ROLL
            : ((St == STATUS_DEVICE_NOT_READY) ? VID_V121_UP_PWRCHK : VID_V121_UP_PWRSEQ);
    goto Unwind;
  }
  PowOn = TRUE;
  // 5：重读快照做"能否访问 VDPU121"判定；不通过时不读也不写窗口，整条反序回退
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDPU121, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VDPU121, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_V121_UP_ACCCHK;
    goto Unwind;
  }
  // 6：通路核对表（VDPU121 没有可读的产品号）。这是第一笔读 VDPU121 窗口的寄存器，读之前落盘一次：判据与别的单元
  //    同一份（RkgVidPersistForSeq）。本链只由运行时电源的 RkgVidRtpmNodeUp 经 vidV121ChainUp 调用，那时只叫醒
  //    落盘线程，不同步写穿（每次按需 F1→F0 不再多等一次磁盘）
  Ctx.Seq = "v121-guard";
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  RtlZeroMemory(&Fail, sizeof(Fail));
  RkgVidPersistForSeq(Dev);
  if (RkgVidSeqRun(RkgVidV121SeqRstGuard, RKG_VID_V121_ACCESS_STEPS, &RkgVidSeqCbCru, &Ctx, Rec, &Fail) == 0u) {
    RkgVidSeqLogFail("v121-guard", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_V121_UP_GUARD;
    goto Unwind;
  }
  // 7：软复位；等不到 0x4E8 归 0 时按 CRU 复位表拉住再撤销（表内失败时已补撤销，复位线不留着）
  Ctx.Seq = "v121-soft-reset";
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidSeqRun(RkgVidV121SeqSoftRst, RKG_VID_V121_SOFT_RST_STEPS, &RkgVidSeqCbCru, &Ctx, Rec, &Fail) == 0u) {
    RkgVidSeqLogFail("v121-soft-reset", &Fail);
    Ctx.Seq = "v121-cru-reset";
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (RkgVidV121SeqCruReset(&RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFail("v121-cru-reset", &Fail);
      St = STATUS_IO_DEVICE_ERROR;
      Stage = VID_V121_UP_SOFTRST;
      goto Unwind;
    }
  }
  // 8：分页：设备级空页目录（与 vdec0、编码核共用一张）→ 已打开分页的一组先关闭 → 强制复位并打开一组分页
  //    （打开的第 6 子步写 INT_MASK ← 0）。取不到目录时一笔 IOMMU 寄存器都不写
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    Stage = VID_V121_UP_MMU;
    goto Unwind;
  }
  if (vidV121MmuCloseIfOpen(Dev, &MmuRun) == 0u) {
    RkgVidSeqLogFailGroup("v121-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: paging close failed; the vdp121 unit is marked broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_V121_UP_MMU_BROKEN;
    goto Unwind;
  }
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidV121MmuOpen(Dev, Dte, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("v121-iommu-on", MmuRun.Group, &MmuRun.Seq);
    // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开、状态不明：照探测模式 2 的同一支补关一次。
    //   补关成功时 MmuOpen 仍为假（分页已关，收尾不再关第二次）；补关也失败时标失效、保留两段引用
    if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
      RtlZeroMemory(&MmuClose, sizeof(MmuClose));
      if (vidV121MmuOff(Dev, &MmuClose) != RKG_VID_MMU_OK) {
        RkgVidSeqLogFailGroup("v121-iommu-off", MmuClose.Group, &MmuClose.Seq);
        GpuLog('E', "video: paging close failed; the vdp121 unit is marked broken until the device restarts");
        RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
        St = STATUS_IO_DEVICE_ERROR;
        Stage = VID_V121_UP_MMU_BROKEN;
        goto Unwind;
      }
    }
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_V121_UP_MMU;
    goto Unwind;
  }
  MmuOpen = TRUE;
  // 9：读一组的 STATUS、DTE_ADDR 写一行 I（读数只进日志：VDPU121 的上电链已在开发板上通过，见 docs/video/platform/power-clock/testing.md；读数不作判据）
  Status = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_MMU_BASE +
                                                   RKG_VID_V121_MMU_GROUP * 0x40u + RKG_VID_MMU_STATUS));
  GpuLog('I', "video: v121 power-on chain done: group 0 status 0x%08x dte 0x%08x (chains up %lu, down %lu)", Status, Dte,
         S->UpCount, S->DownCount);
  // 10：置"VDPU121 在运行"（经同步例程置：在途的 ISR 读完之后才改）。置标志之前一组 INT_MASK 为 0（打开分页写过）
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, TRUE);
  // 引擎 5 的超时定时器、DPC 与复位工作项在这里建立，与下电链开头的 RkgVidRstDone 成对：工作项与 DPC 只在标志为真时
  //   动硬件。第 11 步失败走回退时不另停：下一次下电链的开头停掉
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VDPU121);
  // 11：一组 INT_MASK ← 页错误与总线错两位。标志已置，中断到来时 ISR 一定认领
  if (vidV121IrqMask(Dev, "v121-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail("v121-irq-mask-on", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_V121_UP_IRQ;
    goto Unwind;
  }
  S->UpCount++;
  S->CheckRefused = 0u;                  // 判定拒绝与读数无效共用的原因段在这里结束
  return;

Unwind:
  // 失败只关 VDPU121，顺序固定：屏蔽（第 11 步失败过时）→ 清标志 → 关闭已打开的分页 → 下电表 → 放低速段 → 放公共段。
  //   上电表的失败（第 4 步）入口已回退到断电，取公共段失败（第 1 步）与判定拒绝（第 2 步）没有上过电，这几支只放
  //   （或保留）引用；回退也失败与分页关不掉的两支电源状态不明，两段引用保留、不再写任何寄存器
  //   两段引用保留的两支（回退失败、分页关不掉）的四个数按 0 显示（收尾不做任何一笔），实际保留的引用由下一行写
  RefsKept = (Stage == VID_V121_UP_ROLL || Stage == VID_V121_UP_MMU_BROKEN) ? TRUE : FALSE;
  GpuLog('E', "video: v121 power-on chain failed at stage %lu (0x%08x): turning the vdp121 unit off again (close the "
         "paging group %u, power off %u, put the low-speed segment %u, put the common segment %u)", Stage, St,
         (unsigned)((!RefsKept && MmuOpen) ? 1u : 0u), (unsigned)((!RefsKept && PowOn) ? 1u : 0u),
         (unsigned)((!RefsKept && LowHeld) ? 1u : 0u), (unsigned)((!RefsKept && VdpuHeld) ? 1u : 0u));
  if (Stage == VID_V121_UP_ROLL) {
    GpuLog('E', "video: the vdp121 unit is marked broken and its two segment references are kept (the power state is "
           "unknown); a device restart clears it");
    return;
  }
  if (Stage == VID_V121_UP_MMU_BROKEN) {
    GpuLog('E', "video: the vdp121 unit keeps its two segment references because the paging state is unknown; a device "
           "restart clears it");
    return;
  }
  if (Stage == VID_V121_UP_IRQ) {        // 第 11 步失败过：一组的屏蔽可能已经写了 3，先写回 0
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (vidV121IrqMask(Dev, "v121-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
      RkgVidSeqLogFail("v121-irq-mask-off", &Fail);
      KeepRun = TRUE;                    // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
    }
  }
  // 标志只可能在第 10 步之后为真（第 11 步失败的那一支）。标志为真时 ISR 一直认领这两路中断并清源，电平线不会无人撤
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, FALSE);
  }
  if (MmuOpen != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidV121MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("v121-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: v121 power-on chain unwind: closing the paging group failed; the vdp121 unit stays broken "
             "until the device restarts");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
      return;                            // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电，ISR 继续认领并清源
    }
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  if (PowOn != FALSE) {
    // 复位入口之外的上电表失败已把 VDPU121 标为失效：同样执行下电表（单元由上电表带到上电，下电表只关门控）
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDPU121, RKG_VID_PWR_EVEN_BROKEN, &Fail))) {
      GpuLog('E', "video: v121 power-on chain unwind: the power-off sequence failed; the vdp121 unit stays broken");
    }
  }
  if (LowHeld != FALSE) {
    // 放低速段在下电表之后（本单元的时钟先关、父时钟后关）。失败时低速段的掩码仍持有，公共段不能先断
    if (RkgVidVdpuLowPut(Dev, RKG_VID_UNIT_VDPU121) != RKG_VID_SEQ_DONE) {
      GpuLog('E', "video: v121 power-on chain unwind: releasing the low-speed segment failed; the common-segment "
             "reference is kept");
      return;
    }
  }
  // 放公共段的引用（掩码清到 0 时执行公共段的下电表——VideoEnable 为 0 的独立路径里这就是 PD_VDPU 断电；
  //   失败把 VDPU121 标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_VDPU121, &Fail) != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: v121 power-on chain unwind: releasing the common segment failed; the vdp121 unit stays broken "
           "until the device restarts");
  }
}

VOID
RkgVidV121LifeDown (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VDPU121];
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  MmuRun;
  BOOLEAN          KeepRun = FALSE;
  uint32_t         Res;
  NTSTATUS         St;

  // 0：先停引擎 5 的超时定时器与复位工作项（置"停止中"、取消定时器、等"已排队"归零之后释放工作项）：之后不再有新的
  //    超时，也不会有一个工作项在单元已经断电之后才开始复位。在"在运行"的判断之前：上一次上电留下的那一套同样要停
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDPU121);
  if (S->Running == FALSE) {
    return;                              // VDPU121 没有上电（上电链没有成功，或已经下电）：一笔寄存器都不写
  }
  // 窗口已经解映射：屏蔽与关闭分页都要访问窗口，一笔都不写，只清标志（ISR 另判窗口为空），写一行原因。
  //   清掉标志之后本次加载期间不会再进这个分支（上电链要求窗口已映射），这一行至多写一次
  if (Dev->Vid->HaveVdpu121 == FALSE || Dev->Vid->Vdpu121 == NULL) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, FALSE);
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: v121 power-off chain skipped: the vdp121 window is not mapped (window 0x%08llx, mapped %p); "
             "the unit is left as it is and its power state is checked by the next power-on check",
             (unsigned long long)Dev->Vid->Vdpu121Phys.QuadPart, Dev->Vid->Vdpu121);
    }
    return;
  }
  // 1：一组 INT_MASK ← 0，之后不会有新的 VDPU121 中断
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidV121IrqMask(Dev, "v121-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
    RkgVidSeqLogFail("v121-irq-mask-off", &Fail);
    KeepRun = TRUE;                      // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
  }
  // 2：经同步例程清"VDPU121 在运行"，在途的 ISR 已经读完并返回。屏蔽写 0 失败时本步不清：标志为真时 ISR 仍认领
  //    这两路中断并清源；先清标志则中断持续到来而无人在 ISR 里撤电平线，形成中断风暴
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, FALSE);
  }
  // 停单元（vid_reset.c 的 RkgVidEngPowerDownStop，与 vdec0、AV1、vdec1、编码核的下电链同一段）：清引擎 5 的整队（被中止的
  //   作业按失败上报完成）；清掉了已经启动、还没报完成的队首，或引擎 5 还有扣留时，先复位 VDPU121（引擎描述的 UnitReset）
  //   ——单元可能还在执行那个作业，复位之后再关闭分页。复位失败时单元可能仍在访存：不关闭分页、不下电、不放两段引用，
  //   原因行由它写。FailBreaks 为假，这里不补标失效（复位入口自己按失败的种类决定）
  if (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_VDPU121, "v121 power off") == RKG_VID_DOWN_FAIL) {
    return;
  }
  // 3：关闭一组分页。失败：VDPU121 仍带电、分页状态不明，标失效，两段的引用不放
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidV121MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("v121-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: v121 power-off chain step 3 (close the paging group) failed; the vdp121 unit stays powered and "
           "broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
    return;                              // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  // 还引擎 5 的扣留：一组分页已经关掉，VDPU121 不会再按扣住的影子页表访存（与 vdec0、vdec1 的下电链同一位置：关闭分页
  //   之前不还）。没有扣留时是空操作
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VDPU121);
  // 4：VDPU121 的下电表（一笔关门控）。失败：入口写失败行并标失效；两段的引用不放（VDPU121 仍上电）
  RtlZeroMemory(&Fail, sizeof(Fail));
  St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDPU121, 0u, &Fail);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: v121 power-off chain step 4 (power off) failed 0x%08x; the vdp121 unit stays broken until the "
           "device restarts", St);
    return;
  }
  // 5：放低速段（在下电表之后：本单元的时钟先关、父时钟后关）。失败时掩码仍记在本单元名下，公共段不能先断：不放下电表
  //    之后的那个引用，写行并标失效——父时钟的状态不明，下一次上电不得在电源状态不明时执行
  if (RkgVidVdpuLowPut(Dev, RKG_VID_UNIT_VDPU121) != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: v121 power-off chain step 5 (release the low-speed segment) failed; the common-segment "
           "reference is kept and the vdp121 unit is marked broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
    return;
  }
  // 6：放公共段的引用（掩码清到 0 时执行公共段的下电表）。失败：引用位已在上一步清掉而 PD_VDPU 可能仍上着电，单元还没
  //    标失效时在这里补标（公共段的下电表失败时放引用已标过），E 行已由它写
  RtlZeroMemory(&Fail, sizeof(Fail));
  Res = RkgVidVdpuPut(Dev, RKG_VID_UNIT_VDPU121, &Fail);
  if (Res != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: v121 power-off chain step 6 (release the common segment) failed (result %lu); the vdpu "
           "reference bit is cleared while the common segment may still be powered and the vdp121 unit is marked "
           "broken until the device restarts", (unsigned long)Res);
    if (S->State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
    }
    return;
  }
  // 两段都放好之后才计下电次数并写完成行：完成行与 down 计数只在这时成立，失败的那两支写到 E 行为止
  S->DownCount++;
  // I 行带中断的各计数（与 vdec0、vdec1 下电链的同一写法，取 VDPU121 自己的计数）：isr 与 dpc 是 ISR 认领与 DPC 处理
  //   两路中断的次数；八个数按 video_v121_hw.c 的解码表（原状态、完成、总线错、缓冲空、ASO 错、片、码流错、超时），
  //   每组的三个数按页错误读、页错误写、总线读错误
  GpuLog('I', "video: v121 power-off chain done (chains up %lu, down %lu; irq isr %lu dpc %lu; v121 %lu %lu %lu %lu "
         "%lu %lu %lu %lu; group 0 page %lu write %lu bus %lu)", S->UpCount, S->DownCount, Dev->Vid->IrqV121IsrCount,
         Dev->Vid->IrqV121DpcCount, Dev->Vid->IrqV121Count[0], Dev->Vid->IrqV121Count[1], Dev->Vid->IrqV121Count[2],
         Dev->Vid->IrqV121Count[3], Dev->Vid->IrqV121Count[4], Dev->Vid->IrqV121Count[5], Dev->Vid->IrqV121Count[6],
         Dev->Vid->IrqV121Count[7], Dev->Vid->IrqV121MmuCount[RKG_VID_IRQ_KIND_PAGE_RD],
         Dev->Vid->IrqV121MmuCount[RKG_VID_IRQ_KIND_PAGE_WR], Dev->Vid->IrqV121MmuCount[RKG_VID_IRQ_KIND_BUS]);
}

// 单元描述里的两条链（运行时的 VDPU121 节点上电与下电）：上电完成 = "VDPU121 在运行"为真；下电完成 = 它在运行为假且
//   单元没有标为失效
static BOOLEAN
vidV121ChainUp (PGPU_DEVICE Dev)
{
  RkgVidV121LifeUp(Dev);
  return (Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running != FALSE) ? TRUE : FALSE;
}

static BOOLEAN
vidV121ChainDown (PGPU_DEVICE Dev)
{
  RkgVidV121LifeDown(Dev);
  return ((Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running == FALSE) &&
          (Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;
}

// ---- 复位入口（VID-PLAT-RST，docs\video\platform\reset\design.md 的 VDPU121 一节）--------------------------------------
// 次序：软复位（等不到 0x4E8 归 0 时按 CRU 复位表拉住再撤销；表内失败已补撤销，复位线不留在拉着）→ 通路核对表
//   （读 0x4DC 不为全 1）→ 设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并重新打开一组分页（打开的第 6 子步写
//   INT_MASK ← 0）。段 1～5 的失败把 VDPU121 标为失效（RkgVidUnitBroken），本次加载期间不再为它上电；设备级空页目录
//   分配失败是主机的资源问题，不标失效、分页保持原样（与编码核、vdec1 的同一支同口径）。不做"能否访问 VDPU121"判定：
//   调用者（引擎复位体与下电链的停单元）已经判定过。"VDPU121 在运行"为真时进入：第一笔复位写之前先把一组 INT_MASK
//   写 0，再经同步例程清标志（软复位与 CRU 复位期间 ISR 不得读窗口；先屏蔽后清标志，与 vdec1、编码核的复位入口同一
//   次序）；屏蔽写 0 失败时不复位，标失效、标志保留。复位成功后经同步例程把标志置回，屏蔽由复位体的 MaskOn 写回。
//   进入时标志为假则全程不改标志、不写屏蔽。上电链不调用本函数，第 7、8 步内联执行同样的四张表。
//   只复位 VDPU121，不碰同窗口的 VEPU2 段与 AVS+。调用者持 CtlLock、PASSIVE_LEVEL。

NTSTATUS
RkgVidV121Reset (struct _GPU_DEVICE *Dev, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VDPU121];
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL FailRst;
  RKG_VID_MMU_RUN  Mmu;
  uint32_t         Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t         Dte;
  BOOLEAN          WasRunning;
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
  if (Dev->Vid->HaveVdpu121 == FALSE || Dev->Vid->Vdpu121 == NULL) {
    // 窗口：软复位与重新打开分页都要写它。没有映射时不写任何寄存器，也不标失效（主机的资源问题）
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: v121 reset refused: the vdp121 window is not mapped (window 0x%08llx, mapped %p); not a single "
             "register is written", (unsigned long long)Dev->Vid->Vdpu121Phys.QuadPart, Dev->Vid->Vdpu121);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 0：进入时在运行：先把一组 INT_MASK 写 0，再经同步例程清标志，之后才写第一笔复位寄存器（次序与理由见函数头）
  WasRunning = S->Running;
  if (WasRunning) {
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    if (vidV121IrqMask(Dev, "v121-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &FailRst) == 0u) {
      RkgVidSeqLogFail("v121-irq-mask-off", &FailRst);
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('E', "video: v121 reset failed before the soft reset: the interrupt mask could not be written to 0; the "
             "vdp121 unit is marked broken until the device restarts (running flag kept)");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
      return STATUS_IO_DEVICE_ERROR;
    }
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, FALSE);   // 在途的 ISR 读完之后才写复位寄存器
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDPU121, "v121-reset", 0u);
  GpuLog('I', "video: v121 reset start: soft reset, the cru reset if 0x4e8 never reads back 0, then the access guard and "
         "one iommu group reopened after a force reset");
  GpuLogPersist();                     // 第一笔写 VDPU121 窗口的寄存器之前落盘
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  // 1：软复位
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidSeqRun(RkgVidV121SeqSoftRst, RKG_VID_V121_SOFT_RST_STEPS, &RkgVidSeqCbCru, &Ctx, Rec, &FailRst) == 0u) {
    // 2：软复位没有完成：拉 CRU 的复位线（RkgVidV121SeqCruReset 失败时已补一笔撤销，不留复位线拉着）
    RkgVidSeqLogFail("v121-soft-reset", &FailRst);
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    Ctx.Seq = "v121-cru-reset";
    if (RkgVidV121SeqCruReset(&RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
      RkgVidSeqLogFail("v121-cru-reset", &FailRst);
      if (Stage != NULL) {
        *Stage = VID_V121_RST_CRU;
      }
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('E', "video: v121 reset failed at stage %lu (cru): the vdp121 unit is marked broken until the device "
             "restarts", (ULONG)VID_V121_RST_CRU);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
      return STATUS_IO_DEVICE_ERROR;
    }
  }
  // 3：通路核对表（复位之后的读写通路确认；VDPU121 没有产品号可读）
  Ctx.Seq = "v121-guard";
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidSeqRun(RkgVidV121SeqRstGuard, RKG_VID_V121_ACCESS_STEPS, &RkgVidSeqCbCru, &Ctx, Rec, &FailRst) == 0u) {
    RkgVidSeqLogFail("v121-guard", &FailRst);
    if (Stage != NULL) {
      *Stage = VID_V121_RST_GUARD;
    }
    if (Fail != NULL) {
      *Fail = FailRst;
    }
    GpuLog('E', "video: v121 reset failed at stage %lu (guard): the vdp121 unit is marked broken until the device "
           "restarts", (ULONG)VID_V121_RST_GUARD);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 4：设备级空页目录（与 vdec0、编码核共用一张）。分配失败不标失效、分页保持原样
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: v121 reset: the device level empty page directory is not available 0x%08x; the iommu group keeps "
           "its paging", St);
    return St;
  }
  // 5：已打开分页的一组先关闭（按 STATUS 的分页位判）。关不掉时分页状态不明，断电之前还要读它：标为失效，
  //    调用者不下电、也不放两段引用
  if (vidV121MmuCloseIfOpen(Dev, &Mmu) == 0u) {
    RkgVidSeqLogFailGroup("v121-iommu-off", Mmu.Group, &Mmu.Seq);
    GpuLog('E', "video: paging close failed; the vdp121 unit is marked broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
    if (Stage != NULL) {
      *Stage = VID_V121_RST_MMU_BROKEN;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  // 6：强制复位并重新打开一组分页
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  if (vidV121MmuOpen(Dev, Dte, &Mmu) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("v121-iommu-on", Mmu.Group, &Mmu.Seq);
    GpuLog('E', "video: v121 reset failed at stage %lu (mmu): the vdp121 unit is marked broken until the device "
           "restarts", (ULONG)VID_V121_RST_MMU);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDPU121);
    if (Stage != NULL) {
      *Stage = VID_V121_RST_MMU;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  GpuLog('I', "video: v121 reset done; paging opened on one iommu group (dte 0x%08x)", Dte);
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDPU121, TRUE);    // 经同步例程置回：此后 ISR 才恢复读窗口
  }
  S->CheckRefused = 0u;                // 判定拒绝与读数无效共用的原因段在复位成功时结束
  return STATUS_SUCCESS;
}

// 复位之后的一笔屏蔽补写（引擎描述的 MaskOn）：一组 INT_MASK ← 页错误与总线错两位，写后读回核对。复位入口重新打开
//   分页时把这一组写成 0，复位体的第 3 步用它写回。不在运行或窗口没有映射时不写；读回不符写一行 E
NTSTATUS
RkgVidV121MaskOn (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_FAIL Fail;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running == FALSE || Dev->Vid->Vdpu121 == NULL) {
    return STATUS_DEVICE_NOT_READY;
  }
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidV121IrqMask(Dev, "v121-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail("v121-irq-mask-on", &Fail);
    return STATUS_IO_DEVICE_ERROR;
  }
  return STATUS_SUCCESS;
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 VDPU121 一节）-------------------------------
// VDPU121 的两路电平中断（解码核 SPI 119、它的 IOMMU SPI 118）进 GPU 的同一个 ISR：由 video_hw.c 的 RkgVidIsrAll
//   按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidV121Isr，排在 vdec1 的分支之后。ISR 只在"VDPU121 在运行"为真时读寄存器：读解码段的 0x4DC，bit0 为 0 时不认领，否则写
//   0x4DC ← 0 与 0x4E4 ← 0x10（厂商在中断里关解码时钟）、并位，再读一组 INT_STATUS 并按第 2 版的顺序清源（与 vdec0
//   同一个函数 RkgVidMmuIsrGroup，组基址 0x800），把读数用原子操作并进待处理位，排 DPC 并返回 TRUE。
//   待处理位只有一个取走者：本节的 RkgVidV121Dpc（video_hw.c 的 RkgVidDpcAll 按 RkgVidDpcOrder 经 Dpc 槽调用，排在
//   RkgVidVenc1Dpc 之后）。VDPU121 接入引擎之后由引擎的完成判定取走
//   同一份位（与 vdec1 的 RkgVidJobDpc 同一处）；接入之前只计数并按原因写第一次的行。
//   解码核的位义与厂商的 VDPU2 相同（bit0 原状态、bit4 完成、bit5 总线错、bit6 缓冲空、bit8 ASO 错、bit9 片、bit12
//   码流错、bit13 超时）；SPI 119 在设备树里同时是 AVS+ 的中断，但 AVS+ 节点在这块板上 disabled，窗口 0xFDB51000
//   起的那一段本驱动不访问（只按 0x4DC 的 bit0 认领）。

// 0x4DC 的认领位（厂商的 VDPU2_DEC_INT_RAW）。其余位含完成与错误，只在 ISR 认领之后由 DPC 解码
#define VID_V121_INT_RAW          0x00000001u
// ISR 认领之后写 0x4E4 的值（厂商的 VDPU2_DEC_CLOCK_GATE_EN）：关解码时钟，省电并停住后续的完成
#define VID_V121_DEC_CLOCK_GATE   0x00000010u

// RkgVidMmuIsrGroup 的组基址表：VDPU121 只有一组，但该函数在页错误分支按 RKG_VID_MMU_GROUPS 写每一组的 INT_MASK，
//   它会读 Bases[1]。表按两组各填一项，两项都指同一组（0x800）：第二遍是对同一个 0x81C 的写 0（幂等），既不越界，
//   也不碰窗口里其它偏移（本单元的窗口只有一组：不碰 +0x000～+0x3FF 的 VEPU2/AVS+ 段，也不碰 +0x840 起的下一组）
static const uint16_t vidV121MmuIsrBase[RKG_VID_MMU_GROUPS] = {
  RKG_VID_V121_MMU_BASE, RKG_VID_V121_MMU_BASE
};
RKGPU_W_STATIC_ASSERT(sizeof(vidV121MmuIsrBase) / sizeof(vidV121MmuIsrBase[0]) == RKG_VID_MMU_GROUPS,
                      "vidV121MmuIsrBase has one entry per RKG_VID_MMU_GROUPS: RkgVidMmuIsrGroup reads Bases[H] for every "
                      "group when a page fault is claimed");

// DPC 的解码表：8 项的位号、名称与日志级别（下标与 GPU_VIDEO 的 IrqV121Count 一致）。bit0 原状态与 bit4 完成走 D，
//   六个错误位走 E
static const uint8_t RkgVidV121StBitNo[RKG_VID_V121_ST_COUNT] = { 0u, 4u, 5u, 6u, 8u, 9u, 12u, 13u };
static PCSTR const RkgVidV121StName[RKG_VID_V121_ST_COUNT] = {
  "raw irq", "done", "bus error", "buffer empty", "aso error", "slice", "stream error", "timeout"
};
static const uint8_t RkgVidV121StLevel[RKG_VID_V121_ST_COUNT] = { 'D', 'D', 'E', 'E', 'E', 'E', 'E', 'E' };

BOOLEAN
RkgVidV121Isr (PGPU_DEVICE Dev)
{
  uint32_t St;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running == FALSE || Dev->Vid->Vdpu121 == NULL) {
    return FALSE;                                  // VDPU121 没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  St = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_INT));
  if ((St & VID_V121_INT_RAW) != 0u) {
    // 先撤电平线（0x4DC ← 0），再照厂商关解码时钟（0x4E4 ← 0x10）。顺序与厂商的 vdpu_irq 相同
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_INT), 0u);
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_DEC_EN), VID_V121_DEC_CLOCK_GATE);
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendV121, (LONG)St);
    Claimed = 1u;
  }
  if (RkgVidMmuIsrGroup(Dev->Vid->Vdpu121, vidV121MmuIsrBase, RKG_VID_V121_MMU_GROUP, &Dev->Vid->IrqPendV121Mmu,
                        &Dev->Vid->IrqV121Iova, &Dev->Vid->IrqV121Status) != 0u) {
    Claimed = 1u;
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 两处都是 0：不是 VDPU121 的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqV121IsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// DPC 的 VDPU121 分支：按八项解码并计数，同一原因只写第一次。待处理位的取走与作业判定在 vdec.c 的 RkgVidJobDpc 末尾
//   （vidV121JobDpc，先于本函数调用）：它把 0x4DC 与一组 INT_STATUS 的读数交接给引擎 5 的 VidJobTakeVdec0 /
//   VidJobTakeMmu[0]，本函数只计交接过来的那一份，因此一份位只判一次、只计一次（与 vdec0 的 RkgVidDpc 同一做法）。
//   不访问寄存器、不持 HwRundown
VOID
RkgVidV121Dpc (PGPU_DEVICE Dev)
{
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_JOB_ENG  *E = &Dev->Vid->Eng[RKG_VID_ENGINE_VDPU121];
  RKG_VID_MMU_FAULT F;
  uint32_t          Idx[RKG_VID_V121_ST_COUNT];
  uint32_t          Kinds;
  uint32_t          N;
  uint32_t          I;
  uint32_t          K;
  LONG              St;
  LONG              Ist;

  St = InterlockedExchange(&E->VidJobTakeVdec0, 0);
  if (St != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqV121DpcCount);
    N = 0u;
    for (I = 0u; I < RKG_VID_V121_ST_COUNT; I++) {
      if ((St & (1u << RkgVidV121StBitNo[I])) != 0u) {
        Idx[N++] = I;
      }
    }
    for (I = 0u; I < N; I++) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqV121Count[Idx[I]]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqV121Shown[Idx[I]], 1, 0) == 0) {
        GpuLog((CHAR)RkgVidV121StLevel[Idx[I]],
               "video: v121 status bit %lu (%s) set, 0x4dc = 0x%08x (first time; later ones are only counted)",
               (ULONG)RkgVidV121StBitNo[Idx[I]], RkgVidV121StName[Idx[I]], (uint32_t)St);
      }
    }
  }
  Ist = InterlockedExchange(&E->VidJobTakeMmu[0], 0);
  if (Ist != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqV121DpcCount);
    RkgVidMmuFault((uint32_t)Ist, Dev->Vid->IrqV121Status, Dev->Vid->IrqV121Iova, &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqV121MmuCount[K]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqV121MmuShown[K], 1, 0) == 0) {
        GpuLog('E', "video: v121 iommu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later ones are "
               "only counted)", FaultName[K], F.Iova, (uint32_t)Ist, Dev->Vid->IrqV121Status);
      }
    }
  }
}

// ---- 引擎适配（VID-ENG-JOB）：VDPU121（引擎 5）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

// VDPU121 的一组 IOMMU 的诊断读数（组 0 在窗口 +0x800，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与 vidMmuSnap 相同，
//   窗口换成 VDPU121 的。"在运行"取 VDPU121 自己单元的标志；不在运行或窗口没有映射时一笔都不读。用途同上：作业失败、
//   页错误的现场与复位开始/完成各读一次写进日志
static VOID
vidEngV121MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running == FALSE) || (Dev->Vid->Vdpu121 == NULL)) {
    return;
  }
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_DTE_ADDR));
}

// VDPU121 的故障解码：组只有一组（组 0），读数取它的 ISR 记下的 STATUS 与故障地址（video_v121_hw.c 的 RkgVidV121Isr 在
//   并进待处理位之前记下）
static VOID
vidEngV121Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  RkgVidMmuFault(Ist, Dev->Vid->IrqV121Status, Dev->Vid->IrqV121Iova, F);
}

// VDPU121 的窗口：旧格式解码单元的窗口（0xFDB50000）。它与 VEPU2 编码器同窗口，驱动只访问解码段 +0x400 起、+0x800 的
//   IOMMU 组与 +0xC10 的清缓存寄存器（+0x000～+0x3FF 从不访问）。"在运行"为假时窗口可能已经断电：启动作业的第一道
//   判定因此先看它
static volatile UCHAR *
vidEngV121Window (PGPU_DEVICE Dev)
{
  return Dev->Vid->Vdpu121;
}

// VDPU121 的切换页目录：与 vdec0 同一张切换表（RkgVidMmuSwitchTable），组表换成一组（RkgVidMmuBankV121，组 0 在
//   +0x800）。DirPa 是提交时记下的第 2 版影子目录物理地址（与 vdec0、编码核共用每进程那一份）；DteOut 给调用者的日志
//   与读回核对用。执行器用 VDPU121 的副本（RkgVidSeqCbCru），上下文由 vidSwCtx 置 Quiet：启动可能在 DPC 里，不写逐笔 D 行
static uint32_t
vidEngV121Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VDPU121, 0u);
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCbCru, &Sc, &RkgVidMmuBankV121, Dte, Out);
}

// VDPU121 的单元复位：软复位（等不到 0x4E8 归 0 时按 CRU 复位表拉住再撤销）、通路核对、已打开分页的一组关闭、强制复位并
//   重新打开一组分页（video_v121_hw.c 的 RkgVidV121Reset）。失败时入口把 VDPU121 标为失效（分页关不掉的那一支分页状态
//   不明）；屏蔽的补写在复位体的第 3 步（RkgVidV121MaskOn）
static NTSTATUS
vidEngV121UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidV121Reset(Dev, NULL, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// VDPU121 的页错误行与事件的状态字段：它的 ISR 记下的那一组 STATUS（只有一组）
static uint32_t
vidEngV121PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid->IrqV121Status;
}

// VDPU121 的窗口缺失（在运行标志为真而窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者因此不再
//   补写"page directory switch, no step was written"
static uint32_t
vidEngV121NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: v121 job %u failed (window): pid %p, dir %llx: the window (0xFDB50000) is not mapped (%p); no "
           "register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, (PVOID)Dev->Vid->Vdpu121, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

// ---- VDPU121（引擎 5）的日志行：状态读数是 0x4DC，组只有一组。页错误的现场、越界与上报三行与 vdec0 共用（行文不读
//      窗口，组号与地址由现场给）
static VOID
vidLogV121Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: v121 job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x raw 0x%08x mask 0x%08x dte 0x%08x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogV121SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: v121 job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not "
         "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogV121Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: v121 job %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging "
         "was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x4DC 的读数、置起的错误位与那一组 IOMMU 的读数。VDPU121 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogV121Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: v121 job %u failed (%s): pid %p, 0x4dc = 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw "
         "0x%08x mask 0x%08x fault addr 0x%08x; the vdp121 unit is reset before the next job", S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0]);
}

static VOID
vidLogV121PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "video: v121 job %u hit an IOMMU fault (0x4dc = 0x%08x, INT_STATUS 0x%08x): the job stays at the head "
         "of the queue and the vdp121 unit is reset; node %u stalls until then", S->FenceId, Status, Fault,
         (ULONG)vidJobNodeOf(Dev, EngIx));
}

static VOID
vidLogV121PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: v121 iommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence "
         "to attribute it to); the vdp121 unit is reset to reopen paging and unmask the group", Group, F->Iova);
}

static VOID
vidLogV121PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "video: v121 iommu group %u addr 0x%08x while the vdp121 unit is being reset: counted, not reported",
         Group, F->Iova);
}

// VDPU121 的日志行：开始、切换失败与切换完成、失败、页错误各行用本单元自己的（vidLogV121*），越界与上报两行与 vdec0
//   共用；生命周期四行用引擎号与节点序的那一套（"vdec: engine 5 (node <节点序>): ..."）。队列就绪一行在 VDPU121 没有
//   上电时不写（与编码核同一做法）
static const VID_ENG_LOG vidLogV121 = {
  .ShadWord = "dir ", .Start = vidLogV121Start, .SwFail = vidLogV121SwFail, .Switched = vidLogV121Switched,
  .Fail = vidLogV121Fail, .PfHit = vidLogV121PfHit, .PfNoJob = vidLogV121PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogV121PfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

const RKG_VID_ENG_DESC RkgVidEngDescV121 = {
  // VDPU121：旧格式解码单元，主引擎是它自己（节点接在编码节点之后）。单元号 4 与它的读写通路全部在这个单元的描述里；
  //   窗口 0xFDB50000 由 device.c 识别映射，IOMMU 的组在同一窗口 +0x800。作业描述按开关 VideoLegacyClrCache 在上电链
  //   读一次之后二选一（RkgVidJobV121 / RkgVidJobV121NoClr，两者只差清缓存那一笔）。切换页目录用一组的 Bank
  //   （RkgVidMmuBankV121）；单元复位是 video_v121_hw.c 的 RkgVidV121Reset，屏蔽补写是 RkgVidV121MaskOn（复位重新
  //   打开分页时把一组 INT_MASK 写成 0）。自管屏蔽（ISR 在页错误时屏蔽一组），因此 PfMasked 为 TRUE；页错误之后立刻
  //   复位（PfWaitEnd 为 FALSE）。作业后不补软复位（两份描述都是 0）。VDPU121 不是第二引擎，不使用 SRAM，挂载解码结果环
  .Unit = RKG_VID_SUB_UNIT_VDPU121, .PwrUnit = RKG_VID_UNIT_VDPU121, .Window = vidEngV121Window,
  .Job = &RkgVidJobV121, .JobNoClr = &RkgVidJobV121NoClr,
  .SwitchDir = vidEngV121Switch, .UnitReset = vidEngV121UnitReset,
  .MaskOn = RkgVidV121MaskOn, .MmuSnap = vidEngV121MmuSnap, .RstLine = "video: v121 engine reset",
  .RstWhyName = RkgVidRstWhyName, .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqV121IsrCount),
  .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqV121MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: v121", .FaultDecode = vidEngV121Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = FALSE,
  .NoWindow = vidEngV121NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut,
  .PfStatus = vidEngV121PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogV121, .Sys = &RkgVidEngSysVdp121, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 旧格式解码核不使用 SRAM 行缓冲
};
