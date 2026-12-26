// video_jpgd_hw.c：rkjpegd（JPEG 解码单元）的硬件侧——单元描述 RkgVidUnitDescJpegd（快照表、两项判定、上电与下电
//   的序列函数、序列名与开关名都取自 video_jpgd_calc.h）、按需探测（Escape VIDEO_PROBE）单元 6 的探测体、通路核对
//   （读一次 0x000 交给 RkgVidJpgdIdOk）、按需上电的上电链与整设备下电的下电链（RkgVidJpgdLifeUp、RkgVidJpgdLifeDown）、
//   复位入口（RkgVidJpgdReset 与复位的屏蔽补写 RkgVidJpgdMaskOn）与 rkjpegd 的中断分支（RkgVidJpgdIsr，DPC 一侧在
//   RkgVidJpgdDpc）。
//   窗口 0xFDB90000 长 0x500 的识别与映射在 video_calc.h 与 device.c（只建映射、不访问）；单元寄存器与它的一组 IOMMU
//   在同一窗口，用同一个寄存器组 RKG_VID_SP_JPEGD。
//   探测经 VDPU 公共段的取放上电（RkgVidVdpuGet / RkgVidVdpuPut）：rkjpegd 不以 vdec0 在运行为前提，公共段单独上电的
//   路径就是 VideoEnable 为 0 时的这一支。rkjpegd 自己的四个门控与两根复位线只服务它，上电表与下电表自己打开与关闭，
//   不经引用计数（GATE_CON(44) 的 bit0、2 与选源 CLKSEL_CON(99) 属公共段）。
//   模式 0 不访问窗口；模式 1 只读 0x000、0x004、0x09C 与强制复位之前的 IOMMU 四个寄存器（第一笔读之前写一行 D 并
//   落盘）；模式 2 先读通路核对，再强制复位并打开一组分页指向设备级空页目录，记下强制复位完成的长轮询读 DTE_ADDR 的
//   次数，读打开分页之后的 IOMMU 四个寄存器、逐笔做软复位并在置软复位使能之后每 1 µs
//   读一次 0x004 共 10 次，读软复位前后的 DTE_ADDR 与软复位之后的 STATUS（判据要确认软复位
//   没有关掉分页），关闭分页再下电。
//   视频单元任一在运行时按 STATUS_DEVICE_BUSY 拒绝，rkjpegd 已失效时按 STATUS_INVALID_DEVICE_STATE 拒绝。日志行见
//   docs\video\platform\diagnostics\reference.md。
//   上电链与下电链同样经公共段，次序见本文件"上电链与下电链"一段；rkjpegd 的链完成之后它有"在运行"标志与两路中断，
//   并为它的引擎建立超时定时器、DPC 与复位工作项。引擎回调要的窗口、切换页目录与作业后软复位入口也在本文件，引擎描述
//   （本文件末尾的引擎描述 RkgVidEngDescJpgd）引用它们；作业描述在 video_jpgd_calc.h。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescJpgd。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）
#include "video_jpgd_calc.h"  // RKG_VID_SP_JPEGD、两张上下电表、两张复位表、快照表、两项判定、产品号判定、一组 IOMMU 的 Bank

// 探测模式 2 在置软复位使能之后每 1 µs 读一次 0x004 的次数：软复位表里的轮询上限会把归位时间藏起来，逐笔做 10 次读
//   能看出 bit14 在第几次置起（上限 RKG_VID_JPGD_RST_POLLS 是 100 次，10 次读之内置起即有充足余量）
#define VID_JPGD_SOFT_READS 10u

static BOOLEAN vidJpgdProbeBody(PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                                rkgpu_esc_video_probe_out *Out);
// 单元描述里的两条链（运行时的 rkjpegd 节点上电与下电）：实现在 RkgVidJpgdLifeUp / LifeDown 之后
static BOOLEAN vidJpgdChainUp(PGPU_DEVICE Dev);
static BOOLEAN vidJpgdChainDown(PGPU_DEVICE Dev);

// ---- rkjpegd 的单元描述 ----------------------------------------------------------------------------------------------
// 序列的四个回调、快照的读、判定拒绝的原因行、上电与下电的入口都是 video_hw.c 的公共实现，本单元只给出描述。
//   开关名与"何时上电"供上电链接线用（video_hw.c 的 RkgVidSwitchesRead 在 rkjpegd 的链接入之后读取）。

static uint32_t
vidJpgdCanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidJpgdCanPowerOn(&S->Jpgd, Chk);
}

static uint32_t
vidJpgdCanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidJpgdCanAccess(&S->Jpgd, Chk);
}

static uint32_t
vidJpgdSeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  return RkgVidJpgdSeqPowerOn(Cb, Ctx, Fail, Roll);
}

static uint32_t
vidJpgdSeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidJpgdSeqPowerOff(Cb, Ctx, Fail);
}

const RKG_VID_UNIT_DESC RkgVidUnitDescJpegd = {
  .Ix = RKG_VID_UNIT_JPEGD,
  .Tag = "jpgd ", .Broken = "the jpegd unit is marked broken",
  .SeqUp = "jpgd-power-on", .SeqDown = "jpgd-power-off", .SeqRoll = "jpgd-rollback",
  .ChkPowerOn = "jpgd power-on", .ChkAccess = "jpgd access", .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },
  .Names = RkgVidJpgdSeqNames, .NameCount = RKG_VID_JPGD_SEQ_NAMES,
  .SnapRegs = RkgVidJpgdSnapRegs, .SnapCount = RKG_VID_JPGD_SNAP_REGS,
  .CanPowerOn = vidJpgdCanPowerOn, .CanAccess = vidJpgdCanAccess,
  .SeqPowerOn = vidJpgdSeqUp, .SeqPowerOff = vidJpgdSeqDown,
  .ChainUp = vidJpgdChainUp, .ChainDown = vidJpgdChainDown,
  .Isr = RkgVidJpgdIsr, .Dpc = RkgVidJpgdDpc, .LifeDown = RkgVidJpgdLifeDown, .ReadCores = NULL,
  .SwName = L"VideoJpeg", .SwNameA = "VideoJpeg", .SwUnit = "the jpegd unit",
  // 缺省开：值不存在时按 1 处理，节点照报、第一次用到时上电。VideoJpeg 为 1 不代表这一次一定上电：rkjpegd 的窗口
  //   没有映射、单元已失效或资源表没有它的两路中断时整条链不执行
  .SwOnWhen = "when the node is first used (a video context or the first submission); the chain runs after the vdec0, av1, vdec1 and vdp121 chains",
  .SwDefaultOn = 1u,
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION_JPGD, .ProbeVdec0 = FALSE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_JPGD, .ProbeHaveWin = NULL, .ProbeBody = vidJpgdProbeBody,
  .ProbeAfter = NULL,
};

// ---- 通路核对（探测模式 2、上电链与复位入口共用） ----------------------------------------------------------------------
// 读一次 0x000（产品号），交给 RkgVidJpgdIdOk：同族且次版本号低于 0xdb1f0006 才收，同时核了读写通路（读到 0xFFFFFFFF
//   或 0 自然不收）。不收时按判定拒绝的原因段写一行（同一原因只写第一次，What 由调用处给），Chk 填项 1、Magic 的读数。
//   *Id 回读到的产品号（调用处写进出参与日志）。调用前提："能否访问 rkjpegd"判定已通过。返回 1 = 收
static uint32_t
vidJpgdPathCheck (PGPU_DEVICE Dev, RKG_VID_SEQ_CTX *Ctx, PCSTR What, uint32_t *Id, RKG_VID_CHK *Chk)
{
  *Id = RkgVidSeqCbCru.Rd(Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_ID);
  if (RkgVidJpgdIdOk(*Id) != 0u) {
    return 1u;
  }
  RkgVidChkFail(Chk, 1u, RKG_VID_SP_JPEGD, RKG_VID_JPGD_ID, *Id);
  RkgVidUnitChkLog(Dev, RKG_VID_UNIT_JPEGD, What, Chk);
  return 0u;
}

// ---- 探测单元 6（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）------------------------------------------------------------
// 单元 6 的探测由 video_hw.c 的 RkgVidProbe 按本描述分发（ProbeVdec0 为 FALSE：不执行 vdec0 的上电表，经
//   RkgVidVdpuGet / RkgVidVdpuPut 取放公共段）。公共段做入口校验、开始行与上电前的 vdec0 快照，本文件的探测体做
//   其余的一切。窗口写的 D 行由驱动的 MMIO 写回调做（行首是上下文的序列名）；第一笔读写窗口之前另落盘一次。

// 三项 CRU 读数（6 个寄存器）从快照结构抄进出参
static VOID
vidJpgdFillCru (const RKG_VID_JPGD_SNAP *S, uint32_t *Clksel98, uint32_t *Clksel99, uint32_t *Gate44,
                uint32_t *Gate45, uint32_t *Rst44, uint32_t *Rst45)
{
  *Clksel98 = S->Sel98;
  *Clksel99 = S->Sel99;
  *Gate44 = S->Gate44;
  *Gate45 = S->Gate45;
  *Rst44 = S->Rst44;
  *Rst45 = S->Rst45;
}

// 读 IOMMU 组（+0x480，组 0）的四个寄存器：DTE_ADDR、STATUS、INT_MASK、AUTO_GATING。调用前提："能否访问 rkjpegd"
//   判定已通过。只读
static VOID
vidJpgdMmuRead (PGPU_DEVICE Dev, uint32_t *Dte, uint32_t *Status, uint32_t *IntMask, uint32_t *Gating)
{
  volatile UCHAR *Win = Dev->Vid->Jpegd;
  uint32_t        Base = RKG_VID_JPGD_MMU_BASE + RKG_VID_JPGD_MMU_GROUP * 0x40u;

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
vidJpgdMmuOn (PGPU_DEVICE Dev, uint32_t Dte, RKG_VID_MMU_RUN *Run, uint32_t *Polls)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t         Rec[RKG_VID_MMU_REC_COUNT + 1u];
  uint32_t         Count;
  uint32_t         I;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd-iommu-on", 0u);
  Count = RkgVidMmuOnTable(&RkgVidMmuBankJpgd, RKG_VID_JPGD_MMU_GROUP, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  *Polls = 0u;
  for (I = 0u; I < RKG_VID_MMU_FR_STEPS; I++) {
    if (RkgVidSeqRun(&T[I], 1u, &RkgVidSeqCbCru, &Ctx, Rec, &Run->Seq) == 0u) {
      Run->Group = RKG_VID_JPGD_MMU_GROUP;
      return RKG_VID_MMU_FAILED;
    }
    if (T[I].No == RKG_VID_MMU_FR_NO_DONE) {
      *Polls = Run->Seq.Polls;                     // 第 13 步：长轮询读 DTE_ADDR 的次数
    }
  }
  if (RkgVidSeqRun(&T[RKG_VID_MMU_FR_STEPS], Count - RKG_VID_MMU_FR_STEPS, &RkgVidSeqCbCru, &Ctx, Rec,
                   &Run->Seq) == 0u) {
    Run->Group = RKG_VID_JPGD_MMU_GROUP;
    return RKG_VID_MMU_FAILED;
  }
  Run->Group = RKG_VID_JPGD_MMU_GROUP;
  return RKG_VID_MMU_OK;
}

// 关闭一组分页（模式 2 的收尾）。返回 1 = 关掉了，0 = 失败（分页状态不明）
static uint32_t
vidJpgdMmuOff (PGPU_DEVICE Dev, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd-iommu-off", 0u);
  return RkgVidMmuOffRunBank(&RkgVidSeqCbCru, &Ctx, &RkgVidMmuBankJpgd, Run);
}

// 单元 6 的探测体（ProbeVdec0 为 FALSE：入口判定、取放公共段、上电与下电都在这里）。返回 TRUE = 模式 2 的关闭分页
//   失败：不再下电、也不放公共段的引用（分页状态不明，断电之前还要读它），电源状态由下一次探测的判定核对
static BOOLEAN
vidJpgdProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                  rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    V;         // rkjpegd 的快照（上电前、上电后、下电后；两项判定与 CRU 读数都用它）
  RKG_VID_USNAP    Vd;        // vdec0 的快照（出参 Snap 的上电后与下电后两行）
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_MMU_RUN  MmuRun;
  uint32_t         Dte;
  uint32_t         Polls;
  uint32_t         Soft[VID_JPGD_SOFT_READS];
  uint32_t         SoftPre;
  uint32_t         Id;
  uint32_t         Res;
  uint32_t         I;
  NTSTATUS         St;
  BOOLEAN          PowOn = FALSE;     // 1 = rkjpegd 的上电表已完成
  BOOLEAN          RstBroken = FALSE; // 1 = 失败已把 rkjpegd 标为失效：下电带 RKG_VID_PWR_EVEN_BROKEN

  UNREFERENCED_PARAMETER(Vdec0On);
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd", 0u);
  // 上电前的 rkjpegd 快照：PMU 或 CRU 没有映射时整块清零，判定与出参的 CRU 读数都无从做起，不执行任何阶段
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &V);
  if (V.Jpgd.Valid == 0u) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOPMU_JPGD, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_JPGD_PWRCHK;
    Out->FailStep = 1u;
    return FALSE;
  }
  // 模式 1 与 2 要读写 rkjpegd 的窗口与它的 IOMMU：资源表里没有时不为一次必然失败的读写上电，不执行任何阶段
  if (In->mode != RKG_VID_PROBE_MODE_OFF && (Dev->Vid->HaveJpegd == FALSE || Dev->Vid->Jpegd == NULL)) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOWIN_JPGD, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    return FALSE;
  }
  // rkjpegd 已失效（上一次的回退、下电或复位失败）时按状态拒绝，不执行任何阶段
  if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].State == RKG_VID_ST_BROKEN) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BROKEN_JPGD, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_INVALID_DEVICE_STATE;
    return FALSE;
  }
  // 视频单元任一在运行时三种模式都按"设备忙"拒绝：三种模式的前提都是 PD_VDPU 已断电，运行中的单元不能再上电一次
  if (RkgVidIsRunning(Dev) || Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_JPGD, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
    return FALSE;
  }
  // 先取公共段（掩码为 0 时先做"能否上电"的五域判定、再执行公共段的上电表）。取失败整条不执行
  GpuLogPersist();                     // 序列开始前落盘（公共段的表写 PMU/CRU 的 D 行各自落盘）
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_JPEGD, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    if (Roll.Step != 0u) {             // 公共段上电失败后的回退也失败：掩码保持 0，公共段标失效（E 行已写）
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_VDPU_ROLLBACK, &Roll);
    } else if (Fail.Step != 0u) {      // 公共段的上电表失败、回退完成
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_VDPU_UP, &Fail);
    } else {
      // 判定拒绝：用当前快照重算一次判定，把项、偏移与读数填进出参
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
      (VOID)RkgVidVdpuCanPowerOn(&Vd.Vdec0, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPGD_VDPU_PWRCHK, &Chk);
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    }
    return FALSE;
  }
  // 取公共段之后、跑上电表之前的 CRU 读数（出参的三组之一）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &V);
  vidJpgdFillCru(&V.Jpgd, &Out->JpgdCruPreClksel98, &Out->JpgdCruPreClksel99, &Out->JpgdCruPreGate44,
                 &Out->JpgdCruPreGate45, &Out->JpgdCruPreRst44, &Out->JpgdCruPreRst45);
  // "能否为 rkjpegd 上电"：公共段已上电（判定核 GATE_CON(44) 的 bit0、2 与选源，本判定不看引用掩码）
  if (RkgVidJpgdCanPowerOn(&V.Jpgd, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_JPEGD, RkgVidUnitDescJpegd.ChkPowerOn, &Chk);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPGD_PWRCHK, &Chk);
    goto Put;
  }
  // rkjpegd 的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_JPEGD, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    if (St == STATUS_INVALID_DEVICE_STATE) {
      Out->Result = (uint32_t)St;
    } else if (Roll.Step != 0u) {      // 上电表失败后的回退也失败：rkjpegd 标失效（E 行已写），电源状态不明
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_ROLLBACK, &Roll);
      RstBroken = TRUE;
      goto AfterBroken;                // 不放公共段的引用：状态不明时关父时钟会挂总线
    } else if (St == STATUS_DEVICE_NOT_READY) {
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &V);
      (VOID)RkgVidJpgdCanPowerOn(&V.Jpgd, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPGD_PWRCHK, &Chk);
      Out->Result = (uint32_t)St;
    } else {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_UP, &Fail);
    }
    goto PowerOff;
  }
  PowOn = TRUE;
  // 上电后的快照：出参的三组 CRU 读数之二与 vdec0 的 Snap 行
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &V);
  vidJpgdFillCru(&V.Jpgd, &Out->JpgdCruUpClksel98, &Out->JpgdCruUpClksel99, &Out->JpgdCruUpGate44,
                 &Out->JpgdCruUpGate45, &Out->JpgdCruUpRst44, &Out->JpgdCruUpRst45);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_ON][0]);
  if (In->mode != RKG_VID_PROBE_MODE_OFF) {
    // "能否访问 rkjpegd"：不通过时不读也不写，整条下电。原因行与"能否为 rkjpegd 上电"的拒绝共用一个原因段
    if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_JPEGD, NULL, &V, &Chk)) {
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPGD_ACCCHK, &Chk);
      goto PowerOff;
    }
    if (In->mode == RKG_VID_PROBE_MODE_READ) {
      // 模式 1 只读：固定段（0x000、0x004、0x09C）的三个寄存器与强制复位之前的 IOMMU 四个寄存器。第一笔读之前落盘
      GpuLog('D', "video: jpgd probe: reading the window");
      GpuLogPersist();
      Out->JpgdId = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_ID));
      Out->JpgdIntStatus = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_INT));
      Out->JpgdPerfCnt = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_PERF));
      vidJpgdMmuRead(Dev, &Out->JpgdMmuPreFrDte, &Out->JpgdMmuPreFrStatus, &Out->JpgdMmuPreFrIntMask,
                     &Out->JpgdMmuPreFrAutoGating);
      GpuLog('I', "video: probe unit %lu mode %lu readings: id 0x%08x int 0x%08x perf 0x%08x mmu dte 0x%08x status "
             "0x%08x int_mask 0x%08x gating 0x%08x", (ULONG)In->unit, (ULONG)In->mode, Out->JpgdId,
             Out->JpgdIntStatus, Out->JpgdPerfCnt, Out->JpgdMmuPreFrDte, Out->JpgdMmuPreFrStatus,
             Out->JpgdMmuPreFrIntMask, Out->JpgdMmuPreFrAutoGating);
      goto PowerOff;
    }
    // 模式 2：通路核对 → 强制复位并打开一组分页 → 打开之后的 IOMMU 读数 → 软复位前后的 DTE_ADDR、STATUS 与 10 次读
    GpuLog('I', "video: probe unit %lu mode %lu: path check, then force reset and open one iommu group",
           (ULONG)In->unit, (ULONG)In->mode);
    GpuLog('D', "video: jpgd probe: reading 0x000 and the iommu registers");
    GpuLogPersist();                   // 第一笔读写 rkjpegd 窗口的寄存器之前落盘
    RtlZeroMemory(&Chk, sizeof(Chk));
    if (vidJpgdPathCheck(Dev, &Ctx, "jpgd probe read", &Id, &Chk) == 0u) {
      Out->JpgdId = Id;
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPGD_PATH, &Chk);
      goto PowerOff;
    }
    Out->JpgdId = Id;
    // 设备级空页目录（与 vdec0、编码核、vdec1 与 VDPU121 共用一张）；分配失败不写任何 IOMMU 寄存器
    St = RkgVidMmuDirDte(Dev, &Dte);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      Out->FailStage = RKGPU_VID_PROBE_STAGE_JPGD_MMU;
      Out->FailStep = 0u;
      goto PowerOff;
    }
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidJpgdMmuOn(Dev, Dte, &MmuRun, &Polls) != RKG_VID_MMU_OK) {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_MMU, &MmuRun.Seq);
      // 强制复位四步失败（步号 10～13）时没有打开分页；打开分页的命令（第 8 步）之后失败时分页状态不明，先尝试关闭
      if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
        RtlZeroMemory(&MmuRun, sizeof(MmuRun));
        if (vidJpgdMmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
          RkgVidSeqLogFailGroup("jpgd-iommu-off", MmuRun.Group, &MmuRun.Seq);
          GpuLog('E', "video: jpegd probe mode 2: closing the iommu group failed; the jpegd unit is marked broken "
                 "until the device restarts");
          RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
          RstBroken = TRUE;
          goto AfterBroken;
        }
      }
      goto PowerOff;
    }
    Out->JpgdForceResetPolls = Polls;
    vidJpgdMmuRead(Dev, &Out->JpgdMmuPostOnDte, &Out->JpgdMmuPostOnStatus, &Out->JpgdMmuPostOnIntMask,
                   &Out->JpgdMmuPostOnAutoGating);
    // 软复位逐笔做（写值与次序与 video_jpgd_calc.h 的软复位表相同）：读 0x004 判 bit0，单元空闲时写 0x008 的
    //   bit17，再读改写 0x004 或上 bit5；之后每 1 µs 读一次、共 10 次；最后 0x004 ← 0。表里的轮询会把归位时间
    //   藏起来，逐笔做才能看出 bit14 在第几次置起
    Out->JpgdDtePreSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE +
                                                                    RKG_VID_JPGD_MMU_GROUP * 0x40u +
                                                                    RKG_VID_MMU_DTE_ADDR));
    SoftPre = RkgVidSeqCbCru.Rd(&Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT);
    if ((SoftPre & RKG_VID_JPGD_START) == 0u) {
      RkgVidSeqCbCru.Wr(&Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_SYS, RKG_VID_JPGD_FORCE_RST);
    }
    SoftPre = RkgVidSeqCbCru.Rd(&Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT);
    RkgVidSeqCbCru.Wr(&Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, SoftPre | RKG_VID_JPGD_SOFT_EN);
    for (I = 0u; I < VID_JPGD_SOFT_READS; I++) {
      Soft[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_INT));
      if (I + 1u < VID_JPGD_SOFT_READS) {
        RkgVidSeqCbCru.DelayUs(&Ctx, 1u);
      }
    }
    Out->JpgdSoftRstRead0 = Soft[0];
    Out->JpgdSoftRstRead1 = Soft[1];
    Out->JpgdSoftRstRead2 = Soft[2];
    Out->JpgdSoftRstRead3 = Soft[3];
    Out->JpgdSoftRstRead4 = Soft[4];
    Out->JpgdSoftRstRead5 = Soft[5];
    Out->JpgdSoftRstRead6 = Soft[6];
    Out->JpgdSoftRstRead7 = Soft[7];
    Out->JpgdSoftRstRead8 = Soft[8];
    Out->JpgdSoftRstRead9 = Soft[9];
    RkgVidSeqCbCru.Wr(&Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT, 0u);
    // 软复位之后的 DTE_ADDR 与 STATUS：作业后的软复位不重开分页，判据要确认分页仍开着
    Out->JpgdDtePostSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE +
                                                                     RKG_VID_JPGD_MMU_GROUP * 0x40u +
                                                                     RKG_VID_MMU_DTE_ADDR));
    Out->JpgdMmuStatusPostSoftRst = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE +
                                                                          RKG_VID_JPGD_MMU_GROUP * 0x40u +
                                                                          RKG_VID_MMU_STATUS));
    GpuLog('I', "video: probe unit %lu mode %lu soft reset: id 0x%08x dte 0x%08x -> 0x%08x status 0x%08x polls %lu",
           (ULONG)In->unit, (ULONG)In->mode, Out->JpgdId, Out->JpgdDtePreSoftRst, Out->JpgdDtePostSoftRst,
           Out->JpgdMmuStatusPostSoftRst, (ULONG)Polls);
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidJpgdMmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("jpgd-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: paging close failed; the jpegd unit is marked broken until the device restarts");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_MMU, &MmuRun.Seq);
      RstBroken = TRUE;
      goto AfterBroken;                // 关闭分页失败：不下电、不放引用（分页状态不明）
    }
  }
PowerOff:
  // 下电表（判定拒绝、读写无效与模式 2 的复位失败也整条下电；下电任一步失败即停，rkjpegd 标失效）
  if (PowOn) {
    GpuLogPersist();
    RtlZeroMemory(&Fail, sizeof(Fail));
    St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_JPEGD, RstBroken ? RKG_VID_PWR_EVEN_BROKEN : 0u, &Fail);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_DOWN, &Fail);
      goto After;                      // 下电失败：公共段的引用不放（rkjpegd 仍上电）
    }
    PowOn = FALSE;
    RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &V);
    vidJpgdFillCru(&V.Jpgd, &Out->JpgdCruDownClksel98, &Out->JpgdCruDownClksel99, &Out->JpgdCruDownGate44,
                   &Out->JpgdCruDownGate45, &Out->JpgdCruDownRst44, &Out->JpgdCruDownRst45);
  }
Put:
  // 放公共段（掩码清到 0 时执行公共段的下电表；失败把 rkjpegd 标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_JPEGD, &Fail) != RKG_VID_SEQ_DONE) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPGD_VDPU_DOWN, &Fail);
  }
After:
  // 下电后的快照（下电失败也把实际状态读进出参；没有执行到上电的失败在快照里如实反映）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &V);
  if (Out->JpgdCruDownClksel98 == 0u && Out->JpgdCruDownClksel99 == 0u && Out->JpgdCruDownGate44 == 0u &&
      Out->JpgdCruDownGate45 == 0u && Out->JpgdCruDownRst44 == 0u && Out->JpgdCruDownRst45 == 0u) {
    // 没走到下电：下电后的一组按实际读数填
    vidJpgdFillCru(&V.Jpgd, &Out->JpgdCruDownClksel98, &Out->JpgdCruDownClksel99, &Out->JpgdCruDownGate44,
                   &Out->JpgdCruDownGate45, &Out->JpgdCruDownRst44, &Out->JpgdCruDownRst45);
  }
  return FALSE;
AfterBroken:
  // 状态不明：不下电、不放公共段的引用，电源状态由下一次探测的判定核对；下电后的一组 CRU 读数按实际状态填
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &V);
  vidJpgdFillCru(&V.Jpgd, &Out->JpgdCruDownClksel98, &Out->JpgdCruDownClksel99, &Out->JpgdCruDownGate44,
                 &Out->JpgdCruDownGate45, &Out->JpgdCruDownRst44, &Out->JpgdCruDownRst45);
  return TRUE;
}

// ---- 上电链与下电链（VID-PLAT-PWR-EN 的 rkjpegd 部分；调用点是整设备下电的 RkgVidLifeDown 与运行时电源的 ChainUp / ChainDown）------
// 上电链在 rkjpegd 节点按需上电时执行；下电链由 ChainDown 与整设备下电的 RkgVidLifeDown 在最前调（VDPU121、vdec1、vdec0 之前，上电的
//   反序）。两处都在 PASSIVE_LEVEL、持 CtlLock。失败只关 rkjpegd：vdec0、AV1、vdec1、VDPU121 与编码的门控、电源位、
//   分页与"在运行"标志不受影响，设备启动与回到 D0 不因此失败。rkjpegd 不以 vdec0 在运行为前提：公共段由 RkgVidVdpuGet
//   取得，VideoEnable 为 0 时公共段单独上电。
// 上电链的次序：开关 → RkgVidVdpuGet → 重读快照、"能否为 rkjpegd 上电"判定（不通过时放引用、
//   写一行 E、结束）→ 上电表 → 重读快照、"能否访问 rkjpegd" → 通路核对（产品号）→ 软复位（等不到位 14 时按 CRU
//   复位表拉住再撤销）→ 设备级空页目录、已打开分页的一组先关闭、强制复位并打开一组分页（打开的第 6 子步写 INT_MASK
//   ← 0）→ 写一行 I → 置"rkjpegd 在运行" → 一组 INT_MASK 打开页错误与总线错两位。
//   置标志在打开屏蔽之前：标志为假期间到来的中断会被 ISR 丢掉，靠打开分页写死的 INT_MASK ← 0 保证它不会到来。
//   本驱动只为产品号小于 0xdb1f0006 的单元上电，ISR 因此不写厂商对 VPU720 另写的那一笔清除掩码。
// 下电链的次序：一组 INT_MASK ← 0 → 清"rkjpegd 在运行" → 停单元（RkgVidEngPowerDownStop：清本引擎的队列，清掉了
//   已启动的队首或本引擎还有扣留时先复位单元）→ 关闭分页 → 还本引擎的扣留（RkgVidShadReleaseHeldEng）→ 下电表 →
//   放公共段引用。先屏蔽再清标志：屏蔽之前的最后一路中断由标志为真的 ISR 认领并清源。屏蔽写 0 失败时清标志推到关闭
//   分页之后（关闭分页的第 3 子步会再写一次 0），在此之前标志仍为真，不会形成中断风暴（与 vdec0、vdec1、VDPU121 的
//   下电链同一规则）。先停单元再关闭分页、关闭分页之后才还扣留：单元可能还在执行被清掉的作业，分页关掉之后它的访存
//   不再经过影子页表。

// 上电链的失败阶段（E 行写它，收尾按它决定要关什么）
#define VID_JPGD_UP_VDPU       1u   // 取公共段失败：rkjpegd 的一笔都没写，引用也没有取到
#define VID_JPGD_UP_PWRCHK     2u   // "能否为 rkjpegd 上电"判定拒绝：引用要放回，rkjpegd 没有上电
#define VID_JPGD_UP_PWRSEQ     3u   // 上电表失败：入口已回退到断电，公共段要放
#define VID_JPGD_UP_ROLL       4u   // 上电表失败且回退也失败：rkjpegd 已标失效、电源状态不明，引用保留
#define VID_JPGD_UP_ACCCHK     5u   // "能否访问 rkjpegd"判定拒绝：已上电，按下电表与公共段引用反序回退
#define VID_JPGD_UP_PATH       6u   // 通路核对（产品号）不通过：同上
#define VID_JPGD_UP_SOFTRST    7u   // 软复位与 CRU 复位都失败：同上
#define VID_JPGD_UP_MMU        8u   // 空页目录取不到与打开一组分页失败（第 8、9 步失败时已补关一次）
#define VID_JPGD_UP_MMU_BROKEN 9u   // 关闭已打开的分页失败（含打开失败后的补关失败）：分页状态不明，引用保留
#define VID_JPGD_UP_IRQ        10u  // 一组 INT_MASK ← 3 失败：屏蔽写回 0，再反序回退

// 复位入口的内部失败段（Stage 出参的取值）。2～5 都把 rkjpegd 标为失效；段 5（已打开的一组关不掉）分页状态不明，
//   调用者不下电、不放公共段引用；段 4 的失败分页已关（或从来没有打开），照常反序回退
#define VID_JPGD_RST_CRU       2u   // 软复位没有完成之后的 CRU 复位表失败
#define VID_JPGD_RST_PATH      3u   // 复位之后的通路核对（产品号）不通过
#define VID_JPGD_RST_MMU       4u   // 关闭已打开的一组或强制复位加打开一组分页失败
#define VID_JPGD_RST_MMU_BROKEN 5u  // 关闭已打开的一组也失败：分页状态不明，调用者不下电、不放公共段引用

// 一组 INT_MASK 的一笔写与读回（打开 RKG_VID_IRQ_MASK_ON / 屏蔽 RKG_VID_IRQ_MASK_OFF；对照 VDPU121 的同一函数）。
//   写经 RkgVidSeqCbCru 的写回调：rkjpegd 窗口的每一笔写之前写一行 D 并落盘（vidSeqWr）。返回 1 = 写好并读回；
//   0 = 读回不符，Fail 填步号、窗口内偏移、期望值与最后读数
static uint32_t
vidJpgdIrqMask (PGPU_DEVICE Dev, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX Ctx;
  uint32_t        Off = RKG_VID_JPGD_MMU_BASE + RKG_VID_JPGD_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_MASK;
  uint32_t        Rd;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, Seq, 0u);
  RtlZeroMemory(Fail, sizeof(*Fail));
  RkgVidSeqCbCru.Wr(&Ctx, RKG_VID_SP_JPEGD, Off, Val);
  Rd = RkgVidSeqCbCru.Rd(&Ctx, RKG_VID_SP_JPEGD, Off);
  if (Rd != Val) {
    Fail->Step = 1u;
    Fail->Space = RKG_VID_SP_JPEGD;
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
vidJpgdMmuOpen (PGPU_DEVICE Dev, uint32_t Dte, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd-iommu-on", 0u);
  return RkgVidMmuOnRunBank(&RkgVidSeqCbCru, &Ctx, &RkgVidMmuBankJpgd, Dte, Run);
}

// 已打开分页的一组先关闭（上电链与复位入口共用）。按 STATUS 的分页位判：刚上电的单元没有打开分页，关闭表第 1 步的
//   停顿命令以"分页已打开"为前提，一笔关闭都不写。返回 1 = 没有要关的或已关掉，0 = 关不掉（分页状态不明）
static uint32_t
vidJpgdMmuCloseIfOpen (PGPU_DEVICE Dev, RKG_VID_MMU_RUN *Run)
{
  volatile UCHAR  *Win = Dev->Vid->Jpegd;
  RKG_VID_SEQ_CTX  Ctx;

  if ((READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPGD_MMU_BASE +
                                               RKG_VID_JPGD_MMU_GROUP * 0x40u + RKG_VID_MMU_STATUS)) &
       RKG_VID_MMU_ST_PAGING) == 0u) {
    return 1u;                         // 这一组没有打开分页：没有要关的
  }
  RtlZeroMemory(Run, sizeof(*Run));
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd-iommu-off", 0u);
  return (RkgVidMmuOffRunBank(&RkgVidSeqCbCru, &Ctx, &RkgVidMmuBankJpgd, Run) == RKG_VID_MMU_OK) ? 1u : 0u;
}

VOID
RkgVidJpgdLifeUp (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_JPEGD];
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_MMU_RUN  MmuRun;
  RKG_VID_MMU_RUN  MmuClose;
  RKG_VID_SEQ_CTX  Ctx;
  uint32_t         Dte;
  uint32_t         Status;
  uint32_t         Id;
  uint32_t         Stage = 0u;
  uint32_t         Res;
  BOOLEAN          VdpuHeld = FALSE;     // 1 = 公共段的引用已在手
  BOOLEAN          PowOn = FALSE;        // 1 = rkjpegd 的上电表已完成
  BOOLEAN          MmuOpen = FALSE;      // 1 = 一组分页已由本链打开
  BOOLEAN          KeepRun = FALSE;      // 1 = 屏蔽写回 0 失败：标志留到关闭分页之后
  BOOLEAN          RefsKept;             // 1 = 收尾保留公共段的引用（回退失败、分页关不掉）：失败行的三个数按 0 显示
  NTSTATUS         St = STATUS_SUCCESS;

  if (S->Enable == 0u) {
    return;                              // 开关为 0（显式关闭）：不为 rkjpegd 上电，一句日志都不记（值不存在时按缺省 1）
  }
  // 资源表的视频中断少于 RKG_VID_IRQ_RES_JPEGD 路（旧的十四路表没有 rkjpegd 的一对）时整条不执行：认领与清除它的两路
  //   中断做不到，上电并打开屏蔽之后中断无人认领、电平线保持。原因行只在第一次写，之后只计数（与 VDPU121 的同一做法）
  if (Dev->Vid->IrqResCount < RKG_VID_IRQ_RES_JPEGD) {
    Dev->Vid->JpgdIrqRefused++;
    if (Dev->Vid->JpgdIrqRefused == 1u) {
      GpuLog('W', "video: jpgd power-on chain skipped: the resource table has no jpegd interrupt pair (irq lines %lu, "
             "need %lu); the jpegd unit stays off", Dev->Vid->IrqResCount, (ULONG)RKG_VID_IRQ_RES_JPEGD);
    }
    return;
  }
  // 窗口没有映射与状态为失效两项各写一行 W（同一原因只在第一次写，之后只计数）；已在运行（重复的 D0）静默返回、
  //   不写日志（与 vdec1、VDPU121 相同）
  if (Dev->Vid->HaveJpegd == FALSE || Dev->Vid->Jpegd == NULL) {
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: jpgd power-on chain skipped: the jpegd window is not mapped (window 0x%08llx, mapped %p); "
             "the jpegd unit stays off", (unsigned long long)Dev->Vid->JpegdPhys.QuadPart, Dev->Vid->Jpegd);
    }
    return;
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: jpgd power-on chain skipped: state is broken since the last failed sequence");
    }
    return;
  }
  if (S->Running != FALSE) {
    return;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd-power-on", 0u);
  // 1：取公共段的引用（先取再判定：判定要求公共段已上电，见本段头注）
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_JPEGD, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    St = (Roll.Step != 0u || Fail.Step != 0u) ? STATUS_IO_DEVICE_ERROR : STATUS_DEVICE_NOT_READY;
    Stage = VID_JPGD_UP_VDPU;
    goto Unwind;
  }
  VdpuHeld = TRUE;
  // 2：重读快照做"能否为 rkjpegd 上电"判定。不通过时放引用、写一行 E、结束
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &Snap);
  if (RkgVidJpgdCanPowerOn(&Snap.Jpgd, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_JPEGD, RkgVidUnitDescJpegd.ChkPowerOn, &Chk);
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_JPGD_UP_PWRCHK;
    goto Unwind;
  }
  // 3：rkjpegd 的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_JPEGD, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (Roll.Step != 0u) ? VID_JPGD_UP_ROLL
            : ((St == STATUS_DEVICE_NOT_READY) ? VID_JPGD_UP_PWRCHK : VID_JPGD_UP_PWRSEQ);
    goto Unwind;
  }
  PowOn = TRUE;
  // 4：重读快照做"能否访问 rkjpegd"判定；不通过时不读也不写窗口，整条反序回退
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGD, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_JPEGD, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_JPGD_UP_ACCCHK;
    goto Unwind;
  }
  // 5：通路核对（读 0x000 的产品号）。这是第一笔读 rkjpegd 窗口的寄存器，读之前落盘一次：判据与别的单元同一份
  //    （RkgVidPersistForSeq）。本链只由运行时电源的 RkgVidRtpmNodeUp 经 vidJpgdChainUp 调用，那时只叫醒落盘线程，
  //    不同步写穿（每次按需 F1→F0 不再多等一次磁盘）
  RkgVidPersistForSeq(Dev);
  RtlZeroMemory(&Chk, sizeof(Chk));
  if (vidJpgdPathCheck(Dev, &Ctx, "jpgd path", &Id, &Chk) == 0u) {
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPGD_UP_PATH;
    goto Unwind;
  }
  // 6：软复位；等不到位 14 时按 CRU 复位表拉住再撤销（表内失败时已补撤销，复位线不留着）
  Ctx.Seq = "jpgd-soft-reset";
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidJpgdSeqSoftReset(&RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("jpgd-soft-reset", &Fail);
    RtlZeroMemory(&Fail, sizeof(Fail));
    Ctx.Seq = "jpgd-cru-reset";
    if (RkgVidJpgdSeqCruReset(&RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFail("jpgd-cru-reset", &Fail);
      St = STATUS_IO_DEVICE_ERROR;
      Stage = VID_JPGD_UP_SOFTRST;
      goto Unwind;
    }
  }
  // 7：分页：设备级空页目录（与 vdec0、编码核、vdec1、VDPU121 共用一张）→ 已打开分页的一组先关闭 → 强制复位并打开
  //    一组分页（打开的第 6 子步写 INT_MASK ← 0）。取不到目录时一笔 IOMMU 寄存器都不写
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    Stage = VID_JPGD_UP_MMU;
    goto Unwind;
  }
  if (vidJpgdMmuCloseIfOpen(Dev, &MmuRun) == 0u) {
    RkgVidSeqLogFailGroup("jpgd-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: paging close failed; the jpegd unit is marked broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPGD_UP_MMU_BROKEN;
    goto Unwind;
  }
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidJpgdMmuOpen(Dev, Dte, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("jpgd-iommu-on", MmuRun.Group, &MmuRun.Seq);
    // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开、状态不明：照探测模式 2 的同一支补关一次。
    //   补关成功时 MmuOpen 仍为假（分页已关，收尾不再关第二次）；补关也失败时标失效、保留公共段的引用
    if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
      RtlZeroMemory(&MmuClose, sizeof(MmuClose));
      if (vidJpgdMmuCloseIfOpen(Dev, &MmuClose) == 0u) {
        RkgVidSeqLogFailGroup("jpgd-iommu-off", MmuClose.Group, &MmuClose.Seq);
        GpuLog('E', "video: paging close failed; the jpegd unit is marked broken until the device restarts");
        RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
        St = STATUS_IO_DEVICE_ERROR;
        Stage = VID_JPGD_UP_MMU_BROKEN;
        goto Unwind;
      }
    }
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPGD_UP_MMU;
    goto Unwind;
  }
  MmuOpen = TRUE;
  // 8：读一组的 STATUS、DTE_ADDR 写一行 I（读数只进日志：rkjpegd 还没有在开发板上过电，没有可用的期望值）
  Status = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE +
                                                   RKG_VID_JPGD_MMU_GROUP * 0x40u + RKG_VID_MMU_STATUS));
  GpuLog('I', "video: jpgd power-on chain done: hwid 0x%08x group 0 status 0x%08x dte 0x%08x (chains up %lu, down %lu)",
         Id, Status, Dte, S->UpCount, S->DownCount);
  // 9：置"rkjpegd 在运行"（经同步例程置：在途的 ISR 读完之后才改）。置标志之前一组 INT_MASK 为 0（打开分页写过）
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, TRUE);
  // 引擎的超时定时器、DPC 与复位工作项在这里建立，与下电链开头的 RkgVidRstDone 成对：工作项与 DPC 只在标志为真时
  //   动硬件。第 10 步失败走回退时不另停：下一次下电链的开头停掉
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_JPEGD);
  // 10：一组 INT_MASK ← 页错误与总线错两位。标志已置，中断到来时 ISR 一定认领
  if (vidJpgdIrqMask(Dev, "jpgd-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail("jpgd-irq-mask-on", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPGD_UP_IRQ;
    goto Unwind;
  }
  S->UpCount++;
  S->CheckRefused = 0u;                  // 判定拒绝与读数无效共用的原因段在这里结束
  return;

Unwind:
  // 失败只关 rkjpegd，顺序固定：屏蔽（第 10 步失败过时）→ 清标志 → 关闭已打开的分页 → 下电表 → 放公共段。
  //   上电表的失败（第 3 步）入口已回退到断电，取公共段失败（第 1 步）与判定拒绝（第 2 步）没有上过电，这几支只放
  //   （或保留）引用；回退也失败与分页关不掉的两支电源状态不明，公共段的引用保留、不再写任何寄存器
  RefsKept = (Stage == VID_JPGD_UP_ROLL || Stage == VID_JPGD_UP_MMU_BROKEN) ? TRUE : FALSE;
  GpuLog('E', "video: jpgd power-on chain failed at stage %lu (0x%08x): turning the jpegd unit off again (close the "
         "paging group %u, power off %u, put the common segment %u)", Stage, St,
         (unsigned)((!RefsKept && MmuOpen) ? 1u : 0u), (unsigned)((!RefsKept && PowOn) ? 1u : 0u),
         (unsigned)((!RefsKept && VdpuHeld) ? 1u : 0u));
  if (Stage == VID_JPGD_UP_ROLL) {
    GpuLog('E', "video: the jpegd unit is marked broken and its common-segment reference is kept (the power state is "
           "unknown); a device restart clears it");
    return;
  }
  if (Stage == VID_JPGD_UP_MMU_BROKEN) {
    GpuLog('E', "video: the jpegd unit keeps its common-segment reference because the paging state is unknown; a device "
           "restart clears it");
    return;
  }
  if (Stage == VID_JPGD_UP_IRQ) {        // 第 10 步失败过：一组的屏蔽可能已经写了 3，先写回 0
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (vidJpgdIrqMask(Dev, "jpgd-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
      RkgVidSeqLogFail("jpgd-irq-mask-off", &Fail);
      KeepRun = TRUE;                    // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
    }
  }
  // 标志只可能在第 9 步之后为真（第 10 步失败的那一支）。标志为真时 ISR 一直认领这两路中断并清源，电平线不会无人撤
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);
  }
  if (MmuOpen != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidJpgdMmuCloseIfOpen(Dev, &MmuRun) == 0u) {
      RkgVidSeqLogFailGroup("jpgd-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: jpgd power-on chain unwind: closing the paging group failed; the jpegd unit stays broken "
             "until the device restarts");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
      return;                            // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电，ISR 继续认领并清源
    }
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  if (PowOn != FALSE) {
    // 复位入口之外的上电表失败已把 rkjpegd 标为失效：同样执行下电表（单元由上电表带到上电，下电表只关门控）
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_JPEGD, RKG_VID_PWR_EVEN_BROKEN, &Fail))) {
      GpuLog('E', "video: jpgd power-on chain unwind: the power-off sequence failed; the jpegd unit stays broken");
    }
  }
  // 放公共段的引用（掩码清到 0 时执行公共段的下电表——VideoEnable 为 0 的独立路径里这就是 PD_VDPU 断电；
  //   失败把 rkjpegd 标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_JPEGD, &Fail) != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: jpgd power-on chain unwind: releasing the common segment failed; the jpegd unit stays broken "
           "until the device restarts");
  }
}

VOID
RkgVidJpgdLifeDown (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_JPEGD];
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  MmuRun;
  BOOLEAN          KeepRun = FALSE;
  uint32_t         Res;
  NTSTATUS         St;

  // 0：先停引擎的超时定时器与复位工作项（置"停止中"、取消定时器、等"已排队"归零之后释放工作项）：之后不再有新的
  //    超时，也不会有一个工作项在单元已经断电之后才开始复位。在"在运行"的判断之前：上一次上电留下的那一套同样要停
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_JPEGD);
  if (S->Running == FALSE) {
    return;                              // rkjpegd 没有上电（上电链没有成功，或已经下电）：一笔寄存器都不写
  }
  // 窗口已经解映射：屏蔽与关闭分页都要访问窗口，一笔都不写，只清标志（ISR 另判窗口为空），写一行原因。
  //   清掉标志之后本次加载期间不会再进这个分支（上电链要求窗口已映射），这一行至多写一次
  if (Dev->Vid->HaveJpegd == FALSE || Dev->Vid->Jpegd == NULL) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: jpgd power-off chain skipped: the jpegd window is not mapped (window 0x%08llx, mapped %p); "
             "the unit is left as it is and its power state is checked by the next power-on check",
             (unsigned long long)Dev->Vid->JpegdPhys.QuadPart, Dev->Vid->Jpegd);
    }
    return;
  }
  // 1：一组 INT_MASK ← 0，之后不会有新的 rkjpegd 中断
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidJpgdIrqMask(Dev, "jpgd-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
    RkgVidSeqLogFail("jpgd-irq-mask-off", &Fail);
    KeepRun = TRUE;                      // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
  }
  // 2：经同步例程清"rkjpegd 在运行"，在途的 ISR 已经读完并返回。屏蔽写 0 失败时本步不清：标志为真时 ISR 仍认领
  //    这两路中断并清源；先清标志则中断持续到来而无人在 ISR 里撤电平线，形成中断风暴
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);
  }
  // 停单元（vid_reset.c 的 RkgVidEngPowerDownStop，与 vdec0、vdec1、VDPU121 的下电链同一段）：清本引擎的整队（被中止的作业
  //   按失败上报完成）；清掉了已经启动、还没报完成的队首，或本引擎还有扣留时，先复位 rkjpegd（引擎描述的 UnitReset）
  //   ——单元可能还在执行那个作业，复位之后再关闭分页。复位失败时单元可能仍在访存：不关闭分页、不下电、不放公共段，
  //   原因行由它写。FailBreaks 为假，这里不补标失效（复位入口自己按失败的种类决定）
  if (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_JPEGD, "jpgd power off") == RKG_VID_DOWN_FAIL) {
    return;
  }
  // 3：关闭一组分页。失败：rkjpegd 仍带电、分页状态不明，标失效，公共段的引用不放、扣留不还
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidJpgdMmuCloseIfOpen(Dev, &MmuRun) == 0u) {
    RkgVidSeqLogFailGroup("jpgd-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: jpgd power-off chain step 3 (close the paging group) failed; the jpegd unit stays powered and "
           "broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
    return;                              // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  // 还本引擎的扣留：分页已经关掉，rkjpegd 不会再按扣住的影子页表访存（与 vdec1、VDPU121 的下电链同一位置：关闭分页
  //   之前不还）。没有扣留时是空操作
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_JPEGD);
  // 4：rkjpegd 的下电表（两笔关门控）。失败：入口写失败行并标失效；公共段的引用不放（rkjpegd 仍上电）
  RtlZeroMemory(&Fail, sizeof(Fail));
  St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_JPEGD, 0u, &Fail);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: jpgd power-off chain step 4 (power off) failed 0x%08x; the jpegd unit stays broken until the "
           "device restarts", St);
    return;
  }
  // 5：放公共段的引用（掩码清到 0 时执行公共段的下电表）。失败：引用位已清而 PD_VDPU 可能仍上着电，单元还没标失效时在这里
  //    补标（公共段的下电表失败时放引用已标过），E 行已由它写。rkjpegd 不持低速段，收尾只有这一段
  RtlZeroMemory(&Fail, sizeof(Fail));
  Res = RkgVidVdpuPut(Dev, RKG_VID_UNIT_JPEGD, &Fail);
  if (Res != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: jpgd power-off chain step 5 (release the common segment) failed (result %lu); the vdpu "
           "reference bit is cleared while the common segment may still be powered and the jpegd unit is marked "
           "broken until the device restarts", (unsigned long)Res);
    if (S->State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
    }
    return;
  }
  // 下电表与公共段都放好之后才计下电次数并写完成行：完成行与 down 计数只在这时成立，失败的那几支写到 E 行为止
  S->DownCount++;
  // I 行带中断的各计数（与 vdec1、VDPU121 下电链的同一写法，取 rkjpegd 自己的计数）：isr 与 dpc 是 ISR 认领与 DPC
  //   处理两路中断的次数；三个数按页错误读、页错误写、总线读错误
  GpuLog('I', "video: jpgd power-off chain done (chains up %lu, down %lu; irq isr %lu dpc %lu; group 0 page %lu write "
         "%lu bus %lu)", S->UpCount, S->DownCount, Dev->Vid->IrqJpgdIsrCount, Dev->Vid->IrqJpgdDpcCount,
         Dev->Vid->IrqJpgdMmuCount[RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid->IrqJpgdMmuCount[RKG_VID_IRQ_KIND_PAGE_WR],
         Dev->Vid->IrqJpgdMmuCount[RKG_VID_IRQ_KIND_BUS]);
}

// 单元描述里的两条链（运行时的 rkjpegd 节点上电与下电）：上电完成 = "rkjpegd 在运行"为真；下电完成 = 它在运行为假且
//   单元没有标为失效
static BOOLEAN
vidJpgdChainUp (PGPU_DEVICE Dev)
{
  RkgVidJpgdLifeUp(Dev);
  return (Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running != FALSE) ? TRUE : FALSE;
}

static BOOLEAN
vidJpgdChainDown (PGPU_DEVICE Dev)
{
  RkgVidJpgdLifeDown(Dev);
  return ((Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE) &&
          (Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;
}

// ---- 引擎回调（本文件末尾的引擎描述 RkgVidEngDescJpgd 引用）---------------------------------------------------------
// 窗口：0xFDB90000 的映射。"在运行"为假、`HaveJpegd` 为 0 或窗口没有映射时返回 NULL：启动作业的第一道判定因此不写任何
//   寄存器（与 VDPU121、VEPU121、RGA3、IEP2 的窗口回调同一做法）。探测与上电链的窗口访问走各自的前提判定，不经这里。
volatile UCHAR *
RkgVidJpgdWindow (struct _GPU_DEVICE *Dev)
{
  if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE || Dev->Vid->HaveJpegd == FALSE || Dev->Vid->Jpegd == NULL) {
    return NULL;
  }
  return Dev->Vid->Jpegd;
}

// 切换页目录：一组 IOMMU 的 Bank（RkgVidMmuBankJpgd，组 0 在 +0x480）。DirPa 是提交时记下的第 2 版影子目录物理地址
//   （与 vdec0、编码核、vdec1、VDPU121 共用每进程那一份）；DteOut 给调用者的日志与读回核对用。执行器用本单元的副本
//   （RkgVidSeqCbCru），上下文置 Quiet：启动作业可能在 DPC 里（DISPATCH），这一趟不写逐笔 D 行、不落盘。
//   切换表不含强制复位（DISPATCH 级不做 100 ms 的等待）：作业开始前分页已由上电链或复位入口打开
uint32_t
RkgVidJpgdSwitch (struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  RkgVidSeqCtxInit(&Sc, Dev, RKG_VID_UNIT_JPEGD, "switch", 0u);
  Sc.Quiet = 1u;
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCbCru, &Sc, &RkgVidMmuBankJpgd, Dte, Out);
}

// 作业后的软复位（引擎描述的 JobSoftReset）：判定为完成、状态读数里 bit14（soft_rest_rdy）为 0 时，DPC 在出队与启动
//   下一个作业之前调用。执行器上下文置 Quiet（DPC 里不写 D 行、不落盘），只用 READ/WRITE_REGISTER_ULONG 与
//   KeStallExecutionProcessor；轮询上限 RKG_VID_JPGD_RST_POLLS（100 次、每次 1 µs，约 100 µs），不用执行器缺省的 10 ms。
//   只做软复位：不拉 CRU 的复位线、不重开分页——分页表与 DTE_ADDR 都不动，下一个作业的用户段重写 0x008，bit17 不会
//   带进作业。失败时写一行 E（停在哪一步、偏移、期望值与最后读数）并返回失败，调用者据此报完成并按引擎错误排复位；
//   成功只在第一次写一行 I（每个作业都可能补一次，逐次写会淹没日志）
static volatile LONG vidJpgdAfterRstDone;

NTSTATUS
RkgVidJpgdJobSoftReset (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t         Pre;
  uint32_t         Post;

  if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE || Dev->Vid->Jpegd == NULL) {
    return STATUS_DEVICE_NOT_READY;      // 没有在运行或窗口没有映射：一笔寄存器都不写
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd-after-job-soft-reset", 0u);
  Ctx.Quiet = 1u;
  Pre = RkgVidSeqCbCru.Rd(&Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT);
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidJpgdSeqSoftReset(&RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("jpgd-after-job-soft-reset", &Fail);
    return STATUS_IO_DEVICE_ERROR;
  }
  if (InterlockedIncrement(&vidJpgdAfterRstDone) == 1) {
    Post = RkgVidSeqCbCru.Rd(&Ctx, RKG_VID_SP_JPEGD, RKG_VID_JPGD_INT);
    GpuLog('I', "video: jpgd after-job soft reset done: 0x004 0x%08x -> 0x%08x (%u-step table, limit %u polls)",
           Pre, Post, RKG_VID_JPGD_SOFT_RST_STEPS, RKG_VID_JPGD_RST_POLLS);
  }
  return STATUS_SUCCESS;
}

// ---- 复位入口（VID-PLAT-RST，docs\video\platform\reset\design.md 的 rkjpegd 一节）--------------------------------------
// 次序：软复位（等不到位 14 时按 CRU 复位表拉住再撤销；表内失败已补撤销，复位线不留在拉着）→ 通路核对（读 0x000 的
//   产品号）→ 设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并重新打开一组分页（打开的第 6 子步写 INT_MASK ← 0）。
//   段 2～5 的失败把 rkjpegd 标为失效（RkgVidUnitBroken），本次加载期间不再为它上电；设备级空页目录分配失败是主机的
//   资源问题，不标失效、分页保持原样（与编码核、vdec1、VDPU121 的同一支同口径）。不做"能否访问 rkjpegd"判定：调用者
//   （引擎复位体与下电链的停单元）已经判定过。"rkjpegd 在运行"为真时进入：第一笔复位写之前先把一组 INT_MASK 写 0，
//   再经同步例程清标志（软复位与 CRU 复位期间 ISR 不得读窗口；先屏蔽后清标志，与 vdec1、VDPU121、编码核的复位入口
//   同一次序）；屏蔽写 0 失败时不复位，标失效、标志保留。复位成功后经同步例程把标志置回，屏蔽由复位体的 MaskOn
//   写回。进入时标志为假则全程不改标志、不写屏蔽。上电链不调用本函数，第 6、7 步内联执行同样的表。
//   只复位 rkjpegd，不碰同一窗口里的 JPEG 编码四核。调用者持 CtlLock、PASSIVE_LEVEL（强制复位的长轮询要用
//   KeDelayExecutionThread）。

NTSTATUS
RkgVidJpgdReset (struct _GPU_DEVICE *Dev, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_JPEGD];
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL FailRst;
  RKG_VID_MMU_RUN  Mmu;
  RKG_VID_CHK      LocalChk;
  uint32_t         Dte;
  uint32_t         Id;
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
  if (Dev->Vid->HaveJpegd == FALSE || Dev->Vid->Jpegd == NULL) {
    // 窗口：软复位与重新打开分页都要写它。没有映射时不写任何寄存器，也不标失效（主机的资源问题）
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: jpgd reset refused: the jpegd window is not mapped (window 0x%08llx, mapped %p); not a single "
             "register is written", (unsigned long long)Dev->Vid->JpegdPhys.QuadPart, Dev->Vid->Jpegd);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 0：进入时在运行：先把一组 INT_MASK 写 0，再经同步例程清标志，之后才写第一笔复位寄存器（次序与理由见函数头）
  WasRunning = S->Running;
  if (WasRunning) {
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    if (vidJpgdIrqMask(Dev, "jpgd-irq-mask-off", RKG_VID_IRQ_MASK_OFF, &FailRst) == 0u) {
      RkgVidSeqLogFail("jpgd-irq-mask-off", &FailRst);
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('E', "video: jpgd reset failed before the soft reset: the interrupt mask could not be written to 0; the "
             "jpegd unit is marked broken until the device restarts (running flag kept)");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
      return STATUS_IO_DEVICE_ERROR;
    }
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, FALSE);    // 在途的 ISR 读完之后才写复位寄存器
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGD, "jpgd-reset", 0u);
  GpuLog('I', "video: jpgd reset start: soft reset, the cru reset if 0x004 never reads bit 14, then the product id "
         "check and one iommu group reopened after a force reset");
  GpuLogPersist();                     // 第一笔写 rkjpegd 窗口的寄存器之前落盘
  // 1：软复位
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidJpgdSeqSoftReset(&RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
    // 2：软复位没有完成：拉 CRU 的复位线（表内失败时已补一笔撤销，不留复位线拉着）
    RkgVidSeqLogFail("jpgd-soft-reset", &FailRst);
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    Ctx.Seq = "jpgd-cru-reset";
    if (RkgVidJpgdSeqCruReset(&RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
      RkgVidSeqLogFail("jpgd-cru-reset", &FailRst);
      if (Stage != NULL) {
        *Stage = VID_JPGD_RST_CRU;
      }
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('E', "video: jpgd reset failed at stage %lu (cru): the jpegd unit is marked broken until the device "
             "restarts", (ULONG)VID_JPGD_RST_CRU);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
      return STATUS_IO_DEVICE_ERROR;
    }
  }
  // 3：通路核对（读 0x000 的产品号；产品号同时核了读写通路）
  Ctx.Seq = "jpgd-reset";
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  RtlZeroMemory(&LocalChk, sizeof(LocalChk));
  if (vidJpgdPathCheck(Dev, &Ctx, "jpgd path", &Id, &LocalChk) == 0u) {
    if (Stage != NULL) {
      *Stage = VID_JPGD_RST_PATH;
    }
    if (Chk != NULL) {
      *Chk = LocalChk;
    }
    GpuLog('E', "video: jpgd reset failed at stage %lu (path): the jpegd unit is marked broken until the device "
           "restarts", (ULONG)VID_JPGD_RST_PATH);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 4：设备级空页目录（与 vdec0、编码核、vdec1、VDPU121 共用一张）。分配失败不标失效、分页保持原样
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: jpgd reset: the device level empty page directory is not available 0x%08x; the iommu group keeps "
           "its paging", St);
    return St;
  }
  // 5：已打开分页的一组先关闭（按 STATUS 的分页位判）。关不掉时分页状态不明，断电之前还要读它：标为失效，
  //    调用者不下电、也不放公共段的引用
  if (vidJpgdMmuCloseIfOpen(Dev, &Mmu) == 0u) {
    RkgVidSeqLogFailGroup("jpgd-iommu-off", Mmu.Group, &Mmu.Seq);
    GpuLog('E', "video: paging close failed; the jpegd unit is marked broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
    if (Stage != NULL) {
      *Stage = VID_JPGD_RST_MMU_BROKEN;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  // 6：强制复位并重新打开一组分页
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  if (vidJpgdMmuOpen(Dev, Dte, &Mmu) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("jpgd-iommu-on", Mmu.Group, &Mmu.Seq);
    GpuLog('E', "video: jpgd reset failed at stage %lu (mmu): the jpegd unit is marked broken until the device "
           "restarts", (ULONG)VID_JPGD_RST_MMU);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGD);
    if (Stage != NULL) {
      *Stage = VID_JPGD_RST_MMU;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  GpuLog('I', "video: jpgd reset done; paging opened on one iommu group (hwid 0x%08x dte 0x%08x)", Id, Dte);
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_JPEGD, TRUE);     // 经同步例程置回：此后 ISR 才恢复读窗口
  }
  S->CheckRefused = 0u;                // 判定拒绝与读数无效共用的原因段在复位成功时结束
  return STATUS_SUCCESS;
}

// 复位之后的一笔屏蔽补写（引擎描述的 MaskOn）：一组 INT_MASK ← 页错误与总线错两位，写后读回核对。复位入口重新打开
//   分页时把这一组写成 0，复位体的第 3 步用它写回。不在运行或窗口没有映射时不写；读回不符写一行 E
NTSTATUS
RkgVidJpgdMaskOn (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_FAIL Fail;

  if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE || Dev->Vid->Jpegd == NULL) {
    return STATUS_DEVICE_NOT_READY;
  }
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidJpgdIrqMask(Dev, "jpgd-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail("jpgd-irq-mask-on", &Fail);
    return STATUS_IO_DEVICE_ERROR;
  }
  return STATUS_SUCCESS;
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 rkjpegd 一节）----------------------------------
// rkjpegd 的两路电平中断（解码核 SPI 129、它的 IOMMU SPI 130）进 GPU 的同一个 ISR：由 video_hw.c 的 RkgVidIsrAll
//   按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidJpgdIsr，排在 VDPU121 的分支之后。ISR 只在"rkjpegd 在运行"为真时读寄存器：读 0x004，bit6（厂商的 JPGDEC_IRQ_RAW）为 0
//   时不认领，否则写 0x004 ← 0（产品号小于 0xdb1f0006 的单元只写这一笔，厂商对 VPU720 另写的清除掩码不写），
//   再读一组 INT_STATUS 并按第 2 版的顺序清源（与 vdec0 同一个函数 RkgVidMmuIsrGroup，组基址 0x480），把读数用原子
//   操作并进待处理位，排 DPC 并返回 TRUE。
//   待处理位只有一个取走者：vdec.c 的 RkgVidJobDpc 末尾（vidJpgdJobDpc，先于本文件的 RkgVidJpgdDpc）：它取走 0x004 与
//   一组 INT_STATUS、交给引擎 6 的完成判定，并把读数交接给引擎 6 的 VidJobTakeVdec0 / VidJobTakeMmu[0]；本文件的
//   RkgVidJpgdDpc 只计交接过来的那一份（与 vdec1、VDPU121 同一分工）。

// RkgVidMmuIsrGroup 的组基址表：rkjpegd 只有一组，但该函数在页错误分支按 RKG_VID_MMU_GROUPS 写每一组的 INT_MASK，
//   它会读 Bases[1]。表按两组各填一项，两项都指同一组（0x480）：第二遍是对同一个 0x49C 的写 0（幂等），既不越界，
//   也不碰窗口里其它偏移（不碰 +0x000～+0x47F 的解码段与 +0x4C0 起的下一段）
static const uint16_t vidJpgdMmuIsrBase[RKG_VID_MMU_GROUPS] = {
  RKG_VID_JPGD_MMU_BASE, RKG_VID_JPGD_MMU_BASE
};
RKGPU_W_STATIC_ASSERT(sizeof(vidJpgdMmuIsrBase) / sizeof(vidJpgdMmuIsrBase[0]) == RKG_VID_MMU_GROUPS,
                      "vidJpgdMmuIsrBase has one entry per RKG_VID_MMU_GROUPS: RkgVidMmuIsrGroup reads Bases[H] for every "
                      "group when a page fault is claimed");

BOOLEAN
RkgVidJpgdIsr (PGPU_DEVICE Dev)
{
  uint32_t St;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE || Dev->Vid->Jpegd == NULL) {
    return FALSE;                                  // rkjpegd 没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  St = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_INT));
  if ((St & RKG_VID_JPGD_IRQ_RAW) != 0u) {
    // 先撤电平线（0x004 ← 0）。厂商在这里另有一笔对 VPU720 的清除掩码，本驱动只为产品号小于 0xdb1f0006 的单元
    //   上电（通路核对），因此不写
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_INT), 0u);
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendJpgd, (LONG)St);
    Claimed = 1u;
  }
  if (RkgVidMmuIsrGroup(Dev->Vid->Jpegd, vidJpgdMmuIsrBase, RKG_VID_JPGD_MMU_GROUP, &Dev->Vid->IrqPendJpgdMmu,
                        &Dev->Vid->IrqJpgdIova, &Dev->Vid->IrqJpgdStatus) != 0u) {
    Claimed = 1u;
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 两处都是 0：不是 rkjpegd 的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpgdIsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// DPC 的 rkjpegd 分支：只计交接过来的那一份（0x004 的待处理字与一组 INT_STATUS）。待处理位的取走与作业判定在
//   vdec.c 的 RkgVidJobDpc 末尾（vidJpgdJobDpc，先于本函数调用）：它把 0x004 与一组 INT_STATUS 的读数交接给引擎 6 的
//   VidJobTakeVdec0 / VidJobTakeMmu[0]，本函数只计交接过来的那一份，因此一份位只判一次、只计一次（与 VDPU121 的
//   RkgVidV121Dpc 同一做法）。不访问寄存器、不持 HwRundown
VOID
RkgVidJpgdDpc (PGPU_DEVICE Dev)
{
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_JOB_ENG  *E = &Dev->Vid->Eng[RKG_VID_ENGINE_JPEGD];
  RKG_VID_MMU_FAULT F;
  uint32_t          Kinds;
  uint32_t          K;
  LONG              St;
  LONG              Ist;

  St = InterlockedExchange(&E->VidJobTakeVdec0, 0);
  if (St != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpgdDpcCount);
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpgdStCount);
    if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqJpgdStShown, 1, 0) == 0) {
      GpuLog('D', "video: jpgd status 0x%08x after the job verdict (first time; later ones are only counted)",
             (uint32_t)St);
    }
  }
  Ist = InterlockedExchange(&E->VidJobTakeMmu[0], 0);
  if (Ist != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpgdDpcCount);
    RkgVidMmuFault((uint32_t)Ist, Dev->Vid->IrqJpgdStatus, Dev->Vid->IrqJpgdIova, &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpgdMmuCount[K]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqJpgdMmuShown[K], 1, 0) == 0) {
        GpuLog('E', "video: jpgd iommu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later ones are "
               "only counted)", FaultName[K], F.Iova, (uint32_t)Ist, Dev->Vid->IrqJpgdStatus);
      }
    }
  }
}

// ---- 引擎适配（VID-ENG-JOB）：rkjpegd（引擎 6）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

// rkjpegd 的一组 IOMMU 的诊断读数（组 0 在窗口 +0x480，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与 vidMmuSnap
//   相同，窗口换成 rkjpegd 的。"在运行"取 rkjpegd 自己单元的标志；不在运行或窗口没有映射时一笔都不读。用途同上：作业
//   失败、页错误的现场与复位开始/完成各读一次写进日志
static VOID
vidEngJpgdMmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running == FALSE) || (Dev->Vid->Jpegd == NULL)) {
    return;
  }
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_DTE_ADDR));
}

// rkjpegd 的故障解码：组只有一组（组 0），读数取它的 ISR 记下的 STATUS 与故障地址（video_jpgd_hw.c 的 RkgVidJpgdIsr
//   在并进待处理位之前记下）
static VOID
vidEngJpgdFault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  RkgVidMmuFault(Ist, Dev->Vid->IrqJpgdStatus, Dev->Vid->IrqJpgdIova, F);
}

// rkjpegd 的单元复位：软复位（等不到 0x004 的 bit14 时按 CRU 复位表拉住再撤销）、通路核对、已打开分页的一组关闭、强制
//   复位并重新打开一组分页（video_jpgd_hw.c 的 RkgVidJpgdReset）。失败时入口把 rkjpegd 标为失效（分页关不掉的那一支
//   分页状态不明）；屏蔽的补写在复位体的第 3 步（RkgVidJpgdMaskOn）
static NTSTATUS
vidEngJpgdUnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidJpgdReset(Dev, NULL, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// rkjpegd 的页错误行与事件的状态字段：它的 ISR 记下的那一组 STATUS（只有一组）
static uint32_t
vidEngJpgdPfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid->IrqJpgdStatus;
}

// rkjpegd 的窗口缺失（在运行标志为真而窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者因此
//   不再补写"page directory switch, no step was written"
static uint32_t
vidEngJpgdNoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: jpgd job %u failed (window): pid %p, dir %llx: the window (0xFDB90000) is not mapped (%p); no "
           "register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, (PVOID)Dev->Vid->Jpegd, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

// ---- rkjpegd（引擎 6）的日志行：状态读数是 0x004（启动、软复位与状态同一个寄存器），组只有一组。页错误的越界与上报
//      两行与 vdec0 共用（行文不读窗口，组号与地址由现场给）
static VOID
vidLogJpgdStart (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('D', "video: jpgd job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x raw 0x%08x mask 0x%08x dte 0x%08x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogJpgdSwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('E', "video: jpgd job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not "
         "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogJpgdSwitched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('D', "video: jpgd job %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging "
         "was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x004 的读数、置起的错误位与那一组 IOMMU 的读数。rkjpegd 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogJpgdFail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('E', "video: jpgd job %u failed (%s): pid %p, 0x004 = 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw "
         "0x%08x mask 0x%08x fault addr 0x%08x; the jpegd unit is reset before the next job", S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0]);
}

static VOID
vidLogJpgdPfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "video: jpgd job %u hit an IOMMU fault (0x004 = 0x%08x, INT_STATUS 0x%08x): the job stays at the head "
         "of the queue and the jpegd unit is reset; node %u stalls until then", S->FenceId, Status, Fault,
         (ULONG)vidJobNodeOf(Dev, EngIx));
}

static VOID
vidLogJpgdPfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: jpgd iommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence "
         "to attribute it to); the jpegd unit is reset to reopen paging and unmask the group", Group, F->Iova);
}

static VOID
vidLogJpgdPfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "video: jpgd iommu group %u addr 0x%08x while the jpegd unit is being reset: counted, not reported",
         Group, F->Iova);
}

// rkjpegd 的日志行：开始、切换失败与切换完成、失败、页错误各行用本单元自己的（vidLogJpgd*），越界与上报两行与 vdec0
//   共用；生命周期四行用引擎号与节点序的那一套（"vdec: engine 6 (node <节点序>): ..."）。队列就绪一行在 rkjpegd 没有
//   上电时不写（与编码核、VDPU121 同一做法）
static const VID_ENG_LOG vidLogJpgd = {
  .ShadWord = "dir ", .Start = vidLogJpgdStart, .SwFail = vidLogJpgdSwFail, .Switched = vidLogJpgdSwitched,
  .Fail = vidLogJpgdFail, .PfHit = vidLogJpgdPfHit, .PfNoJob = vidLogJpgdPfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogJpgdPfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

const RKG_VID_ENG_DESC RkgVidEngDescJpgd = {
  // rkjpegd：JPEG 解码单元，主引擎是其自身（节点接在 VDPU121 节点之后）。单元号 5；窗口 0xFDB90000 与一组 IOMMU
  //   （同一窗口 +0x480）均由本描述提供。作业描述为 video_jpgd_calc.h 的 RkgVidJobJpgd（固定笔 0x004 ← 0、17 条
  //   用户条目、启动笔 (用户值 & 0x0001009E) | 0x0D）；判为完成且状态读数 bit14 为 0 时由 JobSoftReset 在 DPC 中
  //   补一次软复位。切换页目录用一组的 Bank（RkgVidMmuBankJpgd）；单元复位是 video_jpgd_hw.c 的 RkgVidJpgdReset，
  //   屏蔽补写是 RkgVidJpgdMaskOn。自管屏蔽（PfMasked 为 TRUE）；页错误之后立即复位（PfWaitEnd 为 FALSE）。
  //   挂载解码结果环；无 SRAM 行缓冲、无单独的出错状态字
  .Unit = RKG_VID_SUB_UNIT_RKJPEGD, .PwrUnit = RKG_VID_UNIT_JPEGD, .Window = RkgVidJpgdWindow,
  .Job = &RkgVidJobJpgd,
  .SwitchDir = RkgVidJpgdSwitch, .UnitReset = vidEngJpgdUnitReset,
  .MaskOn = RkgVidJpgdMaskOn, .MmuSnap = vidEngJpgdMmuSnap, .RstLine = "video: jpgd engine reset",
  .RstWhyName = RkgVidRstWhyName, .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpgdIsrCount),
  .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqJpgdMmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: jpgd", .FaultDecode = vidEngJpgdFault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = FALSE,
  .NoWindow = vidEngJpgdNoWindow, .DecErrSnap = NULL, .JobSoftReset = RkgVidJpgdJobSoftReset,
  .ResultPut = vidEngDecResultPut,
  .PfStatus = vidEngJpgdPfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogJpgd, .Sys = &RkgVidEngSysJpgd, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // JPEG 解码核不使用 SRAM 行缓冲
};
