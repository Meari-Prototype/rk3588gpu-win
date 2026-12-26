// video_jpege_hw.c：VEPU121（四核 JPEG 编码）的四个单元描述、Parameters\VideoJpegeCores 的读取与按需探测（单元 7）、
//   每核的上电链与下电链、八路中断的 ISR 与 DPC、按核的单元复位入口，四个引擎回调要的窗口、切换页目录与屏蔽补写，
//   以及结果读回（按执行作业的核读 0x0D4 与 0x1A0，RkgVidJpegeResultSnap）。
//   四个核各一份 RKG_VID_UNIT_DESC，描述里的步骤表、判定、IOMMU 的 Bank 与两条链取自 video_jpege_calc.h 的按核号的
//   表；开关（VideoJpege 与 VideoJpegeCores）在 RkgVidSwitchesRead 里读；两条链由整设备下电的 RkgVidLifeDown 与运行时电源的 ChainUp / ChainDown 按核调用，四个节点报出之后运行时电源的
//   组件表里各有一个组件，描述里的 ChainUp / ChainDown 由它按组件调用。每核的上电链在读开关 VideoJpegeClrCache 之后
//   为自己的引擎建立超时定时器与复位工作项（RkgVidRstInit），下电链开头停掉（RkgVidRstDone）。
//   探测（Escape VIDEO_PROBE 的单元 7）按 Parameters\VideoJpegeCores 选中的核依次做：先取 VDPU 公共段与低速段，
//   再对每个核上电、访问判定、读寄存器或复位，最后反序下电并放两段。核 n 的窗口只在该核"能否访问"通过之后读写；
//   写门控、复位线、窗口与 IOMMU 之前写一行 D 并落盘。窗口基址 0xFDBA0000，核 n 的寄存器组在 +n × 0x4000，
//   IOMMU 一组在 +0x800，清缓存寄存器在 +0xC10（含义不明，模式 1 最后读）。
//   寄存器位与写协议见 docs\video\platform\power-clock\platform.md 的 aclk_jpeg_encoder0～3、hclk_jpeg_encoder0～3
//   两行与 VDPU 的复位位一节，步骤表与判定见 docs\video\platform\power-clock\design.md 的 VEPU121 一节与
//   docs\video\platform\reset\design.md 的 VEPU121 四核一节，出参与日志行见
//   docs\video\platform\diagnostics\reference.md。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescJpege0～3。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）

// ---- 单元描述 --------------------------------------------------------------------------------------------------------
// 四个核的描述只有按核的项不同：两项判定的核号、上下电序列的核号、日志里的核名与失效行的主语。四份由同一个宏出，
//   代码不按核号分支。探测体只挂在核 0 的描述上（探测单元 7 指向它，一次探测读选中的核）
static uint32_t
vidJpeCanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidJpeCanPowerOn(&S->Jpe, Chk);
}

#define VID_JPEGE_ACCESS(N)                                                                               \
static uint32_t                                                                                           \
vidJpe##N##CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)                                          \
{                                                                                                         \
  return RkgVidJpeCanAccess(&S->Jpe, (N), Chk);                                                           \
}

#define VID_JPEGE_SEQ(N)                                                                                  \
static uint32_t                                                                                           \
vidJpe##N##SeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)   \
{                                                                                                         \
  return RkgVidJpeSeqPowerOn((N), Cb, Ctx, Fail, Roll);                                                   \
}                                                                                                         \
static uint32_t                                                                                           \
vidJpe##N##SeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)                          \
{                                                                                                         \
  return RkgVidJpeSeqPowerOff((N), Cb, Ctx, Fail);                                                        \
}

VID_JPEGE_ACCESS(0)
VID_JPEGE_ACCESS(1)
VID_JPEGE_ACCESS(2)
VID_JPEGE_ACCESS(3)
VID_JPEGE_SEQ(0)
VID_JPEGE_SEQ(1)
VID_JPEGE_SEQ(2)
VID_JPEGE_SEQ(3)

static BOOLEAN vidJpeProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In,
                                const RKG_VID_USNAP *Vdec0On, rkgpu_esc_video_probe_out *Out);

// 四条链（每个核一条上电链与一条下电链，运行时电源按单元调用）：定义在"上电链与下电链"一段
#define VID_JPEGE_CHAIN_DECL(N)                                                                            \
static BOOLEAN vidJpe##N##ChainUp (PGPU_DEVICE Dev);                                                       \
static BOOLEAN vidJpe##N##ChainDown (PGPU_DEVICE Dev);
VID_JPEGE_CHAIN_DECL(0)
VID_JPEGE_CHAIN_DECL(1)
VID_JPEGE_CHAIN_DECL(2)
VID_JPEGE_CHAIN_DECL(3)

// 四个描述：开关名四个核共用 Parameters\VideoJpegeCores 与 Parameters\VideoJpege（读法与写回在 video_hw.c 的
//   vidUnitSwitchRead，核掩码由本文件的 RkgVidJpegeCoresRead 读）。视频开关由核 0 的描述读一次，其余三个描述的同
//   名字段留作日志里的对象名。上电链与下电链各按核一份（ChainUp / ChainDown），运行时电源按单元调用（四核各有自己
//   的组件，节点接入之后才会被调）。整族一份的四个槽只填核 0 的描述（宏参数 ISR、DPC、DOWN、CORES，核 1～3 传 NULL，
//   与 BODY 同一约定）：RkgVidJpegeIsr 自己循环四核、RkgVidJpegeDpc 一次计四核、RkgVidJpegeLifeDown 一起关四核
//   （video_hw.c 的 RkgVidIsrAll、RkgVidDpcAll、RkgVidLifeDown 按次序表经核 0 的描述调它们），
//   RkgVidJpegeCoresRead 由 RkgVidSwitchesRead 经核 0 的描述读一次
#define VID_JPEGE_DESC(NAME, N, TAG, BROKEN, SWUNIT, BODY, ISR, DPC, DOWN, CORES)                         \
const RKG_VID_UNIT_DESC NAME = {                                                                          \
  .Ix = RKG_VID_UNIT_JPEGE##N, .Tag = TAG, .Broken = BROKEN,                                               \
  .SeqUp = "jpe" #N "-power-on", .SeqDown = "jpe" #N "-power-off", .SeqRoll = "jpe" #N "-rollback",        \
  .ChkPowerOn = "jpe" #N " power-on", .ChkAccess = "jpe" #N " access",                                     \
  .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },                                                            \
  .Names = RkgVidJpeSeqNames, .NameCount = RKG_VID_JPEGE_SEQ_NAMES,                                        \
  .SnapRegs = RkgVidJpeSnapRegs, .SnapCount = RKG_VID_JPEGE_SNAP_REGS,                                     \
  .CanPowerOn = vidJpeCanPowerOn, .CanAccess = vidJpe##N##CanAccess,                                       \
  .SeqPowerOn = vidJpe##N##SeqUp, .SeqPowerOff = vidJpe##N##SeqDown,                                       \
  .ChainUp = vidJpe##N##ChainUp, .ChainDown = vidJpe##N##ChainDown,                                        \
  .Isr = ISR, .Dpc = DPC, .LifeDown = DOWN, .ReadCores = CORES,                                            \
  /* 缺省开：值不存在时按 1 处理，节点照报、第一次用到时上电（四核共用一个开关） */                 \
  .SwName = L"VideoJpege", .SwNameA = "VideoJpege", .SwUnit = SWUNIT,                                      \
  .SwOnWhen = "when the node is first used (a video context or the first submission)",                    \
  .SwDefaultOn = 1u,                                                                                       \
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION_JPEGE, .ProbeVdec0 = FALSE,                                    \
  .ProbeRefMode = RKG_VID_PROBE_REF_MODE, .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_JPEGE,                  \
  .ProbeHaveWin = NULL,                                                                                    \
  .ProbeBody = BODY,                                                                                       \
  .ProbeAfter = NULL,                                                                                      \
};


VID_JPEGE_DESC(RkgVidUnitDescJpege0, 0, "jpe0 ", "the core is marked broken", "the jpege core 0",
               vidJpeProbeBody, RkgVidJpegeIsr, RkgVidJpegeDpc, RkgVidJpegeLifeDown, RkgVidJpegeCoresRead)
VID_JPEGE_DESC(RkgVidUnitDescJpege1, 1, "jpe1 ", "the core is marked broken", "the jpege core 1", NULL,
               NULL, NULL, NULL, NULL)
VID_JPEGE_DESC(RkgVidUnitDescJpege2, 2, "jpe2 ", "the core is marked broken", "the jpege core 2", NULL,
               NULL, NULL, NULL, NULL)
VID_JPEGE_DESC(RkgVidUnitDescJpege3, 3, "jpe3 ", "the core is marked broken", "the jpege core 3", NULL,
               NULL, NULL, NULL, NULL)

// ---- Parameters\VideoJpegeCores --------------------------------------------------------------------------------------
// 四位掩码：0xF 缺省（四个核）；有 bit4 及以上取低 4 位并写一行 W；低 4 位为 0 时不选任何核并写一行 W。换算纯函数是
//   video_calc.h 的 RkgVidJpegeCoresPlan，探测与上电链读同一份结果。同一原因只在第一次写行、取值变化时重写一行
ULONG
RkgVidJpegeCoresRead (PGPU_DEVICE Dev)
{
  HANDLE         Key = NULL;
  ULONG          Value = 0;
  NTSTATUS       St;
  uint32_t       Mask;
  uint32_t       Warn = 0u;
  uint32_t       Present;

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (Key != NULL) {
    St = GpuRegQueryULong(Key, L"VideoJpegeCores", &Value);
    ZwClose(Key);
  }
  // 键或值不存在按缺省 0xF；读到别的失败按"值存在但读不出来"，按缺省处理并写一行 W（同一原因只写第一次）
  Present = NT_SUCCESS(St) ? 1u : 0u;
  if (!NT_SUCCESS(St) && St != STATUS_OBJECT_NAME_NOT_FOUND) {
    if ((Dev->Vid->JpegeCoresShown & RKG_VID_JPEGE_CORES_W_READ) == 0u) {
      Dev->Vid->JpegeCoresShown |= RKG_VID_JPEGE_CORES_W_READ;
      GpuLog('W', "video: jpege cores: Parameters\\VideoJpegeCores is not a readable REG_DWORD (0x%08x); using 0x%x",
             St, RKG_VID_JPEGE_CORES_ALL);
    }
    Present = 0u;
  }
  Mask = RkgVidJpegeCoresPlan(Present, (uint32_t)Value, &Warn);
  Dev->Vid->JpegeCores = Mask;
  if (Warn != 0u) {
    if ((Warn & RKG_VID_JPEGE_CORES_W_EXCESS) != 0u &&
        ((Dev->Vid->JpegeCoresShown & RKG_VID_JPEGE_CORES_W_EXCESS) == 0u ||
         Dev->Vid->JpegeCoresValue != Value)) {
      Dev->Vid->JpegeCoresShown |= RKG_VID_JPEGE_CORES_W_EXCESS;
      GpuLog('W', "video: jpege cores: Parameters\\VideoJpegeCores 0x%08lx has bits above bit 3; using the low four "
             "bits (mask 0x%x)", Value, Mask);
    }
    if ((Warn & RKG_VID_JPEGE_CORES_W_ZERO) != 0u &&
        ((Dev->Vid->JpegeCoresShown & RKG_VID_JPEGE_CORES_W_ZERO) == 0u ||
         Dev->Vid->JpegeCoresValue != Value)) {
      Dev->Vid->JpegeCoresShown |= RKG_VID_JPEGE_CORES_W_ZERO;
      GpuLog('W', "video: jpege cores: Parameters\\VideoJpegeCores 0x%08lx selects no core; the jpege units stay off "
             "for this probe or power-on chain", Value);
    }
  }
  Dev->Vid->JpegeCoresValue = Value;
  return (ULONG)Mask;
}

// ---- 探测单元 7（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）------------------------------------------------------------
// 单元 7 的探测由 video_hw.c 的 RkgVidProbe 按核 0 的描述分发（ProbeVdec0 为 FALSE：不执行 vdec0 的上电表，经
//   RkgVidVdpuGet / RkgVidVdpuLowGet 取两段）。公共段做入口校验、开始行与上电前的 vdec0 快照，本文件做其余的一切：
//   选核、取放两段、每核的上下电与读数。窗口写的 D 行由驱动的 MMIO 写回调做（行首是上下文的序列名）；门控与复位位
//   的写经 RkgVidSeqCbCru 的写前通知写 D 行并落盘；模式 2 逐笔做的 CRU 复位在每一笔 CRU 写之前另写一行。

// 三组五项 CRU 读数从快照抄进出参（每组：CLKSEL_CON(98)、GATE_CON(44)、(45)、SOFTRST_CON(44)、(45)）
static VOID
vidJpeFillCru (const RKG_VID_JPE_SNAP *S, uint32_t *Clksel98, uint32_t *Gate44, uint32_t *Gate45, uint32_t *Rst44,
               uint32_t *Rst45)
{
  *Clksel98 = S->Sel98;
  *Gate44 = S->Gate44;
  *Gate45 = S->Gate45;
  *Rst44 = S->Rst44;
  *Rst45 = S->Rst45;
}

// 核的窗口指针（只在"能否访问核 n"通过之后使用）：窗口基址 + 核号 × 0x4000
static volatile UCHAR *
vidJpeWin (PGPU_DEVICE Dev, uint32_t Core)
{
  return Dev->Vid->Jpege + (ULONG)Core * RKG_VID_JPEGE_CORE_STRIDE;
}

// 读核 n 的一组 IOMMU（+0x800，组 0）的四个寄存器：DTE_ADDR、STATUS、INT_MASK、AUTO_GATING。调用前提："能否访问
//   核 n"判定已通过。只读
static VOID
vidJpeMmuRead (PGPU_DEVICE Dev, uint32_t Core, uint32_t *Dte, uint32_t *Status, uint32_t *IntMask, uint32_t *Gating)
{
  volatile UCHAR *Win = vidJpeWin(Dev, Core);
  uint32_t        Base = RKG_VID_JPEGE_MMU_BASE + RKG_VID_JPEGE_MMU_GROUP * 0x40u;

  *Dte = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
  *Status = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  *IntMask = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  *Gating = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_AUTO_GATING));
}

// 强制复位并打开本核的一组分页（指向 Dte 的空页目录），并把强制复位四步里的长轮询读次数放进 *Polls。
//   执行器在成功时也把轮询点的读数次数填进 RkgVidSeqFail.Polls，但 RkgVidMmuOnRunBank 把整张表一次跑完之后这个数
//   被后面步骤的 0 覆盖，拿不到；因此把强制复位四步用执行器逐步执行（不改执行器），在第 13 步之后取它的 Polls，
//   其余步骤仍一次跑完。返回 RKG_VID_MMU_OK / _FAILED（一组时没有已打开的组要回退，不返回 _ROLLED/_BROKEN）
static uint32_t
vidJpeMmuOn (PGPU_DEVICE Dev, uint32_t Core, uint32_t Dte, RKG_VID_MMU_RUN *Run, uint32_t *Polls)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t         Rec[RKG_VID_MMU_REC_COUNT + 1u];
  uint32_t         Count;
  uint32_t         I;
  static PCSTR const Seq[RKG_VID_JPEGE_CORES] = {
    "jpe0-probe-iommu-on", "jpe1-probe-iommu-on", "jpe2-probe-iommu-on", "jpe3-probe-iommu-on" };

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGE0 + Core, Seq[Core], 0u);
  Count = RkgVidMmuOnTable(RkgVidJpeCore[Core].Bank, RKG_VID_JPEGE_MMU_GROUP, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  *Polls = 0u;
  for (I = 0u; I < RKG_VID_MMU_FR_STEPS; I++) {
    if (RkgVidSeqRun(&T[I], 1u, &RkgVidSeqCbCru, &Ctx, Rec, &Run->Seq) == 0u) {
      Run->Group = RKG_VID_JPEGE_MMU_GROUP;
      return RKG_VID_MMU_FAILED;
    }
    if (T[I].No == RKG_VID_MMU_FR_NO_DONE) {
      *Polls = Run->Seq.Polls;                     // 第 13 步：长轮询读 DTE_ADDR 的次数
    }
  }
  if (RkgVidSeqRun(&T[RKG_VID_MMU_FR_STEPS], Count - RKG_VID_MMU_FR_STEPS, &RkgVidSeqCbCru, &Ctx, Rec,
                   &Run->Seq) == 0u) {
    Run->Group = RKG_VID_JPEGE_MMU_GROUP;
    return RKG_VID_MMU_FAILED;
  }
  Run->Group = RKG_VID_JPEGE_MMU_GROUP;
  return RKG_VID_MMU_OK;
}

// 关闭本核的一组分页（模式 2 的收尾）。返回 1 = 关掉了，0 = 失败（分页状态不明）
static uint32_t
vidJpeMmuOff (PGPU_DEVICE Dev, uint32_t Core, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;
  static PCSTR const Seq[RKG_VID_JPEGE_CORES] = {
    "jpe0-probe-iommu-off", "jpe1-probe-iommu-off", "jpe2-probe-iommu-off", "jpe3-probe-iommu-off" };

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGE0 + Core, Seq[Core], 0u);
  return RkgVidMmuOffRunBank(&RkgVidSeqCbCru, &Ctx, RkgVidJpeCore[Core].Bank, Run);
}

// 上下电序列的上下文序列名（探测里与链上的名字区分，日志看得出是这一次探测）
static PCSTR const vidJpeProbeUpSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-probe-up", "jpe1-probe-up", "jpe2-probe-up", "jpe3-probe-up" };
static PCSTR const vidJpeProbeDownSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-probe-down", "jpe1-probe-down", "jpe2-probe-down", "jpe3-probe-down" };

// 一个核的上电：判定、上电表与失败回退与 RkgVidUnitPowerOn 相同，回调换成 RkgVidSeqCbCru——门控与复位
//   位的每一笔写之前写一行 D 并落盘（RkgVidUnitPowerOn 按单元号选回调，四个 VEPU121 核不在它的 CRU 分支里）。
//   Seq 是这一趟的序列名（探测与链各用自己的一组，日志看得出是哪一个调用者）。
//   返回 STATUS_SUCCESS / STATUS_DEVICE_NOT_READY / STATUS_INVALID_DEVICE_STATE / STATUS_IO_DEVICE_ERROR
static NTSTATUS
vidJpeProbePowerOn (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)

{
  ULONG                     Ix = RKG_VID_UNIT_JPEGE0 + Core;
  const RKG_VID_UNIT_DESC  *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST          *S = &Dev->Vid->Unit[Ix];
  RKG_VID_USNAP             Snap;
  RKG_VID_CHK               Chk;
  RKG_VID_SEQ_CTX           Ctx;
  RKG_VID_SEQ_FAIL          FailUp;
  RKG_VID_SEQ_FAIL          FailRoll;
  uint32_t                  Res;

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
  RkgVidUnitSnapRead(Dev, Ix, &Snap);
  if (U->CanPowerOn(&Snap, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, Ix, U->ChkPowerOn, &Chk);
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidPersistForSeq(Dev);
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, Seq, 0u);
  Ctx.Up = 1u;
  RtlZeroMemory(&FailUp, sizeof(FailUp));
  RtlZeroMemory(&FailRoll, sizeof(FailRoll));
  Res = RkgVidJpeSeqPowerOn(Core, &RkgVidSeqCbCru, &Ctx, &FailUp, &FailRoll);
  if (Res == RKG_VID_SEQ_DONE) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFail(U->SeqUp, &FailUp);
  RkgVidUnitSeqFail(Dev, Ix, &FailUp);                     // 结论行写链条第几步与那一笔的期望与读数
  *Fail = FailUp;
  if (Res == RKG_VID_SEQ_BROKEN) {
    RkgVidSeqLogFail(U->SeqRoll, &FailRoll);
    *Roll = FailRoll;
    GpuLog('E', "video: %srollback failed; %s until the device restarts", U->Tag, U->Broken);
    RkgVidUnitBroken(Dev, Ix);
  }
  return STATUS_IO_DEVICE_ERROR;
}

// 一个核的下电（探测用）：同上只跑下电表，回调换成 RkgVidSeqCbCru。不按"失效"拒绝：探测入口已经拒绝选中核里有
//   失效的请求，探测中一个核只在某一步失败之后才标为失效，而这时它的下电表仍要执行——失效只决定它以后能否再上电
static NTSTATUS
vidJpeProbePowerOff (PGPU_DEVICE Dev, uint32_t Core, RKG_VID_SEQ_FAIL *Fail)
{
  ULONG                     Ix = RKG_VID_UNIT_JPEGE0 + Core;
  const RKG_VID_UNIT_DESC  *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST          *S = &Dev->Vid->Unit[Ix];
  RKG_VID_SEQ_CTX           Ctx;
  RKG_VID_SEQ_FAIL          FailDown;

  RtlZeroMemory(Fail, sizeof(*Fail));
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    S->NoMapRefused++;
    if (S->NoMapRefused == 1u) {
      GpuLog('W', "video: %spower-off refused: PMU %p or CRU %p is not mapped", U->Tag, Dev->Pmu, Dev->Cru);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  GpuLogPersist();
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidJpeProbeDownSeq[Core], 0u);
  RtlZeroMemory(&FailDown, sizeof(FailDown));
  if (RkgVidJpeSeqPowerOff(Core, &RkgVidSeqCbCru, &Ctx, &FailDown) == RKG_VID_SEQ_DONE) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFail(U->SeqDown, &FailDown);
  *Fail = FailDown;
  GpuLog('E', "video: %spower-off failed; %s until the device restarts", U->Tag, U->Broken);
  RkgVidUnitBroken(Dev, Ix);
  return STATUS_IO_DEVICE_ERROR;
}

// 模式 2 的 CRU 复位：六步照 video_jpege_calc.h 的复位表逐笔做（表里没有读，DTE_ADDR 的前后读数要夹在中间）。每一笔 CRU
//   写之前写一行 D 并落盘；窗口的两笔（0x19C、0x1B4）由写回调写 D 行
static VOID
vidJpeCruWr (RKG_VID_SEQ_CTX *Ctx, uint32_t Off, uint32_t Val)
{
  GpuLog('D', "video: %s cru 0x%03x <= 0x%08x", (Ctx->Seq != NULL) ? Ctx->Seq : "jpege", Off, Val);
  GpuLogPersist();
  RkgVidSeqCbCru.Wr(Ctx, RKG_VID_SP_CRU, Off, Val);
}

static VOID
vidJpeCruReset (PGPU_DEVICE Dev, uint32_t Core)
{
  const RKG_VID_JPEGE_CORE *C = &RkgVidJpeCore[Core];
  RKG_VID_SEQ_CTX           Ctx;
  static PCSTR const Seq[RKG_VID_JPEGE_CORES] = {
    "jpe0-probe-reset", "jpe1-probe-reset", "jpe2-probe-reset", "jpe3-probe-reset" };

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGE0 + Core, Seq[Core], 0u);
  // 1 停住编码与格式寄存器：整字写 0
  RkgVidSeqCbCru.Wr(&Ctx, C->Space, RKG_VID_JPEGE_ENC_EN, 0u);
  // 2 延时 5 µs
  RkgVidSeqCbCru.DelayUs(&Ctx, 5u);
  // 3 拉住本核的两根复位线：写使能与低 16 位都是本核的两位
  vidJpeCruWr(&Ctx, C->RstReg, (((C->RstMask) << 16) | (C->RstMask)));
  // 4 延时 5 µs
  RkgVidSeqCbCru.DelayUs(&Ctx, 5u);
  // 5 撤销两根复位线（只写写使能）
  vidJpeCruWr(&Ctx, C->RstReg, ((C->RstMask) << 16));
  // 6 清中断状态：写清除位
  RkgVidSeqCbCru.Wr(&Ctx, C->Space, RKG_VID_JPEGE_INT, RKG_VID_JPEGE_INT_CLEAR);
}

// 一个核的上电失败进出参：回退也失败时填回退段，否则填上电表段
static VOID
vidJpeFillUpFail (rkgpu_esc_video_probe_out *Out, const RKG_VID_SEQ_FAIL *Fail, const RKG_VID_SEQ_FAIL *Roll)
{
  if (Roll->Step != 0u) {
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_ROLLBACK, Roll);
  } else {
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_UP, Fail);
  }
}

// 一个核的下电并记下电后的 CRU 读数（探测的收尾与模式 0、2 的逐核下电共用）。不论成败都清 Pow[Core]：同一核的
//   下电表在一次探测里只执行一次。完成时 OffOk 记这个核；失败时出参填下电段与失败步，OffBad 记这个核（入口已写
//   失败行并把核标为失效）。返回 TRUE = 下电表完成
static BOOLEAN
vidJpeProbeCoreOff (PGPU_DEVICE Dev, uint32_t Core, BOOLEAN *Pow, uint32_t *OffOk, uint32_t *OffBad,
                    rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    V;
  RKG_VID_SEQ_FAIL Fail;
  NTSTATUS         St;

  Pow[Core] = FALSE;
  St = vidJpeProbePowerOff(Dev, Core, &Fail);
  if (!NT_SUCCESS(St)) {
    Out->Result = (uint32_t)St;
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_DOWN, &Fail);
    *OffBad |= 1u << Core;
    return FALSE;
  }
  *OffOk |= 1u << Core;
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0 + Core, &V);
  vidJpeFillCru(&V.Jpe, &Out->Jpe[Core].CruDownClksel98, &Out->Jpe[Core].CruDownGate44,
                &Out->Jpe[Core].CruDownGate45, &Out->Jpe[Core].CruDownRst44, &Out->Jpe[Core].CruDownRst45);
  return TRUE;
}

// 探测的收尾（成功与失败同一段）：按 RkgVidJpeReclaimPlan（video_jpege_calc.h）的次序执行——已上电而还没有下电的核
//   从大到小各自的下电表、放低速段（之后读段首三组 CRU 读数之三）、放公共段（掩码清到 0 时公共段的下电表给
//   PD_VDPU 断电）。任一动作失败只填出参、接着执行后面的动作：核标为失效只决定它以后能否再上电，PD_VDPU 不能因此
//   留在上电状态。低速段放不掉时掩码不变，仍放公共段：公共段的下电表关闭 GATE_CON(44) 的全部门控（含低速段两位）。
//   探测在收尾之前已经失败、或收尾里有动作失败时写一行 E：最先的失败（结果、阶段与步号）、下电表完成与失败的核、
//   两段各自放没放成与两段掩码此刻的值。返回 TRUE = 收尾里有动作失败
static BOOLEAN
vidJpeProbeReclaim (PGPU_DEVICE Dev, ULONG Mode, BOOLEAN *Pow, BOOLEAN LowHeld, BOOLEAN VdpuHeld, uint32_t *OffOk,
                    uint32_t *OffBad, rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_JPE_RC   Plan[RKG_VID_JPE_RC_MAX];
  RKG_VID_USNAP    V;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t         PowMask = 0u;
  uint32_t         Count;
  uint32_t         I;
  uint32_t         Result = Out->Result;         // 收尾之前的结果与失败段：E 行写最先的失败
  uint32_t         Stage = Out->FailStage;
  uint32_t         Step = Out->FailStep;
  PCSTR            LowRes = "not held";
  PCSTR            VdpuRes = "not held";
  BOOLEAN          Bad = (*OffBad != 0u) ? TRUE : FALSE;   // 模式 0、2 的逐核下电在收尾之前已经失败过

  for (I = 0u; I < RKG_VID_JPEGE_CORES; I++) {
    if (Pow[I] != FALSE) {
      PowMask |= 1u << I;
    }
  }
  Count = RkgVidJpeReclaimPlan(PowMask, (LowHeld != FALSE) ? 1u : 0u, (VdpuHeld != FALSE) ? 1u : 0u, Plan);
  for (I = 0u; I < Count; I++) {
    if (Plan[I].Act == RKG_VID_JPE_RC_CORE_OFF) {
      if (!vidJpeProbeCoreOff(Dev, Plan[I].Core, Pow, OffOk, OffBad, Out)) {
        Bad = TRUE;
      }
    } else if (Plan[I].Act == RKG_VID_JPE_RC_LOW_PUT) {
      if (RkgVidVdpuLowPut(Dev, RKG_VID_UNIT_JPEGE0) != RKG_VID_SEQ_DONE) {
        Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
        Out->FailStage = RKGPU_VID_PROBE_STAGE_JPEGE_LOW_PUT;
        Out->FailStep = 0u;
        LowRes = "failed";
        Bad = TRUE;
      } else {
        LowRes = "released";
        RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0, &V);
        vidJpeFillCru(&V.Jpe, &Out->JpeCruEndClksel98, &Out->JpeCruEndGate44, &Out->JpeCruEndGate45,
                      &Out->JpeCruEndRst44, &Out->JpeCruEndRst45);
      }
    } else {
      // 放公共段：失败时入口已写失败行并把核 0 的单元标失效
      if (RkgVidVdpuPut(Dev, RKG_VID_UNIT_JPEGE0, &Fail) != RKG_VID_SEQ_DONE) {
        Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
        RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_DOWN, &Fail);
        VdpuRes = "failed";
        Bad = TRUE;
      } else {
        VdpuRes = "released";
      }
    }
  }
  if (Result != (uint32_t)STATUS_SUCCESS || Bad) {
    if (Result == (uint32_t)STATUS_SUCCESS) {     // 探测本身没有失败：最先的失败在收尾里
      Result = Out->Result;
      Stage = Out->FailStage;
      Step = Out->FailStep;
    }
    GpuLog('E', "video: jpege probe mode %lu failed (0x%08x at stage %lu step %lu); turned off again in reverse order: "
           "power-off table done on cores 0x%lx, failed on cores 0x%lx; low-speed segment %s; common segment %s "
           "(vdpu refs 0x%02lx, low-speed refs 0x%02lx)", Mode, Result, (ULONG)Stage, (ULONG)Step, (ULONG)*OffOk,
           (ULONG)*OffBad, LowRes, VdpuRes, Dev->Vid->VdpuRefs, Dev->Vid->VdpuLows);
  }
  return Bad;
}

// 单元 7 的探测体（ProbeVdec0 为 FALSE：入口判定、选核、取放两段、上电与下电都在这里）。选中的核依次做，第一个
//   失败就停下；不论在哪一步失败，之后都由 vidJpeProbeReclaim 按成功路径的下电次序收尾：已上电的核的下电表、放
//   低速段、放公共段。关闭分页失败的核标为失效，同样下电、两段同样放回，PD_VDPU 不留在上电状态。未选中的核一笔
//   寄存器都不碰。返回 TRUE = 收尾里有动作失败（电源状态以出参里下电后的快照为准）；公共段的调用者不看返回值
static BOOLEAN
vidJpeProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                 rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP     V;
  RKG_VID_USNAP     Vd;
  RKG_VID_CHK       Chk;
  RKG_VID_SEQ_FAIL  Fail;
  RKG_VID_SEQ_FAIL  Roll;
  RKG_VID_SEQ_CTX   Ctx;
  RKG_VID_MMU_RUN   MmuRun;
  uint32_t          Mask;
  uint32_t          Core;
  uint32_t          Dte;
  uint32_t          Polls;
  uint32_t          Res;
  uint32_t          OffOk = 0u;          // 下电表完成的核（收尾的 E 行用）
  uint32_t          OffBad = 0u;         // 下电表失败的核
  NTSTATUS          St;
  BOOLEAN           VdpuHeld = FALSE;    // 公共段的引用在手
  BOOLEAN           LowHeld = FALSE;     // 低速段的引用在手
  BOOLEAN           Bad;
  BOOLEAN           Pow[RKG_VID_JPEGE_CORES] = { FALSE, FALSE, FALSE, FALSE };   // 已上电、还没有下电的核

  UNREFERENCED_PARAMETER(Vdec0On);
  // 选核：每次探测读一次 Parameters\VideoJpegeCores（换算与原因行见 RkgVidJpegeCoresRead）
  Mask = RkgVidJpegeCoresRead(Dev);
  Out->JpeCoreMask = Mask;
  if (Mask == 0u) {
    Out->Result = (uint32_t)STATUS_INVALID_PARAMETER;
    return FALSE;
  }
  // 上电前的快照：PMU 或 CRU 没有映射时判定与 CRU 读数都无从做起，不执行任何阶段
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0, &V);
  if (V.Jpe.Valid == 0u) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOPMU_JPEGE, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_JPEGE_PWRCHK;
    Out->FailStep = 1u;
    return FALSE;
  }
  // 模式 1 与 2 要读写四核的窗口与 IOMMU：资源表里没有时不为一次必然失败的读写上电
  if (In->mode != RKG_VID_PROBE_MODE_OFF && (Dev->Vid->HaveJpege == FALSE || Dev->Vid->Jpege == NULL)) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOWIN_JPEGE, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    return FALSE;
  }
  // 选中的核里有一个失效时按状态拒绝，不执行任何阶段
  for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
    if ((Mask & (1u << Core)) != 0u && Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + Core].State == RKG_VID_ST_BROKEN) {
      RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BROKEN_JPEGE, (ULONG)In->unit, (ULONG)In->mode);
      Out->Result = (uint32_t)STATUS_INVALID_DEVICE_STATE;
      return FALSE;
    }
  }
  // 任一视频单元或四核之一在运行时三种模式都按"设备忙"拒绝
  if (RkgVidIsRunning(Dev) || Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGE2].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGE3].Running) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_JPEGE, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
    return FALSE;
  }
  // 先取公共段（掩码为 0 时先做五域判定、再执行公共段的上电表）。取用的单元记在核 0 的电源单元名下
  GpuLogPersist();
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_JPEGE0, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    if (Roll.Step != 0u) {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_ROLLBACK, &Roll);
    } else if (Fail.Step != 0u) {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_UP, &Fail);
    } else {
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
      (VOID)RkgVidVdpuCanPowerOn(&Vd.Vdec0, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPEGE_VDPU_PWRCHK, &Chk);
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    }
    return FALSE;                        // 公共段没有取到：没有要收回的
  }
  VdpuHeld = TRUE;
  // 取公共段之后的 CRU 读数（段首的三组之一）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0, &V);
  vidJpeFillCru(&V.Jpe, &Out->JpeCruCommonClksel98, &Out->JpeCruCommonGate44, &Out->JpeCruCommonGate45,
                &Out->JpeCruCommonRst44, &Out->JpeCruCommonRst45);
  // "能否为核 n 上电"：公共段已上电，低速段还没取（四核的条件相同，用核 0 的描述名写原因行）
  if (RkgVidJpeCanPowerOn(&V.Jpe, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_JPEGE0, RkgVidUnitDescJpege0.ChkPowerOn, &Chk);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPEGE_PWRCHK, &Chk);
    goto Reclaim;
  }
  // 低速段的取（掩码由 0 变非 0 时打开 GATE_CON(44) 的 bit1、5）；取用的单元记在核 0 的电源单元名下
  if (RkgVidVdpuLowGet(Dev, RKG_VID_UNIT_JPEGE0) != RKG_VID_SEQ_DONE) {
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_JPEGE_LOW_GET;
    Out->FailStep = 0u;
    goto Reclaim;
  }
  LowHeld = TRUE;
  // 取低速段之后的 CRU 读数（段首的三组之二）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0, &V);
  vidJpeFillCru(&V.Jpe, &Out->JpeCruLowClksel98, &Out->JpeCruLowGate44, &Out->JpeCruLowGate45,
                &Out->JpeCruLowRst44, &Out->JpeCruLowRst45);

  if (In->mode == RKG_VID_PROBE_MODE_OFF) {
    // 模式 0：每核上电表 → 读 CRU 进 CruUp → 下电表 → 读 CRU 进 CruDown。不访问窗口
    for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
      if ((Mask & (1u << Core)) == 0u) {
        continue;
      }
      St = vidJpeProbePowerOn(Dev, Core, vidJpeProbeUpSeq[Core], &Fail, &Roll);
      if (!NT_SUCCESS(St)) {
        Out->Result = (uint32_t)St;
        vidJpeFillUpFail(Out, &Fail, &Roll);
        goto Reclaim;
      }
      Pow[Core] = TRUE;
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0 + Core, &V);
      vidJpeFillCru(&V.Jpe, &Out->Jpe[Core].CruUpClksel98, &Out->Jpe[Core].CruUpGate44, &Out->Jpe[Core].CruUpGate45,
                    &Out->Jpe[Core].CruUpRst44, &Out->Jpe[Core].CruUpRst45);
      if (!vidJpeProbeCoreOff(Dev, Core, Pow, &OffOk, &OffBad, Out)) {
        goto Reclaim;
      }
    }
    goto Reclaim;
  }

  if (In->mode == RKG_VID_PROBE_MODE_READ) {
    // 模式 1：每核上电、读 CruUp、重读快照、"能否访问"、写一行 D 并落盘，再读固定段
    //   （0x4DC、0x4E8、0x500）的三个寄存器与强制复位之前的 IOMMU 四个寄存器。全程不写窗口
    for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
      if ((Mask & (1u << Core)) == 0u) {
        continue;
      }
      St = vidJpeProbePowerOn(Dev, Core, vidJpeProbeUpSeq[Core], &Fail, &Roll);
      if (!NT_SUCCESS(St)) {
        Out->Result = (uint32_t)St;
        vidJpeFillUpFail(Out, &Fail, &Roll);
        goto Reclaim;
      }
      Pow[Core] = TRUE;
      RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0 + Core, &V);
      vidJpeFillCru(&V.Jpe, &Out->Jpe[Core].CruUpClksel98, &Out->Jpe[Core].CruUpGate44, &Out->Jpe[Core].CruUpGate45,
                    &Out->Jpe[Core].CruUpRst44, &Out->Jpe[Core].CruUpRst45);
      if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_JPEGE0 + Core, NULL, &V, &Chk)) {
        Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
        RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPEGE_ACCCHK, &Chk);
        goto Reclaim;
      }
      GpuLog('D', "video: jpe%lu probe: reading window", (ULONG)Core);
      GpuLogPersist();
      Out->Jpe[Core].IntStatus = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) + RKG_VID_JPEGE_INT));
      Out->Jpe[Core].EncCtrl = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) + RKG_VID_JPEGE_ENC_EN));
      Out->Jpe[Core].StrmLimit = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) + RKG_VID_JPEGE_STRM_LEN));
      vidJpeMmuRead(Dev, Core, &Out->Jpe[Core].MmuPreDte, &Out->Jpe[Core].MmuPreStatus,
                    &Out->Jpe[Core].MmuPreIntMask, &Out->Jpe[Core].MmuPreAutoGating);
    }
    // 全部核读完之后，每核再写一行 D 并落盘，读清缓存寄存器 0xC10（含义不明，放在最后）
    for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
      if (Pow[Core] == FALSE) {
        continue;
      }
      GpuLog('D', "video: jpe%lu probe: reading 0xc10", (ULONG)Core);
      GpuLogPersist();
      Out->Jpe[Core].ClrCache = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) + RKG_VID_JPEGE_CLR_CACHE));
    }
    goto Reclaim;                        // 收尾按核 3～0 执行下电表、读 CruDown，再放两段
  }

  // 模式 2：每核上电 → "能否访问" → 通路核对 → 强制复位并打开一组分页（指向设备级空页目录，记下读次数）→
  //   读打开之后的 IOMMU 四个寄存器 → 读 DTE_ADDR → CRU 复位六步 → 读 DTE_ADDR 与 STATUS → 关闭分页 → 下电表。
  //   开发板实测 CRU 复位把这一组 IOMMU 清回初值（分页关、DTE_ADDR 0、STATUS 0x18）：关闭分页读到分页没开，不发
  //   命令、只写 INT_MASK 与 DTE_ADDR 两笔，按已关闭返回（video_calc.h 的 RkgVidMmuOffTable）
  for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
    if ((Mask & (1u << Core)) == 0u) {
      continue;
    }
    St = vidJpeProbePowerOn(Dev, Core, vidJpeProbeUpSeq[Core], &Fail, &Roll);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      vidJpeFillUpFail(Out, &Fail, &Roll);
      goto Reclaim;
    }
    Pow[Core] = TRUE;
    RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_JPEGE0 + Core, &V);
    vidJpeFillCru(&V.Jpe, &Out->Jpe[Core].CruUpClksel98, &Out->Jpe[Core].CruUpGate44, &Out->Jpe[Core].CruUpGate45,
                  &Out->Jpe[Core].CruUpRst44, &Out->Jpe[Core].CruUpRst45);
    if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_JPEGE0 + Core, NULL, &V, &Chk)) {
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_JPEGE_ACCCHK, &Chk);
      goto Reclaim;
    }
    GpuLog('I', "video: jpe%lu probe: access guard, then force reset and open one iommu group", (ULONG)Core);
    GpuLogPersist();
    RtlZeroMemory(&Fail, sizeof(Fail));
    RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGE0 + Core, vidJpeProbeUpSeq[Core], 0u);
    if (RkgVidJpeSeqGuard(Core, &RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFail(vidJpeProbeUpSeq[Core], &Fail);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_GUARD, &Fail);
      goto Reclaim;
    }
    St = RkgVidMmuDirDte(Dev, &Dte);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      Out->FailStage = RKGPU_VID_PROBE_STAGE_JPEGE_MMU;
      Out->FailStep = 0u;
      goto Reclaim;
    }
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidJpeMmuOn(Dev, Core, Dte, &MmuRun, &Polls) != RKG_VID_MMU_OK) {
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_MMU, &MmuRun.Seq);
      // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开：补关一次（分页没开时关闭表不发命令）
      if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
        RtlZeroMemory(&MmuRun, sizeof(MmuRun));
        if (vidJpeMmuOff(Dev, Core, &MmuRun) != RKG_VID_MMU_OK) {
          RkgVidSeqLogFailGroup("jpege-iommu-off", MmuRun.Group, &MmuRun.Seq);
          GpuLog('E', "video: jpege probe mode 2: closing the iommu group failed; the jpege core %lu is marked broken "
                 "until the device restarts and is still turned off", (ULONG)Core);
          RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGE0 + Core);
        }
      }
      goto Reclaim;
    }
    Out->Jpe[Core].ForceResetPolls = Polls;
    vidJpeMmuRead(Dev, Core, &Out->Jpe[Core].MmuOnDte, &Out->Jpe[Core].MmuOnStatus,
                  &Out->Jpe[Core].MmuOnIntMask, &Out->Jpe[Core].MmuOnAutoGating);
    Out->Jpe[Core].DtePreRst = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) +
                                                                     RKG_VID_JPEGE_MMU_BASE +
                                                                     RKG_VID_JPEGE_MMU_GROUP * 0x40u +
                                                                     RKG_VID_MMU_DTE_ADDR));
    // B4：CRU 复位表逐笔做，前后的 DTE_ADDR 与复位之后的 STATUS 夹在中间（复位之前的 STATUS 就是 MmuOnStatus）
    vidJpeCruReset(Dev, Core);
    Out->Jpe[Core].DtePostRst = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) +
                                                                      RKG_VID_JPEGE_MMU_BASE +
                                                                      RKG_VID_JPEGE_MMU_GROUP * 0x40u +
                                                                      RKG_VID_MMU_DTE_ADDR));
    Out->Jpe[Core].StatusPostRst = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) +
                                                                         RKG_VID_JPEGE_MMU_BASE +
                                                                         RKG_VID_JPEGE_MMU_GROUP * 0x40u +
                                                                         RKG_VID_MMU_STATUS));
    GpuLog('I', "video: jpe%lu probe mode 2 readings: force reset done after %lu dte polls; before the cru reset dte "
           "0x%08x status 0x%08x, after it dte 0x%08x status 0x%08x", (ULONG)Core, (ULONG)Polls,
           Out->Jpe[Core].DtePreRst, Out->Jpe[Core].MmuOnStatus, Out->Jpe[Core].DtePostRst,
           Out->Jpe[Core].StatusPostRst);
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidJpeMmuOff(Dev, Core, &MmuRun) != RKG_VID_MMU_OK) {
      // 关闭分页失败：本核标为失效（以后不再上电），仍由收尾执行它的下电表并放两段
      RkgVidSeqLogFailGroup("jpege-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: paging close failed; the jpege core %lu is marked broken until the device restarts and is "
             "still turned off", (ULONG)Core);
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_JPEGE0 + Core);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_JPEGE_MMU, &MmuRun.Seq);
      goto Reclaim;
    }
    if (!vidJpeProbeCoreOff(Dev, Core, Pow, &OffOk, &OffBad, Out)) {
      goto Reclaim;
    }
  }

Reclaim:
  Bad = vidJpeProbeReclaim(Dev, (ULONG)In->mode, Pow, LowHeld, VdpuHeld, &OffOk, &OffBad, Out);
  // 下电后的 vdec0 快照（收尾有动作失败时也把实际状态读进出参）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Vd);
  RkgVidSnapFlatten(&Vd.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  return Bad;
}

// ---- 上电链与下电链（VID-PLAT-PWR-EN 的 VEPU121 部分；调用点是整设备下电的 RkgVidLifeDown 与运行时电源的 ChainUp / ChainDown，运行时
//      电源按单元调用描述里的 ChainUp / ChainDown）---------------------------------------------------------------
// 上电链在该核按需上电时执行，选中的核按核 0～3 依次；下电链在 RkgVidLifeDown
//   的最前，核 3～0 依次（上电的反序）。两处都在 PASSIVE_LEVEL、持 CtlLock。一个核失败只关本核：公共段与低速段按
//   单元的位引用计数，其余三核与别的单元的门控、分页与"在运行"标志不受影响，设备启动与回到 D0 不因此失败。
// 上电链的次序（与 VDPU121 的链同一次序）：取公共段引用（掩码为 0 时公共段单独上电，VideoEnable 为 0 的独立路径走
//   这一支；vdec0 已占着时只置位、不产生写）→ 重读快照、"能否为核 n 上电"判定（不通过时放引用、写一行 E、结束）→
//   取低速段（掩码由 0 变非 0 时打开 GATE_CON(44) 的 bit1、5）→ 本核上电表 → 重读快照、"能否访问核 n" → 通路核对表
//   （读 0x1B4）→ 0x1B4 ← 0x00000200（厂商 vepu_reset 的最后一笔，上电之后状态确定）→ 已打开分页的一组先关闭、强制
//   复位并打开一组分页（打开的第 6 子步写 INT_MASK ← 0）→ 写一行 I → 置"在运行" → 一组 INT_MASK 打开页错误与总线错
//   两位。置标志在打开屏蔽之前：标志为假期间到来的中断会被 ISR 丢掉，靠打开分页写死的 INT_MASK ← 0 保证它不会到来。
// 下电链的次序：停本核引擎的超时定时器与复位工作项 → 一组 INT_MASK ← 0 → 清"在运行" → 停单元
//   （RkgVidEngPowerDownStop：清本核引擎的队列，清掉了已启动的队首或本核引擎还有扣留时先复位本核）→ 关闭一组分页 →
//   还本核引擎的扣留（RkgVidShadReleaseHeldEng）→ 本核下电表 → 放低速段 → 放公共段。先屏蔽再清标志：屏蔽之前的
//   最后一路中断由标志为真的 ISR 认领并清源；屏蔽写 0 失败时清标志推到关闭分页之后（关闭分页的第 3 步会再写一次 0），
//   在此之前标志仍为真，不会形成中断风暴（与 VDPU121 的下电链同一规则）。先停单元再关闭分页、关闭分页之后才还扣留：
//   核可能还在执行被清掉的作业，分页关掉之后它的访存不再经过影子页表。

// 上电链的失败阶段（E 行写它，收尾按它决定要关什么）
#define VID_JPEGE_UP_VDPU       1u   // 取公共段失败：本核一笔都没写，引用也没有取到
#define VID_JPEGE_UP_PWRCHK     2u   // "能否为核 n 上电"判定拒绝：引用要放回，本核没有上电
#define VID_JPEGE_UP_LOW        3u   // 取低速段失败：低速段的掩码不变，放公共段即可
#define VID_JPEGE_UP_PWRSEQ     4u   // 上电表失败：入口已回退到断电，低速段与公共段要放
#define VID_JPEGE_UP_ROLL       5u   // 上电表失败且回退也失败：本核已标失效（入口标的），电源状态不明，低速段与公共段引用保留
#define VID_JPEGE_UP_ACCCHK     6u   // "能否访问核 n"判定拒绝：已上电，按下电表与两段引用反序回退
#define VID_JPEGE_UP_GUARD      7u   // 通路核对表失败：同上
#define VID_JPEGE_UP_MMU        8u   // 空页目录取不到、关闭已打开的一组失败（补关成功时仍归这里）或打开一组失败
#define VID_JPEGE_UP_MMU_BROKEN 9u   // 关闭已打开的分页失败（含打开失败后的补关失败）：本核标失效，分页状态不明，不下电、引用保留
#define VID_JPEGE_UP_IRQ        10u  // 一组 INT_MASK ← 3 失败：屏蔽写回 0，再反序回退

// 复位入口的内部失败段（Stage 出参的取值）。2～4 都把本核标为失效；段 5（已打开的一组关不掉）分页状态不明，调用者
//   不下电、不放两段引用；段 4 的失败分页已关（或从来没有打开），照常反序回退
#define VID_JPEGE_RST_CRU        2u   // CRU 复位表失败（表内已补撤销，复位线不留在拉着）
#define VID_JPEGE_RST_GUARD      3u   // 复位之后的通路核对表失败（0x1B4 读到全 1）
#define VID_JPEGE_RST_MMU        4u   // 关闭已打开的一组或强制复位加打开一组分页失败
#define VID_JPEGE_RST_MMU_BROKEN 5u   // 关闭已打开的一组也失败：分页状态不明，调用者不下电、不放两段引用

static PCSTR const vidJpeChainUpSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-power-on", "jpe1-power-on", "jpe2-power-on", "jpe3-power-on" };
static PCSTR const vidJpeChainDownSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-power-off", "jpe1-power-off", "jpe2-power-off", "jpe3-power-off" };
static PCSTR const vidJpeChainGuardSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-guard", "jpe1-guard", "jpe2-guard", "jpe3-guard" };
static PCSTR const vidJpeResetSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-reset", "jpe1-reset", "jpe2-reset", "jpe3-reset" };
static PCSTR const vidJpeMaskOnSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-irq-mask-on", "jpe1-irq-mask-on", "jpe2-irq-mask-on", "jpe3-irq-mask-on" };
static PCSTR const vidJpeMaskOffSeq[RKG_VID_JPEGE_CORES] = {
  "jpe0-irq-mask-off", "jpe1-irq-mask-off", "jpe2-irq-mask-off", "jpe3-irq-mask-off" };

// 资源表没有 VEPU121 的八路中断时整条链不执行：四核共用一条前置条件，原因行只写第一次（计数在文件内，链都在持
//   CtlLock 的 PASSIVE 路径上运行，与 GPU_VIDEO 的原因段同一口径）
static volatile LONG vidJpeIrqRefused;

static uint32_t
vidJpeMmuOpen (PGPU_DEVICE Dev, uint32_t Core, uint32_t Dte, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGE0 + Core, "jpege-iommu-on", 0u);
  return RkgVidMmuOnRunBank(&RkgVidSeqCbCru, &Ctx, RkgVidJpeCore[Core].Bank, Dte, Run);
}

// 已打开分页的一组先关闭（上电链与复位入口共用）。按 STATUS 的分页位判：刚上电或刚经 CRU 复位的核分页没开，一笔都
//   不写（关闭表对这样的组也不发命令，只写 INT_MASK 与 DTE_ADDR 两笔，这里连这两笔也省掉）。返回 1 = 没有要关的或
//   已关掉，0 = 关不掉（分页状态不明）
static uint32_t
vidJpeMmuCloseIfOpen (PGPU_DEVICE Dev, uint32_t Core, RKG_VID_MMU_RUN *Run)
{
  volatile UCHAR *Win = vidJpeWin(Dev, Core);

  if ((READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_MMU_BASE + RKG_VID_JPEGE_MMU_GROUP * 0x40u +
                                               RKG_VID_MMU_STATUS)) & RKG_VID_MMU_ST_PAGING) == 0u) {
    return 1u;                         // 这一组没有打开分页：没有要关的
  }
  RtlZeroMemory(Run, sizeof(*Run));
  return (vidJpeMmuOff(Dev, Core, Run) == RKG_VID_MMU_OK) ? 1u : 0u;
}

// 一组 INT_MASK 的一笔写与读回（打开 RKG_VID_IRQ_MASK_ON / 屏蔽 RKG_VID_IRQ_MASK_OFF）。写经 RkgVidSeqCbCru：这一笔
//   写窗口的 D 行由 vidSeqWr 写。返回 1 = 写好并读回；0 = 读回不符，Fail 填步号、窗口内偏移、期望值与最后读数
static uint32_t
vidJpeIrqMask (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX Ctx;
  uint32_t        Space = RkgVidJpeCore[Core].Space;
  uint32_t        Off = RKG_VID_JPEGE_MMU_BASE + RKG_VID_JPEGE_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_MASK;
  uint32_t        Rd;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_JPEGE0 + Core, Seq, 0u);
  RtlZeroMemory(Fail, sizeof(*Fail));
  RkgVidSeqCbCru.Wr(&Ctx, Space, Off, Val);
  Rd = RkgVidSeqCbCru.Rd(&Ctx, Space, Off);
  if (Rd != Val) {
    Fail->Step = 1u;
    Fail->Space = Space;
    Fail->Off = Off;
    Fail->Expect = Val;
    Fail->Last = Rd;
    Fail->Polls = 1u;
    return 0u;
  }
  return 1u;
}

// ---- 引擎回调（本文件末尾的引擎描述 RkgVidEngDescJpege0～3 引用）----------------------------------------------------
// 四个引擎的差别只在按核号的表与引擎描述里，公共函数不按引擎号分支：窗口、切换页目录与屏蔽补写由同一个宏按核生成
//   四份，核号（窗口基址 + 核号 × 0x4000、Bank、单元号）是唯一的差别。作业描述两份四核共用（video_jpege_calc.h 的
//   RkgVidJobJpege / RkgVidJobJpegeNoClr，按单元状态选），单元复位是上面的 RkgVidJpegeReset（按核号入参），不在宏里。
// 开关 VideoJpegeClrCache（适配器键的 DWORD，缺省 1）：每核的上电链读一次，换算结果存进本核的单元状态，作业生成时按
//   它选作业描述（1 = RkgVidJobJpege 写清缓存一笔，0 = RkgVidJobJpegeNoClr 不写）。取值不是 0 或 1 时按 1 处理，同一
//   取值只在第一次写一行 W。值读不出来（键打不开或类型不对）与值不存在一样按缺省 1：这个开关只影响一条作业笔，不
//   值得拒绝上电链
static VOID
vidJpeClrCacheRead (PGPU_DEVICE Dev, uint32_t Core)
{
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + Core];
  HANDLE           Key = NULL;
  ULONG            Value = 0ul;
  ULONG            Have = 0ul;
  uint32_t         Warn = 0u;
  NTSTATUS         St;

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (NT_SUCCESS(St) && Key != NULL) {
    Have = NT_SUCCESS(GpuRegQueryULong(Key, L"VideoJpegeClrCache", &Value)) ? 1ul : 0ul;
    ZwClose(Key);
  }
  S->ClrCache = RkgVidJpegeClrCachePlan(Have, Value, &Warn);
  if (Warn != 0u && S->ClrCacheShown != Value) {
    S->ClrCacheShown = Value;
    GpuLog('W', "video: switch %lu from Parameters\\VideoJpegeClrCache is not 0 or 1: the clear-cache write stays on "
           "(0 leaves it out, 1 or absent writes it; the same value is only written once)", Value);
  }
}

// 窗口回调：本核的寄存器组基址。本核不在运行或窗口没有映射时返回 NULL：启动作业的第一道判定因此不写任何寄存器
//   （编码核 0 的同一做法），探测与上电链的窗口访问走各自的前提判定，不经这里
#define VID_JPEGE_ENG_CB(N)                                                                                \
volatile UCHAR *                                                                                           \
RkgVidJpege##N##Window (PGPU_DEVICE Dev)                                                                   \
{                                                                                                          \
  if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + (N)].Running == FALSE || Dev->Vid->Jpege == NULL) {                \
    return NULL;                                                                                           \
  }                                                                                                        \
  return vidJpeWin(Dev, (N));                                                                              \
}                                                                                                          \
uint32_t                                                                                                   \
RkgVidJpege##N##Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)        \
{                                                                                                          \
  RKG_VID_SEQ_CTX Sc;                                                                                      \
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);                                        \
                                                                                                           \
  if (DteOut != NULL) {                                                                                    \
    *DteOut = Dte;                                                                                         \
  }                                                                                                        \
  /* 与 vdec0、VDPU121、rkjpegd 同一张切换表：DirPa 是提交时记下的第 2 版影子目录物理地址（四核与 vdec0、编码核、 \
     VDPU121、rkjpegd 共用每进程那一份），上下文 Quiet：启动可能在 DPC 里，不写逐笔 D 行 */                 \
  RkgVidSeqCtxInit(&Sc, Dev, RKG_VID_UNIT_JPEGE0 + (N), "switch", 0u);                                     \
  Sc.Quiet = 1u;                                                                                           \
  RtlZeroMemory(Out, sizeof(*Out));                                                                        \
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCbCru, &Sc, RkgVidJpeCore[(N)].Bank, Dte, Out);                   \
}                                                                                                          \
NTSTATUS                                                                                                   \
RkgVidJpege##N##MaskOn (PGPU_DEVICE Dev)                                                                   \
{                                                                                                          \
  RKG_VID_SEQ_FAIL Fail;                                                                                   \
                                                                                                           \
  if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + (N)].Running == FALSE || Dev->Vid->Jpege == NULL) {                \
    return STATUS_DEVICE_NOT_READY;                                                                        \
  }                                                                                                        \
  /* 复位体重新打开分页之后的一笔屏蔽补写（引擎描述的 MaskOn）：一组 INT_MASK ← 页错误与总线错两位，写后读回核对 */ \
  RtlZeroMemory(&Fail, sizeof(Fail));                                                                      \
  if (vidJpeIrqMask(Dev, (N), "jpege-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {                     \
    RkgVidSeqLogFail("jpege-irq-mask-on", &Fail);                                                          \
    return STATUS_IO_DEVICE_ERROR;                                                                         \
  }                                                                                                        \
  return STATUS_SUCCESS;                                                                                   \
}

VID_JPEGE_ENG_CB(0)
VID_JPEGE_ENG_CB(1)
VID_JPEGE_ENG_CB(2)
VID_JPEGE_ENG_CB(3)

// 一个核的上电链（运行时电源的 ChainUp 调它）。S->Running 为真时静默返回（重复的 D0）
static VOID
vidJpeCoreChainUp (PGPU_DEVICE Dev, uint32_t Core)
{
  ULONG                    Ix = RKG_VID_UNIT_JPEGE0 + Core;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[Ix];
  RKG_VID_USNAP            Snap;
  RKG_VID_CHK              Chk;
  RKG_VID_SEQ_FAIL         Fail;
  RKG_VID_SEQ_FAIL         Roll;
  RKG_VID_MMU_RUN          MmuRun;
  RKG_VID_MMU_RUN          MmuClose;
  RKG_VID_SEQ_CTX          Ctx;
  uint32_t                 Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t                 Dte;
  uint32_t                 Status;
  uint32_t                 IntSt;
  uint32_t                 Stage = 0u;
  uint32_t                 Res;
  BOOLEAN                  VdpuHeld = FALSE;   // 1 = 公共段的引用已在手
  BOOLEAN                  LowHeld = FALSE;    // 1 = 低速段的引用已在手
  BOOLEAN                  PowOn = FALSE;      // 1 = 本核的上电表已完成
  BOOLEAN                  MmuOpen = FALSE;    // 1 = 一组分页已由本链打开
  BOOLEAN                  KeepRun = FALSE;    // 1 = 屏蔽写回 0 失败：标志留到关闭分页之后
  BOOLEAN                  RefsKept = FALSE;   // 1 = 电源或分页状态不明：保留低速段与公共段引用，不再写任何寄存器
  NTSTATUS                 St = STATUS_SUCCESS;

  if (S->Enable == 0u) {
    return;                              // 本核未启用（共用开关 VideoJpege 为 0 或 VideoJpegeCores 未选中本核）：不上电，不写日志
  }
  // 作业描述的开关：读一次存进本核的单元状态（不写寄存器、不判硬件）。四个核共用一个开关、各存一份，作业路径在运行
  //   期间按它选作业描述
  vidJpeClrCacheRead(Dev, Core);
  // 资源表的视频中断少于 RKG_VID_IRQ_RES_JPEGE 路（旧的十六路表没有 VEPU121 的八路）时整条不执行：认领与清除它的
  //   八路中断做不到，上电并打开屏蔽之后中断无人认领、电平线保持。原因行只在第一次写，之后只计数
  if (Dev->Vid->IrqResCount < RKG_VID_IRQ_RES_JPEGE) {
    if (InterlockedIncrement(&vidJpeIrqRefused) == 1) {
      GpuLog('W', "video: jpe%lu power-on chain skipped: the resource table has no jpege interrupt pairs (irq lines %lu, "
             "need %lu); the jpege cores stay off", (ULONG)Core, Dev->Vid->IrqResCount, (ULONG)RKG_VID_IRQ_RES_JPEGE);
    }
    return;
  }
  // 窗口没有映射与状态为失效两项各写一行 W（同一原因只在第一次写，之后只计数）；已在运行（重复的 D0）静默返回
  if (Dev->Vid->HaveJpege == FALSE || Dev->Vid->Jpege == NULL) {
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: jpe%lu power-on chain skipped: the jpege window is not mapped (window 0x%08llx, mapped %p); "
             "the core stays off", (ULONG)Core, (unsigned long long)Dev->Vid->JpegePhys.QuadPart, Dev->Vid->Jpege);
    }
    return;
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: jpe%lu power-on chain skipped: state is broken since the last failed sequence", (ULONG)Core);
    }
    return;
  }
  if (S->Running != FALSE) {
    return;
  }
  // 1：取公共段的引用（先取再判定：判定要求公共段已上电）
  RkgVidPersistForSeq(Dev);
  Res = RkgVidVdpuGet(Dev, Ix, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    St = (Roll.Step != 0u || Fail.Step != 0u) ? STATUS_IO_DEVICE_ERROR : STATUS_DEVICE_NOT_READY;
    Stage = VID_JPEGE_UP_VDPU;
    goto Unwind;
  }
  VdpuHeld = TRUE;
  // 2：重读快照做"能否为核 n 上电"判定。不通过时放引用、写一行 E、结束
  RkgVidUnitSnapRead(Dev, Ix, &Snap);
  if (RkgVidJpeCanPowerOn(&Snap.Jpe, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, Ix, U->ChkPowerOn, &Chk);
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_JPEGE_UP_PWRCHK;
    goto Unwind;
  }
  // 3：取低速段（掩码由 0 变非 0 时执行上电表，打开 GATE_CON(44) 的 bit1、5）；本核占掩码一位
  if (RkgVidVdpuLowGet(Dev, Ix) != RKG_VID_SEQ_DONE) {
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPEGE_UP_LOW;            // 失败的步号、偏移与读数在 vdpu-low-get 的失败行里
    goto Unwind;
  }
  LowHeld = TRUE;
  // 4：本核的上电表（判定拒绝与序列失败都在入口，回退切片已执行）
  St = vidJpeProbePowerOn(Dev, Core, vidJpeChainUpSeq[Core], &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (Roll.Step != 0u) ? VID_JPEGE_UP_ROLL
            : ((St == STATUS_DEVICE_NOT_READY) ? VID_JPEGE_UP_PWRCHK : VID_JPEGE_UP_PWRSEQ);
    goto Unwind;
  }
  PowOn = TRUE;
  // 5：重读快照做"能否访问核 n"判定；不通过时不读也不写窗口，整条反序回退
  RkgVidUnitSnapRead(Dev, Ix, &Snap);
  if (!RkgVidUnitAccessOk(Dev, Ix, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_JPEGE_UP_ACCCHK;
    goto Unwind;
  }
  // 6：通路核对表（VEPU2 没有可读的产品号）。这是第一笔读本核窗口的寄存器，读之前落盘一次
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidJpeChainGuardSeq[Core], 0u);
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  RtlZeroMemory(&Fail, sizeof(Fail));
  RkgVidPersistForSeq(Dev);
  if (RkgVidJpeSeqGuard(Core, &RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail(vidJpeChainGuardSeq[Core], &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPEGE_UP_GUARD;
    goto Unwind;
  }
  // 7：0x1B4 ← 0x00000200（清上一次留下的中断状态；厂商 vepu_reset 的最后一笔）
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidJpeChainUpSeq[Core], 0u);
  RkgVidSeqCbCru.Wr(&Ctx, RkgVidJpeCore[Core].Space, RKG_VID_JPEGE_INT, RKG_VID_JPEGE_INT_CLEAR);
  // 8：分页：设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并打开一组分页（打开的第 6 子步写 INT_MASK ← 0）
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    Stage = VID_JPEGE_UP_MMU;
    goto Unwind;
  }
  if (vidJpeMmuCloseIfOpen(Dev, Core, &MmuRun) == 0u) {
    RkgVidSeqLogFailGroup("jpege-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: paging close failed; the jpege core %lu is marked broken until the device restarts",
           (ULONG)Core);
    RkgVidUnitBroken(Dev, Ix);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPEGE_UP_MMU_BROKEN;
    goto Unwind;
  }
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidJpeMmuOpen(Dev, Core, Dte, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("jpege-iommu-on", MmuRun.Group, &MmuRun.Seq);
    // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开、状态不明：照探测模式 2 的同一支补关一次
    if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
      RtlZeroMemory(&MmuClose, sizeof(MmuClose));
      if (vidJpeMmuOff(Dev, Core, &MmuClose) != RKG_VID_MMU_OK) {
        RkgVidSeqLogFailGroup("jpege-iommu-off", MmuClose.Group, &MmuClose.Seq);
        GpuLog('E', "video: paging close failed; the jpege core %lu is marked broken until the device restarts",
               (ULONG)Core);
        RkgVidUnitBroken(Dev, Ix);
        St = STATUS_IO_DEVICE_ERROR;
        Stage = VID_JPEGE_UP_MMU_BROKEN;
        goto Unwind;
      }
    }
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPEGE_UP_MMU;
    goto Unwind;
  }
  MmuOpen = TRUE;
  // 9：读一组的 STATUS、DTE_ADDR 与 0x1B4，写一行 I（读数只进日志：四个编码核的上电与读数已在开发板上记录，见 docs/video/platform/diagnostics/testing.md；读数不作判据）
  Status = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) + RKG_VID_JPEGE_MMU_BASE +
                                                   RKG_VID_JPEGE_MMU_GROUP * 0x40u + RKG_VID_MMU_STATUS));
  IntSt = READ_REGISTER_ULONG((volatile ULONG *)(vidJpeWin(Dev, Core) + RKG_VID_JPEGE_INT));
  GpuLog('I', "video: jpe%lu power-on chain done: group 0 status 0x%08x dte 0x%08x int 0x%08x (chains up %lu, down %lu)",
         (ULONG)Core, Status, Dte, IntSt, S->UpCount, S->DownCount);
  // 10：置"核 n 在运行"（经同步例程置：在途的 ISR 读完之后才改）。置标志之前一组 INT_MASK 为 0（打开分页写过）
  RkgVidUnitSetRunning(Dev, Ix, TRUE);
  // 本核引擎（7～Core）的超时定时器、DPC 与复位工作项在这里建立，与下电链开头的 RkgVidRstDone 成对：工作项与 DPC 只
  //   在标志为真时动硬件。第 11 步失败走回退时不另停：下一次下电链的开头停掉
  RkgVidRstInit(Dev, (ULONG)(RKG_VID_ENGINE_JPEGE0 + Core));
  // 11：一组 INT_MASK ← 页错误与总线错两位。标志已置，中断到来时 ISR 一定认领
  if (vidJpeIrqMask(Dev, Core, vidJpeMaskOnSeq[Core], RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail(vidJpeMaskOnSeq[Core], &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_JPEGE_UP_IRQ;
    goto Unwind;
  }
  S->UpCount++;
  S->CheckRefused = 0u;                  // 判定拒绝与读数无效共用的原因段在这里结束
  return;

Unwind:
  // 失败只关本核，顺序固定：屏蔽（第 11 步失败过时）→ 清标志 → 关闭已打开的分页 → 下电表 → 放低速段 → 放公共段。
  //   上电表的失败（第 4 步）入口已回退到断电，取公共段失败（第 1 步）与判定拒绝（第 2 步）没有上过电，这几支只放
  //   （或保留）引用。上电表的回退也失败（第 5 段）与分页关不掉（第 9 段）的核电源或分页状态不明，两段引用保留、
  //   不再写任何寄存器（与 IEP2、VDPU121 等其余单元及本核下电链一致）。放低速段失败时掩码仍记在本核名下，不能先断
  //   公共段：标失效、保留公共段引用并返回
  RefsKept = (Stage == VID_JPEGE_UP_ROLL || Stage == VID_JPEGE_UP_MMU_BROKEN) ? TRUE : FALSE;
  GpuLog('E', "video: jpe%lu power-on chain failed at stage %lu (0x%08x): turning the core off again (close the paging "
         "group %u, power off %u, put the low-speed segment %u, put the common segment %u)", (ULONG)Core, (ULONG)Stage,
         St, (unsigned)((!RefsKept && MmuOpen) ? 1u : 0u), (unsigned)((!RefsKept && PowOn) ? 1u : 0u),
         (unsigned)((!RefsKept && LowHeld) ? 1u : 0u), (unsigned)((!RefsKept && VdpuHeld) ? 1u : 0u));
  if (Stage == VID_JPEGE_UP_ROLL) {
    GpuLog('E', "video: jpe%lu is marked broken and its two segment references are kept (the power state is unknown); "
           "a device restart clears it", (ULONG)Core);
    return;
  }
  if (Stage == VID_JPEGE_UP_MMU_BROKEN) {
    GpuLog('E', "video: jpe%lu keeps its two segment references because the paging state is unknown; a device restart "
           "clears it", (ULONG)Core);
    return;
  }
  if (Stage == VID_JPEGE_UP_IRQ) {       // 第 11 步失败过：一组的屏蔽可能已经写了 3，先写回 0
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (vidJpeIrqMask(Dev, Core, vidJpeMaskOffSeq[Core], RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
      RkgVidSeqLogFail(vidJpeMaskOffSeq[Core], &Fail);
      KeepRun = TRUE;                    // 写 0 失败：标志保留到关闭分页之后，关闭分页的第 3 步会再写一次 0
    }
  }
  // 标志只可能在第 10 步之后为真（第 11 步失败的那一支）。标志为真时 ISR 一直认领这八路中断并清源，电平线不会无人撤
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);
  }
  if (MmuOpen != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidJpeMmuOff(Dev, Core, &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("jpege-iommu-off", MmuRun.Group, &MmuRun.Seq);
      RkgVidUnitBroken(Dev, Ix);
      if (KeepRun) {
        GpuLog('E', "video: jpe%lu power-on chain unwind: closing the paging group failed while the irq mask may "
               "still be open; the core stays powered, running and broken until the device restarts", (ULONG)Core);
      } else {
        GpuLog('E', "video: jpe%lu power-on chain unwind: closing the paging group failed; the core stays powered and "
               "broken until the device restarts", (ULONG)Core);
      }
      return;                            // 分页状态不明（KeepRun 时屏蔽也不明）：不下电、不放两段引用
    }
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);   // 关闭分页的第 3 步已把屏蔽写回 0，到这里才清标志
  }
  if (PowOn != FALSE) {
    // 下电表（关本核的门控一笔）。失败时写行并标失效，仍放两段
    RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidJpeChainDownSeq[Core], 0u);
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (RkgVidJpeSeqPowerOff(Core, &RkgVidSeqCbCru, &Ctx, &Fail) != RKG_VID_SEQ_DONE) {
      RkgVidSeqLogFail(vidJpeChainDownSeq[Core], &Fail);
      GpuLog('E', "video: jpe%lu power-on chain unwind: the power-off table failed; the core is marked broken until "
             "the device restarts", (ULONG)Core);
      RkgVidUnitBroken(Dev, Ix);
    }
  }
  if (LowHeld != FALSE) {
    // 放低速段在下电表之后（本核的时钟先关、父时钟后关）。失败时低速段的掩码仍持有，公共段不能先断（先断公共段会关掉
    //   GATE_CON(44) 的低速位而 VdpuLows 仍非 0，后续单元取低速段会跳过上电表并被访问判定拒绝）：标失效、保留公共段引用
    if (RkgVidVdpuLowPut(Dev, Ix) != RKG_VID_SEQ_DONE) {
      GpuLog('E', "video: jpe%lu power-on chain unwind: releasing the low-speed segment failed; the common-segment "
             "reference is kept and the core is marked broken until the device restarts", (ULONG)Core);
      RkgVidUnitBroken(Dev, Ix);
      return;
    }
  }
  if (VdpuHeld != FALSE) {
    // 放公共段的引用（掩码清到 0 时执行公共段的下电表——VideoEnable 为 0 的独立路径里这就是 PD_VDPU 断电；失败把本核
    //   标失效，E 行已写）
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (RkgVidVdpuPut(Dev, Ix, &Fail) != RKG_VID_SEQ_DONE) {
      GpuLog('E', "video: jpe%lu power-on chain unwind: releasing the common segment failed; the core stays broken until "
             "the device restarts", (ULONG)Core);
    }
  }
}

// 一个核的下电链（RkgVidLifeDown 的首段与运行时电源的 ChainDown 调它）。"在运行"为假时一笔寄存器都不写
static VOID
vidJpeCoreChainDown (PGPU_DEVICE Dev, uint32_t Core)
{
  ULONG            Ix = RKG_VID_UNIT_JPEGE0 + Core;
  RKG_VID_UNIT_ST *S = &Dev->Vid->Unit[Ix];
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_MMU_RUN  MmuRun;
  BOOLEAN          KeepRun = FALSE;
  uint32_t         Res;

  // 0：先停本核引擎（7～Core）的超时定时器与复位工作项（置"停止中"、取消定时器、等"已排队"归零之后释放工作项）：
  //    之后不再有新的超时，也不会有一个工作项在核已经断电之后才开始复位。在"在运行"的判断之前：上一次上电留下的
  //    那一套同样要停
  RkgVidRstDone(Dev, (ULONG)(RKG_VID_ENGINE_JPEGE0 + Core));
  if (S->Running == FALSE) {
    return;                              // 本核没有上电（链没有成功，或已经下电）：一笔寄存器都不写
  }
  // 窗口已经解映射：屏蔽与关闭分页都要访问窗口，一笔都不写，只清标志（ISR 另判窗口为空），写一行原因
  if (Dev->Vid->HaveJpege == FALSE || Dev->Vid->Jpege == NULL) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: jpe%lu power-off chain skipped: the jpege window is not mapped (window 0x%08llx, mapped %p); "
             "the core is left as it is and its power state is checked by the next power-on check", (ULONG)Core,
             (unsigned long long)Dev->Vid->JpegePhys.QuadPart, Dev->Vid->Jpege);
    }
    return;
  }
  // 1：一组 INT_MASK ← 0，之后不会有新的本核中断
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (vidJpeIrqMask(Dev, Core, vidJpeMaskOffSeq[Core], RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
    RkgVidSeqLogFail(vidJpeMaskOffSeq[Core], &Fail);
    KeepRun = TRUE;                      // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 步会再写一次 0
  }
  // 2：经同步例程清"核 n 在运行"。屏蔽写 0 失败时本步不清：标志为真时 ISR 仍认领这八路中断并清源
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);
  }
  // 停单元（vid_reset.c 的 RkgVidEngPowerDownStop，与 vdec1、VDPU121、rkjpegd 的下电链同一段）：清本核引擎的整队（被中止的
  //   作业按失败上报完成）；清掉了已经启动、还没报完成的队首，或本核引擎还有扣留时，先复位本核（引擎描述的 UnitReset，
  //   即 RkgVidJpegeReset）——核可能还在执行那个作业，复位之后再关闭分页。复位失败时核可能仍在访存：不关闭分页、
  //   不下电、不放两段引用，原因行由它写。FailBreaks 为假，这里不补标失效（复位入口自己按失败的种类决定）
  if (RkgVidEngPowerDownStop(Dev, (ULONG)(RKG_VID_ENGINE_JPEGE0 + Core), vidJpeChainDownSeq[Core]) ==
      RKG_VID_DOWN_FAIL) {
    return;
  }
  // 3：关闭一组分页。失败：本核仍带电、分页状态不明，标失效，两段的引用不放、扣留不还
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidJpeMmuOff(Dev, Core, &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("jpege-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: jpe%lu power-off chain step 3 (close the paging group) failed; the core stays powered and broken "
           "until the device restarts", (ULONG)Core);
    RkgVidUnitBroken(Dev, Ix);
    return;                              // 标志保留（KeepRun 那一支）：屏蔽不明而核心仍带电
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);   // 关闭分页的第 3 步已把屏蔽写回 0，到这里才清标志
  }
  // 还本核引擎的扣留：分页已经关掉，本核不会再按扣住的影子页表访存（关闭分页之前不还）。没有扣留时是空操作
  RkgVidShadReleaseHeldEng(Dev, (ULONG)(RKG_VID_ENGINE_JPEGE0 + Core));
  // 4：本核的下电表（一笔关门控）。失败：入口写失败行并标失效；两段的引用不放（本核仍上电）
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidJpeChainDownSeq[Core], 0u);
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidJpeSeqPowerOff(Core, &RkgVidSeqCbCru, &Ctx, &Fail) != RKG_VID_SEQ_DONE) {
    RkgVidSeqLogFail(vidJpeChainDownSeq[Core], &Fail);
    GpuLog('E', "video: jpe%lu power-off chain step 4 (power off) failed; the core stays broken until the device "
           "restarts", (ULONG)Core);
    RkgVidUnitBroken(Dev, Ix);
    return;
  }
  // 5：放低速段（在下电表之后：本核的时钟先关、父时钟后关）。失败时掩码仍记在本核名下，公共段不能先断：不放下电表之后
  //    的那个引用，写行并标失效——父时钟的状态不明，下一次上电不得在电源状态不明时执行
  if (RkgVidVdpuLowPut(Dev, Ix) != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: jpe%lu power-off chain step 5 (release the low-speed segment) failed; the common-segment "
           "reference is kept and the core is marked broken until the device restarts", (ULONG)Core);
    RkgVidUnitBroken(Dev, Ix);
    return;
  }
  // 6：放公共段的引用（掩码清到 0 时执行公共段的下电表）。失败：引用位已在上一步清掉而 PD_VDPU 可能仍上着电，本核还没
  //    标失效时在这里补标（公共段的下电表失败时放引用已标过），E 行已由它写
  RtlZeroMemory(&Fail, sizeof(Fail));
  Res = RkgVidVdpuPut(Dev, Ix, &Fail);
  if (Res != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: jpe%lu power-off chain step 6 (release the common segment) failed (result %lu); the vdpu "
           "reference bit is cleared while the common segment may still be powered and the core is marked broken "
           "until the device restarts", (ULONG)Core, (unsigned long)Res);
    if (S->State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, Ix);
    }
    return;
  }
  // 两段都放好之后才计下电次数并写完成行：完成行与 down 计数只在这时成立，失败的那两支写到 E 行为止
  S->DownCount++;
  GpuLog('I', "video: jpe%lu power-off chain done (chains up %lu, down %lu; irq isr %lu dpc %lu; 0x1b4 words %lu)",
         (ULONG)Core, S->UpCount, S->DownCount, Dev->Vid->IrqJpegeIsrCount, Dev->Vid->IrqJpegeDpcCount,
         Dev->Vid->IrqJpegeStCount[Core]);
}

// 四个描述里的两条链（运行时的 VEPU121 节点上电与下电）：上电完成 = 本核"在运行"为真；下电完成 = 它不在运行且本核
//   没有标为失效
#define VID_JPEGE_CHAIN(N)                                                                                \
static BOOLEAN                                                                                            \
vidJpe##N##ChainUp (PGPU_DEVICE Dev)                                                                      \
{                                                                                                         \
  vidJpeCoreChainUp(Dev, (N));                                                                            \
  return (Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + (N)].Running != FALSE) ? TRUE : FALSE;                       \
}                                                                                                         \
static BOOLEAN                                                                                            \
vidJpe##N##ChainDown (PGPU_DEVICE Dev)                                                                    \
{                                                                                                         \
  vidJpeCoreChainDown(Dev, (N));                                                                          \
  return ((Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + (N)].Running == FALSE) &&                                   \
          (Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + (N)].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;           \
}

VID_JPEGE_CHAIN(0)
VID_JPEGE_CHAIN(1)
VID_JPEGE_CHAIN(2)
VID_JPEGE_CHAIN(3)

// 下电链的入口：按核 3～0 依次（上电的反序），"在运行"为假的核不写寄存器。上电由单元描述的 ChainUp 按核 0～3 依次走链体
VOID
RkgVidJpegeLifeDown (struct _GPU_DEVICE *Dev)
{
  uint32_t Core;

  for (Core = RKG_VID_JPEGE_CORES; Core-- > 0u;) {
    vidJpeCoreChainDown(Dev, Core);
  }
}

// ---- 复位入口（VID-PLAT-RST，docs\video\platform\reset\design.md 的 VEPU121 四核一节）---------------------------------
// 次序：CRU 复位表（0x19C ← 0、拉住两根复位线、5 µs、撤销、0x1B4 ← 0x00000200；表内失败已补撤销）→ 通路核对表
//   （读 0x1B4 不为全 1）→ 设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并重新打开一组分页（打开的第 6 子步写
//   INT_MASK ← 0）。段 2～5 的失败把本核标为失效（RkgVidUnitBroken），本次加载期间不再为它上电；设备级空页目录分配
//   失败是主机的资源问题，不标失效、分页保持原样（与 VDPU121、rkjpegd 的同一支同口径）。不做"能否访问核 n"判定：
//   调用者（引擎复位体与下电链的停单元）已经判定过。进入时"核 n 在运行"为真：第一笔复位写之前先把一组 INT_MASK
//   写 0，再经同步例程清标志（复位线拉住期间 ISR 不得读本核窗口；先屏蔽后清标志，与 vdec1、VDPU121、rkjpegd、编码核
//   的复位入口同一次序）；屏蔽写 0 失败时不复位，标失效、标志保留。复位成功后经同步例程把标志置回，屏蔽由复位体的
//   MaskOn 写回。进入时标志为假（下电链已屏蔽并清标志，再经停单元调用）则全程不改标志、不写屏蔽。
//   上电链不调用本函数，第 6～8 步内联执行同样的表。只复位本核，其余三核与 VDPU121、rkjpegd 不受影响。
//   调用者持 CtlLock、PASSIVE_LEVEL（重新打开分页的强制复位带约 100 ms 的长轮询，KeDelayExecutionThread 只能在
//   PASSIVE 用；整卡复位那一条不持 CtlLock、持 HwGate）。
NTSTATUS
RkgVidJpegeReset (struct _GPU_DEVICE *Dev, uint32_t Core, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk)
{
  ULONG                    Ix = RKG_VID_UNIT_JPEGE0 + Core;
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[Ix];
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         FailRst;
  RKG_VID_MMU_RUN          Mmu;
  uint32_t                 Rec[RKG_VID_REC_COUNT + 1u];
  uint32_t                 Dte;
  BOOLEAN                  WasRunning;
  NTSTATUS                 St;

  if (Stage != NULL) {
    *Stage = 0u;
  }
  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Chk != NULL) {
    RtlZeroMemory(Chk, sizeof(*Chk));
  }
  if (Dev->Vid->HaveJpege == FALSE || Dev->Vid->Jpege == NULL) {
    // 窗口：CRU 复位表的两笔窗口写与重新打开分页都要写它。没有映射时不写任何寄存器，也不标失效（主机的资源问题）
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: jpe%lu reset refused: the jpege window is not mapped (window 0x%08llx, mapped %p); not a single "
             "register is written", (ULONG)Core, (unsigned long long)Dev->Vid->JpegePhys.QuadPart, Dev->Vid->Jpege);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 0：进入时在运行：先把一组 INT_MASK 写 0，再经同步例程清标志，之后才写第一笔复位寄存器（次序与理由见函数头）。
  //    进入时标志为假（下电链清过标志之后的停单元）：核仍带电、时钟与分页都在，直接复位，全程不改标志
  WasRunning = S->Running;
  if (WasRunning) {
    RtlZeroMemory(&FailRst, sizeof(FailRst));
    if (vidJpeIrqMask(Dev, Core, vidJpeMaskOffSeq[Core], RKG_VID_IRQ_MASK_OFF, &FailRst) == 0u) {
      RkgVidSeqLogFail(vidJpeMaskOffSeq[Core], &FailRst);
      if (Fail != NULL) {
        *Fail = FailRst;
      }
      GpuLog('E', "video: jpe%lu reset failed before the cru reset: the interrupt mask could not be written to 0; the "
             "core is marked broken until the device restarts (running flag kept)", (ULONG)Core);
      RkgVidUnitBroken(Dev, Ix);
      return STATUS_IO_DEVICE_ERROR;
    }
    RkgVidUnitSetRunning(Dev, Ix, FALSE);  // 在途的 ISR 读完之后才写复位寄存器
  }
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidJpeResetSeq[Core], 0u);
  GpuLog('I', "video: jpe%lu reset start: the cru reset table, then the access guard and one iommu group reopened after "
         "a force reset", (ULONG)Core);
  GpuLogPersist();                     // 第一笔写本核窗口的寄存器之前落盘
  Rec[0] = 0u;
  Rec[RKG_VID_REC_VDPU] = 0u;
  Rec[RKG_VID_REC_RKVDEC0] = 0u;
  // 1：CRU 复位表（第 1、6 步写窗口，第 2～5 步写 CRU）
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidJpeSeqCruReset(Core, &RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
    RkgVidSeqLogFail(vidJpeResetSeq[Core], &FailRst);
    if (Stage != NULL) {
      *Stage = VID_JPEGE_RST_CRU;
    }
    if (Fail != NULL) {
      *Fail = FailRst;
    }
    GpuLog('E', "video: jpe%lu reset failed at stage %lu (cru): the core is marked broken until the device restarts",
           (ULONG)Core, (ULONG)VID_JPEGE_RST_CRU);
    RkgVidUnitBroken(Dev, Ix);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 2：通路核对表（复位之后的读写通路确认；VEPU2 没有产品号可读）
  Ctx.Seq = vidJpeChainGuardSeq[Core];
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidJpeSeqGuard(Core, &RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
    RkgVidSeqLogFail(vidJpeChainGuardSeq[Core], &FailRst);
    if (Stage != NULL) {
      *Stage = VID_JPEGE_RST_GUARD;
    }
    if (Fail != NULL) {
      *Fail = FailRst;
    }
    GpuLog('E', "video: jpe%lu reset failed at stage %lu (guard): the core is marked broken until the device restarts",
           (ULONG)Core, (ULONG)VID_JPEGE_RST_GUARD);
    RkgVidUnitBroken(Dev, Ix);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 3：设备级空页目录（与 vdec0、编码核、VDPU121、rkjpegd 共用一张）。分配失败不标失效、分页保持原样
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: jpe%lu reset: the device level empty page directory is not available 0x%08x; the iommu group keeps "
           "its paging", (ULONG)Core, St);
    return St;
  }
  // 4：已打开分页的一组先关闭（按 STATUS 的分页位判）。关不掉时分页状态不明，断电之前还要读它：标为失效，
  //    调用者不下电、也不放两段引用
  if (vidJpeMmuCloseIfOpen(Dev, Core, &Mmu) == 0u) {
    RkgVidSeqLogFailGroup("jpege-iommu-off", Mmu.Group, &Mmu.Seq);
    GpuLog('E', "video: paging close failed; the jpege core %lu is marked broken until the device restarts",
           (ULONG)Core);
    RkgVidUnitBroken(Dev, Ix);
    if (Stage != NULL) {
      *Stage = VID_JPEGE_RST_MMU_BROKEN;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  // 5：强制复位并重新打开一组分页
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  if (vidJpeMmuOpen(Dev, Core, Dte, &Mmu) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("jpege-iommu-on", Mmu.Group, &Mmu.Seq);
    GpuLog('E', "video: jpe%lu reset failed at stage %lu (mmu): the core is marked broken until the device restarts",
           (ULONG)Core, (ULONG)VID_JPEGE_RST_MMU);
    RkgVidUnitBroken(Dev, Ix);
    if (Stage != NULL) {
      *Stage = VID_JPEGE_RST_MMU;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  GpuLog('I', "video: jpe%lu reset done; paging opened on one iommu group (dte 0x%08x)", (ULONG)Core, Dte);
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, Ix, TRUE); // 经同步例程置回：此后 ISR 才恢复读本核窗口
  }
  S->CheckRefused = 0u;                // 判定拒绝与读数无效共用的原因段在复位成功时结束
  return STATUS_SUCCESS;
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 VEPU121 一节）----------------------------------
// 四核各有一路电平中断（SPI 122/124/126/128、GSIV 154/156/158/160）与它自己 IOMMU 的一路（SPI 121/123/125/127、GSIV
//   153/155/157/159），八路进 GPU 的同一个 ISR：由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经核 0 描述的 Isr 槽
//   调用 RkgVidJpegeIsr（只调一次），排在 rkjpegd 的分支之后；RkgVidDpcAll 按 RkgVidDpcOrder 经核 0 描述的 Dpc 槽调用
//   RkgVidJpegeDpc，排在 RkgVidJpgdDpc 之后。ISR 按核号的表循环四核：核 n 的"在运行"为假时跳过、不读它的
//   窗口；为真时读 0x1B4，bit0 为 0 时不认领，否则写 0x1B4 ← 0（厂商 vepu_irq 的清源写法；本驱动不写主线的
//   AXI_CTRL ← 0，每作业写全 184 个寄存器时那一笔随下一作业重写），把读数用原子操作并进该核的待处理位，再读该核一组
//   INT_STATUS 并按第 2 版的顺序清源（与 vdec0 同一个函数 RkgVidMmuIsrGroup，组基址 0x800），排 DPC 并返回 TRUE。
// 待处理位的取走者只有一个：vdec.c 的 RkgVidJobDpc 末尾（vidJpegeJobDpc），它判引擎 7～10 的完成并把读数交接给本节的
//   RkgVidJpegeDpc 计数。四核上电而节点没有报出（没有上下文）时出现的状态位不是任何作业的完成：判定侧不动队列、只计
//   状态位，故障按"没有作业"计数并写一行 W（与 VDPU121、rkjpegd 同一位置）。

// RkgVidMmuIsrGroup 的组基址表：四核各一组，但该函数在页错误分支按 RKG_VID_MMU_GROUPS 写每一组的 INT_MASK，它会读
//   Bases[1]。表按两组各填一项，两项都指同一组（0x800）：第二遍是对同一个 0x81C 的写 0（幂等），既不越界，也不碰窗口
//   里其它偏移
static const uint16_t vidJpeMmuIsrBase[RKG_VID_MMU_GROUPS] = {
  RKG_VID_JPEGE_MMU_BASE, RKG_VID_JPEGE_MMU_BASE
};
RKGPU_W_STATIC_ASSERT(sizeof(vidJpeMmuIsrBase) / sizeof(vidJpeMmuIsrBase[0]) == RKG_VID_MMU_GROUPS,
                      "vidJpeMmuIsrBase has one entry per RKG_VID_MMU_GROUPS: RkgVidMmuIsrGroup reads Bases[H] for every "
                      "group when a page fault is claimed");

BOOLEAN
RkgVidJpegeIsr (PGPU_DEVICE Dev)
{
  uint32_t Core;
  uint32_t St;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Jpege == NULL) {
    return FALSE;                                  // 窗口没有映射：一笔寄存器都不读
  }
  for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
    volatile UCHAR *Win;

    if (Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + Core].Running == FALSE) {
      continue;                                    // 这个核没有上电或正在下电：不读它的窗口与 IOMMU 组
    }
    Win = vidJpeWin(Dev, Core);
    St = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_INT));
    if (RkgVidJpeIrqClaimed(St)) {
      // 先撤电平线（0x1B4 ← 0），再把读数并进待处理位。顺序与厂商的 vepu_irq 相同
      WRITE_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_INT), 0u);
      InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendJpege[Core], (LONG)St);
      Claimed = 1u;
    }
    if (RkgVidMmuIsrGroup(Win, vidJpeMmuIsrBase, RKG_VID_JPEGE_MMU_GROUP, &Dev->Vid->IrqPendJpegeMmu[Core],
                          &Dev->Vid->IrqJpegeIova[Core], &Dev->Vid->IrqJpegeStatus[Core]) != 0u) {
      Claimed = 1u;
    }
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 八处都是 0：不是 VEPU121 的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpegeIsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// DPC 的 VEPU121 分支：四核各自一份待处理字与一组 INT_STATUS，只计数并按原因写第一次的行。待处理位的取走与作业判定
//   在 vdec.c 的 RkgVidJobDpc 末尾（vidJpegeJobDpc，先于本函数调用）：它把每核 0x1B4 与一组 INT_STATUS 的读数交接给
//   引擎 7～10 各自的 VidJobTakeVdec0 / VidJobTakeMmu[0]，本函数只计交接过来的那一份，因此一份位只判一次、只计一次
//   （与 vdec0、VDPU121 的同一做法）。不访问寄存器、不持 HwRundown
VOID
RkgVidJpegeDpc (PGPU_DEVICE Dev)
{
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_MMU_FAULT F;
  uint32_t          Core;
  uint32_t          Kinds;
  uint32_t          K;
  LONG              St;
  LONG              Ist;

  for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
    RKG_VID_JOB_ENG   *E = &Dev->Vid->Eng[RKG_VID_ENGINE_JPEGE0 + Core];

    St = InterlockedExchange(&E->VidJobTakeVdec0, 0);
    if (St != 0) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpegeDpcCount);
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpegeStCount[Core]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqJpegeStShown[Core], 1, 0) == 0) {
        // 第一次写原值：之后到达的状态字由引擎的完成判定（RkgVidJobJudge）处置，这里只计数
        GpuLog('W', "video: jpe%lu status word set, 0x1b4 = 0x%08x (first time; later ones are only counted)",
               (ULONG)Core, (uint32_t)St);
      }
    }
    Ist = InterlockedExchange(&E->VidJobTakeMmu[0], 0);
    if (Ist != 0) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpegeDpcCount);
      RkgVidMmuFault((uint32_t)Ist, Dev->Vid->IrqJpegeStatus[Core], Dev->Vid->IrqJpegeIova[Core], &F);
      Kinds = RkgVidIrqFaultKinds(&F);
      for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
        if ((Kinds & (1u << K)) == 0u) {
          continue;
        }
        InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqJpegeMmuCount[Core][K]);
        if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqJpegeMmuShown[Core][K], 1, 0) == 0) {
          GpuLog('E', "video: jpe%lu iommu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later ones are "
                 "only counted)", (ULONG)Core, FaultName[K], F.Iova, (uint32_t)Ist, Dev->Vid->IrqJpegeStatus[Core]);
        }
      }
    }
  }
}

// ---- 结果读回（docs\video\encode\kernel\reference.md 的第 6 节）---------------------------------------------------------
// DPC 判定之后、出队清在执行标志之前由引擎描述的 EncSnap（以及非 DPC 收尾路径的 ResultPut）调用：Read 为真、核 Core
//   在运行且窗口已映射时先读该核的 0x0D4（码流位数）与 0x1A0（MB_CTRL 诊断），连同 IsrStatus（ISR 存下的 0x1B4 原值；
//   ISR 认领时已写 0x1B4 ← 0 清源，寄存器里读不回，因此只读这两个寄存器）交给 video_jpege_calc.h 的 RkgVidJpeResultFill
//   （BsBytes 在内核里除以 8）；当作业以纯输出缓冲满（Verdict 为 DONE 且 IsrStatus 带 bit5）结束时，读完 0x0D4 与 0x1A0
//   之后立即同步清零本核的 0x19C（停编码）与 0x0D8（清 AXI 控制）并写 0x1B4 ← 0x200 清状态（照主线 rockchip_vpu2_enc_reset
//   与厂商 vepu_reset 的寄存器步，不拉 CRU 复位线以保留 IOMMU 分页），确保紧接启动的扩容重编作业面对干净的核状态。
//   IsrStatus 为 NULL 的两条路（软件超时收尾、清队列上报中止的作业）没有 Status 来源，换算按"没有读"填。否则判定与栅栏
//   号仍然填写、寄存器各字段为 0、ReadOk = 0：用户态等的是这个用户序号，环里不缺项。≤ DISPATCH，不等待、不分配、不写日志
VOID
RkgVidJpegeResultSnap (PGPU_DEVICE Dev, uint32_t Core, uint32_t Fence, uint32_t Verdict, uint32_t Read,
                       const uint32_t *IsrStatus, rkgpu_video_enc_result *Out)
{
  volatile UCHAR *Win;
  uint32_t        StrmLen;
  uint32_t        MbCtrl;

  if (Out == NULL) {
    return;
  }
  if ((Read == 0u) || (Core >= RKG_VID_JPEGE_CORES) ||
      (Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + Core].Running == FALSE) || (Dev->Vid->Jpege == NULL)) {
    RkgVidJpeResultFill(Out, Fence, Verdict, 0u, NULL, 0u, 0u);   /* 没有读：核没有上电或正在下电、窗口没有映射 */
    return;
  }
  Win = vidJpeWin(Dev, Core);
  StrmLen = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_STRM_LEN));
  MbCtrl = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_MB_CTRL));
  if ((Verdict == RKG_VID_JOB_DONE) && (IsrStatus != NULL) && ((*IsrStatus & RKG_VID_JPEGE_JOB_BUF_FULL_BIT) != 0u)) {
    WRITE_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_ENC_EN), 0u);
    WRITE_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_AXI_CTRL), 0u);
    WRITE_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_JPEGE_INT), RKG_VID_JPEGE_INT_CLEAR);
  }
  RkgVidJpeResultFill(Out, Fence, Verdict, 1u, IsrStatus, StrmLen, MbCtrl);
}

// ---- 引擎适配（VID-ENG-JOB）：VEPU121 四核（引擎 7～10）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

// VEPU121 四核的一组 IOMMU 的诊断读数（组 0 在核 n 窗口 +0x800，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与
//   vidMmuSnap 相同，窗口是核 n 的寄存器组基址（Dev->Vid->Jpege + 核号 × 0x4000）。"在运行"取本核单元的标志；不在运行
//   或窗口没有映射时一笔都不读。用途同上：作业失败、页错误的现场与复位开始/完成各读一次写进日志。四个包装只差核号，
//   公共体不按核号分支
static VOID
vidEngJpegeMmuSnapCore (PGPU_DEVICE Dev, uint32_t Core, VID_MMU_SNAP *S)
{
  volatile UCHAR *Win;
  uint32_t        G;
  uint32_t        Base;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0 + Core].Running == FALSE) || (Dev->Vid->Jpege == NULL)) {
    return;
  }
  Win = Dev->Vid->Jpege + Core * RKG_VID_JPEGE_CORE_STRIDE;
  Base = RKG_VID_JPEGE_MMU_BASE + RKG_VID_JPEGE_MMU_GROUP * 0x40u;
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
}

#define VID_JPEGE_MMUSNAP(N)                                                                              \
static VOID                                                                                               \
vidEngJpege##N##MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)                                                \
{                                                                                                         \
  vidEngJpegeMmuSnapCore(Dev, (N), S);                                                                    \
}

VID_JPEGE_MMUSNAP(0)
VID_JPEGE_MMUSNAP(1)
VID_JPEGE_MMUSNAP(2)
VID_JPEGE_MMUSNAP(3)

// VEPU121 四核的故障解码：与 vdec0、编码核同一种（RkgVidMmuFault），读数取 ISR 记下的那一核的组（video_jpege_hw.c 的
//   RkgVidJpegeIsr 并进核 n 自己的待处理位之前记下；每核只有一组 RKG_VID_JPEGE_MMU_GROUP，组号恒为 0，所以存根按核号
//   而不是按组号排）。四个包装只差核号，公共体不按核号分支
static VOID
vidEngJpegeFaultCore (PGPU_DEVICE Dev, uint32_t Core, uint32_t Ist, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid->IrqJpegeStatus[Core], Dev->Vid->IrqJpegeIova[Core], F);
}

#define VID_JPEGE_FAULT(N)                                                                                \
static VOID                                                                                               \
vidEngJpege##N##Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)                \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  vidEngJpegeFaultCore(Dev, (N), Ist, F);                                                                 \
}

VID_JPEGE_FAULT(0)
VID_JPEGE_FAULT(1)
VID_JPEGE_FAULT(2)
VID_JPEGE_FAULT(3)

// VEPU121 核 n 的单元复位：CRU 复位表（拉住与撤销本核的两根复位线）、通路核对、已打开分页的一组关闭、强制复位并重新
//   打开一组分页（video_jpege_hw.c 的 RkgVidJpegeReset，按核号入参；四个包装只差核号，公共体不按核号分支）。VEPU2
//   没有软复位，整条是硬复位：成功时累加本引擎的硬复位计数。失败时入口把该核标为失效（分页关不掉的那一支分页状态
//   不明）；屏蔽的补写在复位体的第 3 步（RkgVidJpege<n>MaskOn）
static NTSTATUS
vidEngJpegeUnitResetCore (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E, uint32_t Core)
{
  NTSTATUS St = RkgVidJpegeReset(Dev, Core, NULL, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

#define VID_JPEGE_UNITRESET(N)                                                                            \
static NTSTATUS                                                                                           \
vidEngJpege##N##UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)                                            \
{                                                                                                         \
  return vidEngJpegeUnitResetCore(Dev, E, (N));                                                           \
}

VID_JPEGE_UNITRESET(0)
VID_JPEGE_UNITRESET(1)
VID_JPEGE_UNITRESET(2)
VID_JPEGE_UNITRESET(3)

// VEPU121 四核的清队列原因段：错误位一档写 engine reset (encoder error)（与 RkgVidJpeRstWhyName 一致），其余与解码
//   单元相同。行首仍是 engine reset：这四核的复位行首是 "video: jpe<n> engine reset"
static PCSTR
vidJpeRstPurgeWhy (uint32_t Why)
{
  return (Why == RKG_VID_RST_WHY_ERROR) ? "engine reset (encoder error)" : vidRstPurgeWhy(Why);
}

// VEPU121 四核的页错误行与事件的状态字段：该核的 ISR 记下的那一组 STATUS（每核只有一组）。四个包装只差核号，公共体
//   不按核号分支
static uint32_t
vidEngJpegePfStatusCore (PGPU_DEVICE Dev, uint32_t Core)
{
  return Dev->Vid->IrqJpegeStatus[Core];
}

#define VID_JPEGE_PFSTATUS(N)                                                                             \
static uint32_t                                                                                           \
vidEngJpege##N##PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)                     \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  UNREFERENCED_PARAMETER(F);                                                                              \
  return vidEngJpegePfStatusCore(Dev, (N));                                                               \
}

VID_JPEGE_PFSTATUS(0)
VID_JPEGE_PFSTATUS(1)
VID_JPEGE_PFSTATUS(2)
VID_JPEGE_PFSTATUS(3)

// VEPU121 核 n 的窗口缺失（在运行标志为真而四核共用的那个窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的
//   原因，调用者因此不再补写"page directory switch, no step was written"。四个包装只差核号，公共体不按核号分支
static uint32_t
vidEngJpegeNoWindowCore (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails, uint32_t Core)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: jpe%lu job %u failed (window): pid %p, dir %llx: the window (0xFDBA0000, core %u) is not mapped "
           "(%p); no register is written (n=%ld)", Core, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Core,
           (PVOID)Dev->Vid->Jpege, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

#define VID_JPEGE_NOWINDOW(N)                                                                             \
static uint32_t                                                                                           \
vidEngJpege##N##NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)                               \
{                                                                                                         \
  return vidEngJpegeNoWindowCore(Dev, J, Fails, (N));                                                     \
}

VID_JPEGE_NOWINDOW(0)
VID_JPEGE_NOWINDOW(1)
VID_JPEGE_NOWINDOW(2)
VID_JPEGE_NOWINDOW(3)

// VEPU121 四核的结果读回（引擎描述的 EncSnap 与 ResultPut）：DPC 在 VidJobLock 内、出队清忙标志之前经 EncSnap 调用
//   RkgVidJpegeResultSnap 锁存 0x0D4 与 0x1A0（缓冲满时同步清零本核 0x19C、0x0D8 并写 0x1B4 清除位），放锁后再由
//   ResultPut 写进上下文结果环；非 DPC 收尾路径（软件超时、清队列）未走 EncSnap 时由 ResultPut 直接调用同一份读回。
//   当作业以完成结束且 0x1B4 带 bit5（输出缓冲满）时，每核首次输出一行 I 级日志写明核号、栅栏号、0x1B4 原值、BsBytes
//   读回值及同步静默寄存器且不复位引擎的处置，后续仅计数（每次启动设备在 RkgVidInflightReset 清零）。

static VOID
vidEngJpegeEncSnapCore (PGPU_DEVICE Dev, RKG_VID_JOB *J, uint32_t Verdict, const uint32_t *IsrStatus, uint32_t Core)
{
  RtlZeroMemory(&J->EncSnap, sizeof(J->EncSnap));
  RkgVidJpegeResultSnap(Dev, Core, (uint32_t)J->FenceId, Verdict, 1u, IsrStatus, &J->EncSnap);
  J->HaveEncSnap = 1u;
}

static VOID
vidEngJpegeResultPutCore (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read,
                          const uint32_t *IsrStatus, uint32_t Core)
{
  rkgpu_video_enc_result Res;

  if (J->HaveEncSnap != 0u) {
    Res = J->EncSnap;
  } else {
    RtlZeroMemory(&Res, sizeof(Res));
    RkgVidJpegeResultSnap(Dev, Core, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, &Res);
  }
  RkgVidEncResPut(Dev, J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
  if ((Verdict == RKG_VID_JOB_DONE) && (IsrStatus != NULL) &&
      ((*IsrStatus & RKG_VID_JPEGE_JOB_BUF_FULL_BIT) != 0u) && (Core < RKG_VID_JPEGE_CORES)) {
    if (InterlockedIncrement(&RkgVidJpeBufFullCount[Core]) == 1) {
      GpuLog('I', "video: jpe%lu job %u buffer full: pid %p, 0x1b4 = 0x%08x, bs_bytes %u (read_ok %u); "
             "core registers quiesced and result written back, no engine reset; first time, later ones are only counted",
             (ULONG)Core, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, *IsrStatus, Res.BsBytes, Res.ReadOk);
    }
  }
}

#define VID_JPEGE_RESULT_PUT(N)                                                                             \
static VOID                                                                                                 \
vidEngJpege##N##EncSnap (PGPU_DEVICE Dev, RKG_VID_JOB *J, uint32_t Verdict, const uint32_t *IsrStatus)      \
{                                                                                                           \
  vidEngJpegeEncSnapCore(Dev, J, Verdict, IsrStatus, (N));                                                  \
}                                                                                                           \
static VOID                                                                                                 \
vidEngJpege##N##ResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read,           \
                           const uint32_t *IsrStatus)                                                        \
{                                                                                                           \
  vidEngJpegeResultPutCore(Dev, J, Verdict, Read, IsrStatus, (N));                                           \
}

VID_JPEGE_RESULT_PUT(0)
VID_JPEGE_RESULT_PUT(1)
VID_JPEGE_RESULT_PUT(2)
VID_JPEGE_RESULT_PUT(3)

// ---- VEPU121 四核（引擎 7～10）的日志行：一份代码按核生成四份（VID_ENG_LOG 一份、行首 "video: jpe<n> "），行文照
//      VDPU121 的同类行，读数换成该核的状态字 0x1B4 与核 n 的一组 IOMMU（+0x800）。页错误的越界、现场与上报三行与
//      vdec0 共用（行文不读窗口，组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套。描述的 PfWaitEnd 为真，
//      "硬件看门狗结束作业"一行（PfEnd）必有（编码核 0 同一做法）
static VOID
vidLogJpeBodyStart (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前本核那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status 0x%08x raw 0x%08x "
         "mask 0x%08x dte 0x%08x", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogJpeBodySwFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                     const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) reg 0x%x "
         "expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not written "
         "(n=%ld)", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogJpeBodySwitched (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                       const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：本核那一组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging was off on "
         "group mask 0x%x, pending fault acknowledged on group mask 0x%x", Who, J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x1B4 的读数、置起的错误位与本核那一组 IOMMU 的读数。VEPU121 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogJpeBodyFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,
                   uint32_t FailBits, const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (%s): pid %p, 0x1b4 = 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw 0x%08x mask "
         "0x%08x fault addr 0x%08x; the jpege core %lu is reset before the next job", Who, S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0], Core);
}

static VOID
vidLogJpeBodyPfHit (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "%sjob %u hit an IOMMU fault (0x1b4 = 0x%08x, INT_STATUS 0x%08x): the job stays at the head of the queue "
         "and the jpege core %lu is reset after the watchdog; node %u stalls until then", Who, S->FenceId, Status, Fault,
         Core, (ULONG)vidJobNodeOf(Dev, RKG_VID_ENGINE_JPEGE0 + Core));
}

static VOID
vidLogJpeBodyPfNoJob (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('W', "%siommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence to "
         "attribute it to); the jpege core %lu is reset to reopen paging and unmask the group", Who, Group, F->Iova, Core);
}

static VOID
vidLogJpeBodyPfInReset (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('D', "%siommu group %u addr 0x%08x while the jpege core %lu is being reset: counted, not reported", Who, Group,
         F->Iova, Core);
}

static VOID
vidLogJpeBodyPfEnd (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group,
                    ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "%sjob %u ended by the hardware watchdog after a page fault (0x1b4 = 0x%08x, group %u addr 0x%08x): pid %p; "
         "reported failed, the jpege core %lu is reset before the next job and the page fault is reported after that",
         Who, S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid, Core);
}

static VOID
vidLogJpeBodyPfReport (uint32_t Core, PCSTR Who, const VID_PF_SEEN *P, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(Core);
  if (Sent == FALSE) {
    GpuLog('E', "%spage fault group %lu addr 0x%08x (kind %lu, fence %u) not reported: the synchronize routine is not "
           "available", Who, P->Group, P->Iova, P->Kind, P->Fence);
    return;
  }
  GpuLog('I', "%spage fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)", Who, P->Group,
         P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// 四份实例（vidLogJpe0～3）：包装只把核号与行首传给上面的公共体，公共体不按核号分支。队列就绪一行在本核没有上电时
//   不写（与编码核、VDPU121、rkjpegd 同一做法）
#define VID_JPEGE_LOG(N)                                                                                   \
static VOID vidLogJpe##N##Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)                     \
{ vidLogJpeBodyStart((N), "video: jpe" #N " ", Dev, J, Steps); }                                            \
static VOID vidLogJpe##N##SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                      \
                                  const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)                                 \
{ vidLogJpeBodySwFail((N), "video: jpe" #N " ", Dev, J, Dte, Sw, Fails); }                                  \
static VOID vidLogJpe##N##Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                    \
                                    const RKG_VID_MMU_SW_RUN *Sw)                                           \
{ vidLogJpeBodySwitched((N), "video: jpe" #N " ", Dev, J, Dte, Sw); }                                       \
static VOID vidLogJpe##N##Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,  \
                                uint32_t FailBits, const RKG_VID_DEC_ERR *Err)                              \
{ vidLogJpeBodyFail((N), "video: jpe" #N " ", Dev, S, Verdict, Status, FailBits, Err); }                    \
static VOID vidLogJpe##N##PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,             \
                                   uint32_t Group)                                                          \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfNoJob((N), "video: jpe" #N " ", Dev, F, Group); }           \
static VOID vidLogJpe##N##PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,           \
                                     uint32_t Group)                                                        \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfInReset((N), "video: jpe" #N " ", Dev, F, Group); }         \
static VOID vidLogJpe##N##PfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group,      \
                                 ULONG Iova)                                                                \
{ vidLogJpeBodyPfEnd((N), "video: jpe" #N " ", Dev, S, Status, Group, Iova); }                              \
static VOID vidLogJpe##N##PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status,          \
                                 uint32_t Fault)                                                                   \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfHit((N), "video: jpe" #N " ", Dev, S, Status, Fault); }     \
static VOID vidLogJpe##N##PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)                     \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfReport((N), "video: jpe" #N " ", P, Sent); }                \
static const VID_ENG_LOG vidLogJpe##N = {                                                                   \
  .ShadWord = "dir ", .Start = vidLogJpe##N##Start, .SwFail = vidLogJpe##N##SwFail,                         \
  .Switched = vidLogJpe##N##Switched, .Fail = vidLogJpe##N##Fail, .PfHit = vidLogJpe##N##PfHit,             \
  .PfNoJob = vidLogJpe##N##PfNoJob, .PfRange = vidLogVdec0PfRange, .PfScene = vidLogVdec0PfScene,           \
  .PfInReset = vidLogJpe##N##PfInReset, .PfEnd = vidLogJpe##N##PfEnd, .PfReport = vidLogJpe##N##PfReport,   \
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,     \
  .RstWorkKept = vidLogEngRstWorkKept,                                                                      \
};

VID_JPEGE_LOG(0)
VID_JPEGE_LOG(1)
VID_JPEGE_LOG(2)
VID_JPEGE_LOG(3)

// 复位完成一行按 [组][种类] 读页错误计数（IrqJpegeMmuCount 是 [核][种类]）：组 0 的槽位取本核那一行的偏移，按核号排；
//   组 1 的槽位对本核没有意义（每核只有一组，VDPU121、rkjpegd 的同一口径），照共享行文的布局读下一核的计数
#define VID_JPEGE_MMU_COUNT_OFF(N)                                                                        \
  (FIELD_OFFSET(GPU_VIDEO, IrqJpegeMmuCount) +                                                            \
   (ULONG)((N) * sizeof(((GPU_VIDEO *)0)->IrqJpegeMmuCount[0])))

// ---- VEPU121 四核（引擎 7～10）---------------------------------------------------------------------------------------------------
//   VEPU121 的四个编码核各是一个主引擎、各产生一个节点（接在 rkjpegd 节点之后），不是谁的第二引擎：按序上报与分派
//   不用于它（引擎集合只有一个成员的节点走直接上报）。四个引擎的差别只在按核号的表与引擎描述的几项
//   里（窗口、Bank、电源单元、复位入口、故障解码、页错误读数、日志行首），公共函数不按引擎号分支。
//   子单元号 RKG_VID_SUB_UNIT_VEPU121（6）；作业描述两份四核共用（video_jpege_calc.h 的 RkgVidJobJpege /
//   RkgVidJobJpegeNoClr，按本核单元状态的 ClrCache 选——开关 VideoJpegeClrCache 在每核的上电链读一次，机制照
//   VDPU121）；窗口回调与切换页目录用核 n 的寄存器组基址与 Bank（video_jpege_hw.c 按核生成的四份）；单元复位是
//   核 n 的单元复位入口（RkgVidJpegeReset）；屏蔽补写是 RkgVidJpege<n>MaskOn（复位重新打开分页时把
//   一组 INT_MASK 写成 0）。PfMasked、PfWaitEnd 取 TRUE（照厂商：ISR 屏蔽本核 IOMMU 的中断，作业由硬件超时或软件
//   超时收尾之后再复位，与编码核 0 相同）；JudgeAfterStart 取 FALSE（用户段写 0x1B4 时状态位为 0，启动前没有残留位；
//   RkgVidVencJudgeGate 是编码核 0 专用的）。结果环照编码核 0：UserSeqOff 是 RKG_VID_SUB_ENC_PRIV.UserSeq 的偏移
//   （16400，提交私有数据末尾的 8 字节），ResultPut 是四个包装 vidEngJpege0ResultPut～3 各传各的核号——DPC 判定之后
//   读执行作业的核的 0x0D4 与 0x1A0，读数交给 RkgVidJpeResultFill 换算后写进上下文的结果环；RkgVidEngHasResultRing
//   对这四个引擎为真，建单元 6 的上下文时经 RkgVidEncResAttach 挂环。Sys 四核共用同一份
//   （查询一行写单元名 VEPU121）；日志一份代码按核生成（行首 "video: jpe<n> "）；没有 SRAM 行缓冲
const RKG_VID_ENG_DESC RkgVidEngDescJpege0 = {
  .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE0, .Window = RkgVidJpege0Window,
  .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
  .SwitchDir = RkgVidJpege0Switch, .UnitReset = vidEngJpege0UnitReset,
  .MaskOn = RkgVidJpege0MaskOn, .MmuSnap = vidEngJpege0MmuSnap, .RstLine = "video: jpe0 engine reset",
  .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
  .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(0), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: jpe0", .FaultDecode = vidEngJpege0Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = TRUE, .NoWindow = vidEngJpege0NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege0EncSnap,
  .JobSoftReset = NULL, .ResultPut = vidEngJpege0ResultPut,
  .PfStatus = vidEngJpege0PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogJpe0, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 编码核的节点没有 SRAM
};

const RKG_VID_ENG_DESC RkgVidEngDescJpege1 = {
  .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE1, .Window = RkgVidJpege1Window,
  .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
  .SwitchDir = RkgVidJpege1Switch, .UnitReset = vidEngJpege1UnitReset,
  .MaskOn = RkgVidJpege1MaskOn, .MmuSnap = vidEngJpege1MmuSnap, .RstLine = "video: jpe1 engine reset",
  .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
  .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(1), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: jpe1", .FaultDecode = vidEngJpege1Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = TRUE, .NoWindow = vidEngJpege1NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege1EncSnap,
  .JobSoftReset = NULL, .ResultPut = vidEngJpege1ResultPut,
  .PfStatus = vidEngJpege1PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogJpe1, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 编码核的节点没有 SRAM
};

const RKG_VID_ENG_DESC RkgVidEngDescJpege2 = {
  .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE2, .Window = RkgVidJpege2Window,
  .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
  .SwitchDir = RkgVidJpege2Switch, .UnitReset = vidEngJpege2UnitReset,
  .MaskOn = RkgVidJpege2MaskOn, .MmuSnap = vidEngJpege2MmuSnap, .RstLine = "video: jpe2 engine reset",
  .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
  .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(2), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: jpe2", .FaultDecode = vidEngJpege2Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = TRUE, .NoWindow = vidEngJpege2NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege2EncSnap,
  .JobSoftReset = NULL, .ResultPut = vidEngJpege2ResultPut,
  .PfStatus = vidEngJpege2PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogJpe2, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 编码核的节点没有 SRAM
};

const RKG_VID_ENG_DESC RkgVidEngDescJpege3 = {
  .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE3, .Window = RkgVidJpege3Window,
  .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
  .SwitchDir = RkgVidJpege3Switch, .UnitReset = vidEngJpege3UnitReset,
  .MaskOn = RkgVidJpege3MaskOn, .MmuSnap = vidEngJpege3MmuSnap, .RstLine = "video: jpe3 engine reset",
  .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
  .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(3), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: jpe3", .FaultDecode = vidEngJpege3Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = TRUE, .NoWindow = vidEngJpege3NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege3EncSnap,
  .JobSoftReset = NULL, .ResultPut = vidEngJpege3ResultPut,
  .PfStatus = vidEngJpege3PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogJpe3, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 编码核的节点没有 SRAM
};
