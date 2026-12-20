// video_hw.c：视频单元平台的硬件侧。十四个视频单元（vdec0、AV1、编码核 0、vdec1、编码核 1、VDPU121、rkjpegd、
//   VEPU121 的四个核、RGA3 的两个核与 IEP2）共用的一份实现都在这里：单元描述的
//   取法、序列执行器的四个回调与失败行、快照的读、判定拒绝的原因行、上电与下电的入口、VDPU 公共段的取与放
//   （RkgVidVdpuGet / RkgVidVdpuPut，引用计数在 GPU_VIDEO 的 VdpuRefs）、标失效、"在运行"标志、上电开关的
//   读取与按需探测（Escape VIDEO_PROBE）的公共段；按单元不同的部分在各单元的描述里（vdec0 的描述在本文件，AV1 的在
//   video_av1_hw.c，编码核 0 与编码核 1 的在 video_venc_hw.c，vdec1 的在 video_vdec1_hw.c，VDPU121 的在
//   video_v121_hw.c，rkjpegd 的在 video_jpgd_hw.c，RGA3 两核的在 video_rga3_hw.c，IEP2 的在 video_iep2_hw.c）。此外是
//   vdec0 自己的部分：PMU 与 CRU
//   快照的两行日志、复位与两组
//   IOMMU 的分页、vdec0 的探测体、生命周期接线（读八个开关：SRAM 行缓冲的 VideoSramRcb 与七个单元开关，按
//   VideoEnable 执行 vdec0 的上电链与下电链，链成功之后按
//   VideoAv1 调 video_av1_hw.c 的 RkgVidAv1LifeUp；编码的链与 vdec0、AV1 互不依赖，在它们的判定之后按 VideoEnc 调
//   video_venc_hw.c 的 RkgVidVencLifeUp、再按 VideoEnc1 调 RkgVidVenc1LifeUp；vdec1 与 VDPU121 的链在 AV1 之后，
//   rkjpegd 的链排在最后，下电链按上电的反序先调 RkgVidJpgdLifeDown、再调 RkgVidVenc1LifeDown 与
//   RkgVidVencLifeDown、RkgVidV121LifeDown、RkgVidVdec1LifeDown）与 vdec0 的中断分派。
//   判定、步骤表与执行器在 video_calc.h。空页目录与 AV1 的空 VSI 目录在同一处释放。
//   序列的步骤表、回退与日志格式见 docs\video\platform\power-clock\design.md，日志行见
//   docs\video\platform\diagnostics\reference.md。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-PLAT、VID-PLAT-RST、VID-PLAT-IRQ、VID-PLAT-RTPM
#include "rk3588gpu.h"
#include "video.h"
#include "render.h"          // RkgEng / RkgTablePageAlloc / RkgTablePageFree：设备级空页目录借用 GPU 页表的表页缓存
#include "wddmif.h"          // RkgDxgkSynchronize：置与清"在运行"的同步例程（照 GpuSetHwOn 的做法）
#include "video_av1_calc.h"  // RKG_VID_SP_AV1DEC：AV1 解码器窗口的寄存器组（video_vsi_calc.h 由它带入）
#include "video_venc_calc.h" // RKG_VID_SP_VENC / _VENC_MMU：编码核窗口与它的 IOMMU 组窗口的寄存器组
#include "video_jpege_calc.h" // RKG_VID_SP_JPEGE0～3 / RKG_VID_JPEGE_CORE_STRIDE：VEPU121 各核窗口的寄存器组

// ---- 单元描述 --------------------------------------------------------------------------------------------------------
const RKG_VID_UNIT_DESC *
RkgVidUnitDescOf (ULONG Ix)
{
  switch (Ix) {
  case RKG_VID_UNIT_VDEC0: return &RkgVidUnitDescVdec0;
  case RKG_VID_UNIT_AV1:   return &RkgVidUnitDescAv1;
  case RKG_VID_UNIT_VENC0: return &RkgVidUnitDescVenc0;
  case RKG_VID_UNIT_VDEC1: return &RkgVidUnitDescVdec1;
  case RKG_VID_UNIT_VENC1: return &RkgVidUnitDescVenc1;
  case RKG_VID_UNIT_VDPU121: return &RkgVidUnitDescVdpu121;
  case RKG_VID_UNIT_JPEGD: return &RkgVidUnitDescJpegd;
  case RKG_VID_UNIT_JPEGE0: return &RkgVidUnitDescJpege0;
  case RKG_VID_UNIT_JPEGE1: return &RkgVidUnitDescJpege1;
  case RKG_VID_UNIT_JPEGE2: return &RkgVidUnitDescJpege2;
  case RKG_VID_UNIT_JPEGE3: return &RkgVidUnitDescJpege3;
  case RKG_VID_UNIT_RGA3_0: return &RkgVidUnitDescRga3_0;
  case RKG_VID_UNIT_RGA3_1: return &RkgVidUnitDescRga3_1;
  case RKG_VID_UNIT_IEP2:   return &RkgVidUnitDescIep2;
  default:                 return NULL;
  }
}

// ---- 序列执行器的回调（三个单元同一份） ------------------------------------------------------------------------------
// 日志里的寄存器组名：序列的 D 行、失败行与判定拒绝行都写它
static PCSTR
vidSpaceName (uint32_t Space)
{
  switch (Space) {
  case RKG_VID_SP_PMU:      return "pmu";
  case RKG_VID_SP_CRU:      return "cru";
  case RKG_VID_SP_VDEC0:    return "vdec0";
  case RKG_VID_SP_VDEC1:    return "vdec1";
  case RKG_VID_SP_VSI:      return "vsi";
  case RKG_VID_SP_AV1DEC:   return "av1";
  case RKG_VID_SP_VENC:     return "venc";
  case RKG_VID_SP_VENC_MMU: return "venc iommu";
  case RKG_VID_SP_VDPU121:  return "vdp121";
  case RKG_VID_SP_JPEGD:    return "jpgd";
  case RKG_VID_SP_JPEGE0:   return "jpe0";
  case RKG_VID_SP_JPEGE1:   return "jpe1";
  case RKG_VID_SP_JPEGE2:   return "jpe2";
  case RKG_VID_SP_JPEGE3:   return "jpe3";
  case RKG_VID_SP_RGA3_0:   return "rga0";
  case RKG_VID_SP_RGA3_1:   return "rga1";
  case RKG_VID_SP_IEP2:     return "iep2";
  default:                  return "?";
  }
}

// 寄存器组对应的窗口映射（PMU 与 CRU 之外）。编码核的两块窗口按 Core 选核 0 或核 1。没有映射时返回 NULL：四个 JPEG
//   核共用的那一块窗口为零时，核 1～3 的基址加上核内偏移也不得报成一个有效指针
volatile UCHAR *
RkgVidSeqWin (PGPU_DEVICE Dev, uint32_t Space, uint32_t Core)
{
  GPU_VIDEO      *V = &Dev->Vid;
  volatile UCHAR *Win;
  uint32_t        Extra = 0u;

  switch (Space) {
  case RKG_VID_SP_VDEC0:    Win = V->Vdec0; break;
  case RKG_VID_SP_VDEC1:    Win = V->Vdec1; break;
  case RKG_VID_SP_VSI:      Win = V->Av1Mmu; break;
  case RKG_VID_SP_AV1DEC:   Win = V->Av1; break;
  case RKG_VID_SP_VENC:     Win = (Core != 0u) ? V->Venc1 : V->Venc0; break;
  case RKG_VID_SP_VENC_MMU: Win = (Core != 0u) ? V->Venc1Mmu : V->Venc0Mmu; break;
  case RKG_VID_SP_VDPU121:  Win = V->Vdpu121; break;
  case RKG_VID_SP_JPEGD:    Win = V->Jpegd; break;
  case RKG_VID_SP_JPEGE0:
  case RKG_VID_SP_JPEGE1:
  case RKG_VID_SP_JPEGE2:
  case RKG_VID_SP_JPEGE3:
    // 四个核共用一块窗口，核 n 的寄存器组在 +n × 0x4000（窗口没有映射时返回的指针无效，调用者必须先过"能否访问"）
    Win = V->Jpege;
    Extra = (Space - RKG_VID_SP_JPEGE0) * RKG_VID_JPEGE_CORE_STRIDE;
    break;
  case RKG_VID_SP_RGA3_0:   Win = V->Rga30; break;
  case RKG_VID_SP_RGA3_1:   Win = V->Rga31; break;
  case RKG_VID_SP_IEP2:     Win = V->Iep2; break;
  default:                  Win = NULL; break;
  }
  return (Win != NULL) ? (Win + Extra) : NULL;
}

// 执行器用的那一条：窗口按上下文里的编码核选
static volatile UCHAR *
vidSeqWin (const RKG_VID_SEQ_CTX *C, uint32_t Space)
{
  return (volatile UCHAR *)RkgVidSeqWin(C->Dev, Space, C->Core);
}

VOID
RkgVidSeqCtxInit (RKG_VID_SEQ_CTX *C, PGPU_DEVICE Dev, ULONG Ix, PCSTR Seq, uint32_t Core)
{
  C->Dev = Dev;
  C->U = RkgVidUnitDescOf(Ix);
  C->Seq = Seq;
  C->Core = Core;
  C->Up = 0u;
  // 运行时电源触发的链从每个组件的第 2 次切换起省略 D 行（Quiet 只管 D 行）：第 1 次照常写，用来指出第一次上电
  //   挂死时停在最后一步。落盘是否同步写穿由 RkgVidSeqSyncPersist 单独决定（运行期按需切换一律异步）。判据在
  //   video_rtpm.c 的 RkgVidSeqQuiet
  C->Quiet = RkgVidSeqQuiet(Dev);
  C->AltNames = NULL;
  C->AltNamesCount = 0u;
}

// 运行期电源切换的序列起点落盘：运行期按需切换（RtpmSwitching != 0，含该组件第 1 次 F1→F0 / F0→F1）只叫醒落盘线程
//   （同步写穿把每次 F0 拖长约 100 ms），冷启动、探针、失败回退与复位（RkgVidSeqSyncPersist 为 1）照常同步写穿。
//   D 行是否省略另由 RkgVidSeqQuiet 决定（链路里直接 D 行与执行器 Quiet 用那一份）
static VOID
vidPersistForSeq (PGPU_DEVICE Dev)
{
  if (RkgVidSeqSyncPersist(Dev) == 0u) {
    (VOID)GpuLogPersistAsync();
  } else {
    GpuLogPersist();
  }
}

// 执行器每一笔写前的落盘：与 vidPersistForSeq 同一判据（RkgVidSeqSyncPersist）。运行期按需切换只叫醒落盘线程，
//   绝不同步写穿；冷启动、探针与复位照常走 GpuLogPersistStep（风险步骤标记置位时同步写穿，否则叫醒落盘线程）
static VOID
vidPersistStepForSeq (const RKG_VID_SEQ_CTX *C)
{
  if (RkgVidSeqSyncPersist(C->Dev) != 0u) {
    GpuLogPersistStep();
  } else {
    (VOID)GpuLogPersistAsync();
  }
}

static uint32_t
vidSeqRd (void *Ctx, uint32_t Space, uint32_t Off)
{
  RKG_VID_SEQ_CTX *C = (RKG_VID_SEQ_CTX *)Ctx;

  if (Space == RKG_VID_SP_PMU) {
    return GpuPmuRd(C->Dev, Off);
  }
  if (Space == RKG_VID_SP_CRU) {
    return GpuCruRd(C->Dev, Off);
  }
  return READ_REGISTER_ULONG((volatile ULONG *)(vidSeqWin(C, Space) + Off));
}

// 窗口写。执行器的写前通知（CB 的 BeforeMask）只覆盖 PMU、vdec0 窗口，以及 VDPU121 副本里的 CRU；其余窗口（AV1 的
//   VSI、编码核与它的 IOMMU 组窗口、vdec1 与 VDPU121 的窗口）的写前日志与落盘在这里做：这些写改电源域之外的单元
//   状态，卡在其中时日志文件的最后一行就是这一笔。格式与写前通知的 D 行相同，只少"step"一段（这一层拿不到步号）；
//   行首是该核的名字（编码核），没有时是序列名。CRU 的写在这里直接落寄存器，VDPU121 副本的 CRU 行由 BeforeWr 写
static VOID
vidSeqWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val)
{
  RKG_VID_SEQ_CTX *C = (RKG_VID_SEQ_CTX *)Ctx;
  PCSTR            Tag;

  if (Space == RKG_VID_SP_PMU) {
    GpuPmuWr(C->Dev, Off, Val);
    return;
  }
  if (Space == RKG_VID_SP_CRU) {
    GpuCruWr(C->Dev, Off, Val);
    return;
  }
  if (C->Quiet == 0u && RkgVidSeqLogBefore(Space) == 0u) {
    Tag = (C->U != NULL && C->Core < 2u && C->U->CoreTag[C->Core] != NULL) ? C->U->CoreTag[C->Core] : C->Seq;
    GpuLog('D', "video: %s %s 0x%03x <= 0x%08x", (Tag != NULL) ? Tag : "seq", vidSpaceName(Space), Off, Val);
    vidPersistStepForSeq(C);
  }
  WRITE_REGISTER_ULONG((volatile ULONG *)(vidSeqWin(C, Space) + Off), Val);
}

// 执行器的延时。不超过 50 µs 的（轮询点间隔 1 µs、复位 5 µs、内存复位前 20 µs）在任何级都用 KeStallExecutionProcessor
//   忙等（hw.c 的 GpuPollReg 同）。更长的（长轮询的 100 µs 间隔）：PASSIVE 级用 KeDelayExecutionThread 让出处理器，
//   实际时长按时钟节拍取整、至少到下一个节拍；更高的级不能等待，拆成每次不超过 50 µs 的忙等。WDK 对忙等的要求是
//   "you must minimize the stall interval, typically to less than 50 microseconds"
//   [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kestallexecutionprocessor.md:65]；
//   KeDelayExecutionThread 只许在 APC_LEVEL 及以下调用
//   [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-kedelayexecutionthread.md:26]
#define VID_SEQ_STALL_MAX_US 50u

static VOID
vidSeqDelayUs (void *Ctx, uint32_t Us)
{
  LARGE_INTEGER Due;
  uint32_t      Chunk;

  UNREFERENCED_PARAMETER(Ctx);
  if (Us <= VID_SEQ_STALL_MAX_US) {
    KeStallExecutionProcessor(Us);
    return;
  }
  if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
    Due.QuadPart = -(LONGLONG)Us * 10;           // 相对时间，单位 100 ns
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Due);
    return;
  }
  while (Us != 0u) {
    Chunk = (Us > VID_SEQ_STALL_MAX_US) ? VID_SEQ_STALL_MAX_US : Us;
    KeStallExecutionProcessor(Chunk);
    Us -= Chunk;
  }
}

// 写前通知：执行器按回调的 BeforeMask 调用（默认只对写 PMU 与 vdec0 窗口的步骤；VDPU121 的副本多覆盖 CRU）。
//   先写一行 D 级日志再落盘，断电重启时日志文件的最后一行就是出错前的这一步。序列名按单元描述的
//   "步骤表 → 序列名"表取（RkgVidSeqStepName）：上电失败后的回退来自下电表，在上电这一趟里改称回退，与下电序列区分
//   （两条序列写同一批寄存器与写值）
static VOID
vidSeqBeforeWr (void *Ctx, const RKG_VID_SEQ_STEP *Step)
{
  RKG_VID_SEQ_CTX *C = (RKG_VID_SEQ_CTX *)Ctx;
  PCSTR            Seq = C->Seq;

  if (C->Quiet != 0u) {
    return;
  }
  if (C->AltNames != NULL) {
    Seq = RkgVidSeqStepName(C->AltNames, C->AltNamesCount, Step, C->Up, Seq);
  } else if (C->U != NULL) {
    Seq = RkgVidSeqStepName(C->U->Names, C->U->NameCount, Step, C->Up, Seq);
  }
  GpuLog('D', "video: %s step %lu %s 0x%03x <= 0x%08x", (Seq != NULL) ? Seq : "seq", (ULONG)Step->No,
         vidSpaceName(Step->Space), Step->Off, Step->Val);
  vidPersistStepForSeq(C);
}

// 说明步（RKG_VID_SEQ_NOTE）的回调：执行器读到说明步的条件成立时调它，写一行 D，写出跳过后面命令的原因与读数
//   （`video: <seq> step <n> <组> 0x<off> = 0x<读数>: <原因>`）。这一步不写寄存器，不落盘：之后的第一笔写由写前
//   通知或窗口写落盘。静默的链（Quiet）不写
static VOID
vidSeqNote (void *Ctx, const RKG_VID_SEQ_STEP *Step, uint32_t Val)
{
  RKG_VID_SEQ_CTX *C = (RKG_VID_SEQ_CTX *)Ctx;

  if (C->Quiet != 0u) {
    return;
  }
  GpuLog('D', "video: %s step %lu %s 0x%03x = 0x%08x: %s", (C->Seq != NULL) ? C->Seq : "seq", (ULONG)Step->No,
         vidSpaceName(Step->Space), Step->Off, Val, RkgVidSeqNoteText(Step->Val));
}

const RKG_VID_SEQ_CB RkgVidSeqCb = { vidSeqRd, vidSeqWr, vidSeqDelayUs, vidSeqBeforeWr, RKG_VID_SEQ_BEFORE_MASK,
                                     vidSeqNote };
// VDPU121 的上下电表、低速段的两张表与它的复位表用的副本：BeforeMask 多一位 CRU，门控与复位位也在每一笔写之前
//   写一行 D 并落盘（格式与通用执行器相同，`video: <seq> step <n> cru 0x<off> <= 0x<val>`）。其它单元仍用 RkgVidSeqCb，
//   日志行不变；窗口的写仍由 vidSeqWr 写一行不带 step 的 D
const RKG_VID_SEQ_CB RkgVidSeqCbCru = { vidSeqRd, vidSeqWr, vidSeqDelayUs, vidSeqBeforeWr, RKG_VID_SEQ_BEFORE_CRU,
                                        vidSeqNote };

// 序列或回退的失败行（diagnostics/reference.md 的日志表：video: <seq> step <n> failed at <off>: expect <hex> got <hex>）
_Use_decl_annotations_
VOID
RkgVidSeqLogFail (_In_z_ PCSTR Seq, const RKG_VID_SEQ_FAIL *F)
{
  GpuLog('E', "video: %s step %lu failed at %s 0x%03x: expect 0x%08x got 0x%08x (%lu polls)",
         Seq, (ULONG)F->Step, vidSpaceName(F->Space), F->Off, F->Expect, F->Last, (ULONG)F->Polls);
}

// 两组 IOMMU 的失败行：加上组号，两组的组内偏移相同，靠组号区分（vdec0 的组 0 是窗口 0x700 起、组 1 是 0x740 起；
//   编码核的两组在组窗口 +0x00 与 +0x40）
_Use_decl_annotations_
VOID
RkgVidSeqLogFailGroup (_In_z_ PCSTR Seq, uint32_t Group, const RKG_VID_SEQ_FAIL *F)
{
  GpuLog('E', "video: %s group %lu step %lu failed at %s 0x%03x: expect 0x%08x got 0x%08x (%lu polls)",
         Seq, (ULONG)Group, (ULONG)F->Step, vidSpaceName(F->Space), F->Off, F->Expect, F->Last,
         (ULONG)F->Polls);
}

// ---- 快照、判定拒绝的原因行与标失效（三个单元同一份） ----------------------------------------------------------------
VOID
RkgVidUnitSnapRead (PGPU_DEVICE Dev, ULONG Ix, RKG_VID_USNAP *S)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_SEQ_CTX          Ctx;

  RtlZeroMemory(S, sizeof(*S));
  if (U == NULL || Dev->Pmu == NULL || Dev->Cru == NULL) {
    return;                            // 快照无效（Valid = 0）：解码与判定都按无效处理
  }
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, NULL, 0u);
  RkgVidSnapRdTab(&RkgVidSeqCb, &Ctx, U->SnapRegs, U->SnapCount, S->Regs);
}

_Use_decl_annotations_
VOID
RkgVidUnitChkLog (PGPU_DEVICE Dev, ULONG Ix, _In_z_ PCSTR What, const RKG_VID_CHK *Chk)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST         *S = &Dev->Vid.Unit[Ix];
  PCSTR                    Grp;

  S->CheckRefused++;
  if (RkgVidChkLogAgain(&S->CheckLast, S->CheckRefused, Chk) == 0u) {
    return;                            // 同一原因：只计数
  }
  S->CheckLast = *Chk;
  Grp = (U->ChkPmuCru != NULL && (Chk->Space == RKG_VID_SP_PMU || Chk->Space == RKG_VID_SP_CRU)) ? U->ChkPmuCru
        : vidSpaceName(Chk->Space);
  GpuLog('W', "video: %s refused: item %lu %s 0x%03x = 0x%08x", What, (ULONG)Chk->Item, Grp, Chk->Off, Chk->Val);
}

BOOLEAN
RkgVidUnitAccessOk (PGPU_DEVICE Dev, ULONG Ix, PCSTR What, const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);

  if (U->CanAccess(S, Chk) != 0u) {
    return TRUE;
  }
  RkgVidUnitChkLog(Dev, Ix, (What != NULL) ? What : U->ChkAccess, Chk);
  return FALSE;
}

VOID
RkgVidUnitBroken (PGPU_DEVICE Dev, ULONG Ix)
{
  Dev->Vid.Unit[Ix].State = RKG_VID_ST_BROKEN;
  Dev->Vid.Unit[Ix].BrokenRefused = 0u;
  Dev->Vid.Unit[Ix].CheckRefused = 0u;
}

// ---- 每个单元的上电结论（一次上电的结果一行；格式与纯函数在 video_calc.h 的 RkgVidCalcUnitLine） -------------------
// 按需上电之后一个单元在第一次被用到时才上电，因此"报给系统的节点"（qai.c 的 RkgVidNodesSet，按开关与失效状态建）与
//   "已经上电"是两件事：这一组记录回答后者——现在上电了没有、上电用了几毫秒、没有上电时停在哪一步与读数。行同时写进
//   日志（第一次、就绪与未就绪转换、原因或步骤变化时）与记录，由只读 Escape 0xE11 随时读回（gpudiag video units）。
// Seq 在写之前与写之后各加一次：读者前后各读一次，值不同就说明读到的是半新半旧的一行，重读即可。写者持 CtlLock
//   （上电与下电链、启动设备与 D0），读者不持锁（Escape 在 PASSIVE）。
VOID
RkgVidUnitReadyLog (PGPU_DEVICE Dev, ULONG Unit, BOOLEAN Ready, ULONG ElapsedMs, uint32_t Hwid, uint32_t Step,
                    PCSTR Reason, ULONG ChainStep, uint32_t LastValue, uint32_t LastRead)
{
  RKG_VID_UNIT_READY      *R;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Unit);
  BOOLEAN                  Shown = FALSE;
  LONG                     WasReady;
  LONG                     WasStep;
  LONG                     WasChain;

  if (Unit >= (ULONG)RKG_VID_UNIT_COUNT) {
    return;
  }
  R = &Dev->Vid.Ready[Unit];
  WasReady = R->Ready;
  WasStep = R->Step;
  WasChain = R->ChainStep;
  InterlockedIncrement(&R->Seq);
  (VOID)RkgVidCalcUnitLine(Unit, (U != NULL) ? U->SwUnit : NULL, (Ready != FALSE) ? 1u : 0u, ElapsedMs, Hwid, Step,
                           Reason, ChainStep, Dev->Vid.Unit[Unit].Enable, Dev->Vid.Unit[Unit].State,
                           Dev->Vid.Unit[Unit].UpCount, Dev->Vid.Unit[Unit].DownCount, R->Line,
                           RKG_VID_UNIT_LINE_CHARS);
  (VOID)RtlStringCchCopyA(R->Reason, RKG_VID_UNIT_REASON_CHARS, (Reason != NULL) ? Reason : "");
  R->Have = 1;
  R->Ready = (Ready != FALSE) ? 1 : 0;
  R->Powered = (Ready != FALSE) ? 1 : 0;
  R->ElapsedMs = (LONG)ElapsedMs;
  R->Hwid = (LONG)Hwid;
  R->Step = (LONG)Step;
  R->ChainStep = (LONG)ChainStep;
  R->LastValue = (LONG)LastValue;
  R->LastRead = (LONG)LastRead;
  InterlockedIncrement(&R->Seq);
  /* 第一次、就绪与未就绪转换、未就绪时步骤或链条步号变化：写一行；同一结果的重复上电只更新记录与计数 */
  if (R->Seq <= 4 || WasReady != R->Ready || (Ready == FALSE && (WasStep != R->Step || WasChain != R->ChainStep))) {
    Shown = TRUE;
  }
  if (Shown != FALSE) {
    GpuLog((Ready != FALSE) ? 'I' : 'W', "%s", R->Line);
  }
}

// 上电链失败的那一笔留给结论行（结论行由 RkgVidUnitPowerOn 在返回之前自己记），下面三个自带上电入口
//   （IEP2、VEPU121 每核、RGA3 每核：回调换成 CRU 的那几条）在表失败之后调这里，结论行因此都有"链条第几步、期望与读数"。
//   PASSIVE、调用者持 CtlLock
VOID
RkgVidUnitSeqFail (PGPU_DEVICE Dev, ULONG Unit, const RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_UNIT_ST *S;

  if (Unit >= (ULONG)RKG_VID_UNIT_COUNT || Fail == NULL) {
    return;
  }
  S = &Dev->Vid.Unit[Unit];
  S->SeqFailStep = Fail->Step;
  S->SeqFailOff = Fail->Off;
  S->SeqFailExpect = Fail->Expect;
  S->SeqFailLast = Fail->Last;
}

// 单元下电之后：Powered 清 0，结论行与原因留着（判据要能读回"上次为什么没有就绪"），读数按当前状态重写一次。
//   不写日志：下电链自己有一行 I。PASSIVE、调用者持 CtlLock
VOID
RkgVidUnitReadyOff (PGPU_DEVICE Dev, ULONG Unit)
{
  RKG_VID_UNIT_READY      *R;
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Unit);

  if (Unit >= (ULONG)RKG_VID_UNIT_COUNT) {
    return;
  }
  R = &Dev->Vid.Ready[Unit];
  InterlockedIncrement(&R->Seq);
  R->Powered = 0;
  if (R->Have != 0) {
    (VOID)RkgVidCalcUnitLine(Unit, (U != NULL) ? U->SwUnit : NULL, ((R->Ready != 0) && (R->Step == 0)) ? 1u : 0u,
                             (ULONG)R->ElapsedMs, (uint32_t)R->Hwid, (uint32_t)R->Step, R->Reason,
                             (ULONG)R->ChainStep, Dev->Vid.Unit[Unit].Enable, Dev->Vid.Unit[Unit].State,
                             Dev->Vid.Unit[Unit].UpCount, Dev->Vid.Unit[Unit].DownCount, R->Line,
                             RKG_VID_UNIT_LINE_CHARS);
  }
  InterlockedIncrement(&R->Seq);
}

// 一个单元的结论回到"还没有结论"：按需上电的起点是这个单元没有上电、还没有结论（启动设备与回到 D0 之后由
//   RkgVidRtpmOnDemandArm 对每个等着上电的单元调一次）。别的单元的结论不跟着清：它们可能正在运行。PASSIVE、持 CtlLock
VOID
RkgVidUnitReadyClear (PGPU_DEVICE Dev, ULONG Unit)
{
  RKG_VID_UNIT_READY *R;

  if (Unit >= (ULONG)RKG_VID_UNIT_COUNT) {
    return;
  }
  R = &Dev->Vid.Ready[Unit];
  InterlockedIncrement(&R->Seq);
  R->Have = 0;
  R->Ready = 0;
  R->Powered = 0;
  R->ElapsedMs = 0;
  R->Hwid = 0;
  R->Step = (LONG)RKG_VID_UNIT_STEP_NONE;
  R->ChainStep = 0;
  R->LastValue = 0;
  R->LastRead = 0;
  RtlZeroMemory(R->Reason, sizeof(R->Reason));
  RtlZeroMemory(R->Line, sizeof(R->Line));
  InterlockedIncrement(&R->Seq);
}

// ---- 上电与下电的入口（design.md 的 VID-PLAT-PWR-SEQ；三个单元同一份） -----------------------------------------------
// 上电：先做"能否上电"判定（不通过时不写任何寄存器），再执行单元的上电表；失败按"失败与回退"表回退，回退也失败时
//   单元标为失效，本次加载期间不再执行序列。判定通过后不清 CheckRefused："能否访问"判定与读数无效拒绝共用同一个原因
//   段，它们在本判定每次通过之后才运行，这里清零会让同一原因的拒绝行每次都重写；段的结束在上电链成功、复位成功与
//   探测整次成功时
NTSTATUS
RkgVidUnitPowerOn (PGPU_DEVICE Dev, ULONG Ix, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST         *S = &Dev->Vid.Unit[Ix];
  const RKG_VID_SEQ_CB    *Cb;
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_USNAP            Snap;
  RKG_VID_CHK              Chk;
  RKG_VID_SEQ_FAIL         FailUp;
  RKG_VID_SEQ_FAIL         FailRoll;
  uint32_t                 Res;

  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Roll != NULL) {
    RtlZeroMemory(Roll, sizeof(*Roll));
  }
  if (S->State == RKG_VID_ST_BROKEN) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {      // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: %spower-on refused: state is broken since the last failed sequence", U->Tag);
    }
    return STATUS_INVALID_DEVICE_STATE;
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    S->NoMapRefused++;
    if (S->NoMapRefused == 1u) {       // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: %spower-on refused: PMU %p or CRU %p is not mapped", U->Tag, Dev->Pmu, Dev->Cru);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidUnitSnapRead(Dev, Ix, &Snap);
  // vdec0 按公共段是否已由别的单元占着（VdpuRefs != 0）选判定：已占着时只切 PD_RKVDEC0，共享父域 PD_VDPU 核已上电；
  //   未占着时切 PD_VDPU 与 PD_RKVDEC0，要求两域已断电。其余单元走各自的 CanPowerOn
  if (((Ix == RKG_VID_UNIT_VDEC0)
           ? RkgVidVdec0CanPowerOn(&Snap.Vdec0, (Dev->Vid.VdpuRefs != 0u) ? 1u : 0u, &Chk)
           : U->CanPowerOn(&Snap, &Chk)) == 0u) {
    RkgVidUnitChkLog(Dev, Ix, U->ChkPowerOn, &Chk);   // 第一次拒绝，或项与读数变了：写原因行；同一原因之后只计数
    return STATUS_DEVICE_NOT_READY;
  }
  vidPersistForSeq(Dev);               // 序列开始前落盘
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, U->SeqUp, (Ix == RKG_VID_UNIT_VENC1) ? 1u : 0u);
  Ctx.Up = 1u;
  RtlZeroMemory(&FailUp, sizeof(FailUp));
  RtlZeroMemory(&FailRoll, sizeof(FailRoll));
  // VDPU121 与 rkjpegd 的表用 CRU 也写 D 行的副本；其它单元仍用 RkgVidSeqCb（日志行不变）
  Cb = (Ix == RKG_VID_UNIT_VDPU121 || Ix == RKG_VID_UNIT_JPEGD) ? &RkgVidSeqCbCru : &RkgVidSeqCb;
  Res = U->SeqPowerOn(Cb, &Ctx, &FailUp, &FailRoll);
  if (Res == RKG_VID_SEQ_DONE) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFail(U->SeqUp, &FailUp);
  // 失败步与那一笔的读数留给上电结论行（video_rtpm.c 在 ChainUp 返回之后读它）：结论行写"停在链条第几步、期望与读数"，
  //   细的寄存器现场仍由上一行的 E 级日志给出
  S->SeqFailStep = FailUp.Step;
  S->SeqFailOff = FailUp.Off;
  S->SeqFailExpect = FailUp.Expect;
  S->SeqFailLast = FailUp.Last;
  if (Fail != NULL) {
    *Fail = FailUp;
  }
  if (Res == RKG_VID_SEQ_BROKEN) {
    RkgVidSeqLogFail(U->SeqRoll, &FailRoll);
    if (Roll != NULL) {
      *Roll = FailRoll;
    }
    GpuLog('E', "video: %srollback failed; %s until the device restarts", U->Tag, U->Broken);
    RkgVidUnitBroken(Dev, Ix);         // 读写都在 CtlLock 内（调用者持锁）
  }
  return STATUS_IO_DEVICE_ERROR;
}

// 下电：执行单元的下电表。任一步失败不再继续，单元标为失效（总线未空闲时断电会丢正在进行的访问，保留现场）；"失效"后
//   同样拒绝，Flags 带 RKG_VID_PWR_EVEN_BROKEN 时除外（编码已失效、"在运行"为假时下电链只执行下电表）
NTSTATUS
RkgVidUnitPowerOff (PGPU_DEVICE Dev, ULONG Ix, ULONG Flags, RKG_VID_SEQ_FAIL *Fail)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);
  RKG_VID_UNIT_ST         *S = &Dev->Vid.Unit[Ix];
  const RKG_VID_SEQ_CB    *Cb;
  RKG_VID_SEQ_CTX          Ctx;
  RKG_VID_SEQ_FAIL         FailDown;

  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (S->State == RKG_VID_ST_BROKEN && (Flags & RKG_VID_PWR_EVEN_BROKEN) == 0u) {
    S->BrokenRefused++;
    if (S->BrokenRefused == 1u) {
      GpuLog('W', "video: %spower-off refused: state is broken since the last failed sequence", U->Tag);
    }
    return STATUS_INVALID_DEVICE_STATE;
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    S->NoMapRefused++;
    if (S->NoMapRefused == 1u) {       // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: %spower-off refused: PMU %p or CRU %p is not mapped", U->Tag, Dev->Pmu, Dev->Cru);
    }
    return STATUS_DEVICE_NOT_READY;
  }
  vidPersistForSeq(Dev);               // 序列开始前落盘
  RkgVidSeqCtxInit(&Ctx, Dev, Ix, U->SeqDown, (Ix == RKG_VID_UNIT_VENC1) ? 1u : 0u);
  RtlZeroMemory(&FailDown, sizeof(FailDown));
  Cb = (Ix == RKG_VID_UNIT_VDPU121 || Ix == RKG_VID_UNIT_JPEGD) ? &RkgVidSeqCbCru : &RkgVidSeqCb;
  if (U->SeqPowerOff(Cb, &Ctx, &FailDown) == RKG_VID_SEQ_DONE) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFail(U->SeqDown, &FailDown);
  if (Fail != NULL) {
    *Fail = FailDown;
  }
  GpuLog('E', "video: %spower-off failed; %s until the device restarts", U->Tag, U->Broken);
  RkgVidUnitBroken(Dev, Ix);
  return STATUS_IO_DEVICE_ERROR;
}

// ---- VDPU 公共段的取与放（引用计数；给 AV1、vdec1 与以后的单元用，vdec0 的链不经这里） ---------------------------------
// 掩码的换算是 video_calc.h 的 RkgVidVdpuGetPlan / RkgVidVdpuPutPlan（主机单测用同一份）。掩码为 0 时的"能否上电"
//   判定与 vdec0 的上电入口用同一个纯函数 RkgVidCanPowerOn（快照取 vdec0 那一份 23 个寄存器：PMU 与 GPLL 段对
//   公共段的判定够用）；掩码非 0 时不判定也不写——PD_VDPU 本来就是上电的，五域判定会拒绝。拒绝与失败的原因行：
//   没有映射的记 VdpuNoMapRefused，判定拒绝记 VdpuChk 段（GPU_VIDEO 的两个字段，与单元的原因段分开），序列失败
//   用 RkgVidSeqLogFail；失效标在取或放的那个单元上

// 取引用。返回 RKG_VID_SEQ_DONE（已在手，或公共段上电完成）/ _FAILED（判定拒绝、序列失败但回退完成、前提不成立）/
//   _BROKEN（回退也失败，单元已标失效）
uint32_t
RkgVidVdpuGet (PGPU_DEVICE Dev, ULONG Unit, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL FailUp;
  RKG_VID_SEQ_FAIL FailRoll;
  uint32_t         NewRefs;
  uint32_t         PowerUp;
  uint32_t         Res;

  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Roll != NULL) {
    RtlZeroMemory(Roll, sizeof(*Roll));
  }
  if (Unit >= 32u) {                               // 调用契约之外的单元号：不写任何寄存器
    GpuLog('W', "video: vdpu get refused: unit %lu is out of range", (ULONG)Unit);
    return RKG_VID_SEQ_FAILED;
  }
  if ((Dev->Vid.VdpuRefs & RKG_VID_VDPU_REF(Unit)) != 0u) {
    return RKG_VID_SEQ_DONE;                       // 本单元已经占着（同一单元重复取）：掩码不变，不产生写
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    Dev->Vid.VdpuNoMapRefused++;
    if (Dev->Vid.VdpuNoMapRefused == 1u) {         // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: vdpu get refused: PMU %p or CRU %p is not mapped", Dev->Pmu, Dev->Cru);
    }
    return RKG_VID_SEQ_FAILED;
  }
  NewRefs = RkgVidVdpuGetPlan(Dev->Vid.VdpuRefs, Unit, &PowerUp);
  if (PowerUp == 0u) {
    Dev->Vid.VdpuRefs = NewRefs;                   // 掩码非 0：只置位，不判定不写
    return RKG_VID_SEQ_DONE;
  }
  // 掩码由 0 变非 0：先做公共段"能否上电"判定（只核本段要切换的 PD_VDPU 与公共前提，不通过时不写任何寄存器），再执行公共段的上电表
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Snap);
  if (RkgVidVdpuCanPowerOn(&Snap.Vdec0, &Chk) == 0u) {
    Dev->Vid.VdpuChkRefused++;
    if (RkgVidChkLogAgain(&Dev->Vid.VdpuChkLast, Dev->Vid.VdpuChkRefused, &Chk) != 0u) {
      Dev->Vid.VdpuChkLast = Chk;                  // 同一原因（项、寄存器组、偏移与读数都不变）只在第一次写行
      GpuLog('W', "video: vdpu power-on refused: item %lu %s 0x%03x = 0x%08x", (ULONG)Chk.Item,
             vidSpaceName(Chk.Space), Chk.Off, Chk.Val);
    }
    return RKG_VID_SEQ_FAILED;
  }
  vidPersistForSeq(Dev);                           // 序列开始前落盘（与 RkgVidUnitPowerOn 同一规则）
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, "vdpu-power-on", 0u);
  Ctx.Up = 1u;
  Ctx.AltNames = RkgVidVdpuSeqNames;               // 回退的 D 行改称 vdpu-rollback（公共段的表不在单元描述里）
  Ctx.AltNamesCount = RKG_VID_VDPU_SEQ_NAMES;
  RtlZeroMemory(&FailUp, sizeof(FailUp));
  RtlZeroMemory(&FailRoll, sizeof(FailRoll));
  Res = RkgVidVdpuSeqPowerOn(&RkgVidSeqCb, &Ctx, &FailUp, &FailRoll);
  if (Res != RKG_VID_SEQ_DONE) {
    RkgVidSeqLogFail("vdpu-power-on", &FailUp);
    if (Fail != NULL) {
      *Fail = FailUp;
    }
    if (Res == RKG_VID_SEQ_BROKEN) {
      RkgVidSeqLogFail("vdpu-rollback", &FailRoll);
      if (Roll != NULL) {
        *Roll = FailRoll;
      }
      GpuLog('E', "video: vdpu power-on failed; the common segment stays broken until the device restarts");
      RkgVidUnitBroken(Dev, Unit);                 // 读写都在 CtlLock 内（调用者持锁）
    }
    return Res;                                    // 掩码保持 0：调用者整条不执行
  }
  Dev->Vid.VdpuRefs = NewRefs;
  GpuLog('I', "video: vdpu power-on done (refs 0x%02lx)", Dev->Vid.VdpuRefs);
  return RKG_VID_SEQ_DONE;
}

// 放引用。返回 RKG_VID_SEQ_DONE（没有持有、别的单元还占着，或公共段下电完成）/ _BROKEN（下电失败，单元已标失效）
uint32_t
RkgVidVdpuPut (PGPU_DEVICE Dev, ULONG Unit, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_SEQ_FAIL FailDown;
  uint32_t         PowerDown;
  uint32_t         Res;

  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  if (Unit >= 32u) {                               // 调用契约之外的单元号：不写任何寄存器
    GpuLog('W', "video: vdpu put refused: unit %lu is out of range", (ULONG)Unit);
    return RKG_VID_SEQ_FAILED;
  }
  if ((Dev->Vid.VdpuRefs & RKG_VID_VDPU_REF(Unit)) == 0u) {
    return RKG_VID_SEQ_DONE;                       // 没有持有（重复的放）：掩码不变，不产生写
  }
  Dev->Vid.VdpuRefs = RkgVidVdpuPutPlan(Dev->Vid.VdpuRefs, Unit, &PowerDown);   // 先清位（与下电的结果无关）
  if (PowerDown == 0u) {
    return RKG_VID_SEQ_DONE;                       // 还有别的使用者：到此为止，不产生写
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    Dev->Vid.VdpuNoMapRefused++;
    if (Dev->Vid.VdpuNoMapRefused == 1u) {         // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: vdpu put refused: PMU %p or CRU %p is not mapped", Dev->Pmu, Dev->Cru);
    }
    return RKG_VID_SEQ_BROKEN;
  }
  vidPersistForSeq(Dev);                           // 序列开始前落盘
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, "vdpu-power-off", 0u);
  RtlZeroMemory(&FailDown, sizeof(FailDown));
  Res = RkgVidVdpuSeqPowerOff(&RkgVidSeqCb, &Ctx, &FailDown);
  if (Res == RKG_VID_SEQ_DONE) {
    GpuLog('I', "video: vdpu power-off done");
    return RKG_VID_SEQ_DONE;
  }
  RkgVidSeqLogFail("vdpu-power-off", &FailDown);
  if (Fail != NULL) {
    *Fail = FailDown;
  }
  GpuLog('E', "video: vdpu power-off failed; the common segment stays broken until the device restarts");
  RkgVidUnitBroken(Dev, Unit);
  return RKG_VID_SEQ_BROKEN;
}

// ---- 低速段的取与放（GATE_CON(44) bit1、5 的引用计数，video_calc.h 的 VID-PLAT-PWR-LOW 一段） ------------------------
// 与公共段同一形状：按单元号的位掩码（GPU_VIDEO 的 VdpuLows），掩码由 0 变非 0 时执行低速段的上电表、由非 0 变 0 时
//   执行下电表，其余只更新掩码、不写寄存器（判定与表在 video_calc.h 的 RkgVidVdpuLowStep / RkgVidVdpuLowRun）。低速段
//   的表经 RkgVidSeqCbCru 执行：每一笔 CRU 写之前写一行 D 并落盘（`video: vdpu-low-get step 1 cru 0x8b0 <= ...`），
//   其它单元的 CRU 表仍不写（通用执行器只覆盖 PMU 与 vdec0 窗口）；每个取与放另写一行，写出单元、掩码前后的值与
//   是否执行了表。表执行失败时掩码不变、返回 _FAILED（失败行写出步号、偏移、期望值与读数）。只在持 CtlLock 的
//   PASSIVE 路径上改；调用者先取公共段、再取本段，放的次序相反
static VOID
vidVdpuLowLogDone (PCSTR Verb, ULONG Unit, uint32_t Old, uint32_t New, uint32_t Action)
{
  GpuLog('I', "video: vdpu-low %s done: unit %lu, refs 0x%02lx -> 0x%02lx, table %s", Verb, (ULONG)Unit,
         (unsigned long)Old, (unsigned long)New,
         (Action == RKG_VID_VDPU_LOW_UP) ? "up ran" : ((Action == RKG_VID_VDPU_LOW_DOWN) ? "down ran" : "not run"));
}

uint32_t
RkgVidVdpuLowGet (PGPU_DEVICE Dev, ULONG Unit)
{
  RKG_VID_VDPU_LOW_RUN Run;
  RKG_VID_SEQ_CTX      Ctx;
  uint32_t             Old;
  uint32_t             Bit;

  if (Unit >= 32u) {                               // 调用契约之外的单元号：不写任何寄存器
    GpuLog('W', "video: vdpu-low get refused: unit %lu is out of range", (ULONG)Unit);
    return RKG_VID_SEQ_FAILED;
  }
  Bit = RKG_VID_VDPU_LOW_BIT(Unit);
  Old = Dev->Vid.VdpuLows;
  if ((Old & Bit) != 0u) {
    vidVdpuLowLogDone("get", Unit, Old, Old, RKG_VID_VDPU_LOW_NONE);
    return RKG_VID_SEQ_DONE;                       // 本单元已经占着：掩码不变，不产生写
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    Dev->Vid.VdpuLowNoMapRefused++;
    if (Dev->Vid.VdpuLowNoMapRefused == 1u) {     // 同一原因只在第一次写行，之后只计数
      GpuLog('W', "video: vdpu-low get refused: PMU %p or CRU %p is not mapped", Dev->Pmu, Dev->Cru);
    }
    return RKG_VID_SEQ_FAILED;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, RKG_VID_VDPU_LOW_SEQ_GET, 0u);
  Ctx.AltNames = RkgVidVdpuLowSeqNames;           // 低速段的表不在单元描述里：写前通知的名字经 AltNames 给出
  Ctx.AltNamesCount = RKG_VID_VDPU_LOW_SEQ_NAMES;
  if (RkgVidVdpuLowRun(&RkgVidSeqCbCru, &Ctx, Old, Bit, 1u, &Run) == 0u) {
    RkgVidSeqLogFail(RKG_VID_VDPU_LOW_SEQ_GET, &Run.Seq);
    GpuLog('E', "video: vdpu-low get failed: unit %lu, refs 0x%02lx unchanged, table up ran (the low-speed gates may "
           "be on); the caller keeps the common segment reference", (ULONG)Unit, (unsigned long)Old);
    return RKG_VID_SEQ_FAILED;
  }
  Dev->Vid.VdpuLows = Run.Mask;
  vidVdpuLowLogDone("get", Unit, Old, Run.Mask, Run.Action);
  return RKG_VID_SEQ_DONE;
}

uint32_t
RkgVidVdpuLowPut (PGPU_DEVICE Dev, ULONG Unit)
{
  RKG_VID_VDPU_LOW_RUN Run;
  RKG_VID_SEQ_CTX      Ctx;
  uint32_t             Old;
  uint32_t             Bit;

  if (Unit >= 32u) {
    GpuLog('W', "video: vdpu-low put refused: unit %lu is out of range", (ULONG)Unit);
    return RKG_VID_SEQ_FAILED;
  }
  Bit = RKG_VID_VDPU_LOW_BIT(Unit);
  Old = Dev->Vid.VdpuLows;
  if ((Old & Bit) == 0u) {
    vidVdpuLowLogDone("put", Unit, Old, Old, RKG_VID_VDPU_LOW_NONE);
    return RKG_VID_SEQ_DONE;                       // 没有持有（重复的放）：掩码不变，不产生写
  }
  if (Dev->Pmu == NULL || Dev->Cru == NULL) {
    Dev->Vid.VdpuLowNoMapRefused++;
    if (Dev->Vid.VdpuLowNoMapRefused == 1u) {
      GpuLog('W', "video: vdpu-low put refused: PMU %p or CRU %p is not mapped", Dev->Pmu, Dev->Cru);
    }
    return RKG_VID_SEQ_FAILED;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, RKG_VID_VDPU_LOW_SEQ_PUT, 0u);
  Ctx.AltNames = RkgVidVdpuLowSeqNames;
  Ctx.AltNamesCount = RKG_VID_VDPU_LOW_SEQ_NAMES;
  if (RkgVidVdpuLowRun(&RkgVidSeqCbCru, &Ctx, Old, Bit, 0u, &Run) == 0u) {
    RkgVidSeqLogFail(RKG_VID_VDPU_LOW_SEQ_PUT, &Run.Seq);
    GpuLog('E', "video: vdpu-low put failed: unit %lu, refs 0x%02lx unchanged, table down ran; the low-speed gates "
           "may still be on", (ULONG)Unit, (unsigned long)Old);
    return RKG_VID_SEQ_FAILED;
  }
  Dev->Vid.VdpuLows = Run.Mask;
  vidVdpuLowLogDone("put", Unit, Old, Run.Mask, Run.Action);
  return RKG_VID_SEQ_DONE;
}

// ---- "在运行"标志（三个单元同一份） ----------------------------------------------------------------------------------
// 标志只能在与 ISR 互斥的地方改（同 HwOn）：同步例程在 DIRQL 下执行，ISR 进来时要么看到旧值，要么看到新值，不会读到
//   写了一半的状态
typedef struct _VID_RUN_CTX {
  PGPU_DEVICE Dev;
  ULONG       Ix;
  BOOLEAN     On;
} VID_RUN_CTX;

static BOOLEAN
vidSyncSetRunning (PVOID Ctx)
{
  VID_RUN_CTX *C = (VID_RUN_CTX *)Ctx;

  C->Dev->Vid.Unit[C->Ix].Running = C->On;
  return TRUE;
}

VOID
RkgVidUnitSetRunning (PGPU_DEVICE Dev, ULONG Ix, BOOLEAN On)
{
  VID_RUN_CTX C;

  C.Dev = Dev;
  C.Ix = Ix;
  C.On = On;
  if (!Dev->IrqConnected || !RkgDxgkSynchronize(Dev, vidSyncSetRunning, &C)) {
    Dev->Vid.Unit[Ix].Running = On;
  }
}

BOOLEAN
RkgVidIsRunning (PGPU_DEVICE Dev)
{
  return Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running;
}

// ---- vdec0 的快照日志 -------------------------------------------------------------------------------------------------
// 快照的两行日志（diagnostics/reference.md 的原文格式）。调用者保证快照有效（Valid = 1）；
// gpll 的 MHz 按 kHz 四舍五入，模式不是 PLL 时它只是按 m/p/s 算出的数，仅用于日志。
VOID
RkgVidSnapLog (PGPU_DEVICE Dev, const RKG_VID_SNAP *Snap)
{
  RKG_VID_GPLL G;

  UNREFERENCED_PARAMETER(Dev);
  RkgVidGpll(Snap, &G);
  GpuLog('I', "video: snapshot pmu 10c=%08x 118=%08x 120=%08x 14c=%08x 180=%08x 1a0=%08x 1f0=%08x 1f8=%08x 290=%08x",
         Snap->Req, Snap->Ack, Snap->Idle, Snap->Pwr, Snap->Status, Snap->MemPwr, Snap->Chain, Snap->MemStatus,
         Snap->Repair);
  GpuLog('I', "video: snapshot cru sel89=%08x sel90=%08x sel91=%08x sel98=%08x sel99=%08x gate40=%08x gate44=%08x "
         "gate45=%08x rst40=%08x rst44=%08x gpll=%lu",
         Snap->Sel89, Snap->Sel90, Snap->Sel91, Snap->Sel98, Snap->Sel99, Snap->Gate40, Snap->Gate44, Snap->Gate45,
         Snap->Rst40, Snap->Rst44, (ULONG)((G.Khz + 500u) / 1000u));
}

// 读一次 vdec0 的快照并写两行日志（启动设备成功后的调用点，见 design.md 的"触发条件"）。
// PMU 或 CRU 没有映射时不读、不写两行日志，只写一行 W 说明原因。
VOID
RkgVidSnapshot (PGPU_DEVICE Dev, RKG_VID_SNAP *Snap)
{
  RKG_VID_USNAP S;

  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &S);
  *Snap = S.Vdec0;
  if (Snap->Valid == 0u) {
    GpuLog('W', "video: snapshot skipped: PMU %p or CRU %p is not mapped", Dev->Pmu, Dev->Cru);
    return;
  }
  RkgVidSnapLog(Dev, Snap);
}

// ---- vdec0 的单元描述 -------------------------------------------------------------------------------------------------
static PCSTR const vidSeqResetSoft = "reset-soft";
static PCSTR const vidSeqResetHard = "reset-hard";
static PCSTR const vidSeqMmuOff = "mmu-off";
static PCSTR const vidSeqIrqOn = "irq-mask-on";       // 上电链第 9 步：两组 INT_MASK ← 两位
static PCSTR const vidSeqIrqOff = "irq-mask-off";     // 下电链第 1 步与上电链失败时的回退：两组 INT_MASK ← 0


static uint32_t
vidVdec0CanPowerOn (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidCanPowerOn(&S->Vdec0, Chk);
}

static uint32_t
vidVdec0CanAccess (const RKG_VID_USNAP *S, RKG_VID_CHK *Chk)
{
  return RkgVidCanAccess(&S->Vdec0, Chk);
}

// vdec0 的上电表：公共段的引用为 0（vdec0 是第一个使用者）时走原表 RkgVidSeqUp，写序与起点逐笔相同；公共段已有
//   别的使用者（vdec1、AV1 单独取过公共段）时走 vdec0 段的拆分表。成功置 vdec0 的引用位（探测的上电与下电也走
//   这里，取放对称）。读表与置位都在持 CtlLock 的调用者上下文里
static uint32_t
vidVdec0SeqPowerOn (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll)
{
  RKG_VID_SEQ_CTX *C = (RKG_VID_SEQ_CTX *)Ctx;
  uint32_t         Refs = C->Dev->Vid.VdpuRefs;
  uint32_t         Res;

  if (Refs == 0u) {
    GpuLog('I', "video: vdec0 power-on: first user (refs 0x%04lx), full table", (ULONG)Refs);
    Res = RkgVidSeqPowerOn(Cb, Ctx, Fail, Roll);
  } else {
    GpuLog('I', "video: vdec0 power-on: common segment held (refs 0x%04lx), segment table", (ULONG)Refs);
    Res = RkgVidVdec0SegPowerOn(Cb, Ctx, Fail, Roll);
  }
  if (Res == RKG_VID_SEQ_DONE) {
    C->Dev->Vid.VdpuRefs |= RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0);
  }
  return Res;
}

// vdec0 的下电表：vdec0 是最后一个使用者（掩码里除它之外没有别人）时走原表 RkgVidSeqDown，写序与起点逐笔相同；
//   公共段还有别的使用者时只执行 vdec0 段的下电表。成功清 vdec0 的引用位
static uint32_t
vidVdec0SeqPowerOff (const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX *C = (RKG_VID_SEQ_CTX *)Ctx;
  uint32_t         Others = C->Dev->Vid.VdpuRefs & ~RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0);
  uint32_t         Res;

  if (Others == 0u) {
    Res = RkgVidSeqPowerOff(Cb, Ctx, Fail);
  } else {
    Res = RkgVidVdec0SegPowerOff(Cb, Ctx, Fail);
  }
  if (Res == RKG_VID_SEQ_DONE) {
    C->Dev->Vid.VdpuRefs &= ~RKG_VID_VDPU_REF(RKG_VID_UNIT_VDEC0);
  }
  return Res;
}

// 探测的两段在"按需探测"一节
static BOOLEAN vidVdec0ProbeHaveWin(PGPU_DEVICE Dev);
static BOOLEAN vidVdec0ProbeBody(PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                                 rkgpu_esc_video_probe_out *Out);
// 上电链与下电链的入口在文件末尾（vidVdec0LifeUp 与 vidVdec0ChainDown 两处）：描述里的
//   ChainUp / ChainDown 指向它们，运行时电源按单元的链上下电
static BOOLEAN vidVdec0LifeUp(PGPU_DEVICE Dev);
static BOOLEAN vidVdec0ChainDown(PGPU_DEVICE Dev);

const RKG_VID_UNIT_DESC RkgVidUnitDescVdec0 = {
  .Ix = RKG_VID_UNIT_VDEC0,
  .Tag = "", .Broken = "video unit marked broken",
  .SeqUp = "power-on", .SeqDown = "power-off", .SeqRoll = "rollback",
  .ChkPowerOn = "power-on", .ChkAccess = "access", .ChkPmuCru = NULL, .CoreTag = { NULL, NULL },
  .Names = RkgVidVdec0SeqNames, .NameCount = RKG_VID_VDEC0_SEQ_NAMES,
  .SnapRegs = RkgVidSnapRegs, .SnapCount = RKG_VID_SNAP_REGS,
  .CanPowerOn = vidVdec0CanPowerOn, .CanAccess = vidVdec0CanAccess,
  .SeqPowerOn = vidVdec0SeqPowerOn, .SeqPowerOff = vidVdec0SeqPowerOff,
  .ChainUp = vidVdec0LifeUp, .ChainDown = vidVdec0ChainDown,
  .SwName = RKG_VID_SW_EN_REG_NAME, .SwNameA = "VideoEnable", .SwUnit = "the video unit",
  .SwOnWhen = "when the node is first used (a video context or the first submission)", .SwDefaultOn = 1u,
  .ProbeVersion = 2u, .ProbeVdec0 = TRUE, .ProbeRefMode = RKG_VID_PROBE_REF_MODE,
  .ProbeRefNoWin = RKG_VID_PROBE_REF_NOWIN_VDEC0, .ProbeHaveWin = vidVdec0ProbeHaveWin, .ProbeBody = vidVdec0ProbeBody,
  .ProbeAfter = NULL,
};

// ---- 复位、两组 IOMMU 的分页与设备级空页目录（VID-PLAT-RST、VID-MMU-RKMMU） -------------------------------------------
// 步骤表与执行在 video_calc.h（reset/design.md、rk-iommu/design.md 逐值生成），本段经公共回调 RkgVidSeqCb 执行，提供
// 空页目录的分配与释放、以及两个硬件入口 RkgVidReset、RkgVidMmuOff。两个入口都不做"能否访问"判定：
// 调用者（探测模式 2 与上电链）已经判定过；它们只核对窗口是否映射，没有映射时一笔都不写。
// 编码核与 AV1 的复位不在这里：两个单元各自核对窗口与判定。三个单元的复位入口都由 vdec.c 的复位体 vidRecoverRun
// 经引擎描述调用；单引擎复位、整卡复位与慢复位都经由它（reset/design.md 的"整卡复位"一节）。

// vdec0 窗口的两项前提：已映射、资源表认出了它。没有时按 STATUS_DEVICE_NOT_READY 拒绝，原因行只在第一次写
static NTSTATUS
vidWinOk (PGPU_DEVICE Dev)
{
  if (Dev->Vid.HaveWindow != FALSE && Dev->Vid.Vdec0 != NULL) {
    return STATUS_SUCCESS;
  }
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].WinRefused++;
  if (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].WinRefused == 1u) {
    GpuLog('W', "video: vdec0 window is not mapped (window 0x%08llx, mapped %p); the power-on chain, the reset and the "
           "IOMMU sequences are skipped", (unsigned long long)Dev->Vid.Vdec0Phys.QuadPart, Dev->Vid.Vdec0);
  }
  return STATUS_DEVICE_NOT_READY;
}

// 设备级的空页目录：第一次需要时分配，此后一直用同一张（本批不建上下文，也不映射任何页，打开分页只写它的地址）。
// 分配照 GPU 页表预留区叶表的做法（gem.c 的表页缓存：4 KiB 页、写合并映射、发出前已清零），核对清零之后只做一次
// dsb sy、不做 DC 清理——写合并映射的写不经过数据缓存，IOMMU 之后从内存读到的是清零后的整页。出参 Dte 是它的
// 物理地址按第 2 版编码（RkgVidMmuEnt，最高 40 位）。
static NTSTATUS
vidMmuDir (PGPU_DEVICE Dev, uint32_t *Dte)
{
  PVOID    Cpu = NULL;
  ULONG64  Pa = 0;
  NTSTATUS St;
  uint32_t Bad;
  uint32_t Val;

  *Dte = 0u;
  if (Dev->Vid.MmuDirCpu == NULL) {
    St = RkgTablePageAlloc(RkgEng(Dev), &Cpu, &Pa);
    if (!NT_SUCCESS(St)) {
      Dev->Vid.MmuDirRefused++;
      if (Dev->Vid.MmuDirRefused == 1u) {       // 同一原因只在第一次写行，之后只计数
        GpuLog('W', "video: empty page directory refused: table page allocation failed 0x%08x", St);
      }
      return St;
    }
    Bad = RkgVidMmuDirEmpty((const uint32_t *)Cpu);
    if (Bad != 0u) {                            // 没有清零的表页不写进 DTE_ADDR：非 0 项会被硬件当成有效目录项
      Val = ((const uint32_t *)Cpu)[Bad - 1u];  // 还回表页之前取出这一项的读数
      RkgTablePageFree(RkgEng(Dev), Cpu, Pa);
      GpuLog('E', "video: empty page directory: entry %lu of the table page is 0x%08x, not zero; paging not opened",
             (ULONG)Bad, Val);
      return STATUS_UNSUCCESSFUL;
    }
    GpuBarrier();                               // dsb sy：清零先于 DTE_ADDR 的写可见（之后不再改这张页）
    Dev->Vid.MmuDirCpu = Cpu;
    Dev->Vid.MmuDirPa = Pa;
    GpuLog('I', "video: empty page directory at %016llx: %lu entries, %lu bytes, all invalid",
           (unsigned long long)Pa, (ULONG)RKG_VID_MMU_DIR_ENTRIES, (ULONG)RKG_VID_MMU_DIR_BYTES);
  }
  *Dte = RkgVidMmuEnt(Dev->Vid.MmuDirPa, RKG_VID_MMU_ENT_VALID);
  return STATUS_SUCCESS;
}

// 设备级空页目录的物理地址（第 2 版编码）：vdec0 与编码核共用同一张，第一次需要时分配。编码核的探测模式 2 打开
//   两组分页也用它（video_venc_hw.c 的 vidVencResetPaging），两个单元的分页因而是同一张空目录。*Dte 为 0 时按分配
//   状态返回（STATUS_INSUFFICIENT_RESOURCES 或 STATUS_UNSUCCESSFUL）
NTSTATUS
RkgVidMmuDirDte (struct _GPU_DEVICE *Dev, uint32_t *Dte)
{
  return vidMmuDir(Dev, Dte);
}

// 释放设备级的空表页（拆除设备时由 device.c 的 GpuVidUnmap 调用）：vdec0 的空页目录与 AV1 空 VSI 目录的两页
//   （PTA 页与目录，video_av1_hw.c 的 vidAv1MmuDir 建立）。此后打开分页会重新分配
VOID
RkgVidMmuDirFree (struct _GPU_DEVICE *Dev)
{
  if (Dev->Vid.MmuDirCpu != NULL) {
    RkgTablePageFree(RkgEng(Dev), Dev->Vid.MmuDirCpu, Dev->Vid.MmuDirPa);
    Dev->Vid.MmuDirCpu = NULL;
    Dev->Vid.MmuDirPa = 0;
  }
  // AV1 的两页随同一处释放：拆除设备时两块 AV1 窗口与 vdec0 窗口一起解映射，分页不再打开，这两页不会再被
  //   硬件按表页访问；不在这里还的话表页缓存的 PagesInUse 不归零，设备删除时整块缓存只能保留
  if (Dev->Vid.Av1PtaCpu != NULL) {
    RkgTablePageFree(RkgEng(Dev), Dev->Vid.Av1PtaCpu, Dev->Vid.Av1PtaPa);
    Dev->Vid.Av1PtaCpu = NULL;
    Dev->Vid.Av1PtaPa = 0;
  }
  if (Dev->Vid.Av1DirCpu != NULL) {
    RkgTablePageFree(RkgEng(Dev), Dev->Vid.Av1DirCpu, Dev->Vid.Av1DirPa);
    Dev->Vid.Av1DirCpu = NULL;
    Dev->Vid.Av1DirPa = 0;
  }
}

// 复位：Hard 为 0 走软复位的步骤表（不动 IOMMU 的分页），非 0 走硬复位的步骤表并重新打开两组分页。硬复位的失败
// 分段由 RkgVidSeqResetHard 的 Run->Stage 给出：1、2 是复位本身，3、4 是复位之后打开分页与打开之后的确认。
// 已打开的分组按"关闭分页"倒序关掉；关不掉时状态记为"失效"（reset/design.md 的"失败处理"表）。
NTSTATUS
RkgVidReset (struct _GPU_DEVICE *Dev, ULONG Hard, RKG_VID_SEQ_RST *Rst, RKG_VID_SEQ_FAIL *Fail)
{
  RKG_VID_SEQ_CTX      Ctx;
  RKG_VID_SEQ_FAIL FailSoft;
  RKG_VID_SEQ_RST  Run;
  RKG_VID_SEQ_RST *P = (Rst != NULL) ? Rst : &Run;
  uint32_t         Dte;
  uint32_t         Res;
  NTSTATUS         St;

  RtlZeroMemory(P, sizeof(*P));
  if (Fail != NULL) {
    RtlZeroMemory(Fail, sizeof(*Fail));
  }
  St = vidWinOk(Dev);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  if (Hard == 0u) {
    RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, vidSeqResetSoft, 0u);
    RtlZeroMemory(&FailSoft, sizeof(FailSoft));
    if (RkgVidSeqSoftReset(&RkgVidSeqCb, &Ctx, &FailSoft) != 0u) {
      GpuLog('I', "video: reset soft done");
      return STATUS_SUCCESS;
    }
    RkgVidSeqLogFail("reset-soft", &FailSoft);
    if (Fail != NULL) {
      *Fail = FailSoft;
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  // 硬复位之后要重新打开两组分页，先把空页目录准备好：分配失败时一笔寄存器都不写
  St = vidMmuDir(Dev, &Dte);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, vidSeqResetHard, 0u);
  Res = RkgVidSeqResetHard(&RkgVidSeqCb, &Ctx, Dte, P);
  if (Res == RKG_VID_MMU_OK) {
    GpuLog('I', "video: reset hard done; paging reopened on both groups (dte 0x%08x)", Dte);
    return STATUS_SUCCESS;
  }
  if (P->Stage == 3u) {                        // 复位之后的重新打开分页：组的失败步在 P->Mmu.Seq
    RkgVidSeqLogFailGroup("mmu-on", P->Mmu.Group, &P->Mmu.Seq);
    if (Fail != NULL) {
      *Fail = P->Mmu.Seq;
    }
    if (Res == RKG_VID_MMU_BROKEN) {
      RkgVidSeqLogFailGroup("mmu-off", P->Mmu.RollGroup, &P->Mmu.Roll);
    }
  } else {
    RkgVidSeqLogFail("reset-hard", &P->Seq);      // 复位表、退出复位的确认，或打开之后的确认
    if (Fail != NULL) {
      *Fail = P->Seq;
    }
    if (P->Stage == 4u && Res == RKG_VID_MMU_BROKEN) {
      RkgVidSeqLogFailGroup("mmu-off", P->Mmu.Group, &P->Mmu.Seq);   // 确认失败之后关闭两组也失败
    }
  }
  if (Res == RKG_VID_MMU_BROKEN) {
    GpuLog('E', "video: paging close failed; video unit marked broken until the device restarts");
    RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC0);
  }
  return STATUS_IO_DEVICE_ERROR;
}

// 关闭两组分页（rk-iommu/design.md"关闭分页"）：先组 1 后组 0。任一组失败时不再继续，状态记为"失效"——这一组的
// 分页状态不明，之后的访问可能落到不属于视频单元的内存上。
NTSTATUS
RkgVidMmuOff (struct _GPU_DEVICE *Dev, RKG_VID_MMU_RUN *Run)
{
  RKG_VID_SEQ_CTX Ctx;
  NTSTATUS    St;

  RtlZeroMemory(Run, sizeof(*Run));
  St = vidWinOk(Dev);
  if (!NT_SUCCESS(St)) {
    return St;                          // 窗口没有映射：不写任何寄存器，分页状态无从谈起
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, vidSeqMmuOff, 0u);
  if (RkgVidMmuOffRun(&RkgVidSeqCb, &Ctx, Run) == RKG_VID_MMU_OK) {
    return STATUS_SUCCESS;
  }
  RkgVidSeqLogFailGroup("mmu-off", Run->Group, &Run->Seq);
  GpuLog('E', "video: paging close failed; video unit marked broken until the device restarts");
  RkgVidUnitBroken(Dev, RKG_VID_UNIT_VDEC0);
  return STATUS_IO_DEVICE_ERROR;
}

// 把两组 IOMMU 的 INT_MASK 写回页错误与总线错两位（VID-ENG-RST）。复位之后要补写一次：硬复位的第 1 段把两组寄存器
// 拉回复位值，屏蔽随之回到 0，之后的页错误与总线错不再上报，节点 1 会一直等一个不会来的中断。窗口没有映射时一笔
// 都不写（单元已经断电，读窗口会挂总线），与三个复位入口同一做法。
NTSTATUS
RkgVidIrqMaskOn (struct _GPU_DEVICE *Dev)
{
  RKG_VID_SEQ_CTX      Ctx;
  RKG_VID_SEQ_FAIL Fail;
  NTSTATUS         St;

  // 两个前提各自判定，不靠调用者：视频不在运行时一笔寄存器都不写（读断电单元的窗口会挂总线），窗口没有映射时同样
  //   一笔都不写。前者由本函数自己核，后者由 vidWinOk 核
  if (RkgVidIsRunning(Dev) == FALSE) {
    return STATUS_DEVICE_NOT_READY;
  }
  RtlZeroMemory(&Fail, sizeof(Fail));
  St = vidWinOk(Dev);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, vidSeqIrqOn, 0u);
  if (RkgVidSeqIrqMaskOn(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("irq-mask-on", &Fail);
    return STATUS_IO_DEVICE_ERROR;
  }
  return STATUS_SUCCESS;
}

// ---- 按需探测（Escape VIDEO_PROBE，入参 rkgpu_esc_video_probe_in、出参 rkgpu_esc_video_probe_out）-------------------
// 一个入口 RkgVidProbe，按单元描述分发（单元 0 是 vdec0，单元 1 是 vdec1，单元 2 是 AV1，单元 3、4 是编码核 0、1，
//   单元 5 是 VDPU121，单元 6 是 rkjpegd，单元 7 是 VEPU121，单元 8 是 RGA3，单元 9 是 IEP2）。公共段：
//   拷入参、清出参、入参校验（单元与模式不合法返回 STATUS_INVALID_PARAMETER，不出参）、持 CtlLock、开始行落盘、上电前的
//   vdec0 快照（写两行 video: snapshot，平铺进出参第一行）、探测整次成功时结束单元的原因段、结果行。
//   描述的 ProbeVdec0 为 TRUE 的单元（vdec0 与 AV1：PD_AV1 挂在 PD_VDPU 下）另由公共段做：没有窗口与"视频在运行"两种拒绝、
//   vdec0 的上电（"失效"拒绝、判定拒绝与序列失败都停在这里）、上电后快照、本单元的探测体、vdec0 的下电（探测体返回 TRUE 时
//   不下电）与下电后快照、本单元的收尾（ProbeAfter）。别的单元（编码核：PD_VENC0 挂在 PD_VCODEC 下，与 PD_VDPU 无关；
//   vdec1：经公共段的取放单独上电）的探测体自己做入口判定、上电与下电。
//   单元 0：模式 0 不访问 vdec0 的寄存器；模式 1 在上电与下电之间用上电后的快照做"能否访问"判定（不通过时按 design.md
//   "失败与回退"整条下电，不读），通过后先落盘再读产品号与两组 IOMMU 的 11 个寄存器（video_calc.h 的 RkgVidProbeReadOff
//   表，只读不写窗口），读数进出参并判定有效性；模式 2 同模式 1 的判定与读数，中间加两段——先软复位，再硬复位（硬复位之后
//   按 IOMMU 的"打开分页"表重新打开两组分页，中断屏蔽写 0），读数之后关闭两组分页再下电。两段的失败阶段分别是 7（复位）与
//   8（IOMMU 打开或关闭）：硬复位的分段 1、2 记 7，分段 3、4（重新打开分页与打开之后的确认）记 8。
//   单元 2 的探测体在 video_av1_hw.c，单元 3、4 的在 video_venc_hw.c，单元 1 的在 video_vdec1_hw.c（经 RkgVidVdpuGet /
//   RkgVidVdpuPut 取放公共段，出参追加 SnapVdec1 的三行）。单元 9 的探测体在 video_iep2_hw.c（经 RkgVidVdpuGet /
//   RkgVidVdpuLowGet 取放公共段与低速段，出参追加 IEP2 段）。单元 5 的探测体在 video_v121_hw.c，单元 6 的在
//   video_jpgd_hw.c，单元 7、8 的各核共用一个探测体（video_jpege_hw.c、video_rga3_hw.c，挂在核 0 的描述上）；
//   单元号到描述的映射见 vidProbeUnitOf。

// 入口与公共段的拒绝原因行（三个单元同一份）。每个原因只在第一次写一行，之后只计数（GPU_VIDEO 的 ProbeRefused[]，
//   Interlocked 累加：入参的拒绝在 CtlLock 之外发生）。这些原因在本次加载期间都不会变化（窗口在启动设备时定死），不是
//   探测中会变化的状态。Unit 与 Mode 是收到的取值
VOID
RkgVidProbeRefuseLog (PGPU_DEVICE Dev, ULONG Why, ULONG Unit, ULONG Mode)
{
  ULONG Core = (Unit == RKG_VID_PROBE_UNIT_VENC1) ? 1u : 0u;

  if (Why >= RKG_VID_PROBE_REF_TOTAL || InterlockedIncrement(&Dev->Vid.ProbeRefused[Why]) != 1) {
    return;
  }
  switch (Why) {
  case RKG_VID_PROBE_REF_UNIT:
    GpuLog('W', "video: probe refused: unit %lu must be 0 (vdec0), 1 (vdec1), 2 (av1), 3 or 4 (the encoders), "
           "5 (vdp121), 6 (jpegd), 7 (jpege), 8 (rga3) or 9 (iep2)", Unit);
    break;
  case RKG_VID_PROBE_REF_MODE:
    GpuLog('W', "video: probe refused: mode %lu must be 0, 1 or 2", Mode);
    break;
  case RKG_VID_PROBE_REF_NOWIN_VDEC0:
    GpuLog('W', "video: probe refused: mode %lu has no vdec0 window", Mode);
    break;
  case RKG_VID_PROBE_REF_NOWIN_AV1:
    GpuLog('W', "video: probe refused: mode %lu has no av1 window", Mode);
    break;
  case RKG_VID_PROBE_REF_BUSY_VIDEO:
    GpuLog('W', "video: probe refused: mode %lu while the video unit is running (Parameters\\VideoEnable): power it "
           "off first (stop the device or go to D3)", Mode);
    break;
  case RKG_VID_PROBE_REF_MODE_VENC:
    GpuLog('W', "video: probe refused: unit %lu mode %lu must be 0 (power only), 1 (read only) or 2 "
           "(reset and iommu paging)", Unit, Mode);
    break;
  case RKG_VID_PROBE_REF_NOWIN_VENC:
    GpuLog('W', "video: probe refused: unit %lu mode %lu has no encoder window for that core "
           "(0x%08llx core, 0x%08llx iommu)", Unit, Mode,
           (unsigned long long)((Core != 0u) ? RKG_VID_WIN_VENC1_PHYS : RKG_VID_WIN_VENC0_PHYS),
           (unsigned long long)((Core != 0u) ? RKG_VID_WIN_VENC1_MMU_PHYS : RKG_VID_WIN_VENC0_MMU_PHYS));
    break;
  case RKG_VID_PROBE_REF_NOPMU_VENC:
    GpuLog('W', "video: probe refused: the pmu or cru window is not mapped (pmu %p, cru %p); the encoder "
           "snapshot cannot be read", (void *)Dev->Pmu, (void *)Dev->Cru);
    break;
  case RKG_VID_PROBE_REF_BUSY_VENC:
    GpuLog('W', "video: probe refused: unit %lu mode %lu while the encoder is powered by the power-on chain (EncOn=%u "
           "EncRunning=%u, Parameters\\VideoEnc=%lu): power it off first (stop the device or go to D3) -> "
           "STATUS_DEVICE_BUSY", Unit, Mode, (ULONG)Dev->Vid.EncOn, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Running,
           Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable);
    break;
  case RKG_VID_PROBE_REF_NOPMU_VDEC1:
    GpuLog('W', "video: probe refused: the pmu or cru window is not mapped (pmu %p, cru %p); the vdec1 snapshot "
           "cannot be read", (void *)Dev->Pmu, (void *)Dev->Cru);
    break;
  case RKG_VID_PROBE_REF_NOWIN_VDEC1:
    GpuLog('W', "video: probe refused: unit %lu mode %lu has no vdec1 window", Unit, Mode);
    break;
  case RKG_VID_PROBE_REF_BROKEN_VDEC1:
    GpuLog('W', "video: probe refused: unit %lu mode %lu: the vdec1 unit is marked broken since an earlier failed "
           "sequence (Dec1State=%lu); it is not powered again until the device restarts -> "
           "STATUS_INVALID_DEVICE_STATE", Unit, Mode, Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].State);
    break;
  case RKG_VID_PROBE_REF_BUSY_VDEC1:
    GpuLog('W', "video: probe refused: unit %lu mode %lu while a video unit is running (vdec0 running %u, vdec1 "
           "running %u): power it off first (stop the device or go to D3) -> STATUS_DEVICE_BUSY", Unit, Mode,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running);
    break;
  case RKG_VID_PROBE_REF_NOPMU_VDPU121:
    GpuLog('W', "video: probe refused: the pmu or cru window is not mapped (pmu %p, cru %p); the vdp121 snapshot "
           "cannot be read", (void *)Dev->Pmu, (void *)Dev->Cru);
    break;
  case RKG_VID_PROBE_REF_NOWIN_VDPU121:
    GpuLog('W', "video: probe refused: unit %lu mode %lu has no vdp121 window (window 0x%08llx)", Unit, Mode,
           (unsigned long long)RKG_VID_WIN_VDPU121_PHYS);
    break;
  case RKG_VID_PROBE_REF_BROKEN_VDPU121:
    GpuLog('W', "video: probe refused: unit %lu mode %lu: the vdp121 unit is marked broken since an earlier failed "
           "sequence (V121State=%lu); it is not powered again until the device restarts -> "
           "STATUS_INVALID_DEVICE_STATE", Unit, Mode, Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].State);
    break;
  case RKG_VID_PROBE_REF_BUSY_VDPU121:
    GpuLog('W', "video: probe refused: unit %lu mode %lu while a video unit is running (vdec0 running %u, vdec1 "
           "running %u, vdp121 running %u): power it off first (stop the device or go to D3) -> STATUS_DEVICE_BUSY",
           Unit, Mode, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Running);
    break;
  case RKG_VID_PROBE_REF_NOPMU_JPGD:
    GpuLog('W', "video: probe refused: the pmu or cru window is not mapped (pmu %p, cru %p); the jpegd snapshot "
           "cannot be read", (void *)Dev->Pmu, (void *)Dev->Cru);
    break;
  case RKG_VID_PROBE_REF_NOWIN_JPGD:
    GpuLog('W', "video: probe refused: unit %lu mode %lu has no jpegd window (window 0x%08llx)", Unit, Mode,
           (unsigned long long)RKG_VID_WIN_JPEGD_PHYS);
    break;
  case RKG_VID_PROBE_REF_BROKEN_JPGD:
    GpuLog('W', "video: probe refused: unit %lu mode %lu: the jpegd unit is marked broken since an earlier failed "
           "sequence (JpgdState=%lu); it is not powered again until the device restarts -> "
           "STATUS_INVALID_DEVICE_STATE", Unit, Mode, Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].State);
    break;
  case RKG_VID_PROBE_REF_BUSY_JPGD:
    GpuLog('W', "video: probe refused: unit %lu mode %lu while a video unit is running (vdec0 running %u, vdec1 "
           "running %u, vdp121 running %u, jpegd running %u): power it off first (stop the device or go to D3) -> "
           "STATUS_DEVICE_BUSY", Unit, Mode, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Running);
    break;
  case RKG_VID_PROBE_REF_NOPMU_JPEGE:
    GpuLog('W', "video: probe refused: the pmu or cru window is not mapped (pmu %p, cru %p); the jpege snapshot "
           "cannot be read", (void *)Dev->Pmu, (void *)Dev->Cru);
    break;
  case RKG_VID_PROBE_REF_NOWIN_JPEGE:
    GpuLog('W', "video: probe refused: unit %lu mode %lu has no jpege window (window 0x%08llx)", Unit, Mode,
           (unsigned long long)RKG_VID_WIN_JPEGE_PHYS);
    break;
  case RKG_VID_PROBE_REF_BROKEN_JPEGE:
    GpuLog('W', "video: probe refused: unit %lu mode %lu: a selected jpege core is marked broken since an earlier "
           "failed sequence (core 0 0x%08x, core 1 0x%08x, core 2 0x%08x, core 3 0x%08x); it is not powered again "
           "until the device restarts -> STATUS_INVALID_DEVICE_STATE", Unit, Mode,
           Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].State, Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].State,
           Dev->Vid.Unit[RKG_VID_UNIT_JPEGE2].State, Dev->Vid.Unit[RKG_VID_UNIT_JPEGE3].State);
    break;
  case RKG_VID_PROBE_REF_BUSY_JPEGE:
    GpuLog('W', "video: probe refused: unit %lu mode %lu while a video unit is running (vdec0 %u, vdec1 %u, "
           "vdp121 %u, jpegd %u, jpege cores %u %u %u %u): power it off first (stop the device or go to D3) -> "
           "STATUS_DEVICE_BUSY", Unit, Mode, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE2].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE3].Running);
    break;
  case RKG_VID_PROBE_REF_NOPMU_RGA3:
    GpuLog('W', "video: probe refused: the pmu or cru window is not mapped (pmu %p, cru %p); the rga3 snapshot "
           "cannot be read", (void *)Dev->Pmu, (void *)Dev->Cru);
    break;
  case RKG_VID_PROBE_REF_NOWIN_RGA3:
    GpuLog('W', "video: probe refused: unit %lu mode %lu has no rga3 window for a selected core (core 0 mapped %u, "
           "core 1 mapped %u; the resource table has 0x%08llx core 0 and 0x%08llx core 1)", Unit, Mode,
           (ULONG)Dev->Vid.HaveRga30, (ULONG)Dev->Vid.HaveRga31,
           (unsigned long long)RKG_VID_WIN_RGA30_PHYS, (unsigned long long)RKG_VID_WIN_RGA31_PHYS);
    break;
  case RKG_VID_PROBE_REF_BROKEN_RGA3:
    GpuLog('W', "video: probe refused: unit %lu mode %lu: a selected rga3 core is marked broken since an earlier "
           "failed sequence (core 0 0x%08x, core 1 0x%08x); it is not powered again until the device restarts -> "
           "STATUS_INVALID_DEVICE_STATE", Unit, Mode, Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].State,
           Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].State);
    break;
  case RKG_VID_PROBE_REF_BUSY_RGA3:
    GpuLog('W', "video: probe refused: unit %lu mode %lu while a video unit is running (vdec0 %u, av1 %u, vdec1 %u, "
           "vdp121 %u, jpegd %u, jpege cores %u %u %u %u, rga3 cores %u %u): power it off first (stop the device or "
           "go to D3) -> STATUS_DEVICE_BUSY", Unit, Mode, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_AV1].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE2].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE3].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Running);
    break;
  case RKG_VID_PROBE_REF_NOPMU_IEP2:
    GpuLog('W', "video: probe refused: the pmu or cru window is not mapped (pmu %p, cru %p); the iep2 snapshot "
           "cannot be read", (void *)Dev->Pmu, (void *)Dev->Cru);
    break;
  case RKG_VID_PROBE_REF_NOWIN_IEP2:
    GpuLog('W', "video: probe refused: unit %lu mode %lu has no iep2 window (window 0x%08llx)", Unit, Mode,
           (unsigned long long)RKG_VID_WIN_IEP2_PHYS);
    break;
  case RKG_VID_PROBE_REF_BROKEN_IEP2:
    GpuLog('W', "video: probe refused: unit %lu mode %lu: the iep2 unit is marked broken since an earlier failed "
           "sequence (Iep2State=%lu); it is not powered again until the device restarts -> "
           "STATUS_INVALID_DEVICE_STATE", Unit, Mode, Dev->Vid.Unit[RKG_VID_UNIT_IEP2].State);
    break;
  case RKG_VID_PROBE_REF_BUSY_IEP2:
    GpuLog('W', "video: probe refused: unit %lu mode %lu while a video unit is running (vdec0 %u, av1 %u, vdec1 %u, "
           "vdp121 %u, jpegd %u, jpege cores %u %u %u %u, rga3 cores %u %u, iep2 %u): power it off first (stop the "
           "device or go to D3) -> STATUS_DEVICE_BUSY", Unit, Mode, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_AV1].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE2].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_JPEGE3].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Running, (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Running,
           (ULONG)Dev->Vid.Unit[RKG_VID_UNIT_IEP2].Running);
    break;
  case RKG_VID_PROBE_REF_BUSY_RTPM: {
    // 正在切换、引擎被 RtpmHold 扣着或任一视频单元仍在运行：把组件序、节点序与引擎号写出来（取值来自同一次判定）
    ULONG Comp = (ULONG)RKG_VID_RTPM_COMP_MAX;
    ULONG Node = (ULONG)RKG_VID_NODE_3D;
    ULONG Eng = (ULONG)RKG_VID_ENGINE_COUNT;
    ULONG Kind = 0ul;

    (VOID)RkgVidRtpmBusyDetail(Dev, &Comp, &Node, &Eng, &Kind);
    if (Kind == 1ul) {
      GpuLog('W', "video: probe refused: unit %lu mode %lu while runtime power is switching component %lu (node %lu): "
             "wait for the switch to finish -> STATUS_DEVICE_BUSY", Unit, Mode, Comp, Node);
    } else if (Kind == 3ul) {
      GpuLog('W', "video: probe refused: unit %lu mode %lu while runtime power has engine %lu (node %lu) held before "
             "F0 was reached (RtpmHold): wait for the switch to finish -> STATUS_DEVICE_BUSY", Unit, Mode, Eng, Node);
    } else {
      GpuLog('W', "video: probe refused: unit %lu mode %lu while a video unit is running (engine %lu, node %lu): "
             "wait for it to power off when idle or stop the device -> STATUS_DEVICE_BUSY", Unit, Mode, Eng, Node);
    }
    break;
  }
  default:                             // RKG_VID_PROBE_REF_BROKEN_VENC
    GpuLog('W', "video: probe refused: unit %lu mode %lu: the encoder is marked broken since an earlier failed "
           "sequence (EncState=%lu); it is not powered again until the device restarts -> STATUS_INVALID_DEVICE_STATE",
           Unit, Mode, Dev->Vid.Unit[RKG_VID_UNIT_VENC0].State);
    break;
  }
}

// 失败阶段与失败点进出参：序列失败按失败点填（步号、偏移、期望值、最后读数），判定拒绝按判定项填（项的序号、偏移与读数，
//   没有期望值）。三个单元的探测体同一份
VOID
RkgVidProbeFillFail (rkgpu_esc_video_probe_out *Out, uint32_t Stage, const RKG_VID_SEQ_FAIL *F)
{
  Out->FailStage = Stage;
  Out->FailStep = F->Step;
  Out->FailOffset = F->Off;
  Out->FailExpect = F->Expect;
  Out->FailValue = F->Last;
}

VOID
RkgVidProbeFillChk (rkgpu_esc_video_probe_out *Out, uint32_t Stage, const RKG_VID_CHK *Chk)
{
  Out->FailStage = Stage;
  Out->FailStep = Chk->Item;
  Out->FailOffset = Chk->Off;
  Out->FailValue = Chk->Val;
}

// 读模式 1 的 11 个寄存器（video_calc.h 的 RkgVidProbeReadOff 表），读数原样放进 Vals 供调用者判定。调用前提："能否访问"
//   判定已通过，第一笔读之前已落盘。只读，不写窗口内的任何寄存器。上电链与下电链的 I 行（产品号、两组的 STATUS 与
//   DTE_ADDR）用同一张表读
static VOID
vidReadTable (PGPU_DEVICE Dev, uint32_t *Vals)
{
  uint32_t I;

  for (I = 0u; I < RKG_VID_PROBE_READ_COUNT; I++) {
    Vals[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + RkgVidProbeReadOff[I]));
  }
}

// vdec0 探测的窗口前提：资源表认出了 vdec0 窗口（HaveWindow 在启动设备时定死）
static BOOLEAN
vidVdec0ProbeHaveWin (PGPU_DEVICE Dev)
{
  return Dev->Vid.HaveWindow;
}

// 单元 0 的探测体（vdec0 已上电，Vdec0On 是上电后的快照）：模式 1、2 的"能否访问"判定、模式 2 的软复位与硬复位、读数与
//   模式 2 的关闭分页。返回 TRUE = 关闭分页失败：按失败处理、不再下电（这一组的分页状态不明，断电前还要读它）
static BOOLEAN
vidVdec0ProbeBody (PGPU_DEVICE Dev, const rkgpu_esc_video_probe_in *In, const RKG_VID_USNAP *Vdec0On,
                   rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_RST  Rst;                      // 模式 2 的硬复位分段（1、2 是复位，3、4 是 IOMMU）
  RKG_VID_MMU_RUN  MmuRun;                   // 模式 2 关闭两组分页的结果
  uint32_t         Vals[RKG_VID_PROBE_READ_COUNT];
  NTSTATUS         Rs = STATUS_SUCCESS;      // 模式 2 复位的结果
  BOOLEAN          MmuOpen = FALSE;          // 1 = 模式 2 的两组分页已打开，读数之后要关闭

  if (In->mode == RKG_VID_PROBE_MODE_OFF) {
    return FALSE;
  }
  RtlZeroMemory(&Rst, sizeof(Rst));
  RtlZeroMemory(&MmuRun, sizeof(MmuRun));
  // 用上电后的快照做"能否访问"判定，不通过时不读（第一项就是判据里的安全条件）。原因行与"能否上电"的拒绝共用一个"只记
  //   第一次，之后计数"的段（段在探测整次成功时结束）。按 design.md"失败与回退"，"能否访问"不通过与上电第 9～15 步失败
  //   同样整条下电
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VDEC0, NULL, Vdec0On, &Chk)) {
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_ACCCHK, &Chk);
    return FALSE;
  }
  // 模式 2 的两段：先软复位，再硬复位（硬复位之后重新打开两组分页）。复位失败时不读数，按已执行的步骤整条下电
  if (In->mode == RKG_VID_PROBE_MODE_RESET) {
    Rs = RkgVidReset(Dev, 0u, NULL, &Fail);
    if (!NT_SUCCESS(Rs)) {
      Out->Result = (uint32_t)Rs;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_RESET, &Fail);
    } else {
      Rs = RkgVidReset(Dev, 1u, &Rst, &Fail);
      if (!NT_SUCCESS(Rs)) {
        Out->Result = (uint32_t)Rs;
        RkgVidProbeFillFail(Out, (Rst.Stage >= 3u) ? RKGPU_VID_PROBE_STAGE_MMU : RKGPU_VID_PROBE_STAGE_RESET, &Fail);
      } else {
        MmuOpen = TRUE;
      }
    }
  }
  if (NT_SUCCESS(Rs)) {
    // 第一笔读之前落盘：卡在读 vdec0 寄存器上时，日志文件的最后一行是这一行
    GpuLog('I', "video: probe unit %lu mode %lu: reading %lu vdec0 registers",
           (ULONG)In->unit, (ULONG)In->mode, (ULONG)RKG_VID_PROBE_READ_COUNT);
    GpuLogPersist();
    vidReadTable(Dev, Vals);
    Out->HwId = Vals[RKG_VID_PROBE_READ_HWID];
    RtlCopyMemory(Out->Mmu, &Vals[1u], sizeof(Out->Mmu));
    if (RkgVidProbeReadsOk(Vals, &Chk) == 0u) {
      // 读数无效（产品号为 0 或 0xFFFFFFFF、任一组 STATUS 为 0xFFFFFFFF）：原因行与判定拒绝同一段。FailStep 是读数项的
      //   序号（1 产品号、2 组 0 STATUS、3 组 1 STATUS），FailOffset 是 vdec0 窗口内的偏移
      RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC0, "probe read", &Chk);
      Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_READ, &Chk);
    }
  }
  if (MmuOpen && !NT_SUCCESS(RkgVidMmuOff(Dev, &MmuRun))) {
    RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_MMU, &MmuRun.Seq);
    Out->Result = (uint32_t)STATUS_IO_DEVICE_ERROR;
    return TRUE;
  }
  return FALSE;
}

// 公共段里夹在 vdec0 的上电与下电之间的那一部分（ProbeVdec0 为 TRUE 的单元）：没有窗口与"视频在运行"两种拒绝、vdec0 的
//   上电、上电后快照、本单元的探测体、vdec0 的下电与下电后快照、本单元的收尾
static VOID
vidProbeUnderVdec0 (PGPU_DEVICE Dev, const RKG_VID_UNIT_DESC *U, const rkgpu_esc_video_probe_in *In,
                    const RKG_VID_USNAP *Before, rkgpu_esc_video_probe_out *Out)
{
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  NTSTATUS         St;

  // 模式 1 与 2 要读写本单元的窗口：资源表里没有时不为一次必然失败的读写上电，不执行任何阶段，FailStage 保持 0
  if (In->mode != RKG_VID_PROBE_MODE_OFF && !U->ProbeHaveWin(Dev)) {
    RkgVidProbeRefuseLog(Dev, U->ProbeRefNoWin, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_NOT_READY;
  }
  // 视频在运行时三种模式都按"设备忙"拒绝：三种模式的前提都是相关域已断电，运行中的视频不能再上电一次。不执行任何阶段
  if (RkgVidIsRunning(Dev)) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_VIDEO, (ULONG)In->unit, (ULONG)In->mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
  }
  if (Out->Result != (uint32_t)STATUS_SUCCESS) {
    return;
  }
  // vdec0 的上电："失效"拒绝、判定拒绝与序列失败都停在这里，本单元一笔寄存器都不写。判定拒绝（含 PMU/CRU 没有映射时的
  //   "快照有效"项）用上电前的快照重算一次判定，把项、偏移与读数填进出参；序列失败与回退失败从 Fail / Roll 取
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VDEC0, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Out->Result = (uint32_t)St;
    if (St == STATUS_INVALID_DEVICE_STATE) {
      return;                          // 上一次失败留下的"失效"状态：本次没有执行任何阶段
    }
    if (Roll.Step != 0u) {
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_ROLLBACK, &Roll);
    } else if (St == STATUS_DEVICE_NOT_READY) {
      RkgVidVdec0CanPowerOn(&Before->Vdec0, (Dev->Vid.VdpuRefs != 0u) ? 1u : 0u, &Chk);
      RkgVidProbeFillChk(Out, RKGPU_VID_PROBE_STAGE_PWRCHK, &Chk);
    } else {
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_UP, &Fail);
    }
    return;
  }
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Snap);
  RkgVidSnapFlatten(&Snap.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_ON][0]);
  // 本单元的探测体；它失败也走完 vdec0 的下电（反序下电是探测的收尾：vdec0 的下电表先做总线空闲握手，别的单元卡住时它按
  //   失败返回，不会写后面的门控与电源位），只有它返回 TRUE（关闭分页失败，状态不明）时不下电
  if (!U->ProbeBody(Dev, In, &Snap, Out)) {
    St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDEC0, 0u, &Fail);
    if (!NT_SUCCESS(St)) {
      Out->Result = (uint32_t)St;
      RkgVidProbeFillFail(Out, RKGPU_VID_PROBE_STAGE_DOWN, &Fail);
    }
  }
  // 下电后快照（下电失败也把下电后的实际状态读进出参）
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Snap);
  RkgVidSnapFlatten(&Snap.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_AFTER][0]);
  if (U->ProbeAfter != NULL) {
    U->ProbeAfter(Dev, Out);
  }
}

// 探测单元号 → 单元描述（RkgVidProbeInOk 已核对单元号；探测单元号 1 是 vdec1，单元下标是 3；单元 6 是 rkjpegd，
//   单元 7 是 VEPU121 四核，探测体只在核 0 的描述上；单元 9 是 IEP2）
static const RKG_VID_UNIT_DESC *
vidProbeUnitOf (uint32_t Unit)
{
  if (Unit == RKG_VID_PROBE_UNIT_VDEC1) {
    return &RkgVidUnitDescVdec1;
  }
  if (Unit == RKG_VID_PROBE_UNIT_AV1) {
    return &RkgVidUnitDescAv1;
  }
  if (Unit == RKG_VID_PROBE_UNIT_VENC0 || Unit == RKG_VID_PROBE_UNIT_VENC1) {
    return &RkgVidUnitDescVenc0;
  }
  if (Unit == RKG_VID_PROBE_UNIT_VDPU121) {
    return &RkgVidUnitDescVdpu121;
  }
  if (Unit == RKG_VID_PROBE_UNIT_JPEGD) {
    return &RkgVidUnitDescJpegd;
  }
  if (Unit == RKG_VID_PROBE_UNIT_JPEGE) {
    return &RkgVidUnitDescJpege0;
  }
  if (Unit == RKG_VID_PROBE_UNIT_RGA3) {
    return &RkgVidUnitDescRga3_0;
  }
  if (Unit == RKG_VID_PROBE_UNIT_IEP2) {
    return &RkgVidUnitDescIep2;
  }
  return &RkgVidUnitDescVdec0;
}

NTSTATUS
RkgVidProbe (struct _GPU_DEVICE *Dev, const rkgpu_esc_video_probe_in *In, rkgpu_esc_video_probe_out *Out)
{
  const RKG_VID_UNIT_DESC *U;
  RKG_VID_USNAP            Snap;
  rkgpu_esc_video_probe_in InCopy;           // 入参的副本：出参与入参同址，见下面第一段注释
  uint32_t                 Why;
  uint32_t                 Val;
  uint64_t                 Start;

  // 入参与出参在同一块缓冲的同一偏移（第 0 段风格：出参从偏移 32 写起，覆盖入参）。先把 8 字节入参拷到栈上，
  // 再清出参：清空之后写进去的第一个字是 Version，正好压在入参的 unit 上，对着缓冲读入参就会把每条请求都按 Version
  // 那个单元号处理，mode 也恒为 0（开发板实测，见 diagnostics/reference.md 的"入参与出参同址"）。
  // 用 RtlCopyMemory 整块拷贝：编译器把这次读当作可能访问全部内存，不会与后面的清出参合并或重排。
  RtlCopyMemory(&InCopy, In, sizeof(InCopy));
  RtlZeroMemory(Out, sizeof(*Out));

  // 入口校验（只看请求，不持锁、不写任何寄存器）。单元与模式不合法返回 STATUS_INVALID_PARAMETER，不出参；模式的拒绝行按
  //   单元的描述写
  if (RkgVidProbeInOk(&InCopy, &Why, &Val) == 0u) {
    RkgVidProbeRefuseLog(Dev, (Why == RKG_VID_PROBE_REF_UNIT) ? RKG_VID_PROBE_REF_UNIT
                         : vidProbeUnitOf(InCopy.unit)->ProbeRefMode, (ULONG)InCopy.unit, (ULONG)InCopy.mode);
    return STATUS_INVALID_PARAMETER;
  }
  U = vidProbeUnitOf(InCopy.unit);
  Out->Version = U->ProbeVersion;

  Start = KeQueryInterruptTime();                // 100 ns 计数；整个探测的耗时含等锁
  // 持 CtlLock：上电、下电与 GPU 自己的写 PMU/CRU 互斥（design.md 的"并发与加锁"），"失效"状态也只在锁内读写
  RkgLockAcquire(&Dev->CtlLock);

  GpuLog('I', "video: probe unit %lu mode %lu start", (ULONG)InCopy.unit, (ULONG)InCopy.mode);
  GpuLogPersist();                               // 开始行先落盘：出错断电重启后日志文件里有这次探测的入口

  // 运行时电源与单元运行态：正在切换（RtpmSwitching）、任一引擎被 RtpmHold 扣着或任一视频单元仍在运行时，三种模式都按
  //   "设备忙"拒绝——探测持有 CtlLock，前提是相关域已断电且没有单元在运行；按需上电下"组件在 F1、单元未运行"正好满足
  //   域已断电的前提，放行探测，探测结束后单元仍断电、F1 记账不变。原因行写出正在切换的组件、被扣引擎或运行中的引擎
  //   （与各单元探测体里的忙拒绝分开计数与去重）。不执行任何阶段
  if (RkgVidRtpmBusy(Dev) != 0ul) {
    RkgVidProbeRefuseLog(Dev, RKG_VID_PROBE_REF_BUSY_RTPM, (ULONG)InCopy.unit, (ULONG)InCopy.mode);
    Out->Result = (uint32_t)STATUS_DEVICE_BUSY;
    Out->ElapsedUs = (uint32_t)((KeQueryInterruptTime() - Start) / 10ull);
    GpuLog('E', "video: probe unit %lu mode %lu result %08x stage %lu step %lu elapsed %lu us (a video unit is running "
           "or runtime power is switching)", (ULONG)InCopy.unit, (ULONG)InCopy.mode, Out->Result, Out->FailStage,
           Out->FailStep, Out->ElapsedUs);
    RkgLockRelease(&Dev->CtlLock);
    return STATUS_SUCCESS;
  }

  // 上电前的 vdec0 快照：写两行 video: snapshot（PMU 与 CRU 没有映射时不写），平铺进出参第一行
  Out->Result = (uint32_t)STATUS_SUCCESS;
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Snap);
  if (Snap.Vdec0.Valid != 0u) {
    RkgVidSnapLog(Dev, &Snap.Vdec0);
  }
  RkgVidSnapFlatten(&Snap.Vdec0, &Out->Snap[RKGPU_VID_PROBE_SNAP_BEFORE][0]);

  if (U->ProbeVdec0) {
    vidProbeUnderVdec0(Dev, U, &InCopy, &Snap, Out);
  } else {
    (VOID)U->ProbeBody(Dev, &InCopy, NULL, Out);
  }

  // 判定拒绝与无效读数共用的原因段在这里结束：探测整次成功说明各前提已恢复，之后的同类拒绝重新写原因行
  if (Out->Result == (uint32_t)STATUS_SUCCESS) {
    Dev->Vid.Unit[U->Ix].CheckRefused = 0u;
  }

  Out->ElapsedUs = (uint32_t)((KeQueryInterruptTime() - Start) / 10ull);
  GpuLog((Out->Result == (uint32_t)STATUS_SUCCESS) ? 'I' : 'E',
         "video: probe unit %lu mode %lu result %08x stage %lu step %lu elapsed %lu us",
         (ULONG)InCopy.unit, (ULONG)InCopy.mode, Out->Result, Out->FailStage, Out->FailStep, Out->ElapsedUs);
  RkgLockRelease(&Dev->CtlLock);
  return STATUS_SUCCESS;
}

// ---- 生命周期接线：开关 VideoEnable、上电链与下电链（design.md 的 VID-PLAT-PWR-EN） ------------------------------------
// 启动设备与每次回到 D0 只读开关（RkgVidSwitchesRead），一个单元都不上电；节点由运行时电源按需带回 F0（单元描述里的
//   ChainUp）。下电的三个调用点（device.c）：GpuShutdownTeardown（停止设备、移除设备与关机）、
//   GpuAdapterPowerDownLocked（D3）与 GpuStartUnwindHwLocked（启动设备的失败撤销）在 GPU 拆除之前调 RkgVidLifeDown。
//   这几处都在 PASSIVE_LEVEL、持 CtlLock 下运行，日志行见 diagnostics/reference.md。

// 写回 0 与刷新（取值 2 的第一步）。Name 是要写回的开关值名（VideoEnable 与 VideoAv1 共用）。写回落在持久状态键
// （参数键按系统规定只读），读开关时先读它，所以写回之后再读到的是 0。三步的结果分开回给调用者：两步都成功才上电，
// 失败时日志要写出是哪一步。写回失败时不调用 ZwFlushKey——值没改，刷新没有意义。
static VOID
vidSwitchWriteBack (PCWSTR Name, NTSTATUS *OpenSt, NTSTATUS *SetSt, NTSTATUS *FlushSt)
{
  (VOID)GpuRegWriteStateULong(Name, 0, OpenSt, SetSt, FlushSt);
}

// 读一个开关并换算成"这一次要不要打开"，结果写进 *On（1 = 打开）。注册表值名（Name）、进日志的同一个值名（NameA）、
//   日志里的动作词（Verb）、对象名（What）与"何时打开"（When）由调用者给，拒绝的去重字段也由调用者给：单元开关用
//   RKG_VID_UNIT_ST 里的三项，VideoSramRcb 用 GPU_VIDEO 的 RcbSw*。取值与换算是纯函数 RkgVidSwitchPlan：0（缺省）不
//   打开、1 打开、2 一次性的 1——先把值写回持久状态键里的 0 并刷新，两步都成功才按 1 处理。开机早期（会话管理器之前）
//   ZwFlushKey 返回 STATUS_REGISTRY_IO_FAILED（开发板实测），所以开机时设 2 的结果是本次不打开；写回之后才打开的第二
//   个原因：打开使整机停止响应时，断电重启后开关已经是 0，不会每次都打开。取值 2 的写回在调用者的任何提前返回之前
//   完成（RkgVidSwitchesRead 先读这些开关），这一次的"一次性"不会留到下一次 D0 才生效。
//   没有这个值时按调用者给的缺省 DefaultOn（单元开关取单元描述的 SwDefaultOn）：为 1 时打开并写一行 I，为 0 时不打开、
//   不记日志；值存在但读不出来（不是 REG_DWORD、空串、长度不对）按 0 处理并写一行原因，两种情形的区分是纯函数
//   RkgVidVencSwitchReadReason（三个开关同一判据）。缺省开的开关被显式设为 0 时写一行 I，说明这次为什么没有打开。
//   拒绝（取值不是 0、1、2；读不出来；取值 2 的写回或刷新失败）只在第一次写原因行，之后只计数，原因或取值变化时
//   重写一行——回到 D0 会反复读这个开关。开关为 0 时一句日志都不记。
static VOID
vidSwitchReadOne (ULONG *On, PCWSTR Name, PCSTR NameA, PCSTR Verb, PCSTR What, PCSTR When, ULONG DefaultOn,
                  ULONG *Refused, ULONG *LastReason, ULONG *LastValue)
{
  ULONG      Value = 0;
  ULONG      Shown;
  NTSTATUS   St;
  NTSTATUS   OpenSt = STATUS_SUCCESS;
  NTSTATUS   SetSt = STATUS_SUCCESS;
  NTSTATUS   FlushSt = STATUS_SUCCESS;
  RKG_VID_SW Sw;

  *On = 0u;
  St = GpuRegQueryULongSwitch(Name, &Value);
  if (NT_SUCCESS(St)) {
    RkgVidSwitchPlan(1u, Value, 1u, 1u, &Sw);
    if (Sw.WriteBack != 0u) {
      vidSwitchWriteBack(Name, &OpenSt, &SetSt, &FlushSt);
      RkgVidSwitchPlan(1u, Value, NT_SUCCESS(SetSt) ? 1u : 0u, (NT_SUCCESS(SetSt) && NT_SUCCESS(FlushSt)) ? 1u : 0u,
                       &Sw);
    }
  } else {
    Sw.WriteBack = 0u;
    Sw.On = 0u;
    Sw.Reason = RkgVidVencSwitchReadReason((uint32_t)St);
    if (Sw.Reason == RKG_VID_SW_R_OFF) {          // 没有这个值：按缺省
      (VOID)RkgVidSwitchPlanDef(0u, 0u, DefaultOn, 1u, 1u, &Sw);
    }
  }
  *On = Sw.On;

  if (Sw.Reason == RKG_VID_SW_R_OFF) {
    if (DefaultOn != 0u && NT_SUCCESS(St)) {
      GpuLog('I', "video: switch 0 from Parameters\\%s: %s stays off (the default is on)", NameA, What);
    }
    return;
  }
  if (Sw.Reason == RKG_VID_SW_R_DEFAULT_ON) {
    GpuLog('I', "video: switch absent from Parameters\\%s: %s %s %s (the default is on)", NameA, Verb, What, When);
    return;
  }
  if (Sw.Reason == RKG_VID_SW_R_ON) {
    GpuLog('I', "video: switch %lu from Parameters\\%s: %s %s %s", Value, NameA, Verb, What, When);
    return;
  }
  if (Sw.Reason == RKG_VID_SW_R_ONCE_ON) {
    GpuLog('I', "video: switch 2 from Parameters\\%s: value written back to 0 and flushed (set 0x%08x, flush 0x%08x): "
           "%s %s once", NameA, SetSt, FlushSt, Verb, What);
    return;
  }

  // 其余是拒绝：同一原因（原因与取值都不变）只在第一次写行，之后只计数，原因变化时重写一行
  (*Refused)++;
  Shown = (Sw.Reason == RKG_VID_SW_R_READ) ? (ULONG)St : Value;   // 读失败时写出 NTSTATUS，其余写收到的取值
  if (*Refused != 1u && *LastReason == Sw.Reason && *LastValue == Shown) {
    return;
  }
  *LastReason = Sw.Reason;
  *LastValue = Shown;
  if (Sw.Reason == RKG_VID_SW_R_ONCE_SET) {
    GpuLog('W', "video: switch 2 from Parameters\\%s refused: writing 0 back failed (open 0x%08x, set 0x%08x); %s stays "
           "off for this start device or D0", NameA, OpenSt, SetSt, What);
  } else if (Sw.Reason == RKG_VID_SW_R_ONCE_FLUSH) {
    GpuLog('W', "video: switch 2 from Parameters\\%s refused: ZwFlushKey failed 0x%08x after the value was written back; "
           "%s stays off for this start device or D0 (the written 0 reaches the disk with the registry lazy flush)",
           NameA, FlushSt, What);
  } else if (Sw.Reason == RKG_VID_SW_R_READ) {
    GpuLog('W', "video: switch refused: Parameters\\%s is not a readable REG_DWORD (0x%08x); %s stays off", NameA, St,
           What);
  } else {
    GpuLog('W', "video: switch %lu from Parameters\\%s is not 0, 1 or 2: %s stays off", Value, NameA, What);
  }
}

// 一个单元的上电开关（值名、动作词、对象名与"何时上电"取自单元描述 SwName、SwUnit、SwOnWhen）：结果放进该单元的
//   Enable，拒绝的去重字段在该单元的 RKG_VID_UNIT_ST 里
static VOID
vidUnitSwitchRead (PGPU_DEVICE Dev, ULONG Ix)
{
  const RKG_VID_UNIT_DESC *U = RkgVidUnitDescOf(Ix);

  vidSwitchReadOne(&Dev->Vid.Unit[Ix].Enable, U->SwName, U->SwNameA, "powering", U->SwUnit, U->SwOnWhen,
                   U->SwDefaultOn, &Dev->Vid.Unit[Ix].SwRefused, &Dev->Vid.Unit[Ix].SwReason,
                   &Dev->Vid.Unit[Ix].SwValue);
}

// SRAM 行缓冲的开关（Parameters\VideoSramRcb）：为 1 时此后建立的第 2 版影子映射两个解码核的 SRAM 窗口，作业把行缓冲
//   地址换成窗口内的固定地址（vmmu.c 与 vdec.c）。与单元开关同一套取值、写回与拒绝去重；动作词是 mapping（本开关
//   不打开任何单元），结果写 GPU_VIDEO 的 RcbOn。回到 D0 读到 0 时之后的作业不再替换，已映射的窗口留在影子里
static VOID
vidSramRcbSwitchRead (PGPU_DEVICE Dev)
{
  vidSwitchReadOne(&Dev->Vid.RcbOn, L"VideoSramRcb", "VideoSramRcb", "mapping", "the SRAM row buffer",
                   "for this start device or D0", 0u, &Dev->Vid.RcbSwRefused, &Dev->Vid.RcbSwReason,
                   &Dev->Vid.RcbSwValue);
}

// 运行时电源的开关（Parameters\VideoRtpm）：2（缺省）由驱动自管，0 不报组件且 0xE08 回 mode 0，1 报 WDDM 电源组件。
//   只在启动设备时读一次（qai.c 的 RkgVidNodesSet 在建立组件表之前调用）：组件数在一次启动设备之内不能变，D0 不重建
//   节点表，也不重读。值不存在（含 Parameters 键打不开）按缺省 2 处理、不写日志；值存在但读不出来（不是 REG_DWORD、长度
//   超过 4 字节）与取值不是 0、1、2 都按缺省 2 处理并各写一行 W，两个原因各只写第一次（拒绝行由 GPU_VIDEO 的
//   RtpmSwShown 去重）。开关换算与去重位是纯函数 RkgVidRtpmModePlanDef 的判定，主机单测与这里同一份。
VOID
RkgVidRtpmSwitchRead (PGPU_DEVICE Dev)
{
  HANDLE   Key = NULL;
  ULONG    Value = 0;
  NTSTATUS St;
  uint32_t Read;
  uint32_t Mode;
  uint32_t Reason;

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (Key != NULL) {
    St = GpuRegQueryULong(Key, L"VideoRtpm", &Value);
    ZwClose(Key);
  }
  // 只有"键或值不存在"按缺省处理（不写日志）；其余读失败一律按"值存在但读不出来"写一行：不是 REG_DWORD 时
  //   GpuRegQueryULong 返回 STATUS_OBJECT_TYPE_MISMATCH，而长度超过 4 字节的非 REG_DWORD 在取数据时先返回
  //   STATUS_BUFFER_OVERFLOW，两者都是"类型不对"，配置写错时要写出来
  Read = (NT_SUCCESS(St) ? RKG_VID_RTPM_READ_OK
                         : ((St == STATUS_OBJECT_NAME_NOT_FOUND) ? RKG_VID_RTPM_READ_ABSENT : RKG_VID_RTPM_READ_TYPE));
  Reason = RkgVidRtpmModePlanDef(Read, (uint32_t)Value, RKG_VID_RTPM_DEFAULT_MODE, &Mode);
  Dev->Vid.Rtpm.Mode = Mode;
  if (Reason == RKG_VID_RTPM_SW_TYPE) {
    if ((Dev->Vid.RtpmSwShown & RKG_VID_RTPM_SW_BIT_TYPE) != 0u) {
      return;
    }
    Dev->Vid.RtpmSwShown |= RKG_VID_RTPM_SW_BIT_TYPE;
    GpuLog('W', "video: rtpm: Parameters\\VideoRtpm is not a readable REG_DWORD (0x%08x): using default mode 2 (driver managed)",
           St);
  } else if (Reason == RKG_VID_RTPM_SW_RANGE) {
    if ((Dev->Vid.RtpmSwShown & RKG_VID_RTPM_SW_BIT_RANGE) != 0u) {
      return;
    }
    Dev->Vid.RtpmSwShown |= RKG_VID_RTPM_SW_BIT_RANGE;
    GpuLog('W', "video: rtpm: Parameters\\VideoRtpm value %lu is not 0, 1 or 2: using default mode 2 (driver managed)",
           Value);
  }
}

// 上电链的第 1～9 步（design.md 的"上电链"表）：能否上电、上电序列、能否访问、软复位、硬复位（复位之后重新
// 打开两组分页，INT_MASK 写 0）、读产品号与两组的 STATUS 与 DTE_ADDR 并写一行 I、经同步例程置"视频在运行"、
// 两组 INT_MASK ← 页错误与总线错两位。第 8、9 步的顺序不能交换：先打开屏蔽再置标志时，标志为假期间到来的中断会被
// ISR 丢掉（design.md 的"屏蔽与标志的先后"）。
// 任一步失败时按 RkgVidUpFailPlan 只关视频：先屏蔽（第 9 步失败过时）、清标志，再关闭已打开的分组，最后下电；
// 屏蔽写 0 失败时清标志推到关闭分页之后，关闭分页也失败时不清标志、也不下电：那时屏蔽可能仍非 0，标志要留着让
// ISR 继续认领并清源，单元也必须仍可访问。
// 写一行 E 级日志写明失败阶段、NTSTATUS 与要关的部分，返回失败的 NTSTATUS。调用者不把失败传给启动设备或 D0。
static NTSTATUS
vidBringUp (PGPU_DEVICE Dev)
{
  RKG_VID_SEQ_CTX  Ctx;
  RKG_VID_USNAP    Snap;
  RKG_VID_CHK      Chk;
  RKG_VID_SEQ_FAIL Fail;
  RKG_VID_SEQ_FAIL Roll;
  RKG_VID_SEQ_RST  Rst;
  RKG_VID_MMU_RUN  Run;
  RKG_VID_UP_FAIL  Plan;
  uint32_t         Vals[RKG_VID_PROBE_READ_COUNT];
  uint32_t         Stage = RKG_VID_UP_STAGE_NONE;
  BOOLEAN          KeepRun = FALSE;
  BOOLEAN          MmuOk;
  NTSTATUS         St;

  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&Roll, sizeof(Roll));
  RtlZeroMemory(&Rst, sizeof(Rst));
  RtlZeroMemory(&Run, sizeof(Run));
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, vidSeqIrqOn, 0u);   // 第 9 步与它在失败时的回退都写这一段的两张表

  // 1、2：能否上电判定的拒绝与上电序列的失败各自写了自己的行，序列失败时它已回退到断电
  St = RkgVidUnitPowerOn(Dev, RKG_VID_UNIT_VDEC0, &Fail, &Roll);
  if (!NT_SUCCESS(St)) {
    Stage = (St == STATUS_DEVICE_NOT_READY) ? RKG_VID_UP_STAGE_PWRCHK : RKG_VID_UP_STAGE_PWRSEQ;
    goto Unwind;
  }
  // 3：重读快照做"能否访问"判定。拒绝行与探测共用同一个"只记第一次，原因变化时重写"的段
  RkgVidUnitSnapRead(Dev, RKG_VID_UNIT_VDEC0, &Snap);
  if (!RkgVidUnitAccessOk(Dev, RKG_VID_UNIT_VDEC0, NULL, &Snap, &Chk)) {
    St = STATUS_DEVICE_NOT_READY;
    Stage = RKG_VID_UP_STAGE_ACCCHK;
    goto Unwind;
  }
  // 4：软复位
  St = RkgVidReset(Dev, 0u, NULL, &Fail);
  if (!NT_SUCCESS(St)) {
    Stage = RKG_VID_UP_STAGE_RESET;
    goto Unwind;
  }
  // 5、6：硬复位，复位之后重新打开两组分页（中断屏蔽写 0）。分段的 3、4 是打开分页与打开之后的确认
  St = RkgVidReset(Dev, 1u, &Rst, &Fail);
  if (!NT_SUCCESS(St)) {
    Stage = (Rst.Stage >= 3u) ? RKG_VID_UP_STAGE_MMU : RKG_VID_UP_STAGE_HARD;
    goto Unwind;
  }
  // 7：读产品号与两组的 STATUS、DTE_ADDR，读数无效按失败处理（与探测模式 1 的判据同一个纯函数）
  vidReadTable(Dev, Vals);
  if (RkgVidProbeReadsOk(Vals, &Chk) == 0u) {
    RkgVidUnitChkLog(Dev, RKG_VID_UNIT_VDEC0, "power-on chain read", &Chk);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_UP_STAGE_READ;
    goto Unwind;
  }
  // 8：置"视频在运行"（链的倒数第二步）。置标志不会失败：同步例程取不到时直接置
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, TRUE);
  // VID-ENG-RST：超时的定时器、它的 DPC 与复位工作项在这里建立（标志清零，工作项按需分配）。引擎 0 的那一套在这里；
  //   引擎 1（AV1）的那一套由 AV1 自己的上电链建立（AV1 单独下电时不能停掉仍在运行的 vdec0 的设施，反过来也一样）。
  //   必须在"在运行"之后：工作项与 DPC 只在标志为真时动硬件
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  // 9：两组 INT_MASK ← 页错误与总线错两位。标志已置，中断到来时 ISR 一定认领；这一步之前两组屏蔽一直是 0
  if (RkgVidSeqIrqMaskOn(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("irq-mask-on", &Fail);
    St = STATUS_IO_DEVICE_ERROR;
    Stage = RKG_VID_UP_STAGE_IRQ;
    goto Unwind;
  }
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].UpCount++;
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].CheckRefused = 0u;                        // 判定拒绝与读数无效共用的原因段在这里结束
  GpuLog('I', "video: power-on chain done: hwid 0x%08x, group 0 status 0x%08x dte 0x%08x, group 1 status 0x%08x "
         "dte 0x%08x (chains up %lu, down %lu)", Vals[RKG_VID_PROBE_READ_HWID], Vals[RKG_VID_PROBE_READ_ST0],
         Vals[RKG_VID_PROBE_READ_DTE0], Vals[RKG_VID_PROBE_READ_ST1], Vals[RKG_VID_PROBE_READ_DTE1],
         Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].UpCount, Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].DownCount);
  return STATUS_SUCCESS;

Unwind:
  // 失败只关视频，顺序固定：屏蔽 → 清标志 → 关闭已打开的分组 → 下电（design.md 的"失败只关视频"）
  // 停在哪一段与那一笔的读数是上电结论行要写的"步骤与读数"（结论行由 video_rtpm.c 在 ChainUp 返回之后组装）
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].SeqFailStep = (ULONG)Stage;
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].SeqFailOff = (ULONG)Fail.Off;
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].SeqFailExpect = (ULONG)Fail.Expect;
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].SeqFailLast = (ULONG)Fail.Last;
  RkgVidUpFailPlan(Stage, &Plan);
  GpuLog('E', "video: power-on chain failed at stage %lu (0x%08x): turning the video unit off again (%lu paging "
         "group(s) to close, power off %lu)", (ULONG)Stage, St, (ULONG)Plan.Groups, (ULONG)Plan.PowerOff);
  if (Stage == RKG_VID_UP_STAGE_IRQ) {               // 第 9 步失败过：两组的屏蔽可能已经写了 3，先写回 0
    RKG_VID_SEQ_FAIL MaskFail;

    RtlZeroMemory(&MaskFail, sizeof(MaskFail));
    RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, vidSeqIrqOff, 0u);
    if (RkgVidSeqIrqMaskOff(&RkgVidSeqCb, &Ctx, &MaskFail) == 0u) {
      RkgVidSeqLogFail("irq-mask-off", &MaskFail);
      KeepRun = TRUE;                                // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
    }
  }
  // 标志为真时 ISR 一直认领这两路中断并清源，电平线不会无人撤。屏蔽写 0 失败时先清标志会让 ISR 直接返回 FALSE，
  //   而未清掉的屏蔽使中断持续到来，形成中断风暴，因此这时把清标志推到关闭分页之后
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  }
  MmuOk = TRUE;
  if (Plan.Groups != 0u && !NT_SUCCESS(RkgVidMmuOff(Dev, &Run))) {
    MmuOk = FALSE;
    GpuLog('E', "video: power-on chain unwind: closing %lu open paging group(s) failed; the video unit stays broken",
           (ULONG)Plan.Groups);
  }
  // 屏蔽写 0 失败时清标志推到关闭分页之后，且只在关闭分页成功时清：那一步的第 3 子步才把两处屏蔽写回 0。关闭分页
  //   也失败时屏蔽可能仍非 0，标志保留，ISR 继续认领这两路中断并清源，不留无人撤电平线的窗口（与 RkgVidLifeDown
  //   关闭分页失败时不清标志同一做法）
  if (KeepRun && MmuOk) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  }
  // 标志还留着时不下电：屏蔽可能仍非 0，ISR 仍会认领并读 vdec0 窗口，断电之后读窗口会挂总线。与
  //   RkgVidLifeDown 关闭分页失败时不清标志、不下电同一做法；状态已记为"失效"，设备重新启动之前视频不再上电
  if (MmuOk || !KeepRun) {
    if (Plan.PowerOff != 0u && !NT_SUCCESS(RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDEC0, 0u, &Fail))) {
      GpuLog('E', "video: power-on chain unwind: the power-off sequence failed; the video unit stays broken");
    }
  }
  return St;
}

// vdec0 的上电链（运行时电源把节点带回 F0 时经单元描述的 ChainUp 调用的前半段）。返回 1 = 链完成（AV1 可以上电），0 = 这次没有执行或失败。
//   没有 vdec0 窗口时不为一次必然失败的复位与打开分页上电（判据与模式 1、2 的探测相同，原因行同一段）；状态为
//   "失效"时本次加载期间不再执行上电链（design.md 的"失败只关视频"），只按同一原因计数：置失效的那一次已经写过
//   E 行。调用者持 CtlLock、PASSIVE
static BOOLEAN
vidVdec0LifeUp (PGPU_DEVICE Dev)
{
  NTSTATUS St;

  if (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable == 0u) {
    return FALSE;
  }
  // 已在运行时不再执行上电链：判定与序列都按"相关域已断电"的前提写。重复的 D0（D0 → D0，或系统跳过 D3 直接回到
  //   D0）再执行一次时"能否上电"因两个域已上电而失败，上电链的收尾又会清掉"视频在运行"，而单元仍上电、两组分页仍打开
  if (RkgVidIsRunning(Dev)) {
    return FALSE;
  }
  if (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State == RKG_VID_ST_BROKEN) {
    Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].BrokenRefused++;
    if (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].BrokenRefused == 1u) {
      GpuLog('W', "video: power-on chain skipped: state is broken since the last failed sequence");
    }
    return FALSE;
  }
  if (!NT_SUCCESS(vidWinOk(Dev))) {
    InterlockedExchange(&Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Step, (LONG)RKG_VID_UNIT_STEP_PREREQ);
    return FALSE;
  }
  St = vidBringUp(Dev);
  return NT_SUCCESS(St) ? TRUE : FALSE;
}

// 启动设备与每次回到 D0 的调用点：读十一个开关（VideoSramRcb 与十个单元开关），以及多核共用开关的核掩码
//   （VideoJpegeCores、VideoRgaCores），把每核换算结果写进单元的 Enable 与 GPU_VIDEO 的 RcbOn / JpegeEnable /
//   RgaEnable / JpegeCores / RgaCores；**一个单元都不上电**。共用开关为 0 时不读对应核掩码、不写非法掩码 W 行
//   （保持"开关为 0 时没有 video: jpe / video: rga 行"的约束）。视频单元按需上电：节点表按这些开关建（qai.c 的
//   RkgVidNodesSet 紧接着调用，与是否已经上电无关），第一个打开这个节点的视频上下文或第一笔视频作业到达时由运行时电源
//   把节点带回 F0（video_rtpm.c 的 RkgVidRtpmWantOn → RkgVidRtpmNodeUp，各单元的 ChainUp），节点空闲之后回 F1
//   （各单元的 ChainDown）。VideoSramRcb 最先读：取值 2 的写回与刷新在别的开关之前完成，这一次的"一次性"不会留到下一次
//   D0。回到 D0 也重读：改了单元开关之后的下一次 D0 生效（节点表不重建，见 qai.c 的说明）。调用者持 CtlLock、PASSIVE
VOID
RkgVidSwitchesRead (PGPU_DEVICE Dev)
{
  uint32_t Mask;
  uint32_t Core;

  vidSramRcbSwitchRead(Dev);
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_VDEC0);
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_AV1);  // VideoAv1：取值 2 的写回与刷新在任何提前返回之前完成
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_VENC0);// VideoEnc：同一做法
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_VDEC1);// VideoDec1：同一做法
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_VENC1);// VideoEnc1：同一做法
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_VDPU121);// VideoLegacy：同一做法
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_JPEGD);// VideoJpeg：同一做法
  // VEPU121 四核共用 VideoJpege：开关非 0 时在建表之前读一次 VideoJpegeCores，按核填入 Unit[JPEGE0..3].Enable；
  //   开关为 0 时不读掩码（不写非法掩码 W 行），四核 Enable 全为 0
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_JPEGE0);
  Dev->Vid.JpegeEnable = Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Enable;
  if (Dev->Vid.JpegeEnable != 0u) {
    Mask = (uint32_t)RkgVidJpegeCoresRead(Dev);
  } else {
    Dev->Vid.JpegeCores = 0u;
    Mask = 0u;
  }
  for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0 + Core].Enable = RkgVidCoreEnable((uint32_t)Dev->Vid.JpegeEnable, Mask, Core);
  }
  // RGA3 两核共用 VideoRga：开关非 0 时在建表之前读一次 VideoRgaCores，按核填入 Unit[RGA3_0..1].Enable；
  //   开关为 0 时不读掩码（不写非法掩码 W 行），两核 Enable 全为 0。核 0 是 "RGA3" 节点的主引擎：掩码未选中核 0 时不报
  //   "RGA3" 节点、核 1 不会进任何组件也永远不会按需上电，这里把核 1 的 Enable 同步置 0，使 0xE11 与节点表口径一致
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_RGA3_0);
  Dev->Vid.RgaEnable = Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable;
  if (Dev->Vid.RgaEnable != 0u) {
    Mask = (uint32_t)RkgVidRgaCoresRead(Dev);
  } else {
    Dev->Vid.RgaCores = 0u;
    Mask = 0u;
  }
  for (Core = 0u; Core < RKG_VID_RGA3_CORES; Core++) {
    Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0 + Core].Enable =
        ((Mask & 0x1u) != 0u) ? RkgVidCoreEnable((uint32_t)Dev->Vid.RgaEnable, Mask, Core) : 0u;
  }
  vidUnitSwitchRead(Dev, RKG_VID_UNIT_IEP2);// VideoIep：同一做法
}

// 停止设备、关机、D3 与启动设备失败撤销的调用点：下电链的第 1～5 步。第 1 步把两组的 INT_MASK 写回 0（上电链第 9 步
// 打开了页错误与总线错两位），第 2 步经同步例程清标志，第 3、4 步关闭两组分页并下电，第 5 步写一行 I 带产品号、两组
// 的 STATUS 与 DTE_ADDR（关闭分页的第 4 步把两组的 DTE_ADDR 写回 0，所以读数在关闭之前取）与中断的各计数。
// 第 1、2 步的顺序不能交换：先清标志再屏蔽时，屏蔽之前的最后一路中断落在"没有运行"的状态里被 ISR 丢掉。第 1 步写 0
// 失败时第 2 步不清标志，等第 3 步（关闭分页的第 3 子步再写一次 0）之后才清：标志为真时 ISR 仍撤电平线，不会形成中断风暴。
// 标志为假（上电链没有成功，或已经下电）时什么都不做，因此重复调用是安全的。vdec0 窗口已经解除映射时
// 一笔寄存器都不写：读表、屏蔽与关闭分页都要访问窗口，此时只清标志，原因行由窗口判定写。
// 编码核 1 与编码核 0 的链在这五步与 AV1 的下电之前先关（核 1 在核 0 之前），vdec0 这次没有上电时它们仍然执行。
// VDPU121 在 vdec1 与 vdec0 的下电链之前也先关（上电的反序），vdec0 这次没有上电时它同样执行；它没有上电时一笔
// 寄存器都不写。IEP2 排在最前（上电的最后一个反序），RGA3 的两核、VEPU121 的四个核（核 3～0）与 rkjpegd 依次紧随其后
// （同样在 vdec0 这次没有上电时执行；没有上电的核与单元一笔寄存器都不写）。AV1 的下电链在 vdec1 之后、这五步之前，
// 同样在 vdec0 这次没有上电时执行：运行时电源可以先单独关掉节点 1，而节点 2 的 AV1 仍上着电。
// vdec0 的下电链：停引擎 0 的超时定时器与复位工作项 → 两组 INT_MASK ← 0 → 清"视频在运行"
//   → 停单元（清引擎 0 的整队，清掉了已启动的队首或引擎 0 还有扣留时先复位单元）→ 两组关闭分页 → 还引擎 0 的扣留 →
//   vdec0 下电表 → 两行 I。运行时的节点下电经单元描述的 ChainDown（vidVdec0ChainDown）按它关 vdec0，RkgVidLifeDown
//   也调它；两种调用方式下每一步、每一笔寄存器写都相同。单元本来就没有在运行（或窗口已经解除映射）时只清队列、不停
//   引擎 0 的那一套（已经停过），返回 FALSE（这一次没有断电）。
//   两种调用方式只差清队列的范围（WholeDevice）：整设备下电（RkgVidLifeDown，WholeDevice 为真）清全部引擎的队列——
//   其余单元的下电链在它们没有上电时提前返回，队列里排着的作业由这里一并清掉；运行时的节点下电（WholeDevice 为假）只清
//   引擎 0 的队列。别的节点此刻可能正在执行作业，整设备清队列会把它们正在执行的作业按失败报完成、把这些引擎停在"等复位"
//   上，而它们的单元既没有复位也没有断电；节点 1 的切换期间到达、排在引擎 0 与引擎 3 上的作业也要跨过这一次下电
//   （运行时电源的"切换期间的清队列"）。PASSIVE_LEVEL、调用者持 CtlLock
static BOOLEAN
vidVdec0Down (PGPU_DEVICE Dev, BOOLEAN WholeDevice)
{
  RKG_VID_SEQ_CTX      Ctx;
  RKG_VID_MMU_RUN  Run;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t         Vals[RKG_VID_PROBE_READ_COUNT];
  BOOLEAN          KeepRun = FALSE;
  NTSTATUS         St;

  // VID-ENG-RST：先停引擎 0 的超时定时器与复位工作项。RkgVidLifeDown 在它的函数开头已经停过（那一条在"视频没有在
  //   运行"的分支之前，上一次上电留下的工作项可能还排着）；以"停止中"为判据跳过第二次，停过的不再重复排空 DPC
  if (InterlockedCompareExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRstStopping, 0, 0) == 0) {
    RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  }
  if (!RkgVidIsRunning(Dev)) {
    // VID-ENG-JOB：视频没有在运行，队列里不可能有在飞的作业（启动作业要求标志为真），但可能有堆着的作业与一个
    //   永远等不到完成的队首。清一次：这一条路径也走，下一次上电才不会从"卡住的队列"开始。范围见函数头
    if (WholeDevice != FALSE) {
      RkgVidJobPurge(Dev, 0ull, TRUE, "video power off (the unit was not running)");
    } else {
      (VOID)RkgVidJobPurgeOne(Dev, (ULONG)RKG_VID_ENGINE_VDEC0, "video power off (the unit was not running)");
    }
    // VID-ENG-RST：扣住的影子页表不在这里还。"不在运行"也可能是窗口已经解映射、分页从没关过的那一支留下的，那时
    //   单元仍可能在按它访存；扣留项按归属键认（不复用），留着不会把别的进程的影子当成扣留中，下一次复位成功或
    //   下电关闭分页之后由那一次还
    return FALSE;
  }
  // 没有 vdec0 窗口（窗口已解除映射，或从来没有映射）时与 RkgVidReset 同一做法：一笔都不写，直接返回。
  //   仍清一次标志：ISR 在它为真时才读视频寄存器，窗口既然访问不了，就不该再认领这两路中断
  if (!NT_SUCCESS(vidWinOk(Dev))) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
    if (WholeDevice != FALSE) {
      RkgVidJobPurge(Dev, 0ull, TRUE, "video power off (the window is gone)");
    } else {
      (VOID)RkgVidJobPurgeOne(Dev, (ULONG)RKG_VID_ENGINE_VDEC0, "video power off (the window is gone)");
    }
    // VID-ENG-RST：这一支不还扣住的影子页表。此处只能确认标志已清，窗口已解映射 ⇒ 既证明不了单元已经停下，也确认不了
    //   两组分页已关（关分页要访问窗口，做不了）。宁可多留一份，也不还一张单元可能还在用的页：它留到下一次上电后的
    //   复位，或者设备重新启动
    if (InterlockedCompareExchange(&Dev->Vid.VidShadHold, 0, 0) != 0) {
      GpuLog('W', "video: power off without the vdec0 window: the held shadow page directory (pid %p, fence %u) stays "
             "held (the unit may still be under it; the paging groups were never closed)",
             (PVOID)(ULONG_PTR)InterlockedCompareExchange(&Dev->Vid.VidShadHoldPid, 0, 0),
             (UINT)InterlockedCompareExchange(&Dev->Vid.VidShadHoldFence, 0, 0));
    }
    return FALSE;
  }
  RtlZeroMemory(&Run, sizeof(Run));
  RtlZeroMemory(&Fail, sizeof(Fail));
  // 1：两组 INT_MASK ← 0，之后不会有新的视频中断
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC0, vidSeqIrqOff, 0u);
  if (RkgVidSeqIrqMaskOff(&RkgVidSeqCb, &Ctx, &Fail) == 0u) {
    RkgVidSeqLogFail("irq-mask-off", &Fail);
    KeepRun = TRUE;                            // 写 0 失败：标志保留到关闭分页之后，那一步的第 3 子步会再写一次 0
  }
  vidReadTable(Dev, Vals);                     // 屏蔽之后读一次：I 行要的读数在关闭分页之前取
  // 2：经同步例程清"视频在运行"，在途的 ISR 已经读完并返回。屏蔽写 0 失败时本步不清：标志为真时 ISR 仍认领这两路
  //   中断并清源；先清标志则中断持续到来而无人在 ISR 里撤电平线，形成中断风暴
  if (!KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  }
  // VID-ENG-JOB：标志已经清（或屏蔽写 0 失败但作业不会再被判定），在飞与等待的作业到这里必须清掉：DPC 不会再来，
  //   不清的话队首的 VidJobBusy 永远归不了 0，下一次上电之后每个提交都只入队、都不启动（节点 1 的栅栏全停），
  //   而非分页池里每个作业还占着 3.2 KB。清出来的作业按队列顺序补报完成（系统侧的等待因此有结果），下一次上电沿用
  //   同一个队列。清掉的若是已经启动的队首（或引擎 0 还有扣留），单元可能还在执行它：先复位单元，再关闭分页
  //   （vdec.c 的 RkgVidEngPowerDownStop，vdec0、AV1、编码核 0、vdec1 与编码核 1 的下电链同一段）。复位失败时单元可能仍在
  //   访存：分页不关、不下电
  if (RkgVidEngPowerDownStop(Dev, (ULONG)RKG_VID_ENGINE_VDEC0, "video power off") == RKG_VID_DOWN_FAIL) {
    return FALSE;                              // 原因行已写；标志的去向同关闭分页失败那一支
  }
  // 整设备下电：其余引擎的队列由各自的下电链清过；它们没有上电（下电链提前返回）时队列里可能还有排着的作业，这里
  //   一并清掉。运行时的节点下电不清：引擎 0 的队列已由上一步按切换期间的规则处理，别的引擎不归这一次下电
  if (WholeDevice != FALSE) {
    RkgVidJobPurge(Dev, 0ull, TRUE, "video power off");
  }
  St = RkgVidMmuOff(Dev, &Run);
  if (!NT_SUCCESS(St)) {
    // 单元仍带电、两组分页状态不明：扣住的影子页表不还。状态已记为"失效"，设备重新启动之前不会再有成功的下电或
    //   复位，因此这一份页到那时才回收——日志写明，读日志的人不必再找它去哪了
    GpuLog('E', "video: power-off chain step 3 (close the two paging groups) failed 0x%08x; the unit stays powered and "
           "the held shadow page directory (pid %p, fence %u) is not reclaimed until the device restarts", St,
           (PVOID)(ULONG_PTR)InterlockedCompareExchange(&Dev->Vid.VidShadHoldPid, 0, 0),
           (UINT)InterlockedCompareExchange(&Dev->Vid.VidShadHoldFence, 0, 0));
    return FALSE;                              // 标志保留：状态已记为"失效"，ISR 继续认领这两路中断
  }
  if (KeepRun) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);   // 关闭分页的第 3 子步已把屏蔽写回 0，到这里才清标志
  }
  // VID-ENG-RST：两组分页已经关掉，vdec0 不会再按扣住的影子页表访存，还引擎 0 的扣留（与编码核 0 共用的第 2 版
  //   那一份由后停的那个引擎还）。放在这里而不是清队列那一步：清队列在第 2 步之后、关闭分页之前，那时 DTE_ADDR
  //   还指着这张目录。AV1 与编码核 0 的扣留由各自的下电链在关闭分页之后还
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  St = RkgVidUnitPowerOff(Dev, RKG_VID_UNIT_VDEC0, 0u, &Fail);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "video: power-off chain step 4 (power off) failed 0x%08x", St);
    return FALSE;
  }
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].DownCount++;
  // 5：I 行带产品号、两组的 STATUS 与 DTE_ADDR、两条链的次数与中断的各计数。vdec0 的八个数按 RKG_VID_VDEC0_ST_FIRST
  //   起的位序（就绪、总线、错误、超时、缓冲空、运动矢量错误、CABAC 完成、软复位就绪），每组的三个数按页错误读、
  //   页错误写、总线读错误
  GpuLog('I', "video: power-off chain done: hwid 0x%08x, group 0 status 0x%08x dte 0x%08x, group 1 status 0x%08x "
         "dte 0x%08x (chains up %lu, down %lu; irq isr %lu dpc %lu; vdec0 %lu %lu %lu %lu %lu %lu %lu %lu; "
         "group 0 page %lu write %lu bus %lu; group 1 page %lu write %lu bus %lu)",
         Vals[RKG_VID_PROBE_READ_HWID], Vals[RKG_VID_PROBE_READ_ST0], Vals[RKG_VID_PROBE_READ_DTE0],
         Vals[RKG_VID_PROBE_READ_ST1], Vals[RKG_VID_PROBE_READ_DTE1], Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].UpCount,
         Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].DownCount,
         Dev->Vid.IrqIsrCount, Dev->Vid.IrqDpcCount,
         Dev->Vid.IrqVdec0Count[0], Dev->Vid.IrqVdec0Count[1], Dev->Vid.IrqVdec0Count[2], Dev->Vid.IrqVdec0Count[3],
         Dev->Vid.IrqVdec0Count[4], Dev->Vid.IrqVdec0Count[5], Dev->Vid.IrqVdec0Count[6], Dev->Vid.IrqVdec0Count[7],
         Dev->Vid.IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid.IrqMmuCount[0][RKG_VID_IRQ_KIND_PAGE_WR],
         Dev->Vid.IrqMmuCount[0][RKG_VID_IRQ_KIND_BUS],
         Dev->Vid.IrqMmuCount[1][RKG_VID_IRQ_KIND_PAGE_RD], Dev->Vid.IrqMmuCount[1][RKG_VID_IRQ_KIND_PAGE_WR],
         Dev->Vid.IrqMmuCount[1][RKG_VID_IRQ_KIND_BUS]);
  // 6：作业侧的诊断汇总行（docs\video\engine\jobs\reference.md 第 7 节）。单独一行而不是接在上面那一行后面：
  //   GpuLog 的单行上限 512 字节，上面那一行已经用掉约 420。这一行只供事后查日志：gpudiag 的 video_jobs 读 Escape
  //   0xE08 VIDEO_STATE，不解日志；那一码不读写视频寄存器，视频关闭时也读得到，这一行在不在都不影响它
  RkgVidJobsLog(Dev);
  return TRUE;
}

// 单元描述的 ChainDown（运行时的节点 1 下电）：vdec0 的下电链，只清引擎 0 的队列（见 vidVdec0Down 的函数头）。
//   返回值按单元描述的契约（video.h 的 RKG_VID_UNIT_DESC：TRUE = 单元已进入目标状态，即下电后没有标为失效且已断电）。
//   三种情形：
//   * 进入时"视频在运行"为真、链全部做完：这一次断电了，返回 TRUE。
//   * 进入时标志已为假（单元本来不在运行）：这一次没有单元可断电，节点下电把它当成已在目标状态，只有单元标为
//     失效时才算失败。标志在调用 vidVdec0Down 之前取：下电链自己会清标志。
//   * 进入时标志为真、窗口已解除映射：链清掉标志但没有下电（域仍带电），按契约是失败，返回 FALSE。窗口只在停止
//     设备释放资源时解除映射，而停止设备在取 CtlLock 拆硬件之前已经由 RkgVidRtpmSuspend 停掉运行时电源；此后
//     不会再有一次节点下电走到这一支
static BOOLEAN
vidVdec0ChainDown (PGPU_DEVICE Dev)
{
  BOOLEAN WasRunning = RkgVidIsRunning(Dev);

  if (vidVdec0Down(Dev, FALSE) != FALSE) {
    return TRUE;
  }
  if (WasRunning == FALSE) {
    return (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State != RKG_VID_ST_BROKEN) ? TRUE : FALSE;
  }
  return FALSE;
}

// 停止设备、关机、D3 与启动设备失败撤销的调用点：先关其余单元（上电的反序），再关 AV1，最后按 vdec0 的下电链关 vdec0。
// 各单元的链、它们的相对次序与两个提前返回的理由见上面的函数头注释；vdec0 的五步在 vidVdec0Down 里（单元描述的
// ChainDown 也经它），两种调用方式下每一步、每一笔寄存器写都相同，这里清全部引擎的队列。
VOID
RkgVidLifeDown (PGPU_DEVICE Dev)
{
  // IEP2 排在最前（上电的最后一个，反序）：先清"在运行"→ 关中断 → 关闭一组分页 → 下电表 → 放低速段 → 放公共段。
  //   失败只标 IEP2；"在运行"为假时它一笔寄存器都不写。必须在其余各条链之前：IEP2 的上电不依赖"视频在运行"
  //   （VideoEnable 为 0 的独立路径），vdec0 这次没有上电时它可能仍上着电
  RkgVidIep2LifeDown(Dev);
  // RGA3 的两核紧随其后（反序：核 1、核 0）：先清"在运行"→ 关中断 → 关闭分页 → 下电表 →
  //   （核 0）放公共段。失败只标本核；"在运行"为假的核一笔寄存器都不写。必须在其余各条链之前：RGA3 的上电不依赖
  //   "视频在运行"（VideoEnable 为 0 的独立路径），vdec0 这次没有上电时它可能仍上着电
  RkgVidRga3LifeDown(Dev);
  // VID-ENG-RST：先停引擎 0 与引擎 1 的超时定时器与复位工作项（各一套：置"停止中"、取消定时器、排空 DPC、等在锁外
  //   读到"已排队"为 0 再释放工作项）。在"视频没有在运行"的分支之前：上一次上电留下的工作项可能还排着。引擎 2、
  //   引擎 3（vdec1）与编码核 1 的那一套由各自的下电链自己停；AV1 的链也会停它自己那一套（运行时的节点 2 下电不经过
  //   这里），此处先停一次，链里按"停止中"跳过第二次
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_AV1);

  // rkjpegd 在下电链的最前（上电的最后一个，反序）：一组 INT_MASK ← 0 → 清"rkjpegd 在运行" → 关闭一组分页 →
  //   下电表 → 放公共段引用。失败只标 rkjpegd 自己。必须在各条链与两个提前返回之前：rkjpegd 的上电不依赖
  //   "视频在运行"（VideoEnable 为 0 的独立路径），vdec0 这次没有上电时它可能仍上着电。"rkjpegd 在运行"为假时它
  //   一笔寄存器都不写
  //   VEPU121 的四个核排在更前（上电的最后一个反序，核 3～0）：屏蔽 → 清"在运行" → 关闭一组分页 → 下电表 →
  //   放低速段 → 放公共段。同样在 rkjpegd 与各条链之前，未在运行的核一笔寄存器都不写
  RkgVidJpegeLifeDown(Dev);
  RkgVidJpgdLifeDown(Dev);
  // 编码核 1 在编码核 0 之前关闭（核 1 的两根链接门控挂在核 0 的时钟下）：两组 INT_MASK ← 0 → 清引擎 4 的队列
  //   （清掉了已启动的队首或引擎 4 还有扣留时先复位核 1，复位之后重写这四笔屏蔽）→ 清"编码核 1 在运行" → 两组关闭
  //   分页 → 还引擎 4 的扣留 → 核 1 的下电表。失败只标核 1 自己。必须在两个提前返回之前：核 1 的上电不依赖
  //   "视频在运行"，vdec0 这次没有上电时核 1 仍可能上着电。核 1 没有上电时它一笔寄存器都不写
  RkgVidVenc1LifeDown(Dev);
  // 编码核 0 在 vdec0 与 AV1 的下电链之前先关闭（design.md 的 VID-PLAT-PWR-EN 的编码一节）：两组 INT_MASK ← 0、
  //   0x020 ← 0、0x024 ← 0x3FF → 清引擎 2 的队列 → 清"编码在运行" → 两组关闭分页 → 核 0 的下电表。失败只标编码
  //   自己。必须在两个提前返回之前：编码的上电不经过 PD_VDPU，也不看"视频在运行"，vdec0 这次没有上电时
  //   编码可能仍上着电。EncOn 为假时它一笔寄存器都不写
  RkgVidVencLifeDown(Dev);
  // VDPU121 在 vdec1 与 vdec0 的下电链之前先关闭（上电的反序，video_v121_hw.c 的 RkgVidV121LifeDown）：一组 INT_MASK
  //   ← 0 → 清"VDPU121 在运行" → 关闭一组分页 → 下电表 → 放低速段 → 放公共段引用。失败只标 VDPU121 自己。必须在
  //   vdec1 与两个提前返回之前：VDPU121 的上电不依赖"视频在运行"（VideoEnable 为 0 的独立路径），vdec0 这次没有
  //   上电时它可能仍上着电。"VDPU121 在运行"为假时它一笔寄存器都不写
  RkgVidV121LifeDown(Dev);
  // vdec1 在 vdec0 的下电链之前先关闭（design.md 的 VID-PLAT-PWR-EN 的 vdec1 一节，video_vdec1_hw.c 的
  //   RkgVidVdec1LifeDown），次序与 vdec0 的下电链相同：停引擎 3 的超时定时器与复位工作项 → 两组 INT_MASK ← 0
  //   → 清"vdec1 在运行" → 停单元（清引擎 3 的整队，清掉了已启动的队首或引擎 3 还有扣留时先复位 vdec1；复位失败时
  //   不关分页、不下电）→ 两组关闭分页 → 还引擎 3 的扣留 → vdec1 下电表 → 放公共段引用。同样必须在两个提前返回
  //   之前：vdec1 的上电不依赖"视频在运行"，vdec0 这次没有上电时 vdec1 可能仍上着电（VideoEnable 为 0 的独立
  //   路径）。vdec1 没有上电（"在运行"为假）时它只停引擎 3 的那一套，一笔寄存器都不写
  RkgVidVdec1LifeDown(Dev);
  // AV1 在 vdec0 的下电链之前先关闭（design.md 的 VID-PLAT-PWR-EN 的 AV1 部分）：停引擎 1 的那一套 → 清引擎 1 的
  //   队列（按需先复位 AV1）→ 清"AV1 在运行" → 关闭 VSI 分页 → AV1 的下电表 → 放公共段引用。失败只标 AV1 自己，
  //   vdec0 的下电链仍然执行。同样必须在两个提前返回之前：运行时电源可以单独关掉节点 1（vdec0 不在运行）而节点 2
  //   仍上着电，那时只有这一句能为 AV1 下电、关闭它指向设备级空目录的 VSI 分页（拆除随后归还那两页）。Av1On 为假
  //   （没有上电，或两块窗口已解映射）时它一笔寄存器都不写
  RkgVidAv1LifeDown(Dev);
  if (!RkgVidIsRunning(Dev)) {
    // VID-ENG-JOB：视频没有在运行，队列里不可能有在飞的作业（启动作业要求标志为真），但可能有堆着的作业与一个
    //   永远等不到完成的队首。清一次：这一条路径也走，下一次上电才不会从"卡住的队列"开始
    RkgVidJobPurge(Dev, 0ull, TRUE, "video power off (the unit was not running)");
    // VID-ENG-RST：扣住的影子页表不在这里还。"不在运行"也可能是窗口已经解映射、分页从没关过的那一支留下的，那时
    //   单元仍可能在按它访存；扣留项按归属键认（不复用），留着不会把别的进程的影子当成扣留中，下一次复位成功或
    //   下电关闭分页之后由那一次还
    return;
  }
  // 没有 vdec0 窗口（窗口已解除映射，或从来没有映射）时与 RkgVidReset 同一做法：一笔都不写，直接返回。
  //   仍清一次标志：ISR 在它为真时才读视频寄存器，窗口既然访问不了，就不该再认领这两路中断
  if (!NT_SUCCESS(vidWinOk(Dev))) {
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
    RkgVidJobPurge(Dev, 0ull, TRUE, "video power off (the window is gone)");
    // VID-ENG-RST：这一支不还扣住的影子页表。此处只能确认标志已清，窗口已解映射 ⇒ 既证明不了单元已经停下，也确认不了
    //   两组分页已关（关分页要访问窗口，做不了）。宁可多留一份，也不还一张单元可能还在用的页：它留到下一次上电后的
    //   复位，或者设备重新启动
    if (InterlockedCompareExchange(&Dev->Vid.VidShadHold, 0, 0) != 0) {
      GpuLog('W', "video: power off without the vdec0 window: the held shadow page directory (pid %p, fence %u) stays "
             "held (the unit may still be under it; the paging groups were never closed)",
             (PVOID)(ULONG_PTR)InterlockedCompareExchange(&Dev->Vid.VidShadHoldPid, 0, 0),
             (UINT)InterlockedCompareExchange(&Dev->Vid.VidShadHoldFence, 0, 0));
    }
    return;
  }
  (VOID)vidVdec0Down(Dev, TRUE);
}

// ---- 中断分派（VID-PLAT-IRQ） ------------------------------------------------------------------------------------------
// 两路电平中断（vdec0 的 SPI 95 与它的 IOMMU 的 SPI 96）进 GPU 的同一个 ISR：hw.c 在显示分支之后、HwOn 判断之前调用
//   RkgVidIsr，在 DPC 里调用 RkgVidDpc（各一行调用）。ISR 只在"视频在运行"为真时读视频寄存器：读 vdec0 的 function 段
//   0x380 与两组的 INT_STATUS，按 rk_iommu_irq 的顺序清源，把读数用原子操作并进待处理位，排 DPC 并返回 TRUE；两处
//   都是 0 时不认领。DPC 解码并按原因写日志与计数：同一原因只写第一次，之后只加计数。顺序与理由见
//   docs\video\platform\interrupts\design.md，日志行见同目录 testing.md。
// 两组 IOMMU 的处理是 RkgVidMmuIsrGroup，编码核的分支（video_venc_hw.c 的 RkgVidVencIsr）用同一个函数、换成
//   编码核的窗口与组基址：两个单元都是第 2 版的 IOMMU，组内偏移与清源顺序相同。

// 窗口内的一笔读写。ISR 与 DPC 都不经执行器：没有轮询，也不需要写前落盘（ISR 里不能写日志）
static uint32_t
vidWinRd (PGPU_DEVICE Dev, uint32_t Off)
{
  return READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + Off));
}

static VOID
vidWinWr (PGPU_DEVICE Dev, uint32_t Off, uint32_t Val)
{
  WRITE_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + Off), Val);
}

// 一组 IOMMU 的 ISR 处理（声明见 video.h）。vdec0 的两组与编码核的两组共用这一份：两个单元都是第 2 版的 IOMMU，
//   组内偏移相同，只有窗口与组基址不同。按 rk_iommu_irq 的顺序：读 PAGE_FAULT_ADDR 与 STATUS；有页错误时先把这个
//   IOMMU 的各组 INT_MASK 写 0（厂商的页错误回调在这一刻经 rockchip_iommu_mask_irq 屏蔽各组，见 mpp_iommu.c 与
//   mpp_rkvenc2.c），再清 TLB；屏蔽已为 0，因此不发"页错误已处理"（rk_iommu_irq 只在屏蔽非 0 时发）：IOMMU 停在页错误
//   状态、不再反复报同一个错误，作业由硬件超时或软件超时结束，复位重新打开分页之后由复位路径写回屏蔽。最后清中断。
//   故障地址与状态先到先留：待处理位里已经有页错误位时不重读这两格，保留第一次的那一份。
//   Bases 是这个 IOMMU 各组的基址（RKG_VID_MMU_GROUPS 项），Group 是本组。返回 1 = 本组有中断并已认领
uint32_t
RkgVidMmuIsrGroup (const volatile UCHAR *Win, const uint16_t *Bases, uint32_t Group, volatile LONG *Pend, ULONG *Iova,
                   ULONG *Status)
{
  uint32_t Base = Bases[Group];
  uint32_t Ist;
  uint32_t H;

  Ist = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_STATUS));
  if (Ist == 0u) {
    return 0u;                                     // 本组没有中断
  }
  // 故障地址与状态是上报给系统的页错误现场（DPC 经引擎描述的 FaultDecode 解出，vidPfScene 拷下、vidPfReport 上报），
  //   不是只给日志与计数用的。待处理位里已经有页错误位时先到先留：保留第一次的那一份，不覆写（判定见 video_calc.h 的
  //   RkgVidMmuIsrKeepScene）。清源、屏蔽与并位不受影响，本次认领的位照样清掉、照样并进待处理位
  if (RkgVidMmuIsrKeepScene((uint32_t)InterlockedCompareExchange(Pend, 0, 0), Ist) == 0u) {
    *Iova = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_PAGE_FAULT));
    *Status = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  }
  if ((Ist & RKG_VID_MMU_INT_PAGE) != 0u) {
    for (H = 0u; H < RKG_VID_MMU_GROUPS; H++) {
      WRITE_REGISTER_ULONG((volatile ULONG *)(Win + Bases[H] + RKG_VID_MMU_INT_MASK), 0u);
    }
    WRITE_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_COMMAND), RKG_VID_MMU_CMD_ZAP);
  }
  WRITE_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_CLEAR), Ist);   // 只清本次认领的位
  InterlockedOr(Pend, (LONG)Ist);
  return 1u;
}

// ISR 的视频分支（design.md 的"ISR 的步骤"七步）：标志为假时立即返回 FALSE、不读寄存器；认领时清源、原子记位、
//   排 DPC。不加锁、不等待、不分配、不写日志。多个 CPU 可能并发进入，待处理位与计数都用 Interlocked 操作
BOOLEAN
RkgVidIsr (PGPU_DEVICE Dev)
{
  uint32_t I;
  uint32_t Vdec0;
  uint32_t Claimed = 0u;

  if (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running == FALSE || Dev->Vid.Vdec0 == NULL) {
    return FALSE;                                  // 视频没有上电、正在下电，或窗口没有映射：一笔寄存器都不读
  }
  Vdec0 = vidWinRd(Dev, RKG_VID_VDEC0_RSTS);       // function 段 0x380：中断与状态位
  if (Vdec0 != 0u) {
    vidWinWr(Dev, RKG_VID_VDEC0_RSTS, 0u);         // 撤掉电平线，同时清状态位
    InterlockedOr((volatile LONG *)&Dev->Vid.IrqPendVdec0, (LONG)Vdec0);
    Claimed = 1u;
  }
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    if (RkgVidMmuIsrGroup(Dev->Vid.Vdec0, RkgVidMmuBase, I, &Dev->Vid.IrqPendMmu[I], &Dev->Vid.IrqIova[I],
                          &Dev->Vid.IrqStatus[I]) != 0u) {

      Claimed = 1u;
    }
  }
  if (Claimed == 0u) {
    return FALSE;                                  // 两处都是 0：不是视频的中断，交给后面的 GPU 三路判断
  }
  InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqIsrCount);
  (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  return TRUE;
}

// DPC 的视频分支（design.md 的"DPC 的步骤"六步）：取走待处理位、解码、按原因写日志与计数。同一原因只写第一次，
//   之后只加计数（原因由"哪一组、哪种故障、读或写"决定，各项有各自的计数）。不访问视频寄存器、不持 HwRundown。
//   DPC 可被重复排队并在另一个 CPU 上并发执行，因此计数与"已写过"标志都用 Interlocked 操作：普通读改写会丢计数，
//   或用同一个原因写两行
VOID
RkgVidDpc (PGPU_DEVICE Dev)
{
  static PCSTR const Vdec0Name[RKG_VID_VDEC0_ST_COUNT] = {
    "ready", "bus", "error", "timeout", "buffer empty", "colmv ref error", "cabac end", "soft reset ready"
  };
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_MMU_FAULT F;
  uint32_t          Idx[RKG_VID_VDEC0_ST_COUNT];
  uint32_t          Kinds;
  uint32_t          N;
  uint32_t          I;
  uint32_t          K;
  LONG              Ist;
  LONG              Vdec0;

  // VID-ENG-JOB：0x380 的待处理位由 RkgVidJobDpc 取走并放进 VidJobTakeVdec0（它先判作业），本函数只计这一份，
  //   一份位因此只判一次、只计一次
  Vdec0 = InterlockedExchange((volatile LONG *)&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidJobTakeVdec0, 0);
  if (Vdec0 != 0) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqDpcCount);
    N = RkgVidVdec0StBits((uint32_t)Vdec0, Idx);
    for (I = 0u; I < N; I++) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqVdec0Count[Idx[I]]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid.IrqVdec0Shown[Idx[I]], 1, 0) == 0) {
        GpuLog('D', "video: vdec0 status bit %lu (%s) set, 0x380 = 0x%08x (first time; later ones are only counted)",
               (ULONG)(Idx[I] + RKG_VID_VDEC0_ST_FIRST), Vdec0Name[Idx[I]], (uint32_t)Vdec0);
      }
    }
  }
  for (I = 0u; I < RKG_VID_MMU_GROUPS; I++) {
    // VID-ENG-JOB：两组 INT_STATUS 同样由 RkgVidJobDpc 取走并交接，这里只计这一份（一组一份）
    Ist = InterlockedExchange((volatile LONG *)&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidJobTakeMmu[I], 0);
    if (Ist == 0) {
      continue;
    }
    InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqDpcCount);
    RkgVidMmuFault((uint32_t)Ist, Dev->Vid.IrqStatus[I], Dev->Vid.IrqIova[I], &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqMmuCount[I][K]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid.IrqMmuShown[I][K], 1, 0) == 0) {
        GpuLog('E', "video: group %lu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later ones "
               "are only counted)", (ULONG)I, FaultName[K], F.Iova, (uint32_t)Ist, Dev->Vid.IrqStatus[I]);
      }
    }
  }
}
