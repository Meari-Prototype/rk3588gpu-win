// video_venc_hw.c：编码单元（VEPU580）的硬件侧——编码核 0 的单元描述（RkgVidUnitDescVenc0：步骤表、快照表、两项
//   判定与日志用的名字；序列回调、快照的读、上电与下电的入口都是 video_hw.c 的公共实现），编码核 1 的单元描述
//   （RkgVidUnitDescVenc1：核 1 单独的上电与下电表），按需探测（Escape VIDEO_PROBE）单元 3（编码核 0）与单元 4
//   （编码核 1）的探测体、编码核 0 按需上电的上电链与整设备下电的下电链（RkgVidVencLifeUp、RkgVidVencLifeDown）、
//   编码核 1 的上电链与下电链（RkgVidVenc1LifeUp、RkgVidVenc1LifeDown，在核 0 的链之后）、两个核的复位入口
//   （RkgVidVencReset、RkgVidVenc1Reset）、两个核的三路中断（ISR 分支与 DPC），以及作业结果的读回
//   （RkgVidVencResultSnap：状态段的八个寄存器与 0x02C，在 DPC 上报之前或复位之前的同步路径上读一次）。
//   位定义、三张判定、两核的上电与下电表、上电失败后的回退、编码核的软复位表与两组 IOMMU 的基址、探测的读数表与
//   读数判定、上电链的前置条件与链上的三张表、0x02C 的解码表与标志的先后都在 video_venc_calc.h（纯逻辑，主机单测直接
//   包含）。
//   编码核与它的 IOMMU 只在"能否访问"判定通过之后读写：编码核的 0x000（厂商探测时读一次）、0x02C（厂商的 ISR 读它）与
//   模式 2 的控制段三笔（厂商的复位序列写它们），两组 IOMMU 的 DTE_ADDR 与 STATUS（Linux 在打开 IOMMU 与中断处理时读）。
//   两个核的窗口偏移相同：执行器的寄存器组 RKG_VID_SP_VENC 与 RKG_VID_SP_VENC_MMU 只说明"哪一块窗口"，具体是
//   哪一个核的窗口由序列上下文 RKG_VID_SEQ_CTX 的 Core 选。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescVenc0、RkgVidEngDescVenc1。
// 文档：VID-PLAT-PWR、VID-ENC-KERN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）
#include "video_venc_calc.h"   // 编码核的判定、两核的上电与下电表、回退、软复位表、两组 IOMMU 的基址、读数表与读数判定

// ---- 编码核 0 的单元描述 ---------------------------------------------------------------------------------------------
// 序列的四个回调、快照的读、判定拒绝的原因行、上电与下电的入口都是 video_hw.c 的公共实现（RkgVidSeqCb、
//   RkgVidUnitSnapRead、RkgVidUnitChkLog、RkgVidUnitPowerOn / RkgVidUnitPowerOff），本单元只给出描述。两核的上电与下电表
//   只走 PMU 与 CRU，软复位与两组分页走该核的编码窗口与它的 IOMMU 组窗口（上下文的 Core 选核 0 或核 1），整字直写、
//   不读改写；这两块窗口的写前 D 行以 venc0 / venc1 开头（描述的 CoreTag）。写前通知的序列名按步骤表取：上电表按
//   核号，下电表在上电这一趟里是回退。描述里的步骤表地址与序列函数取自本文件

static uint32_t
vidVencCanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidVencCanPowerOn(&S->Venc, Chk);
}

static uint32_t
vidVencCanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidVencCanAccess0(&S->Venc, Chk);
}

static uint32_t
vidVencSeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  return RkgVidVenc0SeqPowerOn(Cb, Ctx, Fail, Roll);
}

static uint32_t
vidVencSeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidVenc0SeqPowerOff(Cb, Ctx, Fail);
}

// 探测体在"探测单元 3、4"一节
static BOOLEAN vidVencProbeBody(PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                                rkgpu_esc_video_probe_out *Out);
// 单元描述里的两条链（运行时的编码节点上电与下电）：实现在 RkgVidVencLifeUp / LifeDown 与核 1 的那两条之后
static BOOLEAN vidVencChainUp(PGPU_DEVICE Dev);
static BOOLEAN vidVencChainDown(PGPU_DEVICE Dev);
static BOOLEAN vidVenc1ChainUp(PGPU_DEVICE Dev);
static BOOLEAN vidVenc1ChainDown(PGPU_DEVICE Dev);

const RKG_VID_UNIT_DESC RkgVidUnitDescVenc0 = {
  .Ix = RKG_VID_UNIT_VENC0,
  .Tag = "venc ", .Broken = "the encoder is marked broken",
  .SeqUp = "venc0-power-on", .SeqDown = "venc0-power-off", .SeqRoll = "venc0-rollback",
  .ChkPowerOn = "venc power-on", .ChkAccess = "venc access", .ChkPmuCru = "pmu/cru", .CoreTag = { "venc0", "venc1" },
  .Names = RkgVidVencSeqNames, .NameCount = RKG_VID_VENC_SEQ_NAMES,
  .SnapRegs = RkgVidVencSnapRegs, .SnapCount = RKG_VID_VENC_SNAP_REGS,
  .CanPowerOn = vidVencCanPowerOn, .CanAccess = vidVencCanAccess,
  .SeqPowerOn = vidVencSeqUp, .SeqPowerOff = vidVencSeqDown,
  .ChainUp = vidVencChainUp, .ChainDown = vidVencChainDown,
  .Isr = RkgVidVencIsr, .Dpc = RkgVidVencDpc, .LifeDown = RkgVidVencLifeDown, .ReadCores = NULL,
  .SwName = RKG_VID_SW_ENC_REG_NAME, .SwNameA = "VideoEnc", .SwUnit = "encoder core 0",
  // VideoEnc 为 1 不代表这次一定上电：四项前置条件（见 vidVencSkipLog）不满足时整条不执行
  .SwOnWhen = "when the node is first used (a video context or the first submission)",
  .SwDefaultOn = 1u,
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION, .ProbeVdec0 = FALSE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE_VENC,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_VENC, .ProbeHaveWin = NULL, .ProbeBody = vidVencProbeBody,
  .ProbeAfter = NULL,
};

// ---- 编码核 1 的单元描述 ---------------------------------------------------------------------------------------------
// 核 1 的上电表与下电表是它单独的那两张（不经过核 0 的表）：核 0 由自己的上电链保持上电，核 1 的链只动 PD_VENC1、
//   它的七个门控与电源位。两项判定换成核 1 的入口：能否上电要求核 1 断电且核 0 已上电、能否访问查核 1 的门控与
//   复位线。描述里的其余字段与核 0 同一套（快照的寄存器、日志名字、探测体）

static uint32_t
vidVenc1CanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidVencCanPowerOn1(&S->Venc, Chk);
}

static uint32_t
vidVenc1CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidVencCanAccess1(&S->Venc, Chk);
}

static uint32_t
vidVenc1SeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  return RkgVidVenc1SeqPowerOn(Cb, Ctx, Fail, Roll);
}

static uint32_t
vidVenc1SeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidVenc1SeqPowerOff(Cb, Ctx, Fail);
}

const RKG_VID_UNIT_DESC RkgVidUnitDescVenc1 = {
  .Ix = RKG_VID_UNIT_VENC1,
  .Tag = "venc1 ", .Broken = "the encoder core 1 is marked broken",
  .SeqUp = "venc1-power-on", .SeqDown = "venc1-power-off", .SeqRoll = "venc1-rollback",
  .ChkPowerOn = "venc core 1 power-on", .ChkAccess = "venc core 1 access", .ChkPmuCru = "pmu/cru",
  .CoreTag = { "venc0", "venc1" },
  .Names = RkgVidVencSeqNames, .NameCount = RKG_VID_VENC_SEQ_NAMES,
  .SnapRegs = RkgVidVencSnapRegs, .SnapCount = RKG_VID_VENC_SNAP_REGS,
  .CanPowerOn = vidVenc1CanPowerOn, .CanAccess = vidVenc1CanAccess,
  .SeqPowerOn = vidVenc1SeqUp, .SeqPowerOff = vidVenc1SeqDown,
  .ChainUp = vidVenc1ChainUp, .ChainDown = vidVenc1ChainDown,
  .Isr = RkgVidVenc1Isr, .Dpc = RkgVidVenc1Dpc, .LifeDown = RkgVidVenc1LifeDown, .ReadCores = NULL,
  .SwName = RKG_VID_SW_ENC1_REG_NAME, .SwNameA = "VideoEnc1", .SwUnit = "encoder core 1",
  // 缺省开：值不存在时按 1 处理，节点照报、第一次用到时上电。VideoEnc1 为 1 不代表这一次一定上电：核 0 的链没有
  //   完成或核 1 自己的前置条件不满足时整条不执行
  .SwOnWhen = "when the node is first used (a video context or the first submission); the chain runs after the encoder core 0 chain",
  .SwDefaultOn = 1u,
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION, .ProbeVdec0 = FALSE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE_VENC,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_VENC, .ProbeHaveWin = NULL, .ProbeBody = vidVencProbeBody,
  .ProbeAfter = NULL,
};

// 编码核序列的上下文：Unit 是这一步所属的电源单元（核 0 是 RKG_VID_UNIT_VENC0，核 1 是 RKG_VID_UNIT_VENC1，决定
//   日志名字与"当哪一颗核"），Core 选窗口；Seq 是这一趟的序列名（写前通知的序列名按步骤表取，Seq 只在表外的步骤上用到）
static VOID
vidVencCtx (RKG_VID_SEQ_CTX *C, PGPU_DEVICE Dev, ULONG Unit, uint32_t Core, uint32_t Up)
{
  RkgVidSeqCtxInit(C, Dev, Unit, "venc", Core);
  C->Up = Up;
}

// 软复位的安全清除在轮询上限（约 5 µs）内没有完成的次数：复位入口与探测模式 2 共用。这不是失败，八个子步已经写完，
//   随后改走该核的 CRU 复位（厂商 rkvenc_reset 同一取舍）。驱动只服务一块 GPU，计数放在文件内；探测与复位入口可能
//   在不同的锁下进来，只用 Interlocked 操作改它
static volatile LONG vidVencSafeClearMiss;

// 写安全清除没有完成的原因行（同一原因只写第一次，之后只计数）。Who 是调用处（"reset" 或 "probe mode 2"），
//   Soft 是软复位第 3 步的失败点（最后读数与轮询次数）。返回到这一次为止的次数，进调用处的结果行
static LONG
vidVencSafeClearLog (PCSTR Who, ULONG Core, const RKG_VID_SEQ_FAIL *Soft)
{
  LONG N = InterlockedIncrement(&vidVencSafeClearMiss);

  if (N == 1) {
    GpuLog('W', "video: venc%lu %s: the safe clear did not complete (0x%03x bit2 never set, last 0x%08x after %lu "
           "polls of 1 us); the soft reset wrote its remaining steps and the cru reset of the a, h and core lines "
           "follows (first time; later ones are only counted)", Core, Who, Soft->Off, Soft->Last, (ULONG)Soft->Polls);
  }
  return N;
}

// ---- 探测单元 3、4（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）--------------------------------------------------------
// 单元 3、4 的探测由 video_hw.c 的 RkgVidProbe 按编码的描述分发（ProbeVdec0 为 FALSE：PD_VENC0 挂在 PD_VCODEC 下，固件
//   保持上电，与 PD_VDPU 无关，探测不执行 vdec0 的上电表）。公共段做入口校验、开始行、上电前的 vdec0 快照与结果行，
//   本文件的探测体做其余的一切。核 1 的两根链接门控挂在核 0 的 hclk、aclk 下，单元 4 先上核 0；下电反序。
//   模式 0：上电表之后随即反序下电，不访问编码窗口。模式 1：中间加"能否访问编码核 0/1"判定（用上电后的编码快照）
//   与 6 个只读寄存器（video_venc_calc.h 的 RkgVidVencProbeReadOff 表），读数进出参并判定有效性。模式 2：在判定
//   与读数之间加两段——软复位（安全清除等不到时接着做该核的 CRU 复位）、用设备级空页目录打开该核的两组分页
//   （video_venc_calc.h 的 RkgVidVencMode2Run），读数之后关闭两组分页再下电。编码已由上电链上电（EncOn）时按
//   STATUS_DEVICE_BUSY 拒绝、已失效（编码单元的 State）时按 STATUS_INVALID_DEVICE_STATE 拒绝：模式的前提是编码域已断电，与 vdec0 是否在运行无关。
//   探测的上电与下电走两核的组合表（RkgVidVencUnitUp / RkgVidVencUnitDown，单元 4 要上核 1），失败不标失效：电源状态留给
//   下一次探测的判定核对；单元 3 的核 0 一段与上电链的入口（RkgVidUnitPowerOn）写同一串寄存器。两处例外：模式 2 的关闭
//   分页失败时把该核标为失效（分页状态不明，断电之前不再由这个核读写窗口），随后照常下电；下电再失败不覆盖出参里
//   第一阶段的失败阶段（见 vidVencProbeOn、vidVencRunFail）。
//   模式 2 打开分页不指向进程的影子目录：本批不建上下文，与 vdec0 的探测同样写设备级的空页目录（video_hw.c 的
//   RkgVidMmuDirDte，两处共用同一张；没有分配过时按同一入口分配）。

// 读模式 1 的 6 个寄存器（video_venc_calc.h 的 RkgVidVencProbeReadOff 表）：读数原样放进 Vals。调用前提：
//   "能否访问编码核 0/1"判定已通过、第一笔读之前已落盘。只读，不写编码核与 IOMMU 组窗口内的任何寄存器
static VOID
vidVencReadRegs (PGPU_DEVICE Dev, uint32_t Unit, uint32_t *Vals)
{
  const volatile UCHAR *Core = (Unit != 0u) ? Dev->Vid->Venc1 : Dev->Vid->Venc0;
  const volatile UCHAR *Mmu = (Unit != 0u) ? Dev->Vid->Venc1Mmu : Dev->Vid->Venc0Mmu;
  uint32_t I;

  for (I = 0u; I < RKG_VID_VENC_PROBE_READ_COUNT; I++) {
    Vals[I] = (RkgVidVencProbeReadOff[I].Win == RKG_VID_SP_VENC)
              ? READ_REGISTER_ULONG((volatile ULONG *)(Core + RkgVidVencProbeReadOff[I].Off))
              : READ_REGISTER_ULONG((volatile ULONG *)(Mmu + RkgVidVencProbeReadOff[I].Off));
  }
}

// 上电或下电失败：按失败的段填出参、写 E 行，并写出 Result——核 1 前提判定的拒绝是判定（STATUS_DEVICE_NOT_READY），
//   表的失败（含回退）是 STATUS_IO_DEVICE_ERROR。核 1 的判定拒绝之后关核 0 也失败时，段仍是核 1 的判定（项、偏移
//   与读数留在出参里），另写一行关核 0 的失败点，Result 按写失败给出（STATUS_IO_DEVICE_ERROR）。
//   出参已记着失败时（模式 2 的关闭分页失败之后照常下电，或读数无效之后照常下电）只写本次失败的原因行：出参里的
//   阶段、步号与 Result 保留第一阶段的那一个，出参的读者据此知道先坏在哪里
static VOID
vidVencRunFail (PGPU_DEVICE Dev, rkgpu_esc_video_probe_out *Out, const RKG_VID_VENC_RUN *Run)
{
  BOOLEAN First = (Out->Result == (uint32_t)STATUS_SUCCESS) ? TRUE : FALSE;

  switch (Run->Fail) {
  case RKG_VID_VENC_RUN_UP0:
    RkgVidSeqLogFail("venc0-power-on", &Run->Seq);
    if (First == FALSE) {
      break;
    }
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VENC_UP, &Run->Seq);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    break;
  case RKG_VID_VENC_RUN_CHK1:
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC0, "venc core 1 power-on", &Run->Chk);
    if (First != FALSE) {
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VENC_CHK1, &Run->Chk);
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    }
    if (Run->RollFail != 0u) {
      RkgVidSeqLogFail("venc0-power-off", &Run->Roll);
      GpuLog('E', "video: venc%lu could not be powered off after the core 1 power-on check refused; the encoder "
             "power state is unknown until the next check", (ULONG)Run->FailCore);
      if (First != FALSE) {
        Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      }
    }
    break;
  case RKG_VID_VENC_RUN_UP1:
    RkgVidSeqLogFail("venc1-power-on", &Run->Seq);
    if (First == FALSE) {
      break;
    }
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VENC_UP1, &Run->Seq);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    break;
  case RKG_VID_VENC_RUN_DOWN1:
    RkgVidSeqLogFail("venc1-power-off", &Run->Seq);
    if (First == FALSE) {
      break;
    }
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VENC_DOWN1, &Run->Seq);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    break;
  case RKG_VID_VENC_RUN_DOWN0:
    RkgVidSeqLogFail("venc0-power-off", &Run->Seq);
    if (First == FALSE) {
      break;
    }
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VENC_DOWN0, &Run->Seq);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    break;
  case RKG_VID_VENC_RUN_ROLLBACK:
    GpuLog('E', "video: venc%lu rollback failed; the encoder power state is unknown until the next check",
           (ULONG)Run->FailCore);
    if (First == FALSE) {
      break;
    }
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VENC_ROLLBACK, &Run->Roll);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    break;
  default:
    break;                             // OK：没有失败
  }
}

// 模式 2 的前两段：软复位（安全清除等不到时接着做该核的 CRU 复位，原因行只写第一次）→ 用设备级空页目录打开该核
//   的两组分页（video_venc_calc.h 的 RkgVidVencMode2Run）。复位之后的 0x02C 与两组 STATUS 由调用者随后的读数行写出。
//   写任何寄存器之前先落盘：第一次写编码窗口的寄存器时整机可能停止响应，日志文件的最后一行指出停在哪一段。返回
//   STATUS_SUCCESS 表示两组分页已打开，调用者读数之后要关闭两组分页；失败时填出参的 Result、失败阶段与失败点
//   （空页目录不可用时一笔寄存器都没写：阶段记为 8，没有失败步；复位段失败记为阶段 7，失败点是软复位或 CRU
//   复位表的那一步）
static NTSTATUS
vidVencResetPaging (PGPU_DEVICE Dev, uint32_t Unit, ULONG ProbeUnit, ULONG Mode, rkgpu_esc_video_probe_out *Out,
                    RKG_VID_SEQ_CTX *Ctx)
{
  RKG_VID_VENC_M2 M2;
  uint32_t         Dte = 0u;
  uint32_t         Res;
  LONG             Miss = vidVencSafeClearMiss;
  NTSTATUS         St;

  GpuLog('I', "video: probe unit %lu mode %lu: soft reset and open both iommu groups of core %lu", ProbeUnit, Mode,
         (ULONG)Unit);
  GpuLogPersist();
  St = RkgVidMmuDirDte(Dev, &Dte);     // 与 vdec0 共用一张设备级空页目录，没有分配过时按同一入口分配
  if (!NT_SUCCESS(St)) {
    Out->Result = (uint32_t)St;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_MMU;
    return St;
  }
  RtlZeroMemory(&M2, sizeof(M2));
  Res = RkgVidVencMode2Run(Unit, Dte, &RkgVidSeqCb, Ctx, &M2);
  if (M2.Cru != 0u) {
    Miss = vidVencSafeClearLog("probe mode 2", (ULONG)Unit, &M2.Soft);
  }
  if (Res == 0u) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    if (M2.Stage == RKG_VID_VENC_M2_RESET) {
      RkgVidSeqLogFail((M2.Cru != 0u) ? "venc-cru-reset" : "venc-soft-reset", &M2.Seq);
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_RESET, &M2.Seq);
    } else {
      RkgVidSeqLogFailGroup("venc-iommu-on", M2.Mmu.Group, &M2.Mmu.Seq);
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_MMU, &M2.Mmu.Seq);
      if (M2.Code == RKG_VID_MMU_BROKEN) {
        RkgVidSeqLogFailGroup("venc-iommu-off", M2.Mmu.RollGroup, &M2.Mmu.Roll);
      }
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  GpuLog('I', "video: venc%lu reset done (cru %lu, safe clear misses %ld); paging opened on both groups (dte 0x%08x)",
         (ULONG)Unit, (ULONG)M2.Cru, Miss, Dte);
  return STATUS_SUCCESS;
}

// 入口判定（公共段的开始行与上电前 vdec0 快照之后）：PMU 或 CRU 没有映射时编码的 CRU 读不到，三项判定都无从做起，写原因、
//   按"能否为编码单元上电"的第 1 项拒绝；模式 1、2 要读写该核与它的 IOMMU 组窗口，两块都必须已映射（启动设备时定死）；
//   编码已由上电链上电或已失效时拒绝（单元 4 同样要先上核 0）。判据是编码自己的电源状态 EncOn，不看 vdec0：PD_VENC0 与
//   PD_VDPU 无关，vdec0 在运行时编码照样可以探测。都没有执行任何阶段。V 是上电前的编码快照
static VOID
vidVencProbeAdmit (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, uint32_t Core, const RKG_VID_USNAP *V,
                   rkgpu_esc_video_probe_out *Out)
{
  if (V->Venc.Valid == 0u) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOPMU_VENC, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_VENC_PWRCHK;
    Out->FailStep = 1u;
    return;
  }
  RkgVidVencCruFlatten(&V->Venc, &Out->SnapVenc[RKGPU_VID_PROBE_SNAP_BEFORE][0]);
  if (In->mode != RKG_VID_PROBE_MODE_OFF &&
      ((Core == 0u && (Dev->Vid->HaveVenc0 == FALSE || Dev->Vid->HaveVenc0Mmu == FALSE)) ||
       (Core != 0u && (Dev->Vid->HaveVenc1 == FALSE || Dev->Vid->HaveVenc1Mmu == FALSE)))) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOWIN_VENC, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
  }
  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State == RKG_VID_ST_BROKEN) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BROKEN_VENC, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_INVALID_DEVICE_STATE;
  } else if (Dev->Vid->EncOn != FALSE) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_VENC, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
  }
}

// 两核上电之后、下电之前的一段：上电后快照、"能否访问编码核 0/1"、模式 2 的软复位与打开分页、读数、模式 2 的关闭分页。
//   不返回结果：这一段失败之后一律照常下电（读数无效与关闭分页失败都不例外）。模式 2 的关闭分页失败时，该核已打开的分页
//   状态不明，仍把它标为失效（以后不再上电），出参记那一笔的阶段与失败点，由调用者下电
static VOID
vidVencProbeOn (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, uint32_t Core, RKG_VID_SEQ_CTX *Ctx,
                rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP   Snap;
  RKG_VID_USNAP   V;
  RKG_VID_CHK     Chk;
  RKG_VID_MMU_RUN MmuRun;
  uint32_t        Vals[RKG_VID_VENC_PROBE_READ_COUNT];
  BOOLEAN         MmuOpen = FALSE;

  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Snap);
  RkgVidSnapFlatten(&Snap.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_ON][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC0, &V);
  RkgVidVencCruFlatten(&V.Venc, &Out->SnapVenc[RKGPU_VID_PROBE_SNAP_ON][0]);
  // "能否访问编码核 0/1"：不通过时不读也不写，整条下电。原因行与上电判定共用一个原因段
  if (((Core == 0u) ? RkgVidVencCanAccess0(&V.Venc, &Chk) : RkgVidVencCanAccess1(&V.Venc, &Chk)) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC0, "venc access", &Chk);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VENC_ACCCHK, &Chk);
    return;
  }
  // 模式 2 的两段：软复位、打开该核的两组分页。任一段失败时不读数，按已执行的步骤整条下电
  if (In->mode == RKG_VID_PROBE_MODE_RESET &&
      NT_SUCCESS(vidVencResetPaging(Dev, Core, (ULONG)In->unit, (ULONG)In->mode, Out, Ctx))) {
    MmuOpen = TRUE;
  }
  if (Out->Result == (uint32_t)STATUS_SUCCESS) {
    // 第一笔读之前落盘：卡在读编码核或 IOMMU 组的寄存器上时，日志文件的最后一行是这一行
    GpuLog('I', "video: probe unit %lu mode %lu: reading %lu venc registers",
           (ULONG)In->unit, (ULONG)In->mode, (ULONG)RKG_VID_VENC_PROBE_READ_COUNT);
    GpuLogPersist();
    vidVencReadRegs(Dev, Core, Vals);
    GpuLog('I', "video: probe unit %lu mode %lu readings: id 0x%08x status 0x%08x mmu0 dte 0x%08x status "
           "0x%08x mmu1 dte 0x%08x status 0x%08x", (ULONG)In->unit, (ULONG)In->mode,
           Vals[RKG_VID_VENC_PROBE_READ_HWID], Vals[RKG_VID_VENC_PROBE_READ_STAT],
           Vals[RKG_VID_VENC_PROBE_READ_DTE0], Vals[RKG_VID_VENC_PROBE_READ_ST0],
           Vals[RKG_VID_VENC_PROBE_READ_DTE1], Vals[RKG_VID_VENC_PROBE_READ_ST1]);
    RkgVidVencProbeFillOut(Vals, &Out->HwId, &Out->Mmu[0][0]);
    if (RkgVidVencProbeReadsOk(Vals, &Chk) == 0u) {
      // 读数无效（0x000 为 0 或 0xFFFFFFFF、任一组 STATUS 为 0xFFFFFFFF）：原因行与判定拒绝同一段
      RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC0, "venc read", &Chk);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VENC_READ, &Chk);
    }
  }
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (MmuOpen && RkgVidMmuOffRunBank(&RkgVidSeqCb, Ctx, &RkgVidVencMmuBank, &MmuRun) != RKG_VID_MMU_OK) {
    // 关闭分页失败：本核标为失效（以后不再上电），仍由探测体执行它的下电表并放两段——分页状态不明时更要断电。
    //   出参已记着前面某一段的失败时不再覆盖，保留第一阶段的阶段与步号。两个编码单元的编号不连续（3 是 vdec1），
    //   按核显式取单元，不写成"单元号 + 核号"
    RkgVidSeqLogFailGroup("venc-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: venc probe mode 2: closing the iommu groups failed; the venc core %lu is marked broken until "
           "the device restarts and is still turned off", (ULONG)Core);
    RkgVidUnitBroken(Dev, (Core == 0u) ? RKG_VID_UNIT_VENC0 : RKG_VID_UNIT_VENC1);
    if (Out->Result == (uint32_t)STATUS_SUCCESS) {
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_MMU, &MmuRun.Seq);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    }
  }
}

// 单元 3、4 的探测体（ProbeVdec0 为 FALSE：入口判定、上电与下电都在这里）。返回值不用
static BOOLEAN
vidVencProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                  rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    Snap;
  RKG_VID_USNAP    V;
  RKG_VID_CHK      Chk;
  RKG_VID_VENC_RUN Run;
  RKG_VID_SEQ_CTX  Ctx;
  uint32_t         Core = (In->unit == RKG_VID_PROBE_UNIT_VENC1) ? 1u : 0u;   // 选窗口，也选单元 4 的第二张上电表

  UNREFERENCED_PARAMETER(Vdec0On);
  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC0, Core, 1u);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC0, &V);
  vidVencProbeAdmit(Dev, In, Core, &V, Out);
  if (Out->Result != (uint32_t)STATUS_SUCCESS) {
    return FALSE;
  }
  // "能否为编码单元上电"：快照有效、PD_VCODEC 已上电、两个编码域都已断电、GPLL 可用。不通过时不写任何寄存器
  if (RkgVidVencCanPowerOn(&V.Venc, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC0, "venc power-on", &Chk);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VENC_PWRCHK, &Chk);
    return FALSE;
  }
  GpuLogPersist();                     // 序列开始前落盘（PMU 写的 D 行各自落盘，CRU 的不写）
  if (RkgVidVencUnitUp(Core, &RkgVidSeqCb, &Ctx, &Run) == 0u) {
    // 上电失败：纯逻辑那一侧已按已上电的核反序回退（回退也失败时电源状态不明，下一次探测的判定会拒掉）
    vidVencRunFail(Dev, Out, &Run);
  } else {
    vidVencProbeOn(Dev, In, Core, &Ctx, Out);
    // 下电：单元 4 反序（先核 1、再核 0）。判定、读数与关闭分页的失败也整条下电（关闭分页失败时本核已标失效）；
    //   下电任一步失败即停，电源状态留给下一次探测的判定核对，出参保留第一阶段的失败
    GpuLogPersist();
    Ctx.Up = 0u;
    if (RkgVidVencUnitDown(Core, &RkgVidSeqCb, &Ctx, &Run) == 0u) {
      vidVencRunFail(Dev, Out, &Run);
    }
  }
  // 下电后的两份快照（上电表执行过就读：失败时它们反映回退之后的实际状态）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Snap);
  RkgVidSnapFlatten(&Snap.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC0, &V);
  RkgVidVencCruFlatten(&V.Venc, &Out->SnapVenc[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  return FALSE;
}

// ---- 编码核 0 的上电链与下电链（VID-PLAT-PWR-EN 的编码一节；调用点在 video_hw.c） ------------------------------------
// 上电链按需上电时由单元描述的 ChainUp 调用；下电链在整设备下电时由 RkgVidLifeDown 调用（运行时下电走 ChainDown）。两处都在
//   PASSIVE_LEVEL、持 CtlLock。编码的失败只标编码自己（编码单元的 State），vdec0 与 AV1 的门控、电源位、分页与标志不受
//   影响，GPU 与显示也不受影响；设备启动与回到 D0 不因此失败。

// 只计算变体（编译期 RKG_MCDM）：编码节点与 vdec0 的节点一样不报告，不为它上电。判据与 video_hw.c 的 RkgVidNodeTableBuild 同一处
static uint32_t
vidVencMcdm (void)
{
#if defined(RKG_MCDM) && RKG_MCDM
  return 1u;
#else
  return 0u;
#endif
}

// 上电链的前置条件不满足：整条不执行，计数并按原因写一行 W（同一原因只在第一次写）。五项都不看 vdec0 与 AV1 的
//   状态，所以 vdec0 的链提前返回或失败时编码的链仍然执行
static VOID
vidVencSkipLog (PGPU_DEVICE Dev, uint32_t Why)
{
  Dev->Vid->EncSkipCount[Why]++;
  if (Dev->Vid->EncSkipShown[Why] != 0u) {
    return;
  }
  Dev->Vid->EncSkipShown[Why] = 1u;
  if (Why == RKG_VID_VENC_SKIP_WIN) {
    GpuLog('W', "video: venc power-on chain skipped: the core 0 window or its iommu group window is not mapped "
           "(encoder %p, iommu %p); the encoder is not powered on", (void *)Dev->Vid->Venc0, (void *)Dev->Vid->Venc0Mmu);
  } else if (Why == RKG_VID_VENC_SKIP_BROKEN) {
    GpuLog('W', "video: venc power-on chain skipped: state is broken since the last failed sequence (EncState=%lu)",
           Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State);
  } else if (Why == RKG_VID_VENC_SKIP_ON) {
    GpuLog('W', "video: venc power-on chain skipped: the encoder is already running (EncOn=1, Parameters\\VideoEnc=%lu)",
           Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Enable);
  } else if (Why == RKG_VID_VENC_SKIP_MCDM) {
    GpuLog('W', "video: venc power-on chain skipped: compute-only variant (RKG_MCDM) does not report the encoder node; "
           "the encoder stays off");
  }
}

// 上电链。返回 VOID：失败只关编码，启动设备与回到 D0 照样成功（编码是可选功能）。前置条件见 vidVencSkipLog 的
//   说明；各项判定的拒绝与读数无效共用一个"只记第一次"的原因段（RkgVidUnitChkLog，与探测、复位入口共用）
VOID
RkgVidVencLifeUp (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_CTX       Ctx;
  RKG_VID_USNAP         Snap;
  RKG_VID_CHK           Chk;
  RKG_VID_SEQ_FAIL      Fail;
  RKG_VID_MMU_RUN       MmuRun;
  RKG_VID_VENC_UP_FAIL  Plan;
  uint32_t              Vals[RKG_VID_VENC_PROBE_READ_COUNT];
  uint32_t              Skip;
  uint32_t              Dte;
  uint32_t              HwId;
  uint32_t              Stage;
  uint32_t              MmuCode;
  uint32_t              MaskFail;
  NTSTATUS              St;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Enable == 0u) {
    return;                                        // 开关为 0（显式关闭）：不为编码核上电，一句日志都不记（值不存在时按缺省 1）
  }
  Skip = RkgVidVencChainSkip((Dev->Vid->HaveVenc0 != FALSE && Dev->Vid->HaveVenc0Mmu != FALSE) ? 1u : 0u,
                             (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State == RKG_VID_ST_BROKEN) ? 1u : 0u,
                             (Dev->Vid->EncOn != FALSE) ? 1u : 0u,
                             0u,                   // 混合调度下编码节点仍走软件调度，HwSch 不再跳过上电
                             vidVencMcdm());
  if (Skip != RKG_VID_VENC_SKIP_NONE) {
    vidVencSkipLog(Dev, Skip);
    return;
  }

  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC0, 0u, 0u);   // 这条链只为编码核 0 上电：核 1 有自己的链
  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  RtlZeroMemory(&Snap, sizeof(Snap));
  RtlZeroMemory(&Chk, sizeof(Chk));
  Stage = RKG_VID_VENC_UP_STAGE_NONE;
  St = STATUS_SUCCESS;

  // 1、2：能否为编码单元上电与核 0 的上电表（三个单元同一个入口 RkgVidUnitPowerOn）。PMU 或 CRU 没有映射、判定拒绝时
  //    一笔寄存器都不写；上电表失败时已按执行到的子步回退到断电，回退也失败时入口把编码标为失效：本次加载期间不再
  //    为上电执行任何一步
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VENC0, &Fail, NULL);
  if (!NT_SUCCESS(St)) {
    Stage = (St == STATUS_DEVICE_NOT_READY) ? RKG_VID_VENC_UP_STAGE_PWRCHK : RKG_VID_VENC_UP_STAGE_PWRSEQ;
    goto Unwind;
  }
  // 3：重读快照做"能否访问编码核 0"判定。不通过时不读写编码核与它的 IOMMU 组窗口一个寄存器
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC0, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VENC0, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = RKG_VID_VENC_UP_STAGE_ACCCHK;
    goto Unwind;
  }
  // 4：读编码核的 0x000，核对不为 0 与 0xFFFFFFFF。这是第一笔读编码核的寄存器，之前已经做过"能否访问"
  HwId = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0 + RKG_VID_VENC_CORE_ID));
  if (RkgVidVencChainHwIdOk(HwId, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC0, "venc power-on chain read", &Chk);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_VENC_UP_STAGE_READ;
    goto Unwind;
  }
  // 5：屏蔽编码核的全部中断、清中断使能、清全部中断（三笔，写前 D 行由 vidVencSeqWr 写）
  if (RkgVidVencSeqChainPre(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("venc power-on chain int-clear", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_VENC_UP_STAGE_PRE;
    goto Unwind;
  }
  // 6：清中断与清状态（0x028 ← 0xFFFFFFFF、0x02C ← 0）。上电时不做软复位：厂商只在出错之后的复位里做；刚上电、
  //    没有作业的编码核不会完成安全清除，轮询它只会让上电链失败（video_venc_calc.h 的 RkgVidVencSeqClr）
  if (RkgVidVencSeqChainClr(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("venc power-on chain status-clear", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_VENC_UP_STAGE_CLR;
    goto Unwind;
  }
  // 7：两组的 IOMMU 打开分页，指向设备级空页目录（与 vdec0 共用的那一张，没有分配过时按同一入口分配）。打开
  //    分页的第 6 子步把 INT_MASK 写 0：置"编码在运行"之前两组的屏蔽一直是 0
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: venc power-on chain: the device level empty page directory is not available 0x%08x; the two "
           "iommu groups are not opened and the encoder is turned off again", St);
    Stage = RKG_VID_VENC_UP_STAGE_MMU;
    goto Unwind;
  }
  MmuCode = RkgVidMmuOnRunBank(&RkgVidSeqCb, &Ctx, &RkgVidVencMmuBank, Dte, &MmuRun);
  if (MmuCode != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("venc-iommu-on", MmuRun.Group, &MmuRun.Seq);
    if (MmuCode == RKG_VID_MMU_BROKEN) {           // 已打开的一组也关不掉：电源与分页的状态都不明
      RkgVidSeqLogFailGroup("venc-iommu-off", MmuRun.RollGroup, &MmuRun.Roll);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
    }
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_VENC_UP_STAGE_MMU;
    goto Unwind;
  }
  // 8：读两组的 STATUS、DTE_ADDR（0x000 用第 4 步的读数，不再读一次），写一行 I。读数只进日志：编码核的上电链已在
  //    开发板上通过（docs/video/platform/power-clock/testing.md），两组 STATUS 与 DTE_ADDR 不作判据（与探测模式 1 同一理由）
  vidVencReadRegs(Dev, 0u, Vals);
  Vals[RKG_VID_VENC_PROBE_READ_HWID] = HwId;
  GpuLog('I', "video: venc power-on chain done: hwid 0x%08x, group 0 status 0x%08x dte 0x%08x, group 1 status "
         "0x%08x dte 0x%08x", Vals[RKG_VID_VENC_PROBE_READ_HWID], Vals[RKG_VID_VENC_PROBE_READ_ST0],
         Vals[RKG_VID_VENC_PROBE_READ_DTE0], Vals[RKG_VID_VENC_PROBE_READ_ST1], Vals[RKG_VID_VENC_PROBE_READ_DTE1]);
  // 9：置"编码在运行"（编码单元的 Running，经同步例程置：在途的 ISR 读完之后才改），再记电源状态 EncOn。
  //    置标志之前 0x020 为 0（第 5 步写过）、两组 INT_MASK 为 0（第 7 步的打开分页写过）：这期间到来的中断没有
  //    认领者，靠屏蔽为 0 保证它不会到来
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, TRUE);
  Dev->Vid->EncOn = TRUE;
  // 引擎 2 的超时定时器、它的 DPC 与复位工作项在这里建立（vid_reset.c 的 RkgVidRstInit）：编码与 vdec0 互不依赖，只开编码
  //   时同样要有 2 秒超时与单元复位。必须在"在运行"之后：工作项与 DPC 只在标志为真时动硬件
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VENC0);
  // 10：两组的 INT_MASK ← 3（页错误与总线错两位）。标志已置，中断到来时 ISR 一定认领
  if (RkgVidVencSeqChainIrqOn(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFailGroup("venc power-on chain irq-mask-on", (Fail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u, &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_VENC_UP_STAGE_IRQ;
    goto Unwind;
  }
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].UpCount++;
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].CheckRefused = 0u;   // 判定拒绝与读数无效共用的原因段在这里结束
  return;

Unwind:
  // 失败只关编码，顺序固定：两组的屏蔽写回 0（第 10 步失败过时）→ 清"编码在运行" → 关闭两组分页 → 核 0 的下电表
  RkgVidVencUpFailPlan(Stage, &Plan);
  GpuLog('E', "video: venc power-on chain failed at stage %lu (0x%08x): turning the encoder off again (mask off %lu, "
         "close %lu paging group(s), power off %lu)", (ULONG)Stage, St, (ULONG)Plan.MaskOff, (ULONG)Plan.Groups,
         (ULONG)Plan.PowerOff);
  MaskFail = 0u;
  if (Plan.MaskOff != 0u) {
    if (RkgVidVencSeqChainIrqOff(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFailGroup("venc power-on chain irq-mask-off", (Fail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u,
                             &Fail);
      MaskFail = 1u;                     // 屏蔽可能仍是 3：标志留到关闭分页之后（那一步的第 3 子步再写一次 0）
    }
  }
  // 清"编码在运行"：经同步例程清（在途的 ISR 已经读完并返回）。位置在两组屏蔽写回 0 之后、关闭分页之前：屏蔽
  //    之前的最后一路中断仍由标志为真的 ISR 认领并清源，先清标志会把它丢掉。写 0 失败时推到关闭分页之后（与
  //    vdec0 的下电链同一规则）。之后清电源状态，本次的失败不再重入
  if (MaskFail == 0u) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);
  }
  Dev->Vid->EncOn = FALSE;
  if (Plan.Groups != 0u) {
    if (RkgVidMmuOffRunBank(&RkgVidSeqCb, &Ctx, &RkgVidVencMmuBank, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("venc power-on chain iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: venc power-on chain unwind: closing %lu paging group(s) failed; the encoder stays broken",
             (ULONG)Plan.Groups);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
      return;                            // 标志保留：屏蔽不明而单元仍带电，ISR 继续认领这三路中断
    }
  }
  if (MaskFail != 0u) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);   // 关闭分页的第 3 子步已把两组屏蔽写回 0，到这里才清标志
  }
  if (Plan.PowerOff != 0u) {
    // 失效（打开分页失败且关不掉已打开的一组）时同样执行下电表：电源状态已经不明，下电表只写 PMU 与 CRU。失败时入口
    //   写失败行并标失效
    if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VENC0, RKG_VID_PWR_EVEN_BROKEN, &Fail))) {
      GpuLog('E', "video: venc power-on chain unwind: the power-off sequence failed; the encoder stays broken");
    }
  }
}

// 核 0 的下电表执行之前的一道判定（video_venc_calc.h 的 RkgVidVencCanPowerOff0）：重读快照，核 1 已断电时返回 TRUE；
//   核 1 仍带电（它的下电链没有走完）时返回 FALSE 并写一行 E，写出判定项、寄存器与读数（同一原因只写第一次，记在核 0
//   的判定拒绝段）。核 1 的父域与父时钟都在核 0 一侧，给核 0 断电会让仍带电的核 1 失去时钟，ISR 读它的窗口会挂总线
static BOOLEAN
vidVencCore1Off (PGPU_DEVICE Dev)
{
  RKG_VID_USNAP Snap;
  RKG_VID_CHK   Chk;
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VENC0];

  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC0, &Snap);
  if (RkgVidVencCanPowerOff0(&Snap.Venc, &Chk) != 0u) {
    return TRUE;
  }
  S->CheckRefused++;
  if (RkgVidChkLogAgain(&S->CheckLast, S->CheckRefused, &Chk) != 0u) {
    S->CheckLast = Chk;
    GpuLog('E', "video: venc power-off chain: core 0 is not powered off because encoder core 1 is still powered (item %lu "
           "pmu 0x%03x = 0x%08x; core 1 running %u, state %lu); core 0 stays powered and broken until the device restarts",
           (ULONG)Chk.Item, Chk.Off, Chk.Val, (ULONG)Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running,
           Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State);
  }
  return FALSE;
}

// 下电链：停止设备、D3、启动设备的失败撤销与关机的调用点（RkgVidLifeDown 在 vdec0 与 AV1 的下电链之前调本函数）。
//   顺序固定：两组的 INT_MASK ← 0 → 0x020 ← 0 → 0x024 ← 0x3FF → 清引擎 2 的队列（清掉了已经启动的队首或引擎 2 还有
//   扣留时先复位编码核，复位之后重写这四笔屏蔽，vid_reset.c 的 RkgVidEngPowerDownStop）→ 清"编码在运行" → 两组关闭分页 →
//   还引擎 2 的扣留 → 核 1 已断电的判定 → 核 0 的下电表。复位失败时不关分页、不下电；核 1 仍带电（它的下电链没有
//   走完）时核 0 不下电、标为失效。反过来的结果有两个：屏蔽之前的最后一路中断落在"没有运行"的状态里被丢掉；分页在中断
//   还能到来时就被关闭。前几步的屏蔽写失败时把清标志推到关闭分页之后（那一支的关闭分页会再写一次 0），在此之前
//   标志仍为真、ISR 继续认领并清源。失败只把编码标为失效，vdec0 与 AV1 的下电链仍然执行；EncOn 为假时一笔
//   寄存器都不写，多个调用点重复调用是安全的
VOID
RkgVidVencLifeDown (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_CTX Ctx;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  MmuRun;
  uint32_t         Vals[RKG_VID_VENC_PROBE_READ_COUNT];
  BOOLEAN          KeepRun = FALSE;

  // 先停引擎 2 的超时定时器与复位工作项（vid_reset.c 的 RkgVidRstDone）：之后不再有新的超时，也不会有一个工作项在单元已经
  //   断电之后才开始复位。在 EncOn 的判断之前：上一次上电链失败时留下的那一套同样要停
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VENC0);
  if (Dev->Vid->EncOn == FALSE) {
    return;                                        // 编码没有上电（或已经下电）：一笔寄存器都不写
  }

  if (Dev->Vid->HaveVenc0 == FALSE || Dev->Vid->HaveVenc0Mmu == FALSE) {
    // 两块窗口已经解映射：读表、屏蔽与关闭分页都要访问窗口，此时一笔都不写，只清电源状态，写一行原因。清掉
    //   EncOn 之后本次加载期间不会再进这个分支（上电链要求两块窗口已映射），所以这一行至多写一次。标志也在这里
    //   清掉：窗口访问不了就不该再认领这三路中断（与 vdec0 下电链的窗口分支同一条规则），ISR 另判窗口为空
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);
    Dev->Vid->EncOn = FALSE;
    GpuLog('W', "video: venc power-off chain skipped: the core 0 window or its iommu group window is not mapped "
           "(encoder %p, iommu %p); the encoder is left as it is and its power state is checked by the next power-on "
           "check", (void *)Dev->Vid->Venc0, (void *)Dev->Vid->Venc0Mmu);
    return;
  }
  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State == RKG_VID_ST_BROKEN) {
    // 已失效（复位或上一次序列失败）：单元的状态不能信，不再读写编码窗口与它的 IOMMU 组窗口。清引擎 2 的队列（作业
    //   已经没有可能完成），再按"编码在运行"决定能不能断电：标志为假（失效的复位入口与上电链回退都保证此时两组屏蔽
    //   为 0，整卡复位判死之前 RkgVidVencQuiesce 也先屏蔽、后清标志）时只执行核 0 的下电表（PMU 与 CRU）；标志为真
    //   （屏蔽没有写进去，ISR 仍在认领并清源）时整条不执行——断电
    //   之后 ISR 读窗口会挂总线。两种情形各写一行原因
    Dev->Vid->EncOn = FALSE;
    vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC0, 0u, 0u);
    RtlZeroMemory(&Fail, sizeof(Fail));
    (VOID)RkgVidJobPurgeOne(Dev, (ULONG)RKG_VID_ENGINE_VENC0, "venc power off (the encoder is broken)");
    if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running != FALSE) {
      GpuLog('W', "video: venc power-off chain skipped: the encoder is broken (EncState=%lu) and its running flag is "
             "still set (the interrupt masks could not be written); it stays powered so the isr can keep clearing "
             "its interrupts; the encoder window is not accessed", Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State);
      return;
    }
    if (!vidVencCore1Off(Dev)) {
      return;                                      // 核 1 仍带电：核 0 不断电（原因行已写，核 0 本来就是失效）
    }
    GpuLog('W', "video: venc power-off chain: the encoder is broken (EncState=%lu): only the core 0 power-off table "
           "(pmu and cru) runs; the encoder window and its iommu groups are not accessed",
           Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State);
    (VOID)RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VENC0, RKG_VID_PWR_EVEN_BROKEN, &Fail);   // 失败行由入口写
    return;
  }
  // 电源状态先清：之后的失败不再重入。注意这里清的是 EncOn（"下电链要不要先关编码"），不是"编码在运行"标志：

  //   标志在第 5 步、两组屏蔽写回 0 之后才清，不随 EncOn 提前清（提前清会丢掉屏蔽之前的最后一路中断）
  Dev->Vid->EncOn = FALSE;
  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC0, 0u, 0u);
  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  // 1～3：两组的 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF。写失败仍继续：关闭分页的第 3 子步会再写一次 0，
  //    之后的失败由关闭分页与下电表各自的行写出。四笔里可能有一笔没写进去：标志留到关闭分页之后
  if (RkgVidVencSeqChainDown(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFailGroup("venc power-off chain irq-mask-off", (Fail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u,
                           &Fail);
    KeepRun = TRUE;
  }
  // 关闭分页之前读一次：I 行要的读数（关闭分页的第 4 子步把两组的 DTE_ADDR 写回 0）
  vidVencReadRegs(Dev, 0u, Vals);
  // 4：清引擎 2 的队列（RkgVidEngPowerDownStop，五个单元的下电链同一段）。位置在这四笔屏蔽写回 0 之后、清"编码在
  //    运行"之前：屏蔽之前的最后一路中断仍由标志为真的 ISR 认领并清源。被中止的作业按失败上报完成；清队列等"正在
  //    写寄存器的那一次启动"写完（与 vdec0 的下电链同一条规则）。清掉的若是已经启动的队首（或引擎 2 还有扣留），
  //    单元可能还在执行它：先复位编码核。复位入口进入时标志为真，成功后把两组 INT_MASK 写回 3，因此复位过之后重写
  //    一次第 1～3 步的四笔屏蔽。复位失败时单元可能仍在访存：分页不关、不下电
  switch (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_VENC0, "venc power off")) {
  case RKG_VID_DOWN_FAIL:
    // 原因行已写。复位入口的"能否访问编码核 0"判定拒绝时一笔不写、不标失效：编码仍带电、分页仍开、标志仍为真，
    //   EncOn 却已清掉。在这里补标失效，下电完成的回答随之为否（标志为真时 ISR 继续认领并清源）
    if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
    }
    return;
  case RKG_VID_DOWN_RESET:
    if (RkgVidVencSeqChainDown(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFailGroup("venc power-off chain irq-mask-off", (Fail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u,
                             &Fail);
      KeepRun = TRUE;
    }
    break;
  default:
    break;
  }
  // 5：清"编码在运行"（经同步例程，在两组关闭分页之前）。第 1～3 步已把两组 INT_MASK 写回 0、0x020 写 0、0x024
  //    写 0x3FF：屏蔽之前的最后一路中断由标志为真的 ISR 认领并清源，到这里才清标志；不随进入时的 EncOn 提前清。
  //    屏蔽写 0 失败（KeepRun）时推到关闭分页之后，那一支的标志由第 6 步之后清
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);
  }
  // 6：两组关闭分页（先组 1、后组 0，各 5 个子步）
  if (RkgVidMmuOffRunBank(&RkgVidSeqCb, &Ctx, &RkgVidVencMmuBank, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("venc-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: venc power-off chain step 6 (close the two paging groups) failed; the encoder stays powered "
           "and broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
    return;                                        // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);   // 关闭分页的第 3 子步已把两组屏蔽写回 0，到这里才清标志
  }
  // 两组分页已关：编码核不会再按扣住的第 2 版影子访存，还引擎 2 的扣留（与 vdec0、vdec1、编码核 1 共用的那一份由
  //   最后停下的引擎还）
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VENC0);
  // 7：核 0 的下电表（3 个设计步 6 个子步）。核 1 仍带电时不执行：核 0 标为失效（电源留着，设备重新启动之前不再上电），
  //    下电完成的回答随之为否
  if (!vidVencCore1Off(Dev)) {
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
    return;
  }
  if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VENC0, 0u, &Fail))) {
    GpuLog('E', "video: venc power-off chain step 7 (power off) failed; the encoder stays broken until the device "
           "restarts");                                // 失败行与标失效由入口做
    return;
  }
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].DownCount++;
  GpuLog('I', "video: venc power-off chain done: hwid 0x%08x, group 0 status 0x%08x dte 0x%08x, group 1 status "
         "0x%08x dte 0x%08x (chains up %lu, down %lu)", Vals[RKG_VID_VENC_PROBE_READ_HWID],
         Vals[RKG_VID_VENC_PROBE_READ_ST0], Vals[RKG_VID_VENC_PROBE_READ_DTE0], Vals[RKG_VID_VENC_PROBE_READ_ST1],
         Vals[RKG_VID_VENC_PROBE_READ_DTE1], Dev->Vid->Unit[RKG_VID_UNIT_VENC0].UpCount,
         Dev->Vid->Unit[RKG_VID_UNIT_VENC0].DownCount);
}

// 单元描述里的两条链（运行时的编码节点上电与下电）：调用整条链并按单元的实际状态回答。上电完成 = 对应的 On 标志为
//   真（核 0 是 EncOn，核 1 是 Enc1On）；下电完成 = On 为假且单元没有标为失效
static BOOLEAN
vidVencChainUp (PGPU_DEVICE Dev)
{
  RkgVidVencLifeUp(Dev);
  return (Dev->Vid->EncOn != FALSE) ? TRUE : FALSE;
}

static BOOLEAN
vidVencChainDown (PGPU_DEVICE Dev)
{
  RkgVidVencLifeDown(Dev);
  return ((Dev->Vid->EncOn == FALSE) && (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;
}

// ---- 编码核 1 的上电链与下电链（VID-PLAT-PWR-EN 的编码一节；调用点在 video_hw.c） -----------------------------------
// 核 1 的链在编码核 0 的链之后（同一编码节点按需上电时）执行，下电在核 0 的链之前：核 1 的两根链接门控挂在核 0 的
//   hclk、aclk 下，PD_VENC1 在 PD_VENC0 下。两处都在 PASSIVE_LEVEL、持 CtlLock。核 1 的失败只标核 1 自己（编码核 1
//   单元的 State），核 0、vdec0、AV1 与 GPU 不受影响，设备启动与回到 D0 不因此失败。

// 编码核 1 的引擎号（vid_ids.h 的 RKG_VID_ENGINE_VENC1，引擎描述与主引擎表在 vdec.c）。它是 RKG_VID_ENGINE_COUNT
//   之内的引擎，因此链里的 RkgVidRstInit 与 RkgVidRstDone 真正建立并停掉核 1 的计时器、DPC 与复位工作项；提交入口
//   不需要第二引擎的懒建（vidRstEnsure 见到 VidRstInit 非 0 直接返回）。防御保留这个兜底：号若被移到计数之外，
//   两处调用什么都不做，链本身照样能走
#ifndef RKG_VID_ENGINE_VENC1
#define RKG_VID_ENGINE_VENC1 RKG_VID_ENGINE_COUNT
#endif

// 前置条件不满足：整条不执行，计数并按原因写一行 W（同一原因只在第一次写）。第 0 项是核 0 的链没有完成——核 1 的
//   上电表以核 0 已上电为前提（RkgVidVencCanPowerOn1 的第 5 项），核 0 不在时执行只会失败
static VOID
vidVenc1SkipLog (PGPU_DEVICE Dev, uint32_t Why)
{
  Dev->Vid->Enc1SkipCount[Why]++;
  if (Dev->Vid->Enc1SkipShown[Why] != 0u) {
    return;
  }
  Dev->Vid->Enc1SkipShown[Why] = 1u;
  if (Why == RKG_VID_VENC1_SKIP_CORE0) {
    GpuLog('W', "video: venc1 power-on chain skipped: encoder core 0 is not powered (EncOn=0, Parameters\\VideoEnc=%lu); "
           "the encoder core 1 stays off", Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Enable);
  } else if (Why == RKG_VID_VENC1_SKIP_WIN) {
    GpuLog('W', "video: venc1 power-on chain skipped: the core 1 window or its iommu group window is not mapped "
           "(encoder %p, iommu %p); the encoder core 1 is not powered on", (void *)Dev->Vid->Venc1,
           (void *)Dev->Vid->Venc1Mmu);
  } else if (Why == RKG_VID_VENC1_SKIP_BROKEN) {
    GpuLog('W', "video: venc1 power-on chain skipped: state is broken since the last failed sequence (Enc1State=%lu)",
           Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State);
  } else {
    GpuLog('W', "video: venc1 power-on chain skipped: encoder core 1 is already running (Enc1On=1, "
           "Parameters\\VideoEnc1=%lu)", Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Enable);
  }
}

// 上电链。返回 VOID：失败只关核 1，启动设备与回到 D0 照样成功。步骤见 docs\video\encode\kernel\design.md 的
//   "编码核 1 的上电链"：能否上电 → 核 1 的上电表 → 能否访问 → 读 0x000 → 复位入口（软复位、CRU 复位、读 ID 与
//   两组打开分页）→ 读两组的 STATUS 写一行 I → 置"编码核 1 在运行" → 两组 INT_MASK ← 3
VOID
RkgVidVenc1LifeUp (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST       *S = &Dev->Vid->Unit[RKG_VID_UNIT_VENC1];
  RKG_VID_SEQ_CTX       Ctx;
  RKG_VID_USNAP         Snap;
  RKG_VID_CHK           Chk;
  RKG_VID_SEQ_FAIL      Fail;
  RKG_VID_SEQ_FAIL      Roll;
  RKG_VID_MMU_RUN       MmuRun;
  RKG_VID_VENC_UP_FAIL  Plan;
  uint32_t              Vals[RKG_VID_VENC_PROBE_READ_COUNT];
  uint32_t              Skip;
  uint32_t              HwId;
  uint32_t              Stage;
  uint32_t              MaskFail;
  NTSTATUS              St;

  if (S->Enable == 0u) {
    return;                                        // 开关为 0（显式关闭）：不为核 1 上电，一句日志都不记（值不存在时按缺省 1）
  }
  Skip = RkgVidVenc1ChainSkip((Dev->Vid->EncOn != FALSE) ? 1u : 0u,
                              (Dev->Vid->HaveVenc1 != FALSE && Dev->Vid->HaveVenc1Mmu != FALSE) ? 1u : 0u,
                              (S->State == RKG_VID_ST_BROKEN) ? 1u : 0u,
                              (S->Running != FALSE) ? 1u : 0u);
  if (Skip != RKG_VID_VENC1_SKIP_NONE) {
    vidVenc1SkipLog(Dev, Skip);                   // 已在运行（重复的 D0）也走这里：一行 W、一次计数，与核 0 的链同一口径
    return;
  }

  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC1, 1u, 0u);
  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&Roll, sizeof(Roll));
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  RtlZeroMemory(&Snap, sizeof(Snap));
  RtlZeroMemory(&Chk, sizeof(Chk));
  Stage = RKG_VID_VENC1_UP_STAGE_NONE;
  St = STATUS_SUCCESS;

  // 1、2：能否为编码核 1 上电与核 1 的上电表（RkgVidUnitPowerOn 经 RkgVidUnitDescVenc1 调核 1 的两张表）。判定拒绝时
  //    一笔寄存器都不写；上电表失败的入口已按已执行的子步回退到核 1 断电
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VENC1, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (St == STATUS_DEVICE_NOT_READY) ? RKG_VID_VENC1_UP_STAGE_PWRCHK : RKG_VID_VENC1_UP_STAGE_PWRSEQ;
    goto Unwind;
  }
  // 3：重读快照做"能否访问编码核 1"判定。不通过时不读写核 1 与它的 IOMMU 组窗口一个寄存器
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC1, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VENC1, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = RKG_VID_VENC1_UP_STAGE_ACCCHK;
    goto Unwind;
  }
  // 4：读核 1 的 0x000，核对不为 0 与 0xFFFFFFFF。这是第一笔读核 1 的寄存器，之前已经做过"能否访问"
  RkgVidPersistForSeq(Dev);
  HwId = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1 + RKG_VID_VENC_CORE_ID));
  if (RkgVidVencChainHwIdOk(HwId, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC1, "venc1 power-on chain read", &Chk);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_VENC1_UP_STAGE_READ;
    goto Unwind;
  }
  // 5：复位入口（软复位、等不到 0x02C 的 bit2 时 CRU 复位、读 0x000 再核对、两组打开分页且 INT_MASK 写 0）。核 1
  //    刚上电、没有作业，安全清除不会完成（与核 0 的开发板实测同一现象），这一趟因此总会走核 1 的 CRU 复位；
  //    复位入口失败时自己关闭它打开的组并标核 1 失效
  RtlZeroMemory(&Fail, sizeof(Fail));
  St = RkgVidVenc1Reset(Dev, &Fail, NULL);
  if (!NT_SUCCESS(St)) {
    Stage = RKG_VID_VENC1_UP_STAGE_RESET;
    goto Unwind;
  }
  // 6：读两组的 STATUS、DTE_ADDR（0x000 用第 4 步的读数），写一行 I。读数只进日志：核 1 的链路与核 0 相同，两组
  //    读数没有可用的期望值（与核 0 的链对这两个读数不判同一理由）
  vidVencReadRegs(Dev, 1u, Vals);
  Vals[RKG_VID_VENC_PROBE_READ_HWID] = HwId;
  GpuLog('I', "video: venc1 power-on chain done: hwid 0x%08x, group 0 status 0x%08x dte 0x%08x, group 1 status "
         "0x%08x dte 0x%08x", Vals[RKG_VID_VENC_PROBE_READ_HWID], Vals[RKG_VID_VENC_PROBE_READ_ST0],
         Vals[RKG_VID_VENC_PROBE_READ_DTE0], Vals[RKG_VID_VENC_PROBE_READ_ST1], Vals[RKG_VID_VENC_PROBE_READ_DTE1]);
  // 7：置"编码核 1 在运行"（经同步例程置），再记电源状态 Enc1On。置标志之前两组 INT_MASK 为 0（复位入口打开
  //    分页的第 6 子步写过）：这期间到来的中断没有认领者，靠屏蔽为 0 保证它不会到来
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, TRUE);
  Dev->Vid->Enc1On = TRUE;
  // 核 1 的超时定时器、DPC 与复位工作项在这里建立：RKG_VID_ENGINE_VENC1 在引擎数之内，两个入口按引擎 4 建立/停掉。
  //   必须在"在运行"之后：工作项与 DPC 只在标志为真时动硬件
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VENC1);
  // 8：两组的 INT_MASK ← 3（页错误与总线错两位）。标志已置，中断到来时 ISR 一定认领
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVencSeqChainIrqOn(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFailGroup("venc1 power-on chain irq-mask-on", (Fail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u, &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_VENC1_UP_STAGE_IRQ;
    goto Unwind;
  }
  S->UpCount++;
  S->CheckRefused = 0u;                            // 判定拒绝与读数无效共用的原因段在这里结束
  return;

Unwind:
  // 失败只关核 1，顺序固定：两组的屏蔽写回 0（第 8 步失败过时）→ 清"编码核 1 在运行" → 关闭两组分页 → 核 1 的下电表。
  //   第 5 段（复位入口）失败时它已关闭自己打开的组，Plan 的 Groups 为 0
  RkgVidVenc1UpFailPlan(Stage, &Plan);
  GpuLog('E', "video: venc1 power-on chain failed at stage %lu (0x%08x): turning encoder core 1 off again (mask off %lu, "
         "close %lu paging group(s), power off %lu)", (ULONG)Stage, St, (ULONG)Plan.MaskOff, (ULONG)Plan.Groups,
         (ULONG)Plan.PowerOff);
  MaskFail = 0u;
  if (Plan.MaskOff != 0u) {
    if (RkgVidVencSeqChainIrqOff(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFailGroup("venc1 power-on chain irq-mask-off", (Fail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u,
                             &Fail);
      MaskFail = 1u;                               // 屏蔽可能仍是 3：标志留到关闭分页之后（那一步的第 3 子步再写一次 0）
    }
  }
  if (MaskFail == 0u) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, FALSE);
  }
  Dev->Vid->Enc1On = FALSE;
  if (Plan.Groups != 0u) {
    if (RkgVidMmuOffRunBank(&RkgVidSeqCb, &Ctx, &RkgVidVencMmuBank, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("venc1 power-on chain iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: venc1 power-on chain unwind: closing %lu paging group(s) failed; encoder core 1 stays broken",
             (ULONG)Plan.Groups);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC1);
      return;                                      // 标志保留：屏蔽不明而单元仍带电，ISR 继续认领这三路中断
    }
  }
  if (MaskFail != 0u) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, FALSE);   // 关闭分页的第 3 子步已把两组屏蔽写回 0，到这里才清标志
  }
  if (Plan.PowerOff != 0u) {
    if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VENC1, RKG_VID_PWR_EVEN_BROKEN, &Fail))) {
      GpuLog('E', "video: venc1 power-on chain unwind: the power-off sequence failed; encoder core 1 stays broken");
    }
  }
}

// 下电链：在 RkgVidVencLifeDown 之前调用（核 1 的两根链接门控挂在核 0 的时钟下）。顺序固定：两组的 INT_MASK ← 0 →
//   0x020 ← 0 → 0x024 ← 0x3FF → 清引擎 4 的队列（清掉了已经启动的队首或引擎 4 还有扣留时先复位核 1，复位之后重写
//   这四笔屏蔽，vid_reset.c 的 RkgVidEngPowerDownStop）→ 清"编码核 1 在运行" → 两组关闭分页 → 还引擎 4 的扣留 → 核 1 的
//   下电表。次序与编码核 0 相同：两个核是同一个 IP，复位入口是同一份约定（进入时标志为真，成功之后把两组 INT_MASK
//   写回 3）。失败只把核 1 标为失效，核 0 的下电链仍然执行，但核 1 仍带电时核 0 的下电表不执行（核 0 的下电链在
//   下电表之前重读快照判定）；Enc1On 为假时一笔寄存器都不写，多个调用点重复调用是安全的
VOID
RkgVidVenc1LifeDown (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VENC1];
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  MmuRun;
  RKG_VID_SEQ_FAIL MaskFail;
  BOOLEAN          KeepRun = FALSE;

  // 先停核 1 的超时定时器与复位工作项（接入引擎之后生效）：之后不再有新的超时，也不会有一个工作项在单元已经
  //   断电之后才开始复位。在 Enc1On 的判断之前：上一次上电链失败时留下的那一套同样要停
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VENC1);
  if (Dev->Vid->Enc1On == FALSE) {
    return;                                        // 核 1 没有上电（或已经下电）：一笔寄存器都不写
  }
  if (Dev->Vid->HaveVenc1 == FALSE || Dev->Vid->HaveVenc1Mmu == FALSE ||
      Dev->Vid->Venc1 == NULL || Dev->Vid->Venc1Mmu == NULL) {
    // 两块窗口已经解映射：读表、屏蔽与关闭分页都要访问窗口，此时一笔都不写，只清电源状态与标志，写一行原因。
    //   清掉 Enc1On 之后本次加载期间不会再进这个分支
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, FALSE);
    Dev->Vid->Enc1On = FALSE;
    GpuLog('W', "video: venc1 power-off chain skipped: the core 1 window or its iommu group window is not mapped "
           "(encoder %p, iommu %p); encoder core 1 is left as it is and its power state is checked by the next "
           "power-on check", (void *)Dev->Vid->Venc1, (void *)Dev->Vid->Venc1Mmu);
    return;
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    // 已失效（复位或上一次序列失败）：单元的状态不能信，不再读写核 1 的窗口。清掉电源状态之后按"在运行"决定
    //   能不能断电：标志为假时只执行核 1 的下电表（PMU 与 CRU）；标志为真（屏蔽没有写进去，ISR 仍在认领并清源）时
    //   整条不执行——断电之后 ISR 读窗口会挂总线。两种情形各写一行原因
    Dev->Vid->Enc1On = FALSE;
    vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC1, 1u, 0u);
    RtlZeroMemory(&Fail, sizeof(Fail));
    // 失效的核不会再完成作业：先清引擎 4 的整队（与核 0 的失效分支同一条规则，只清不复位、不还扣留）
    (VOID)RkgVidJobPurgeOne(Dev, (ULONG)RKG_VID_ENGINE_VENC1, "venc1 power off (encoder core 1 is broken)");
    if (S->Running != FALSE) {
      GpuLog('W', "video: venc1 power-off chain skipped: encoder core 1 is broken (Enc1State=%lu) and its running flag "
             "is still set (the interrupt masks could not be written); it stays powered so the isr can keep clearing "
             "its interrupts; the core 1 window is not accessed", S->State);
      return;
    }
    GpuLog('W', "video: venc1 power-off chain: encoder core 1 is broken (Enc1State=%lu): only its power-off table "
           "(pmu and cru) runs; the core 1 window and its iommu groups are not accessed", S->State);
    (VOID)RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VENC1, RKG_VID_PWR_EVEN_BROKEN, &Fail);   // 失败行由入口写
    return;
  }
  // 电源状态先清：之后的失败不再重入。注意这里清的是 Enc1On（"下电链要不要先关核 1"），不是"在运行"标志：
  //   标志在第 5 步、两组屏蔽写回 0 之后才清，不随 Enc1On 提前清（提前清会丢掉屏蔽之前的最后一路中断）
  Dev->Vid->Enc1On = FALSE;
  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC1, 1u, 0u);
  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  // 1～3：两组的 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF。写失败仍继续：关闭分页的第 3 子步会再写一次 0，
  //    之后的失败由关闭分页与下电表各自的行写出。四笔里可能有一笔没写进去：标志留到关闭分页之后
  RtlZeroMemory(&MaskFail, sizeof(MaskFail));
  if (RkgVidVencSeqChainDown(&RkgVidSeqCb, &Ctx, &MaskFail) == 0u) {
    RkgVidSeqLogFailGroup("venc1 power-off chain irq-mask-off", (MaskFail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u,
                           &MaskFail);
    KeepRun = TRUE;
  }
  // 4：清引擎 4 的队列（RkgVidEngPowerDownStop，五个单元的下电链同一段）。位置在这四笔屏蔽写回 0 之后、清"编码核 1
  //    在运行"之前：屏蔽之前的最后一路中断仍由标志为真的 ISR 认领并清源。被中止的作业按失败上报完成；清掉的若是
  //    已经启动的队首（或引擎 4 还有扣留），单元可能还在执行它：先复位核 1。复位入口进入时标志为真，成功之后把两组
  //    INT_MASK 写回 3，因此复位过之后重写一次第 1～3 步的四笔屏蔽。复位失败时单元可能仍在访存：分页不关、不下电
  switch (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_VENC1, "venc1 power off")) {
  case RKG_VID_DOWN_FAIL:
    // 原因行已写。复位入口的"能否访问编码核 1"判定拒绝时一笔不写、不标失效：核 1 仍带电、分页仍开、标志仍为真，
    //   Enc1On 却已清掉。在这里补标失效，下电完成的回答随之为否；核 0 的下电链随后见核 1 仍带电，也不执行核 0 的
    //   下电表
    if (S->State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC1);
    }
    return;
  case RKG_VID_DOWN_RESET:
    if (RkgVidVencSeqChainDown(&RkgVidSeqCb, &Ctx, &MaskFail) == 0u) {
      RkgVidSeqLogFailGroup("venc1 power-off chain irq-mask-off", (MaskFail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u,
                             &MaskFail);
      KeepRun = TRUE;
    }
    break;
  default:
    break;
  }
  // 5：清"编码核 1 在运行"（经同步例程，在两组关闭分页之前）。第 1～3 步已把两组 INT_MASK 写回 0、0x020 写 0、
  //    0x024 写 0x3FF：屏蔽之前的最后一路中断由标志为真的 ISR 认领并清源，到这里才清标志。屏蔽写 0 失败（KeepRun）
  //    时推到关闭分页之后，那一支的标志由第 6 步之后清
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, FALSE);
  }
  // 6：两组关闭分页（先组 1、后组 0，各 5 个子步）
  if (RkgVidMmuOffRunBank(&RkgVidSeqCb, &Ctx, &RkgVidVencMmuBank, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("venc1-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: venc1 power-off chain step 6 (close the two paging groups) failed; encoder core 1 stays "
           "powered and broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC1);
    return;                                        // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, FALSE);   // 关闭分页的第 3 子步已把两组屏蔽写回 0，到这里才清标志
  }
  // 两组分页已关：核 1 不会再按扣住的第 2 版影子访存。同一份影子还被别的引擎拿着时只撤掉本项，由最后停下的引擎还
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VENC1);
  // 7：核 1 的下电表（3 个设计步 6 个子步）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VENC1, 0u, &Fail))) {
    GpuLog('E', "video: venc1 power-off chain step 7 (power off) failed; encoder core 1 stays broken until the device "
           "restarts");                                // 失败行与标失效由入口做
    return;
  }
  S->DownCount++;
  // I 行带中断的各计数：isr 与 dpc 是 ISR 认领与 DPC 处理核 1 三路中断的次数；venc1 的十个数是 0x02C 的 bit0～bit9
  //   各自的次数（IrqVenc1Count，与编码核 0 的 IrqVencCount 同一张解码表 RkgVidVencStBitNo，共 RKG_VID_VENC_ST_COUNT
  //   项）；每组的三个数按页错误读、页错误写、总线错误
  C_ASSERT(RKG_VID_VENC_ST_COUNT == 10u);
  GpuLog('I', "video: venc1 power-off chain done (chains up %lu, down %lu; irq isr %lu dpc %lu; venc1 %lu %lu %lu %lu "
         "%lu %lu %lu %lu %lu %lu; group 0 page %lu write %lu bus %lu; group 1 page %lu write %lu bus %lu)",
         S->UpCount, S->DownCount, Dev->Vid->IrqVenc1IsrCount, Dev->Vid->IrqVenc1DpcCount,
         Dev->Vid->IrqVenc1Count[0], Dev->Vid->IrqVenc1Count[1], Dev->Vid->IrqVenc1Count[2], Dev->Vid->IrqVenc1Count[3],
         Dev->Vid->IrqVenc1Count[4], Dev->Vid->IrqVenc1Count[5], Dev->Vid->IrqVenc1Count[6], Dev->Vid->IrqVenc1Count[7],
         Dev->Vid->IrqVenc1Count[8], Dev->Vid->IrqVenc1Count[9],
         Dev->Vid->IrqVenc1MmuCount[0][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid->IrqVenc1MmuCount[0][RKG_VID_IRQ_KIND_PAGE_WR],
         Dev->Vid->IrqVenc1MmuCount[0][RKG_VID_IRQ_KIND_BUS],
         Dev->Vid->IrqVenc1MmuCount[1][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid->IrqVenc1MmuCount[1][RKG_VID_IRQ_KIND_PAGE_WR],
         Dev->Vid->IrqVenc1MmuCount[1][RKG_VID_IRQ_KIND_BUS]);
}

// 单元描述里的两条链（运行时的编码节点上电与下电，核 1）：上电完成 = Enc1On 为真；下电完成 = Enc1On 为假且核 1 没有
//   标为失效
static BOOLEAN
vidVenc1ChainUp (PGPU_DEVICE Dev)
{
  RkgVidVenc1LifeUp(Dev);
  return (Dev->Vid->Enc1On != FALSE) ? TRUE : FALSE;
}

static BOOLEAN
vidVenc1ChainDown (PGPU_DEVICE Dev)
{
  RkgVidVenc1LifeDown(Dev);
  return ((Dev->Vid->Enc1On == FALSE) && (Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;
}

// ---- 复位入口（VID-PLAT-RST，docs\video\platform\reset\design.md 的编码核复位入口一节）--------------------------------
// 次序：两块窗口与"能否访问编码核 0"判定（不通过时不写任何寄存器）→ 设备级空页目录（分配失败也一笔不写）→
//   两组 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF（下电链的头四笔）→ 进入时"编码在运行"为真则经同步例程清标志
//   （软复位与 CRU 复位之内、两组重新打开分页期间，ISR 都不得读编码核的窗口）→ 软复位（等 0x02C 的 bit2 约 5 µs，
//   等不到不算失败，其余子步照写）→（等不到时）CRU 复位 → 读 0x000 核对、读 0x02C → 两组重新打开分页、读两组
//   STATUS →（进入时标志为真时）经同步例程置回标志、两组 INT_MASK ← 3。复位之后的 0x000、0x02C 与两组 STATUS 写进
//   结果行；安全清除没有完成的原因行只写第一次。
//   失败时编码标为失效（编码单元的 State = RKG_VID_ST_BROKEN）：本次加载期间不再为编码上电（上电链按失效状态跳过），标志
//   保持为假（ISR 不再读编码核的窗口），两组屏蔽保持为 0（头四笔之后的每一个失败出口都是这样）；vdec0 与 AV1 的
//   门控、电源位、分页与标志不受影响，GPU 与显示也不受影响。
//   复位失败不反序下电：对状态不明的单元少写为妙，电源状态由下一次"能否为编码单元上电"的判定核对（与 AV1 的复位
//   同一口径）。调用点：vid_reset.c 的复位体 vidRecoverRun 经引擎 2 的描述调用，单引擎复位、整卡复位与慢复位都经由它。编码没有
//   上电（"编码在运行"为假）时调用者不进来；进来时标志为假则全程不置标志。
//   出参 Fail 与 Chk 填失败点与判定的拒绝项（可为 NULL）。PASSIVE_LEVEL。

// 入口拒绝的两个原因各自只写一行（"能否访问"的拒绝由 RkgVidUnitChkLog 记，同一原因只写一次），之后只计数。
//   计数在 GPU_VIDEO 里（照 AV1 的 AV1 单元的 WinRefused）：每个设备一份，同一个原因只在第一次写行
#define VID_VENC_RST_REF_WIN     0u   // 编码核 0 的两块窗口没有映射齐
#define VID_VENC_RST_REF_BROKEN  1u   // 编码已经是失效状态
#define VID_VENC_RST_REF_COUNT   RKG_VID_ENC_RST_REF_COUNT   // GPU_VIDEO 的 EncRstRefused[] 的长度（video.h）

static VOID
vidVencRstRefuseLog (PGPU_DEVICE Dev, ULONG Why)
{
  Dev->Vid->EncRstRefused[Why]++;
  if (Dev->Vid->EncRstRefused[Why] != 1u) {
    return;
  }
  if (Why == VID_VENC_RST_REF_WIN) {
    GpuLog('W', "video: venc reset refused: the core 0 window or its iommu group window is not mapped "
           "(encoder %p, iommu %p); not a single register is written",
           (void *)Dev->Vid->Venc0, (void *)Dev->Vid->Venc0Mmu);
  } else {
    GpuLog('W', "video: venc reset refused: the encoder is marked broken since an earlier failed sequence "
           "(EncState=%lu); the encoder is not accessed again until the device restarts",
           Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State);
  }
}

// 复位失败的阶段行：失败点按阶段取（软复位与 CRU 复位的表失败、0x000 的核对、分页的关闭或打开），随后写一行说明
//   单元已标失效与 vdec0、AV1 不受影响。原因行带阶段、寄存器组、偏移、期望值与最后读数
static VOID
vidVencRstLogFail (PGPU_DEVICE Dev, const RKG_VID_VENC_RST *R, uint32_t Stage)
{
  switch (Stage) {
  case RKG_VID_VENC_RST_SOFT:
    RkgVidSeqLogFail("venc-soft-reset", &R->Seq);
    break;
  case RKG_VID_VENC_RST_CRU:
    // 安全清除没有完成的原因行已由 vidVencSafeClearLog 写过（只写第一次）；这里写复位线那张表的失败点
    RkgVidSeqLogFail("venc-cru-reset", &R->Seq);
    break;
  case RKG_VID_VENC_RST_READ:
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC0, "venc reset read", &R->Chk);
    break;
  default:
    RkgVidSeqLogFailGroup("venc-iommu-on", R->Mmu.Group, &R->Mmu.Seq);
    if (R->MmuCode == RKG_VID_MMU_BROKEN) {        // 已打开的一组也关不掉：回退的失败点另写一行
      RkgVidSeqLogFailGroup("venc-iommu-off", R->Mmu.RollGroup, &R->Mmu.Roll);
    }
    break;
  }
}

NTSTATUS
RkgVidVencReset (struct _GPU_DEVICE *Dev, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk)
{
  RKG_VID_SEQ_CTX Ctx;
  RKG_VID_USNAP     Snap;
  RKG_VID_VENC_RST Rst;
  RKG_VID_CHK      ChkLoc;
  RKG_VID_SEQ_FAIL FailMask;
  BOOLEAN          WasRunning;
  uint32_t         Dte;
  uint32_t         Res;
  LONG             Miss = vidVencSafeClearMiss;
  NTSTATUS         St;

  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Chk != NULL) {
    RtlZeroMemory(Chk, sizeof(*Chk));
  }
  // 1 窗口：软复位写编码窗口，重新打开分页写它的 IOMMU 组窗口，两块都要映射
  if (Dev->Vid->HaveVenc0 == FALSE || Dev->Vid->HaveVenc0Mmu == FALSE || Dev->Vid->Venc0 == NULL ||
      Dev->Vid->Venc0Mmu == NULL) {
    vidVencRstRefuseLog(Dev, VID_VENC_RST_REF_WIN);
    return STATUS_DEVICE_NOT_READY;
  }
  // 2 已经失效：本次加载期间不再读写编码窗口与它的 IOMMU 组窗口（上电链按失效状态跳过，下电链只执行 PMU 与 CRU 的下电表）
  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State == RKG_VID_ST_BROKEN) {
    vidVencRstRefuseLog(Dev, VID_VENC_RST_REF_BROKEN);
    return STATUS_DEVICE_NOT_READY;
  }
  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC0, 0u, 0u);
  RtlZeroMemory(&ChkLoc, sizeof(ChkLoc));
  // 3 重读快照做"能否访问编码核 0"判定：不通过时一笔寄存器都不写（原因行与上电链、探测共用一个"只记第一次"的段）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC0, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VENC0, "venc reset access", &Snap, &ChkLoc)) {
    if (Chk != NULL) {
      *Chk = ChkLoc;
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 4 设备级空页目录（与 vdec0 共用一张，没有分配过时按同一入口分配）。分配失败是主机的资源问题：一笔寄存器都不写、
  //   标志与状态都不动，编码保持复位之前的分页，下一次复位或上电重试
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: venc reset: the device level empty page directory is not available 0x%08x; the encoder is "
           "left as it is and keeps its paging", St);
    return St;
  }
  // 5 先屏蔽、后清标志（与下电链第 1～5 步同一次序）：两组 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF，之后才经同步
  //   例程清"编码在运行"。反过来时，清标志之后、屏蔽之前到来的电平中断没有认领者。这四笔之后的每一个失败出口，
  //   两组屏蔽都保持为 0（软复位第 1 笔再写 0x024 ← 0x3FF，重新打开分页的第 6 子步再写 INT_MASK ← 0）。四笔里有一笔
  //   没写进去时屏蔽不明：标志保留（ISR 继续认领并清源），编码标为失效，不再往下写
  WasRunning = Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running;
  RtlZeroMemory(&FailMask, sizeof(FailMask));
  if (RkgVidVencSeqChainDown(&RkgVidSeqCb, &Ctx, &FailMask) == 0u) {
    RkgVidSeqLogFailGroup("venc reset irq-mask-off", (FailMask.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u, &FailMask);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
    if (Fail != NULL) {
      *Fail = FailMask;
    }
    GpuLog('E', "video: venc reset failed before the soft reset: the interrupts could not be masked; the encoder is "
           "marked broken until the device restarts (running flag kept at %u); vdec0 and av1 are not affected",
           (ULONG)WasRunning);
    return STATUS_IO_DEVICE_ERROR;
  }
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);   // 经同步例程清：在途的 ISR 读完之后才动寄存器
  }
  GpuLog('I', "video: venc reset start (running %u): soft reset, the cru reset if the safe clear does not complete, "
         "then both iommu groups are reopened on the device level empty directory", (ULONG)WasRunning);
  RkgVidPersistForSeq(Dev);
  // 6 复位的前半段：软复位 →（等不到 bit2 时）CRU 复位 → 读 0x000、0x02C → 两组重新打开分页、读两组 STATUS。
  //   软复位超时不算失败：先写一行原因（只写第一次），再按 CRU 复位之后的判定决定成败
  RtlZeroMemory(&Rst, sizeof(Rst));
  Res = RkgVidVencRstRun(Dte, &RkgVidSeqCb, &Ctx, &Rst);
  if (Rst.Cru != 0u) {
    Miss = vidVencSafeClearLog("reset", 0u, &Rst.Soft);
  }
  if (Res == 0u) {
    vidVencRstLogFail(Dev, &Rst, Rst.Stage);
    if (Fail != NULL) {
      *Fail = (Rst.Stage == RKG_VID_VENC_RST_MMU) ? Rst.Mmu.Seq : Rst.Seq;
      if (Rst.Stage == RKG_VID_VENC_RST_READ) {
        Fail->Step = Rst.Chk.Item;
        Fail->Space = Rst.Chk.Space;
        Fail->Off = Rst.Chk.Off;
        Fail->Last = Rst.Chk.Val;
      }
    }
    if (Chk != NULL && Rst.Stage == RKG_VID_VENC_RST_READ) {
      *Chk = Rst.Chk;
    }
    if (RkgVidVencRstMarksBroken(Rst.Stage) != 0u) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
    }
    GpuLog('E', "video: venc reset failed at stage %lu (cru %lu, hwid 0x%08x, status 0x%08x): the encoder is marked "
           "broken until the device restarts; vdec0 and av1 are not affected", (ULONG)Rst.Stage, (ULONG)Rst.Cru,
           Rst.HwId, Rst.Status);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 7 进入时标志为真：经同步例程置回，随后两组的 INT_MASK ← 3（页错误与总线错两位；打开分页的第 6 子步写的是 0，
  //   置标志之前必须为 0，置好之后才写 3，与上电链第 9、10 步同一次序）。写 3 失败时把屏蔽写回 0、保持标志为假并标
  //   失效：页错误不再上报，单元的状态不明
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, TRUE);
    RtlZeroMemory(&FailMask, sizeof(FailMask));
    if (RkgVidVencSeqChainIrqOn(&RkgVidSeqCb, &Ctx, &FailMask) == 0u) {
      RkgVidSeqLogFailGroup("venc reset irq-mask-on", (FailMask.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u, &FailMask);
      (VOID)RkgVidVencSeqChainIrqOff(&RkgVidSeqCb, &Ctx, &FailMask);
      RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC0);
      if (Fail != NULL) {
        *Fail = FailMask;
      }
      GpuLog('E', "video: venc reset failed at stage %lu: the two iommu groups could not be unmasked again; the "
             "encoder is marked broken until the device restarts", (ULONG)RKG_VID_VENC_RST_IRQ);
      return STATUS_IO_DEVICE_ERROR;
    }
  }
  Dev->Vid->Unit[RKG_VID_UNIT_VENC0].CheckRefused = 0u;   // 判定拒绝与读数无效共用的原因段在这里结束（与上电链同一口径）
  GpuLog('I', "video: venc reset done: hwid 0x%08x, status 0x%08x, group 0 status 0x%08x, group 1 status 0x%08x, cru "
         "%lu (safe clear misses %ld), paging reopened on both groups (dte 0x%08x, running %u)", Rst.HwId, Rst.Status,
         Rst.MmuSt[0], Rst.MmuSt[1], (ULONG)Rst.Cru, Miss, Dte, (ULONG)WasRunning);
  return STATUS_SUCCESS;
}

// 编码核 1 的复位入口：与 RkgVidVencReset 同一次序，换核 1 的窗口、单元、两组 IOMMU 与 SOFTRST_CON(48) 的复位表。
//   调用点是核 1 的上电链（每次上电都执行，软复位等不到安全清除时总走 CRU 复位）与接入后的引擎复位体。失败把核 1
//   标为失效：本次加载期间不再为它上电（上电链按失效状态跳过），标志保持为假（ISR 不再读核 1 的窗口），两组屏蔽
//   保持为 0；编码核 0、vdec0 与 AV1 不受影响。复位失败不反序下电（与核 0 同一条规则，状态由下一次"能否为编码核 1
//   上电"的判定核对）。进入时"编码核 1 在运行"为假则全程不置标志。出参 Fail 与 Chk 可为 NULL。PASSIVE_LEVEL
NTSTATUS
RkgVidVenc1Reset (struct _GPU_DEVICE *Dev, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk)
{
  RKG_VID_SEQ_CTX Ctx;
  RKG_VID_USNAP     Snap;
  RKG_VID_VENC_RST Rst;
  RKG_VID_CHK      ChkLoc;
  RKG_VID_SEQ_FAIL FailMask;
  BOOLEAN          WasRunning;
  uint32_t         Dte;
  uint32_t         Res;
  LONG             Miss = vidVencSafeClearMiss;
  NTSTATUS         St;

  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Chk != NULL) {
    RtlZeroMemory(Chk, sizeof(*Chk));
  }
  // 1 窗口：软复位写核 1 窗口，重新打开分页写它的 IOMMU 组窗口，两块都要映射
  if (Dev->Vid->HaveVenc1 == FALSE || Dev->Vid->HaveVenc1Mmu == FALSE || Dev->Vid->Venc1 == NULL ||
      Dev->Vid->Venc1Mmu == NULL) {
    if (Dev->Vid->Enc1RstRefused[VID_VENC_RST_REF_WIN]++ == 0u) {
      GpuLog('W', "video: venc1 reset refused: the core 1 window or its iommu group window is not mapped (encoder %p, "
             "iommu %p); not a single register is written", (void *)Dev->Vid->Venc1, (void *)Dev->Vid->Venc1Mmu);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 2 已经失效：本次加载期间不再读写核 1 的窗口与它的 IOMMU 组窗口
  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State == RKG_VID_ST_BROKEN) {
    if (Dev->Vid->Enc1RstRefused[VID_VENC_RST_REF_BROKEN]++ == 0u) {
      GpuLog('W', "video: venc1 reset refused: encoder core 1 is marked broken since an earlier failed sequence "
             "(Enc1State=%lu); it is not accessed again until the device restarts",
             Dev->Vid->Unit[RKG_VID_UNIT_VENC1].State);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC1, 1u, 0u);
  RtlZeroMemory(&ChkLoc, sizeof(ChkLoc));
  // 3 重读快照做"能否访问编码核 1"判定：不通过时一笔寄存器都不写
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC1, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VENC1, "venc1 reset access", &Snap, &ChkLoc)) {
    if (Chk != NULL) {
      *Chk = ChkLoc;
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 4 设备级空页目录（与 vdec0、核 0 共用一张）。分配失败是主机的资源问题：一笔寄存器都不写、状态不动
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: venc1 reset: the device level empty page directory is not available 0x%08x; encoder core 1 is "
           "left as it is and keeps its paging", St);
    return St;
  }
  // 5 先屏蔽、后清标志：两组 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF（写核 1 的窗口与组窗口），之后才经同步例程
  //   清"编码核 1 在运行"。四笔之后的每一个失败出口，两组屏蔽都保持为 0
  WasRunning = Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running;
  RtlZeroMemory(&FailMask, sizeof(FailMask));
  if (RkgVidVencSeqChainDown(&RkgVidSeqCb, &Ctx, &FailMask) == 0u) {
    RkgVidSeqLogFailGroup("venc1 reset irq-mask-off", (FailMask.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u, &FailMask);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC1);
    if (Fail != NULL) {
      *Fail = FailMask;
    }
    GpuLog('E', "video: venc1 reset failed before the soft reset: the interrupts could not be masked; encoder core 1 is "
           "marked broken until the device restarts (running flag kept at %u); encoder core 0, vdec0 and av1 are not "
           "affected", (ULONG)WasRunning);
    return STATUS_IO_DEVICE_ERROR;
  }
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, FALSE);   // 经同步例程清：在途的 ISR 读完之后才动寄存器
  }
  GpuLog('I', "video: venc1 reset start (running %u): soft reset, the cru reset if the safe clear does not complete, "
         "then both iommu groups are reopened on the device level empty directory", (ULONG)WasRunning);
  RkgVidPersistForSeq(Dev);
  // 6 复位的前半段：软复位 →（等不到 bit2 时）CRU 复位 → 读 0x000、0x02C → 两组重新打开分页、读两组 STATUS
  RtlZeroMemory(&Rst, sizeof(Rst));
  Res = RkgVidVencRstRunCore(1u, Dte, &RkgVidSeqCb, &Ctx, &Rst);
  if (Rst.Cru != 0u) {
    Miss = vidVencSafeClearLog("reset", 1u, &Rst.Soft);
  }
  if (Res == 0u) {
    switch (Rst.Stage) {
    case RKG_VID_VENC_RST_SOFT:
      RkgVidSeqLogFail("venc1-soft-reset", &Rst.Seq);
      break;
    case RKG_VID_VENC_RST_CRU:
      RkgVidSeqLogFail("venc1-cru-reset", &Rst.Seq);
      break;
    case RKG_VID_VENC_RST_READ:
      RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VENC1, "venc1 reset read", &Rst.Chk);
      break;
    default:
      RkgVidSeqLogFailGroup("venc1-iommu-on", Rst.Mmu.Group, &Rst.Mmu.Seq);
      if (Rst.MmuCode == RKG_VID_MMU_BROKEN) {
        RkgVidSeqLogFailGroup("venc1-iommu-off", Rst.Mmu.RollGroup, &Rst.Mmu.Roll);
      }
      break;
    }
    if (Fail != NULL) {
      *Fail = (Rst.Stage == RKG_VID_VENC_RST_MMU) ? Rst.Mmu.Seq : Rst.Seq;
      if (Rst.Stage == RKG_VID_VENC_RST_READ) {
        Fail->Step = Rst.Chk.Item;
        Fail->Space = Rst.Chk.Space;
        Fail->Off = Rst.Chk.Off;
        Fail->Last = Rst.Chk.Val;
      }
    }
    if (Chk != NULL && Rst.Stage == RKG_VID_VENC_RST_READ) {
      *Chk = Rst.Chk;
    }
    if (RkgVidVencRstMarksBroken(Rst.Stage) != 0u) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC1);
    }
    GpuLog('E', "video: venc1 reset failed at stage %lu (cru %lu, hwid 0x%08x, status 0x%08x): encoder core 1 is marked "
           "broken until the device restarts; encoder core 0, vdec0 and av1 are not affected", (ULONG)Rst.Stage,
           (ULONG)Rst.Cru, Rst.HwId, Rst.Status);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 7 进入时标志为真：经同步例程置回，随后两组的 INT_MASK ← 3（打开分页的第 6 子步写的是 0）。写 3 失败时把屏蔽
  //   写回 0、保持标志为假并标失效
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, TRUE);
    RtlZeroMemory(&FailMask, sizeof(FailMask));
    if (RkgVidVencSeqChainIrqOn(&RkgVidSeqCb, &Ctx, &FailMask) == 0u) {
      RkgVidSeqLogFailGroup("venc1 reset irq-mask-on", (FailMask.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u, &FailMask);
      (VOID)RkgVidVencSeqChainIrqOff(&RkgVidSeqCb, &Ctx, &FailMask);
      RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC1, FALSE);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VENC1);
      if (Fail != NULL) {
        *Fail = FailMask;
      }
      GpuLog('E', "video: venc1 reset failed at stage %lu: the two iommu groups could not be unmasked again; encoder "
             "core 1 is marked broken until the device restarts", (ULONG)RKG_VID_VENC_RST_IRQ);
      return STATUS_IO_DEVICE_ERROR;
    }
  }
  Dev->Vid->Unit[RKG_VID_UNIT_VENC1].CheckRefused = 0u;   // 判定拒绝与读数无效共用的原因段在这里结束
  GpuLog('I', "video: venc1 reset done: hwid 0x%08x, status 0x%08x, group 0 status 0x%08x, group 1 status 0x%08x, cru "
         "%lu (safe clear misses %ld), paging reopened on both groups (dte 0x%08x, running %u)", Rst.HwId, Rst.Status,
         Rst.MmuSt[0], Rst.MmuSt[1], (ULONG)Rst.Cru, Miss, Dte, (ULONG)WasRunning);
  return STATUS_SUCCESS;
}

// 判死之前停住编码的中断（整卡复位失败时 vdec.c 的 vidEngMarkBroken 在标失效之前调用）。标失效之后下电链不再写编码
//   窗口，只在"编码在运行"为假时执行 PMU 与 CRU 的下电表；标志若仍为真，编码在本次加载期间既不下电、ISR 也一直读
//   编码窗口。因此这里按复位入口第 1、3、5 段的次序先屏蔽、后清标志：窗口与"能否访问编码核 0"判定不通过时一笔都不写
//   （原因行与复位入口共用），四笔屏蔽有一笔没写进去时标志保留（屏蔽不明，ISR 继续认领并清源）。
VOID
RkgVidVencQuiesce (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_USNAP     Snap;
  RKG_VID_CHK       Chk;
  RKG_VID_SEQ_FAIL  Fail;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running == FALSE ||
      Dev->Vid->Unit[RKG_VID_UNIT_VENC0].State == RKG_VID_ST_BROKEN) {
    return;                                        // 标志已经为假，或已失效（失效的出口已按自己的规则处理标志）
  }
  if (Dev->Vid->HaveVenc0 == FALSE || Dev->Vid->HaveVenc0Mmu == FALSE || Dev->Vid->Venc0 == NULL ||
      Dev->Vid->Venc0Mmu == NULL) {
    vidVencRstRefuseLog(Dev, VID_VENC_RST_REF_WIN);
    return;
  }
  vidVencCtx(&Ctx, Dev, RKG_VID_UNIT_VENC0, 0u, 0u);
  RtlZeroMemory(&Snap, sizeof(Snap));
  RtlZeroMemory(&Chk, sizeof(Chk));
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VENC0, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VENC0, "venc quiesce access", &Snap, &Chk)) {
    GpuLog('E', "video: venc quiesce before marking the encoder broken: the access check refused it; the interrupt "
           "masks are not written and the running flag stays set");
    return;
  }
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVencSeqChainDown(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFailGroup("venc quiesce irq-mask-off", (Fail.Off >= RKG_VID_VENC_MMU_GROUP1) ? 1u : 0u, &Fail);
    GpuLog('E', "video: venc quiesce before marking the encoder broken: the interrupts could not be masked; the "
           "running flag stays set");
    return;
  }
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);   // 经同步例程清：在途的 ISR 读完之后才返回
  GpuLog('W', "video: venc quiesce before marking the encoder broken: interrupts masked and the running flag cleared; "
         "the power-off chain runs only the core 0 power-off table");
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的编码核一节）----------------------------------
// 编码核 0 的三路电平中断（编码核 SPI 101、它的 IOMMU 组 0/1 SPI 99/100）进 GPU 的同一个 ISR：由 video_hw.c 的
//   RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidVencIsr，排在 AV1 的分支（RkgVidAv1Isr）之后；
//   RkgVidDpcAll 按 RkgVidDpcOrder 经 Dpc 槽调用 RkgVidVencDpc，排在 RkgVidAv1Dpc 之后。ISR 只在
//   "编码在运行"为真时读寄存器：读 0x02C，非 0 时认领，写 0x028 ← 读数清源；bit8（看门狗）置起时写 0x024 ← 0x100
//   （厂商的注释：看门狗触发之后编码核仍在计时，不屏蔽会反复进中断）；再逐组读 INT_STATUS 与页错误的地址、状态，
//   按第 2 版的顺序清源（与 vdec0 同一个函数 RkgVidMmuIsrGroup，基址换成编码组）。编码核 1 的三路在它之后另立同样的
//   分支（本节末尾的 RkgVidVenc1Isr / RkgVidVenc1Dpc，经核 1 的描述调用，在两张次序表里都紧排在核 0 之后），窗口
//   换成核 1 的两块、待处理位换成核 1 自己的。

// ---- 编码作业的结果读回（VID-ENG-JOB；Escape 0xE0A 按用户序号取） ----------------------------------------------------
// 状态段的八个寄存器（docs\video\encode\kernel\reference.md 的读数表）：作业判为完成、失败或超时时由 DPC（或复位之前的
//   同步路径）读一次，连同 0x02C 与判定结果写进该上下文的结果环。偏移取自厂商内核在完成时读的那一组，只读不写。
#define RKG_VID_VENC_RD_BSBYTES   0x4000u   // 本次写出的码流字节数
#define RKG_VID_VENC_RD_BSHIGH    0x4004u   // [7:0] 字节数高 8 位、[31:16] SSE 低 16 位
#define RKG_VID_VENC_RD_SSELOW    0x4008u   // SSE 高 32 位
#define RKG_VID_VENC_RD_QPSUM     0x400Cu   // QP 和
#define RKG_VID_VENC_RD_ENCSTATE  0x4020u   // 编码状态
#define RKG_VID_VENC_RD_BSPTR     0x402Cu   // 码流写指针（bit0 溢出、[30:3] 地址）
#define RKG_VID_VENC_RD_BUSSTAT   0x4030u   // 总线状态
#define RKG_VID_VENC_RD_SLICES    0x4034u   // 片数
#define RKG_VID_VENC_RD_PNUM_P64  0x4100u   // 帧间 64×64 编码单元数（有效位 [16:0]）
#define RKG_VID_VENC_RD_PNUM_P32  0x4104u   // 帧间 32×32（有效位 [18:0]）
#define RKG_VID_VENC_RD_PNUM_P16  0x4108u   // 帧间 16×16（有效位 [20:0]）
#define RKG_VID_VENC_RD_PNUM_P8   0x410Cu   // 帧间 8×8（有效位 [22:0]）
#define RKG_VID_VENC_RD_PNUM_I32  0x4110u   // 帧内 32×32（有效位 [18:0]）
#define RKG_VID_VENC_RD_PNUM_I16  0x4114u   // 帧内 16×16（有效位 [20:0]）
#define RKG_VID_VENC_RD_PNUM_I8   0x4118u   // 帧内 8×8（有效位 [22:0]）
#define RKG_VID_VENC_RD_PNUM_I4   0x411Cu   // 以 4×4 划分的 8×8（有效位 [22:0]）

// 读一次读数表并按 RKGPU_VENC_RAW_* 的次序交给 RkgpuVencResultFill（填法与出参布局在共享头的编码结果段，主机单测同一份）。
//   Win 是执行这个作业的编码核的窗口（核 0 是 Venc0、核 1 是 Venc1），Running 是该核自己的"在运行"标志。Read 为真、
//   Running 为真并且窗口已映射时才读（读的判据与 ISR 同一份：该核的 Running 为假时一笔寄存器都不读）；否则这十七个数
//   为 0、ReadOk = 0。≤ DISPATCH，不等待、不分配、不写日志。
//   读的时机只有两处：作业判定之后的 DPC，与复位之前的同步路径（超时收尾、清队列上报中止的作业）。
static VOID
vidVencResultSnapWin (volatile UCHAR *Win, BOOLEAN Running, uint32_t Fence, uint32_t Verdict, uint32_t Read,
                      const uint32_t *IsrStatus, rkgpu_video_enc_result *Out)
{
  uint32_t Raw[RKGPU_VENC_RAW_COUNT];

  if (Out == NULL) {
    return;
  }
  if ((Read == 0u) || (Running == FALSE) || (Win == NULL)) {
    RkgpuVencResultFill(Out, Fence, Verdict, 0u, NULL);   /* 没有读：单元没有上电、窗口没有映射，或这一项不该读 */
    return;
  }
  /* 判定依据的那一份 0x02C：ISR 认领时已写 0x028 ← 读数清源，DPC 再读得到的是清源之后的值（厂商 rkvenc_finish 同样把
     读回的状态换回 ISR 记下的那一份，mpp_rkvenc2.c）。没有 ISR 读数的两条路（软件超时、清队列）照读寄存器 */
  Raw[RKGPU_VENC_RAW_STATUS]   = (IsrStatus != NULL) ? *IsrStatus :
                                 READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_CORE_STATUS));
  Raw[RKGPU_VENC_RAW_BSBYTES]  = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_BSBYTES));
  Raw[RKGPU_VENC_RAW_BSHIGH]   = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_BSHIGH));
  Raw[RKGPU_VENC_RAW_SSELOW]   = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_SSELOW));
  Raw[RKGPU_VENC_RAW_QPSUM]    = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_QPSUM));
  Raw[RKGPU_VENC_RAW_ENCSTATE] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_ENCSTATE));
  Raw[RKGPU_VENC_RAW_BSPTR]    = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_BSPTR));
  Raw[RKGPU_VENC_RAW_BUSSTAT]  = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_BUSSTAT));
  Raw[RKGPU_VENC_RAW_SLICES]   = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_SLICES));
  Raw[RKGPU_VENC_RAW_PNUM_P64] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_P64));
  Raw[RKGPU_VENC_RAW_PNUM_P32] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_P32));
  Raw[RKGPU_VENC_RAW_PNUM_P16] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_P16));
  Raw[RKGPU_VENC_RAW_PNUM_P8]  = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_P8));
  Raw[RKGPU_VENC_RAW_PNUM_I32] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_I32));
  Raw[RKGPU_VENC_RAW_PNUM_I16] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_I16));
  Raw[RKGPU_VENC_RAW_PNUM_I8]  = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_I8));
  Raw[RKGPU_VENC_RAW_PNUM_I4]  = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_VENC_RD_PNUM_I4));
  RkgpuVencResultFill(Out, Fence, Verdict, 1u, Raw);
}

// 编码核 0 的结果读回（video.h 的声明）：读核 0 的窗口，判据取核 0 的"在运行"标志
VOID
RkgVidVencResultSnap (PGPU_DEVICE Dev, uint32_t Fence, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus,
                      rkgpu_video_enc_result *Out)
{
  vidVencResultSnapWin(Dev->Vid->Venc0, Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running, Fence, Verdict, Read, IsrStatus, Out);
}

// 编码核 1 的结果读回（video_venc_calc.h 的声明）：与核 0 同一份实现，窗口与"在运行"标志换成核 1 的。作业的执行核由
//   video_venc_hw.c 的 vidEngVencResultPut 按节点内引擎序选（RkgVidVencCoreOfOrd），同一用户序号的结果因此取自实际执行它的核
VOID
RkgVidVenc1ResultSnap (struct _GPU_DEVICE *Dev, uint32_t Fence, uint32_t Verdict, uint32_t Read,
                       const uint32_t *IsrStatus, struct rkgpu_video_enc_result *Out)
{
  vidVencResultSnapWin(Dev->Vid->Venc1, Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running, Fence, Verdict, Read, IsrStatus, Out);
}

// ---- 失败作业的同步软复位（引擎描述的 FailSoftReset，video_venc_calc.h 的声明）-------------------------------------------
// 判为失败或硬件超时的作业，在 DPC 里、本引擎的 VidJobLock 内、出队与上报完成之前调用（判定见 video_calc.h 的
//   RkgVidFailSoftRst）。此刻"在执行"仍为 1，别的处理器上的推队列不会启动下一个作业。复位工作项与整卡复位要动这个核
//   的寄存器之前都先清本引擎的队列，清队列要取同一把锁，因此不会与这里交错。下电链（RkgVidVencLifeDown、
//   RkgVidVenc1LifeDown）在清队列之前先写第 1～3 步的屏蔽（两组 IOMMU 的 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF），
//   这几笔可能与这里的软复位交错；软复位只写 0x024（同一个值 0x3FF）、0x014、0x028 与 0x02C，不写 0x020 与两组的
//   INT_MASK，两者写的值不冲突，交错的任何次序都留下"全部屏蔽"。
//   只做软复位表（RkgVidVencSeqSoftReset，八个子步、写序与厂商 rkvenc_soft_reset 相同）：不拉 CRU 复位线、不改两组
//   IOMMU 的分页与屏蔽。分页不必重新打开：作业判失败时 IOMMU 没有报页错误（有页错误的作业判为故障，不走这里），而每个作业
//   启动时都按切换表重写两组的页目录、清 TLB、打开分页。软复位留下 0x024 = 0x3FF（屏蔽全部），下一个作业的启动步骤
//   重写 0x014、0x020、0x024 与 0x028。执行器上下文置 Quiet：只用 READ/WRITE_REGISTER_ULONG 与不超过 5 µs 的
//   KeStallExecutionProcessor，不写逐笔 D 行、不落盘，DISPATCH 可用。
//   返回 STATUS_SUCCESS = 安全清除在轮询上限内完成；STATUS_IO_TIMEOUT = 没有等到安全清除（八个子步仍都已写完），要
//   CRU 复位；STATUS_IO_DEVICE_ERROR = 停在别的子步；STATUS_DEVICE_NOT_READY = 该核不在运行或窗口没有映射，一笔都不写。
//   不成功时调用者按原路置"等复位"、报完成、排复位工作项（完整复位里有 CRU 复位）。
//   日志：成功只在每个核的第一次写一行 I；不成功（含不在运行、窗口没有映射）的原因行每个核、每种原因只写第一次，之后只计数
static volatile LONG vidVencFailRstDone[2];
static volatile LONG vidVencFailRstMiss[2];
static volatile LONG vidVencFailRstNotReady[2];
static volatile LONG vidVencFailPendDrops[2];

static NTSTATUS
vidVencFailSoftReset (PGPU_DEVICE Dev, ULONG Unit, uint32_t Core, BOOLEAN HaveWin)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t         Res;
  NTSTATUS         St;
  LONG             N;

  if ((Dev->Vid->Unit[Unit].Running == FALSE) || (HaveWin == FALSE)) {
    N = InterlockedIncrement(&vidVencFailRstNotReady[Core]);
    if (N == 1) {
      GpuLog('W', "video: venc%lu soft reset after a failed job not attempted: the core is not ready (Running=%lu, "
             "encoder window %p, iommu window %p); no register is written, the job is reported failed and the engine "
             "reset work item runs before the next job (first time; later ones are only counted)", (ULONG)Core,
             (ULONG)((Dev->Vid->Unit[Unit].Running != FALSE) ? 1u : 0u),
             (Core != 0u) ? (void *)Dev->Vid->Venc1 : (void *)Dev->Vid->Venc0,
             (Core != 0u) ? (void *)Dev->Vid->Venc1Mmu : (void *)Dev->Vid->Venc0Mmu);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  vidVencCtx(&Ctx, Dev, Unit, Core, 0u);
  Ctx.Quiet = 1u;
  RtlZeroMemory(&Fail, sizeof(Fail));
  Res = RkgVidVencSeqSoftReset(&RkgVidSeqCb, &Ctx, &Fail);
  if (Res == RKG_VID_VENC_SOFT_DONE) {
    N = InterlockedIncrement(&vidVencFailRstDone[Core]);
    if (N == 1) {
      GpuLog('I', "video: venc%lu soft reset after a failed job done in the interrupt dpc, before the completion is "
             "reported; the next job is started without the reset work item (first time; later ones are only counted)",
             (ULONG)Core);
    }
    return STATUS_SUCCESS;
  }
  St = (Res == RKG_VID_VENC_SOFT_TIMEOUT) ? STATUS_IO_TIMEOUT : STATUS_IO_DEVICE_ERROR;
  N = InterlockedIncrement(&vidVencFailRstMiss[Core]);
  if (N == 1) {
    GpuLog('W', "video: venc%lu soft reset after a failed job did not complete (%s at step %lu, 0x%03x expected 0x%08x "
           "last 0x%08x after %lu polls): the job is reported failed and the engine reset work item (with the cru "
           "reset) runs before the next job (first time; later ones are only counted)", (ULONG)Core,
           (Res == RKG_VID_VENC_SOFT_TIMEOUT) ? "the safe clear timed out" : "a step failed", (ULONG)Fail.Step,
           Fail.Off, Fail.Expect, Fail.Last, (ULONG)Fail.Polls);
  }
  return St;
}

NTSTATUS
RkgVidVencFailSoftReset (struct _GPU_DEVICE *Dev)
{
  return vidVencFailSoftReset(Dev, RKG_VID_UNIT_VENC0, 0u,
                              ((Dev->Vid->Venc0 != NULL) && (Dev->Vid->Venc0Mmu != NULL)) ? TRUE : FALSE);
}

NTSTATUS
RkgVidVenc1FailSoftReset (struct _GPU_DEVICE *Dev)
{
  return vidVencFailSoftReset(Dev, RKG_VID_UNIT_VENC1, 1u,
                              ((Dev->Vid->Venc1 != NULL) && (Dev->Vid->Venc1Mmu != NULL)) ? TRUE : FALSE);
}

// 同步软复位成功之后丢掉本核残留的 0x02C 待处理位（引擎描述的 FailPendDrop；原因见 video_calc.h 的 RkgVidFailEnd）。
//   DPC 持本引擎的 VidJobLock 调用，此刻失败的作业还没有出队、下一个作业还没有启动，这里取走的位一定属于失败的那一帧
//   或更早。与异步复位那条路上 DPC"没有正在执行的作业"一支的丢弃相同：只丢状态位，不写寄存器。两组 IOMMU 的待处理位不丢：
//   那是页错误或总线错，留给下一次 DPC 判为故障、由复位工作项重新打开分页并上报。
//   日志：每个核第一次丢到非 0 的位时写一行 I（写出位值），之后只计数
static VOID
vidVencFailPendDrop (volatile LONG *Pend, uint32_t Core)
{
  LONG Bits;
  LONG N;

  Bits = InterlockedExchange(Pend, 0);
  if (Bits == 0) {
    return;
  }
  N = InterlockedIncrement(&vidVencFailPendDrops[Core]);
  if (N == 1) {
    GpuLog('I', "video: venc%lu status bits 0x%08x that arrived after the failed job was judged are dropped after the "
           "synchronous soft reset; the next job starts without them (first time; later ones are only counted)",
           (ULONG)Core, (uint32_t)Bits);
  }
}

VOID
RkgVidVencFailPendDrop (struct _GPU_DEVICE *Dev)
{
  vidVencFailPendDrop((volatile LONG *)&Dev->Vid->IrqPendVenc, 0u);
}

VOID
RkgVidVenc1FailPendDrop (struct _GPU_DEVICE *Dev)
{
  vidVencFailPendDrop((volatile LONG *)&Dev->Vid->IrqPendVenc1, 1u);
}

// ISR 的编码分支（design.md 的编码核一节）：标志为假或两块窗口没有映射齐时立即返回 FALSE、不读寄存器；认领时清源、
//   原子记位、排 DPC。不加锁、不等待、不分配、不写日志。多个 CPU 可能并发进入，待处理位与计数都用 Interlocked 操作
BOOLEAN
RkgVidVencIsr (PGPU_DEVICE Dev)
{
  uint32_t Stat;
  uint32_t WdMask;
  uint32_t I;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running == FALSE || Dev->Vid->Venc0 == NULL || Dev->Vid->Venc0Mmu == NULL) {
    return FALSE;                                  // 编码没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  Stat = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0 + RKG_VID_VENC_CORE_STATUS));
  if (RkgVidVencIrqClaim(Stat) != 0u) {
    // 0x028 ← 读数：只清本次认领的位，与 vdec0 的 0x380 ← 0 同一做法（厂商的 ISR 写同值）
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0 + RKG_VID_VENC_INTCLR), Stat);
    // 看门狗：屏蔽这一位，否则编码核继续计时、这一位反复置起，ISR 与 DPC 被同一个原因占满
    WdMask = RkgVidVencWatchdogMask(Stat);
    if (WdMask != 0u) {
      WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0 + RKG_VID_VENC_INTMASK), WdMask);
    }
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendVenc, (LONG)Stat);
    Claimed = 1u;
  }
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    // 每组的故障寄存器读回并清源（与 vdec0 同一个函数）：码流缓冲与重建帧都在 IOMMU 后面，页错误与总线错由这一支
    //   认领；组 0 在组窗口 +0x00、组 1 在 +0x40。页错误时两组的 INT_MASK 都在这里写 0、不发"页错误已处理"，与厂商
    //   rkvenc2_iommu_fault_handle 的做法相同：作业等硬件看门狗结束
    if (RkgVidMmuIsrGroup(Dev->Vid->Venc0Mmu, RkgVidVencMmuBase, I, &Dev->Vid->IrqPendVencMmu[I],

                          &Dev->Vid->IrqVencIova[I], &Dev->Vid->IrqVencStatus[I]) != 0u) {
      Claimed = 1u;
    }
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 三处都是 0：不是编码的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVencIsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// DPC 的编码分支（design.md 的编码核一节）：取走待处理位、解码、按原因写日志与计数，最后把同一份读数交给作业的
//   完成判定（vdec.c 的 RkgVidVencJobDpc）。0x02C 的十项与两组的三个故障各有自己的计数，同一项只在第一次写行，
//   之后只加计数。本函数自己不读视频寄存器、不持 HwRundown。DPC 可被重复排队并在另一个 CPU 上并发执行，因此计数与
//   "已写过"标志都用 Interlocked 操作（对照 RkgVidDpc、RkgVidAv1Dpc）
VOID
RkgVidVencDpc (PGPU_DEVICE Dev)
{
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_MMU_FAULT F;
  uint32_t          Idx[RKG_VID_VENC_ST_COUNT];
  uint32_t          Kinds;
  uint32_t          Fault = 0u;
  uint32_t          FaultIst = 0u;
  uint32_t          FaultGroup = 0u;
  uint32_t          N;
  uint32_t          I;
  uint32_t          K;
  LONG              Stat;
  LONG              Ist;

  Stat = InterlockedExchange((volatile LONG *)&Dev->Vid->IrqPendVenc, 0);
  if (Stat != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVencDpcCount);
    N = RkgVidVencStBits((uint32_t)Stat, Idx);
    for (I = 0u; I < N; I++) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVencCount[Idx[I]]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqVencShown[Idx[I]], 1, 0) == 0) {
        // 名称与级别取 video_venc_calc.h 的表：完成类四项（bit0～bit3）走 D 级，溢出与五个错误位（bit4～bit9）走 E 级
        GpuLog(RkgVidVencStLevel(Idx[I]),
               "video: venc status bit %lu (%s) set, 0x02c = 0x%08x (first time; later ones are only counted)",
               (ULONG)RkgVidVencStBitNo[Idx[I]], RkgVidVencStName[Idx[I]], (uint32_t)Stat);
      }
    }
  }
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    Ist = InterlockedExchange((volatile LONG *)&Dev->Vid->IrqPendVencMmu[I], 0);
    if (Ist == 0) {
      continue;
    }
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVencDpcCount);
    if (FaultIst == 0u) {
      FaultIst = (uint32_t)Ist;                    // 归属取第一组：两组同时报故障时按组 0 的现场上报（与 vdec0 同一做法）
      FaultGroup = I;
    }
    Fault |= (uint32_t)Ist;
    RkgVidMmuFault((uint32_t)Ist, Dev->Vid->IrqVencStatus[I], Dev->Vid->IrqVencIova[I], &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVencMmuCount[I][K]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqVencMmuShown[I][K], 1, 0) == 0) {
        GpuLog('E', "video: venc group %lu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later "
               "ones are only counted)", (ULONG)I, FaultName[K], F.Iova, (uint32_t)Ist, Dev->Vid->IrqVencStatus[I]);
      }
    }
  }
  // 作业的完成判定、故障归属与下一个作业的启动（vdec.c 的 RkgVidVencJobDpc）：与 AV1 的 RkgVidAv1JobDpc 同一做法，
  //   把上面取走的同一份读数交给按引擎的判定。判定先核对启动位已经写出（RkgVidVencJudgeGate）：启动序列里 0x020
  //   在 0x028 之前写，那一段里的位可能还是上一个作业留下的。上面的按位计数与原因行不受影响
  if ((Stat != 0) || (Fault != 0u)) {
    RkgVidVencJobDpc(Dev, (uint32_t)Stat, FaultIst, FaultGroup, Fault);
  }
}

// ISR 的编码核 1 分支（interrupts/design.md 的编码核 1 一节）：门控是"编码核 1 在运行"（Unit[RKG_VID_UNIT_VENC1]），
//   三路中断（编码核 SPI 104、它的 IOMMU 组 0/1 SPI 102/103）的读法、认领与清源与编码核 0 同一套，只换窗口与待处理
//   位。标志为假或两块窗口没有映射齐时立即返回 FALSE、不读寄存器；认领时清源、原子记位、排 DPC。不加锁、不等待、
//   不分配、不写日志。多个 CPU 可能并发进入，待处理位与计数都用 Interlocked 操作
BOOLEAN
RkgVidVenc1Isr (PGPU_DEVICE Dev)
{
  uint32_t Stat;
  uint32_t WdMask;
  uint32_t I;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running == FALSE || Dev->Vid->Venc1 == NULL || Dev->Vid->Venc1Mmu == NULL) {
    return FALSE;                                  // 核 1 没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  Stat = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1 + RKG_VID_VENC_CORE_STATUS));
  if (RkgVidVencIrqClaim(Stat) != 0u) {
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1 + RKG_VID_VENC_INTCLR), Stat);
    WdMask = RkgVidVencWatchdogMask(Stat);
    if (WdMask != 0u) {
      WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1 + RKG_VID_VENC_INTMASK), WdMask);
    }
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendVenc1, (LONG)Stat);
    Claimed = 1u;
  }
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    if (RkgVidMmuIsrGroup(Dev->Vid->Venc1Mmu, RkgVidVencMmuBase, I, &Dev->Vid->IrqPendVenc1Mmu[I],
                          &Dev->Vid->IrqVenc1Iova[I], &Dev->Vid->IrqVenc1Status[I]) != 0u) {
      Claimed = 1u;
    }
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 三处都是 0：不是核 1 的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVenc1IsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// DPC 的编码核 1 分支：取走待处理位、按 video_venc_calc.h 的同一张解码表写日志与计数（同一原因只写第一次，之后只加
//   计数），并把同一份读数交给引擎 4 的完成判定（vdec.c 的 RkgVidVenc1JobDpc：完成判定、上报与下一个作业的启动，
//   与核 0 的 RkgVidVencJobDpc 同一实现）。判定放在计数之前（与 vdec1 的 DPC 同一次序）。编码核 1 没有上电或不在
//   运行、编码节点是单引擎节点时队列为空，判定只计数、不推进任何作业。本函数自己不读视频寄存器、不持 HwRundown；
//   DPC 可被重复排队并在另一个 CPU 上并发执行，因此计数与"已写过"标志都用 Interlocked 操作（对照 RkgVidVencDpc）
VOID
RkgVidVenc1Dpc (PGPU_DEVICE Dev)
{
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_MMU_FAULT F;
  LONG              GrpIst[RKG_VID_MMU_GROUPS];
  uint32_t          Idx[RKG_VID_VENC_ST_COUNT];
  uint32_t          Kinds;
  uint32_t          Fault = 0u;
  uint32_t          FaultIst = 0u;
  uint32_t          FaultGroup = 0u;
  uint32_t          N;
  uint32_t          I;
  uint32_t          K;
  LONG              Stat;

  Stat = InterlockedExchange((volatile LONG *)&Dev->Vid->IrqPendVenc1, 0);
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    GrpIst[I] = InterlockedExchange((volatile LONG *)&Dev->Vid->IrqPendVenc1Mmu[I], 0);
    if (GrpIst[I] != 0) {
      if (FaultIst == 0u) {
        FaultIst = (uint32_t)GrpIst[I];            // 归属取第一组：两组同时报故障时按组 0 的现场上报（与核 0 同一做法）
        FaultGroup = I;
      }
      Fault |= (uint32_t)GrpIst[I];
    }
  }
  // 作业的完成判定、故障归属与下一个作业的启动（vdec.c 的 RkgVidVenc1JobDpc）：与核 0 的 DPC 同一次序，判定用引擎 4 的
  //   描述（核 1 的窗口、在运行标志、页错误现场与结果环）
  if ((Stat != 0) || (Fault != 0u)) {
    RkgVidVenc1JobDpc(Dev, (uint32_t)Stat, FaultIst, FaultGroup, Fault);
  }
  if (Stat != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVenc1DpcCount);
    N = RkgVidVencStBits((uint32_t)Stat, Idx);
    for (I = 0u; I < N; I++) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVenc1Count[Idx[I]]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqVenc1Shown[Idx[I]], 1, 0) == 0) {
        GpuLog(RkgVidVencStLevel(Idx[I]),
               "video: venc1 status bit %lu (%s) set, 0x02c = 0x%08x (first time; later ones are only counted)",
               (ULONG)RkgVidVencStBitNo[Idx[I]], RkgVidVencStName[Idx[I]], (uint32_t)Stat);
      }
    }
  }
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    if (GrpIst[I] == 0) {
      continue;
    }
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVenc1DpcCount);
    RkgVidMmuFault((uint32_t)GrpIst[I], Dev->Vid->IrqVenc1Status[I], Dev->Vid->IrqVenc1Iova[I], &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVenc1MmuCount[I][K]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqVenc1MmuShown[I][K], 1, 0) == 0) {
        GpuLog('E', "video: venc1 group %lu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later "
               "ones are only counted)", (ULONG)I, FaultName[K], F.Iova, (uint32_t)GrpIst[I], Dev->Vid->IrqVenc1Status[I]);
      }
    }
  }
}

// ---- 引擎适配（VID-ENG-JOB）：编码核 0（引擎 2）与编码核 1（引擎 4）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

// 编码核 0 的两组 IOMMU 的诊断读数：字段与 vidMmuSnap 相同，窗口换成编码核的 IOMMU 组窗口（组 0 在 +0x00、组 1 在
//   +0x40）。用途相同：作业失败、页错误的现场与复位开始/完成各读一次写进日志。视频不在运行、编码没有上电或组窗口
//   没有映射时一笔都不读（读断电单元的窗口会挂总线），各项填 0xFFFFFFFF
static VOID
vidVencMmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_VENC0].Running == FALSE) || (Dev->Vid->Venc0Mmu == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidVencMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0Mmu + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0Mmu + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0Mmu + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0Mmu + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc0Mmu + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

// 编码核 1 的两组 IOMMU 的诊断读数：与 vidVencMmuSnap 同一份（组 0 在 +0x00、组 1 在 +0x40），窗口换成核 1 的组窗口、
//   "在运行"取核 1 自己单元的标志（核 1 是单独的电源单元）。核 1 不在运行或组窗口没有映射时一笔都不读，各项 0xFFFFFFFF
static VOID
vidEngVenc1MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_VENC1].Running == FALSE) || (Dev->Vid->Venc1Mmu == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidVencMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1Mmu + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1Mmu + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1Mmu + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1Mmu + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Venc1Mmu + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

static VOID
vidEngVencFault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid->IrqVencStatus[Group], Dev->Vid->IrqVencIova[Group], F);
}

// 编码核 1 的故障解码：与核 0 同一种（RkgVidMmuFault），读数取核 1 的 ISR 记下的那一组（video_venc_hw.c 的
//   RkgVidVenc1Isr 并进核 1 自己的待处理位之前记下）
static VOID
vidEngVenc1Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid->IrqVenc1Status[Group], Dev->Vid->IrqVenc1Iova[Group], F);
}

// 编码核 0 的窗口：编码核窗口（0xFDBD0000）。启动作业还要写它的 IOMMU 组窗口，因此两块窗口都映射齐时才算有窗口：
//   缺一块时第一道判定返回假，一笔寄存器都不写
static volatile UCHAR *
vidEngVencWindow (PGPU_DEVICE Dev)
{
  if (RkgVidVencWinWhy((Dev->Vid->Venc0 != NULL) ? 1u : 0u, (Dev->Vid->Venc0Mmu != NULL) ? 1u : 0u) !=
      RKG_VID_VENC_SW_WHY_NONE) {
    return NULL;
  }
  return Dev->Vid->Venc0;
}

// 编码核 0 的切换页目录：与 vdec0 同一张表（RkgVidMmuSwitchTable），组基址换成编码核 IOMMU 组窗口的 +0x00 与 +0x40
//   （RkgVidVencMmuBank），寄存器组 RKG_VID_SP_VENC_MMU。DirPa 是提交时记下的第 2 版影子目录物理地址
//   （P->VidShadPa，与 vdec0 共用每进程那一份）；DteOut 给调用者的日志用。组窗口没有映射时一笔寄存器都不写，
//   Why 写清是哪一种
static uint32_t
vidEngVencSwitch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (Dev->Vid->Venc0Mmu == NULL) {
    Out->Why = RKG_VID_VENC_SW_WHY_NO_WIN;
    return 0u;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VENC0, 0u);
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCb, &Sc, &RkgVidVencMmuBank, Dte, Out);
}

// 编码核 1 的窗口：核 1 的编码核窗口（0xFDBE0000）。与核 0 同一 IP，作业描述与切换表都用核 0 的，窗口由引擎描述给；
//   启动作业还要写它的 IOMMU 组窗口，因此两块窗口都映射齐时才算有窗口（与 vidEngVencWindow 同一口径）。
//   "在运行"标志是核 1 自己单元的（Unit[RKG_VID_UNIT_VENC1].Running）
static volatile UCHAR *
vidEngVenc1Window (PGPU_DEVICE Dev)
{
  if (RkgVidVencWinWhy((Dev->Vid->Venc1 != NULL) ? 1u : 0u, (Dev->Vid->Venc1Mmu != NULL) ? 1u : 0u) !=
      RKG_VID_VENC_SW_WHY_NONE) {
    return NULL;
  }
  return Dev->Vid->Venc1;
}

// 编码核 1 的切换页目录：与核 0 同一张表（RkgVidMmuSwitchTable），组基址换成核 1 的 IOMMU 组窗口的 +0x00 与 +0x40
//   （RkgVidVencMmuBank，寄存器组 RKG_VID_SP_VENC_MMU；执行器按 Core = 1 选核 1 的两块窗口）。DirPa 是提交时记下的
//   第 2 版影子目录物理地址（与核 0 共用每进程那一份）；DteOut 给调用者的日志用。组窗口没有映射时一笔寄存器都不写
static uint32_t
vidEngVenc1Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (Dev->Vid->Venc1Mmu == NULL) {
    Out->Why = RKG_VID_VENC_SW_WHY_NO_WIN;
    return 0u;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VENC1, 1u);
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCb, &Sc, &RkgVidVencMmuBank, Dte, Out);
}

// 编码核 0 的单元复位：软复位、等不到 0x02C 的 bit2 时 CRU 复位、读 0x000 核对、两组重新打开分页（末尾补写两组
//   INT_MASK ← 3）。失败时 RkgVidVencReset 把编码标为失效（窗口没映射、编码已失效时它一笔寄存器都不写）
static NTSTATUS
vidEngVencUnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidVencReset(Dev, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// 编码核 1 的单元复位：同一次序（软复位 → 等不到 bit2 时 CRU 复位 → 读 0x000 核对 → 两组重新打开分页），
//   入口是 video_venc_hw.c 的 RkgVidVenc1Reset（核 1 的窗口、单元、两组 IOMMU 与 SOFTRST_CON(48) 的复位表）。它在
//   写寄存器之前已经按复位体的次序屏蔽两组中断并清核 1 的"在运行"标志，失败时自己把核 1 标为失效，因此描述里的
//   Quiesce 为 NULL（vidEngMarkBroken 不再补做一遍）
static NTSTATUS
vidEngVenc1UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidVenc1Reset(Dev, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

static PCSTR
vidVencRstPurgeWhy (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT: return "encoder reset (timeout)";
  case RKG_VID_RST_WHY_FAULT:   return "encoder reset (page fault)";
  case RKG_VID_RST_WHY_SYSTEM:  return "encoder reset (system request)";
  case RKG_VID_RST_WHY_ADAPTER: return "encoder reset (adapter reset)";
  case RKG_VID_RST_WHY_ERROR:   return "encoder reset (encoder error)";
  case RKG_VID_RST_WHY_PURGE:   return "encoder reset (process destroy)";
  default:                      return "encoder slow reset";
  }
}

static uint32_t
vidEngVencPfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid->IrqVencStatus[Group];
}

// 编码核 1 的页错误行与事件的状态字段：核 1 的 ISR 记下的那一组 STATUS
static uint32_t
vidEngVenc1PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid->IrqVenc1Status[Group];
}

// 编码核 0 的窗口缺失（在运行标志为真而编码核窗口或它的 IOMMU 组窗口先没了）：一笔寄存器都没写、没有步号与读数。
//   原因与切换页目录时的组窗口未映射同一句；回非 0 的原因，调用者因此不再补写"page directory switch, no step was
//   written"——那不是切换页目录的失败
static uint32_t
vidEngVencNoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  uint32_t Why = RkgVidVencWinWhy((Dev->Vid->Venc0 != NULL) ? 1u : 0u, (Dev->Vid->Venc0Mmu != NULL) ? 1u : 0u);

  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "vdec: job %u failed (encoder window): pid %p, dir %llx: %s (Venc0 0x%p, Venc0Mmu 0x%p, both are "
           "needed to start); no register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa,
           RkgVidVencSwWhyName(Why), (PVOID)Dev->Vid->Venc0, (PVOID)Dev->Vid->Venc0Mmu, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return Why;
}

// 编码核 1 的窗口缺失：与核 0 同一口径，窗口换成核 1 的。行里写核 1 的两块窗口（同一 IP，两核的切换与启动都要求
//   编码核窗口与它的 IOMMU 组窗口都映射齐）
static uint32_t
vidEngVenc1NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  uint32_t Why = RkgVidVencWinWhy((Dev->Vid->Venc1 != NULL) ? 1u : 0u, (Dev->Vid->Venc1Mmu != NULL) ? 1u : 0u);

  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "vdec: job %u failed (encoder 1 window): pid %p, dir %llx: %s (Venc1 0x%p, Venc1Mmu 0x%p, both are "
           "needed to start); no register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa,
           RkgVidVencSwWhyName(Why), (PVOID)Dev->Vid->Venc1, (PVOID)Dev->Vid->Venc1Mmu, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return Why;
}
// vidEngVencSnapOf：读编码结果的快照，按实际执行作业的核取窗口状态。
//   调用者独占（已出队），Ctx 与用户序号还能取。两个编码核共用它：执行核按作业的节点内引擎序取（RkgVidVencCoreOfOrd，
//   0 = 编码核 0、1 = 编码核 1），结果从实际执行它的那个核的窗口读——同一用户序号的作业在核 1 上执行时读核 1 的状态段。
//   单引擎的编码节点与单引擎路径（McEng = 0）恒读核 0，与改动之前同一份读数
static VOID
vidEngVencSnapOf (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus,
                  rkgpu_video_enc_result *Res)
{
  RtlZeroMemory(Res, sizeof(*Res));
  if (RkgVidVencCoreOfOrd(J->McEng) != 0u) {
    RkgVidVenc1ResultSnap(Dev, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, Res);
  } else {
    RkgVidVencResultSnap(Dev, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, Res);
  }
}

// 两个编码核的锁内快照（引擎描述的 EncSnap）：DPC 在 VidJobLock 内、出队之前读状态段，锁存进作业。失败作业随后在同一段
//   锁里做同步软复位（FailSoftReset），软复位会清 0x02C 与控制段，结果必须在它之前读；放锁之后 ResultPut 写环时用这份
//   锁存值。软件超时与清队列不经过 DPC 判定、没有锁存，ResultPut 照旧当场读
static VOID
vidEngVencEncSnap (PGPU_DEVICE Dev, RKG_VID_JOB *J, uint32_t Verdict, const uint32_t *IsrStatus)
{
  vidEngVencSnapOf(Dev, J, Verdict, 1u, IsrStatus, &J->EncSnap);
  J->HaveEncSnap = 1u;
}

static VOID
vidEngVencResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus)
{
  rkgpu_video_enc_result Res;

  if (J->HaveEncSnap != 0u) {
    Res = J->EncSnap;
  } else {
    vidEngVencSnapOf(Dev, J, Verdict, Read, IsrStatus, &Res);
  }
  RkgVidEncResPut(Dev, J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
}

// ---- 编码核 0（引擎 2）的日志行：第 2 版影子目录写进它自己的两组 DTE_ADDR，状态读数是 0x02C ----
static VOID
vidLogVencStart (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s)", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa, RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps);
}

static VOID
vidLogVencSwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  UNREFERENCED_PARAMETER(Dev);
  if (Sw->Why != RKG_VID_VENC_SW_WHY_NONE) {
    /* 写寄存器之前就失败（组窗口没有映射），没有步号与读数可写 */
    GpuLog('E', "vdec: job %u failed (encoding page directory switch): pid %p, dir %llx: %s; the start bit is not "
           "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, RkgVidVencSwWhyName(Sw->Why), Fails);
    return;
  }
  GpuLog('E', "vdec: job %u failed (encoding page directory switch): pid %p, dir %llx dte 0x%08x: group %u step "
         "%u (%s) reg 0x%x expected 0x%08x last 0x%08x after %u read(s); the start bit is not written (n=%ld)",
         J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Fails);
}

static VOID
vidLogVencSwitched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  UNREFERENCED_PARAMETER(Dev);
  /* 两组的 DTE_ADDR 由切换表读回核对，这里只记读回的值与两组进入时的状态 */
  GpuLog('D', "vdec: job %u encoding page directory switched: dte 0x%08x; paging was off on group mask 0x%x, "
         "pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Sw->PagingOff, Sw->FaultAck);
}

// 失败行只写 0x02C 的读数与置起的位；两组 IOMMU 的读数由复位开始那一行给（vidRecoverRun）
static VOID
vidLogVencFail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Err);
  GpuLog('E', "video: venc job %u failed (%s): pid %p, 0x02c = 0x%08x, fail bits 0x%08x; the encoder is reset "
         "before the next job", S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits);
}

static VOID
vidLogVencPfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc page fault group %u addr 0x%08x with no job in flight: counted, not reported (there "
         "is no fence to attribute it to); the encoder is reset to reopen paging and unmask the two groups", Group,
         F->Iova);
}

static VOID
vidLogVencPfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc page fault addr 0x%08x is outside the shadow range (4 GiB, the kernel reservation "
         "[0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table gave the address",
         F->Iova, ResvStart, ResvStart + ResvSize);
}

// 两组的 INT_MASK 已由 ISR 写 0：作业照常执行到硬件看门狗或软件超时，之后复位（描述的 PfWaitEnd）
static VOID
vidLogVencPfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                   uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc page fault group %lu addr 0x%08x%s (STATUS 0x%08x, 0x02c = 0x%08x): pid %p ctx %p fence %u; "
         "the group is masked and the job is left to the hardware watchdog or the software budget (1.2 s), then the encoder is "
         "reset", (ULONG)Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, Status,
         (PVOID)(ULONG_PTR)S->Pid, S->Ctx, S->FenceId);
}

static VOID
vidLogVencPfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group, ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc job %u ended by the hardware watchdog after a page fault (0x02c = 0x%08x, group %u addr "
         "0x%08x): pid %p; reported failed, the encoder is reset before the next job and the page fault is "
         "reported after that", S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid);
}

static VOID
vidLogVencPfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(EngIx);
  if (Sent == FALSE) {
    GpuLog('E', "video: venc page fault group %lu addr 0x%08x (kind %lu, fence %u, node %u) not reported: the "
           "synchronize routine is not available", P->Group, P->Iova, P->Kind, P->Fence, P->Node);
    return;
  }
  GpuLog('I', "video: venc page fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)",
         P->Group, P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// ---- 编码核 1（引擎 4）的日志行：判定与动作用核 0 的同一份，行文把 "venc" 换成 "venc1"（两个核各有自己的窗口、
//   页错误现场与结果环，日志里要分得开）。作业开始、切换失败、切换完成三行与核 0 共用（不读窗口）
static VOID
vidLogVenc1Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                 const RKG_VID_DEC_ERR *Err)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Err);
  GpuLog('E', "video: venc1 job %u failed (%s): pid %p, 0x02c = 0x%08x, fail bits 0x%08x; encoder core 1 is reset "
         "before the next job", S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits);
}

static VOID
vidLogVenc1PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc1 page fault group %u addr 0x%08x with no job in flight: counted, not reported (there "
         "is no fence to attribute it to); encoder core 1 is reset to reopen paging and unmask the two groups", Group,
         F->Iova);
}

static VOID
vidLogVenc1PfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc1 page fault addr 0x%08x is outside the shadow range (4 GiB, the kernel reservation "
         "[0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table gave the address",
         F->Iova, ResvStart, ResvStart + ResvSize);
}

// 两组的 INT_MASK 已由 ISR 写 0：作业照常执行到硬件看门狗或软件超时，之后复位（描述的 PfWaitEnd）
static VOID
vidLogVenc1PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                    uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc1 page fault group %lu addr 0x%08x%s (STATUS 0x%08x, 0x02c = 0x%08x): pid %p ctx %p fence %u; "
         "the group is masked and the job is left to the hardware watchdog or the software budget (1.2 s), then encoder core 1 is "
         "reset", (ULONG)Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, Status,
         (PVOID)(ULONG_PTR)S->Pid, S->Ctx, S->FenceId);
}

static VOID
vidLogVenc1PfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group, ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc1 job %u ended by the hardware watchdog after a page fault (0x02c = 0x%08x, group %u addr "
         "0x%08x): pid %p; reported failed, encoder core 1 is reset before the next job and the page fault is "
         "reported after that", S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid);
}

static VOID
vidLogVenc1PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(EngIx);
  if (Sent == FALSE) {
    GpuLog('E', "video: venc1 page fault group %lu addr 0x%08x (kind %lu, fence %u, node %u) not reported: the "
           "synchronize routine is not available", P->Group, P->Iova, P->Kind, P->Fence, P->Node);
    return;
  }
  GpuLog('I', "video: venc1 page fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)",
         P->Group, P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// 编码核 0 没有"第一次判出故障"与"复位期间到达"两行：第一次故障的那一行就是记录现场的那一行，复位期间只计数
static const VID_ENG_LOG vidLogVenc = {
  .ShadWord = "dir ", .Start = vidLogVencStart, .SwFail = vidLogVencSwFail, .Switched = vidLogVencSwitched,
  .Fail = vidLogVencFail, .PfHit = NULL, .PfNoJob = vidLogVencPfNoJob, .PfRange = vidLogVencPfRange,
  .PfScene = vidLogVencPfScene, .PfInReset = NULL, .PfEnd = vidLogVencPfEnd, .PfReport = vidLogVencPfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// 编码核 1 的日志行：作业开始、切换失败、切换完成三行与核 0 共用（行文不读窗口），失败与页错误各行用核 1 自己的
//   （vidLogVenc1*），生命周期四行用引擎号与节点序的那一套（"vdec: engine 4 (node <编码节点序>): ..."）
static const VID_ENG_LOG vidLogVenc1 = {
  .ShadWord = "dir ", .Start = vidLogVencStart, .SwFail = vidLogVencSwFail, .Switched = vidLogVencSwitched,
  .Fail = vidLogVenc1Fail, .PfHit = NULL, .PfNoJob = vidLogVenc1PfNoJob, .PfRange = vidLogVenc1PfRange,
  .PfScene = vidLogVenc1PfScene, .PfInReset = NULL, .PfEnd = vidLogVenc1PfEnd, .PfReport = vidLogVenc1PfReport,
  .QueueReady = vidLogEngQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

const RKG_VID_ENG_DESC RkgVidEngDescVenc0 = {
  .Unit = RKG_VID_SUB_UNIT_VEPU580, .PwrUnit = RKG_VID_UNIT_VENC0, .Window = vidEngVencWindow,
  .Job = &RkgVidJobVenc, .SwitchDir = vidEngVencSwitch, .UnitReset = vidEngVencUnitReset,
  .MaskOn = NULL, .MmuSnap = vidVencMmuSnap, .RstLine = "video: venc engine reset",
  .RstWhyName = RkgVidVencRstWhyName, .RstPurgeWhy = vidVencRstPurgeWhy, 
  .Quiesce = RkgVidVencQuiesce, .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqVencIsrCount),
  .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqVencMmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 2u,
  .LogWho = "video: venc", .FaultDecode = vidEngVencFault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = TRUE, .PfMasked = TRUE,
  .PfWaitEnd = TRUE, .NoWindow = vidEngVencNoWindow, .DecErrSnap = NULL, .EncSnap = vidEngVencEncSnap,
  .JobSoftReset = NULL, .FailSoftReset = RkgVidVencFailSoftReset, .FailPendDrop = RkgVidVencFailPendDrop,
  .ResultPut = vidEngVencResultPut,
  .PfStatus = vidEngVencPfStatus, .PfDirRead = vidPfDirV2, .Log = &vidLogVenc, .Sys = &RkgVidEngSysVenc0,
  .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 编码核的节点没有 SRAM
};

const RKG_VID_ENG_DESC RkgVidEngDescVenc1 = {
  // 编码核 1：VEPU580 的第二个编码核，编码节点的第二引擎（主引擎编码核 0）。子单元号与作业描述都用编码核 0 的
  //   （同一 IP，写表与校验通用；RkgVidJobVenc 的每一笔都写引擎描述给的窗口）；窗口、两组 IOMMU、电源单元
  //   RKG_VID_UNIT_VENC1、复位入口（video_venc_hw.c 的 RkgVidVenc1Reset）与故障/页错误读数都是核 1 自己的。
  //   四道"编码核"的作业判定（RkgVidJobVenc 与 RkgVidVencJudgeGate）对两个核相同：0x020 在 0x028 之前写，
  //   启动位没写出时到达的位不判给在飞作业。结果环按作业的执行核读（vidEngVencResultPut）
  .Unit = RKG_VID_SUB_UNIT_VEPU580, .PwrUnit = RKG_VID_UNIT_VENC1, .Window = vidEngVenc1Window,
  .Job = &RkgVidJobVenc, .SwitchDir = vidEngVenc1Switch, .UnitReset = vidEngVenc1UnitReset,
  .MaskOn = NULL, .MmuSnap = vidEngVenc1MmuSnap, .RstLine = "video: venc1 engine reset",
  .RstWhyName = RkgVidVencRstWhyName, .RstPurgeWhy = vidVencRstPurgeWhy,
  .Quiesce = NULL, .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqVenc1IsrCount),
  .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqVenc1MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 2u,
  .LogWho = "video: venc1", .FaultDecode = vidEngVenc1Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = TRUE, .PfMasked = TRUE,
  .PfWaitEnd = TRUE, .NoWindow = vidEngVenc1NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngVencEncSnap,
  .JobSoftReset = NULL, .FailSoftReset = RkgVidVenc1FailSoftReset, .FailPendDrop = RkgVidVenc1FailPendDrop,
  .ResultPut = vidEngVencResultPut,
  .PfStatus = vidEngVenc1PfStatus, .PfDirRead = vidPfDirV2, .Log = &vidLogVenc1, .Sys = &RkgVidEngSysVenc1,
  .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 编码核的节点没有 SRAM
};
