// video_av1_hw.c：AV1 解码单元（VDPU981）与它的 Verisilicon IOMMU 的硬件侧——AV1 的单元描述（RkgVidUnitDescAv1：步骤表、
//   快照表、两项判定与日志用的名字；序列回调、快照的读、上电与下电的入口都是 video_hw.c 的公共实现），上电链与下电链的
//   AV1 段（docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-EN 的 AV1 部分）、设备级空 VSI 目录的建立、复位
//   入口、中断分派，以及按需探测（Escape VIDEO_PROBE）单元 2 的探测体。位定义、判定与步骤表在 video_av1_calc.h 与
//   video_vsi_calc.h（纯逻辑，主机单测直接包含）。
//   上电链的 AV1 段（RkgVidAv1LifeUp，按需上电时由单元描述的 ChainUp 调用；开关在 RkgVidSwitchesRead 里读一次）：开关
//   VideoAv1 为 1 时先取 VDPU 公共段的引用（video_hw.c 的 RkgVidVdpuGet；vdec0 已占着时只置位、不产生写，运行时电源
//   单独为 AV1 上电而公共段没有使用者时由它执行公共段的上电表）→ 执行 AV1 上电表（RkgVidUnitPowerOn，含"能否为 AV1 上电"判定与回退）→ 重读快照做
//   "能否访问 AV1"判定 → 读 swreg0 核对 → swreg1 ← 0 → VSI 打开分页指向设备级空目录（vidAv1MmuDir：一张
//   PTA 页加一张清零的目录，都走 gem.c 的 4 GiB 以下取页入口）→ 清 VSI 的 0x384（打开分页之前残留的中断状态
//   作废）→ 置"AV1 在运行"（RkgVidUnitSetRunning，经同步例程）。任一步失败只按 RkgVidAv1UpFailPlan 反序关闭
//   AV1，写一行 E，vdec0 不受影响。
//   下电链的 AV1 段（RkgVidAv1LifeDown）：停单元 → 清"AV1 在运行"（经同步例程，关闭分页之前）→ 关闭 VSI 分页 →
//   AV1 下电表（RkgVidUnitPowerOff）→ 放 VDPU 公共段的引用（RkgVidVdpuPut：别的单元还占着时只清位、不产生写；
//   AV1 是最后一个使用者时——vdec0 已经断电而 AV1 仍上电，例如运行时电源先关了节点 1——执行公共段的下电表）→
//   两段都放好之后才计下电次数并写完成行。AV1 不持低速段。失败只把 AV1 标为失效，vdec0 的下电链仍然执行。
//   探测单元 2 的探测体夹在 video_hw.c 公共段的 vdec0 上电与下电之间：AV1 接在 vdec0 的上电之后、下电之前（PD_AV1 挂在
//   PD_VDPU 下，见 docs\video\platform\platform.md 的访问规则）。寄存器只在"能否访问 AV1"判定通过之后读，只读 Linux 在
//   同一状态下读过的寄存器（读数表见 video_av1_calc.h 的 RkgVidAv1ProbeReadOff）。日志行见
//   docs\video\platform\diagnostics\reference.md。AV1 的复位入口（RkgVidAv1Reset）的调用点是 vid_reset.c 的复位体
//   vidRecoverRun（经引擎 1 的描述）与探测的模式 2。
//   文件末尾是本单元的引擎适配段（从 vdec.c 迁来）：作业路径上按引擎不同的读数、日志行与引擎描述 RkgVidEngDescAv1。
// 文档：VID-PLAT-PWR、VID-MMU-VSI
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_eng.h"     // 引擎描述 RKG_VID_ENG_DESC、作业结构与日志表的类型，vdec 一族给适配函数的入口（文件末尾的适配段用）
#include "host_tblpage.h"    // RkgTablePageAllocBelow4G / RkgTablePageFree：设备级空 VSI 目录借表页缓存的 4 GiB 以下入口
#include "video_av1_calc.h"  // AV1 的判定、三张步骤表、链的失败阶段、中断位与探测的读数表（video_vsi_calc.h 由它带入）
#include "video_vsi_calc.h"  // RKG_VID_SP_VSI：VSI 窗口的执行器 Space、四张步骤表与它的寄存器偏移

// ---- AV1 的单元描述 ---------------------------------------------------------------------------------------------------
// 序列的四个回调、快照的读、判定拒绝的原因行、上电与下电的入口都是 video_hw.c 的公共实现（RkgVidSeqCb、
//   RkgVidUnitSnapRead、RkgVidUnitChkLog、RkgVidUnitPowerOn / RkgVidUnitPowerOff），本单元只给出描述：AV1 的三张步骤表只用
//   PMU 与 CRU，打开与关闭分页的表用 VSI 窗口（RKG_VID_SP_VSI）；解码器窗口不在任何步骤表里。状态在 GPU_VIDEO 的
//   Unit[RKG_VID_UNIT_AV1]，与 vdec0 互不连坐。上电链、下电链、复位入口与探测共用这一套；判定拒绝与读数无效共用一个
//   "只记第一次，原因变化时重写"的原因段（上电链成功、复位成功与探测整次成功清计数，下电链不清）。描述里的步骤表地址
//   与序列函数取自本文件：写前通知按地址认表（RkgVidSeqStepName）

static PCSTR const vidAv1SeqPowerOn = "av1-power-on";
static PCSTR const vidAv1SeqPowerOff = "av1-power-off";
static PCSTR const vidAv1SeqReset = "av1-reset";


static uint32_t
vidAv1CanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidAv1CanPowerOn(&S->Av1, Chk);
}

static uint32_t
vidAv1CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidAv1CanAccess(&S->Av1, Chk);
}

static uint32_t
vidAv1SeqUp (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  return RkgVidAv1SeqPowerOn(Cb, Ctx, Fail, Roll);
}

static uint32_t
vidAv1SeqDown (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  return RkgVidAv1SeqPowerOff(Cb, Ctx, Fail);
}

// 探测的三段在本文件末尾（"按需探测单元 2"一节）
static BOOLEAN vidAv1ProbeHaveWin(PGPU_DEVICE Dev);
static BOOLEAN vidAv1ProbeBody(PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                               rkgpu_esc_video_probe_out *Out);
static VOID    vidAv1ProbeAfter(PGPU_DEVICE Dev, rkgpu_esc_video_probe_out *Out);
// 单元描述里的两条链（运行时的节点 2 上电与下电）：实现在 RkgVidAv1LifeUp / LifeDown 之后
static BOOLEAN vidAv1ChainUp(PGPU_DEVICE Dev);
static BOOLEAN vidAv1ChainDown(PGPU_DEVICE Dev);

const RKG_VID_UNIT_DESC RkgVidUnitDescAv1 = {
  .Ix = RKG_VID_UNIT_AV1,
  .Tag = "av1 ", .Broken = "the av1 unit is marked broken",
  .SeqUp = "av1-power-on", .SeqDown = "av1-power-off", .SeqRoll = "av1-rollback",
  .ChkPowerOn = "av1 power-on", .ChkAccess = "av1 access", .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },
  .Names = RkgVidAv1SeqNames, .NameCount = RKG_VID_AV1_SEQ_NAMES,
  .SnapRegs = RkgVidAv1SnapRegs, .SnapCount = RKG_VID_AV1_SNAP_REGS,
  .CanPowerOn = vidAv1CanPowerOn, .CanAccess = vidAv1CanAccess,
  .SeqPowerOn = vidAv1SeqUp, .SeqPowerOff = vidAv1SeqDown,
  .ChainUp = vidAv1ChainUp, .ChainDown = vidAv1ChainDown,
  .Isr = RkgVidAv1Isr, .Dpc = RkgVidAv1Dpc, .LifeDown = RkgVidAv1LifeDown, .ReadCores = NULL,
  .SwName = RKG_VID_SW_AV1_REG_NAME, .SwNameA = "VideoAv1", .SwUnit = "the av1 unit",
  // VideoAv1 为 1 不代表这次一定上电：AV1 接在 vdec0 的上电链之后，链没有执行或失败时 AV1 不上电
  .SwOnWhen = "when the node is first used, after the vdec0 power-on chain", .SwDefaultOn = 1u,
  .ProbeVersion = 2u, .ProbeVdec0 = TRUE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_AV1, .ProbeHaveWin = vidAv1ProbeHaveWin, .ProbeBody = vidAv1ProbeBody,
  .ProbeAfter = vidAv1ProbeAfter,
};

// AV1 序列的上下文：Seq 是这一趟的序列名（av1-power-on / av1-power-off / av1-reset）
static VOID
vidAv1Ctx (RKG_VID_SEQ_CTX *C, PGPU_DEVICE Dev, PCSTR Seq)
{
  RkgVidSeqCtxInit(C, Dev, RKG_VID_UNIT_AV1, Seq, 0u);
}

// ---- 设备级空 VSI 目录（VID-MMU-VSI，做法在 design.md 的 VID-PLAT-PWR-EN 的 AV1 部分） --------------------------------
// 一张 PTA 页（PTA[0] 指向下面这张目录）加一张 1024 项全部无效的目录，各 4 KiB，都走 gem.c 的 4 GiB 以下取页
//   入口（RkgTablePageAllocBelow4G）——VSI 的目录项与 PTA 项只存 32 位物理地址，表页必须
//   在 4 GiB 以下，第 2 版表页的来源（目录都在 4 GiB 以上）不能复用。分配照 GPU 页表预留区叶表的做法（表页
//   缓存：写合并映射、发出前已清零），目录核对清零、写好 PTA[0] 之后只做一次 dsb sy——写合并映射的写不经过
//   数据缓存，打开分页之后硬件从内存读到的是清零后的目录与写好的 PTA[0]，两页此后不再改写。0x38C 收 PTA 页
//   的物理地址（Linux 与厂商都把 PTA 页的地址写进 TLB array base，目录的编码地址在 PTA[0] 里）。
//   分配不到时写一行 W（同一原因只在第一次写，之后计数），打开分页按失败处理，AV1 不上电。出参 Pta 是
//   0x38C 的写值（PTA 页的物理地址；分配器把页限制在 4 GiB 以下，低 32 位就是完整地址）。只在 PASSIVE 调用：
//   上电链持 CtlLock；复位入口的整卡复位那一支不持锁，独占由整卡复位的 HwGate 保证
static NTSTATUS
vidAv1MmuDir (struct _GPU_DEVICE *Dev, uint32_t *Pta)
{
  PVOID    DirCpu = NULL;
  ULONG64  DirPa = 0;
  PVOID    PtaCpu = NULL;
  ULONG64  PtaPa = 0;
  NTSTATUS St;
  uint32_t Ent;
  uint32_t Bad;
  uint32_t Val;

  *Pta = 0u;
  if (Dev->Vid->Av1PtaCpu != NULL) {
    *Pta = (uint32_t)Dev->Vid->Av1PtaPa;            // 已建立：给同一个 PTA 页（页建好之后不再改写）
    return STATUS_SUCCESS;
  }
  // 先目录后 PTA：PTA[0] 要写目录的物理地址。任何一步失败把已分配的页还回缓存，AV1 不上电
  St = RkgTablePageAllocBelow4G(Dev->Eng, &DirCpu, &DirPa);
  if (!NT_SUCCESS(St)) {
    Dev->Vid->Av1DirRefused++;
    if (Dev->Vid->Av1DirRefused == 1u) {            // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: av1 empty vsi directory refused: table page allocation failed 0x%08x", St);
    }
    return St;
  }
  Bad = RkgVidMmuDirEmpty((const uint32_t *)DirCpu);
  if (Bad != 0u) {                                 // 没有清零的目录不发给硬件：非 0 项会被当成有效目录项
    Val = ((const uint32_t *)DirCpu)[Bad - 1u];
    RkgTablePageFree(Dev->Eng, DirCpu, DirPa);
    GpuLog('E', "video: av1 empty vsi directory: entry %lu of the directory page is 0x%08x, not zero; "
           "paging not opened", (ULONG)Bad, Val);
    return STATUS_UNSUCCESSFUL;
  }
  St = RkgTablePageAllocBelow4G(Dev->Eng, &PtaCpu, &PtaPa);
  if (!NT_SUCCESS(St)) {
    Dev->Vid->Av1DirRefused++;
    if (Dev->Vid->Av1DirRefused == 1u) {
      GpuLog('W', "video: av1 empty vsi directory refused: table page allocation failed 0x%08x", St);
    }
    RkgTablePageFree(Dev->Eng, DirCpu, DirPa);
    return St;
  }
  if (RkgVidVsiPta(DirPa, &Ent) == 0u) {
    // 目录不在 4 GiB 以下（分配器的上限保证不会发生）：两页都还回，AV1 不上电
    RkgTablePageFree(Dev->Eng, PtaCpu, PtaPa);
    RkgTablePageFree(Dev->Eng, DirCpu, DirPa);
    GpuLog('E', "video: av1 empty vsi directory: the directory page at %016llx is not below 4 GiB; paging not opened",
           (unsigned long long)DirPa);
    return STATUS_UNSUCCESSFUL;
  }
  ((volatile uint32_t *)PtaCpu)[0] = Ent;          // WC 页的对齐 4 字节写：PTA[0] = 目录的编码地址
  GpuBarrier();                                    // dsb sy：目录的清零与 PTA[0] 先于 0x38C 的写可见
  Dev->Vid->Av1DirCpu = DirCpu;
  Dev->Vid->Av1DirPa = DirPa;
  Dev->Vid->Av1PtaCpu = PtaCpu;
  Dev->Vid->Av1PtaPa = PtaPa;
  GpuLog('I', "video: av1 empty vsi directory: pta at %016llx, directory at %016llx: 1024 entries, all invalid",
         (unsigned long long)PtaPa, (unsigned long long)DirPa);
  *Pta = (uint32_t)PtaPa;
  return STATUS_SUCCESS;
}

// ---- AV1 的上电链与下电链（design.md 的 VID-PLAT-PWR-EN 的 AV1 部分；调用点在 video_hw.c） ----------------------------
// 上电链由单元描述的 ChainUp 在 AV1 节点按需上电时调用，下电链在整设备下电时由 RkgVidLifeDown 调用（运行时下电走 ChainDown）。
//   全程 PASSIVE_LEVEL、持 CtlLock。AV1 的失败只标 AV1 自己（AV1 单元的 State），vdec0 的状态与"视频在运行"标志
//   不受影响，GPU 与显示不受影响；设备启动与回到 D0 不因此失败。

// AV1 的上电链：开关为 1 时执行上电表 → 能否访问 → 读 swreg0 → swreg1 ← 0 → VSI 打开分页（指向设备级空目录）
//   → 清 VSI 的 0x384 → 置"AV1 在运行"（经同步例程）。任一步失败按 RkgVidAv1UpFailPlan 反序关闭 AV1 并写一行 E
//   （标志置位是链的末步，失败回退都在它之前，回退不需要清标志）
VOID
RkgVidAv1LifeUp (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  uint32_t         CloseVsi;
  uint32_t         PowerOff;
  uint32_t         Pta;
  uint32_t         GotRef = 0u;                   // 1 = 第 0 步已取到公共段的引用（链失败时要在收尾放回去）
  uint32_t         Res;
  uint32_t         Stage = 0u;
  uint32_t         HwId;
  NTSTATUS         St;

  RtlZeroMemory(&Roll, sizeof(Roll));
  if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].Enable == 0u) {
    return;                                        // 开关为 0（缺省开，没有这个值时已按 1）：不为 AV1 上电
  }
  if (Dev->Vid->Av1On) {
    return;                                        // AV1 已在上电状态：重复的 D0 由 vdec0 的"已在运行"挡住，不会到这里
  }
  if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].State == RKG_VID_ST_BROKEN) {
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].BrokenRefused++;
    if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].BrokenRefused == 1u) {         // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: av1 power-on chain skipped: state is broken since the last failed sequence");
    }
    return;
  }
  if (Dev->Vid->HaveAv1 == FALSE || Dev->Vid->HaveAv1Mmu == FALSE) {
    // 两块窗口没有映射齐（旧表或映射失败）：第 3 步起都要访问窗口，不为一次必然失败的链上电。
    //   原因行只在第一次写，之后计数（与 vidWinOk 的原因行同一记法）
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].WinRefused++;
    if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].WinRefused == 1u) {
      GpuLog('W', "video: av1 window is not mapped (decoder %p, vsi %p); the av1 power-on chain is skipped",
             Dev->Vid->Av1, Dev->Vid->Av1Mmu);
    }
    return;
  }
  // 0：取 VDPU 公共段的引用（上电链开头取引用）。vdec0 已占着时只置位、不产生写；掩码为 0（运行时电源单独为 AV1
  //    上电而 vdec0 已断电）时由 RkgVidVdpuGet 判定并执行公共段的上电表。公共段上电失败时整条不执行，与"vdec0 失败时
  //    AV1 不上电"同一规则。拒绝与失败的原因行由 RkgVidVdpuGet 写
  Res = RkgVidVdpuGet(Dev, RKG_VID_UNIT_AV1, &Fail, &Roll);
  if (Res != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: av1 power-on chain skipped: the vdpu common segment is not available (res %u)", Res);
    return;
  }
  GotRef = 1u;
  // 1：AV1 的上电表（"能否为 AV1 上电"判定拒绝与序列失败各自写了 W/E 行；序列失败时入口已按切片回退到断电）
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_AV1, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = RKG_VID_AV1_UP_STAGE_PWRSEQ;
    goto Unwind;
  }
  // 2：重读快照做"能否访问 AV1"判定（不通过时不读 AV1 与 VSI 的任何寄存器，写行与判定拒绝共用原因段）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_AV1, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_AV1, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = RKG_VID_AV1_UP_STAGE_ACCCHK;
    goto Unwind;
  }
  // 3：读 swreg0 核对不为 0 与 0xFFFFFFFF（与探测模式 1 的读数判定同一判据，开发板判据第 2 步用同一期望）
  HwId = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1 +
                           RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off));
  if (HwId == 0u || HwId == 0xFFFFFFFFu) {
    RkgVidChkFail(&Chk, 1u, RKG_VID_SP_AV1DEC,
                  RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off, HwId);
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_AV1, "av1 power-on chain read", &Chk);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_AV1_UP_STAGE_READ;
    goto Unwind;
  }
  // 4：swreg1 ← 0（启动与中断状态清零：上电后的残留不可知，厂商的 ISR 也在读它之后写 0 清源）。写之前写一行 D：
  //    读视频寄存器出错时整机可能停止响应（D 行进内存日志环是排障线索）。运行时电源触发的第 2 次起的切换不写这一行
  //    （这条 D 行不经过执行器的 Quiet）；D 行后的落盘走 RkgVidPersistForSeq（判据 RkgVidSeqSyncPersist）：运行期
  //    按需切换（含第 1 次）只叫醒落盘线程，冷启动、探针、失败回退与复位照常同步写穿
  if (RkgVidSeqQuiet(Dev) == 0u) {
    GpuLog('D', "video: av1-power-on av1dec 0x%03x <= 0x%08x", (ULONG)RKG_VID_AV1_SW1, 0u);
    RkgVidPersistForSeq(Dev);                    // 运行期按需切换（含第 1 次）：保留 D 行，只叫醒落盘线程
  }
  WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1 + RKG_VID_AV1_SW1), 0u);
  // 5：VSI 打开分页，指向设备级空目录（目录建立失败时写原因，AV1 不上电）
  St = vidAv1MmuDir(Dev, &Pta);
  if (!NT_SUCCESS(St)) {
    Stage = RKG_VID_AV1_UP_STAGE_VSIDIR;
    goto Unwind;
  }
  vidAv1Ctx(&Ctx, Dev, vidAv1SeqPowerOn);                      // 打开分页的 D 行与失败行用 av1-power-on 前缀
  if (RkgVidVsiOn(&RkgVidSeqCb, &Ctx, Pta, &Fail) == 0u) {
    RkgVidSeqLogFail("av1-power-on", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_AV1_UP_STAGE_MMU;
    goto Unwind;
  }
  // 6：清 VSI 的中断状态（0x384 ← 0）：打开分页之前残留的位作废。VSI 没有屏蔽寄存器，标志置位之后 ISR 会读
  //    0x384 与 0x380；先把旧状态清掉再置标志，ISR 认领的第一路中断一定是标志置位之后到来的。走 MMIO 写回调
  //    （写前 D 行与落盘与步骤表的写同一格式）
  RkgVidSeqCb.Wr(&Ctx, RKG_VID_SP_VSI, RKG_VID_VSI_STATUS, 0u);
  // 7：置"AV1 在运行"：经同步例程改（与 ISR 互斥）。此后 ISR 才会读 AV1 与 VSI 的寄存器；"分页开着而标志为假"
  //    的窗口（其间到来的中断不被认领，电平线保持，标志置位后的第一次 ISR 认领并清源）到此关闭，先后见
  //    interrupts/design.md 的 AV1 一节与 video_av1_calc.h 的 RkgVidAv1IrqOrderStep
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_AV1, TRUE);
  Dev->Vid->Av1On = TRUE;                           // 电源状态：下电链据此先关 AV1（ISR 的门控不用它）
  // VID-ENG-RST：引擎 1 的超时定时器、DPC 与复位工作项在这里建立（AV1 单独下电节点 2 时不牵连仍在运行的 vdec0
  //   的设施）。这两个
  //   函数不写寄存器，移动不改变写序。必须在"AV1 在运行"之后：工作项与 DPC 只在标志为真时动硬件
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_AV1);
  Dev->Vid->Unit[RKG_VID_UNIT_AV1].UpCount++;
  Dev->Vid->Unit[RKG_VID_UNIT_AV1].CheckRefused = 0u;                   // 判定拒绝与读数无效共用的原因段在这里结束
  GpuLog('I', "video: av1 power-on chain done: hwid 0x%08x (chains up %lu, down %lu)",
         HwId, Dev->Vid->Unit[RKG_VID_UNIT_AV1].UpCount, Dev->Vid->Unit[RKG_VID_UNIT_AV1].DownCount);
  return;

Unwind:
  // 失败只关 AV1：按 RkgVidAv1UpFailPlan 反序关闭（关闭分页 → 下电表），vdec0 不受影响
  RkgVidAv1UpFailPlan(Stage, &CloseVsi, &PowerOff);
  GpuLog('E', "video: av1 power-on chain failed at stage %lu (0x%08x): turning the av1 unit off again "
         "(close vsi %lu, power off %lu)", (ULONG)Stage, St, (ULONG)CloseVsi, (ULONG)PowerOff);
  if (CloseVsi != 0u) {
    vidAv1Ctx(&Ctx, Dev, vidAv1SeqPowerOff);
    if (RkgVidVsiOff(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
      RkgVidSeqLogFail("av1-power-off", &Fail);    // 一笔写、没有读回核对：不会失败，写行只为口径完整
    }
  }
  if (PowerOff != 0u) {
    if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_AV1, 0u, &Fail))) {
      GpuLog('E', "video: av1 power-on chain unwind: the power-off sequence failed; the av1 unit stays broken");
      return;                                    // AV1 可能仍上着电：公共段的引用留着（掩码里保持 AV1 的位），
                                                 //   vdec0 的下电按"公共段还有使用者"走 vdec0 段的下电表
    }
  }
  if (GotRef != 0u && Roll.Step == 0u) {
    (VOID)RkgVidVdpuPut(Dev, RKG_VID_UNIT_AV1, &Fail);   // AV1 已关回断电：引用放回去（回退失败、电源不明时留着）
  }
}

// AV1 的下电链：清引擎 1 的队列（等"正在写寄存器的那一次启动"归 0，被中止的作业按失败上报；清掉了已经启动的队首
//   或引擎 1 还有扣留时先复位 AV1，vid_reset.c 的 RkgVidEngPowerDownStop）→ 清"AV1 在运行"（经同步例程）→ 关闭 VSI 分页 →
//   还引擎 1 的扣留 → AV1 的下电表 → 放公共段 → 计下电次数并写完成行。完成行与计数只在公共段也放好之后才成立：放引用
//   失败时引用位已清而 PD_VDPU 可能仍上着电，写一行 E 并把 AV1 标为失效，不让下一次上电在电源状态不明时执行。
//   失败只标 AV1 自己失效，vdec0 的下电链仍然执行。复位失败时不关分页、不下电。Av1On 为假
//   （没有上电，或窗口已经解除映射——两块 AV1 窗口与 vdec0 窗口一起解映射）时一笔寄存器都不写，多个调用点重复调用
//   是安全的（照 vdec0 下电链的同一规则）
VOID
RkgVidAv1LifeDown (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t         Res;
  NTSTATUS         St;

  // VID-ENG-RST：引擎 1 的超时定时器与复位工作项由本链停（单独下电节点 2 时不牵连仍在运行
  //   的 vdec0 的设施）。RkgVidLifeDown 在它的函数开头已经停过，以"停止中"为判据跳过第二次。停在"AV1 是否已
  //   上电"的分支之前：上一次上电留下的工作项可能还排着
  if (InterlockedCompareExchange(&Dev->Vid->Eng[RKG_VID_ENGINE_AV1].VidRstStopping, 0, 0) == 0) {
    RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_AV1);
  }
  if (Dev->Vid->Av1On == FALSE || Dev->Vid->HaveAv1 == FALSE || Dev->Vid->HaveAv1Mmu == FALSE) {
    Dev->Vid->Av1On = FALSE;                        // 实际是否仍上电由下一次"能否为 AV1 上电"的判定核对
    return;
  }
  Dev->Vid->Av1On = FALSE;                          // 电源状态先清：之后的失败不再重入
  // 节点 2 的作业先清掉，再清"AV1 在运行"：清队列等"正在写寄存器的那一次启动"归 0（VidJobStartRef），被中止的
  //   作业按失败上报完成。顺序不能反：先关分页再清队列时，队首可能还在按 VSI 的 PTA 访存，而清队列要等的那一次
  //   启动可能正在写 0x38C。清掉的若是已经启动的队首，单元可能还在执行它：先复位 AV1（复位入口进入时标志为真，
  //   成功后置回），再往下关分页。整设备下电（RkgVidLifeDown）随后还清一次全部引擎的队列，那时引擎 1 的队列已经
  //   空了；运行时的节点 2 下电只清这一次。
  if (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_AV1, "av1 power off") == RKG_VID_DOWN_FAIL) {
    // 原因行已写。复位入口的"能否访问 AV1"判定拒绝时一笔不写、标志与状态都不动（不标失效）：单元仍带电、分页仍开，
    //   Av1On 却已清掉。在这里补标失效，下电完成的回答随之为否；不补时节点回答已下电，此后的下电链见 Av1On 为假也
    //   不再进入
    if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_AV1);
    }
    return;
  }
  // 清"AV1 在运行"：经同步例程改（与 ISR 互斥），返回之后在途的 ISR 已经读完并返回，此后 ISR 不再读 AV1 与 VSI
  //   的寄存器，关闭分页与下电不与它交错。VSI 没有屏蔽寄存器，"分页开着而标志为假"的窗口
  //   里到来的中断不被认领，源由下电清掉；先后见 interrupts/design.md 的 AV1 一节
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_AV1, FALSE);
  vidAv1Ctx(&Ctx, Dev, vidAv1SeqPowerOff);                     // 关闭分页与下电表的 D 行用 av1-power-off 前缀
  if (RkgVidVsiOff(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("av1-power-off", &Fail);
  } else {
    // VSI 分页已关：AV1 不会再按扣住的 VSI 影子访存，还引擎 1 的扣留
    RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_AV1);
  }
  St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_AV1, 0u, &Fail);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: av1 power-off chain: the power-off sequence failed 0x%08x; the av1 unit stays broken", St);
    return;
  }
  // 5：放 VDPU 公共段的引用（AV1 不持低速段，收尾只有这一段）。别的单元（vdec0、vdec1 等）还占着时掩码不变 0，只清 AV1
  //    的位、不产生写；AV1 是最后一个使用者时（vdec0 已经断电而 AV1 仍上电：运行时电源可以先单独关掉节点 1，整设备下电
  //    也可能先走这一句而 vdec0 已不在运行）掩码变 0，执行公共段的下电表（PD_VDPU 断电）。失败：引用位已清而 PD_VDPU
  //    可能仍上着电，公共段的下电表失败时 RkgVidVdpuPut 已把 AV1 标为失效并写了 E 行，其余情形在这里补标
  RtlZeroMemory(&Fail, sizeof(Fail));
  Res = RkgVidVdpuPut(Dev, RKG_VID_UNIT_AV1, &Fail);
  if (Res != RKG_VID_SEQ_DONE) {
    GpuLog('E', "video: av1 power-off chain: releasing the common segment failed (result %lu); the vdpu reference "
           "bit is cleared while the common segment may still be powered and the av1 unit is marked broken until "
           "the device restarts", (unsigned long)Res);
    if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].State != RKG_VID_ST_BROKEN) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_AV1);
    }
    return;
  }
  // 下电表与公共段都放好之后才计下电次数并写完成行：完成行与 down 计数只在这时成立，失败的那几支写到 E 行为止
  Dev->Vid->Unit[RKG_VID_UNIT_AV1].DownCount++;
  // I 行带中断的各计数（对照 vdec0 下电链的同一做法）：isr 与 dpc 是 ISR 认领与 DPC 处理 AV1 中断的次数，
  //   swreg1 的八个数按 video_av1_calc.h 的 RkgVidAv1StBitNo 的顺序（原始中断、完成、总线错、缓冲空、ASO 错、
  //   码流错、slice、超时），vsi 的三个数按 0x384 的 bit0～bit2
  GpuLog('I', "video: av1 power-off chain done (chains up %lu, down %lu; irq isr %lu dpc %lu; swreg1 %lu %lu %lu %lu "
         "%lu %lu %lu %lu; vsi %lu %lu %lu)",
         Dev->Vid->Unit[RKG_VID_UNIT_AV1].UpCount, Dev->Vid->Unit[RKG_VID_UNIT_AV1].DownCount, Dev->Vid->IrqAv1IsrCount,
         Dev->Vid->IrqAv1DpcCount,
         Dev->Vid->IrqAv1Count[0], Dev->Vid->IrqAv1Count[1], Dev->Vid->IrqAv1Count[2], Dev->Vid->IrqAv1Count[3],
         Dev->Vid->IrqAv1Count[4], Dev->Vid->IrqAv1Count[5], Dev->Vid->IrqAv1Count[6], Dev->Vid->IrqAv1Count[7],
         Dev->Vid->IrqAv1MmuCount[0], Dev->Vid->IrqAv1MmuCount[1], Dev->Vid->IrqAv1MmuCount[2]);
}

// 单元描述里的两条链（运行时的节点 2 上电与下电）：调用整条链并按单元的实际状态回答。上电完成 = Av1On 为真；下电
//   完成 = Av1On 为假且单元没有标为失效（链里的失败会把 AV1 标为失效，State 在设备重新启动之前保持）
static BOOLEAN
vidAv1ChainUp (PGPU_DEVICE Dev)
{
  RkgVidAv1LifeUp(Dev);
  return (Dev->Vid->Av1On != FALSE) ? TRUE : FALSE;
}

static BOOLEAN
vidAv1ChainDown (PGPU_DEVICE Dev)
{
  RkgVidAv1LifeDown(Dev);
  return ((Dev->Vid->Av1On == FALSE) && (Dev->Vid->Unit[RKG_VID_UNIT_AV1].State != RKG_VID_ST_BROKEN)) ? TRUE : FALSE;
}

// ---- AV1 的复位（VID-PLAT-RST，docs\video\platform\reset\design.md 的 AV1 一节）----------------------------------------
// 复位的硬件入口。次序：两块窗口与"能否访问 AV1"判定（不通过时不写任何寄存器，标志不动）→ 进入时"AV1 在运行"
//   为真则先经同步例程清标志（复位表拉住复位线的 5 µs 之内与 VSI 关闭分页之后，ISR 都不得读两块窗口）→ 复位表
//   （RkgVidAv1SeqReset，第 2～4 步失败时表内先撤销复位线一次，第 1～4 步失败时再撤销空闲请求一次）→ 读 swreg0
//   核对不为 0 与 0xFFFFFFFF（单元没有回到可编程状态按失败处理）→ swreg1 ← 0 → VSI 关闭分页（0x388 ← 0）→ 打开
//   分页指向设备级空目录 → 清 VSI 的
//   0x384（打开分页之前残留的中断状态作废，与上电链第 6 步同一口径，保持"标志为真时分页必已打开且 0x384 已清"
//   的不变量）→ 进入时标志为真且全部成功时经同步例程把标志置回。
//   复位表、swreg0 核对与 VSI 打开分页失败把 AV1 标为失效并保持标志为假：单元状态不明，ISR 不再读两块窗口
//   （读可能挂总线），两路中断无人认领时由内核屏蔽该中断路；本次加载期间不再为 AV1 上电（上电链入口拒绝），vdec0
//   不受影响。复位失败不反序下电：对状态不明的单元少写为妙，电源状态由下一次"能否为 AV1 上电"的判定核对（与
//   探测的口径相同）。设备级空 VSI 目录的表页分配失败不标失效：那是主机的资源问题，不是单元的故障（对照 vdec0
//   的硬复位，vidMmuDir 失败只返回分配状态）；此时分页已关闭、标志为假，下一次复位或上电重试。
//   调用点：vid_reset.c 的复位体 vidRecoverRun 在清完引擎 1 的队列之后经引擎 1 的描述调用——节点 2 的单引擎复位、作业
//   超时与页错误持 CtlLock，整卡复位那一支不持 CtlLock、独占由整卡复位的 HwGate 保证；探测单元 2 的模式 2（持 CtlLock，进入时标志为假，全程不置标志）。进入时"AV1 在运行"
//   为假（探测）则全程不置标志。PASSIVE_LEVEL。出参 Fail 填复位表或 VSI 打开分页的失败步、Chk 填"能否访问 AV1"
//   判定的拒绝项（探测把失败点填进 Escape 出参），都可为 NULL。返回值：
//   STATUS_SUCCESS                复位与 VSI 分页的重新打开完成（Av1RstCount 加一）
//   STATUS_DEVICE_NOT_READY       窗口没有映射齐（两个出参都不填），或"能否访问 AV1"判定不通过（Chk 填项）
//   STATUS_IO_DEVICE_ERROR        复位表失败（Fail 填失败步）、swreg0 核对不通过（Fail.Step 为 1、Space 为解码器
//                                 窗口、Off 为 0x000、Last 为读数）或 VSI 打开分页失败（Fail 填失败步）；AV1 已
//                                 标为失效
//   <分配器的返回值>              设备级空 VSI 目录的表页分配失败（两个出参都不填；AV1 的 State 不动）
// 复位阶段的失败把 AV1 标为"失效"（RkgVidUnitBroken）：单元停在哪里不知道，ISR 不再读两块窗口；本次加载期间不再为
//   AV1 上电（上电与下电的入口按单元的 State 拒绝）。vdec0 与 GPU 不受影响。读写状态通常都在 CtlLock 内；整卡复位那一支
//   不持锁，独占由整卡复位的 HwGate 保证（与 vdec0 同一规则）
NTSTATUS
RkgVidAv1Reset (struct _GPU_DEVICE *Dev, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      ChkLoc;
  RKG_VID_SEQ_FAIL FailRst;
  BOOLEAN          WasRunning;
  uint32_t         Kind;
  uint32_t         Pta;
  uint32_t         HwId;
  NTSTATUS         St;

  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Chk != NULL) {
    RtlZeroMemory(Chk, sizeof(*Chk));
  }
  if (Dev->Vid->Av1 == NULL || Dev->Vid->Av1Mmu == NULL ||
      Dev->Vid->HaveAv1 == FALSE || Dev->Vid->HaveAv1Mmu == FALSE) {
    Dev->Vid->Unit[RKG_VID_UNIT_AV1].WinRefused++;
    if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].WinRefused == 1u) {   // 同一原因只在第一次写行，之后只计数（与上电链的跳过共用计数）
      GpuLog('W', "video: av1 reset refused: the av1 window is not mapped (decoder %p, vsi %p)",
             Dev->Vid->Av1, Dev->Vid->Av1Mmu);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_AV1, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_AV1, NULL, &Snap, &ChkLoc)) {
    if (Chk != NULL) {
      *Chk = ChkLoc;
    }
    return STATUS_DEVICE_NOT_READY;
  }
  WasRunning = Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running;
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_AV1, FALSE);             // 经同步例程清：在途的 ISR 读完之后才动寄存器
  }
  GpuLogPersist();                               // 序列开始前落盘
  vidAv1Ctx(&Ctx, Dev, vidAv1SeqReset);
  RtlZeroMemory(&FailRst, sizeof(FailRst));
  if (RkgVidAv1SeqReset(&RkgVidSeqCb, &Ctx, &FailRst) == 0u) {
    RkgVidSeqLogFail("av1-reset", &FailRst);
    if (Fail != NULL) {
      *Fail = FailRst;
    }
    GpuLog('E', "video: av1 reset failed; the av1 unit is marked broken until the device restarts");
    Kind = RkgVidAv1RstKind(&FailRst);           // 复位表失败的失败点都在 PMU 或 CRU
    if (RkgVidAv1RstMarksBroken(Kind) != 0u) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_AV1);
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  // 读 swreg0 核对（与上电链第 3 步、探测模式 1 的读数判定同一判据）：复位没有把单元带回可编程状态按失败处理
  HwId = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1 +
                           RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off));
  if (HwId == 0u || HwId == 0xFFFFFFFFu) {
    RkgVidChkFail(&ChkLoc, 1u, RKG_VID_SP_AV1DEC,
                  RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off, HwId);
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_AV1, "av1 reset read", &ChkLoc);
    if (Fail != NULL) {
      Fail->Step = 1u;                           // 探测的出参按复位阶段的核对项填：项 1（swreg0）
      Fail->Space = RKG_VID_SP_AV1DEC;
      Fail->Off = RkgVidAv1ProbeReadOff[RKG_VID_AV1_PROBE_READ_HWID].Off;
      Fail->Last = HwId;
    }
    GpuLog('E', "video: av1 reset failed; the av1 unit is marked broken until the device restarts");
    Kind = RKG_VID_AV1_RST_FAIL_READ;             // 解码器窗口：复位之后的 swreg0 核对
    if (RkgVidAv1RstMarksBroken(Kind) != 0u) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_AV1);
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  // swreg1 ← 0（启动与中断状态清零）。写之前落盘，与上电链第 4 步同一格式
  GpuLog('D', "video: %s av1dec 0x%03x <= 0x%08x", Ctx.Seq, (ULONG)RKG_VID_AV1_SW1, 0u);
  GpuLogPersist();
  WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1 + RKG_VID_AV1_SW1), 0u);
  // VSI 关闭再打开分页（设备级空目录）：复位线覆盖整个单元的总线接口，VSI 的分页状态随之作废。关闭是一笔写、
  //   没有读回核对，不会失败
  (VOID)RkgVidVsiOff(&RkgVidSeqCb, &Ctx, &FailRst);
  St = vidAv1MmuDir(Dev, &Pta);
  if (!NT_SUCCESS(St)) {
    return St;                                   // 表页分配失败：分页已关闭、标志为假，AV1 的 State 不动
  }
  if (RkgVidVsiOn(&RkgVidSeqCb, &Ctx, Pta, &FailRst) == 0u) {
    RkgVidSeqLogFail("av1-reset", &FailRst);
    if (Fail != NULL) {
      *Fail = FailRst;                           // 先取出失败点，再执行不会失败的关闭
    }
    Ctx.Seq = vidAv1SeqPowerOff;
    (VOID)RkgVidVsiOff(&RkgVidSeqCb, &Ctx, &FailRst);   // 分页状态不明：先写 0x388 ← 0（不会失败）
    GpuLog('E', "video: av1 reset failed; the av1 unit is marked broken until the device restarts");
    Kind = RkgVidAv1RstKind(&FailRst);           // VSI 窗口：分页的重新打开
    if (RkgVidAv1RstMarksBroken(Kind) != 0u) {
      RkgVidUnitBroken(Dev, RKG_VID_UNIT_AV1);
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  // 清 VSI 的中断状态（0x384 ← 0）：打开分页之前残留的位作废。走 MMIO 写回调（写前 D 行与落盘与步骤表同一格式）
  RkgVidSeqCb.Wr(&Ctx, RKG_VID_SP_VSI, RKG_VID_VSI_STATUS, 0u);
  if (WasRunning) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_AV1, TRUE);              // 经同步例程置回：此后 ISR 才恢复读两块窗口
  }
  Dev->Vid->Av1RstCount++;
  GpuLog('I', "video: av1 reset done: hwid 0x%08x", HwId);
  return STATUS_SUCCESS;
}

// ---- 中断分派（VID-PLAT-IRQ，docs\video\platform\interrupts\design.md 的 AV1 一节）------------------------------------
// AV1 的两路电平中断（VDPU981 的 SPI 108 与 VSI 的 SPI 109）进 GPU 的同一个 ISR：由 video_hw.c 的 RkgVidIsrAll 按
//   RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidAv1Isr，排在 vdec0 的分支（RkgVidIsr）之后；RkgVidDpcAll 按
//   RkgVidDpcOrder 经 Dpc 槽调用 RkgVidAv1Dpc，排在 RkgVidDpc 之后。ISR 只在"AV1 在运行"为真时
//   读寄存器：读解码器窗口的 swreg1（RKG_VID_AV1_SW1），认领位（bit8 或 bit12～bit18，RkgVidAv1IrqClaim）非 0
//   时写 swreg1 ← 0 清源（厂商的 ISR 读 0x004 后写 0，主线写 swreg1 ← 0）；读 VSI 的 0x384，低 3 位非 0 时读
//   0x380 记故障 IOVA、写 0x384 ← 0 清源（判读与 RkgVidVsiFault 同一口径）。VSI 没有屏蔽寄存器，中断的开关只有
//   上电链、下电链里标志与分页的先后（video_av1_calc.h 的 RkgVidAv1IrqOrderStep 是它的书面形式）。

// ISR 的 AV1 分支（design.md 的 AV1 一节）：标志为假或两块窗口没有映射齐时立即返回 FALSE、不读寄存器；认领时
//   清源、原子记位、排 DPC。不加锁、不等待、不分配、不写日志。多个 CPU 可能并发进入，待处理位与计数都用
//   Interlocked 操作
BOOLEAN
RkgVidAv1Isr (PGPU_DEVICE Dev)
{
  uint32_t Sw1;
  uint32_t Ist;
  uint32_t Claimed = 0u;

  if (Dev->Vid->Unit[RKG_VID_UNIT_AV1].Running == FALSE || Dev->Vid->Av1 == NULL || Dev->Vid->Av1Mmu == NULL) {
    return FALSE;                                  // AV1 没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  Sw1 = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1 + RKG_VID_AV1_SW1));
  if (RkgVidAv1IrqClaim(Sw1) != 0u) {
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1 + RKG_VID_AV1_SW1), 0u);   // 清源：撤掉电平线
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendAv1, (LONG)Sw1);
    Claimed = 1u;
  }
  Ist = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1Mmu + RKG_VID_VSI_STATUS));
  if ((Ist & RKG_VID_VSI_IRQ_MASK) != 0u) {
    // IrqAv1Iova 是 ISR 直接写的一格：两次中断交错时 DPC 可能把 A 次的 0x384 读数与 B 次的地址配在一起。这个数
    //   只用于日志与计数，配对错位不影响清源（对照 vdec0 的 IrqIova）
    Dev->Vid->IrqAv1Iova = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1Mmu + RKG_VID_VSI_EXC));
    WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1Mmu + RKG_VID_VSI_STATUS), 0u);
    InterlockedOr((volatile LONG *)&Dev->Vid->IrqPendAv1Mmu, (LONG)Ist);
    Claimed = 1u;
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 两处都是 0：不是 AV1 的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqAv1IsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// DPC 的 AV1 分支（design.md 的 AV1 一节）：取走待处理位、解码、按原因写日志与计数，最后把同一份位交给
//   RkgVidAv1JobDpc（判定、上报与启动下一个作业；启动作业会写 AV1 寄存器）。swreg1 的八个解码项与 VSI 的三个状态位
//   各有自己的计数，同一项只在第一次写行，之后只加计数。本函数自己不读视频寄存器、不持 HwRundown。DPC 可被重复排队
//   并在另一个 CPU 上并发执行，因此计数与"已写过"标志都用 Interlocked 操作（对照 RkgVidDpc）
VOID
RkgVidAv1Dpc (PGPU_DEVICE Dev)
{
  RKG_VID_VSI_FAULT F;
  uint32_t          Idx[RKG_VID_AV1_ST_COUNT];
  uint32_t          N;
  uint32_t          I;
  LONG              Sw1;
  LONG              Ist;

  Sw1 = InterlockedExchange((volatile LONG *)&Dev->Vid->IrqPendAv1, 0);
  if (Sw1 != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqAv1DpcCount);
    N = RkgVidAv1StBits((uint32_t)Sw1, Idx);
    for (I = 0u; I < N; I++) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqAv1Count[Idx[I]]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqAv1Shown[Idx[I]], 1, 0) == 0) {
        // 名称与级别取 video_av1_calc.h 的表：正常完成也会置起的两项（原始中断位与完成位）走 D 级，六个错误位走 E 级
        GpuLog(RkgVidAv1StLevel(Idx[I]),
               "video: av1 status bit %lu (%s) set, swreg1 = 0x%08x (first time; later ones are only counted)",
               (ULONG)RkgVidAv1StBitNo[Idx[I]], RkgVidAv1StName[Idx[I]], (uint32_t)Sw1);
      }
    }
  }
  Ist = InterlockedExchange((volatile LONG *)&Dev->Vid->IrqPendAv1Mmu, 0);
  if (Ist != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqAv1DpcCount);
    RkgVidVsiFault((uint32_t)Ist, Dev->Vid->IrqAv1Iova, &F);
    for (I = 0u; I < RKG_VID_AV1_MMU_KINDS; I++) {
      if (((F.Kind >> I) & 1u) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqAv1MmuCount[I]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqAv1MmuShown[I], 1, 0) == 0) {
        GpuLog('E', "video: av1 vsi status bit %lu set at iova 0x%08x (0x384 = 0x%08x; first time, later ones are "
               "only counted)", (ULONG)I, F.Iova, F.Status);
      }
    }
  }
  // 同一份待处理位交给按引擎的判定（swreg1 与 VSI 的三个状态位，后者映射为页错误）：计数与"只写第一次"在上面，
  //   判定、上报与启动下一个作业在 vdec.c 的 RkgVidAv1JobDpc
  RkgVidAv1JobDpc(Dev, (uint32_t)Sw1, (uint32_t)Ist);
}

// ---- 按需探测单元 2（Escape VIDEO_PROBE，出参 rkgpu_esc_video_probe_out）--------------------------------------------------------
// 单元 2 的探测由 video_hw.c 的 RkgVidProbe 按 AV1 的描述分发（ProbeVdec0 为 TRUE）：公共段做入口校验、没有窗口与"视频
//   在运行"两种拒绝、vdec0 的整张上电表（含它的判定与回退）、vdec0 的下电表与快照，本文件的探测体夹在 vdec0 的上电与
//   下电之间——AV1 接在 vdec0 的上电之后、下电之前（PD_AV1 挂在 PD_VDPU 下，见 docs\video\platform\platform.md 的访问
//   规则），所以两个单元的下电按上电的相反次序。
//   模式 0：AV1 的上电（三个单元同一个入口 RkgVidUnitPowerOn：AV1 失效时拒绝、"能否为 AV1 上电"判定、上电表与回退，回退
//   也失败时标失效），随即 AV1 的下电（RkgVidUnitPowerOff，失败时标失效），不访问 AV1 与 VSI 窗口。模式 1：中间加"能否访问
//   AV1"判定（用上电后的 AV1 快照，不通过时不读、整条下电），通过后先落盘再读 5 个寄存器（video_av1_calc.h 的
//   RkgVidAv1ProbeReadOff 表，只读不写），读数进出参并判定有效性。模式 2：判定之后先执行 AV1 的复位与 VSI 分页的关闭再打开
//   （RkgVidAv1Reset，复位失败不读数），再读 5 个寄存器，读数之后关闭 VSI 分页，再整条下电——与单元 0 模式 2 的"复位、读、
//   关闭分页"同一形状。AV1 的判定拒绝与读数无效共用 AV1 单元的原因段（与上电链、下电链、复位入口共用，上电链成功与探测
//   整次成功清计数，下电链不清）。模式 2 的复位失败把 AV1 标为"失效"（复位入口的规则）；随后的 AV1 下电照常执行下电表
//   （RKG_VID_PWR_EVEN_BROKEN：同一次探测里刚上电的单元，下电表的写与标失效之前相同）

// 读模式 1 的 5 个寄存器（video_av1_calc.h 的 RkgVidAv1ProbeReadOff 表）：读数原样放进 Vals 供调用者填出参与
//   判定。调用前提："能否访问 AV1"判定已通过，第一笔读之前已落盘。只读，不写 AV1 与 VSI 窗口内的任何寄存器
static VOID
vidAv1ReadRegs (PGPU_DEVICE Dev, uint32_t *Vals)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_AV1_PROBE_READ_COUNT; I++) {
    Vals[I] = (RkgVidAv1ProbeReadOff[I].Win == RKG_VID_SP_AV1DEC)
              ? READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1 + RkgVidAv1ProbeReadOff[I].Off))
              : READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1Mmu + RkgVidAv1ProbeReadOff[I].Off));
  }
}

// 模式 1、2 要读写 AV1 与 VSI 的寄存器：两块窗口都必须已映射（启动设备时定死，之后不变）
static BOOLEAN
vidAv1ProbeHaveWin (PGPU_DEVICE Dev)
{
  return (Dev->Vid->HaveAv1 != FALSE && Dev->Vid->HaveAv1Mmu != FALSE) ? TRUE : FALSE;
}

// 模式 2 的复位：RkgVidAv1Reset 内部先重读快照做"能否访问 AV1"判定，不通过时一笔寄存器都不写。失败阶段：判定拒绝为 11
//   （与模式 1 的判定拒绝同一档），复位表与 swreg0 核对为 15，VSI 重新打开分页为 16，目录的表页分配失败没有失败步（出参
//   只写阶段）。返回 TRUE = 复位成功、分页已重新打开（读数之后要关闭）
static BOOLEAN
vidAv1ProbeReset (PGPU_DEVICE Dev, rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_CHK      Chk;
  NTSTATUS         Rs;
  uint32_t         Kind;

  Rs = RkgVidAv1Reset(Dev, &Fail, &Chk);
  if (NT_SUCCESS(Rs)) {
    return TRUE;
  }
  Out->Result = (uint32_t)Rs;
  if (Rs == STATUS_DEVICE_NOT_READY) {
    RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_AV1_ACCCHK, &Chk);
    return FALSE;
  }
  Kind = RkgVidAv1RstKind(&Fail);
  if (Kind == RKG_VID_AV1_RST_FAIL_MMU) {
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_AV1_MMU, &Fail);
  } else if (Kind == RKG_VID_AV1_RST_FAIL_ALLOC) {
    Out->FailStage = RKGPU_VID_PROBE_STAGE_AV1_MMU;
  } else {
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_AV1_RESET, &Fail);
  }
  return FALSE;
}

// 单元 2 的探测体（vdec0 已上电）。AV1 的段失败也返回 FALSE：vdec0 的下电表照常执行（反序下电是探测的收尾）
static BOOLEAN
vidAv1ProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                 rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    ASnap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SEQ_CTX  Ctx;
  uint32_t         Vals[RKG_VID_AV1_PROBE_READ_COUNT];
  NTSTATUS         St;
  BOOLEAN          MmuOpen = FALSE;            // 1 = 模式 2 的 VSI 分页已打开，读数之后要关闭

  UNREFERENCED_PARAMETER(Vdec0On);
  // AV1 的上电前快照（"能否为 AV1 上电"判定用这一份）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_AV1, &ASnap);
  RkgVidAv1SnapFlatten(&ASnap.Av1, &Out->SnapAv1[RKGPU_VID_PROBE_SNAP_BEFORE][0]);

  // AV1 的上电：失效时拒绝（本次不执行任何 AV1 的阶段）；判定拒绝时不写 AV1 的任何寄存器，用上电前的快照重算一次判定填
  //   出参；上电表失败时入口已按切片回退到断电，回退也失败时已标失效
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_AV1, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Out->Result = (uint32_t)St;
    if (St == STATUS_DEVICE_NOT_READY) {
      RkgVidAv1CanPowerOn(&ASnap.Av1, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_AV1_PWRCHK, &Chk);
    } else if (Roll.Step != 0u) {
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_AV1_ROLLBACK, &Roll);
    } else if (St != STATUS_INVALID_DEVICE_STATE) {
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_AV1_UP, &Fail);
    }
    return FALSE;
  }
  // AV1 已上电：读上电后的 AV1 快照（模式 1 的"能否访问 AV1"判定用这一份）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_AV1, &ASnap);
  RkgVidAv1SnapFlatten(&ASnap.Av1, &Out->SnapAv1[RKGPU_VID_PROBE_SNAP_ON][0]);

  // 模式 1 的"能否访问 AV1"判定与模式 2 的复位。两者都通过（或模式 0）才读寄存器；判定拒绝、复位失败都按失败处理并整条
  //   下电。原因行与"能否为 AV1 上电"的拒绝共用同一个原因段
  if (In->mode == RKG_VID_PROBE_MODE_READ) {
    if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_AV1, NULL, &ASnap, &Chk)) {
      Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_AV1_ACCCHK, &Chk);
    }
  } else if (In->mode == RKG_VID_PROBE_MODE_RESET) {
    MmuOpen = vidAv1ProbeReset(Dev, Out);
  }
  if (Out->Result == (uint32_t)STATUS_SUCCESS) {
    // 第一笔读之前落盘：卡在读 AV1 或 VSI 的寄存器上时，日志文件的最后一行是这一行
    GpuLog('I', "video: probe unit %lu mode %lu: reading %lu av1 registers",
           (ULONG)In->unit, (ULONG)In->mode, (ULONG)RKG_VID_AV1_PROBE_READ_COUNT);
    GpuLogPersist();
    vidAv1ReadRegs(Dev, Vals);
    // swreg1 不进出参（rk3588gpu_wddm.h 的 rkgpu_esc_video_probe_out 没有它的位置），随这一行 I 日志留在日志里
    GpuLog('I', "video: probe unit %lu mode %lu readings: swreg0 0x%08x swreg1 0x%08x vsi ctrl 0x%08x "
           "int 0x%08x pfa 0x%08x", (ULONG)In->unit, (ULONG)In->mode,
           Vals[RKG_VID_AV1_PROBE_READ_HWID], Vals[RKG_VID_AV1_PROBE_READ_SW1],
           Vals[RKG_VID_AV1_PROBE_READ_CTRL], Vals[RKG_VID_AV1_PROBE_READ_INT],
           Vals[RKG_VID_AV1_PROBE_READ_PFA]);
    RkgVidAv1ProbeFillOut(Vals, &Out->HwId, &Out->Mmu[0][0]);
    if (RkgVidAv1ProbeReadsOk(Vals, &Chk) == 0u) {
      // 读数无效（swreg0 为 0 或 0xFFFFFFFF、VSI 0x388 或 0x384 为 0xFFFFFFFF）：原因行与判定拒绝同一段。FailStep 是读数项
      //   的序号（1 swreg0、2 VSI 0x388、3 VSI 0x384），FailOffset 是解码器窗口或 VSI 窗口内的偏移
      RkgVidUnitChkLog(Dev, RKG_VID_UNIT_AV1, "probe read", &Chk);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_AV1_READ, &Chk);
    }
  }
  // 模式 2 的读数之后关闭 VSI 分页（对照单元 0 的 RkgVidMmuOff）。关闭是一笔写、没有读回核对，不会失败
  if (MmuOpen) {
    vidAv1Ctx(&Ctx, Dev, vidAv1SeqPowerOff);
    (VOID)RkgVidVsiOff(&RkgVidSeqCb, &Ctx, &Fail);
  }
  // AV1 的下电表（模式 0、1 与 2 都做；判定、读数与复位的失败也整条下电）。任一步失败即停，入口写失败行并标失效
  if (!NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_AV1, RKG_VID_PWR_EVEN_BROKEN, &Fail))) {
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_AV1_DOWN, &Fail);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
  }
  return FALSE;
}

// vdec0 下电之后：读 AV1 的下电后快照进出参（下电失败也把实际状态读进出参）
static VOID
vidAv1ProbeAfter (PGPU_DEVICE Dev, rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP ASnap;

  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_AV1, &ASnap);
  RkgVidAv1SnapFlatten(&ASnap.Av1, &Out->SnapAv1[RKGPU_VID_PROBE_SNAP_AFTER][0]);
}

// ---- 引擎适配（VID-ENG-JOB）：AV1（引擎 1）在作业路径上按引擎不同的部分 ----
//   窗口、切换页目录、单元复位、页错误的状态与故障解码、结果锁存、日志行与本单元的引擎描述对象（video_eng.h 声明，
//   vdec.c 的指针表按引擎号排）。公共的判定与动作在 vdec 一族（vdec.c、vid_reset.c），这里只放读数、行文与描述；
//   行文逐字沿用，探针与开发板判据按行首找行

static VOID
vidEngAv1Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RKG_VID_VSI_FAULT Vf;

  UNREFERENCED_PARAMETER(Group);
  RtlZeroMemory(&Vf, sizeof(Vf));
  RkgVidVsiFault(Ist, Dev->Vid->IrqAv1Iova, &Vf);
  F->Kind = Vf.Kind;
  F->Iova = Vf.Iova;
  F->Write = 0u;
  F->Clear = Vf.Clear;
}

// AV1 的窗口：解码器窗口（0xFDC70000）。"在运行"为假时窗口可能已经断电：启动作业的第一道判定因此先看它
static volatile UCHAR *
vidEngAv1Window (PGPU_DEVICE Dev)
{
  return Dev->Vid->Av1;
}

// AV1 的切换页目录：VSI 没有停顿与命令寄存器，PTA 只在分页由关到开时生效，因此先关闭分页（0x388 ← 0），写本进程的
//   PTA 页地址进 0x38C，再按打开分页的整张表重新打开、刷 TLB（整表清除），读回 0x388 的 bit0 确认分页已打开。DirPa 是提交时记下的影子 PTA 页物理地址（P->VidShadVsiPta）；
//   PtaOut 给调用者的日志用（写进 0x38C 的值）。Out 只有 Seq 与 Why 有意义：VSI 没有按组的概念，Group、PagingOff
//   与 FaultAck 保持 0。PTA 页地址为 0、超出 32 位或 VSI 窗口没有映射时按第 1 步失败返回，一笔寄存器都不写，
//   Why 写清是哪一种（原因行据此写真实原因，而不是 expected 0 / last 0）
static uint32_t
vidEngAv1Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *PtaOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t         Pta = (uint32_t)DirPa;

  if (PtaOut != NULL) {
    *PtaOut = Pta;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (DirPa == 0ull) {
    Out->Why = RKG_VID_AV1_VSI_WHY_PTA_ZERO;
  } else if (DirPa > 0xFFFFFFFFull) {
    Out->Why = RKG_VID_AV1_VSI_WHY_PTA_HIGH;
  } else if (Dev->Vid->Av1Mmu == NULL) {
    Out->Why = RKG_VID_AV1_VSI_WHY_NO_WIN;
  }
  if (Out->Why != RKG_VID_AV1_VSI_WHY_NONE) {
    Out->Seq.Step = 1u;
    Out->Seq.Space = RKG_VID_SP_VSI;
    Out->Seq.Off = RKG_VID_VSI_PTA;
    Out->Seq.Expect = 0u;
    Out->Seq.Last = 0u;
    return 0u;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_AV1, 0u);
  if (RkgVidVsiSwitch(&RkgVidSeqCb, &Sc, Pta, &Fail) == 0u) {
    Out->Seq = Fail;
    return 0u;
  }
  return 1u;
}

// AV1 的单元复位：复位表、swreg0 核对、swreg1 ← 0、VSI 分页关闭再打开（设备级空目录）。失败时 RkgVidAv1Reset 按它自己
//   的规则标失效（复位表、swreg0 核对与 VSI 打开分页失败；表页分配失败与"能否访问"判定不通过不标）
static NTSTATUS
vidEngAv1UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidAv1Reset(Dev, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

static uint32_t
vidEngAv1PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Group);
  return F->Kind;
}

// 读回诊断的目录现场，VSI（AV1）：写进 0x38C 的 PTA 页地址与它此刻的读回；VSI 没有第二组
static VOID
vidPfDirVsi (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E)
{
  UNREFERENCED_PARAMETER(D);
  E->VidPfDte = (ULONG)ShadPa;
  E->VidPfDteRd[0] = (Dev->Vid->Av1Mmu != NULL) ? READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Av1Mmu + RKG_VID_VSI_PTA))
                                               : 0ul;
  E->VidPfDteRd[1] = 0ul;
  E->VidPfGroups = 1ul;
}

// ---- AV1（引擎 1）的日志行：VSI 的 PTA 代替两组的 DTE_ADDR，故障是 VSI 的三个状态位（不区分种类与读写） ----
static VOID
vidLogAv1Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  UNREFERENCED_PARAMETER(Dev);
  /* 记下写进 0x38C 的影子 PTA 页地址与第二段的笔数（VSI 的读数在切换失败与成功两行里） */
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), pta 0x%08x, %u step(s)", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, (uint32_t)J->ShadPa, Steps);
}

static VOID
vidLogAv1SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  UNREFERENCED_PARAMETER(Dev);
  if (Sw->Why != RKG_VID_AV1_VSI_WHY_NONE) {
    /* 写寄存器之前就失败（PTA 为 0、超过 32 位或 VSI 窗口没有映射）：没有步号、寄存器与读数可写 */
    GpuLog('E', "vdec: job %u failed (vsi page directory switch): pid %p, pta 0x%llx: %s; the start bit is not "
           "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, RkgVidAv1VsiWhyName(Sw->Why), Fails);
    return;
  }
  GpuLog('E', "vdec: job %u failed (vsi page directory switch): pid %p, pta 0x%08x: step %u (%s) reg 0x%03x "
         "expected 0x%08x last 0x%08x after %u read(s); the start bit is not written (n=%ld)", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, Dte, Sw->Seq.Step, RkgVidAv1VsiStepName(Sw->Seq.Step), Sw->Seq.Off,
         Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Fails);
}

static VOID
vidLogAv1Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Sw);
  /* VSI 的读回只有一个点：0x388 的 bit0 为 1 说明分页在切换之后仍然打开（关闭时这一次启动已经失败） */
  GpuLog('D', "vdec: job %u vsi page directory switched: pta 0x%08x, paging is on", J->FenceId, Dte);
}

// 失败行只写 swreg1：0x380、两组 IOMMU 与解码核的出错状态字都只属于 vdec0
static VOID
vidLogAv1Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
               const RKG_VID_DEC_ERR *Err)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Err);
  GpuLog('E', "vdec: job %u failed (%s): pid %p, swreg1 = 0x%08x, fail bits 0x%08x; the video engine is reset "
         "before the next job", S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status,
         FailBits);
}

static VOID
vidLogAv1PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  UNREFERENCED_PARAMETER(Fault);
  GpuLog('E', "vdec: job %u hit an AV1 fault (swreg1 = 0x%08x, vsi fault): the job stays at the head of the "
         "queue; node %u stalls until the engine is reset", S->FenceId, Status, (ULONG)vidJobNodeOf(Dev, EngIx));
}

static VOID
vidLogAv1PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Group);
  GpuLog('W', "vdec: engine %lu (node %u): vsi fault status 0x%08x addr 0x%08x with no job in flight: counted, "
         "not reported (there is no fence to attribute it to)", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), F->Kind,
         F->Iova);
}

static VOID
vidLogAv1PfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  GpuLog('W', "vdec: engine %lu (node %u): vsi fault addr 0x%08x is outside the shadow range (4 GiB, the "
         "kernel reservation [0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table "
         "gave the address", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), F->Iova, ResvStart, ResvStart + ResvSize);
}

// 故障地址取 0x380 的读数；进程与上下文按值写进这一行
static VOID
vidLogAv1PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                  uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(Status);
  UNREFERENCED_PARAMETER(PfStatus);
  GpuLog('E', "vdec: job %u AV1 page fault: vsi status 0x%08x addr 0x%08x, pid %p ctx %p fence %u, reported after "
         "the completion", S->FenceId, F->Kind, F->Iova, (PVOID)(ULONG_PTR)S->Pid, S->Ctx, S->FenceId);
}

static VOID
vidLogAv1PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Group);
  GpuLog('D', "vdec: engine %lu (node %u): vsi fault status 0x%08x addr 0x%08x while the engine is being reset: "
         "counted, not reported", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), F->Kind, F->Iova);
}

static VOID
vidLogAv1PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  if (Sent == FALSE) {
    GpuLog('E', "vdec: engine %lu (node %u): AV1 page fault addr 0x%08x (vsi status 0x%08x, fence %u) not reported: "
           "the synchronize routine is not available", (ULONG)EngIx, P->Node, P->Iova, P->Kind, P->Fence);
    return;
  }
  GpuLog('I', "vdec: engine %lu (node %u): AV1 page fault reported: vsi status 0x%08x addr 0x%08x, fence %u process "
         "%p (reported %ld)", (ULONG)EngIx, P->Node, P->Kind, P->Iova, P->Fence, P->Process, P->Reported);
}

static const VID_ENG_LOG vidLogAv1 = {
  .ShadWord = "pta 0x", .Start = vidLogAv1Start, .SwFail = vidLogAv1SwFail, .Switched = vidLogAv1Switched,
  .Fail = vidLogAv1Fail, .PfHit = vidLogAv1PfHit, .PfNoJob = vidLogAv1PfNoJob, .PfRange = vidLogAv1PfRange,
  .PfScene = vidLogAv1PfScene, .PfInReset = vidLogAv1PfInReset, .PfEnd = NULL, .PfReport = vidLogAv1PfReport,
  .QueueReady = vidLogEngQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

const RKG_VID_ENG_DESC RkgVidEngDescAv1 = {
  .Unit = RKG_VID_SUB_UNIT_VDPU981, .PwrUnit = RKG_VID_UNIT_AV1, .Window = vidEngAv1Window,
  .Job = &RkgVidJobAv1, .SwitchDir = vidEngAv1Switch, .UnitReset = vidEngAv1UnitReset,
  .MaskOn = NULL, .MmuSnap = NULL, .RstLine = "vdec: engine 1 (node 2): engine reset", .RstWhyName = RkgVidRstWhyName,
  .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqAv1IsrCount), .MmuCountOff = 0ul,
  .MmuGroups = 0u,
  .ShadFmt = RKG_VID_HELD_FMT_VSI, .PfWalk = vidPfWalkVsi, .LogWho = "vdec:", .FaultDecode = vidEngAv1Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = FALSE,
  .PfWaitEnd = FALSE, .NoWindow = NULL,
  .DecErrSnap = NULL, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut, .PfStatus = vidEngAv1PfStatus,
  .PfDirRead = vidPfDirVsi,
  .Log = &vidLogAv1, .Sys = &RkgVidEngSysAv1, .NodeEarly = RKG_VID_NODE_AV1,
  .Rcb = NULL,                                 // AV1 的节点没有 SRAM：行缓冲全部留在系统内存
};
