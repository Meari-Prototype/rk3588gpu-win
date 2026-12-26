// video_rga3_hw.c：RGA3（二维加速，两个核）的硬件侧——两个单元描述（RkgVidUnitDescRga3_0、_1）、
//   Parameters\VideoRgaCores 的读取与按需探测（单元 8：模式 0、1、2，按 VideoRgaCores 选中的核依次做，核 0 经 VDPU
//   公共段、核 1 是顶层电源域不取公共段）、两核的上电链与下电链（RkgVidRga3LifeUp / RkgVidRga3LifeDown）、单元复位
//   入口（RkgVidRga3Reset）、两路中断的 ISR 分支（RkgVidRga3Isr）与两核引擎（RKG_VID_ENGINE_RGA3_0/_1）的回调
//   （窗口、切换页目录、屏蔽补写与单元复位包装，本文件末尾的引擎描述 RkgVidEngDescRga3_0、_1 引用）。
//   两个描述只有按核的项不同（两项判定、上下电序列、日志里的核名与失效行的主语），由同一个宏出，代码不按核号分支；
//   步骤表、判定与序列名取自 video_rga3_calc.h 的按核号的表。探测体只挂在核 0 的描述上（探测单元 8 指向它）。
//   上电链与下电链由整设备下电的 RkgVidLifeDown 与运行时电源的 ChainUp / ChainDown 调。每个选中的
//   核在探测里的次序：核 0 先取 VDPU 公共段（RkgVidVdpuGet）→ 读快照 → "能否为核 n 上电"（核 1 记下选哪张上电表）→
//   上电表 → 读快照 → 各模式 → 下电表 → 读快照 → 核 0 放公共段（RkgVidVdpuPut）。核 n 的窗口（含 +0xF00 的 IOMMU）
//   只在核 n 的"能否访问"判定通过之后、或核 n 的"在运行"标志为真时（ISR、复位入口）读写；写窗口、门控、复位位与 PMU
//   位之前写一行 D 并落盘。
//   寄存器位与写协议见 docs\video\platform\power-clock\platform.md 的 RGA3 的时钟、RGA3 的复位位两节与 PMU 的第二组，
//   步骤表与判定见同目录 design.md 的 RGA3 一节，复位入口见 docs\video\platform\reset\design.md，中断的两路与两源见
//   docs\video\platform\interrupts\design.md，出参与日志行见 docs\video\platform\diagnostics\reference.md。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescRga3_0、_1。
// 文档：VID-PLAT-PWR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）

// ---- 单元描述 --------------------------------------------------------------------------------------------------------
// 两个核的描述只有按核的项不同：两项判定、上下电序列、日志里的核名与失效行的主语。两份由同一个宏出，代码不按核号
//   分支。探测体只挂在核 0 的描述上
static uint32_t
vidRgaCanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  uint32_t FwOn;

  return RkgVidRga3CanPowerOn(&S->Rga3, 0u, &FwOn, Chk);
}

static uint32_t
vidRga1CanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  uint32_t FwOn;

  // 描述接口没有"选哪张上电表"的出参；核 1 的序列函数在调用时再判一次（同一次持 CtlLock 的读数，结论相同）
  return RkgVidRga3CanPowerOn(&S->Rga3, 1u, &FwOn, Chk);
}

#define VID_RGA3_ACCESS(N)                                                                                \
static uint32_t                                                                                           \
vidRga##N##CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)                                          \
{                                                                                                         \
  return RkgVidRga3CanAccess(&S->Rga3, (N), Chk);                                                         \
}

#define VID_RGA3_SEQ(N)                                                                                   \
static uint32_t                                                                                           \
vidRga##N##SeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)    \
{                                                                                                         \
  RKG_VID_SEQ_CTX  *C = (RKG_VID_SEQ_CTX *)Ctx;                                                           \
  RKG_VID_USNAP     S;                                                                                    \
  RKG_VID_CHK       Chk;                                                                                  \
  uint32_t          FwOn = 0u;                                                                            \
                                                                                                          \
  /* 核 1 的上电表由"能否为核 1 上电"的结果选：断电走完整表，固件留着上电时走固件已上电表。判定已由描述的上电入口 */ \
  /* 在调用本函数之前做过一次（同一次持 CtlLock 的读数，结论相同），这里只取选表的结果 */                    \
  RkgVidUnitSnapRead(C->Dev, RKG_VID_UNIT_RGA3_0 + (N), &S);                                               \
  (VOID)RkgVidRga3CanPowerOn(&S.Rga3, (N), &FwOn, &Chk);                                                   \
  return RkgVidRga3SeqPowerOn((N), FwOn, Cb, Ctx, Fail, Roll);                                             \
}                                                                                                         \
static uint32_t                                                                                           \
vidRga##N##SeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)                          \
{                                                                                                         \
  return RkgVidRga3SeqPowerOff((N), Cb, Ctx, Fail);                                                       \
}

VID_RGA3_ACCESS(0)
VID_RGA3_ACCESS(1)
VID_RGA3_SEQ(0)
VID_RGA3_SEQ(1)

static BOOLEAN vidRgaProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In,
                                const RKG_VID_USNAP *Vdec0On, rkgpu_esc_video_probe_out *Out);
static BOOLEAN vidRga0ChainUp (PGPU_DEVICE Dev);
static BOOLEAN vidRga1ChainUp (PGPU_DEVICE Dev);
static BOOLEAN vidRga0ChainDown (PGPU_DEVICE Dev);
static BOOLEAN vidRga1ChainDown (PGPU_DEVICE Dev);

// 两核的中断分支：描述的 Isr 槽不带核号，按核各一个一行的适配函数转调 RkgVidRga3Isr（中断索引 24、25）。video_hw.c
//   的 RkgVidIsrAll 按 RkgVidIsrOrder 经两核的描述各调一次
#define VID_RGA3_ISR(N)                                                                                   \
static BOOLEAN                                                                                            \
vidRga##N##Isr (PGPU_DEVICE Dev)                                                                          \
{                                                                                                         \
  return RkgVidRga3Isr(Dev, (N));                                                                         \
}

VID_RGA3_ISR(0)
VID_RGA3_ISR(1)

// 两个描述：开关名两个核共用 Parameters\VideoRga 与 Parameters\VideoRgaCores（读法与写回在 video_hw.c 的
//   vidUnitSwitchRead，核掩码由本文件的 RkgVidRgaCoresRead 读）。视频开关由核 0 的描述读一次，核 1 的描述的同名字段
//   留作日志里的对象名。ChainUp / ChainDown 是本核的上电链与下电链（不含开关读取，运行时电源按组件直接调用）。
//   Isr 按核各一个（上面的适配函数），Dpc 两核都为 NULL（待处理位只由 vdec.c 的 RkgVidJobDpc 末尾的 vidRga3JobDpc
//   取走）。整族一份的两个槽只填核 0 的描述（宏参数 DOWN、CORES，核 1 传 NULL，与 BODY 同一约定）：
//   RkgVidRga3LifeDown 一起关两核（RkgVidLifeDown 按 RkgVidDownOrder 经核 0 的描述调），RkgVidRgaCoresRead 由
//   RkgVidSwitchesRead 经核 0 的描述读一次
#define VID_RGA3_DESC(NAME, N, TAG, BROKEN, SWUNIT, BODY, DOWN, CORES)                                    \
const RKG_VID_UNIT_DESC NAME = {                                                                          \
  .Ix = RKG_VID_UNIT_RGA3_##N, .Tag = TAG, .Broken = BROKEN,                                               \
  .SeqUp = "rga" #N "-power-on", .SeqDown = "rga" #N "-power-off", .SeqRoll = "rga" #N "-rollback",        \
  .ChkPowerOn = "rga" #N " power-on", .ChkAccess = "rga" #N " access",                                     \
  .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },                                                            \
  .Names = RkgVidRga3SeqNames, .NameCount = RKG_VID_RGA3_SEQ_NAMES,                                        \
  .SnapRegs = RkgVidRga3SnapRegs, .SnapCount = RKG_VID_RGA3_SNAP_REGS,                                     \
  .CanPowerOn = (N == 0 ? vidRgaCanPowerOn : vidRga1CanPowerOn),                                           \
  .CanAccess = vidRga##N##CanAccess,                                                                       \
  .SeqPowerOn = vidRga##N##SeqUp, .SeqPowerOff = vidRga##N##SeqDown,                                       \
  .ChainUp = vidRga##N##ChainUp, .ChainDown = vidRga##N##ChainDown,                                        \
  .Isr = vidRga##N##Isr, .Dpc = NULL, .LifeDown = DOWN, .ReadCores = CORES,                                \
  /* 缺省开：值不存在时按 1 处理，节点照报、第一次用到时上电（两核共用一个开关） */                 \
  .SwName = L"VideoRga", .SwNameA = "VideoRga", .SwUnit = SWUNIT,                                         \
  .SwOnWhen = "when the node is first used (a video context or the first submission)",                    \
  .SwDefaultOn = 1u,                                                                                      \
  .ProbeVersion = RKGPU_VIDEO_PROBE_VERSION_RGA3, .ProbeVdec0 = FALSE,                                     \
  .ProbeRefMode = RKG_VID_PROBE_REF_MODE, .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_RGA3,                   \
  .ProbeHaveWin = NULL,                                                                                    \
  .ProbeBody = BODY,                                                                                       \
  .ProbeAfter = NULL,                                                                                      \
};


VID_RGA3_DESC(RkgVidUnitDescRga3_0, 0, "rga0 ", "the core is marked broken", "the rga3 core 0", vidRgaProbeBody,
              RkgVidRga3LifeDown, RkgVidRgaCoresRead)
VID_RGA3_DESC(RkgVidUnitDescRga3_1, 1, "rga1 ", "the core is marked broken", "the rga3 core 1", NULL, NULL, NULL)

// ---- Parameters\VideoRgaCores ----------------------------------------------------------------------------------------
// 两位掩码：0x3 缺省（两个核）；只取低两位；低两位为 0 时按 0x3 并写一行 W。换算纯函数是 video_calc.h 的
//   RkgVidRgaCoresPlan，探测与上电链读同一份结果。同一原因只在第一次写行、取值变化时重写一行
ULONG
RkgVidRgaCoresRead (PGPU_DEVICE Dev)
{
  HANDLE         Key = NULL;
  ULONG          Value = 0;
  NTSTATUS       St;
  uint32_t       Mask;
  uint32_t       Warn = 0u;
  uint32_t       Present;

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (Key != NULL) {
    St = GpuRegQueryULong(Key, L"VideoRgaCores", &Value);
    ZwClose(Key);
  }
  // 键或值不存在按缺省 0x3；读到别的失败按"值存在但读不出来"，按缺省处理并写一行 W（同一原因只写第一次）
  Present = NT_SUCCESS(St) ? 1u : 0u;
  if (!NT_SUCCESS(St) && St != STATUS_OBJECT_NAME_NOT_FOUND) {
    if ((Dev->Vid->RgaCoresShown & RKG_VID_RGA_CORES_W_READ) == 0u) {
      Dev->Vid->RgaCoresShown |= RKG_VID_RGA_CORES_W_READ;
      GpuLog('W', "video: rga cores: Parameters\\VideoRgaCores is not a readable REG_DWORD (0x%08x); using 0x%x",
             St, RKG_VID_RGA_CORES_ALL);
    }
    Present = 0u;
  }
  Mask = RkgVidRgaCoresPlan(Present, (uint32_t)Value, &Warn);
  Dev->Vid->RgaCores = Mask;
  if ((Warn & RKG_VID_RGA_CORES_W_ZERO) != 0u &&
      ((Dev->Vid->RgaCoresShown & RKG_VID_RGA_CORES_W_ZERO) == 0u || Dev->Vid->RgaCoresValue != Value)) {
    Dev->Vid->RgaCoresShown |= RKG_VID_RGA_CORES_W_ZERO;
    GpuLog('W', "video: rga cores: Parameters\\VideoRgaCores 0x%08lx selects no core; using 0x%x (both cores)", Value,
           Mask);
  }
  Dev->Vid->RgaCoresValue = Value;
  return (ULONG)Mask;
}

// ---- 探测单元 8（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）---------------------------------------------------------
// 单元 8 的探测由 video_hw.c 的 RkgVidProbe 按核 0 的描述分发（ProbeVdec0 为 FALSE：不执行 vdec0 的上电表，核 0 的
//   公共段由本文件在核 0 之前取、之后放）。公共段做入口校验、开始行与上电前的 vdec0 快照；本文件做其余的一切：选核、
//   取放公共段、每核的上下电与读数。窗口写的 D 行由写回调做（行首是上下文的序列名）；门控与复位位的写经
//   RkgVidSeqCbCru 的写前通知写 D 行并落盘

// 核的窗口指针与"已映射"标志在 GPU_VIDEO 里的位置（按核号的表，下标即核号，与 RkgVidRga3Core 的下标一致）。纯逻辑的
//   按核号表（video_rga3_calc.h）不依赖 GPU_VIDEO，窗口的两列以成员偏移放在这里；下面的函数按核号取一行，不按核号分支
typedef struct _VID_RGA3_WINFIELD {
  ULONG_PTR Win;      // Rga30 / Rga31 在 GPU_VIDEO 里的偏移
  ULONG_PTR Have;     // HaveRga30 / HaveRga31 的偏移
  ULONG_PTR Phys;     // Rga30Phys / Rga31Phys 的偏移（日志写资源表给的基址）
} VID_RGA3_WINFIELD;

static const VID_RGA3_WINFIELD vidRgaWinField[RKG_VID_RGA3_CORES] = {
  { FIELD_OFFSET(GPU_VIDEO, Rga30), FIELD_OFFSET(GPU_VIDEO, HaveRga30), FIELD_OFFSET(GPU_VIDEO, Rga30Phys) },
  { FIELD_OFFSET(GPU_VIDEO, Rga31), FIELD_OFFSET(GPU_VIDEO, HaveRga31), FIELD_OFFSET(GPU_VIDEO, Rga31Phys) },
};

// 核的窗口指针（只在"能否访问核 n"通过之后使用）
static volatile UCHAR *
vidRgaWin (PGPU_DEVICE Dev, uint32_t Core)
{
  return *(volatile UCHAR **)((PUCHAR)Dev->Vid + vidRgaWinField[Core].Win);
}

// 本核窗口与资源表是否为它映射了窗口（模式 1、2 要读写窗口）
static BOOLEAN
vidRgaHaveWin (PGPU_DEVICE Dev, uint32_t Core)
{
  BOOLEAN Have = *(BOOLEAN *)((PUCHAR)Dev->Vid + vidRgaWinField[Core].Have);

  return (Have != FALSE && vidRgaWin(Dev, Core) != NULL) ? TRUE : FALSE;
}

// 资源表给的本核窗口基址（日志写它，与 vidRgaWin 同一张按核号的表）
static ULONG64
vidRgaPhys (PGPU_DEVICE Dev, uint32_t Core)
{
  return ((PHYSICAL_ADDRESS *)((PUCHAR)Dev->Vid + vidRgaWinField[Core].Phys))->QuadPart;
}

// 读本核一组 IOMMU（+0xF00，组 0）的四个寄存器：DTE_ADDR、STATUS、INT_MASK、AUTO_GATING。调用前提："能否访问
//   核 n"判定已通过。只读
static VOID
vidRgaMmuRead (PGPU_DEVICE Dev, uint32_t Core, uint32_t *Dte, uint32_t *Status, uint32_t *IntMask, uint32_t *Gating)
{
  volatile UCHAR *Win = vidRgaWin(Dev, Core);
  uint32_t        Base = RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u;

  *Dte = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
  *Status = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  *IntMask = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  *Gating = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_AUTO_GATING));
}

// 强制复位并打开本核的一组分页（指向 Dte 的空页目录），并把强制复位四步里的长轮询读次数放进 *Polls。执行器在成功
//   时也把轮询点的读数次数填进 RkgVidSeqFail.Polls，但 RkgVidMmuOnRunBank 把整张表一次跑完之后这个数被后面步骤的 0
//   覆盖，拿不到；因此把强制复位四步用执行器逐步执行（不改执行器），在第 13 步之后取它的 Polls，其余步骤仍一次跑完。
//   返回 RKG_VID_MMU_OK / _FAILED（一组时没有已打开的组要回退，不返回 _ROLLED/_BROKEN）
static uint32_t
vidRgaMmuOn (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, uint32_t Dte, RKG_VID_MMU_RUN *Run, uint32_t *Polls)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_STEP T[RKG_VID_MMU_ON_STEPS_MAX];
  uint32_t         Rec[RKG_VID_MMU_REC_COUNT + 1u];
  uint32_t         Count;
  uint32_t         I;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_RGA3_0 + Core, Seq, 0u);
  Count = RkgVidMmuOnTable(RkgVidRga3Core[Core].Bank, RKG_VID_RGA3_MMU_GROUP, Dte, T);
  Rec[0] = 0u;
  Rec[RKG_VID_MMU_REC_NOPAGING] = 0u;
  Rec[RKG_VID_MMU_REC_NOFAULT] = 0u;
  *Polls = 0u;
  for (I = 0u; I < RKG_VID_MMU_FR_STEPS; I++) {
    if (RkgVidSeqRun(&T[I], 1u, &RkgVidSeqCbCru, &Ctx, Rec, &Run->Seq) == 0u) {
      Run->Group = RKG_VID_RGA3_MMU_GROUP;
      return RKG_VID_MMU_FAILED;
    }
    if (T[I].No == RKG_VID_MMU_FR_NO_DONE) {
      *Polls = Run->Seq.Polls;                     // 第 13 步：长轮询读 DTE_ADDR 的次数
    }
  }
  if (RkgVidSeqRun(&T[RKG_VID_MMU_FR_STEPS], Count - RKG_VID_MMU_FR_STEPS, &RkgVidSeqCbCru, &Ctx, Rec,
                   &Run->Seq) == 0u) {
    Run->Group = RKG_VID_RGA3_MMU_GROUP;
    return RKG_VID_MMU_FAILED;
  }
  Run->Group = RKG_VID_RGA3_MMU_GROUP;
  return RKG_VID_MMU_OK;
}

// 关闭本核的一组分页（模式 2 的收尾）。返回 1 = 关掉了，0 = 失败（分页状态不明）
static uint32_t
vidRgaMmuOff (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_RGA3_0 + Core, Seq, 0u);
  return RkgVidMmuOffRunBank(&RkgVidSeqCbCru, &Ctx, RkgVidRga3Core[Core].Bank, Run);
}

// 已打开分页的一组先关闭（上电链与复位入口共用）：按一组 STATUS 的分页位判，没开时一笔都不写。返回 1 = 没有要关的
//   或已关掉，0 = 关不掉（分页状态不明）
static uint32_t
vidRgaMmuCloseIfOpen (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, RKG_VID_MMU_RUN *Run)
{
  volatile UCHAR *Win = vidRgaWin(Dev, Core);

  if ((READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u +
                                               RKG_VID_MMU_STATUS)) & RKG_VID_MMU_ST_PAGING) == 0u) {
    return 1u;                         // 这一组没有打开分页：没有要关的
  }
  RtlZeroMemory(Run, sizeof(*Run));
  return (vidRgaMmuOff(Dev, Core, Seq, Run) == RKG_VID_MMU_OK) ? 1u : 0u;
}

// 上下电序列的上下文序列名（探测里与链上的名字区分，日志看得出是这一次探测）
static PCSTR const vidRgaProbeUpSeq[RKG_VID_RGA3_CORES] = { "rga0-probe-up", "rga1-probe-up" };
static PCSTR const vidRgaProbeDownSeq[RKG_VID_RGA3_CORES] = { "rga0-probe-down", "rga1-probe-down" };
static PCSTR const vidRgaProbeRstSeq[RKG_VID_RGA3_CORES] = { "rga0-probe-reset", "rga1-probe-reset" };
static PCSTR const vidRgaProbeMmuOnSeq[RKG_VID_RGA3_CORES] = { "rga0-probe-iommu-on", "rga1-probe-iommu-on" };
static PCSTR const vidRgaProbeMmuOffSeq[RKG_VID_RGA3_CORES] = { "rga0-probe-iommu-off", "rga1-probe-iommu-off" };

// 上电与下电前后的三组六项 CRU 快照抄进出参（段首五项之外的核 0 与核 1 各自的寄存器都带上）
static VOID
vidRgaFillCru (const RKG_VID_RGA3_SNAP *S, uint32_t *Dst)
{
  Dst[0] = S->Sel100;
  Dst[1] = S->Sel174;
  Dst[2] = S->Gate45;
  Dst[3] = S->Gate76;
  Dst[4] = S->Rst45;
  Dst[5] = S->Rst76;
}

// 一个核的上电：判定、上电表与失败回退与 RkgVidUnitPowerOn 相同，回调换成 RkgVidSeqCbCru——门控与复位位的每一笔
//   写之前写一行 D 并落盘。FwOn 出参是判定选中的上电表（核 1）。返回 STATUS_SUCCESS / STATUS_DEVICE_NOT_READY /
//   STATUS_INVALID_DEVICE_STATE / STATUS_IO_DEVICE_ERROR
static NTSTATUS
vidRgaProbePowerOn (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, uint32_t *FwOn, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  ULONG                    Ix = RKG_VID_UNIT_RGA3_0 + Core;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[Ix];
  RKG_VID_USNAP            Snap;
  RKG_VID_CHK              Chk;
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         FailUp;
  RKG_VID_SEQ_FAIL         FailRoll;
  uint32_t                 Res;

  *FwOn = 0u;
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
  if (RkgVidRga3CanPowerOn(&Snap.Rga3, Core, FwOn, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, Ix, U->ChkPowerOn, &Chk);
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidPersistForSeq(Dev);
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, Seq, 0u);
  Ctx.Up = 1u;
  RtlZeroMemory(&FailUp, sizeof(FailUp));
  RtlZeroMemory(&FailRoll, sizeof(FailRoll));
  Res = RkgVidRga3SeqPowerOn(Core, *FwOn, &RkgVidSeqCbCru, &Ctx, &FailUp, &FailRoll);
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

// 一个核的下电（探测用）：不按"失效"拒绝。探测入口已经拒绝选中核里有失效的请求，探测中一个核只在某一步失败之后
//   才标为失效，而这时它的下电表仍要执行——失效只决定它以后能否再上电
static NTSTATUS
vidRgaProbePowerOff (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, RKG_VID_SEQ_FAIL *Fail)
{
  ULONG                    Ix = RKG_VID_UNIT_RGA3_0 + Core;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[Ix];
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         FailDown;

  RtlZeroMemory(Fail, sizeof(*Fail));
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    S->NoMapRefused++;
    if (S->NoMapRefused == 1u) {
      GpuLog('W', "video: %spower-off refused: PMU %p or CRU %p is not mapped", U->Tag, Dev->Pmu, Dev->Cru);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  GpuLogPersist();
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, Seq, 0u);
  RtlZeroMemory(&FailDown, sizeof(FailDown));
  if (RkgVidRga3SeqPowerOff(Core, &RkgVidSeqCbCru, &Ctx, &FailDown) == RKG_VID_SEQ_DONE) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFail(U->SeqDown, &FailDown);
  *Fail = FailDown;
  GpuLog('E', "video: %spower-off failed; %s until the device restarts", U->Tag, U->Broken);
  RkgVidUnitBroken(Dev, Ix);
  return STATUS_IO_DEVICE_ERROR;
}

// 一个核的失败进出参：填总的失败阶段与这一核的阶段、步号（出参 RGA3 段也记一份，两个核各有自己的失败点）
static VOID
vidRgaFillFail (rkgpu_esc_video_probe_out *Out, uint32_t Core, uint32_t Stage, const RKG_VID_SEQ_FAIL *F)
{
  Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
  RkgVidProbeFillFail(Out, Stage, F);
  Out->Rga[Core].FailStage = Stage;
  Out->Rga[Core].FailStep = F->Step;
}

static VOID
vidRgaFillChk (rkgpu_esc_video_probe_out *Out, uint32_t Core, uint32_t Stage, const RKG_VID_CHK *Chk, NTSTATUS St)
{
  Out->Result = (uint32_t)St;
  RkgVidProbeFillChk(Out, Stage, Chk);
  Out->Rga[Core].FailStage = Stage;
  Out->Rga[Core].FailStep = Chk->Item;
}

// 读本核窗口的六个寄存器（模式 1）：SYS_CTRL、VERSION_NUM、INT_RAW、RO_SRST、STATUS0、CMD_STATE。调用前提："能否
//   访问核 n"判定已通过、写行并落盘
static VOID
vidRgaReadWin (PGPU_DEVICE Dev, uint32_t Core, rkgpu_esc_video_probe_rga3 *Dst)
{
  volatile UCHAR *Win = vidRgaWin(Dev, Core);

  Dst->SysCtrl = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_SYS_CTRL));
  Dst->Version = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_VERSION));
  Dst->IntRaw = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_INT_RAW));
  Dst->RoSrst = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_RO_SRST));
  Dst->Status0 = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_STATUS0));
  Dst->CmdState = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_CMD_STATE));
}

// 一个核的探测（三种模式共用）：取公共段（仅核 0）、判定、上电、各模式、下电、放引用。任一步失败填出参并就地收尾
//   本核，返回 FALSE；调用者停止处理后面的核。成功返回 TRUE
static BOOLEAN
vidRgaProbeCore (PGPU_DEVICE Dev, uint32_t Core, ULONG Mode, rkgpu_esc_video_probe_out *Out)
{
  ULONG                    Ix = RKG_VID_UNIT_RGA3_0 + Core;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  const RKG_VID_RGA3_CORE  *C = &RkgVidRga3Core[Core];
  RKG_VID_USNAP            V;
  RKG_VID_CHK              Chk;
  RKG_VID_SEQ_FAIL         Fail;
  RKG_VID_SEQ_FAIL         Roll;
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_MMU_RUN          MmuRun;
  uint32_t                 FwOn = 0u;
  uint32_t                 Dte = 0u;
  uint32_t                 Polls = 0u;
  uint32_t                 Ver = 0u;
  uint32_t                 Res;
  NTSTATUS                 St;
  BOOLEAN                  VdpuHeld = FALSE;
  BOOLEAN                  PowOn = FALSE;
  BOOLEAN                  Paging = FALSE;      // 1 = 本核的一组分页已由本探测打开
  BOOLEAN                  Failed = FALSE;       // 1 = 已经填过失败（后面的失败行不再覆盖出参）

  Out->Rga[Core].Path = 0xFFu;
  // 经不经 PD_VDPU 公共段按按核号表（核 0 的 PD_RGA30 在 PD_VDPU 下，核 1 是顶层域）：先取公共段，下电时最后放
  if (C->Common != 0u) {
    GpuLogPersist();
    Res = RkgVidVdpuGet(Dev, Ix, &Fail, &Roll);
    if (Res != RKG_VID_SEQ_DONE) {
      if (Roll.Step != 0u) {
        Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
        RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_RGA3_VDPU_ROLLBACK, &Roll);
      } else if (Fail.Step != 0u) {
        Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
        RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_RGA3_VDPU_UP, &Fail);
      } else {
        RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &V);
        (VOID)RkgVidVdpuCanPowerOn(&V.Vdec0, &Chk);
        RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_RGA3_VDPU_PWRCHK, &Chk);
        Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
      }
      Out->Rga[Core].FailStage = Out->FailStage;
      Out->Rga[Core].FailStep = Out->FailStep;
      return FALSE;                            // 公共段没有取到：没有要收回的
    }
    VdpuHeld = TRUE;
  }
  // 上电表之前的快照（核 0 是公共段之后；核 1 直接）
  RkgVidUnitSnapRead(Dev, Ix, &V);
  vidRgaFillCru(&V.Rga3, Out->Rga[Core].CruPre);
  // "能否为核 n 上电"；核 1 的结果同时给出选哪张上电表
  if (RkgVidRga3CanPowerOn(&V.Rga3, Core, &FwOn, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, Ix, U->ChkPowerOn, &Chk);
    vidRgaFillChk(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_PWRCHK, &Chk, STATUS_DEVICE_NOT_READY);
    Failed = TRUE;
    goto Down;
  }
  // 上电表（核 1 按 FwOn 选完整表或固件已上电表）
  St = vidRgaProbePowerOn(Dev, Core, vidRgaProbeUpSeq[Core], &FwOn, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    if (Roll.Step != 0u) {
      vidRgaFillFail(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_ROLLBACK, &Roll);
    } else if (St == STATUS_DEVICE_NOT_READY) {
      RkgVidUnitSnapRead(Dev, Ix, &V);
      (VOID)RkgVidRga3CanPowerOn(&V.Rga3, Core, &FwOn, &Chk);
      vidRgaFillChk(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_PWRCHK, &Chk, STATUS_DEVICE_NOT_READY);
    } else {
      vidRgaFillFail(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_UP, &Fail);
    }
    Failed = TRUE;                             // 入口已回退到断电
    goto Down;
  }
  Out->Rga[Core].Path = FwOn;                  // 0 = 完整、1 = 固件已上电
  PowOn = TRUE;
  RkgVidUnitSnapRead(Dev, Ix, &V);
  vidRgaFillCru(&V.Rga3, Out->Rga[Core].CruUp);
  if (Mode == RKG_VID_PROBE_MODE_OFF) {
    goto Down;                                 // 模式 0：不访问窗口
  }
  // 重读快照做"能否访问核 n"；不通过时不读也不写窗口
  if (!RkgVidUnitAccessOk(Dev, Ix, NULL, &V, &Chk)) {
    vidRgaFillChk(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_ACCCHK, &Chk, STATUS_DEVICE_NOT_READY);
    Failed = TRUE;
    goto Down;
  }
  if (Mode == RKG_VID_PROBE_MODE_READ) {
    GpuLog('D', "video: %sprobe: reading window", U->Tag);
    GpuLogPersist();
    vidRgaReadWin(Dev, Core, &Out->Rga[Core]);
    vidRgaMmuRead(Dev, Core, &Out->Rga[Core].MmuPreDte, &Out->Rga[Core].MmuPreStatus,
                  &Out->Rga[Core].MmuPreIntMask, &Out->Rga[Core].MmuPreAutoGating);
    goto Down;                                 // 全程不写窗口
  }
  // 模式 2：通路核对（读 VERSION_NUM 一次，[31:20] 不是 0x300 时拒绝），随后强制复位并打开一组分页
  GpuLogPersist();
  Ver = READ_REGISTER_ULONG((volatile ULONG *)(vidRgaWin(Dev, Core) + RKG_VID_RGA3_VERSION));
  Out->Rga[Core].Version = Ver;
  if (RkgVidRga3IdOk(Ver) == 0u) {
    GpuLog('W', "video: %sprobe: version 0x%08x is not a 3.0 device (0x%08x masked); the window path check is refused",
           U->Tag, Ver, RKG_VID_RGA3_ID_MASK);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_RGA3_PATH;
    Out->FailStep = 0u;
    Out->FailOffset = RKG_VID_RGA3_VERSION;
    Out->FailExpect = RKG_VID_RGA3_ID_VAL;
    Out->FailValue = Ver;
    Out->Rga[Core].FailStage = RKGPU_VID_PROBE_STAGE_RGA3_PATH;
    Out->Rga[Core].FailStep = 0u;
    Failed = TRUE;
    goto Down;
  }
  GpuLog('I', "video: %sprobe mode 2: access guard and path check passed (version 0x%08x); force reset and open one "
         "iommu group", U->Tag, Ver);
  GpuLogPersist();
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    Out->Result = (uint32_t)St;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_RGA3_MMU;
    Out->FailStep = 0u;
    Out->Rga[Core].FailStage = RKGPU_VID_PROBE_STAGE_RGA3_MMU;
    Out->Rga[Core].FailStep = 0u;
    Failed = TRUE;
    goto Down;
  }
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidRgaMmuOn(Dev, Core, vidRgaProbeMmuOnSeq[Core], Dte, &MmuRun, &Polls) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup("rga3-iommu-on", MmuRun.Group, &MmuRun.Seq);
    vidRgaFillFail(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_MMU, &MmuRun.Seq);
    // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开：补关一次（分页没开时关闭表不发命令）
    if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
      RtlZeroMemory(&MmuRun, sizeof(MmuRun));
      if (vidRgaMmuOff(Dev, Core, vidRgaProbeMmuOffSeq[Core], &MmuRun) != RKG_VID_MMU_OK) {
        RkgVidSeqLogFailGroup("rga3-iommu-off", MmuRun.Group, &MmuRun.Seq);
        GpuLog('E', "video: %sprobe mode 2: closing the iommu group failed; the rga3 core %lu is marked broken until "
               "the device restarts and is still turned off", U->Tag, (ULONG)Core);
        RkgVidUnitBroken(Dev, Ix);
      }
    }
    Failed = TRUE;
    goto Down;
  }
  Paging = TRUE;
  Out->Rga[Core].ForceResetPolls = Polls;
  vidRgaMmuRead(Dev, Core, &Out->Rga[Core].MmuOnDte, &Out->Rga[Core].MmuOnStatus,
                &Out->Rga[Core].MmuOnIntMask, &Out->Rga[Core].MmuOnAutoGating);
  Out->Rga[Core].DtePreRst = READ_REGISTER_ULONG((volatile ULONG *)(vidRgaWin(Dev, Core) + RKG_VID_RGA3_MMU_BASE +
                                                                 RKG_VID_RGA3_MMU_GROUP * 0x40u +
                                                                 RKG_VID_MMU_DTE_ADDR));
  // CRU 复位表逐笔做（每笔 CRU 写之前写一行 D），前后的 DTE_ADDR 与复位之后的 STATUS、VERSION_NUM 夹在中间
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaProbeRstSeq[Core], 0u);
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidRga3SeqCruReset(Core, &RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail(vidRgaProbeRstSeq[Core], &Fail);
    vidRgaFillFail(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_MMU, &Fail);
    Failed = TRUE;
    goto Down;
  }
  Out->Rga[Core].DtePostRst = READ_REGISTER_ULONG((volatile ULONG *)(vidRgaWin(Dev, Core) + RKG_VID_RGA3_MMU_BASE +
                                                                  RKG_VID_RGA3_MMU_GROUP * 0x40u +
                                                                  RKG_VID_MMU_DTE_ADDR));
  Out->Rga[Core].StatusPostRst = READ_REGISTER_ULONG((volatile ULONG *)(vidRgaWin(Dev, Core) + RKG_VID_RGA3_MMU_BASE +
                                                                     RKG_VID_RGA3_MMU_GROUP * 0x40u +
                                                                     RKG_VID_MMU_STATUS));
  Out->Rga[Core].VerPostRst = READ_REGISTER_ULONG((volatile ULONG *)(vidRgaWin(Dev, Core) + RKG_VID_RGA3_VERSION));
  GpuLog('I', "video: %sprobe mode 2 readings: force reset done after %lu dte polls; before the cru reset dte 0x%08x "
         "status 0x%08x, after it dte 0x%08x status 0x%08x version 0x%08x", U->Tag, (ULONG)Polls,
         Out->Rga[Core].DtePreRst, Out->Rga[Core].MmuOnStatus, Out->Rga[Core].DtePostRst,
         Out->Rga[Core].StatusPostRst, Out->Rga[Core].VerPostRst);
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  if (vidRgaMmuOff(Dev, Core, vidRgaProbeMmuOffSeq[Core], &MmuRun) != RKG_VID_MMU_OK) {
    // 关闭分页失败：本核标为失效（以后不再上电），仍执行它的下电表并放公共段
    RkgVidSeqLogFailGroup("rga3-iommu-off", MmuRun.Group, &MmuRun.Seq);
    GpuLog('E', "video: %spaging close failed; the rga3 core %lu is marked broken until the device restarts and is "
           "still turned off", U->Tag, (ULONG)Core);
    RkgVidUnitBroken(Dev, Ix);
    vidRgaFillFail(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_MMU, &MmuRun.Seq);
    Failed = TRUE;
    goto Down;
  }
  Paging = FALSE;

Down:
  // 下电表（模式 2 分页仍打开时先关分页：上面的失败分支已经补关或标失效，正常路径已关闭）。失败时写行并标失效，
  //   仍接着放公共段：PD_VDPU 不能因此留在上电状态
  if (Paging != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    if (vidRgaMmuOff(Dev, Core, vidRgaProbeMmuOffSeq[Core], &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup("rga3-iommu-off", MmuRun.Group, &MmuRun.Seq);
      GpuLog('E', "video: %spaging close failed; the rga3 core %lu is marked broken until the device restarts",
             U->Tag, (ULONG)Core);
      RkgVidUnitBroken(Dev, Ix);
      if (!Failed) {
        vidRgaFillFail(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_MMU, &MmuRun.Seq);
        Failed = TRUE;
      }
    }
  }
  if (PowOn != FALSE) {
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (vidRgaProbePowerOff(Dev, Core, vidRgaProbeDownSeq[Core], &Fail) != STATUS_SUCCESS) {
      if (!Failed) {
        vidRgaFillFail(Out, Core, RKGPU_VID_PROBE_STAGE_RGA3_DOWN, &Fail);
        Failed = TRUE;
      }
    }
    RkgVidUnitSnapRead(Dev, Ix, &V);
    vidRgaFillCru(&V.Rga3, Out->Rga[Core].CruDown);
  }
  if (VdpuHeld != FALSE) {
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (RkgVidVdpuPut(Dev, Ix, &Fail) != RKG_VID_SEQ_DONE) {
      GpuLog('E', "video: %sprobe: releasing the common segment failed; PD_VDPU may stay powered until the device "
             "restarts", U->Tag);
      if (!Failed) {
        Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
        RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_RGA3_VDPU_DOWN, &Fail);
        Out->Rga[Core].FailStage = RKGPU_VID_PROBE_STAGE_RGA3_VDPU_DOWN;
        Out->Rga[Core].FailStep = Fail.Step;
        Failed = TRUE;
      }
    }
  }
  return (Failed == FALSE) ? TRUE : FALSE;
}

// 单元 8 的探测体（ProbeVdec0 为 FALSE：入口判定、选核、取放公共段、上电与下电都在这里）。选中的核依次做，第一个
//   失败就停下；每个核在自己的流程结束时都已经下电并放掉公共段。未选中的核一笔寄存器都不碰。返回 TRUE = 三个模式
//   都完成（公共段的调用者不看返回值）
static BOOLEAN
vidRgaProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                 rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP V;
  uint32_t      Mask;
  uint32_t      Core;

  UNREFERENCED_PARAMETER(Vdec0On);
  // 选核：每次探测读一次 Parameters\VideoRgaCores（换算与原因行见 RkgVidRgaCoresRead）。换算保证掩码非 0：
  //   RkgVidRgaCoresPlan 在低两位为 0 时按 0x3 处理并写一行 W，因此这里没有"选不到核"的拒绝分支
  Mask = RkgVidRgaCoresRead(Dev);
  Out->RgaCoreMask = Mask;
  // 上电前的快照：PMU 或 CRU 没有映射时判定与 CRU 读数都无从做起，不执行任何阶段
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_RGA3_0, &V);
  if (V.Rga3.Valid == 0u) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOPMU_RGA3, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    Out->FailStage = RKGPU_VID_PROBE_STAGE_RGA3_PWRCHK;
    Out->FailStep = 1u;
    return FALSE;
  }
  // 模式 1 与 2 要读写选中核的窗口与 IOMMU：没有映射时不为一次必然失败的读写上电
  if (In->mode != RKG_VID_PROBE_MODE_OFF) {
    for (Core = 0u; Core < RKG_VID_RGA3_CORES; Core++) {
      if ((Mask & (1u << Core)) == 0u) {
        continue;
      }
      if (!vidRgaHaveWin(Dev, Core)) {
        RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_NOWIN_RGA3, (ULONG)In->unit, (ULONG)In->mode);
        Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
        return FALSE;
      }
    }
  }
  // 选中的核里有一个失效时按状态拒绝，不执行任何阶段
  for (Core = 0u; Core < RKG_VID_RGA3_CORES; Core++) {
    if ((Mask & (1u << Core)) != 0u && Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + Core].State == RKG_VID_ST_BROKEN) {
      RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BROKEN_RGA3, (ULONG)In->unit, (ULONG)In->mode);
      Out->Result = (uint32_t)STATUS_INVALID_DEVICE_STATE;
      return FALSE;
    }
  }
  // 任一视频单元或两核之一在运行时三种模式都按"设备忙"拒绝（共十一个在运行；与 RkgVidProbeRefuseLog 的 BUSY_RGA3
  //   行取同一组值）
  if (RkgVidIsRunning(Dev) || Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_VDEC1].Running || Dev->Vid->Unit[RKG_VID_UNIT_VDPU121].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGD].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGE0].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGE1].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_JPEGE2].Running || Dev->Vid->Unit[RKG_VID_UNIT_JPEGE3].Running ||
      Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0].Running || Dev->Vid->Unit[RKG_VID_UNIT_RGA3_1].Running) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_RGA3, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
    return FALSE;
  }
  // 每个选中的核依次做：核 0 先（公共段由它取、由它放）
  for (Core = 0u; Core < RKG_VID_RGA3_CORES; Core++) {
    if ((Mask & (1u << Core)) == 0u) {
      continue;
    }
    if (!vidRgaProbeCore(Dev, Core, (ULONG)In->mode, Out)) {
      return FALSE;
    }
  }
  return TRUE;
}

// ---- 上电链与下电链（VID-PLAT-PWR-EN 的 RGA3 部分；调用点是整设备下电的 RkgVidLifeDown 与运行时
//      电源按单元调用描述里的 ChainUp / ChainDown）-------------------------------------------------------------
// 上电链在该 RGA3 核按需上电时执行，VideoRga 选中的核按核 0、核 1 依次；
//   下电链由 ChainDown 与整设备下电的 RkgVidLifeDown 调，核 1、核 0（上电的反序）。两处都在 PASSIVE_LEVEL、持 CtlLock。
//   一个核失败只关本核：
//   核 0 的 PD_RGA30 在 PD_VDPU 下，公共段按单元的位引用计数；核 1 的 PD_RGA31 是顶层域。另一核与别的单元不受影响，
//   设备启动与返回 D0 不因此失败。
// 上电链的次序（docs\video\platform\power-clock\design.md 的 RGA3 一节）：核 0 取公共段引用（RkgVidVdpuGet，掩码为 0
//   时公共段单独上电，VideoEnable 为 0 的独立路径走这一支；vdec0 已占着时只置位、不产生写）→ 重读快照、"能否为核 n
//   上电"判定（核 1 由判定选完整上电表或固件已上电表；不通过时放公共段、写一行 W、结束）→ 本核上电表（失败时入口已
//   按失败步号回退）→ 重读快照、"能否访问核 n"（不通过时不读也不写窗口）→ 通路核对（读 VERSION_NUM 交给
//   RkgVidRga3IdOk）→ 关闭已打开的一组、强制复位并打开一组分页（设备级空页目录）→ 写一行 I → 经同步例程置"在运行"
//   → 建本核引擎的超时定时器与复位工作项（RkgVidRstInit，与下电链开头的 RkgVidRstDone 成对）→ 中断打开表（INT_CLR
//   与 INT_EN ← 0x3F3FCEEF）→ 一组 INT_MASK 打开页错误与总线错两位。置标志在打开中断之前：标志为假期间到来的中断
//   会被 ISR 丢掉，靠打开分页写死的 INT_MASK ← 0 与打开中断表的先清后开保证它不会到来。
// 下电链的次序：先停本核引擎的定时器与复位工作项（RkgVidRstDone，在"在运行"的判断之前：上一次上电留下的那一套同样
//   要停）→ 经同步例程清"在运行"（ISR 此后不读本核窗口）→ 关中断 → 停单元（RkgVidEngPowerDownStop：清本核引擎的
//   整队，清掉了已启动的队首或本核引擎还有扣留时先复位本核；返回 RKG_VID_DOWN_FAIL 时本核不下电、分页不关、公共段
//   不放）→ 关闭一组分页 → 还本核引擎的扣留（RkgVidShadReleaseHeldEng，关闭分页之前不还）→ 本核下电表 → 核 0 放
//   公共段。下电表失败时把本核标为失效、核 0 的公共段引用留着；关闭分页失败时同样标失效、不动下电表与公共段（本核
//   仍上电、分页状态不明）。先清标志再关中断：关中断写不进时窗口已不可读，标志为假让 ISR 不再读它，最后的下电表
//   关门控也停掉了中断源。

// 上电链的失败阶段（收尾按它决定要关什么；W 行写出阶段与 NTSTATUS）
#define VID_RGA3_UP_VDPU         1u   // 取公共段失败：本核一笔都没写，引用也没有取到
#define VID_RGA3_UP_PWRCHK       2u   // "能否为核 n 上电"判定拒绝：本核没有上电，引用要放回
#define VID_RGA3_UP_PWRSEQ       3u   // 上电表失败：入口已回退到断电
#define VID_RGA3_UP_ROLL         4u   // 上电表失败且回退也失败：本核已标失效（入口标的）
#define VID_RGA3_UP_ACCCHK       5u   // "能否访问核 n"判定拒绝：已上电，按下电表回退
#define VID_RGA3_UP_PATH         6u   // 通路核对不通过（读到的版本号不是 3.0 版）
#define VID_RGA3_UP_MMU          7u   // 空页目录取不到、关闭已打开的一组失败（补关成功时仍归这里）或打开分页失败
#define VID_RGA3_UP_MMU_BROKEN   8u   // 关闭已打开的分页失败：本核标失效，照样下电、放公共段
#define VID_RGA3_UP_IRQ          9u   // 中断打开表失败：先关中断，再反序回退
#define VID_RGA3_UP_MASK        10u   // 一组 INT_MASK 的屏蔽写入读回不符：先把屏蔽写回 0、关中断，再反序回退

// 复位入口的内部失败段（Stage 出参的取值；关闭分页失败不占一段，只写一行，随后的强制复位重新确定分页状态）
#define VID_RGA3_RST_CRU         2u   // 本核 CRU 复位表失败
#define VID_RGA3_RST_DIR         3u   // 设备级空页目录取不到
#define VID_RGA3_RST_MMU         4u   // 强制复位与打开一组分页失败
#define VID_RGA3_RST_IRQ         5u   // 中断打开表失败
// 复位成功时 Stage 的两个取值：0 = 软复位完成；VID_RGA3_RST_HARD = 软复位等不到完成位，退回 CRU 复位表之后成功
#define VID_RGA3_RST_HARD        6u

// 链与复位入口的序列名（写前通知与失败行的 <seq>）。上电、下电与 CRU 复位三张表在单元描述的
//   RkgVidRga3SeqNames 里已有名字，这两处指同一个名字，便于日志对照；中断开关与分页的名字只在这里出现
static PCSTR const vidRgaChainUpSeq[RKG_VID_RGA3_CORES] = { "rga0-power-on", "rga1-power-on" };
static PCSTR const vidRgaChainDownSeq[RKG_VID_RGA3_CORES] = { "rga0-power-off", "rga1-power-off" };
static PCSTR const vidRgaChainRstSeq[RKG_VID_RGA3_CORES] = { "rga0-cru-reset", "rga1-cru-reset" };
static PCSTR const vidRgaChainSoftRstSeq[RKG_VID_RGA3_CORES] = { "rga0-soft-reset", "rga1-soft-reset" };
static PCSTR const vidRgaChainIrqOnSeq[RKG_VID_RGA3_CORES] = { "rga0-irq-mask-on", "rga1-irq-mask-on" };
static PCSTR const vidRgaChainIrqOffSeq[RKG_VID_RGA3_CORES] = { "rga0-irq-mask-off", "rga1-irq-mask-off" };
static PCSTR const vidRgaChainMmuOnSeq[RKG_VID_RGA3_CORES] = { "rga0-iommu-on", "rga1-iommu-on" };
static PCSTR const vidRgaChainMmuOffSeq[RKG_VID_RGA3_CORES] = { "rga0-iommu-off", "rga1-iommu-off" };

// 复位入口的两条调用路径都保证本核已上电、窗口已映射：引擎的复位工作项判"在运行"，下电链的停单元在"在运行"为真的
//   窗口里进入（第 1 步已把标志清成 0）。入口自己不再核"在运行"

static uint32_t vidRgaEngIrqMask(PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail);

// 一个核的上电链（RkgVidRga3LifeUp 与运行时电源的 ChainUp 调它）。条件不满足时整条不执行并按原因计数，已在运行
//   （重复的 D0）静默返回。本核的 Enable 已由 RkgVidSwitchesRead 按共用开关 VideoRga 与核掩码 VideoRgaCores 填好
static VOID
vidRgaCoreChainUp (PGPU_DEVICE Dev, uint32_t Core)
{
  ULONG                    Ix = RKG_VID_UNIT_RGA3_0 + Core;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[Ix];
  RKG_VID_USNAP            Snap;
  RKG_VID_CHK              Chk;
  RKG_VID_SEQ_FAIL         Fail;
  RKG_VID_SEQ_FAIL         Roll;
  RKG_VID_MMU_RUN          MmuRun;
  RKG_VID_MMU_RUN          MmuClose;
  RKG_VID_SEQ_CTX          Ctx;
  uint32_t                 FwOn = 0u;
  uint32_t                 Dte = 0u;
  uint32_t                 Polls = 0u;
  uint32_t                 Ver = 0u;
  uint32_t                 Stage = 0u;
  uint32_t                 Res;
  BOOLEAN                  VdpuHeld = FALSE;
  BOOLEAN                  PowOn = FALSE;
  BOOLEAN                  MmuOpen = FALSE;
  BOOLEAN                  KeepRun = FALSE;
  BOOLEAN                  PowOffFailed = FALSE;
  NTSTATUS                 St = STATUS_SUCCESS;

  if (S->Enable == 0u) {
    return;                              // 本核未启用（共用开关 VideoRga 为 0 或 VideoRgaCores 未选中本核）：不上电，不写日志
  }
  // 资源表的视频中断少于两核各一路时整条不执行：两核的中断无人认领，上电并打开中断之后电平线保持。原因行在第一次写
  if (Dev->Vid->IrqResCount < RKG_VID_IRQ_RES_RGA3) {
    Dev->Vid->RgaIrqRefused++;
    if (Dev->Vid->RgaIrqRefused == 1u) {
      GpuLog('W', "video: rga power-on chain skipped: the resource table has no rga3 interrupt lines (irq lines %lu, need "
             "%lu); the rga3 cores stay off", Dev->Vid->IrqResCount, (ULONG)RKG_VID_IRQ_RES_RGA3);
    }
    return;
  }
  // 本核窗口未映射、状态为失效两项各写一行 W（同一原因只在第一次写），已在运行（重复的 D0）静默返回
  if (!vidRgaHaveWin(Dev, Core)) {
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: %spower-on chain skipped: the rga3 core window is not mapped (window 0x%08llx, mapped %p); "
             "the core stays off", U->Tag, (unsigned long long)vidRgaPhys(Dev, Core), vidRgaWin(Dev, Core));
    }
    return;
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: %spower-on chain skipped: state is broken since the last failed sequence", U->Tag);
    }
    return;
  }
  if (S->Running != FALSE) {
    return;
  }
  // 1：核 0 取公共段的引用（先取再判定：判定要求公共段已上电）；核 1 是顶层域，不取
  if (C->Common != 0u) {
    RkgVidPersistForSeq(Dev);
    Res = RkgVidVdpuGet(Dev, Ix, &Fail, &Roll);
    if (Res != RKG_VID_SEQ_DONE) {
      St = (Roll.Step != 0u || Fail.Step != 0u) ? STATUS_IO_DEVICE_ERROR : STATUS_DEVICE_NOT_READY;
      Stage = VID_RGA3_UP_VDPU;
      goto Unwind;
    }
    VdpuHeld = TRUE;
  }
  // 2：重读快照做"能否为核 n 上电"判定（核 1 由它选上电表）。不通过时放引用、写一行 W、结束
  RkgVidUnitSnapRead(Dev, Ix, &Snap);
  if (RkgVidRga3CanPowerOn(&Snap.Rga3, Core, &FwOn, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, Ix, U->ChkPowerOn, &Chk);
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_RGA3_UP_PWRCHK;
    goto Unwind;
  }
  // 3：本核的上电表（核 1 按 FwOn 选完整表或固件已上电表；判定拒绝与序列失败都在入口，回退切片已执行）
  St = vidRgaProbePowerOn(Dev, Core, vidRgaChainUpSeq[Core], &FwOn, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (Roll.Step != 0u) ? VID_RGA3_UP_ROLL
            : ((St == STATUS_DEVICE_NOT_READY) ? VID_RGA3_UP_PWRCHK : VID_RGA3_UP_PWRSEQ);
    goto Unwind;
  }
  PowOn = TRUE;
  // 4：重读快照做"能否访问核 n"判定；不通过时整条反序回退
  RkgVidUnitSnapRead(Dev, Ix, &Snap);
  if (!RkgVidUnitAccessOk(Dev, Ix, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = VID_RGA3_UP_ACCCHK;
    goto Unwind;
  }
  // 5：通路核对（读 VERSION_NUM 一次）。这是第一笔读本核窗口的寄存器，读之前落盘一次
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainUpSeq[Core], 0u);
  Ctx.Up = 1u;
  RkgVidPersistForSeq(Dev);
  Ver = READ_REGISTER_ULONG((volatile ULONG *)(vidRgaWin(Dev, Core) + RKG_VID_RGA3_VERSION));
  if (RkgVidRga3IdOk(Ver) == 0u) {
    GpuLog('W', "video: %spower-on chain: version 0x%08x is not a 3.0 device (0x%08x masked); the window path check is "
           "refused", U->Tag, Ver, RKG_VID_RGA3_ID_MASK);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_RGA3_UP_PATH;
    goto Unwind;
  }
  // 6：设备级空页目录 → 已打开分页的一组先关闭 → 强制复位并打开一组分页（打开的第 6 子步写 INT_MASK ← 0）
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    Stage = VID_RGA3_UP_MMU;
    goto Unwind;
  }
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainMmuOffSeq[Core], 0u);
  if (vidRgaMmuCloseIfOpen(Dev, Core, vidRgaChainMmuOffSeq[Core], &MmuRun) == 0u) {
    RkgVidSeqLogFailGroup(vidRgaChainMmuOffSeq[Core], MmuRun.Group, &MmuRun.Seq);
    GpuLog('W', "video: paging close failed; the rga3 core %lu is marked broken until the device restarts", (ULONG)Core);
    RkgVidUnitBroken(Dev, Ix);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_RGA3_UP_MMU_BROKEN;
    goto Unwind;
  }
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainMmuOnSeq[Core], 0u);
  if (vidRgaMmuOn(Dev, Core, vidRgaChainMmuOnSeq[Core], Dte, &MmuRun, &Polls) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup(vidRgaChainMmuOnSeq[Core], MmuRun.Group, &MmuRun.Seq);
    // 第 8 步（打开分页的命令）与第 9 步（退出停顿）失败时分页可能已经打开、状态不明：照探测模式 2 的同一支补关一次
    if (MmuRun.Seq.Step >= 8u && MmuRun.Seq.Step <= 9u) {
      RtlZeroMemory(&MmuClose, sizeof(MmuClose));
      RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainMmuOffSeq[Core], 0u);
      if (vidRgaMmuOff(Dev, Core, vidRgaChainMmuOffSeq[Core], &MmuClose) != RKG_VID_MMU_OK) {
        RkgVidSeqLogFailGroup(vidRgaChainMmuOffSeq[Core], MmuClose.Group, &MmuClose.Seq);
        GpuLog('W', "video: paging close failed; the rga3 core %lu is marked broken until the device restarts",
               (ULONG)Core);
        RkgVidUnitBroken(Dev, Ix);
        St = STATUS_IO_DEVICE_ERROR;
        Stage = VID_RGA3_UP_MMU_BROKEN;
        goto Unwind;
      }
    }
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_RGA3_UP_MMU;
    goto Unwind;
  }
  MmuOpen = TRUE;
  // 7：写一行 I（版本号、选中的上电表与强制复位的读次数），再置"在运行"
  GpuLog('I', "video: %spower-on chain done: version 0x%08x, pd %s, force-reset polls %lu", U->Tag, Ver,
         (FwOn != 0u) ? "firmware-on" : "full", (ULONG)Polls);
  RkgVidUnitSetRunning(Dev, Ix, TRUE);
  // 8：本核引擎（RKG_VID_ENGINE_RGA3_<n>）的超时定时器、DPC 与复位工作项在这里建立，与下电链开头的 RkgVidRstDone
  //    成对：工作项与 DPC 只在标志为真时动硬件。第 9 步失败走回退时不另停：下一次下电链的开头停掉
  RkgVidRstInit(Dev, (ULONG)(RKG_VID_ENGINE_RGA3_0 + Core));
  // 9：中断打开表（先清 INT_CLR，再打开 INT_EN）。标志已置，中断到来时 ISR 一定认领
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainIrqOnSeq[Core], 0u);
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (RkgVidRga3SeqIrqOn(Core, &RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail(vidRgaChainIrqOnSeq[Core], &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_RGA3_UP_IRQ;
    goto Unwind;
  }
  // 10：一组 INT_MASK ← 页错误与总线错两位，写后读回核对。打开分页的第 6 子步把它写成 0，不写回时页错误不产生中断，
  //     出错的作业只能等软件超时结束，页错误不被上报。与 IEP2、rkjpegd、VDPU121 的链尾同一次序：在置"在运行"之后
  //     打开，中断到来时 ISR 一定认领
  if (vidRgaEngIrqMask(Dev, Core, vidRgaChainIrqOnSeq[Core], RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {
    RkgVidSeqLogFail(vidRgaChainIrqOnSeq[Core], &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = VID_RGA3_UP_MASK;
    goto Unwind;
  }
  S->UpCount++;
  S->CheckRefused = 0u;
  return;

Unwind:
  // 失败只关本核，顺序固定：屏蔽写回 0（第 10 步失败过时）→ 关中断（第 9、10 步失败过时）→ 清标志 → 关闭已打开的
  //   分页 → 下电表 → 放公共段。上电表的
  //   失败（第 3 步）入口已回退到断电，取公共段失败与判定拒绝没有上过电，这几支只放引用。分页关不掉时本核已标
  //   失效，同样执行下电表、放公共段：失效只决定它以后能否再上电，PD_VDPU 不能因此留在上电状态。第 8 步建立的那
  //   一套（定时器与复位工作项）不在这里停：下一次下电链的开头停掉
  GpuLog('W', "video: %spower-on chain failed at stage %lu (0x%08x): turning the core off again (close paging %u, power "
         "off %u, put the common segment %u)", U->Tag, (ULONG)Stage, St, (unsigned)(MmuOpen ? 1u : 0u),
         (unsigned)(PowOn ? 1u : 0u), (unsigned)(VdpuHeld ? 1u : 0u));
  if (Stage == VID_RGA3_UP_MASK) {
    // 第 10 步失败过：屏蔽可能已经写了 3，先写回 0。写 0 也失败时标志保留到关闭分页之后（那一步的第 3 子步会再写
    //   一次 0）：屏蔽不明而本核仍带电，标志为真时 ISR 一直认领这一路并清源
    if (vidRgaEngIrqMask(Dev, Core, vidRgaChainIrqOffSeq[Core], RKG_VID_IRQ_MASK_OFF, &Fail) == 0u) {
      RkgVidSeqLogFail(vidRgaChainIrqOffSeq[Core], &Fail);
      KeepRun = TRUE;
    }
  }
  if (Stage == VID_RGA3_UP_IRQ || Stage == VID_RGA3_UP_MASK) {   // 第 9 步失败过或已完成：先关中断
    RtlZeroMemory(&Fail, sizeof(Fail));
    RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainIrqOffSeq[Core], 0u);
    if (RkgVidRga3SeqIrqOff(Core, &RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFail(vidRgaChainIrqOffSeq[Core], &Fail);
      KeepRun = TRUE;                    // 关中断写不进：标志留到关闭分页之后，那一步写 INT_MASK ← 0
    }
  }
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);
  }
  if (MmuOpen != FALSE) {
    RtlZeroMemory(&MmuRun, sizeof(MmuRun));
    RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainMmuOffSeq[Core], 0u);
    if (vidRgaMmuOff(Dev, Core, vidRgaChainMmuOffSeq[Core], &MmuRun) != RKG_VID_MMU_OK) {
      RkgVidSeqLogFailGroup(vidRgaChainMmuOffSeq[Core], MmuRun.Group, &MmuRun.Seq);
      RkgVidUnitBroken(Dev, Ix);
      if (KeepRun) {
        GpuLog('W', "video: %spower-on chain unwind: closing the paging group failed while the interrupt enable may "
               "still be open; the core stays powered, running and broken until the device restarts", U->Tag);
        return;                          // 中断使能不明而标志为真：ISR 继续认领，本核必须仍可访问
      }
      GpuLog('W', "video: %spower-on chain unwind: closing the paging group failed; the core is marked broken until "
             "the device restarts and is still turned off", U->Tag);
    }
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);   // 关闭分页的第 3 步已把屏蔽写回 0，到这里才清标志
  }
  if (PowOn != FALSE) {
    RtlZeroMemory(&Fail, sizeof(Fail));
    RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainDownSeq[Core], 0u);
    if (RkgVidRga3SeqPowerOff(Core, &RkgVidSeqCbCru, &Ctx, &Fail) != RKG_VID_SEQ_DONE) {
      RkgVidSeqLogFail(vidRgaChainDownSeq[Core], &Fail);
      GpuLog('W', "video: %spower-on chain unwind: the power-off table failed; the core is marked broken until the "
             "device restarts", U->Tag);
      RkgVidUnitBroken(Dev, Ix);
      PowOffFailed = TRUE;
    }
  }
  if (VdpuHeld != FALSE && !PowOffFailed && Stage != VID_RGA3_UP_ROLL) {
    // 放公共段的引用（掩码清到 0 时执行公共段的下电表）；下电表或回退失败、PD_RGA30 仍可能带电时保留引用
    RtlZeroMemory(&Fail, sizeof(Fail));
    if (RkgVidVdpuPut(Dev, Ix, &Fail) != RKG_VID_SEQ_DONE) {
      GpuLog('W', "video: %spower-on chain unwind: releasing the common segment failed; the core stays broken until "
             "the device restarts", U->Tag);
    }
  }
}

// 一个核的下电链（RkgVidRga3LifeDown 与运行时电源的 ChainDown 调它）。"在运行"为假时一笔寄存器都不写。
//   停单元一段的 Why（RkgVidEngPowerDownStop 的原因行用它区分核）
static PCSTR const vidRgaDownStopWhy[RKG_VID_RGA3_CORES] = { "rga0 power off", "rga1 power off" };

static VOID
vidRgaCoreChainDown (PGPU_DEVICE Dev, uint32_t Core)
{
  ULONG                    Ix = RKG_VID_UNIT_RGA3_0 + Core;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  const RKG_VID_RGA3_CORE *C = &RkgVidRga3Core[Core];
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[Ix];
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         Fail;
  RKG_VID_MMU_RUN          MmuRun;
  uint32_t                 Res;

  // 0：先停本核引擎（RKG_VID_ENGINE_RGA3_<n>）的超时定时器与复位工作项（置"停止中"、取消定时器、等"已排队"归零
  //    之后释放工作项）：之后不再有新的超时，也不会有一个工作项在本核断电之后才开始复位。在"在运行"的判断之前：
  //    上一次上电留下的那一套同样要停（与 vdec1、编码核 1 的下电链同一位置）
  RkgVidRstDone(Dev, (ULONG)(RKG_VID_ENGINE_RGA3_0 + Core));
  if (S->Running == FALSE) {
    return;                              // 本核没有上电（链没有成功，或已经下电）：一笔寄存器都不写
  }
  // 窗口已经解映射：关中断、关闭分页与下电表都要访问窗口，一笔都不写，只清标志（ISR 另判窗口为空），写一行原因
  if (!vidRgaHaveWin(Dev, Core)) {
    RkgVidUnitSetRunning(Dev, Ix, FALSE);
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: %spower-off chain skipped: the rga3 core window is not mapped (window 0x%08llx, mapped %p); "
             "the core is left as it is and its power state is checked by the next power-on check", U->Tag,
             (unsigned long long)vidRgaPhys(Dev, Core), vidRgaWin(Dev, Core));
    }
    return;
  }
  // 1：先经同步例程清"在运行"，在途的 ISR 已经读完并返回；此后 ISR 不再读本核窗口，下电表关门控之后也不会再
  //    有新的本核中断（中断源随门控一起停）
  RkgVidUnitSetRunning(Dev, Ix, FALSE);
  // 2：关中断（INT_EN ← 0）
  RtlZeroMemory(&Fail, sizeof(Fail));
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainIrqOffSeq[Core], 0u);
  if (RkgVidRga3SeqIrqOff(Core, &RkgVidSeqCbCru, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail(vidRgaChainIrqOffSeq[Core], &Fail);
    GpuLog('W', "video: %spower-off chain step 2 (disable the interrupt) failed; the power-off table still gates the "
           "clock off", U->Tag);
  }
  // 3：停单元（vid_reset.c 的 RkgVidEngPowerDownStop，与 vdec0、AV1、vdec1、编码核、VDPU121、rkjpegd 的下电链同一段）：
  //    清本核引擎的整队（被中止的作业按失败上报完成）；清掉了已经启动、还没报完成的队首，或本核引擎还有扣留时，
  //    先复位本核（引擎描述的 UnitReset，即 RkgVidRga3Reset——进入时"在运行"已是 0，它把标志恢复成进入时的值）。
  //    复位失败时本核可能仍在访存：不关闭分页、不下电、核 0 不放公共段，原因行由它写
  if (RkgVidEngPowerDownStop(Dev, (ULONG)(RKG_VID_ENGINE_RGA3_0 + Core), vidRgaDownStopWhy[Core]) ==
      RKG_VID_DOWN_FAIL) {
    return;
  }
  // 4：关闭一组分页。失败：本核仍带电、分页状态不明，标失效，不动下电表与公共段
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainMmuOffSeq[Core], 0u);
  if (vidRgaMmuOff(Dev, Core, vidRgaChainMmuOffSeq[Core], &MmuRun) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup(vidRgaChainMmuOffSeq[Core], MmuRun.Group, &MmuRun.Seq);
    GpuLog('W', "video: %spower-off chain step 4 (close the paging group) failed; the core stays powered and broken "
           "until the device restarts", U->Tag);
    RkgVidUnitBroken(Dev, Ix);
    return;
  }
  // 5：还本核引擎的扣留：一组分页已经关掉，本核不会再按扣住的第 2 版影子访存（与 vdec0、vdec1 的下电链同一位置：
  //    关闭分页之前不还）。没有扣留时是空操作
  RkgVidShadReleaseHeldEng(Dev, (ULONG)(RKG_VID_ENGINE_RGA3_0 + Core));
  // 6：本核的下电表。失败：入口写失败行并标失效；核 0 的公共段引用留着（本核仍上电）
  RtlZeroMemory(&Fail, sizeof(Fail));
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainDownSeq[Core], 0u);
  if (RkgVidRga3SeqPowerOff(Core, &RkgVidSeqCbCru, &Ctx, &Fail) != RKG_VID_SEQ_DONE) {
    RkgVidSeqLogFail(vidRgaChainDownSeq[Core], &Fail);
    GpuLog('W', "video: %spower-off chain step 6 (power off) failed; the core stays broken until the device restarts "
           "and the common segment reference (core 0) is kept", U->Tag);
    RkgVidUnitBroken(Dev, Ix);
    return;
  }
  // 7：核 0 放公共段的引用（掩码清到 0 时执行公共段的下电表）。失败：引用位已清而 PD_VDPU 可能仍上着电，本核还没标失效
  //    时在这里补标（公共段的下电表失败时放引用已标过），E 行已由它写。核 1 是顶层域，全程不取公共段
  if (C->Common != 0u) {
    RtlZeroMemory(&Fail, sizeof(Fail));
    Res = RkgVidVdpuPut(Dev, Ix, &Fail);
    if (Res != RKG_VID_SEQ_DONE) {
      GpuLog('E', "video: %spower-off chain step 7 (release the common segment) failed (result %lu); the vdpu "
             "reference bit is cleared while the common segment may still be powered and the core is marked broken "
             "until the device restarts", U->Tag, (unsigned long)Res);
      if (S->State != RKG_VID_ST_BROKEN) {
        RkgVidUnitBroken(Dev, Ix);
      }
      return;
    }
  }
  // 下电表与公共段都放好之后才计下电次数并写完成行：完成行与 down 计数只在这时成立，失败的那几支写到 E/W 行为止
  S->DownCount++;
  // 两路中断的认领次数：rga0 是索引 24、rga1 是索引 25，一个核一路（两核合计写在 isr 一项）
  GpuLog('I', "video: %spower-off chain done (chains up %lu, down %lu; irq claims rga0 %lu, rga1 %lu; isr %lu)", U->Tag,
         S->UpCount, S->DownCount, Dev->Vid->IrqRga3Claim[0], Dev->Vid->IrqRga3Claim[1], Dev->Vid->IrqRga3IsrCount);
}

// 两个描述里的两条链（运行时的节点上电与下电）：上电完成 = 本核"在运行"为真；下电完成 = 它不在运行且没有标为失效
#define VID_RGA3_CHAIN(N)                                                                                 \
static BOOLEAN                                                                                            \
vidRga##N##ChainUp (PGPU_DEVICE Dev)                                                                      \
{                                                                                                         \
  vidRgaCoreChainUp(Dev, (N));                                                                            \
  return (Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + (N)].Running != FALSE) ? TRUE : FALSE;                       \
}                                                                                                         \
static BOOLEAN                                                                                            \
vidRga##N##ChainDown (PGPU_DEVICE Dev)                                                                    \
{                                                                                                         \
  vidRgaCoreChainDown(Dev, (N));                                                                          \
  return ((Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + (N)].Running == FALSE) &&                                   \
          (Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + (N)].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;           \
}

VID_RGA3_CHAIN(0)
VID_RGA3_CHAIN(1)

// 上电链与下电链的入口：上电复用 RkgVidSwitchesRead 已读好的 RgaEnable 与各核 Enable（不再重读 VideoRgaCores，
//   与节点建表同一份读数），按核 0 与核 1 依次；下电按核 1、核 0 依次（上电的反序），"在运行"为假的核不写寄存器
VOID
RkgVidRga3LifeUp (struct _GPU_DEVICE *Dev)
{
  uint32_t Core;

  if (Dev->Vid->RgaEnable == 0u) {
    return;
  }
  for (Core = 0u; Core < RKG_VID_RGA3_CORES; Core++) {
    if (Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + Core].Enable != 0u) {
      vidRgaCoreChainUp(Dev, Core);
    }
  }
}

VOID
RkgVidRga3LifeDown (struct _GPU_DEVICE *Dev)
{
  uint32_t Core;

  for (Core = RKG_VID_RGA3_CORES; Core-- > 0u;) {
    vidRgaCoreChainDown(Dev, Core);
  }
}

// 本核的软复位（厂商 rga3_soft_reset 的前三步）：SYS_CTRL ← CCLK_SRESET | ACLK_SRESET，每 1 µs 读一次 RO_SRST，[5:0] 有
//   一位为 1 即完成，最多 RKG_VID_RGA3_SRST_POLLS 次；之后无论完成与否都写 SYS_CTRL ← 0 撤销两位。两笔写经
//   RkgVidSeqCbCru（写前一行 D 并落盘）。*Reads 是读 RO_SRST 的次数，*RoSrst 是最后一次读数。返回 1 = 完成，0 = 读满
//   上限也没有完成位。调用前提：本核窗口已映射、PASSIVE（最长约 1 ms 的忙等）
static uint32_t
vidRgaSoftReset (PGPU_DEVICE Dev, uint32_t Core, uint32_t *Reads, uint32_t *RoSrst)
{
  RKG_VID_SEQ_CTX Ctx;
  uint32_t        Space = RkgVidRga3Core[Core].Space;
  uint32_t        Rd = 0u;
  uint32_t        N = 0u;
  uint32_t        Done = 0u;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_RGA3_0 + Core, vidRgaChainSoftRstSeq[Core], 0u);
  RkgVidSeqCbCru.Wr(&Ctx, Space, RKG_VID_RGA3_SYS_CTRL, RKG_VID_RGA3_SRST_REQ);
  while (N < RKG_VID_RGA3_SRST_POLLS) {
    Rd = RkgVidSeqCbCru.Rd(&Ctx, Space, RKG_VID_RGA3_RO_SRST);
    N++;
    if (RkgVidRga3SoftRstDone(Rd) != 0u) {
      Done = 1u;
      break;
    }
    KeStallExecutionProcessor(1u);
  }
  RkgVidSeqCbCru.Wr(&Ctx, Space, RKG_VID_RGA3_SYS_CTRL, RKG_VID_RGA3_SRST_REL);
  *Reads = N;
  *RoSrst = Rd;
  return Done;
}

// ---- 复位入口（VID-PLAT-RST，docs\video\platform\reset\design.md 的 RGA3 两核一节）-------------------------------------
// 次序：置"在运行"为 0 → 软复位（SYS_CTRL 的 CCLK_SRESET 与 ACLK_SRESET，等 RO_SRST 的完成位，最多 1000 µs）→
//   软复位等不到完成位时退回本核 CRU 复位表（SOFTRST_CON(45) 或 (76) 的三根复位线，每笔之间 1 µs）→ 关闭一组分页
//   （有未处理的页错误时先写命令 5；失败只写行：随后的强制复位重新确定分页状态）→ 设备级空页目录 → 强制复位并打开
//   一组分页 → 中断打开表 → 把"在运行"恢复成进入时的值（引擎的复位体进入时为真：复位完成 ISR 继续认领；下电链的
//   停单元进入时已是 0：保持为 0）。软复位照厂商 rga3_soft_reset，次序照厂商页错误回调"先复位单元、再放 IOMMU"；
//   运行中不先拉复位线：主线只在探测时、时钟打开之前拉它，运行中拉线时本核的 AXI 读写可能还在途（依据见
//   video_rga3_calc.h 的软复位一节）。成功时 Stage 为 0（软复位）或 VID_RGA3_RST_HARD（用了复位线）。
//   不重读开关、不重做"能否为核 n 上电"（复位时电源与时钟都在，判定只核访问条件）。任一步失败（关闭分页除外）把本核
//   标为失效、写一行 W；此时"在运行"为 0，ISR 不再读本核窗口。只复位本核，另一核与别的单元不受影响。
//   调用者持 CtlLock、PASSIVE_LEVEL（重新打开分页的强制复位带约 100 ms 的长轮询，KeDelayExecutionThread 只能在
//   PASSIVE 用；两条调用路径是引擎的复位工作项与下电链的停单元，都保证本核已上电且窗口已映射，入口只在窗口未映射
//   时拒绝）。
NTSTATUS
RkgVidRga3Reset (struct _GPU_DEVICE *Dev, uint32_t Core, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk)
{
  ULONG                    Ix = RKG_VID_UNIT_RGA3_0 + Core;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST         *S = &Dev->Vid->Unit[Ix];
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         FailRst;
  RKG_VID_MMU_RUN          Mmu;
  uint32_t                 Dte = 0u;
  uint32_t                 Polls = 0u;
  uint32_t                 SrstReads = 0u;
  uint32_t                 RoSrst = 0u;
  uint32_t                 MmuB[4];            // 软复位前本核一组 IOMMU 的 DTE_ADDR、STATUS、INT_MASK、AUTO_GATING
  uint32_t                 MmuA[4];            // 软复位后的同四项
  BOOLEAN                  Hard = FALSE;       // 1 = 软复位等不到完成位，用了 CRU 复位表
  BOOLEAN                  KeepRun = FALSE;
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
  if (Core >= RKG_VID_RGA3_CORES) {
    return STATUS_INVALID_PARAMETER;
  }
  if (!vidRgaHaveWin(Dev, Core)) {
    // 窗口：CRU 复位表与重新打开分页都要写它。没有映射时不写任何寄存器，也不标失效（主机的资源问题）
    S->WinRefused++;
    if (S->WinRefused == 1u) {
      GpuLog('W', "video: %sreset refused: the rga3 core window is not mapped (window 0x%08llx, mapped %p); not a single "
             "register is written", U->Tag, (unsigned long long)vidRgaPhys(Dev, Core), vidRgaWin(Dev, Core));
    }
    return STATUS_DEVICE_NOT_READY;
  }
  // 1：置"在运行"为 0（经同步例程；在途的 ISR 已经读完并返回，此后 ISR 不再读本核窗口）。进入时的值记下：结束时
  //    恢复成它——引擎的复位体进入时为真（复位完成 ISR 继续认领），下电链的停单元进入时为假（保持为假，随后的
  //    关闭分页与下电表期间 ISR 不读本核窗口）
  KeepRun = (S->Running != FALSE) ? TRUE : FALSE;
  RkgVidUnitSetRunning(Dev, Ix, FALSE);
  GpuLog('I', "video: %sreset start: soft reset, then one iommu group reopened after a force reset", U->Tag);
  GpuLogPersist();                     // 第一笔写本核窗口的寄存器之前落盘
  // 2：软复位（厂商 rga3_soft_reset，见 video_rga3_calc.h 的软复位一节）。IOMMU 一组此时不动：未处理的页错误、分页与
  //    DTE_ADDR 留给第 3 步的关闭分页（有页错误时先写命令 5），次序与厂商"先复位单元，IOMMU 再写 ZAP 与
  //    PAGE_FAULT_DONE"相同。前后各读一次这一组的四个寄存器写进完成行：软复位是否连带复位 IOMMU 还没有开发板读数
  vidRgaMmuRead(Dev, Core, &MmuB[0], &MmuB[1], &MmuB[2], &MmuB[3]);
  if (vidRgaSoftReset(Dev, Core, &SrstReads, &RoSrst) != 0u) {
    vidRgaMmuRead(Dev, Core, &MmuA[0], &MmuA[1], &MmuA[2], &MmuA[3]);
    GpuLog('I', "video: %ssoft reset done after %lu RO_SRST read(s) (0x%08x); iommu dte 0x%08x -> 0x%08x, status "
           "0x%08x -> 0x%08x, int mask 0x%08x -> 0x%08x", U->Tag, (ULONG)SrstReads, RoSrst, MmuB[0], MmuA[0], MmuB[1],
           MmuA[1], MmuB[2], MmuA[2]);
  } else {
    vidRgaMmuRead(Dev, Core, &MmuA[0], &MmuA[1], &MmuA[2], &MmuA[3]);
    GpuLog('W', "video: %ssoft reset did not complete in %lu RO_SRST read(s) (last 0x%08x); iommu dte 0x%08x -> 0x%08x, "
           "status 0x%08x -> 0x%08x; falling back to the cru reset table", U->Tag, (ULONG)SrstReads, RoSrst, MmuB[0],
           MmuA[0], MmuB[1], MmuA[1]);
    Hard = TRUE;
  }
  // 2b：软复位等不到完成位时退回本核 CRU 复位表（九个子步：三根复位线各拉住、延时 1 µs、撤销）。无参考：厂商在
  //    这种情况下只写一行日志、照常写回 DTE_ADDR 打开分页；本驱动的复位入口失败要标失效，因此再拉一次复位线
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainRstSeq[Core], 0u);
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (Hard != FALSE && RkgVidRga3SeqCruReset(Core, &RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
    RkgVidSeqLogFail(vidRgaChainRstSeq[Core], &FailRst);
    if (Stage != NULL) {
      *Stage = VID_RGA3_RST_CRU;
    }
    if (Fail != NULL) {
      *Fail = FailRst;
    }
    GpuLog('W', "video: %sreset failed at stage %lu (cru): the core is marked broken until the device restarts", U->Tag,
           (ULONG)VID_RGA3_RST_CRU);
    RkgVidUnitBroken(Dev, Ix);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 3：关闭一组分页。失败只写一行：下面的强制复位会把分页状态重新确定下来
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainMmuOffSeq[Core], 0u);
  if (vidRgaMmuOff(Dev, Core, vidRgaChainMmuOffSeq[Core], &Mmu) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup(vidRgaChainMmuOffSeq[Core], Mmu.Group, &Mmu.Seq);
    GpuLog('W', "video: %sreset: closing the iommu group failed; the force reset that follows reopens it", U->Tag);
  }
  // 4：设备级空页目录（与 vdec0、编码核、VDPU121、rkjpegd、VEPU121 共用一张）。分配失败不标失效、分页保持原样
  St = RkgVidMmuDirDte(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    if (Stage != NULL) {
      *Stage = VID_RGA3_RST_DIR;
    }
    GpuLog('W', "video: %sreset: the device level empty page directory is not available 0x%08x; the core is marked "
           "broken until the device restarts and its paging is left as it is", U->Tag, St);
    RkgVidUnitBroken(Dev, Ix);
    return St;
  }
  // 5：强制复位并打开一组分页
  RtlZeroMemory(&Mmu, sizeof(Mmu));
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainMmuOnSeq[Core], 0u);
  if (vidRgaMmuOn(Dev, Core, vidRgaChainMmuOnSeq[Core], Dte, &Mmu, &Polls) != RKG_VID_MMU_OK) {
    RkgVidSeqLogFailGroup(vidRgaChainMmuOnSeq[Core], Mmu.Group, &Mmu.Seq);
    if (Stage != NULL) {
      *Stage = VID_RGA3_RST_MMU;
    }
    if (Fail != NULL) {
      *Fail = Mmu.Seq;
    }
    GpuLog('W', "video: %sreset failed at stage %lu (mmu): the core is marked broken until the device restarts", U->Tag,
           (ULONG)VID_RGA3_RST_MMU);
    RkgVidUnitBroken(Dev, Ix);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 6：中断打开表（先清 INT_CLR，再打开 INT_EN）
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, vidRgaChainIrqOnSeq[Core], 0u);
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidRga3SeqIrqOn(Core, &RkgVidSeqCbCru, &Ctx, &FailRst) == 0u) {
    RkgVidSeqLogFail(vidRgaChainIrqOnSeq[Core], &FailRst);
    if (Stage != NULL) {
      *Stage = VID_RGA3_RST_IRQ;
    }
    if (Fail != NULL) {
      *Fail = FailRst;
    }
    GpuLog('W', "video: %sreset failed at stage %lu (irq): the core is marked broken until the device restarts and "
           "stays out of the interrupt path", U->Tag, (ULONG)VID_RGA3_RST_IRQ);
    RkgVidUnitBroken(Dev, Ix);
    return STATUS_IO_DEVICE_ERROR;
  }
  // 7：把"在运行"恢复成进入时的值（经同步例程）。为真时 ISR 从这一刻起读本核窗口；为假（下电链的停单元）保持为假，
  //    随后的关闭分页与下电表期间 ISR 不读窗口，标志由下电链自己管
  RkgVidUnitSetRunning(Dev, Ix, (KeepRun != FALSE) ? TRUE : FALSE);
  GpuLog('I', "video: %sreset done (%s); paging opened on one iommu group (dte 0x%08x)", U->Tag,
         (Hard != FALSE) ? "cru reset lines" : "soft reset", Dte);
  S->CheckRefused = 0u;
  if (Stage != NULL && Hard != FALSE) {
    *Stage = VID_RGA3_RST_HARD;
  }
  return STATUS_SUCCESS;
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 RGA3 一节）------------------------------------
// 两核各一路电平中断（核 0 SPI 114、核 1 SPI 115；索引 24、25），一路同时是核与它的 IOMMU 的中断。video_hw.c 的
//   RkgVidIsrAll 按 RkgVidIsrOrder 经两核描述的 Isr 槽（本文件开头的两个适配函数）各调一次 RkgVidRga3Isr（Dev, 0）
//   与（Dev, 1），排在 VEPU121 的分支之后。核 n 的
//   "在运行"为假时立即返回 FALSE、不读它的窗口；为真时先按本核的 Bank 调 RkgVidMmuIsrGroup（读 INT_STATUS、记下故障
//   地址与状态、按现行规则屏蔽与清除），再读 INT_RAW：RkgVidRga3Claim 为真时存下 INT_RAW 与 STATUS0、写 INT_CLR ←
//   0x3F3FCEEF、把读数用原子操作并进本核的待处理位。两个来源任一认领即认领这一路。待处理位的取走者只有 vdec.c 的
//   RkgVidJobDpc 末尾（vidRga3JobDpc），它把读数交给两核引擎的作业判定；ISR 只计数并排 DPC。
// RkgVidMmuIsrGroup 在页错误分支按 RKG_VID_MMU_GROUPS 写每一组的 INT_MASK，它会读 Bases[1]：RGA3 每核只有一组，表按
//   RKG_VID_MMU_GROUPS 项各填同一组（第二遍是对同一个 0xF1C 的写 0，幂等）
static const uint16_t vidRgaMmuIsrBase[RKG_VID_MMU_GROUPS] = {
  RKG_VID_RGA3_MMU_BASE, RKG_VID_RGA3_MMU_BASE
};
RKGPU_W_STATIC_ASSERT(sizeof(vidRgaMmuIsrBase) / sizeof(vidRgaMmuIsrBase[0]) == RKG_VID_MMU_GROUPS,
                      "vidRgaMmuIsrBase has one entry per RKG_VID_MMU_GROUPS: RkgVidMmuIsrGroup reads Bases[H] for every "
                      "group when a page fault is claimed");

BOOLEAN
RkgVidRga3Isr (PGPU_DEVICE Dev, uint32_t Core)
{
  volatile UCHAR *Win;
  uint32_t        St;
  uint32_t        Claimed = 0u;

  if (Core >= RKG_VID_RGA3_CORES) {
    return FALSE;
  }
  if (Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + Core].Running == FALSE) {
    return FALSE;                                  // 这个核没有上电或正在下电：不读它的窗口与 IOMMU 组
  }
  Win = vidRgaWin(Dev, Core);
  if (Win == NULL) {
    return FALSE;                                  // 窗口已经解除映射：一笔寄存器都不读
  }
  // 先处理 IOMMU 一组：故障地址与状态只能从它读，先读它故障信息不丢。它也在认领掩码的 bit1 里
  if (RkgVidMmuIsrGroup(Win, vidRgaMmuIsrBase, RKG_VID_RGA3_MMU_GROUP, &Dev->Vid->IrqPendRga3Mmu[Core],
                        &Dev->Vid->IrqRga3Iova[Core], &Dev->Vid->IrqRga3MmuStatus[Core]) != 0u) {
    Claimed = 1u;
  }
  // 再读 INT_RAW：认领时存下 STATUS0 与读数，写 INT_CLR 撤电平线（厂商清源写的是这一组位）
  St = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_INT_RAW));
  if (RkgVidRga3Claim(St) != 0u) {
    Dev->Vid->IrqRga3Status[Core] = READ_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_STATUS0));
    WRITE_REGISTER_ULONG((volatile ULONG *)(Win + RKG_VID_RGA3_INT_CLR), RKG_VID_RGA3_INT_ALL);
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendRga3[Core], (LONG)St);
    Claimed = 1u;
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 两个来源都是 0：不是 RGA3 的中断，交给后面的判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqRga3Claim[Core]);
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqRga3IsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}


// ---- 引擎回调（本文件末尾的引擎描述 RkgVidEngDescRga3_0、_1 引用）---------------------------------------------------
// 两核各一个引擎（RKG_VID_ENGINE_RGA3_0/_1），对系统合成一个视频处理节点 "RGA3"（核 0 的引擎产生节点，核 1 在运行时
//   进它的引擎集合）。两份实例只差核号，公共体不按核号分支（四个 VEPU121 核的同一套做法）：窗口、切换页目录、屏蔽
//   补写由同一个宏按核生成，核号（本核窗口、本核 Bank、本核电源单元）是唯一的差别。作业描述两核共用
//   RkgVidJobRga3（窗口偏移在单元窗口之内，两核相同），单元复位是上面的 RkgVidRga3Reset（按核号入参），不在宏里；
//   作业路径的日志行与故障解码的包装在本文件末尾的引擎适配段（公共体 vidEngRga3FaultCore 在 vdec.c；VID_ENG_LOG 与
//   FaultDecode 读 ISR 存下的每核读数，不读窗口）。
// 窗口回调：本核的窗口映射。本核不在运行或窗口没有映射时返回 NULL：启动作业的第一道判定因此不写任何寄存器（VEPU121
//   四核的同一做法），探测与上电链的窗口访问走各自的前提判定，不经这里。

// 一组 INT_MASK 的一笔写与读回（打开 RKG_VID_IRQ_MASK_ON / 屏蔽 RKG_VID_IRQ_MASK_OFF）。写经 RkgVidSeqCbCru：这一笔
//   写窗口的 D 行由 vidSeqWr 写。返回 1 = 写好并读回；0 = 读回不符，Fail 填步号、窗口内偏移、期望值与最后读数
static uint32_t
vidRgaEngIrqMask (PGPU_DEVICE Dev, uint32_t Core, PCSTR Seq, uint32_t Val, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX Ctx;
  uint32_t        Space = RkgVidRga3Core[Core].Space;
  uint32_t        Off = RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u + RKG_VID_MMU_INT_MASK;
  uint32_t        Rd;

  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_RGA3_0 + Core, Seq, 0u);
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

#define VID_RGA3_ENG_CB(N)                                                                                \
volatile UCHAR *                                                                                           \
RkgVidRga3_##N##Window (PGPU_DEVICE Dev)                                                                   \
{                                                                                                          \
  if (Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + (N)].Running == FALSE || !vidRgaHaveWin(Dev, (N))) {              \
    return NULL;                                                                                           \
  }                                                                                                        \
  return vidRgaWin(Dev, (N));                                                                              \
}                                                                                                          \
uint32_t                                                                                                   \
RkgVidRga3_##N##Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)         \
{                                                                                                          \
  RKG_VID_SEQ_CTX Sc;                                                                                      \
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);                                        \
                                                                                                           \
  if (DteOut != NULL) {                                                                                    \
    *DteOut = Dte;                                                                                         \
  }                                                                                                        \
  /* 与 vdec0、VDPU121、rkjpegd、VEPU121 同一张切换表：DirPa 是提交时记下的第 2 版影子目录物理地址（两核与 \
     vdec0、编码核、VDPU121、rkjpegd、VEPU121 共用每进程那一份），上下文 Quiet：启动可能在 DPC 里，不写逐笔 D 行 */ \
  RkgVidSeqCtxInit(&Sc, Dev, RKG_VID_UNIT_RGA3_0 + (N), "switch", 0u);                                     \
  Sc.Quiet = 1u;                                                                                           \
  RtlZeroMemory(Out, sizeof(*Out));                                                                        \
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCbCru, &Sc, RkgVidRga3Core[(N)].Bank, Dte, Out);                  \
}                                                                                                          \
NTSTATUS                                                                                                   \
RkgVidRga3_##N##MaskOn (PGPU_DEVICE Dev)                                                                   \
{                                                                                                          \
  RKG_VID_SEQ_FAIL Fail;                                                                                   \
                                                                                                           \
  if (Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + (N)].Running == FALSE || !vidRgaHaveWin(Dev, (N))) {              \
    return STATUS_DEVICE_NOT_READY;                                                                        \
  }                                                                                                        \
  /* 复位体重新打开分页之后的一笔屏蔽补写（引擎描述的 MaskOn）：一组 INT_MASK ← 页错误与总线错两位，写后读回核对 */ \
  if (vidRgaEngIrqMask(Dev, (N), "rga-irq-mask-on", RKG_VID_IRQ_MASK_ON, &Fail) == 0u) {                    \
    RkgVidSeqLogFail("rga-irq-mask-on", &Fail);                                                            \
    return STATUS_IO_DEVICE_ERROR;                                                                         \
  }                                                                                                        \
  return STATUS_SUCCESS;                                                                                   \
}                                                                                                          \
NTSTATUS                                                                                                   \
RkgVidRga3_##N##EngUnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)                                          \
{                                                                                                          \
  /* 单元复位：软复位（等不到完成位时退回 CRU 复位表）、重新打开一组分页与中断打开表（RkgVidRga3Reset）。成功时 \
     软复位完成记软复位计数，用了复位线记硬复位计数。失败时入口已把本核标为失效（关闭分页失败与空页目录分配失败 \
     两支除外） */                                                                                         \
  uint32_t Stage = 0u;                                                                                     \
  NTSTATUS St = RkgVidRga3Reset(Dev, (N), &Stage, NULL, NULL);                                              \
                                                                                                           \
  if (NT_SUCCESS(St)) {                                                                                    \
    if (Stage == VID_RGA3_RST_HARD) {                                                                      \
      InterlockedIncrement(&E->VidRecoverHard);                                                            \
    } else {                                                                                               \
      InterlockedIncrement(&E->VidRecoverSoft);                                                            \
    }                                                                                                      \
  }                                                                                                        \
  return St;                                                                                               \
}

VID_RGA3_ENG_CB(0)
VID_RGA3_ENG_CB(1)

// ---- 引擎适配（VID-ENG-JOB）：RGA3 两核（引擎 11、12）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

// RGA3 两核各一组 IOMMU 的诊断读数（组 0 在本核窗口 +0xF00，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与
//   vidMmuSnap 相同，窗口是本核自己的映射（Rga30 / Rga31 两块）。"在运行"取本核单元的标志；不在运行或窗口没有映射
//   时一笔都不读。用途同上：作业失败、页错误的现场与复位开始/完成各读一次写进日志。两个包装只差核号，公共体不按
//   核号分支
static VOID
vidEngRga3MmuSnapCore (PGPU_DEVICE Dev, uint32_t Core, VID_MMU_SNAP *S)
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
  if (Core >= RKG_VID_RGA3_CORES) {
    return;
  }
  if ((Dev->Vid->Unit[RKG_VID_UNIT_RGA3_0 + Core].Running == FALSE)) {
    return;
  }
  Win = (Core == 0u) ? Dev->Vid->Rga30 : Dev->Vid->Rga31;
  if (Win == NULL) {
    return;
  }
  Base = RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u;
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
}

#define VID_RGA3_MMUSNAP(N)                                                                               \
static VOID                                                                                               \
vidEngRga3##N##MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)                                                 \
{                                                                                                         \
  vidEngRga3MmuSnapCore(Dev, (N), S);                                                                     \
}

VID_RGA3_MMUSNAP(0)
VID_RGA3_MMUSNAP(1)

#define VID_RGA3_FAULT(N)                                                                                 \
static VOID                                                                                               \
vidEngRga3##N##Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)                 \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  vidEngRga3FaultCore(Dev, (N), Ist, F);                                                                  \
}

VID_RGA3_FAULT(0)
VID_RGA3_FAULT(1)

// RGA3 两核的页错误行与事件的状态字段：该核的 ISR 记下的那一组 STATUS（每核只有一组）。两个包装只差核号，公共体
//   不按核号分支
static uint32_t
vidEngRga3PfStatusCore (PGPU_DEVICE Dev, uint32_t Core)
{
  return Dev->Vid->IrqRga3MmuStatus[Core];
}

#define VID_RGA3_PFSTATUS(N)                                                                              \
static uint32_t                                                                                           \
vidEngRga3##N##PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)                      \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  UNREFERENCED_PARAMETER(F);                                                                              \
  return vidEngRga3PfStatusCore(Dev, (N));                                                                \
}

VID_RGA3_PFSTATUS(0)
VID_RGA3_PFSTATUS(1)

// RGA3 核 n 的窗口缺失（在运行标志为真而本核窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者
//   因此不再补写"page directory switch, no step was written"。两个包装只差核号，公共体不按核号分支
static uint32_t
vidEngRga3NoWindowCore (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails, uint32_t Core)
{
  volatile UCHAR *Win = (Core == 0u) ? Dev->Vid->Rga30 : Dev->Vid->Rga31;

  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: rga%lu job %u failed (window): pid %p, dir %llx: the window (core %u) is not mapped (%p); no "
           "register is written (n=%ld)", Core, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Core, (PVOID)Win, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

#define VID_RGA3_NOWINDOW(N)                                                                              \
static uint32_t                                                                                           \
vidEngRga3##N##NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)                                \
{                                                                                                         \
  return vidEngRga3NoWindowCore(Dev, J, Fails, (N));                                                      \
}

VID_RGA3_NOWINDOW(0)
VID_RGA3_NOWINDOW(1)

// ---- RGA3 两核（引擎 11、12）的日志行：一份代码按核生成两份（VID_ENG_LOG 一套体、行首 "video: rga<n> "），行文照
//      VDPU121 的同类行（页错误之后立刻复位的那一支：PfWaitEnd 为 FALSE，没有"硬件看门狗结束作业"一行），读数换成
//      本核的一组 IOMMU（+0xF00）与失败行的 INT_RAW 读数。页错误的越界、现场与上报三行与 vdec0 共用（行文不读窗口，
//      组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套。队列就绪一行在本核没有上电时不写（与编码核、
//      VDPU121、rkjpegd、VEPU121 同一做法）
static VOID
vidLogRgaBodyStart (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前本核那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status 0x%08x raw 0x%08x "
         "mask 0x%08x dte 0x%08x", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogRgaBodySwFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                     const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) reg 0x%x "
         "expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not written "
         "(n=%ld)", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogRgaBodySwitched (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                       const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：本核那一组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging was off on "
         "group mask 0x%x, pending fault acknowledged on group mask 0x%x", Who, J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 INT_RAW 的读数、置起的错误位与本核那一组 IOMMU 的读数。RGA3 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogRgaBodyFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,
                   uint32_t FailBits, const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (%s): pid %p, INT_RAW 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw 0x%08x mask "
         "0x%08x fault addr 0x%08x; the rga3 core %lu is reset before the next job", Who, S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0], Core);
}

// 页错误之后立刻复位的那一支（PfWaitEnd 为 FALSE）：作业留在队首按失败上报，本核先复位，节点停到复位完成
static VOID
vidLogRgaBodyPfHit (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "%sjob %u hit an IOMMU fault (INT_RAW 0x%08x, INT_STATUS 0x%08x): the job stays at the head of the queue "
         "and the rga3 core %lu is reset; node %u stalls until then", Who, S->FenceId, Status, Fault, Core,
         (ULONG)vidJobNodeOf(Dev, RKG_VID_ENGINE_RGA3_0 + Core));
}

static VOID
vidLogRgaBodyPfNoJob (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('W', "%siommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence to "
         "attribute it to); the rga3 core %lu is reset to reopen paging and unmask the group", Who, Group, F->Iova, Core);
}

static VOID
vidLogRgaBodyPfInReset (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('D', "%siommu group %u addr 0x%08x while the rga3 core %lu is being reset: counted, not reported", Who, Group,
         F->Iova, Core);
}

static VOID
vidLogRgaBodyPfReport (uint32_t Core, PCSTR Who, const VID_PF_SEEN *P, BOOLEAN Sent)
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

// 两份实例（vidLogRga0～1）：包装只把核号与行首传给上面的公共体，公共体不按核号分支。队列就绪一行在本核没有上电时
//   不写（与编码核、VDPU121、rkjpegd、VEPU121 同一做法）
#define VID_RGA3_LOG(N)                                                                                    \
static VOID vidLogRga##N##Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)                     \
{ vidLogRgaBodyStart((N), "video: rga" #N " ", Dev, J, Steps); }                                            \
static VOID vidLogRga##N##SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                      \
                                  const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)                                 \
{ vidLogRgaBodySwFail((N), "video: rga" #N " ", Dev, J, Dte, Sw, Fails); }                                  \
static VOID vidLogRga##N##Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                    \
                                    const RKG_VID_MMU_SW_RUN *Sw)                                           \
{ vidLogRgaBodySwitched((N), "video: rga" #N " ", Dev, J, Dte, Sw); }                                       \
static VOID vidLogRga##N##Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,  \
                                uint32_t FailBits, const RKG_VID_DEC_ERR *Err)                              \
{ vidLogRgaBodyFail((N), "video: rga" #N " ", Dev, S, Verdict, Status, FailBits, Err); }                    \
static VOID vidLogRga##N##PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,             \
                                   uint32_t Group)                                                          \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfNoJob((N), "video: rga" #N " ", Dev, F, Group); }           \
static VOID vidLogRga##N##PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,           \
                                     uint32_t Group)                                                        \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfInReset((N), "video: rga" #N " ", Dev, F, Group); }         \
static VOID vidLogRga##N##PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status,   \
                                 uint32_t Fault)                                                            \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfHit((N), "video: rga" #N " ", Dev, S, Status, Fault); }     \
static VOID vidLogRga##N##PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)                     \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfReport((N), "video: rga" #N " ", P, Sent); }                \
static const VID_ENG_LOG vidLogRga##N = {                                                                  \
  .ShadWord = "dir ", .Start = vidLogRga##N##Start, .SwFail = vidLogRga##N##SwFail,                         \
  .Switched = vidLogRga##N##Switched, .Fail = vidLogRga##N##Fail, .PfHit = vidLogRga##N##PfHit,             \
  .PfNoJob = vidLogRga##N##PfNoJob, .PfRange = vidLogVdec0PfRange, .PfScene = vidLogVdec0PfScene,           \
  .PfInReset = vidLogRga##N##PfInReset, .PfEnd = NULL, .PfReport = vidLogRga##N##PfReport,                  \
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,     \
  .RstWorkKept = vidLogEngRstWorkKept,                                                                      \
};

VID_RGA3_LOG(0)
VID_RGA3_LOG(1)

// RGA3 两核的同一写法（IrqRga3MmuCount 是 [核][种类]，每核只有一组）：组 0 的槽位取本核那一行的偏移
#define VID_RGA3_MMU_COUNT_OFF(N)                                                                         \
  (FIELD_OFFSET(GPU_VIDEO, IrqRga3MmuCount) +                                                             \
   (ULONG)((N) * sizeof(((GPU_VIDEO *)0)->IrqRga3MmuCount[0])))

// ---- RGA3 两核（引擎 11、12）-----------------------------------------------------------------------------------------------------
//   核 0 是 "RGA3" 视频处理节点的主引擎（节点类型 PROC，接在 VEPU121 四核之后），核 1 是它的第二引擎：两核的差别
//   只在按核号的表与引擎描述的几项里（窗口、Bank、电源单元、复位入口、故障解码、页错误读数、日志行首），公共函数
//   不按引擎号分支；作业按两核调度分派到两核（vidMcSubmit），完成按提交次序上报。子单元号 RKG_VID_SUB_UNIT_RGA3（7）；
//   作业描述两核共用 RkgVidJobRga3（从模式：固定三笔、48 个命令寄存器、启动笔；写表的偏移就是窗口偏移，
//   UserSeqOff 为 0——RGA3 的写表不带用户序号）；窗口回调与切换页目录用核 n 的窗口与 Bank（video_rga3_hw.c 按核
//   生成的两份）；单元复位是第一段的核 n 单元复位入口（RkgVidRga3Reset）；屏蔽补写是 RkgVidRga3<n>MaskOn（复位重新
//   打开分页时把一组 INT_MASK 写成页错误与总线错两位）。PfMasked 取 TRUE、PfWaitEnd 取 FALSE、JudgeAfterStart 取
//   FALSE（页错误照厂商立即复位，不等作业结束；RGA3 没有硬件超时位，作业不结束时由
//   2 秒软件超时收尾）。没有结果环（写表不带用户序号，ResultPut 为 NULL）、没有 SRAM 行缓冲；Sys 共用同一套的两份；
//   日志一份代码按核生成（行首 "video: rga<n> "）。中断使能不在作业里写：第一段的链与单元复位入口已写
//   INT_EN ← 0x3F3FCEEF
const RKG_VID_ENG_DESC RkgVidEngDescRga3_0 = {
  .Unit = RKG_VID_SUB_UNIT_RGA3, .PwrUnit = RKG_VID_UNIT_RGA3_0, .Window = RkgVidRga3_0Window,
  .Job = &RkgVidJobRga3,
  .SwitchDir = RkgVidRga3_0Switch, .UnitReset = RkgVidRga3_0EngUnitReset,
  .MaskOn = RkgVidRga3_0MaskOn, .MmuSnap = vidEngRga30MmuSnap, .RstLine = "video: rga0 engine reset",
  .RstWhyName = RkgVidProcRstWhyName, .RstPurgeWhy = vidProcRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqRga3IsrCount),
  .MmuCountOff = VID_RGA3_MMU_COUNT_OFF(0), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: rga0", .FaultDecode = vidEngRga30Fault,
  .UserSeqOff = 0ul, .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = FALSE, .NoWindow = vidEngRga30NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL,
  .ResultPut = NULL,
  .PfStatus = vidEngRga30PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogRga0, .Sys = &RkgVidEngSysRga3_0, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 二维加速的节点没有 SRAM
};

const RKG_VID_ENG_DESC RkgVidEngDescRga3_1 = {
  // RGA3 核 1："RGA3" 节点的第二引擎（主引擎核 0）。子单元号与作业描述都用核 0 的（同一 IP，写表与校验通用，
  //   RkgVidJobRga3 的每一笔都写引擎描述给的窗口）；窗口、一组 IOMMU、电源单元 RKG_VID_UNIT_RGA3_1、复位入口
  //   （video_rga3_hw.c 的 RkgVidRga3Reset 按核号入参）与故障/页错误读数都是核 1 自己的。VideoRgaCores 只选核 1 时
  //   核 0 的 Enable 为 0，不报 "RGA3" 节点、核 1 不收作业且按需下不上电（节点是否存在由主引擎决定）
  .Unit = RKG_VID_SUB_UNIT_RGA3, .PwrUnit = RKG_VID_UNIT_RGA3_1, .Window = RkgVidRga3_1Window,
  .Job = &RkgVidJobRga3,
  .SwitchDir = RkgVidRga3_1Switch, .UnitReset = RkgVidRga3_1EngUnitReset,
  .MaskOn = RkgVidRga3_1MaskOn, .MmuSnap = vidEngRga31MmuSnap, .RstLine = "video: rga1 engine reset",
  .RstWhyName = RkgVidProcRstWhyName, .RstPurgeWhy = vidProcRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqRga3IsrCount),
  .MmuCountOff = VID_RGA3_MMU_COUNT_OFF(1), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
  .MmuGroups = 1u,
  .LogWho = "video: rga1", .FaultDecode = vidEngRga31Fault,
  .UserSeqOff = 0ul, .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = FALSE, .NoWindow = vidEngRga31NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL,
  .ResultPut = NULL,
  .PfStatus = vidEngRga31PfStatus, .PfDirRead = vidPfDirV2One,
  .Log = &vidLogRga1, .Sys = &RkgVidEngSysRga3_1, .NodeEarly = RKG_VID_NODE_3D,
  .Rcb = NULL,                                 // 二维加速的节点没有 SRAM
};
