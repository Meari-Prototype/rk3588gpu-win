// video_vdec1_hw.c：第二个解码核 vdec1（VDPU381）的硬件侧——单元描述 RkgVidUnitDescVdec1（步骤表、快照表、两项判定
//   与日志用的名字都取自 video_vdec1_calc.h；序列回调、快照的读、上电与下电的入口都是 video_hw.c 的公共实现）、
//   按需探测（Escape VIDEO_PROBE）单元 1 的探测体、vdec1 按需上电的上电链与整设备下电的下电链（RkgVidVdec1LifeUp、
//   RkgVidVdec1LifeDown，开关 VideoDec1 的读取在 video_hw.c 的 RkgVidSwitchesRead）、复位入口（RkgVidVdec1Reset）与
//   vdec1 的中断分支 RkgVidVdec1Isr（DPC 一侧在 vdec.c 的 RkgVidJobDpc）。窗口 0xFDC48000 的识别与映射在
//   video_calc.h 与 device.c（只建映射、不访问）。
//   vdec1 的上电经过 VDPU 公共段（RkgVidVdpuGet / RkgVidVdpuPut）：先取公共段再做"能否为 vdec1 上电"判定，
//   判定只看快照里的 PMU 位、要求公共段已上电——先判定的话 VideoEnable 为 0 时公共段还没有上电，判定永远不通过，
//   公共段的独立路径就做不出来。vdec1 是节点 1 的第二引擎（引擎 3，不报告自己的节点）：作业的分派、判定与按序上报
//   在 vdec.c、vid_mcore.c 与多核调度（docs\video\engine\multicore）；本文件的上电链建立引擎 3 的超时定时器与复位工作项，下电链
//   停掉它们、先停单元再关闭分页，关闭分页之后还引擎 3 的扣留。
//   探测不夹在 vdec0 的上下电之间（描述的 ProbeVdec0 为 FALSE，与编码核同一类）：vdec1 的探测经 RkgVidVdpuGet /
//   RkgVidVdpuPut 取放 VDPU 公共段（公共段单独上电的第一个用处），vdec0 不必陪着上电。模式 0 取公共段 → vdec1 上电表
//   → 立即下电 → 放公共段，不访问 vdec1 的窗口；模式 1 在上电与下电之间做"能否访问 vdec1"判定，读 vdec0 探测模式 1
//   读的同一组寄存器（video_calc.h 的 RkgVidProbeReadOff，换 vdec1 的窗口：function 段 +0x100、两组 IOMMU +0x700、
//   +0x740，布局与 vdec0 相同）再下电；模式 2 在判定与读数之间加复位入口（软复位，等不到就绪时 CRU 复位，读 ID
//   核对，已打开分页的组关闭、两组重新打开分页指向设备级空页目录），读数之后关闭两组分页再下电。视频单元任一在运行时
//   （vdec0 的上电链已上电，或 vdec1 已由自己的上电链上电）按 STATUS_DEVICE_BUSY 拒绝；vdec1 已失效时按
//   STATUS_INVALID_DEVICE_STATE 拒绝：模式的前提是 PD_RKVDEC1 与公共段都已断电。
//   探测与上电链的上电、下电走公共入口（RkgVidUnitPowerOn / RkgVidUnitPowerOff），失败按各自的回退表回退、回退也失败
//   时标"失效"；公共段取放失败时整条不执行或不再放引用。日志行见 docs\video\platform\diagnostics\reference.md。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescVdec1。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）
#include "video_vdec1_calc.h" // RKG_VID_SP_VDEC1：vdec1 窗口的执行器 Space；四张步骤表、快照表、两项判定与序列名表

// vdec1 的开关（Parameters 键，REG_DWORD；RkgVidSwitchesRead 经 vidUnitSwitchRead 按单元描述的 SwName 读它）。
//   取值与换算和 VideoEnable、VideoAv1 同一套（video_calc.h 的 RkgVidSwitchPlan：0 不按需上电、1 允许按需上电、2 一次性的 1）；
//   值不存在时按缺省 1
#define RKG_VID_SW_DEC1_REG_NAME L"VideoDec1"

// 复位入口 RkgVidVdec1Reset 的内部失败段（Stage 出参的取值）。1～5 的失败都把 vdec1 标为失效；探测体按段 5
//   （已打开的一组关不掉，分页状态不明）走"不下电、不放公共段"的那一支，段 4 的失败分页已关、照常下电
#define VID_DEC1_RST_SOFT       1u   // 软复位的步骤表（等 0x480 的 bit9 超时）
#define VID_DEC1_RST_CRU        2u   // 软复位没有完成之后的 CRU 复位表（失败时已补撤销，复位线不留在拉着）
#define VID_DEC1_RST_READ       3u   // 复位之后读 ID 的核对（0 或 0xFFFFFFFF）
#define VID_DEC1_RST_MMU        4u   // 已打开分页的组关闭、两组重新打开分页（打开失败的组已按倒序关掉）
#define VID_DEC1_RST_MMU_BROKEN 5u   // 关闭已打开的一组也失败：分页状态不明，调用者不下电、不放公共段

// vdec1 的两组 IOMMU：组基址偏移与 vdec0 相同（窗口 +0x700、+0x740），寄存器组换成 vdec1 的窗口（RkgVidMmuOnRunBank /
//   RkgVidMmuOffRunBank 按它生成表）
static const RKG_VID_MMU_BANK vidVdec1MmuBank = { RkgVidMmuBase, RKG_VID_SP_VDEC1, 2u, 0u };

// 复位入口与上电、下电链的序列名（失败行与 vdec1 窗口写的 D 行首段；窗口写的 D 行由驱动的 MMIO 写回调做，不经
//   写前通知）。CRU 复位与 INT_MASK 的两张屏蔽写没有步骤表（序列名在上下文的 Seq 里）
static PCSTR const vidVdec1SeqSoftReset = "vdec1-soft-reset";
static PCSTR const vidVdec1SeqCruReset = "vdec1-cru-reset";
static PCSTR const vidVdec1SeqIommuOn = "vdec1-iommu-on";
static PCSTR const vidVdec1SeqIommuOff = "vdec1-iommu-off";
static PCSTR const vidVdec1SeqIrqOn = "vdec1-irq-mask-on";
static PCSTR const vidVdec1SeqIrqOff = "vdec1-irq-mask-off";

static BOOLEAN vidVdec1ProbeBody(PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                                 rkgpu_esc_video_probe_out *Out);
// 单元描述里的两条链（运行时的节点 1 下电与上电）：实现在 RkgVidVdec1LifeUp / LifeDown 之后
static BOOLEAN vidVdec1ChainUp(PGPU_DEVICE Dev);
static BOOLEAN vidVdec1ChainDown(PGPU_DEVICE Dev);

// ---- vdec1 的单元描述 ------------------------------------------------------------------------------------------------
// 序列的四个回调、快照的读、判定拒绝的原因行、上电与下电的入口都是 video_hw.c 的公共实现，本单元只给出描述。
//   判定拒绝与读数无效共用一个"只记第一次，原因变化时重写"的原因段（GPU_VIDEO 的 Unit[RKG_VID_UNIT_VDEC1]，上电链
//   成功、复位成功与探测整次成功清计数，下电链不清）。描述里的步骤表地址与序列函数取自本文件与 video_vdec1_calc.h

static uint32_t
vidVdec1CanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidVdec1CanPowerOn(&S->Vdec1, Chk);
}

static uint32_t
vidVdec1CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidVdec1CanAccess(&S->Vdec1, Chk);
}

static uint32_t
vidVdec1SeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  return RkgVidVdec1SeqPowerOn(Cb, Ctx, Fail, Roll);
}

static uint32_t
vidVdec1SeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidVdec1SeqPowerOff(Cb, Ctx, Fail);
}

const RKG_VID_UNIT_DESC RkgVidUnitDescVdec1 = {
  .Ix = RKG_VID_UNIT_VDEC1,
  .Tag = "vdec1 ", .Broken = "the vdec1 unit is marked broken",
  .SeqUp = "vdec1-power-on", .SeqDown = "vdec1-power-off", .SeqRoll = "vdec1-rollback",
  .ChkPowerOn = "vdec1 power-on", .ChkAccess = "vdec1 access", .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },
  .Names = RkgVidVdec1SeqNames, .NameCount = RKG_VID_VDEC1_SEQ_NAMES,
  .SnapRegs = RkgVidVdec1SnapRegs, .SnapCount = RKG_VID_VDEC1_SNAP_REGS,
  .CanPowerOn = vidVdec1CanPowerOn, .CanAccess = vidVdec1CanAccess,
  .SeqPowerOn = vidVdec1SeqUp, .SeqPowerOff = vidVdec1SeqDown,
  .ChainUp = vidVdec1ChainUp, .ChainDown = vidVdec1ChainDown,
  // vdec1 没有自己的 DPC 入口：待处理位只由 vdec.c 的 RkgVidJobDpc 取走（RkgVidDpcAll 在各单元的 DPC 之前调它）
  .Isr = RkgVidVdec1Isr, .Dpc = NULL, .LifeDown = RkgVidVdec1LifeDown, .ReadCores = NULL,
  .SwName = RKG_VID_SW_DEC1_REG_NAME, .SwNameA = "VideoDec1", .SwUnit = "the vdec1 unit",
  // 缺省开：值不存在时按 1 处理，节点照报、第一次用到时上电。VideoDec1 为 1 不代表这一次一定上电：上电链在
  //   vdec1 的窗口没有映射或单元已失效时整条不执行，运行时有作业或上下文到达才执行
  .SwOnWhen = "when the node is first used (a video context or the first submission); the chain runs after the vdec0 and av1 chains",
  .SwDefaultOn = 1u,
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION_VDEC1, .ProbeVdec0 = FALSE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_VDEC1, .ProbeHaveWin = NULL, .ProbeBody = vidVdec1ProbeBody,
  .ProbeAfter = NULL,
};

// ---- 探测单元 1（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）-----------------------------------------------------------
// 单元 1 的探测由 video_hw.c 的 RkgVidProbe 按 vdec1 的描述分发（ProbeVdec0 为 FALSE：探测不执行 vdec0 的上电表，
//   经 RkgVidVdpuGet / RkgVidVdpuPut 取放公共段）。公共段做入口校验、开始行与上电前的 vdec0 快照，本文件的探测体做
//   其余的一切。窗口写的 D 行（软复位与两组分页的表）由驱动的 MMIO 写回调做：行首是上下文的序列名，没有 step 段，
//   落盘规则与 PMU 的写前通知相同；软复位与打开分页的第一笔写之前另落盘一次。

// 读模式 1 的 11 个寄存器（video_calc.h 的 RkgVidProbeReadOff 表，vdec1 窗口内偏移与 vdec0 相同），读数原样放进
//   Vals 供调用者判定。调用前提："能否访问 vdec1"判定已通过，第一笔读之前已落盘。只读，不写窗口内的任何寄存器
static VOID
vidVdec1ReadTable (PGPU_DEVICE Dev, uint32_t *Vals)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_PROBE_READ_COUNT; I++) {
    Vals[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + RkgVidProbeReadOff[I]));
  }
}

// 模式 1 读数的判定：判据与 vdec0 的 RkgVidProbeReadsOk 相同（产品号为 0 或 0xFFFFFFFF、任一组 STATUS 为
//   0xFFFFFFFF 时读数无效；其余八个寄存器不判），寄存器组记 vdec1 的窗口（拒绝行写 "vdec1 0x<偏移>"）。
//   返回 1 = 有效；返回 0 = Fail 填第一个无效的读数：项（1 产品号、2 组 0 STATUS、3 组 1 STATUS）、窗口内偏移与读数
static uint32_t
vidVdec1ReadsOk (const uint32_t *Val, RKG_VID_CHK *Fail)
{
  static const uint8_t Judged[3] = { RKG_VID_PROBE_READ_HWID, RKG_VID_PROBE_READ_ST0, RKG_VID_PROBE_READ_ST1 };
  uint32_t I;
  uint32_t V;

  Fail->Item = 0u;
  Fail->Space = RKG_VID_SP_VDEC1;
  Fail->Off = 0u;
  Fail->Val = 0u;
  for (I = 0u; I < 3u; I++) {
    V = Val[Judged[I]];
    if (I == 0u) {
      if (V == 0u || V == 0xFFFFFFFFu) {
        return RkgVidChkFail(Fail, 1u, RKG_VID_SP_VDEC1, RkgVidProbeReadOff[Judged[I]], V);
      }
    } else if (V == 0xFFFFFFFFu) {
      return RkgVidChkFail(Fail, I + 1u, RKG_VID_SP_VDEC1, RkgVidProbeReadOff[Judged[I]], V);
    }
  }
  return 1u;
}

// 单元 1 的探测体（ProbeVdec0 为 FALSE：入口判定、取放公共段、上电与下电都在这里）。返回 TRUE = 模式 2 关闭两组
//   分页失败：不再下电、也不放公共段（vdec1 仍上电，公共段不能在它带电时断电），电源状态由下一次探测的判定核对
static BOOLEAN
vidVdec1ProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                   rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    V;         // vdec1 的快照（上电前与上电后，判定与出参的 CRU 读数都用它）
  RKG_VID_USNAP    Vd;        // vdec0 的快照（公共段的判定拒绝时重算判定；出参 Snap 的上电后与下电后两行也读它）
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_MMU_RUN  MmuRun;    // 模式 2 关闭两组分页的结果
  uint32_t         Vals[RKG_VID_PROBE_READ_COUNT];
  uint32_t         RstStage;  // 复位入口的内部失败段（VID_DEC1_RST_*）
  uint32_t         Res;
  NTSTATUS         St;
  BOOLEAN          MmuOpen = FALSE;
  BOOLEAN          RstBroken = FALSE;   // 1 = 复位入口的失败已把 vdec1 标为失效：下电带 RKG_VID_PWR_EVEN_BROKEN

  UNREFERENCED_PARAMETER(Vdec0On);
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC1, "vdec1", 0u);
  // 上电前的 vdec1 快照：PMU 或 CRU 没有映射时整块清零，判定与出参的 CRU 读数都无从做起，不执行任何阶段
  //   （公共段的上电表与 vdec1 的上电表写 PMU，写一个断电域之外的寄存器没有意义）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC1, &V);
  if (V.Vdec1.Valid == 0u) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOPMU_VDEC1, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_VDEC1_PWRCHK;
    Out->FailStep = 1u;
    return FALSE;
  }
  RkgVidVdec1SnapFlatten(&V.Vdec1, &Out->SnapVdec1[RKGPU_VID_PROBE_SNAP_BEFORE][0]);
  // 模式 1 与 2 要读写 vdec1 的窗口：资源表里没有时不为一次必然失败的读写上电，不执行任何阶段
  if (In->mode != RKG_VID_PROBE_MODE_OFF && Dev->Vid->HaveVdec1 == FALSE) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOWIN_VDEC1, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    return FALSE;
  }
  // vdec1 已失效（上一次的回退、下电或复位失败）时按状态拒绝，不执行任何阶段
  if (Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].State == RKG_VID_ST_BROKEN) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BROKEN_VDEC1, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_INVALID_DEVICE_STATE;
    return FALSE;
  }
  // 视频单元任一在运行时三种模式都按"设备忙"拒绝（vdec0 的上电链已上电，或 vdec1 已由自己的上电链上电）：
  //   三种模式的前提都是 PD_RKVDEC1 与公共段已断电，运行中的单元不能再上电一次。不执行任何阶段
  if (RkgVidIsRunning(Dev) || Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_VDEC1, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
    return FALSE;
  }
  // 先取公共段（掩码为 0 时先做"能否上电"的五域判定、再执行公共段的上电表），再为 vdec1 上电。
  //   取失败整条不执行：vdec1 一笔寄存器都不写，掩码保持原样
  GpuLogPersist();                     // 序列开始前落盘（公共段与 vdec1 的表写 PMU 的 D 行各自落盘）
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_VDEC1, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    if (Roll.Step != 0u) {             // 公共段上电失败后的回退也失败：掩码保持 0，公共段标失效（E 行已写）
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_ROLLBACK, &Roll);
    } else if (Fail.Step != 0u) {      // 公共段的上电表失败、回退完成
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_UP, &Fail);
    } else {
      // 判定拒绝（PMU 或 CRU 没有映射已在上面的快照有效项拒过）：用当前快照重算一次判定，把项、偏移与读数填进出参
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
      (VOID)RkgVidVdpuCanPowerOn(&Vd.Vdec0, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_PWRCHK, &Chk);
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    }
    return FALSE;
  }
  // vdec1 的上电（"能否为 vdec1 上电"判定、上电表与失败回退都在公共入口里）。判定拒绝与序列失败都停在这里，
  //   上电表失败时入口已按下电表切片回退到断电，这里不再下电，只放公共段
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VDEC1, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    if (St == STATUS_INVALID_DEVICE_STATE) {
      Out->Result = (uint32_t)St;      // 入口的"失效"拒绝已在上面的状态分支拦过，这里到不了；到不了时也如实给出
    } else if (Roll.Step != 0u) {      // 上电表失败后的回退也失败：vdec1 标失效（E 行已写）
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_ROLLBACK, &Roll);
    } else if (St == STATUS_DEVICE_NOT_READY) {
      // "能否为 vdec1 上电"判定拒绝：用当前快照重算一次判定填进出参（公共段刚上电，判定项与取引用之前未必相同）
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC1, &V);
      (VOID)RkgVidVdec1CanPowerOn(&V.Vdec1, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VDEC1_PWRCHK, &Chk);
      Out->Result = (uint32_t)St;
    } else {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_UP, &Fail);
    }
    goto Put;
  }
  // 上电完成：上电后的快照进出参（出参 Snap 的公共行与 vdec1 自己的行同一时刻重读，公共行与编码核的探测同用
  //   RkgVidSnapFlatten；模式 0 也要：判据里的门控与复位位读数就是 vdec1 这一行）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_ON][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC1, &V);
  RkgVidVdec1SnapFlatten(&V.Vdec1, &Out->SnapVdec1[RKGPU_VID_PROBE_SNAP_ON][0]);
  if (In->mode != RKG_VID_PROBE_MODE_OFF) {
    // "能否访问 vdec1"：不通过时不读也不写，整条下电。原因行与"能否为 vdec1 上电"的拒绝共用一个原因段
    if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VDEC1, NULL, &V, &Chk)) {
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VDEC1_ACCCHK, &Chk);
      goto PowerOff;
    }
    // 模式 2 的两段：先复位入口（软复位，等不到就绪时 CRU 复位，读 ID 核对，已打开分页的组关闭、两组重新打开
    //   分页指向设备级空页目录）。失败时不读数，按已执行的步骤整条下电；入口已把 vdec1 标为失效（段 1～5 都标），
    //   下电带 RKG_VID_PWR_EVEN_BROKEN 照常执行下电表（PMU 与 CRU）；段 5（已打开的一组关不掉，分页状态不明）
    //   不再下电、也不放公共段
    if (In->mode == RKG_VID_PROBE_MODE_RESET) {
      GpuLog('I', "video: probe unit %lu mode %lu: soft reset and open both iommu groups", (ULONG)In->unit,
             (ULONG)In->mode);
      GpuLogPersist();               // 第一笔写 vdec1 窗口的寄存器之前落盘：整机停在这里时日志的最后一行是这一行
      RtlZeroMemory(&Fail, sizeof(Fail));
      RstStage = 0u;
      St = RkgVidVdec1Reset(Dev, RKG_VID_VDEC1_RST_UP, NULL, &RstStage, &Fail, NULL);
      if (!NT_SUCCESS(St)) {
        RstBroken = TRUE;            // 入口的失败已把 vdec1 标为失效（空页目录分配失败不标，但那一支不带电无关紧要）
        Out->Result = (uint32_t)St;
        if (RstStage == VID_DEC1_RST_MMU_BROKEN) {
          RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_MMU, &Fail);
          goto AfterBroken;
        }
        RkgVidProbeFillFail(Out, (RstStage == VID_DEC1_RST_MMU) ? RKGPU_VID_PROBE_STAGE_VDEC1_MMU
                             : RKGPU_VID_PROBE_STAGE_VDEC1_RESET, &Fail);
        goto PowerOff;
      }
      MmuOpen = TRUE;
    }
    // 第一笔读之前落盘：卡在读 vdec1 寄存器上时，日志文件的最后一行是这一行
    GpuLog('I', "video: probe unit %lu mode %lu: reading %lu vdec1 registers", (ULONG)In->unit, (ULONG)In->mode,
           (ULONG)RKG_VID_PROBE_READ_COUNT);
    GpuLogPersist();
    vidVdec1ReadTable(Dev, Vals);
    GpuLog('I', "video: probe unit %lu mode %lu readings: id 0x%08x mmu0 dte 0x%08x status 0x%08x mmu1 dte 0x%08x "
           "status 0x%08x", (ULONG)In->unit, (ULONG)In->mode, Vals[RKG_VID_PROBE_READ_HWID],
           Vals[RKG_VID_PROBE_READ_DTE0], Vals[RKG_VID_PROBE_READ_ST0], Vals[RKG_VID_PROBE_READ_DTE1],
           Vals[RKG_VID_PROBE_READ_ST1]);
    Out->HwId = Vals[RKG_VID_PROBE_READ_HWID];
    RtlCopyMemory(Out->Mmu, &Vals[1u], sizeof(Out->Mmu));
    if (vidVdec1ReadsOk(Vals, &Chk) == 0u) {
      // 读数无效（产品号为 0 或 0xFFFFFFFF、任一组 STATUS 为 0xFFFFFFFF）：原因行与判定拒绝同一段。FailStep 是
      //   读数项的序号（1 产品号、2 组 0 STATUS、3 组 1 STATUS），FailOffset 是 vdec1 窗口内的偏移
      RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC1, "probe read", &Chk);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_VDEC1_READ, &Chk);
    }
    if (MmuOpen) {
      Ctx.Seq = vidVdec1SeqIommuOff;
      RtlZeroMemory(&MmuRun, sizeof(MmuRun));
      if (RkgVidMmuOffRunBank(&RkgVidSeqCb, &Ctx, &vidVdec1MmuBank, &MmuRun) != RKG_VID_MMU_OK) {
        RkgVidSeqLogFailGroup(vidVdec1SeqIommuOff, MmuRun.Group, &MmuRun.Seq);
        GpuLog('E', "video: paging close failed; the vdec1 unit is marked broken until the device restarts");
        RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
        Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
        RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_MMU, &MmuRun.Seq);
        goto AfterBroken;              // 关闭分页失败：不下电、不放公共段（分页状态不明，断电之前还要读它）
      }
    }
  }
PowerOff:
  // 下电与放公共段（判定拒绝、读数无效与模式 2 的复位失败也整条下电；下电任一步失败即停，vdec1 标失效）。
  //   下电失败时公共段的引用不能放：vdec1 仍上电，公共段不能在它带电时断电
  GpuLogPersist();
  RtlZeroMemory(&Fail, sizeof(Fail));
  St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDEC1, RstBroken ? RKG_VID_PWR_EVEN_BROKEN : 0u, &Fail);
  if (!NT_SUCCESS(St)) {
    Out->Result = (uint32_t)St;
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_DOWN, &Fail);
    goto After;
  }
Put:
  // 放公共段（掩码清到 0 时执行公共段的下电表；失败把 vdec1 标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_VDEC1, &Fail) != RKG_VID_SEQ_DONE) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_VDEC1_VDPU_DOWN, &Fail);
  }
After:
  // 下电后的快照（下电失败也把下电后的实际状态读进出参；没有执行到上电的失败在快照里如实反映）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC1, &V);
  RkgVidVdec1SnapFlatten(&V.Vdec1, &Out->SnapVdec1[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  return FALSE;
AfterBroken:
  // 关闭分页失败：不下电、不放公共段（分页状态不明，断电之前还要读它），电源状态由下一次探测的判定核对；
  //   "下电后"的两行快照反映带着打开的分页与电源的实际状态
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC1, &V);
  RkgVidVdec1SnapFlatten(&V.Vdec1, &Out->SnapVdec1[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  return TRUE;
}

// ---- 复位入口（VID-PLAT-RST，docs\video\platform\reset\design.md 的 vdec1 一节）----------------------------------------
// 次序：vdec1 窗口已映射 → 软复位 → 按 RkgVidVdec1ResetPlan 拉住再撤销 CRU 的五根（上电链与探测模式 2 只在等不到
//   0x480 的 bit9 时拉；引擎复位体一律拉：页错误之后只做软复位时，下一个作业以硬件超时结束。失败时表内已补撤销、
//   复位线不留在拉着）→ 读 ID 核对不为 0 与 0xFFFFFFFF → 已打开分页的组先关闭（按 STATUS 的分页位判，刚上电的
//   单元两组都没开，一笔关闭都不写）、两组重新打开分页指向设备级空页目录（打开的第 6 子步写 INT_MASK ← 0）。
//   段 1～5 的失败把 vdec1 标为失效（RkgVidUnitBroken），本次加载期间不再为它上电；设备级空页目录分配失败是主机的
//   资源问题，不标失效、vdec1 的分页保持原样（与编码核的同一支同口径）。不做"能否访问 vdec1"判定：调用者（vdec1 的
//   上电链、探测模式 2 与引擎复位体）已经判定过。
//   "vdec1 在运行"为真时进入（引擎复位体；下电链屏蔽写 0 失败时经停单元进入）：第一笔复位写之前先把两组 INT_MASK
//   写 0，再经同步例程清标志——复位保持期间窗口不可访问，ISR 不得再读它；先屏蔽后清标志，屏蔽之前的最后一路中断仍由
//   标志为真的 ISR 认领并清源（与编码核复位入口、下电链同一次序）。屏蔽写 0 失败时不复位：标失效、标志保留（ISR 仍认领
//   并清源）。复位成功后经同步例程把标志置回；两组屏蔽保持打开分页写下的 0，由复位体的 MaskOn 写回。进入时标志为假
//   （上电链、探测、下电链已清标志的停单元）则全程不改标志、不写屏蔽。
//   只复位 vdec1 自己，不照厂商把两个核都复位（本驱动不经 CCU）。调用者持 CtlLock、PASSIVE_LEVEL。

// 复位入口。返回 STATUS_SUCCESS（复位与两组分页的重新打开完成，vdec1 的判定拒绝段在这里结束）、
//   STATUS_DEVICE_NOT_READY（窗口没有映射，不写任何寄存器）、空页目录分配器的返回值（分页保持原样），或
//   STATUS_IO_DEVICE_ERROR（复位之前的屏蔽写 0 与段 1～5 的失败，vdec1 已标为失效；段 5 时分页状态不明，调用者不下电、
//   不放公共段）
static uint32_t vidVdec1IrqMask(PGPU_DEVICE Dev, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail);

NTSTATUS
RkgVidVdec1Reset (struct _GPU_DEVICE *Dev, uint32_t Mode, uint32_t *Done, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail,
                  RKG_VID_CHK *Chk)
{
  RKG_VID_SEQ_CTX    Ctx;
  RKG_VID_SEQ_FAIL   FailRst;
  RKG_VID_SEQ_FAIL   FailOff;
  RKG_VID_MMU_RUN    Mmu;
  RKG_VID_CHK        ChkLoc;
  RKG_VID_RESET_PLAN Plan;
  volatile UCHAR    *Win;
  uint32_t           Dte;
  uint32_t           HwId;
  uint32_t           G;
  uint32_t           Idx;
  uint32_t           Res;
  uint32_t           SoftOk;
  BOOLEAN            WasRunning;
  NTSTATUS           St;

  if (Done != NULL) {
    *Done = 0u;
  }
  if (Stage != NULL) {
    *Stage = 0u;
  }
  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Chk != NULL) {
    RtlZeroMemory(Chk, sizeof(*Chk));
  }
  Win = Dev->Vid->Vdec1;
  if (Dev->Vid->HaveVdec1 == FALSE || Win == NULL) {
    // 窗口：软复位写 vdec1 窗口，重新打开分页也写它。没有映射时不写任何寄存器，也不标失效（主机的资源问题，
    //   与 vdec0 的三个入口同一口径）
    Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].WinRefused++;
    if (Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].WinRefused == 1u) {
      GpuLog('W', "video: vdec1 reset refused: the vdec1 window is not mapped (window 0x%08llx, mapped %p); not a "
             "single register is written", (unsigned long long)Dev->Vid->Vdec1Phys.QuadPart, Win);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 0：进入时在运行：先把两组 INT_MASK 写 0，再经同步例程清标志，之后才写第一笔复位寄存器（次序与理由见函数头）
  WasRunning = Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running;
  if (WasRunning) {
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    if (vidVdec1IrqMask(Dev, vidVdec1SeqIrqOff, RKG_VID_IRQ_MASK_OFF, &FailRst) == 0u) {
      RkgVidSeqLogFail(vidVdec1SeqIrqOff, &FailRst);
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('E', "video: vdec1 reset failed before the soft reset: the two interrupt masks could not be written to 0; "
             "the vdec1 unit is marked broken until the device restarts (running flag kept)");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
      return STATUS_IO_DEVICE_ERROR;
    }
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);   // 在途的 ISR 读完之后才写复位寄存器
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC1, vidVdec1SeqSoftReset, 0u);
  if (Mode == RKG_VID_VDEC1_RST_UP) {
    GpuLog('I', "video: vdec1 reset start: soft reset, the cru reset if the ready bit never sets, then both iommu "
           "groups are reopened on the device level empty directory");
  } else {
    GpuLog('I', "video: vdec1 reset start (after an error): soft reset, then the cru reset, then both iommu groups "
           "are reopened on the device level empty directory");
  }
  RkgVidPersistForSeq(Dev);            // 第一笔写 vdec1 窗口的寄存器之前落盘
  // 1：软复位
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  SoftOk = RkgVidVdec1SeqSoftReset(&RkgVidSeqCb, &Ctx, &FailRst);
  if (SoftOk == 0u) {
    RkgVidSeqLogFail(vidVdec1SeqSoftReset, &FailRst);
  } else if (Done != NULL) {
    *Done |= RKG_VID_VDEC1_DONE_SOFT;
  }
  Plan = RkgVidVdec1ResetPlan(SoftOk, Mode);
  if (Plan.Hard != 0u) {
    // 2：拉 CRU 的复位线：软复位没有完成，或这是出错之后的复位（RkgVidVdec1SeqCruReset 失败时已补一笔撤销，不留
    //    复位线拉着）。用带 CRU 写前通知的执行器副本：拉住与撤销两笔之前各写一行 D 并落盘，卡在复位线上时日志文件
    //    的最后一行就是这一笔
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    Ctx.Seq = vidVdec1SeqCruReset;
    if (RkgVidVdec1SeqCruReset(&RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
      RkgVidSeqLogFail(vidVdec1SeqCruReset, &FailRst);
      if (Stage != NULL) {
        *Stage = VID_DEC1_RST_CRU;
      }
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('E', "video: vdec1 reset failed at stage %lu (cru): the vdec1 unit is marked broken until the device "
             "restarts", (ULONG)VID_DEC1_RST_CRU);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
      return STATUS_IO_DEVICE_ERROR;
    }
    if (Done != NULL) {
      *Done |= RKG_VID_VDEC1_DONE_CRU;
    }
  }
  // 3：读 ID 核对（复位之后的读写通路确认，判据与上电链、探测的读数判定第 1 项相同）
  HwId = READ_REGISTER_ULONG((volatile ULONG *)(Win + RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID]));
  if (HwId == 0u || HwId == 0xFFFFFFFFu) {
    RkgVidChkFail(&ChkLoc, 1u, RKG_VID_SP_VDEC1, RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID], HwId);
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC1, "vdec1 reset read", &ChkLoc);
    if (Chk != NULL) {
      *Chk = ChkLoc;
    }
    if (Fail != NULL) {                // 与编码核的复位入口同一填法：失败点按判定项填
      Fail->Step = ChkLoc.Item;
      Fail->Space = ChkLoc.Space;
      Fail->Off = ChkLoc.Off;
      Fail->Last = ChkLoc.Val;
    }
    if (Stage != NULL) {
      *Stage = VID_DEC1_RST_READ;
    }
    GpuLog('E', "video: vdec1 reset failed at stage %lu (read): the vdec1 unit is marked broken until the device "
           "restarts", (ULONG)VID_DEC1_RST_READ);
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 4：设备级空页目录（与 vdec0、编码核共用一张，没有分配过时按同一入口分配）。分配失败不标失效、分页保持原样
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: vdec1 reset: the device level empty page directory is not available 0x%08x; the two iommu "
           "groups keep their paging", St);
    return St;
  }
  // 5：已打开分页的组先关闭（按 STATUS 的分页位判）。关不掉时分页状态不明，断电之前还要读它：vdec1 标为失效，
  //    调用者不下电、也不放公共段
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    if ((READ_REGISTER_ULONG((volatile ULONG *)(Win + RkgVidMmuBase[G] + RKG_VID_MMU_STATUS)) &
         RKG_VID_MMU_ST_PAGING) == 0u) {
      continue;                        // 这一组没有打开分页：没有要关的
    }
    RtlZeroMemory(&FailOff, sizeof(FailOff));
    Ctx.Seq = vidVdec1SeqIommuOff;
    if (RkgVidMmuOffGroupBank(&RkgVidSeqCb, &Ctx, &vidVdec1MmuBank, G, &FailOff) == 0u) {
      RkgVidSeqLogFailGroup(vidVdec1SeqIommuOff, G, &FailOff);
      GpuLog('E', "video: paging close failed; the vdec1 unit is marked broken until the device restarts");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
      if (Stage != NULL) {
        *Stage = VID_DEC1_RST_MMU_BROKEN;
      }
      if (Fail != NULL) {
        *Fail = FailOff;
      }
      return STATUS_IO_DEVICE_ERROR;
    }
  }
  // 6：两组重新打开分页。任一组失败时已打开的一组按"关闭分页"倒序关掉，关不掉时同样标失效
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  Ctx.Seq = vidVdec1SeqIommuOn;
  Res = RkgVidMmuOnRunBank(&RkgVidSeqCb, &Ctx, &vidVdec1MmuBank, Dte, &Mmu);
  if (Res != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup(vidVdec1SeqIommuOn, Mmu.Group, &Mmu.Seq);
    Idx = VID_DEC1_RST_MMU;
    if (Res == RKG_VID_MMU_BROKEN) {
      RkgVidSeqLogFailGroup(vidVdec1SeqIommuOff, Mmu.RollGroup, &Mmu.Roll);
      GpuLog('E', "video: paging close failed; the vdec1 unit is marked broken until the device restarts");
      Idx = VID_DEC1_RST_MMU_BROKEN;
    } else {
      GpuLog('E', "video: vdec1 reset failed at stage %lu (mmu): the vdec1 unit is marked broken until the device "
             "restarts", (ULONG)VID_DEC1_RST_MMU);
    }
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
    if (Stage != NULL) {
      *Stage = Idx;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  if (Plan.Hard == 0u) {
    GpuLog('I', "video: vdec1 soft reset done; paging opened on both groups (dte 0x%08x)", Dte);
  } else {
    GpuLog('I', "video: vdec1 reset done (soft reset %s, cru reset done); paging opened on both groups (dte 0x%08x)",
           (SoftOk != 0u) ? "done" : "timed out", Dte);
  }
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, TRUE);    // 经同步例程置回：此后 ISR 才恢复读窗口
  }
  Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].CheckRefused = 0u;   // 判定拒绝与读数无效共用的原因段在复位成功时结束
  return STATUS_SUCCESS;
}

// ---- vdec1 的上电链与下电链（VID-PLAT-PWR-EN 的 vdec1 部分；调用点在整设备下电的 RkgVidLifeDown 与运行时电源的 ChainUp / ChainDown）--
// 上电链在 vdec0 的链之后（同一节点按需上电时）执行；下电链在 vdec0 的下电之前（与上电的
//   次序对称）。两处都在 PASSIVE_LEVEL、持 CtlLock。失败只关 vdec1：vdec0、AV1 与编码的门控、电源位、分页与
//   "在运行"标志不受影响，设备启动与回到 D0 不因此失败。
// 上电链的次序：取公共段引用（RkgVidVdpuGet：掩码为 0 时公共段单独上电，VideoEnable 为 0 的独立路径走这一支；
//   vdec0 已占着时只置位、不产生写）→ 重读快照、"能否为 vdec1 上电"判定（不通过时放引用、写一行 E、结束）→
//   vdec1 上电表 → 重读快照、"能否访问 vdec1" → 读 ID 核对不为 0 与 0xFFFFFFFF → 复位入口（软复位、CRU 复位备用、
//   读 ID 再核对、两组打开分页）→ 读两组的 STATUS、DTE_ADDR 写一行 I → 置"vdec1 在运行" → 建立引擎 3 的超时
//   定时器与复位工作项（RkgVidRstInit）→ 两组 INT_MASK ← 3。
//   置标志在打开屏蔽之前：标志为假期间到来的中断会被 ISR 丢掉，靠打开分页写死的 INT_MASK ← 0 保证它不会到来。
// 下电链的次序与 vdec0 的下电链相同：停引擎 3 的超时定时器与复位工作项（RkgVidRstDone）→ 两组 INT_MASK ← 0 →
//   清"vdec1 在运行" → 停单元（RkgVidEngPowerDownStop：清引擎 3 的队列，清掉了已启动的队首或引擎 3 还有扣留时
//   先复位单元）→ 两组关闭分页 → 还引擎 3 的扣留（RkgVidShadReleaseHeldEng）→ vdec1 下电表 → 放公共段引用。
//   先屏蔽再清标志：屏蔽之前的最后一路中断由标志为真的 ISR 认领并清源。屏蔽写 0 失败时清标志推到关闭分页之后
//   （关闭分页的第 3 子步会再写一次 0），在此之前标志仍为真，不会形成中断风暴（与 vdec0 的下电链同一规则）。
//   先停单元再关闭分页、关闭分页之后才还扣留：单元可能还在执行被清掉的作业，分页关掉之后它的访存不再经过影子页表。

// 上电链的失败阶段（E 行写它，收尾按它决定要关什么）
#define VID_DEC1_UP_VDPU    1u   // 取公共段失败：vdec1 的一笔都没写，引用也没有取到
#define VID_DEC1_UP_PWRCHK  2u   // "能否为 vdec1 上电"判定拒绝：引用要放回，vdec1 没有上电
#define VID_DEC1_UP_PWRSEQ  3u   // 上电表失败：入口已回退到断电，引用要放回
#define VID_DEC1_UP_ROLL    4u   // 上电表失败且回退也失败：vdec1 已标失效、电源状态不明，引用保留
#define VID_DEC1_UP_ACCCHK  5u   // "能否访问 vdec1"判定拒绝：已上电，按下电表回退
#define VID_DEC1_UP_READ    6u   // 读 ID 无效：已上电，按下电表回退
#define VID_DEC1_UP_RESET   7u   // 复位入口失败：分页已关（段 5 提前返回的那一支不走这里），按下电表回退
#define VID_DEC1_UP_IRQ     8u   // 两组 INT_MASK ← 3 失败：屏蔽写回 0，再按下电表回退

// 两组 INT_MASK 的一对写（打开 RKG_VID_IRQ_MASK_ON / 屏蔽 RKG_VID_IRQ_MASK_OFF），每笔读回整字核对（对照 vdec0
//   的两张屏蔽表）。写经执行器的写回调：vdec1 窗口的每一笔写之前写一行 D 并落盘（vidSeqWr）。返回 1 = 两笔都写好
//   并读回；0 = 停在失败的一组，Fail 填组号（Step）、窗口内偏移、期望值与最后读数
static uint32_t
vidVdec1IrqMask (PGPU_DEVICE Dev, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX Ctx;
  uint32_t        G;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC1, Seq, 0u);
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Off = RkgVidMmuBase[G] + RKG_VID_MMU_INT_MASK;
    uint32_t Rd;

    RtlZeroMemory(Fail, sizeof(*Fail));
    RkgVidSeqCb.Wr(&Ctx, RKG_VID_SP_VDEC1, Off, Val);
    Rd = RkgVidSeqCb.Rd(&Ctx, RKG_VID_SP_VDEC1, Off);
    if (Rd != Val) {
      Fail->Step = G + 1u;
      Fail->Space = RKG_VID_SP_VDEC1;
      Fail->Off = Off;
      Fail->Expect = Val;
      Fail->Last = Rd;
      Fail->Polls = 1u;
      return 0u;
    }
  }
  return 1u;
}

// 关闭两组的分页（下电链与上电链收尾共用）：先组 1 后组 0，序列名 vidVdec1SeqIommuOff。返回 RKG_VID_MMU_OK 或
//   RKG_VID_MMU_BROKEN（失败的一组与失败步在 Run 里）
static uint32_t
vidVdec1MmuOff (PGPU_DEVICE Dev, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC1, vidVdec1SeqIommuOff, 0u);
  return RkgVidMmuOffRunBank(&RkgVidSeqCb, &Ctx, &vidVdec1MmuBank, Run);
}

VOID
RkgVidVdec1LifeUp (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VDEC1];
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_MMU_RUN  MmuRun;
  uint32_t         Vals[RKG_VID_PROBE_READ_COUNT];
  uint32_t         HwId;
  uint32_t         RstStage;
  uint32_t         Res;
  uint32_t         Stage = 0u;
  uint32_t         Groups;
  uint32_t         PowerOff;
  BOOLEAN          MmuOpen = FALSE;
  BOOLEAN          KeepRun = FALSE;
  NTSTATUS         St = STATUS_SUCCESS;

  if (S->Enable == 0u) {
    return;                              // 开关为 0（显式关闭）：不为 vdec1 上电，一句日志都不记（值不存在时按缺省 1）
  }
  // 前置条件不满足时整条不执行，写一行 W（同一原因只在第一次写，之后只计数）。已在运行（重复的 D0）静默返回，
  //   与 vdec0 的同一支同一口径
  if (Dev->Vid->IrqResCount < RKG_VID_IRQ_RES_VDEC1) {
    Dev->Vid->Dec1IrqRefused++;
    if (Dev->Vid->Dec1IrqRefused == 1u) {
      GpuLog('W', "video: vdec1 power-on chain skipped: the resource table has no vdec1 interrupt pair (irq lines "
             "%lu, need %lu); the vdec1 unit stays off", Dev->Vid->IrqResCount, (ULONG)RKG_VID_IRQ_RES_VDEC1);
    }
    return;
  }
  if (Dev->Vid->HaveVdec1 == FALSE || Dev->Vid->Vdec1 == NULL) {
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: vdec1 power-on chain skipped: the vdec1 window is not mapped (window 0x%08llx, mapped "
             "%p); the vdec1 unit stays off", (unsigned long long)Dev->Vid->Vdec1Phys.QuadPart, Dev->Vid->Vdec1);
    }
    return;
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: vdec1 power-on chain skipped: state is broken since the last failed sequence");
    }
    return;
  }
  if (S->Running != FALSE) {
    return;
  }
  // 1：取公共段的引用（先取再判定，理由见本文件头注）
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_VDEC1, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    St = (Roll.Step != 0u || Fail.Step != 0u) ? STATUS_IO_DEVICE_ERROR : STATUS_DEVICE_NOT_READY;
    Stage = VID_DEC1_UP_VDPU;
    goto Unwind;
  }
  // 2：重读快照做"能否为 vdec1 上电"判定（公共段已上电：判定只看快照里的 PMU 位）。不通过时放引用、写一行 E、结束
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC1, &Snap);
  if (RkgVidVdec1CanPowerOn(&Snap.Vdec1, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC1, RkgVidUnitDescVdec1.ChkPowerOn, &Chk);
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_DEC1_UP_PWRCHK;
    goto Unwind;
  }
  // 3：vdec1 的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VDEC1, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (Roll.Step != 0u) ? VID_DEC1_UP_ROLL
            : ((St == STATUS_DEVICE_NOT_READY) ? VID_DEC1_UP_PWRCHK : VID_DEC1_UP_PWRSEQ);
    goto Unwind;
  }
  // 4：重读快照做"能否访问 vdec1"判定；不通过时不读也不写窗口，整条下电
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC1, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VDEC1, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_DEC1_UP_ACCCHK;
    goto Unwind;
  }
  // 5：读 ID 核对不为 0 与 0xFFFFFFFF。这是第一笔读 vdec1 窗口的寄存器，之前已经做过"能否访问"；读之前落盘一次，
  //    卡在读 vdec1 寄存器上时日志文件的最后一行就是这一行
  RkgVidPersistForSeq(Dev);
  HwId = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID]));
  if (HwId == 0u || HwId == 0xFFFFFFFFu) {
    RkgVidChkFail(&Chk, 1u, RKG_VID_SP_VDEC1, RkgVidProbeReadOff[RKG_VID_PROBE_READ_HWID], HwId);
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC1, "vdec1 power-on chain read", &Chk);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_DEC1_UP_READ;
    goto Unwind;
  }
  // 6：复位入口（软复位、CRU 复位备用、读 ID 再核对、已打开分页的组关闭、两组重新打开分页，打开的第 6 子步写
  //    INT_MASK ← 0）。分页关不掉的那一支（段 5）分页状态不明：E 行与失效已由入口写，vdec1 保持带电，引用不放
  RtlZeroMemory(&Fail, sizeof(Fail));
  RstStage = 0u;
  St = RkgVidVdec1Reset(Dev, RKG_VID_VDEC1_RST_UP, NULL, &RstStage, &Fail, NULL);
  if (!NT_SUCCESS(St)) {
    Stage = VID_DEC1_UP_RESET;
    if (RstStage == VID_DEC1_RST_MMU_BROKEN) {
      return;
    }
    goto Unwind;
  }
  MmuOpen = TRUE;
  // 7：读两组的 STATUS、DTE_ADDR（ID 用第 5 步的读数），写一行 I。读数只进日志：vdec1 还没有在开发板上过电，
  //    两组的读数没有可用的期望值（与编码核的链对这两个读数不判同一理由）
  vidVdec1ReadTable(Dev, Vals);
  Vals[RKG_VID_PROBE_READ_HWID] = HwId;
  GpuLog('I', "video: vdec1 power-on chain done: hwid 0x%08x, group 0 status 0x%08x dte 0x%08x, group 1 status "
         "0x%08x dte 0x%08x", Vals[RKG_VID_PROBE_READ_HWID], Vals[RKG_VID_PROBE_READ_ST0],
         Vals[RKG_VID_PROBE_READ_DTE0], Vals[RKG_VID_PROBE_READ_ST1], Vals[RKG_VID_PROBE_READ_DTE1]);
  // 8：置"vdec1 在运行"（链的倒数第二步，经同步例程置：在途的 ISR 读完之后才改）。置标志之前两组 INT_MASK 为 0
  //    （复位入口打开分页的第 6 子步写过）：这期间到来的中断没有认领者，靠屏蔽为 0 保证它不会到来
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, TRUE);
  // 引擎 3 的超时定时器、DPC 与复位工作项在这里建立，与下电链开头的 RkgVidRstDone 成对：RkgVidRstDone 不把
  //   VidRstInit 清回 0，只靠提交侧的兜底建立时，下一次上电之后"停止中"一直为 1、工作项已释放，超时与复位就失效。
  //   必须在"在运行"之后：工作项与 DPC 只在标志为真时动硬件。第 9 步失败走回退时不另停：下一次下电链的第 0 步停掉
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  // 9：两组 INT_MASK ← 页错误与总线错两位。标志已置，中断到来时 ISR 一定认领
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidVdec1IrqMask(Dev, vidVdec1SeqIrqOn, RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail(vidVdec1SeqIrqOn, &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_DEC1_UP_IRQ;
    goto Unwind;
  }
  S->UpCount++;
  S->CheckRefused = 0u;                  // 判定拒绝与读数无效共用的原因段在这里结束
  return;

Unwind:
  // 失败只关 vdec1，顺序固定：屏蔽（第 9 步失败过时）→ 清标志 → 关闭已打开的分组 → 下电表 → 放公共段。
  //   上电表的失败（第 3 步）入口已回退到断电，判定拒绝（第 2 步）与取引用失败（第 1 步）没有上过电，这三支
  //   只放（或保留）引用；回退也失败的那一支电源状态不明，引用保留、不再写任何寄存器
  Groups = (MmuOpen != FALSE) ? RKG_VID_MMU_GROUPS : 0u;
  PowerOff = (Stage >= VID_DEC1_UP_ACCCHK) ? 1u : 0u;
  GpuLog('E', "video: vdec1 power-on chain failed at stage %lu (0x%08x): turning the vdec1 unit off again (%lu "
         "paging group(s) to close, power off %lu)", Stage, St, Groups, PowerOff);
  if (Stage == VID_DEC1_UP_ROLL) {
    GpuLog('E', "video: the vdec1 unit is marked broken and its common-segment reference is kept (the power state "
           "is unknown); a device restart clears it");
    return;
  }
  if (Stage == VID_DEC1_UP_IRQ) {        // 第 9 步失败过：两组的屏蔽可能已经写了 3，先写回 0
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (vidVdec1IrqMask(Dev, vidVdec1SeqIrqOff, RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
      RkgVidSeqLogFail(vidVdec1SeqIrqOff, &Fail);
      KeepRun = TRUE;                    // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
    }
  }
  // 标志只可能在第 8 步之后为真（第 9 步失败的那一支）。标志为真时 ISR 一直认领这两路中断并清源，电平线不会无人撤
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
  }
  if (MmuOpen != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidVdec1MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup(vidVdec1SeqIommuOff, MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: vdec1 power-on chain unwind: closing the paging groups failed; the vdec1 unit stays "
             "broken until the device restarts");
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
      return;                            // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电，ISR 继续认领并清源
    }
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  if (PowerOff != 0u) {
    // 复位入口的失败已把 vdec1 标为失效：同样执行下电表（单元由上电表带到上电，下电表只写 PMU 与 CRU）
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDEC1, RKG_VID_PWR_EVEN_BROKEN, &Fail))) {
      GpuLog('E', "video: vdec1 power-on chain unwind: the power-off sequence failed; the vdec1 unit stays broken");
    }
  }
  // 放公共段的引用（掩码清到 0 时执行公共段的下电表——VideoEnable 为 0 的独立路径里这就是 PD_VDPU 断电；
  //   失败把 vdec1 标失效，E 行已写）
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_VDEC1, &Fail) != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: vdec1 power-on chain unwind: releasing the common segment failed; the vdec1 unit stays "
           "broken until the device restarts");
  }
}

VOID
RkgVidVdec1LifeDown (struct _GPU_DEVICE *Dev)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_VDEC1];
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  MmuRun;
  BOOLEAN          KeepRun = FALSE;
  uint32_t         Res;
  NTSTATUS         St;

  // 0：先停引擎 3 的超时定时器与复位工作项（置"停止中"、取消定时器、等"已排队"归零之后释放工作项）：之后不再有
  //    新的超时，也不会有一个工作项在单元已经断电之后才开始复位。在"在运行"的判断之前：上一次上电留下的那一套
  //    同样要停（与 vdec0、编码核 1 的下电链同一位置）
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  if (S->Running == FALSE) {
    return;                              // vdec1 没有上电（上电链没有成功，或已经下电）：一笔寄存器都不写
  }
  // 窗口已经解映射：读表、屏蔽与关闭分页都要访问窗口，一笔都不写，只清标志（ISR 另判窗口为空），写一行原因。
  //   清掉标志之后本次加载期间不会再进这个分支（上电链要求窗口已映射），这一行至多写一次
  if (Dev->Vid->HaveVdec1 == FALSE || Dev->Vid->Vdec1 == NULL) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: vdec1 power-off chain skipped: the vdec1 window is not mapped (window 0x%08llx, mapped "
             "%p); the unit is left as it is and its power state is checked by the next power-on check",
             (unsigned long long)Dev->Vid->Vdec1Phys.QuadPart, Dev->Vid->Vdec1);
    }
    return;
  }
  // 1：两组 INT_MASK ← 0，之后不会有新的 vdec1 中断
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidVdec1IrqMask(Dev, vidVdec1SeqIrqOff, RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
    RkgVidSeqLogFail(vidVdec1SeqIrqOff, &Fail);
    KeepRun = TRUE;                      // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
  }
  // 2：经同步例程清"vdec1 在运行"，在途的 ISR 已经读完并返回。屏蔽写 0 失败时本步不清：标志为真时 ISR 仍认领
  //    这两路中断并清源；先清标志则中断持续到来而无人在 ISR 里撤电平线，形成中断风暴
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
  }
  // 停单元（vid_reset.c 的 RkgVidEngPowerDownStop，与 vdec0、AV1、编码核 0 的下电链同一段）：清引擎 3 的整队（被中止的
  //   作业按失败上报完成）；清掉了已经启动、还没报完成的队首，或引擎 3 还有扣留时，先复位 vdec1（引擎描述的
  //   UnitReset，即 RkgVidVdec1Reset）——单元可能还在执行那个作业，复位之后再关闭分页。复位失败时单元可能仍在访存：
  //   不关闭分页、不下电、不放公共段，原因行由它写；标志的去向同关闭分页失败那一支。CRU 复位、读 ID 核对、关闭已打开
  //   的组与重新打开分页这几类失败，复位入口已把 vdec1 标为失效；窗口没有映射与设备级空页目录取不到两支入口不标
  //   失效（vdec1 引擎描述的 FailBreaks 为假，这里也不补标），但到不了这里：窗口在本链开头已核对，空页目录在上电链的
  //   复位入口里已分配，只随窗口解除映射一起释放
  if (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_VDEC1, "vdec1 power off") == RKG_VID_DOWN_FAIL) {
    return;
  }
  // 3：两组关闭分页（先组 1、后组 0）。失败：vdec1 仍带电、分页状态不明，标失效，公共段的引用不放，扣留不还
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidVdec1MmuOff(Dev, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup(vidVdec1SeqIommuOff, MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: vdec1 power-off chain step 3 (close the two paging groups) failed; the vdec1 unit stays "
           "powered and broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
    return;                              // 标志保留（KeepRun 那一支）：屏蔽不明而单元仍带电
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  // 还引擎 3 的扣留：两组分页已经关掉，vdec1 不会再按扣住的影子页表访存（与 vdec0 的下电链同一位置：关闭分页之前
  //   不还）。没有扣留时是空操作
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  // 4：vdec1 的下电表（4 个设计步 7 个子步）。失败：入口写失败行并标失效；公共段的引用不放（vdec1 仍上电）
  RtlZeroMemory(&Fail, sizeof(Fail));
  St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDEC1, 0u, &Fail);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: vdec1 power-off chain step 4 (power off) failed 0x%08x; the vdec1 unit stays broken until "
           "the device restarts", St);
    return;
  }
  // 5：放公共段的引用（掩码清到 0 时执行公共段的下电表）。失败：引用位已清而 PD_VDPU 可能仍上着电，单元还没标失效时在这里
  //    补标（公共段的下电表失败时放引用已标过），E 行已由它写。vdec1 不持低速段，收尾只有这一段
  RtlZeroMemory(&Fail, sizeof(Fail));
  Res = RkgVidVdpuPut(Dev, RKG_VID_UNIT_VDEC1, &Fail);
  if (Res != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: vdec1 power-off chain step 5 (release the common segment) failed (result %lu); the vdpu "
           "reference bit is cleared while the common segment may still be powered and the vdec1 unit is marked "
           "broken until the device restarts", (unsigned long)Res);
    if (S->State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC1);
    }
    return;
  }
  // 下电表与公共段都放好之后才计下电次数并写完成行：完成行与 down 计数只在这时成立，失败的那几支写到 E 行为止
  S->DownCount++;
  // I 行带中断的各计数（与 vdec0 下电链的同一写法，取 vdec1 自己的计数）：isr 与 dpc 是 ISR 认领与 DPC 处理 vdec1
  //   两路中断的次数；vdec1 的八个数按 RKG_VID_VDEC0_ST_FIRST 起的位序（位义与 vdec0 相同），每组的三个数按页错误读、
  //   页错误写、总线读错误
  GpuLog('I', "video: vdec1 power-off chain done (chains up %lu, down %lu; irq isr %lu dpc %lu; vdec1 %lu %lu %lu %lu "
         "%lu %lu %lu %lu; group 0 page %lu write %lu bus %lu; group 1 page %lu write %lu bus %lu)",
         S->UpCount, S->DownCount, Dev->Vid->IrqVdec1IsrCount, Dev->Vid->IrqVdec1DpcCount,
         Dev->Vid->IrqVdec1Count[0], Dev->Vid->IrqVdec1Count[1], Dev->Vid->IrqVdec1Count[2], Dev->Vid->IrqVdec1Count[3],
         Dev->Vid->IrqVdec1Count[4], Dev->Vid->IrqVdec1Count[5], Dev->Vid->IrqVdec1Count[6], Dev->Vid->IrqVdec1Count[7],
         Dev->Vid->IrqVdec1MmuCount[0][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid->IrqVdec1MmuCount[0][RKG_VID_IRQ_KIND_PAGE_WR],
         Dev->Vid->IrqVdec1MmuCount[0][RKG_VID_IRQ_KIND_BUS],
         Dev->Vid->IrqVdec1MmuCount[1][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid->IrqVdec1MmuCount[1][RKG_VID_IRQ_KIND_PAGE_WR],
         Dev->Vid->IrqVdec1MmuCount[1][RKG_VID_IRQ_KIND_BUS]);
}

// 单元描述里的两条链（运行时的节点 1 下电与上电）：调用整条链并按单元的实际状态回答。上电完成 = "vdec1 在运行"为真；
//   下电完成 = "vdec1 在运行"为假且单元没有标为失效
static BOOLEAN
vidVdec1ChainUp (PGPU_DEVICE Dev)
{
  RkgVidVdec1LifeUp(Dev);
  return (Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running != FALSE) ? TRUE : FALSE;
}

static BOOLEAN
vidVdec1ChainDown (PGPU_DEVICE Dev)
{
  RkgVidVdec1LifeDown(Dev);
  return ((Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running == FALSE) &&
          (Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 vdec1 一节）----------------------------------
// vdec1 的两路电平中断（解码核 SPI 97、它的 IOMMU SPI 98）进 GPU 的同一个 ISR：由 video_hw.c 的 RkgVidIsrAll 按
//   RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidVdec1Isr，排在编码核 0、编码核 1 的分支之后（vdec1 不在
//   RkgVidDpcOrder 里，Dpc 槽为 NULL）。ISR 只在"vdec1 在运行"为真时读
//   寄存器：读 vdec1 的 function 段 0x480 与两组的 INT_STATUS，按 vdec0 的同一顺序清源（与 vdec0 同一个函数
//   RkgVidMmuIsrGroup，窗口换成 vdec1 的），把读数用原子操作并进待处理位，排 DPC 并返回 TRUE；两处都是 0 时不认领。
//   待处理位只有一个取走者：vdec.c 的 RkgVidJobDpc（经 vidVdec1JobDpc）取走、交引擎 3 的作业判定并逐位计数、
//   写第一行。取走之后才到的位留在待处理位里：ISR 每次认领都排 DPC，下一次 DPC 一定处理它们（与 vdec0 同一规则）。

BOOLEAN
RkgVidVdec1Isr (PGPU_DEVICE Dev)
{
  uint32_t I;
  uint32_t Rsts;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running == FALSE || Dev->Vid->Vdec1 == NULL) {
    return FALSE;                                  // vdec1 没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  Rsts = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + RKG_VID_VDEC1_RSTS));   // function 段 0x380
  if (Rsts != 0u) {
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + RKG_VID_VDEC1_RSTS), 0u);     // 撤掉电平线，同时清状态位
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendVdec1, (LONG)Rsts);
    Claimed = 1u;
  }
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    if (RkgVidMmuIsrGroup(Dev->Vid->Vdec1, RkgVidMmuBase, I, &Dev->Vid->IrqPendVdec1Mmu[I],
                          &Dev->Vid->IrqVdec1Iova[I], &Dev->Vid->IrqVdec1Status[I]) != 0u) {
      Claimed = 1u;
    }
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 两处都是 0：不是 vdec1 的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVdec1IsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// ---- 引擎适配（VID-ENG-JOB）：vdec1（引擎 3）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

// vdec1 的两组 IOMMU 的诊断读数：字段与 vidMmuSnap 相同，窗口换成 vdec1 的（组基址 +0x700、+0x740，与 vdec0 相同）。
//   "在运行"取 vdec1 自己单元的标志：vdec1 不挂在 vdec0 的上电链之下，视频不可用而 vdec1 在运行（公共段的独立路径）
//   时它自己的组照读。vdec1 不在运行或窗口没有映射时一笔都不读，各项填 0xFFFFFFFF
static VOID
vidEngVdec1MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running == FALSE) || (Dev->Vid->Vdec1 == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

// vdec1 的出错状态字 0x384～0x39C：字段与 vidDecErrSnap 相同，窗口与"在运行"换成 vdec1 自己的（0x384～0x39C 在
//   窗口内的偏移两个核相同，同一 IP）。前提与 vidEngVdec1MmuSnap 相同
static VOID
vidEngVdec1DecErrSnap (PGPU_DEVICE Dev, RKG_VID_DEC_ERR *E)
{
  uint32_t Raw[RKG_VID_JOB_ERRINFO_WORDS];
  uint32_t I;

  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    Raw[I] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running != FALSE) && (Dev->Vid->Vdec1 != NULL)) {
    for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
      Raw[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec1 + RKG_VID_JOB_WIN + RKG_VID_JOB_REG_ERRINFO +
                                                      4u * I));
    }
  }
  RkgVidDecErrDecode(Raw, E);
}

// vdec1 的故障解码：与 vdec0 同一种（RkgVidMmuFault），读数取 vdec1 的 ISR 记下的那一组（video_vdec1_hw.c 的
//   RkgVidVdec1Isr 并进 vdec1 自己的待处理位之前记下）
static VOID
vidEngVdec1Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid->IrqVdec1Status[Group], Dev->Vid->IrqVdec1Iova[Group], F);
}

// vdec1 的窗口：第二个解码核的窗口（0xFDC48000）。与 vdec0 同一 IP，作业描述与切换表都用 vdec0 的，窗口由引擎描述给；
//   "在运行"标志是 vdec1 自己单元的（Unit[RKG_VID_UNIT_VDEC1].Running），ISR 的门控用的是同一个标志
static volatile UCHAR *
vidEngVdec1Window (PGPU_DEVICE Dev)
{
  return Dev->Vid->Vdec1;
}

// vdec1 的两组 IOMMU 组表：组基址偏移与 vdec0 相同（窗口 +0x700、+0x740），寄存器组换成 vdec1 的窗口
//   （RkgVidMmuOnRunBank / RkgVidMmuOffRunBank / RkgVidMmuSwitchRunBank 按它生成表）
static const RKG_VID_MMU_BANK vidEngVdec1MmuBank = { RkgVidMmuBase, RKG_VID_SP_VDEC1, 2u, 0u };

// vdec1 的切换页目录：与 vdec0 同一张切换表（RkgVidMmuSwitchTable），组表换成上面 vdec1 的那份。DirPa 是提交时记下的
//   第 2 版影子目录物理地址（vdec1 与 vdec0 共用每进程那一份）；DteOut 给调用者的日志与读回核对用
static uint32_t
vidEngVdec1Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VDEC1, 0u);
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCb, &Sc, &vidEngVdec1MmuBank, Dte, Out);
}

// vdec1 的单元复位：软复位之后一律按 CRU 复位表拉住再撤销五根复位线、读 ID 核对、两组重新打开分页指向设备级空页
//   目录（video_vdec1_hw.c 的 RkgVidVdec1Reset，用途 RKG_VID_VDEC1_RST_ERROR）。只做软复位不够：开发板实测页错误之后
//   软复位的就绪位仍然置起，但下一个作业以硬件超时结束、一个像素都没有写出；与 vdec0 的软复位加硬复位同一做法。
//   软复位完成时累加本引擎的软复位计数，CRU 复位完成时累加硬复位计数（复位完成一行的 soft 与 hard 两数）。成功回
//   STATUS_SUCCESS；失败时入口已把 vdec1 标为失效（空页目录分配失败不标，分页保持原样）。打开分页的表里已含两组
//   INT_MASK ← 0（页错误与总线错两位），调用者在复位体里经 MaskOn 写回
static NTSTATUS
vidEngVdec1UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  uint32_t Done = 0u;
  NTSTATUS St = RkgVidVdec1Reset(Dev, RKG_VID_VDEC1_RST_ERROR, &Done, NULL, NULL, NULL);

  if ((Done & RKG_VID_VDEC1_DONE_SOFT) != 0u) {
    InterlockedIncrement(&E->VidRecoverSoft);
  }
  if ((Done & RKG_VID_VDEC1_DONE_CRU) != 0u) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// vdec1 复位之后的屏蔽补写：两组 INT_MASK ← 页错误与总线错两位，每笔读回核对（对照 vdec0 的 RkgVidIrqMaskOn，
//   它写的是 vdec0 的两组，不能按引擎复用）。vdec1 不在运行或窗口没有映射时一笔都不写：上电链的同一口径
static NTSTATUS
vidEngVdec1MaskOn (PGPU_DEVICE Dev)
{
  RKG_VID_SEQ_CTX Ctx;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t        G;

  if (Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running == FALSE || Dev->Vid->Vdec1 == NULL) {
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC1, "vdec1-irq-mask-on", 0u);
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Off = RkgVidMmuBase[G] + RKG_VID_MMU_INT_MASK;
    uint32_t Rd;

    RtlZeroMemory(&Fail, sizeof(Fail));
    RkgVidSeqCb.Wr(&Ctx, RKG_VID_SP_VDEC1, Off, RKG_VID_IRQ_MASK_ON);
    Rd = RkgVidSeqCb.Rd(&Ctx, RKG_VID_SP_VDEC1, Off);
    if (Rd != RKG_VID_IRQ_MASK_ON) {
      Fail.Step = G + 1u;
      Fail.Space = RKG_VID_SP_VDEC1;
      Fail.Off = Off;
      Fail.Expect = RKG_VID_IRQ_MASK_ON;
      Fail.Last = Rd;
      Fail.Polls = 1u;
      RkgVidSeqLogFail("vdec1-irq-mask-on", &Fail);
      return STATUS_IO_DEVICE_ERROR;
    }
  }
  return STATUS_SUCCESS;
}

// vdec1 的页错误行与事件的状态字段：vdec1 的 ISR 记下的那一组 STATUS
static uint32_t
vidEngVdec1PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid->IrqVdec1Status[Group];
}

// ---- vdec1（引擎 3）的日志行：行文与 vdec0 相同，两组 IOMMU 的读数换成 vdec1 的（vidEngVdec1MmuSnap）。页错误的
//      各行、拒绝启动与补写行不读 IOMMU，与 vdec0 共用同一批函数
static VOID
vidLogVdec1Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前两组 IOMMU 的状态：上一个作业留下的页错误或停顿在这里就能看到 */
  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x dte 0x%08x/0x%08x", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa, RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps,
         Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Dte[0], Mmu.Dte[1]);
}

static VOID
vidLogVdec1SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x/0x%08x dte 0x%08x/0x%08x; the "
         "start bit is not written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group,
         Sw->Seq.Step, RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls,
         Mmu.Status[0], Mmu.Status[1], Mmu.Dte[0], Mmu.Dte[1], Fails);
}

static VOID
vidLogVdec1Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：两组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u page directory switched: dte 0x%08x read back 0x%08x/0x%08x, iommu status "
         "0x%08x/0x%08x; paging was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x",
         J->FenceId, Dte, Mmu.Dte[0], Mmu.Dte[1], Mmu.Status[0], Mmu.Status[1], Sw->PagingOff, Sw->FaultAck);
}

static VOID
vidLogVdec1Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                 const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (%s): pid %p, 0x380 = 0x%08x, fail bits 0x%08x, 0x384/0x388/0x38C = "
         "0x%08x/0x%08x/0x%08x, error mb x %u y %u; iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
         "fault addr 0x%08x/0x%08x; the video engine is reset before the next job",
         S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Err->Raw[0],
         Err->Raw[1], Err->Raw[2], Err->ErrMbX, Err->ErrMbY, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0],
         Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
}

// vdec1 的日志行：四个读 IOMMU 的行文用 vdec1 自己的（vidLogVdec1*），页错误各行与 vdec0 共用（行文不读窗口），
//   生命周期四行用引擎号与节点序的那一套（"vdec: engine 3 (node 1): ..."）。vdec1 收作业之后这些行才会出现
static const VID_ENG_LOG vidLogVdec1 = {
  .ShadWord = "dir ", .Start = vidLogVdec1Start, .SwFail = vidLogVdec1SwFail, .Switched = vidLogVdec1Switched,
  .Fail = vidLogVdec1Fail, .PfHit = vidLogVdec0PfHit, .PfNoJob = vidLogVdec0PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogVdec0PfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogEngQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

const RKG_VID_ENG_DESC RkgVidEngDescVdec1 = {
  // vdec1：VDPU381 的第二个解码核，节点 1 的第二引擎。子单元号与 vdec0 相同（同一 IP，写表与校验通用），
  //   作业描述也用 vdec0 的（RkgVidJobVdec0，窗口由本描述的 Window 给）；切换页目录与单元复位用 vdec1 自己的
  //   窗口与组表、平台侧的复位入口（video_vdec1_hw.c 的 RkgVidVdec1Reset）。作业从两引擎节点的分派进它
  //   （vidMcSubmit），VideoDec1 为 0 或上电失败时它的队列保持为空
  .Unit = RKG_VID_SUB_UNIT_VDPU381, .PwrUnit = RKG_VID_UNIT_VDEC1, .Window = vidEngVdec1Window,
  .Job = &RkgVidJobVdec0, .SwitchDir = vidEngVdec1Switch, .UnitReset = vidEngVdec1UnitReset,
  .MaskOn = vidEngVdec1MaskOn, .MmuSnap = vidEngVdec1MmuSnap, .RstLine = "vdec: engine 3 (node 1): engine reset",
  .RstWhyName = RkgVidRstWhyName, .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqVdec1IsrCount),
  .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqVdec1MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 2u,
  .LogWho = "vdec:", .FaultDecode = vidEngVdec1Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = FALSE, .NoWindow = NULL,
  .DecErrSnap = vidEngVdec1DecErrSnap, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut,
  .PfStatus = vidEngVdec1PfStatus,
  .PfDirRead = vidPfDirV2,
  .Log = &vidLogVdec1, .Sys = &RkgVidEngSysVdec1, .NodeEarly = RKG_VID_NODE_DECODE,
  .Rcb = &RkgVidRcbWinVdec1,                   // 与 vdec0 同一 IP、共用每进程的那份影子：窗口是它自己那段 SRAM
};
