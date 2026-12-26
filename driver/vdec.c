// vdec.c：视频单元的作业执行与完成（VID-ENG-JOB）——按引擎的提交分流、校验、拒绝、队列、启动作业、完成判定与作业 DPC。
//   视频单元没有命令处理器：一次作业就是一张寄存器写表（解码节点 RKG_VID_SUB_PRIV，3088 字节；编码节点
//   RKG_VID_SUB_ENC_PRIV，16400 字节的写表加 8 字节的用户序号），由内核直接写寄存器启动。
//   引擎描述（video_eng.h 的 RKG_VID_ENG_DESC）给每个视频引擎（0 = vdec0 / 节点 1，1 = AV1 / 节点 2，2 = 编码核 0 /
//   节点 3，3 = vdec1 / 节点 1 的第二引擎，4 = 编码核 1 / 编码节点的第二引擎，其后是 VDPU121、rkjpegd、VEPU121 四核、
//   RGA3 两核与 IEP2）的单元号、"在运行"标志、窗口、作业描述（启动步骤、完成判定与补写的数据，video_calc.h 的
//   RKG_VID_JOB_DESC）与切换页目录的执行体。vdec0 的描述与适配函数在本文件；其余十三个引擎的描述对象（RkgVidEngDesc<名>）、
//   适配函数与日志行在各自的单元文件（video_av1_hw.c、video_venc_hw.c、video_vdec1_hw.c、video_v121_hw.c、
//   video_jpgd_hw.c、video_jpege_hw.c、video_rga3_hw.c、video_iep2_hw.c），本文件的指针表 vidEngDesc 按引擎号排。
//   第二引擎与它的主引擎是同一 IP（vdec1 与 vdec0 是 VDPU381，编码核 1 与编码核 0 是 VEPU580）：作业描述用主引擎的那一份
//   （窗口由引擎描述给），切换表也是主引擎的那张、组表换第二引擎的。
//   启动分两段。先切换本引擎的页目录（vdec0 与编码核 0 是 video_calc.h 的 RkgVidMmuSwitchRun / 同一个带组基址的入口：
//   分页打开时进入停顿，在停顿中写 DTE_ADDR、读回核对 [31:4]、清整表 TLB，再退出停顿；AV1 是 VSI 的 RkgVidVsiSwitch：
//   先关闭分页，写本进程的 PTA 页地址后重新打开分页、刷 TLB、读回分页已打开）；失败时不写启动位，作业按失败完成并写
//   一行原因。第二段 vdec0 是 0x02C ← 0x01000062 → 0x380 ← 0（清上一个作业留下的状态位）→ 三笔 cache 尺寸 0x13 → 三笔清
//   cache 1 → 用户条目 → 内存屏障 → 0x028 ← 1；AV1 是 swreg1 ← 0 → 各地址的高半寄存器 ← 0 → 用户条目 → 内存屏障 →
//   swreg1 ← bit0；编码核 0 是 0x014 ← 2 → 5 µs → 0x014 ← 0 → 0x5300 ← 2 → 0x020/0x024/0x028 → 0x304 ← 0 → 用户条目 →
//   内存屏障 → 0x010 ← 0x100（三边的启动位都是最后一笔，它之前必有一笔屏障）；逐笔由 video_calc.h 的 RkgVidJobStep 按
//   本引擎的作业描述产生。本文件只按顺序写与落盘，自己不含寄存器号。
//   ISR 只搬读数（video_hw.c 的 RkgVidIsr：读 0x380、写 0x380 ← 0、读两组的故障寄存器并清源、排 DPC）。完成判定、
//   上报与启动下一个作业都在 DPC（RkgVidJobDpc，video_hw.c 的 RkgVidDpcAll 在各单元的 DPC 之前调用它）。DPC 因此会写
//   视频寄存器（启动作业），前提是"下电链之前节点 1 上没有在飞的作业"——下电链与进程销毁都会清队列
//   （vid_reset.c 的 RkgVidJobPurge），清完 VidJobBusy 归 0。
//   并发规则：每个引擎的队列与在执行的作业由自己的 VidJobLock 护——提交在 PASSIVE、完成判定在 DISPATCH，ISR 不参与。
//   两引擎节点的分派与按序上报另有节点级的上报表锁（video.h 的 RKG_VID_MC_NODE）：锁的次序是引擎的 VidJobLock
//   （引擎号小的先）→ 上报表锁 → GPU_DEVICE.ReportLock[节点序]；上报表锁内只动链表、绑定与计数、经系统回调的上报，
//   不写日志、不调用系统回调以外的函数。
//   启动作业的路径不取 PagingLock：影子页表与正在执行的作业不互斥（重走期间可能读到改了一半的表项，按 IOMMU 页错误
//   处理），而且取锁会与 PagingLock → HwGate → AsLock 的既定次序反序。
//   从本文件拆出的三个文件：vid_resring.c（作业结果环，Escape 0xE0A / 0xE0B / 0xE0C 的读取）、vid_mcore.c（两引擎节点的
//   分派、上报表与抢占）、vid_reset.c（清队列、超时与复位、页错误的上报与读回诊断）；vdec 一族之间的原型在 vid_priv.h，
//   与单元文件共用的类型与入口在 video_eng.h。
//   顺序、判定表与日志行的依据见 docs\video\engine\jobs\{design,reference}.md。
// 文档：VID-ENG-JOB、VID-ENG-MCORE、VID-ENG-RST、VID-MMU-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "render.h"     // RKG_CONTEXT / RKG_PROCESS、RkgProcessFromHandle、RKG_POOL_TAG
#include "wddmif.h"     // RkgReportCompleted：作业完成的上报
#include "etw.h"        // RkgEtwVidJobFailFill / RkgEtwVideoJobFail：作业失败行旁边的视频事件
#include "video_rcb_calc.h"   // SRAM 行缓冲：两个窗口、固定表与一笔启动步骤的替换（RkgVidRcbStep）
#include "vidshadhold.h"      // vdec0 描述里"扣留哪一种影子页表"的取值（RKG_VID_HELD_FMT_*）
#include "vid_priv.h"         // vdec 一族之间的原型与私有宏；经它带入 video_eng.h 的作业结构、引擎描述与日志表的类型

// 这个作业的行缓冲地址要换到本核的 SRAM 窗口（提交时定）：开关 VideoSramRcb 为 1，且本进程的第 2 版影子已映射两个
//   窗口。标志与引擎无关：AV1 与编码核也带（它们的写表里也有这些寄存器号），换不换在启动时按引擎描述的 Rcb 定——
//   没有 SRAM 的单元照样写用户态给的地址
#define RKG_VID_JOB_F_RCB      0x8u
// 提交私有数据尾部包含 8 字节用户序号（编码 16408 字节，或解码 3096 字节）：解码作业仅在置该标志且 UserSeq 非 0 时写入结果环
#define RKG_VID_JOB_F_USERSEQ  0x10u

// 日志限次：前这么多次启动的"作业开始"与"切换页目录完成"两行、前这么多次完成写整行，之后只计数。一个视频帧一次
//   启动，不限量会把日志淹没。启动不逐笔写日志：逐笔行与逐笔落盘每笔约 3 ms，一次 174 笔的启动要 550 ms，期间
//   清队列只能等它写完；逐笔的写入只在作业失败时从写表补写一次（vidJobDump）
#define RKG_VID_JOB_LOG_FIRST  64u

// 失败作业补写写表的限次在作业描述里（video_calc.h 的 RKG_VID_JOB_DESC.DumpFirst：解码两个引擎 16，编码核 0 是 2，一张
//   编码写表 1351 笔、169 行）；够不够补写由 RkgVidJobDumpFull 判

// 各单元的作业 DPC 在本文件后半定义，RkgVidJobDpc 在它们之前引用，因此先声明（复位、清队列与两核分派的跨文件入口
//   在 vid_priv.h）
static VOID    vidVdec1JobDpc (PGPU_DEVICE Dev);
static VOID    vidV121JobDpc (PGPU_DEVICE Dev);
static VOID    vidJpgdJobDpc (PGPU_DEVICE Dev);
static VOID    vidJpegeJobDpc (PGPU_DEVICE Dev);
static VOID    vidRga3JobDpc (PGPU_DEVICE Dev);
static VOID    vidIep2JobDpc (PGPU_DEVICE Dev);

// 窗口内的一笔写。ISR 与 DPC 都不经执行器：没有轮询，也不需要读回
static VOID
vidJobWr (PGPU_DEVICE Dev, volatile UCHAR *Win, uint32_t Off, uint32_t Val)
{
  UNREFERENCED_PARAMETER(Dev);
  WRITE_REGISTER_ULONG((volatile ULONG *)(Win + Off), Val);
}

// vdec0 的两组 IOMMU 的诊断读数（读哪些、何时读、不读的前提见 video_eng.h 的 VID_MMU_SNAP）
static VOID
vidMmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((RkgVidIsRunning(Dev) == FALSE) || (Dev->Vid->Vdec0 == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec0 + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec0 + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec0 + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec0 + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec0 + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

// 解码核的出错状态字 0x384～0x39C（video_calc.h 的 RKG_VID_DEC_ERR）：作业判定之后、下一个作业启动之前读一次，
//   进失败行与完成行。前提与 vidMmuSnap 相同：视频不在运行或窗口没有映射时一笔都不读，原值全填 0xFFFFFFFF
static VOID
vidDecErrSnap (PGPU_DEVICE Dev, RKG_VID_DEC_ERR *E)
{
  uint32_t Raw[RKG_VID_JOB_ERRINFO_WORDS];
  uint32_t I;

  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    Raw[I] = 0xFFFFFFFFu;
  }
  if ((RkgVidIsRunning(Dev) != FALSE) && (Dev->Vid->Vdec0 != NULL)) {
    for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
      Raw[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid->Vdec0 + RKG_VID_JOB_WIN + RKG_VID_JOB_REG_ERRINFO +
                                                      4u * I));
    }
  }
  RkgVidDecErrDecode(Raw, E);
}

// 切换页目录用三个单元同一份执行器回调（video_hw.c 的 RkgVidSeqCb），上下文置 Quiet：启动作业可能在 DPC 里（DISPATCH），
//   这一趟只用 READ/WRITE_REGISTER_ULONG 与 KeStallExecutionProcessor，不写 D 行、不落盘。切换页目录的每一笔都有界（轮询
//   超时之后停在失败步），失败时那一行 E 写出停在哪一（组）步、寄存器、期望值与最后读数；切换完成一行写出读回值。逐笔
//   写行并落盘会让每次启动多出数十毫秒。
//   vdec0 的最坏耗时：一条命令重发到上限是 4 × 10 ms，一组最多两条命令（进停顿与退出停顿；分页没打开时只有打开
//   分页一条）再加一次 10 ms 的页错误轮询，两组合计 180 ms；正常时停顿在数微秒内应答。AV1 的 VSI 表只有一次读回
//   0x388 的轮询（1 µs 一次、超时 10 ms）
//   Core 是编码核的核号（0 = 编码核 0，1 = 编码核 1），执行器按它选该核的窗口与 IOMMU 组窗口（video_hw.c 的 vidSeqWin）；
//   解码核与 AV1 传 0（它们的寄存器组不按核号分）
VOID
vidSwCtx (RKG_VID_SEQ_CTX *C, PGPU_DEVICE Dev, ULONG Unit, uint32_t Core)
{
  RkgVidSeqCtxInit(C, Dev, Unit, "switch", Core);
  C->Quiet = 1u;
}

// SRAM 行缓冲的读回：十个行缓冲寄存器（单元内 0x214～0x238）在作业完成之后的写值与读回值。DPC 在持本引擎的
//   VidJobLock、"在执行"仍为 1 时读（那时这个作业还写在寄存器里），放锁之后写行：日志取全局日志锁，不在引擎锁里做。
//   Have 为 0 = 作业的写表里没有这一条（日志写 none，不参与比较）
#define RKG_VID_RCB_READ_COUNT  10u
typedef struct _VID_RCB_READ {
  UINT     FenceId;
  uint32_t Have[RKG_VID_RCB_READ_COUNT];
  uint32_t Wrote[RKG_VID_RCB_READ_COUNT];
  uint32_t Read[RKG_VID_RCB_READ_COUNT];
} VID_RCB_READ;

// 故障解码：vdec0 与编码核 0 的两组是同一种（RkgVidMmuFault），读数取 ISR 记下的那一组（编码核的组基址在 ISR 里按
//   编码核的组窗口取）；AV1 的 VSI 0x384 低 3 位是三个状态位（含义未查到），故障地址取 ISR 记下的 0x380 读数，没有读写
//   方向位，Write 恒 0（RkgVidVsiFault）
static VOID
vidEngVdec0Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid->IrqStatus[Group], Dev->Vid->IrqIova[Group], F);
}

// RGA3 两核的故障解码：与 vdec0、编码核同一种（RkgVidMmuFault），读数取 ISR 记下的那一核的组（video_rga3_hw.c 的
//   RkgVidRga3Isr 并进核 n 自己的待处理位之前记下；每核只有一组 RKG_VID_RGA3_MMU_GROUP，组号恒为 0，所以存根按核号
//   而不是按组号排）。两个包装只差核号，公共体不按核号分支
VOID
vidEngRga3FaultCore (PGPU_DEVICE Dev, uint32_t Core, uint32_t Ist, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid->IrqRga3MmuStatus[Core], Dev->Vid->IrqRga3Iova[Core], F);
}

// IEP2 的故障解码：组只有一组（组 0，窗口内 +0x800），读数取它的 ISR 记下的 STATUS 与故障地址（video_iep2_hw.c 的
//   RkgVidIep2Isr 在并进待处理位之前记下）
VOID
vidEngIep2Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  RkgVidMmuFault(Ist, Dev->Vid->IrqIep2Status, Dev->Vid->IrqIep2Iova, F);
}

// vdec0 的窗口
static volatile UCHAR *
vidEngVdec0Window (PGPU_DEVICE Dev)
{
  return Dev->Vid->Vdec0;
}

// vdec0 的切换页目录：先把影子目录按第 2 版编码，再执行两组 IOMMU 的步骤表。DirPa 是进程影子目录的物理地址；
//   DteOut 给调用者的日志与读回核对用（vidJobStart 的日志用同一个编码）
static uint32_t
vidEngVdec0Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VDEC0, 0u);
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRun(&RkgVidSeqCb, &Sc, Dte, Out);
}

// vdec0 的单元复位：先软复位（只停解码核，之后的硬复位不会截断它正在发出的访存），软复位成败都接着做硬复位并重新打开
//   两组分页（软复位不动两组 IOMMU，页错误或作业出错之后 IOMMU 可能停在页错误或停顿状态，见 RkgVidResetPlan）。成败
//   以硬复位为准；不允许硬复位时以软复位为准
static NTSTATUS
vidEngVdec0UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  RKG_VID_RESET_PLAN Plan;
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_SEQ_RST    Rst;
  NTSTATUS           Soft;

  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&Rst, sizeof(Rst));
  Soft = RkgVidReset(Dev, 0u, NULL, &Fail);
  if (NT_SUCCESS(Soft)) {
    InterlockedIncrement(&E->VidRecoverSoft);
  }
  Plan = RkgVidResetPlan(NT_SUCCESS(Soft) ? 1u : 0u, 1u);
  if (Plan.Hard == 0u) {
    return (Plan.Fail == 0u) ? STATUS_SUCCESS : Soft;
  }
  InterlockedIncrement(&E->VidRecoverHard);
  return RkgVidReset(Dev, 1u, &Rst, &Fail);
}

// 复位时清队列的原因段：那一行读作"<原因>: N job(s) dropped from the queue"。解码单元直接用它；IEP2、RGA3 与
//   VEPU121 的两个函数（vidProcRstPurgeWhy、vidJpeRstPurgeWhy）只换错误位一档，其余原因回退到它。编码核用
//   vidVencRstPurgeWhy，写 encoder reset（编码核的 RKG_VID_RST_WHY_ERROR 是它自己置起的错误位）
PCSTR
vidRstPurgeWhy (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT: return "engine reset (timeout)";
  case RKG_VID_RST_WHY_FAULT:   return "engine reset (page fault)";
  case RKG_VID_RST_WHY_SYSTEM:  return "engine reset (system request)";
  case RKG_VID_RST_WHY_ADAPTER: return "adapter reset";
  case RKG_VID_RST_WHY_ERROR:   return "engine reset (decoder error)";
  case RKG_VID_RST_WHY_PURGE:   return "engine reset (process destroy)";
  default:                      return "slow reset";
  }
}

// 视频处理单元（IEP2、RGA3 两核）的清队列原因段：错误位一档写 engine reset (unit error)（与 RkgVidProcRstWhyName
//   一致），其余与解码单元相同
PCSTR
vidProcRstPurgeWhy (uint32_t Why)
{
  return (Why == RKG_VID_RST_WHY_ERROR) ? "engine reset (unit error)" : vidRstPurgeWhy(Why);
}

// ---- 作业路径上按引擎不同的部分（引擎描述的回调与日志行） ------------------------------------------------------------
// 判定与动作只在公共函数里有一份（vidJobStart、vidJobDpcRun、vidPfScene、vidPfReport、vidJobFinish）；这里只放按引擎
//   不同的读数与行文。行文逐字沿用：探针与开发板判据按行首与关键片段找行。

// 页错误行与 VideoMmuFault 事件的状态字段：vdec0 与编码核 0 是 ISR 记下的那一组的 STATUS，AV1 是 VSI 的 0x384 读数
static uint32_t
vidEngVdec0PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid->IrqStatus[Group];
}

// 读回诊断的目录现场，第 2 版（vdec0、vdec1、两个编码核）：写进两组 DTE_ADDR 的值与两组此刻的读回（描述的 MmuSnap 读）
VOID
vidPfDirV2 (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E)
{
  VID_MMU_SNAP Mmu;

  RtlZeroMemory(&Mmu, sizeof(Mmu));
  D->MmuSnap(Dev, &Mmu);
  E->VidPfDte = RkgVidMmuEnt(ShadPa, RKG_VID_MMU_ENT_VALID);
  E->VidPfDteRd[0] = Mmu.Dte[0];
  E->VidPfDteRd[1] = Mmu.Dte[1];
  E->VidPfGroups = 2ul;
}

// 读回诊断的目录现场，第 2 版、只有一组 IOMMU 的单元（VDPU121、rkjpegd、四个 JPEG 编码核、RGA3 两核、IEP2）：与上一个
//   相同，组数记 1——这些单元的快照把第二组填成 0xFFFFFFFF，诊断行照样写出它，判定不计这一组（RkgVidPfDteOk）
VOID
vidPfDirV2One (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E)
{
  vidPfDirV2(Dev, D, ShadPa, E);
  E->VidPfGroups = 1ul;
}

// 解码引擎的结果环写入回调（单元 1、2、4、5 共用；≤ DISPATCH_LEVEL）：
//   经 RkgVidDecResultBuild 生成解码结果项；未包含用户序号（3088 字节提交、无私有数据的空提交或长度拒绝）或 UserSeq 为 0 时直接返回。
//   VDPU381 的作业在 DPC 判定时锁存了码流错误，经 RkgVidDecResultErrSet 一并写进结果项；其余单元三个字段为 0。
VOID
vidEngDecResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus)
{
  rkgpu_video_dec_result Res;
  uint32_t               HasSeq = ((J->Flags & RKG_VID_JOB_F_USERSEQ) != 0u) ? 1u : 0u;
  uint32_t               HasFault = ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) ? 1u : 0u;

  RtlZeroMemory(&Res, sizeof(Res));
  if (RkgVidDecResultBuild(HasSeq, (uint64_t)J->UserSeq, (uint32_t)J->FenceId, HasFault, Verdict, Read, IsrStatus,
                           J->FaultStatus, J->FaultMmu, &Res) == 0u) {
    return;
  }
  RkgVidDecResultErrSet(&Res, J->HaveDecErr, J->DecStreamErr, J->DecErrMbs);
  RkgVidDecResPut(Dev, (PRKG_CONTEXT)J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
}
// VEPU121 四核"输出缓冲满"首次一行的按核计数（video_eng.h 声明）：video_jpege_hw.c 的结果读回累加，
//   RkgVidInflightReset 每次启动设备清零
volatile LONG RkgVidJpeBufFullCount[RKG_VID_JPEGE_CORES];

// ---- vdec0 的日志行 ----
static VOID
vidLogVdec0Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前两组 IOMMU 的状态：上一个作业留下的页错误或停顿在这里就能看到 */
  vidMmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x dte 0x%08x/0x%08x", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa, RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps,
         Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Dte[0], Mmu.Dte[1]);
}

static VOID
vidLogVdec0SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidMmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x/0x%08x dte 0x%08x/0x%08x; the "
         "start bit is not written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group,
         Sw->Seq.Step, RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls,
         Mmu.Status[0], Mmu.Status[1], Mmu.Dte[0], Mmu.Dte[1], Fails);
}

static VOID
vidLogVdec0Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：两组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidMmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u page directory switched: dte 0x%08x read back 0x%08x/0x%08x, iommu status "
         "0x%08x/0x%08x; paging was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x",
         J->FenceId, Dte, Mmu.Dte[0], Mmu.Dte[1], Mmu.Status[0], Mmu.Status[1], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x380、置起的错误位、解码核的出错状态字与两组 IOMMU 的读数
static VOID
vidLogVdec0Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                 const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  vidMmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (%s): pid %p, 0x380 = 0x%08x, fail bits 0x%08x, 0x384/0x388/0x38C = "
         "0x%08x/0x%08x/0x%08x, error mb x %u y %u; iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
         "fault addr 0x%08x/0x%08x; the video engine is reset before the next job",
         S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Err->Raw[0],
         Err->Raw[1], Err->Raw[2], Err->ErrMbX, Err->ErrMbY, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0],
         Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
}

VOID
vidLogVdec0PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "vdec: job %u hit an IOMMU fault (0x380 = 0x%08x, INT_STATUS 0x%08x): the job stays at the head of "
         "the queue and the video engine is reset; node %u stalls until then",
         S->FenceId, Status, Fault, (ULONG)vidJobNodeOf(Dev, EngIx));
}

VOID
vidLogVdec0PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "vdec: page fault group %u addr 0x%08x with no job in flight: counted, not reported (there is no "
         "fence to attribute it to); the unit is reset to reopen paging and unmask the two groups", Group, F->Iova);
}

VOID
vidLogVdec0PfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "vdec: page fault addr 0x%08x is outside the shadow range (4 GiB, the kernel reservation "
         "[0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table gave the address",
         F->Iova, ResvStart, ResvStart + ResvSize);
}

VOID
vidLogVdec0PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                    uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Status);
  GpuLog('E', "vdec: page fault group %u addr 0x%08x%s (STATUS 0x%08x): pid %p ctx %p fence %u, reported after the "
         "completion", Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, (PVOID)(ULONG_PTR)S->Pid,
         S->Ctx, S->FenceId);
}

VOID
vidLogVdec0PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "vdec: page fault group %u addr 0x%08x while the engine is being reset: counted, not reported", Group,
         F->Iova);
}

VOID
vidLogVdec0PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(EngIx);
  if (Sent == FALSE) {
    GpuLog('E', "vdec: page fault group %lu addr 0x%08x (kind %lu, fence %u) not reported: the synchronize routine is "
           "not available", P->Group, P->Iova, P->Kind, P->Fence);
    return;
  }
  GpuLog('I', "vdec: page fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)", P->Group,
         P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// ---- 生命周期的五行（RkgVidJobInit、RkgVidRstInit、RkgVidRstDone）--------------------------------------------------
// vdec0 的行先于另两个引擎定型，行首是 "vdec:"、不写引擎号与节点序；AV1 与编码核 0 共用 "vdec: engine <n> (node <m>):"
//   一套，后半句与 vdec0 只差在工作项分配失败一行的对象（"the video unit" / "that engine"）

static VOID
vidLogVdec0QueueReady (PGPU_DEVICE Dev, ULONG EngIx)
{
  GpuLog('I', "vdec: job queue on device %p ready (one job at a time, completions reported on node %u)", Dev,
         (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
}

VOID
vidLogEngQueueReady (PGPU_DEVICE Dev, ULONG EngIx)
{
  GpuLog('I', "vdec: job queue on device %p ready (engine %lu, one job at a time, completions reported on node %u)",
         Dev, EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
}

// 编码核 0 的队列在编码未上电时只建不写行：VideoEnc 为 0 时的日志与并入编码之前逐字相同
VOID
vidLogVencQueueReady (PGPU_DEVICE Dev, ULONG EngIx)
{
  if (vidEngRunning(Dev, (uint32_t)EngIx) == FALSE) {
    return;
  }
  vidLogEngQueueReady(Dev, EngIx);
}

static VOID
vidLogVdec0RstFlag (PGPU_DEVICE Dev, ULONG EngIx, BOOLEAN Cleared)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  if (Cleared != FALSE) {
    GpuLog('D', "vdec: the waiting-for-reset flag left by the previous power cycle is cleared (the queue is empty)");
  } else {
    GpuLog('W', "vdec: the waiting-for-reset flag is kept at power on: the queue still holds a job (a faulted one "
           "at the head)");
  }
}

VOID
vidLogEngRstFlag (PGPU_DEVICE Dev, ULONG EngIx, BOOLEAN Cleared)
{
  if (Cleared != FALSE) {
    GpuLog('D', "vdec: engine %lu (node %u): the waiting-for-reset flag left by the previous power cycle is "
           "cleared (the queue is empty)", EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
  } else {
    GpuLog('W', "vdec: engine %lu (node %u): the waiting-for-reset flag is kept at power on: the queue still holds "
           "a job (a faulted one at the head)", EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
  }
}

static VOID
vidLogVdec0RstWorkFail (PGPU_DEVICE Dev, ULONG EngIx)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('E', "vdec: the engine reset work item could not be allocated: a job timeout cannot reset the video unit "
         "until the device restarts (the same reason is only counted after this)");
}

VOID
vidLogEngRstWorkFail (PGPU_DEVICE Dev, ULONG EngIx)
{
  GpuLog('E', "vdec: engine %lu (node %u): the engine reset work item could not be allocated: a job timeout "
         "cannot reset that engine until the device restarts (the same reason is only counted after this)",
         EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
}

static VOID
vidLogVdec0RstWorkKept (PGPU_DEVICE Dev, ULONG EngIx, PVOID Work)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "vdec: the engine reset work item is still queued %lu ms after the stop request: it is kept (%p) and "
         "reused by the next power on", (ULONG)RKG_VID_RST_WAIT_ROUNDS, Work);
}

VOID
vidLogEngRstWorkKept (PGPU_DEVICE Dev, ULONG EngIx, PVOID Work)
{
  GpuLog('W', "vdec: engine %lu (node %u): the engine reset work item is still queued %lu ms after the stop "
         "request: it is kept (%p) and reused by the next power on", EngIx,
         (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx), (ULONG)RKG_VID_RST_WAIT_ROUNDS, Work);
}

static const VID_ENG_LOG vidLogVdec0 = {
  .ShadWord = "dir ", .Start = vidLogVdec0Start, .SwFail = vidLogVdec0SwFail, .Switched = vidLogVdec0Switched,
  .Fail = vidLogVdec0Fail, .PfHit = vidLogVdec0PfHit, .PfNoJob = vidLogVdec0PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogVdec0PfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVdec0QueueReady, .RstFlag = vidLogVdec0RstFlag, .RstWorkFail = vidLogVdec0RstWorkFail,
  .RstWorkKept = vidLogVdec0RstWorkKept,
};

// vdec0（引擎 0，节点 1）的描述。其余十三个引擎的描述对象在各自的单元文件里（RkgVidEngDesc<名>，
//   video_eng.h 声明），字段的含义见 video_eng.h 的 RKG_VID_ENG_DESC
static const RKG_VID_ENG_DESC vidEngDescVdec0 = {
  .Unit = RKG_VID_SUB_UNIT_VDPU381, .PwrUnit = RKG_VID_UNIT_VDEC0, .Window = vidEngVdec0Window,
  .Job = &RkgVidJobVdec0, .SwitchDir = vidEngVdec0Switch, .UnitReset = vidEngVdec0UnitReset,
  .MaskOn = RkgVidIrqMaskOn, .MmuSnap = vidMmuSnap, .RstLine = "vdec: engine reset", .RstWhyName = RkgVidRstWhyName,
  .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
  .FailBreaks = TRUE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqIsrCount), .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqMmuCount),
  .MmuGroups = 2u,
  .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk, .LogWho = "vdec:", .FaultDecode = vidEngVdec0Fault,
  .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
  .PfWaitEnd = FALSE, .NoWindow = NULL,
  .DecErrSnap = vidDecErrSnap, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut, .PfStatus = vidEngVdec0PfStatus,
  .PfDirRead = vidPfDirV2,
  .Log = &vidLogVdec0, .Sys = &RkgVidEngSysVdec0, .NodeEarly = RKG_VID_NODE_DECODE,
  .Rcb = &RkgVidRcbWinVdec0,
};

// 引擎描述指针表：下标即 GPU_VIDEO 的 Eng 下标（RKG_VID_ENGINE_VDEC0 / _AV1 / _VENC0 / _VDEC1 / _VENC1 / _VDPU121 /
//   _JPEGD / _JPEGE0～3 / _RGA3_0、_1），十四个引擎都有描述。编码核 0、VEPU121 四核与 RGA3 两核的窗口
//   在"本核在运行"为假时返回 NULL，启动作业的第一道判定因此不写任何寄存器；节点序由设备的节点表按引擎号换算
//   （vidJobNodeOf），编码节点的节点序随在运行的单元改变（1、2 或 3）。复位各行的行首逐字沿用：探针按
//   "vdec: engine reset ("、"engine 1 (node 2): engine reset ("、"video: venc engine reset ("、"engine 3 (node 1): "
//   "engine reset (" 找行；编码核 1 的行首是 "video: venc1 engine reset ("；VEPU121 四核的行首是
//   "video: jpe<n> engine reset ("；RGA3 两核的行首是 "video: rga<n> engine reset ("。
//   PfMasked：vdec0、vdec1、编码核 0、编码核 1、VEPU121 四核与 RGA3 两核的 ISR 在页错误时把该组的 INT_MASK 写 0
//   （video_hw.c、video_vdec1_hw.c、video_venc_hw.c、video_jpege_hw.c、video_rga3_hw.c 的 RkgVidMmuIsrGroup）；AV1
//   的 VSI 由 ISR 读清，不屏蔽。描述对象在各单元文件（vdec0 的在本文件），这里只按引擎号排指针
static const RKG_VID_ENG_DESC *const vidEngDesc[RKG_VID_ENGINE_COUNT] = {
  [RKG_VID_ENGINE_VDEC0] = &vidEngDescVdec0,
  [RKG_VID_ENGINE_AV1] = &RkgVidEngDescAv1,
  [RKG_VID_ENGINE_VENC0] = &RkgVidEngDescVenc0,
  [RKG_VID_ENGINE_VDEC1] = &RkgVidEngDescVdec1,
  [RKG_VID_ENGINE_VENC1] = &RkgVidEngDescVenc1,
  [RKG_VID_ENGINE_VDPU121] = &RkgVidEngDescV121,
  [RKG_VID_ENGINE_JPEGD] = &RkgVidEngDescJpgd,
  [RKG_VID_ENGINE_JPEGE0] = &RkgVidEngDescJpege0,
  [RKG_VID_ENGINE_JPEGE1] = &RkgVidEngDescJpege1,
  [RKG_VID_ENGINE_JPEGE2] = &RkgVidEngDescJpege2,
  [RKG_VID_ENGINE_JPEGE3] = &RkgVidEngDescJpege3,
  [RKG_VID_ENGINE_RGA3_0] = &RkgVidEngDescRga3_0,
  [RKG_VID_ENGINE_RGA3_1] = &RkgVidEngDescRga3_1,
  [RKG_VID_ENGINE_IEP2] = &RkgVidEngDescIep2,
};
C_ASSERT(RTL_NUMBER_OF(vidEngDesc) == RKG_VID_ENGINE_COUNT);

// 某个引擎的描述（下标越界时返回 NULL；十四个引擎都有描述，表是 const）
const RKG_VID_ENG_DESC *
vidEngDescOf (uint32_t EngIx)
{
  if (EngIx >= RKG_VID_ENGINE_COUNT) {
    return NULL;
  }
  return vidEngDesc[EngIx];
}

// 引擎号 → 电源单元号（video.h；运行时电源按单元的链上下电）。序号取自引擎描述的 PwrUnit：越界的引擎号与没有描述的
//   引擎返回 RKG_VID_UNIT_COUNT（调用者按"没有单元"跳过）
ULONG
RkgVidUnitOfEngine (ULONG EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);

  return (D != NULL) ? D->PwrUnit : (ULONG)RKG_VID_UNIT_COUNT;
}

// 某个引擎这一次用的作业描述：有第二份（JobNoClr）且本引擎单元的 ClrCache 为 0 时用它，否则用 Job。选择只在上电链读
//   开关时定下（存进单元状态），作业期间不变；除 VDPU121 外都没有第二份，行为与只有 Job 时逐笔相同
static const RKG_VID_JOB_DESC *
vidEngJobOf (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D)
{
  if (D == NULL) {
    return NULL;
  }
  if ((D->JobNoClr != NULL) && (Dev->Vid->Unit[D->PwrUnit].ClrCache == 0ul)) {
    return D->JobNoClr;
  }
  return D->Job;
}

// 引擎号 → 节点序：查设备的节点表（video_calc.h 的 RkgVidJobNodeOfEngine）。表还没发布时回引擎描述的 NodeEarly——
//   首次 StartDevice 的上电链（RkgVidRstInit）与它的失败路径在节点表发布之前就写复位与清队列的行，不回退会把 vdec0 与
//   AV1 的那些行写成 (node 0)。表有了而引擎不在表里、以及引擎号越界时回节点 0（3D）：上报与日志用得到这个值，这一种
//   不该有在飞的作业
uint32_t
vidJobNodeOf (PGPU_DEVICE Dev, uint32_t EngIx)
{
  const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
  const RKG_VID_ENG_DESC   *D;

  if (T == NULL) {
    D = vidEngDescOf(EngIx);
    return (D != NULL) ? D->NodeEarly : RKG_VID_NODE_3D;
  }
  return RkgVidJobNodeOfEngine(T, EngIx);
}

// 引擎号 → 提交私有数据必须写的单元号：查设备的节点表；引擎没有节点时返回 0（没有单元）
static uint32_t
vidJobUnitOf (PGPU_DEVICE Dev, uint32_t EngIx)
{
  return RkgVidJobUnitOfEngine(RkgVidNodeTableGet(Dev), EngIx);
}

// 某个引擎的"在运行"标志：本引擎单元的 Running（与 ISR 的门控同一个标志）。越界的引擎号返回 FALSE
BOOLEAN
vidEngRunning (PGPU_DEVICE Dev, uint32_t EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  return (D != NULL) ? Dev->Vid->Unit[D->PwrUnit].Running : FALSE;
}

// ddi.c 用的三项（video.h 的说明）：按引擎号取"在运行"、系统接口日志的写法与有没有结果环，ddi.c 因此不按单元号分支
BOOLEAN
RkgVidEngRunning (PGPU_DEVICE Dev, ULONG EngIx)
{
  return (vidEngRunning(Dev, (uint32_t)EngIx) != FALSE) ? TRUE : FALSE;
}

const RKG_VID_ENG_SYS *
RkgVidEngSys (ULONG EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);

  return (D != NULL) ? D->Sys : NULL;
}

BOOLEAN
RkgVidEngHasResultRing (ULONG EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);

  return (D != NULL && D->ResultPut != NULL) ? TRUE : FALSE;
}

// 某个引擎的单元是否已标为失效（本引擎单元的 State）
BOOLEAN
vidEngBroken (PGPU_DEVICE Dev, uint32_t EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  if (D == NULL) {
    return FALSE;
  }
  return (Dev->Vid->Unit[D->PwrUnit].State == RKG_VID_ST_BROKEN) ? TRUE : FALSE;
}

// 把引擎的单元标为失效：本次加载期间不再为它上电。描述带 Quiesce 的单元（编码核 0）先停住中断、清"在运行"
VOID
vidEngMarkBroken (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D)
{
  if (D->Quiesce != NULL) {
    D->Quiesce(Dev);
  }
  RkgVidUnitBroken(Dev, D->PwrUnit);
}

// 队列与它的锁的初始化。第一处调用是 ddi.c 的 RkgCreateVideoContext（PASSIVE；这个设备上还没有视频上下文，
//   因此也不可能有提交）。每个引擎各建一把锁、一个链表头，各自发布 VidJobReady：另一处（提交或抢占入口的防御
//   调用）看到 Ready 非 0 时，锁与链表头一定已经可用。下电与进程销毁的清队列只把 VidJobBusy / VidJobBlocked /
//   VidPreemptAsk 归 0，不动 Ready——下一次上电沿用同一个队列，不需要重新初始化。
//   两引擎节点的上报表锁（McNode[节点序]）在同一处初始化，同一套发布法：它们在第一个视频上下文建立时就绪，
//   早于一切提交、完成与抢占
VOID
RkgVidJobInit (PGPU_DEVICE Dev)
{
  ULONG EngIx;
  ULONG Node;
  ULONG Spin;

  RkgVidEncResInit(Dev);                         /* 编码作业的结果环：与队列同一步初始化（只第一次做） */
  for (EngIx = 0ul; EngIx < (ULONG)RKG_VID_ENGINE_COUNT; EngIx++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];

    E->VidRstDev = Dev;                            /* 超时的 DPC 与复位工作项的上下文是本结构（见 RkgVidRstInit） */
    if (E->VidJobReady != 0) {
      continue;
    }
    if (InterlockedCompareExchange(&E->VidJobInit, 1, 0) == 0) {
      KeInitializeSpinLock(&E->VidJobLock);
      InitializeListHead(&E->VidJobs);
      E->VidJobBusy = 0;
      E->VidJobBlocked = 0;
      E->VidPreemptAsk = 0;
      E->VidReportHold = 0;
      E->VidQueueDepth = 0;
      E->RcbReplaced = 0;
      E->RcbReadback = 0;                           /* 读回行每个引擎只写一次（见 vidJobDpcRun） */
      vidEngDesc[EngIx]->Log->QueueReady(Dev, EngIx);   /* 行文按引擎描述；编码核 0 在编码未上电时不写 */
      InterlockedExchange(&E->VidJobReady, 1);         // 发布：初始化都已完成
      continue;
    }
    // 另一处正在初始化。实际不可达（第一处调用在建视频上下文、提交之前），仍按有限次等待处理：宁可让第一次提交
    //   慢慢过去，也不能在锁还没初始化时进 vidJobPush
    Spin = 0ul;
    while (E->VidJobReady == 0 && Spin < 100000ul) {
      KeStallExecutionProcessor(10);
      Spin++;
    }
  }
  for (Node = 0ul; Node < (ULONG)RKG_VID_NODE_COUNT_MAX; Node++) {
    RKG_VID_MC_NODE *M = &Dev->Vid->McNode[Node];

    if (M->Ready != 0) {
      continue;
    }
    if (InterlockedCompareExchange(&M->Init, 1, 0) == 0) {
      KeInitializeSpinLock(&M->Lock);
      InitializeListHead(&M->Order);
      M->Count = 0;
      InterlockedExchange(&M->PreemptFirst, (LONG)RKG_VID_MC_PREEMPT_NONE);   // 还没有应答过抢占
      InterlockedExchange(&M->PreemptLast, (LONG)RKG_VID_MC_PREEMPT_NONE);
      RkgVidMcCntInit(&M->Cnt);
      InterlockedExchange(&M->Ready, 1);             // 发布：锁与链表头都已完成
      continue;
    }
    Spin = 0ul;
    while (M->Ready == 0 && Spin < 100000ul) {
      KeStallExecutionProcessor(10);
      Spin++;
    }
  }
}

#define VID_REJ_PRIV_BIT 12u                         // 位图第 12 位记录提交私有数据长度或可读性拒绝（独立于 RKG_VID_REJ_MAGIC）
#define VID_REJ_GO_BIT   16u                         // 位图高 16 位记录拒绝启动的原因（低 12 位为 RKG_VID_REJ_*）


static ULONG vidJobClaimBit (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo);

// 拒绝启动的原因行：同一个进程同一个引擎同一个原因只写第一次，之后只计数。去重与校验拒绝共用同一张表
//   （位图的高 16 位），原因码是 RKG_VID_JOB_GO_*；Unit 是本引擎期望的单元号（1～8），与校验拒绝同一口径。
//   影子目录的写法取自引擎描述（第 2 版写 dir，VSI 写 pta）。ShadPa 单独给：没有影子目录的那一档写 0
static VOID
vidJobGoRefused (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Go, const RKG_VID_JOB *J, ULONG64 ShadPa)
{
  RKG_VID_JOB_ENG *E;
  ULONG        Unit = vidJobUnitOf(Dev, EngIx);

  if (Go >= RKG_VID_JOB_GO_TOTAL || EngIx >= RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid->Eng[EngIx];
  InterlockedIncrement(&E->VidRefused[Go]);
  if (vidJobClaimBit(J, Unit, VID_REJ_GO_BIT + Go) == 0ul) {
    return;
  }
  GpuLog('W', "vdec: job %u (pid %p, %s%llx) not started: %s; the same reason is only counted after this", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, vidEngDesc[EngIx]->Log->ShadWord, ShadPa, RkgVidJobGoName(Go, EngIx));
}

// 拒绝原因（校验拒绝与拒绝启动）的行按"每个提交进程每单元每原因"去重：一个进程第一次出现某个原因时写一行，同一进程
//   同一单元再出现同一原因只计数；另一个进程第一次出现时照写——后启动的进程也要在日志里看到自己的拒绝原因（探针
//   按本进程的 pid 判定）。进程按作业的归属键认（RkgVidRejKey：提交进程 VM 的 RKG_VM.Seq），不按进程号：同一台虚拟机
//   的来宾进程在宿主上共用 vmmem 的进程号，按进程号去重会让一个来宾吞掉另一个来宾的第一行；行里仍写进程号。
//   单元号进入键：同一个进程先有单元 1 的某个原因时，单元 2 的同一原因仍然要写自己的那一行。
//   范围不能是"每设备"：那样第二个进程起一行都看不到。标记放在这份静态小表里（GPU_VIDEO 与进程对象都不加字段），
//   表的结构、占槽与轮换的规则在 video_calc.h 的 RkgVidRejClaim。表整个驱动一份、不分适配器（拒绝行本身不带适配器
//   信息，计数 VidReject / VidRefused 仍是每引擎一份）。
static RKG_VID_REJ_TABLE VidRejTable;

// 认领"给这个进程、这个单元第一次写这个原因"：返回非 0 = 调用者写原因行；返回 0 = 同进程同单元已写过，只计数
static ULONG
vidJobClaimBit (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo)
{
  return (ULONG)RkgVidRejClaim(&VidRejTable, RkgVidRejKey(J->VmSeq, J->Pid), (uint32_t)Unit, (uint32_t)BitNo);
}

// 同一个原因位下有几种字段时按（原因位，字段名）认领：返回 RKG_VID_REJ_CLAIM_*（1 = 写原因行，2 = 写一次"表已满"
//   的行，0 = 只计数）。Field 为 NULL 时与 vidJobClaimBit 相同
static ULONG
vidJobClaimField (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo, PCSTR Field)
{
  return (ULONG)RkgVidRejClaimField(&VidRejTable, RkgVidRejKey(J->VmSeq, J->Pid), (uint32_t)Unit, (uint32_t)BitNo,
                                    Field);
}

// 字段表已满时的一行（每个进程每个单元只写一次）：写出这一次的原因、字段与取值，说明此后新的字段只计数
static VOID
vidJobRejFullLog (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo, PCSTR Field, ULONG Value)
{
  GpuLog('W', "vdec: submit %u refused: pid %p ctx %p reason bit %u field %s, value 0x%x; the reason table of this "
         "process on unit %u is full (%u fields), new fields are only counted after this", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Ctx, BitNo, Field, Value, Unit, (ULONG)RKG_VID_REJ_FIELD_COUNT);
}

// 校验拒绝的一行（原文照 docs\video\engine\validation\reference.md）。同一原因每个进程每个单元只写第一次，
//   之后只计数；同一个原因码下有几种字段（RkgVidValidRejField 不为 NULL）时，每种字段名第一次各写一行。
//   ResvStart / ResvSize 是本进程的预留区（只有"地址落在预留区"那一行用得到）。
//   原因码 3、4、6 的句子里随单元变化的部分（收哪些格式、条目上限、范围）取自本引擎单元的校验描述
//   （video_wtab.h 的 RkgVidValidUnitOf），不按单元号分支。
//   Unit 是引擎期望的单元号（RkgVidJobUnitOfEngine），不是被拒的取值：原因码 2 的取值是头里的单元号。
static VOID
vidJobReject (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, uint32_t Code, const RKG_VID_VALID_RES *Res,
              ULONG64 ResvStart, ULONG64 ResvSize)
{
  RKG_VID_JOB_ENG *E;
  const RKG_VID_VALID_UNIT *U;
  ULONG        Unit;
  PCSTR        Field;
  ULONG        Claim;

  if (Code >= RKG_VID_REJ_TOTAL || EngIx >= RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid->Eng[EngIx];
  Unit = vidJobUnitOf(Dev, EngIx);
  U = RkgVidValidUnitOf((uint32_t)Unit);
  InterlockedIncrement(&E->VidReject[Code]);
  Field = RkgVidValidRejField(Code, Res);
  Claim = vidJobClaimField(J, Unit, Code, Field);
  if (Claim == RKG_VID_REJ_CLAIM_COUNT) {
    return;                                        // 本进程本单元已经写过这一行（这个原因，这种字段）
  }
  if (Claim == RKG_VID_REJ_CLAIM_FULL) {
    vidJobRejFullLog(J, Unit, Code, Field, Res->Value);
    return;
  }
  switch (Code) {
  case RKG_VID_REJ_MAGIC:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p magic %08x != 'WKGR'", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
           J->Ctx, Res->Value);
    break;
  case RKG_VID_REJ_VERSION:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p version %u != 1", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
           J->Ctx, Res->Value);
    break;
  case RKG_VID_REJ_UNIT:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p unit %u != %u (%s)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
           J->Ctx, Res->Value, Unit, RkgVidJobUnitName(Unit));
    break;
  case RKG_VID_REJ_FORMAT:
    if (Res->Field == NULL) {                      // 头里的格式号不是本单元收的
      // "format %u %s" 一段是探针查找的原文，不改；字段名与十六进制的取值接在其后
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p format %u %s; field %s, value 0x%x", J->FenceId,
             (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Value, (U != NULL) ? U->FormatText : "?", Field, Res->Value);
    } else {
      // 按单元的整表核对拒绝（单元 4 的 0x0D4 与格式号不符或缺这一条）：写条目、寄存器、字段名与取值。缺条目时
      //   Entry 是 RKG_VID_VALID_NO_ENTRY，按有符号写成 -1
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %d reg 0x%x %s, value 0x%x", J->FenceId,
             (PVOID)(ULONG_PTR)J->Pid, J->Ctx, (int)Res->Entry, Res->Reg, Res->Field, Res->Value);
    }
    break;
  case RKG_VID_REJ_COUNT:
    if (Res->Value == 0u) {                        // 命令缓冲非 0、写表为空：单元会按上一个作业留下的寄存器执行
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p count 0: the write table is empty but the command buffer "
             "is not", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Ctx);
    } else {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p count %u > %u", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
             J->Ctx, Res->Value, (U != NULL) ? U->MaxEntries : 0u);
    }
    break;
  case RKG_VID_REJ_ALIGN:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x not 4-byte aligned, value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value);
    break;
  case RKG_VID_REJ_RANGE:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x %s, value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, (U != NULL) ? U->RangeText : "?", Res->Value);
    break;
  case RKG_VID_REJ_KERNEL:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x is kernel-owned (%s), value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, RkgVidValidKnownName(Res->Kind), Res->Value);
    break;
  case RKG_VID_REJ_DUP:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p reg 0x%x at entry %u and %u, value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Reg, Res->Entry, Res->Entry2, Res->Value);
    break;
  case RKG_VID_REJ_FLAGS:
    if (Res->Entry == RKG_VID_VALID_NO_ENTRY) {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p header flags 0x%x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
             J->Ctx, Res->Value);
    } else {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u flags 0x%x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
             J->Ctx, Res->Entry, Res->Value);
    }
    break;
  case RKG_VID_REJ_IOVA_HI:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x iova 0x%x >= 0xFFE00000", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value);
    break;
  case RKG_VID_REJ_IOVA_MAP:
    /* 地址在影子里没有映射：这一笔不执行、按失败上报（用户态拿到 hwfail，不会等到超时）。行里写出条目、寄存器、地址与
       本引擎影子表的名字，便于与"影子同步把它裁掉了"或"复制页表项之后还没回填"对上 */
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x iova 0x%x has no mapping in the process's %s "
           "page table (the unit can only reach what that 4 GiB directory covers); the job fails instead of reading "
           "unmapped memory", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value,
           vidEngDesc[EngIx]->Log->ShadWord);
    break;
  default:                                         // RKG_VID_REJ_IOVA_RESV
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x iova 0x%x in reservation [0x%llx, 0x%llx)",
           J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value, ResvStart,
           ResvStart + ResvSize);
    break;
  }
}

// 上报一个作业的完成并释放它。Verdict 只进日志与结果环。
//   完成行按 RKG_VID_JOB_LOG_FIRST 限次；失败与拒绝的行走别的分支，那里不受限。本引擎上一个完成的作业不是正常完成
//   时，紧接着的这一个完成行也不受限（RkgVidJobDoneLogs）：它是故障之后下一个作业有没有照常执行的读数。
//   Err 是 DPC 判定之后读到的解码核出错状态字（引擎描述的 DecErrSnap），非 NULL 时接在完成行末尾：七个原值与拆出的字段
//   （整帧出错、码流解析出错、解析出错状态、colmv 出错参考、出错宏块的列与行、解过的片数、出错宏块数）。
//   超时、拒绝、清队列等不经 DPC 判定的路径给 NULL
//   超时计时器按引擎各一份：完成只撤销本引擎的那一个，另一个引擎正在跑的作业照样按它自己的软件预算收尾。完成上报按
//   引擎的节点序，单调性各节点各自一份（report.c 的每节点上报器 RkgReportCompleted）。
//   描述有 ResultPut 时（编码核 0 与编码核 1、VEPU121 四核与 IEP2）先写该上下文的结果环再上报：Read 为真时读状态段（DPC、
//   或复位之前的同步路径），为假时不读（不执行的作业、启动失败）；IsrStatus 是 DPC 取走的 ISR 读数，没有时传 NULL
//   上报段按作业是否登记过节点上报表分流（两引擎节点 vidJobFinishMc：标结果、按序上报与暂存；单引擎节点直接上报）。
//   调用者必须在摘下 J 的那一段 VidJobLock 内把本引擎的 VidReportHold 加一：本函数上报之后减一，再判抢占应答
VOID
vidJobFinish (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t Verdict, const RKG_VID_DEC_ERR *Err,
              uint32_t Read, const uint32_t *IsrStatus)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  ULONG64      Now = GpuNowUs();
  ULONG64      Us = ((J->T0 != 0ull) && (Now > J->T0)) ? (Now - J->T0) : 0ull;
  LONG         Nth = InterlockedIncrement(&E->VidJobDone);
  uint32_t     Master = EngIx;
  LONG         Prev;
  CHAR         Dec[256];

  /* 上一个完成的判定按节点记（两引擎节点记在主引擎上）：失败作业的下一个作业可以分派到同一节点的另一个引擎 */
  (VOID)vidMcEnginesOf(Dev, vidJobNodeOf(Dev, EngIx), EngIx, &Master, NULL);
  Prev = InterlockedExchange(&Dev->Vid->Eng[Master].VidPrevVerdict, (LONG)Verdict);
  vidRstDisarm(Dev, EngIx);                        /* 作业结束：本引擎这一次的超时不再有意义（每个引擎一份计时器） */
  if (D->ResultPut != NULL) {
    /* 结果环：先写环、再上报。J 出队之后归本函数独占，Ctx 与用户序号此刻还能取 */
    D->ResultPut(Dev, J, Verdict, Read, IsrStatus);
  }
  if (RkgVidJobDoneLogs((uint32_t)Nth, RKG_VID_JOB_LOG_FIRST, (uint32_t)Prev) != 0u) {
    Dec[0] = '\0';
    if (Err != NULL) {
      (VOID)RtlStringCbPrintfA(Dec, sizeof(Dec), "; decoder 0x384-0x39C = %08x %08x %08x %08x %08x %08x %08x "
                               "(frame error %u, stream error %u, stream status 0x%07x, colmv ref %u, error mb x %u "
                               "y %u, slices %u, error mbs %u)", Err->Raw[0], Err->Raw[1], Err->Raw[2], Err->Raw[3],
                               Err->Raw[4], Err->Raw[5], Err->Raw[6], Err->FrameError, Err->StrmdDetect,
                               Err->StrmdStatus, Err->ColmvRefIdx, Err->ErrMbX, Err->ErrMbY, Err->SliceCount,
                               Err->ErrMbCount);
    }
    GpuLog('I', "vdec: job %u done (%s): pid %p, %u entry(ies), %llu us%s%s", J->FenceId, RkgVidJobVerdictName(Verdict),
           (PVOID)(ULONG_PTR)J->Pid, J->Count, Us, ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) ? ", not executed" : "",
           Dec);
  }
  if (J->McReg != 0u) {
    vidJobFinishMc(Dev, EngIx, J, Verdict);        /* 两引擎节点：登记过，上报走节点的上报表 */
  } else {
    (VOID)RkgReportCompleted(Dev, vidJobNodeOf(Dev, EngIx), J->FenceId);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
  }
  /* 出队待报计数减一（每个调用者在摘下作业的那一段 VidJobLock 内加过一）：此后才判抢占应答，应答之前出队的作业
     因此都已报出完成 */
  InterlockedDecrement(&E->VidReportHold);
  (VOID)vidJobAnswerPreempt(Dev, EngIx);
}

// 失败作业的写表补写（docs\video\engine\jobs\reference.md）：作业开始不逐笔写日志，失败之后从作业里的写表副本
//   按启动时的次序把第二段的全部笔补写一次，供判读失败帧时核对写进单元的每一个寄存器。一行 I 写原因与规模，其后每行
//   8 笔（行文由 video_calc.h 的 RkgVidJobDumpLine 生成）。Why 是原因：判定名（fail、timeout、page fault）或启动失败的
//   说明。调用者必须独占 J（已经出队，或在清队列摘下的链表里）：J 随后由调用者上报并释放。≤ DISPATCH（DPC 里也调用），
//   不落盘，只叫醒落盘线程。前若干个作业补写（限次是作业描述的 DumpFirst，判定是 RkgVidJobDumpFull），之后只计数；不执行的
//   作业没有写过寄存器，不补写。
//   本函数的行不含 " done ("、" failed ("、" start: pid " 与 " timed out"：探针按这几段找完成行、失败行与开始行
VOID
vidJobDump (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, PCSTR Why)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  CHAR         Buf[RKG_VID_JOB_DUMP_LINE_MAX];
  uint32_t     Lines;
  uint32_t     L;
  uint32_t     Steps;
  LONG         Nth;

  if ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) {
    return;
  }
  Nth = InterlockedIncrement(&E->VidJobDumped);
  if (RkgVidJobDumpFull(Job, (uint32_t)Nth) == 0u) {
    return;
  }
  Lines = RkgVidJobDumpLines(Job, J->Count);
  Steps = RkgVidJobSteps(Job, J->Count);
  if (D->ShadFmt == RKG_VID_HELD_FMT_VSI) {
    /* VSI（AV1）：ShadPa 是 VSI 的 PTA 页物理地址，没有 DTE_ADDR，也没有第 2 版的目录项可解 */
    GpuLog('I', "vdec: job %u write table replay (%s): pid %p, %u entry(ies), %u step(s) in %u line(s), pta 0x%08x; "
           "the steps below are in the order they are written (n=%ld)", J->FenceId, Why,
           (PVOID)(ULONG_PTR)J->Pid, J->Count, Steps, Lines, (uint32_t)J->ShadPa, Nth);
  } else {
    /* 第 2 版（vdec0、编码核 0）：dir 是每进程那一份影子目录，dte 是写进两组 DTE_ADDR 的值 */
    GpuLog('I', "vdec: job %u write table replay (%s): pid %p, %u entry(ies), %u step(s) in %u line(s), dir %llx "
           "(dte 0x%08x); the steps below are in the order they are written (n=%ld)", J->FenceId, Why,
           (PVOID)(ULONG_PTR)J->Pid, J->Count, Steps, Lines, J->ShadPa,
           RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Nth);
  }
  for (L = 0u; L < Lines; L++) {
    uint32_t N = RkgVidJobDumpLine(Job, L, J->Priv->Entry, J->Count, Buf, (uint32_t)sizeof(Buf));

    if (N == 0u) {
      break;
    }
    GpuLog('D', "vdec: job %u %s", J->FenceId, Buf);
  }
  /* 行缓冲地址被换过的作业：补写的笔仍是用户态的原值，这里另写一行给出替换的笔数与窗口，便于还原实际写进寄存器的值 */
  if (((J->Flags & RKG_VID_JOB_F_RCB) != 0u) && (D->Rcb != NULL)) {
    GpuLog('I', "vdec: job %u: %u of its %u step(s) were written with %s SRAM row buffer addresses (window iova %llx, "
           "pa %llx, %llu bytes; %ld step(s) replaced on this engine since the start device)", J->FenceId,
           J->RcbSteps, Steps, D->Rcb->Name, D->Rcb->Iova, D->Rcb->Pa, D->Rcb->Size,
           (LONG)InterlockedCompareExchange(&E->RcbReplaced, 0, 0));
  }
  (VOID)GpuLogPersistAsync();
}

// reg032 的归属：只有 VDPU381 的两个解码核（vdec0 与 vdec1，单元 1、2）把公共段的最后一格当硬件超时阈值。其余单元
//   在同一偏移处不是这个意思（AV1 的超时在 swreg318/319 的周期字段、编码核在 0x028 一侧），因此钳制与补写都不进它们
BOOLEAN
vidJobTmoEng (const RKG_VID_ENG_DESC *D)
{
  return ((D != NULL) && (D->Unit == RKG_VID_SUB_UNIT_VDPU381)) ? TRUE : FALSE;
}

// 本作业实际要写进 reg032 的值。调用方给的取值低于驱动的每作业预算时改用下限：写表里写了
//   RKG_VID_JOB_REG_TIMEOUT 时按它的值钳（RkgVidJobTmoClamp，高于下限照用），没写时用下限补写一格——不补写的话这一格
//   会留着上一个作业的值，那可能正是被钳掉的小阈值（单元不复位、写表也不逐格覆盖）。判定与措辞是 video_calc.h 的
//   RkgVidJobTmoClamp / RkgVidJobTmoText，这里只负责取调用方的值与补写与否。
//   返回 1 = 写表里没有这一格（调用者要在屏障之前补一笔），0 = 有（逐笔写时把那一笔的值换成 *Use）
static uint32_t
vidJobTmoClampStart (const RKG_VID_ENG_DESC *D, const RKG_VID_JOB *J, uint32_t *Caller, uint32_t *Use)
{
  uint32_t Have = 0u;

  *Caller = RKG_VID_JOB_TMO_NO_THRESHOLD;
  *Use = *Caller;
  if (vidJobTmoEng(D) == FALSE) {
    return 0u;                                     /* 不是解码核：不判、不补写 */
  }
  if ((J->Priv != NULL) && (J->Count != 0u)) {
    Have = RkgVidWtabValue(J->Priv->Entry, (uint32_t)J->Count, RKG_VID_JOB_REG_TIMEOUT, Caller);
  }
  (VOID)RkgVidJobTmoClamp(*Caller, Have, Use);
  return (Have == 0u) ? 1u : 0u;
}

// 启动队首。前提由 RkgVidJobStartCheck 判过：本引擎在运行、没有标为失效、没有等复位的原因、有作业、进程有影子目录。
//   先切换本引擎的页目录（引擎描述的 SwitchDir：vdec0 与编码核 0 是 RkgVidMmuSwitchRunBank 的两份组基址，AV1 是
//   vidEngAv1Switch）。失败时一笔单元寄存器都不写、不布置定时器，返回 FALSE，由调用者按失败完成：读回不一致时单元仍
//   指着别的目录，写启动位就是让它按别人的映射访存。原因行前 RKG_VID_SW_LOG_FIRST 次写整行。
//   窗口缺失时（描述的 Window 返回 NULL）不走切换、一笔寄存器都不写：描述有 NoWindow 时由它写原因行并把出参 Why 置非 0，
//   调用者因此不再补写"page directory switch, no step was written"——那不是切换页目录的失败；其余情形 Why 保持 0，由
//   调用者补写写表。原因行的限次与切换失败共用 VidSwFail（两者都是"启动位没有写出去"）。
//   切换成功之后按本引擎的作业描述逐笔写（RkgVidJobStep：vdec0 是固定的 8 笔、用户条目、屏障、启动位；AV1 是
//   swreg1 ← 0、69 笔地址高半 ← 0、用户条目、屏障、启动位；编码核 0 是固定的 8 笔含一笔 5 µs 延时、用户条目、屏障、
//   启动位），返回 TRUE。
//   日志：前 RKG_VID_JOB_LOG_FIRST 次启动写"作业开始"与"切换页目录完成"两行，之后不写；行文按引擎取自描述的 Log。
//   不逐笔写、不同步落盘（只叫醒落盘线程）。这段代码在锁外运行，但持着"正在启动"的计数（VidJobStartRef），清队列要等
//   它归 0 才能释放作业：逐笔写行并同步落盘时每笔约 3 ms，一次 174 笔的启动要 550 ms，整个这段时间里清队列都得等。
//   逐笔的写入只在作业失败时从写表补写一次（vidJobDump）。不写日志时一次启动在数十微秒内写完，最坏是切换页目录的
//   轮询超时（vdec0 与编码核 0 两组合计 180 ms，AV1 一次读回 10 ms）。
//   启动时刻 T0 取在启动位那一笔之前：完成行的微秒数与软件预算都从启动位起算，不含切换页目录的时间。T0 必须在写
//   启动位之前写进作业：启动位写出去之后作业可能在别的处理器上完成并被释放，之后不再读写 J，布置计时器用局部的 T0
static BOOLEAN
vidJobStart (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t *Why)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  RKG_VID_JOB_STEP       St;
  RKG_VID_MMU_SW_RUN     Sw;
  volatile UCHAR        *Win;
  uint32_t               Dte = 0u;
  uint32_t               N;
  uint32_t               I;
  uint32_t               Rep = 0u;
  uint32_t               TmoCaller = RKG_VID_JOB_TMO_NO_THRESHOLD;   /* 调用方写表里 reg032 的原值 */
  uint32_t               TmoUse = RKG_VID_JOB_TMO_NO_THRESHOLD;      /* 实际写进窗口的值（下限钳过） */
  ULONG64                T0 = 0ull;
  LONG                   Nth = InterlockedIncrement(&E->VidJobStart);
  BOOLEAN                Detail = (Nth <= (LONG)RKG_VID_JOB_LOG_FIRST);
  BOOLEAN                Rcb = (((J->Flags & RKG_VID_JOB_F_RCB) != 0u) && (D->Rcb != NULL)) ? TRUE : FALSE;
  BOOLEAN                TmoClamp = vidJobTmoEng(D);                 /* TRUE = 本引擎有 reg032 这一格的钳制 */
  BOOLEAN                TmoSynth = FALSE;                           /* TRUE = 写表里没有 reg032，屏障之前补一笔 */

  Win = D->Window(Dev);
  if (Win == NULL) {
    if (D->NoWindow != NULL) {
      *Why = D->NoWindow(Dev, J, InterlockedIncrement(&E->VidSwFail));
    }
    return FALSE;
  }
  N = RkgVidJobSteps(Job, J->Count);
  /* reg032 的下限钳制：调用方给的阈值短于驱动的每作业预算时改用下限，写表里没有这一格时补写下限。
     逐笔写的那一笔与屏障之前的补笔都写 TmoUse；行里的两个数各自独立（调用方给的值 / 实际用的值） */
  if (TmoClamp != FALSE) {
    TmoSynth = (vidJobTmoClampStart(D, J, &TmoCaller, &TmoUse) != 0u) ? TRUE : FALSE;
  }
  if (Detail) {
    D->Log->Start(Dev, J, N);
    if (TmoClamp != FALSE) {
      CHAR Txt[RKG_VID_JOB_TMO_TXT_MAX];

      (VOID)RkgVidJobTmoText(TmoCaller, (TmoSynth != FALSE) ? 0u : 1u, TmoUse, Txt, (uint32_t)sizeof(Txt));
      GpuLog('I', "vdec: engine %lu (node %u): job %u reg032 (the core's own hardware timeout threshold) %s",
             (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), J->FenceId, Txt);
    }
    (VOID)GpuLogPersistAsync();                    /* 叫醒落盘线程，不等文件：同步落盘一次约 3 ms */
  }
  RtlZeroMemory(&Sw, sizeof(Sw));
  if (D->SwitchDir(Dev, J->ShadPa, &Dte, &Sw) == 0u) {
    LONG Fails = InterlockedIncrement(&E->VidSwFail);

    if (Fails <= RKG_VID_SW_LOG_FIRST) {
      D->Log->SwFail(Dev, J, Dte, &Sw, Fails);
      (VOID)GpuLogPersistAsync();
    }
    return FALSE;
  }
  if (Detail) {
    D->Log->Switched(Dev, J, Dte, &Sw);
  }
  for (I = 0u; I < N; I++) {
    if (RkgVidJobStep(Job, I, J->Priv->Entry, J->Count, &St) == 0u) {
      break;
    }
    if (St.Kind == RKG_VID_JOB_ST_BARRIER) {
      /* 写表里没有 reg032（单元 1、2 的公共段最后一格）时在这里补一笔：不补的话这一格留着上一个作业的值，那可能正是
         被钳掉的小阈值。补在屏障之前，与调用方自己那一笔同处启动位之前 */
      if (TmoSynth != FALSE) {
        vidJobWr(Dev, Win, Job->UserBase + RKG_VID_JOB_REG_TIMEOUT, TmoUse);
      }
      KeMemoryBarrier();
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_DELAY) {
      KeStallExecutionProcessor(St.Val);           /* 编码核 0：两笔 0x014 之间的 5 µs */
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_SKIP) {
      continue;                                    /* 启动寄存器的用户条目：值已并进最后的启动笔，这里写会提前启动 */
    }
    /* SRAM 行缓冲：只改这一笔的写值（本核窗口 IOVA + 固定表里这一类的块内偏移），笔数、笔序与偏移都不变。
       放不下的类、INTER_ROW、不带地址标志的条目与没有条目的寄存器都不替换 */
    if ((Rcb != FALSE) && (RkgVidRcbStep(Job, D->Rcb, I, J->Priv->Entry, J->Count, &St) != 0u)) {
      Rep++;
    }
    /* 调用方写的 reg032 这一笔换成钳过的值（RkgVidJobTmoStepVal）：与补写那一笔同一格，值取 TmoUse */
    St.Val = RkgVidJobTmoStepVal(&St, Job->UserBase, ((TmoClamp != FALSE) && (TmoSynth == FALSE)) ? 1u : 0u, TmoUse);
    if (I + 1u == N) {
      /* 最后一笔是启动位（步骤生成函数保证）：启动时刻取在它之前，并在写出去之前记进作业 */
      T0 = GpuNowUs();
      J->T0 = T0;
    }
    vidJobWr(Dev, Win, St.Off, St.Val);
  }
  if (T0 == 0ull) {
    /* 启动位没有写出去（逐笔生成提前结束）：作业不会完成，J 仍可访问。仍记一个启动时刻，软件预算到点之后由超时复位
       收尾 */
    T0 = GpuNowUs();
    J->T0 = T0;
  }
  /* 替换的笔数记进作业（补写行与读回行用它）并累加进本引擎的计数。一笔都没有替换时不写行：写表里没有行缓冲条目是
     合法的，AV1 与编码核的作业带标志但本单元没有 SRAM */
  J->RcbSteps = Rep;
  if (Rep != 0u) {
    InterlockedAdd(&E->RcbReplaced, (LONG)Rep);
  }
  /* 从启动位起算软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s，严格早于 TDR 的 2 s）。只看这个作业的启动时刻，不看 0x380
     的待处理位。每个引擎一份计时器：布置的是本引擎的那一个 */
  vidRstArm(Dev, EngIx, T0);
  return TRUE;
}

// 推队列之前看有没有等着应答的抢占请求（调用者持本引擎的 VidJobLock）：单引擎节点看本引擎的 VidPreemptAsk，两引擎
//   节点在本锁之内取节点的上报表锁看 Ask（锁的次序：引擎锁 → 上报表锁；请求在两个引擎锁都持有时写入，因此与本锁内
//   的启动互斥）。返回 TRUE = 有请求：按 RkgVidPreemptPlan 不得启动（第 1 条之外的三条都不启动）
static BOOLEAN
vidJobPreemptGateLocked (PGPU_DEVICE Dev, uint32_t EngIx)
{
  UINT             Node = vidJobNodeOf(Dev, EngIx);
  RKG_VID_MC_NODE *M;
  KIRQL            Irql;
  BOOLEAN          Ask;

  if (vidMcEnginesOf(Dev, Node, EngIx, NULL, NULL) == FALSE) {
    return (InterlockedCompareExchange(&Dev->Vid->Eng[EngIx].VidPreemptAsk, 0, 0) != 0) ? TRUE : FALSE;
  }
  M = &Dev->Vid->McNode[Node];
  if (M->Ready == 0) {
    return FALSE;
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  Ask = (M->Ask != 0) ? TRUE : FALSE;
  KeReleaseSpinLock(&M->Lock, Irql);
  return Ask;
}

// 队列往前推：先按序完成不执行的作业（空提交、拒绝），再启动第一个要执行的作业。取队首持本引擎的 VidJobLock，写
//   寄存器在锁外；一个作业启动之后本函数返回，完成时由 DPC 再推一次。本引擎"复位待处理"为真时不启动、不写拒绝行，
//   清它的每一处之后都推一次队列（复位体第 6 步、RestartFromTimeout、第二引擎提交之前的准备、运行时电源的上电）。
//   有等着应答的抢占请求时不启动、也不完成不执行
//   的作业，改为判一次应答（vidJobAnswerPreempt）：应答时队列里的作业都还没有开始，系统已把它们撤回、会以新的
//   栅栏号重新提交，再启动或再上报它们就是报出系统不认的栅栏号（蓝屏 0x119）
VOID
vidJobPump (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  for (;;) {
    RKG_VID_JOB *J;
    KIRQL        Irql;
    uint32_t     Acc;
    uint32_t     Go;
    uint32_t     Why;

    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    if (vidJobPreemptGateLocked(Dev, EngIx) != FALSE) {
      /* 有等着的抢占请求：不启动、不报不执行作业的完成（它们同样是"还没有开始"的提交），交给应答判定——能应答
         就应答并摘下全部未开始的作业，否则等在执行的作业结束或复位完成 */
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      (VOID)vidJobAnswerPreempt(Dev, EngIx);
      return;
    }
    if (IsListEmpty(&E->VidJobs)) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      /* 运行时电源（VID-PLAT-RTPM）：队列空、没有作业在执行——这是一次空闲边沿（作业完成并上报之后、或一次上电与复位
         之后队列本来就是空的）。开关为 2 时按它布置本组件的空闲计时器，为 1、0 时这一句不起作用。判定在工作项那一侧
         重做，这里只按"队列空、没有在执行"给它一个时机 */
      RkgVidRtpmIdleEdge(Dev, (ULONG)vidJobNodeOf(Dev, EngIx));
      return;
    }
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    if ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) {
      /* 不执行的作业：出队，放锁之后报完成（上报要经同步例程，不在锁里做） */
      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      InterlockedIncrement(&E->VidReportHold);
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      vidJobFinish(Dev, EngIx, J, ((J->Flags & RKG_VID_JOB_F_REJECT) != 0u) ? RKG_VID_JOB_FAIL : RKG_VID_JOB_DONE,
                   NULL, 0u, NULL);
      continue;
    }
    /* 运行时电源（VID-PLAT-RTPM）：节点在 F1（单元由运行时电源关闭）或 F1 判定之后、F0 完成之前（RtpmHold）时，
       作业留在队列里，不启动也不按失败上报——F1 不让任何作业失败。前者由提交侧排一次上电。
       两个标志都为 0 时每一项都照现有规则判，VideoRtpm 为 0 时与起点逐笔相同 */
    Acc = RkgVidRtpmAccept((Dev->Vid->Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u,
                           (uint32_t)InterlockedCompareExchange(&E->RtpmOff, 0, 0),
                           (uint32_t)InterlockedCompareExchange(&E->RtpmHold, 0, 0));
    if ((Acc == RKG_VID_RTPM_ACC_HOLD) || (Acc == RKG_VID_RTPM_ACC_OPEN)) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      return;
    }
    if (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);   /* 队首已经在执行 */
      return;
    }
    if (InterlockedCompareExchange(&E->VidResetAsk, 0, 0) != 0) {
      /* 本引擎复位待处理或正在进行：不启动。复位期间到达的作业留在队列里（RkgVidSubmitPlan 的 HOLD），复位体第 5 步清
         "复位待处理"之后由第 6 步推队列；复位失败时由复位体按失败补报。此刻启动会把寄存器写进正在复位的单元。
         不走 vidJobGoRefused、不计 VidRefused：复位期间留队等待是正常状态，而 "not started: waiting for the engine
         reset" 一行是复位异常的迹象（vdecprobe 的 empty_no_reset 与 jobs/testing.md 的错误位短复现按它判）。
         不执行的作业在上面已经按序报掉：报完成不写寄存器，复位期间照旧放行 */
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      return;
    }
    /* 五道判定：本引擎在运行、没有标为失效、没有等复位的原因、有作业、进程有影子目录。任一条不满足都不写寄存器。
       窗口有没有映射在 vidJobStart 里判：编码核 0 缺一块时按"窗口未映射"失败，不走到切换页目录 */
    /* "标为失效"单列一档：单元停在哪里不知道，一笔寄存器都不写（复位与整卡复位的失败分支都会把状态置为失效并把
       队列停下来，这里再兜一道），日志与"没有在运行"分开写。三个引擎各有自己单元的电源链状态 */
    Go = RkgVidJobStartCheck((Dev->Vid->Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u,
                             (vidEngBroken(Dev, EngIx) != FALSE) ? 1u : 0u,
                             (uint32_t)InterlockedCompareExchange(&E->VidJobBlocked, 0, 0), 1u, J->ShadPa);
    if (Go != RKG_VID_JOB_GO_OK) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      vidJobGoRefused(Dev, EngIx, Go, J, J->ShadPa);
      return;
    }
    InterlockedExchange(&E->VidJobBusy, 1);
    /* 写寄存器在锁外，而这段代码读作业里的写表副本：清队列要等这个计数归 0 才能释放作业，否则是释放后使用。
       归属键与计数在同一段锁里写：进程销毁的清队列按它判断这一次启动是不是被销毁的进程的（别的进程的不等） */
    InterlockedExchange(&E->VidJobStartPid, (LONG)J->Pid);
    InterlockedExchange64(&E->VidJobStartVmSeq, (LONG64)J->VmSeq);
    InterlockedIncrement(&E->VidJobStartRef);
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    Why = 0u;                                      /* 非 0 = vidJobStart 已写窗口缺失的原因行 */
    if (vidJobStart(Dev, EngIx, J, &Why) != FALSE) {
      InterlockedDecrement(&E->VidJobStartRef);
      vidMcCntStart(Dev, EngIx);                   /* 两引擎节点：另一引擎此刻也有作业在执行时计一次 PairStart */
      return;
    }
    /* 启动失败（窗口未映射或切换页目录失败），启动位没有写：作业按失败完成，再推下一个（下一个作业从头再试一次）。出队
       在放开启动计数之前：清队列等计数归 0 之后才摘作业，因此此刻 J 一定还是队首，摘下之后清队列看不到它。不排复位：
       启动位没有写，单元没有执行这个作业，没有要靠复位才能清掉的状态；停顿命令可以重发，下一个作业从头再切换一次。
       排复位反而会让复位体清队列，连带清掉排在后面、本可正常执行的作业 */
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    if (E->VidJobs.Flink != &J->Link) {
      /* 不应出现：保持原样交给清队列或复位，不释放 */
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      InterlockedDecrement(&E->VidJobStartRef);
      return;
    }
    RemoveEntryList(&J->Link);
    InterlockedDecrement(&E->VidQueueDepth);
    InterlockedIncrement(&E->VidReportHold);
    InterlockedExchange(&E->VidJobBusy, 0);
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    InterlockedDecrement(&E->VidJobStartRef);
    InterlockedIncrement(&E->VidJobFail);
    if (Why == 0u) {
      /* 窗口未映射时 vidJobStart 已写原因行：这里一句"没有写过任何一笔"会把它指成切换页目录的失败，因此不再补写 */
      vidJobDump(Dev, EngIx, J, "page directory switch, no step was written");
    }
    vidJobFinish(Dev, EngIx, J, RKG_VID_JOB_FAIL, NULL, 0u, NULL);
  }
}

// 入队（提交入口用）。锁只护队列指针与计数。在途作业数的最大值在同一段锁里更新：入队都在这把锁里，最大值只在这里
//   写（启动设备时的清零除外），读方（VIDEO_STATE）无锁读一个 LONG
static VOID
vidJobPush (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[EngIx];
  KIRQL        Irql;
  LONG         Depth;
  uint32_t     Max;

  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  InsertTailList(&E->VidJobs, &J->Link);
  Depth = InterlockedIncrement(&E->VidQueueDepth);
  Max = (uint32_t)InterlockedCompareExchange(&E->VidInflightMax, 0, 0);
  if (RkgVidInflightMaxNext(Max, (int32_t)Depth) != Max) {
    InterlockedExchange(&E->VidInflightMax, Depth);
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
}

VOID
RkgVidInflightReset (PGPU_DEVICE Dev)
{
  ULONG EngIx;
  ULONG Node;
  ULONG JpeCore;

  for (EngIx = 0ul; EngIx < (ULONG)RKG_VID_ENGINE_COUNT; EngIx++) {
    InterlockedExchange(&Dev->Vid->Eng[EngIx].VidInflightMax, 0);
    /* SRAM 行缓冲的读回每个引擎在每次启动设备之后仅写一次：RkgVidJobInit 仅在驱动首次建队列时执行，此处为每次
       启动设备的复位点（此刻尚无视频上下文，无并发的完成判定）。替换的笔数与 JPEG 缓冲满首次日志计数一并清零 */
    InterlockedExchange(&Dev->Vid->Eng[EngIx].RcbReplaced, 0);
    InterlockedExchange(&Dev->Vid->Eng[EngIx].RcbReadback, 0);
  }
  for (JpeCore = 0ul; JpeCore < (ULONG)RKG_VID_JPEGE_CORES; JpeCore++) {
    InterlockedExchange(&RkgVidJpeBufFullCount[JpeCore], 0);
  }
  /* 两引擎节点的诊断计数与按节点的抢占请求随之清零（启动设备时；此刻还没有视频上下文，没有并发的提交与完成，
     上报表本身为空，Count 与链表不动——节点表随这一次启动重建） */
  for (Node = 0ul; Node < (ULONG)RKG_VID_NODE_COUNT_MAX; Node++) {
    RKG_VID_MC_NODE *M = &Dev->Vid->McNode[Node];

    RkgVidMcCntInit(&M->Cnt);
    M->Ask = 0;
    M->AskFence = 0;
    InterlockedExchange(&M->DbgShown, 0);          /* 分派诊断行的限次从这一次启动重新算 */
  }
}

// 视频上下文的提交（ddi.c 的 RkgDxgkSubmitCommandVirtual 在视频上下文上调用）。PASSIVE。
//   节点序查节点表选引擎（RkgVidJobEngineOfNode）：vdec0 是引擎 0、AV1 是引擎 1、编码节点是引擎 2。两引擎节点
//   （vdec1 在运行时的节点 1）在这里按上下文分派（vidMcSubmit：RkgVidMcPick 选引擎、上下文的在途数加一、作业按
//   提交次序挂进节点的上报表），单引擎节点照原样进主引擎。
//   分页提交直接拒 → 写表副本一次拷进本引擎
//   的队列 → 校验 → 空提交（没有 DMA 且写表里没有条目）→ 没有影子目录就拒（目录按引擎描述的影子格式取）→ 入队 →
//   本引擎队列空闲时推动。私有数据只在这里读一次，之后不再访问
//   用户态缓冲；副本分配失败时返回 STATUS_INSUFFICIENT_RESOURCES。
//   副本的长度与条目上限按上下文的单元号取（RkgVidSubPrivSize / RkgVidSubMaxEntries）：解码节点 3088 字节、384 条，
//   编码节点 16408 字节（写表之后接用户序号）、2048 条。副本跟在作业结构后面一次分配，长度是本单元的那一份。写表是私有数据缓冲开头用户态
//   驱动的那一段，长度按 DmaBufferUmdPrivateDataSize 判（RkgVidSubCopySize），不按整块缓冲的 DmaBufferPrivateDataSize。
//   校验按本引擎的单元号选表（RkgVidValidSubmit 的 ExpectedUnit）：头里的单元号与它不同时按原因码 2 拒绝。
//   两引擎节点的两个引擎是同一 IP（vdec0 与 vdec1 同为 VDPU381），副本的长度、条目上限与校验的期望单元号不随
//   分派变化；其余按引擎的计数（VidSubmit、VidSubmitOk、拒绝与分配失败）按分派之后的引擎记
NTSTATUS
RkgVidSubmit (PGPU_DEVICE Dev, PRKG_CONTEXT C, const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  RKG_VID_VALID_RES       Res;
  RKG_VID_SUB_PRIV_PLAN   PrivPlan;
  RKG_VID_JOB            *J;
  PRKG_PROCESS            P;
  RKG_VID_JOB_ENG *E;
  const RKG_VID_ENG_DESC *D;
  ULONG64                 ResvStart;
  ULONG64                 ResvSize;
  ULONG                   CtxUnit;
  ULONG                   ExpectedUnit;
  ULONG                   CopySize;
  LONG                    Nth;
  uint32_t                EngIx;
  uint32_t                Eng2;
  uint32_t                Code;
  BOOLEAN                 Copied = FALSE;
  BOOLEAN                 Usable = FALSE;
  uint32_t                Plan;

  RkgVidJobInit(Dev);
  EngIx = (uint32_t)RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), C->NodeOrdinal);
  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    /* 节点的引擎号不小于引擎数：节点表里没有这个节点（防御，ddi.c 的建上下文已拒绝）。不登记完成 */
    GpuLog('W', "vdec: submit %u on video context %p: node %u has no video engine (engine %u, queues %u) -> "
           "STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C, C->NodeOrdinal, EngIx, (ULONG)RKG_VID_ENGINE_COUNT);
    return STATUS_INVALID_PARAMETER;
  }
  /* 上下文的单元号另查一次：副本长度与可选用户序号由 RkgVidSubPrivPlan 按单元号判定（解码单元接受 3088 与 3096，
     编码单元接受 16408，RGA3 与节点表未发布时接受 3088）。同一节点的引擎共用单元号，在分配之前计算 */
  CtxUnit = (ULONG)RkgVidNodeUnit(RkgVidNodeTableGet(Dev), C->NodeOrdinal);
  CopySize = (ULONG)RkgVidSubPrivPlan((uint32_t)CtxUnit, A->DmaBufferUmdPrivateDataSize, A->DmaBufferPrivateDataSize,
                                      &PrivPlan);

  J = (RKG_VID_JOB *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*J) + CopySize, RKG_POOL_TAG);
  if (J == NULL) {
    /* 分配失败发生在分派之前：计数与原因行按节点的主引擎记（副本的长度按单元号取，与分派无关） */
    if (InterlockedIncrement(&Dev->Vid->Eng[EngIx].VidAllocFail) == 1) {
      GpuLog('E', "vdec: submit %u: the %u-byte write-table copy could not be allocated -> "
             "STATUS_INSUFFICIENT_RESOURCES (the job is not queued); the same reason is only counted after this",
             A->SubmissionFenceId, CopySize);
    }
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  J->FenceId = A->SubmissionFenceId;
  J->Ctx = C;
  J->RingSeq = 0ull;
  J->UserSeq = 0ull;
  J->FaultStatus = 0u;
  J->FaultMmu = 0u;
  J->Count = 0u;
  J->IovaCount = 0u;
  J->PrivSize = CopySize;
  J->MaxEntries = (ULONG)RkgVidSubMaxEntries((uint32_t)CtxUnit);
  J->Priv = (CopySize != 0u) ? (RKG_VID_SUB_PRIV *)(J + 1) : NULL;   /* 副本紧跟在结构后面，与结构同一次分配 */
  J->ShadPa = 0ull;
  J->RootPa = 0ull;
  J->ResvStart = 0ull;
  J->ResvSize = 0ull;
  J->T0 = 0ull;
  J->Flags = 0u;
  J->RcbSteps = 0u;
  P = RkgProcessFromHandle(C->Device->hKmdProcess);
  J->Pid = (P != NULL) ? (ULONG)(ULONG_PTR)P->Pid : 0ul;
  J->VmSeq = (P != NULL && P->Vm != NULL) ? P->Vm->Seq : 0ull;   /* 归属键：清队列按它认作业（0 = 不属于任何进程） */
  J->HProcess = (P != NULL) ? P->hDxgkProcess : NULL;      /* 页错误上报的 FaultedProcessHandle：拷成值 */
  ResvStart = (P != NULL) ? (ULONG64)P->ResvStart : 0ull;
  ResvSize = (P != NULL) ? (ULONG64)P->ResvSize : 0ull;
  J->ResvStart = ResvStart;
  J->ResvSize = ResvSize;

  /* 两引擎节点的第二引擎在提交之前的准备（vidRstPrepare）：核对它的计时器与复位工作项已经建立（上电链建立，这里兜底），
     清掉一次被跳过的复位请求留下的"复位待处理"、放开下电留下的值 2 的"等复位"。单引擎节点（VideoDec1 为 0、节点表还没有发布）不准备：它不会收作业。
     第二引擎不在运行时不准备：由运行时电源关着时分派仍可选它，作业只排队，计时器与复位工作项由节点上电时它的
     上电链建立（RkgVidRstInit 同样清这两项）；没有上电的第二引擎分派选不到它 */
  if (vidMcEnginesOf(Dev, C->NodeOrdinal, EngIx, NULL, &Eng2) != FALSE) {
    vidRstPrepare(Dev, Eng2);
  }
  /* 两引擎节点在这里分派并登记：同一把上报表锁里查上下文的绑定、按 RkgVidMcPick 选引擎、上下文的在途数加一、
     作业按提交次序挂进节点的上报表（vidMcSubmit）。单引擎节点 EngIx 原样返回、不登记。之后的 E、D、ExpectedUnit
     与本引擎的计数都按选中的引擎取 */
  EngIx = vidMcSubmit(Dev, C->NodeOrdinal, EngIx, J);
  E = &Dev->Vid->Eng[EngIx];
  D = vidEngDescOf(EngIx);
  ExpectedUnit = vidJobUnitOf(Dev, EngIx);
  Nth = InterlockedIncrement(&E->VidSubmit);
  if (A->Flags.Paging) {
    /* 视频上下文从不带分页记录：单元不读 DMA 缓冲，页表更新走 3D 的分页上下文。两引擎节点已登记进上报表：
       摘出并解绑（拒绝返回 STATUS_INVALID_PARAMETER、不登记完成，上报表不留这个栅栏号），作业随之释放 */
    vidMcSubmitAbort(Dev, C->NodeOrdinal, J);
    GpuLog('W', "vdec: submit %u on video context %p: Flags.Paging=1 (a video context has no paging records) -> "
           "STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&Res, sizeof(Res));
  if ((D != NULL) && (D->ResultPut != NULL)) {
    J->RingSeq = vidResContextSeq(Dev, C, RkgVidResKindOfUnit((uint32_t)CtxUnit));
  }

  /* 写表副本与尾部可选的 8 字节用户序号在复位延迟分支之前读取：当引擎处于复位期间而本次提交经过延迟失败完成时，
     包含用户序号的提交仍会将失败判定写入结果环，避免用户态栅栏完成后按序号查询落空。 */
  if ((J->Priv != NULL) && (A->pDmaBufferPrivateData != NULL)) {
    __try {
      RtlCopyMemory(J->Priv, A->pDmaBufferPrivateData, J->PrivSize);
      Copied = TRUE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Copied = FALSE;
    }
    Usable = Copied;
    if (Copied && (PrivPlan.HasUserSeq != 0u) && (D != NULL) && (D->UserSeqOff != 0ul) &&
        (J->PrivSize >= D->UserSeqOff + (ULONG)sizeof(J->UserSeq))) {
      RtlCopyMemory(&J->UserSeq, (const UCHAR *)J->Priv + D->UserSeqOff, sizeof(J->UserSeq));
      J->Flags |= RKG_VID_JOB_F_USERSEQ;
    }
  }

  /* VID-ENG-RST：复位期间到达的提交按 RkgVidSubmitPlan 分三档。
     - 整卡复位期间（DEFER）不接受新作业：返回 STATUS_SUCCESS 并登记一次延迟完成。系统按提交栅栏号等完成通知，返回失败会判
       0x119，不入队又不登记则会让进程的等待永不结束。不推队列，RestartFromTimeout 推一次，按序报掉。
     - 本引擎复位待处理或正在进行（HOLD）：作业照常校验、入队，不置不执行、不置"等复位"。推队列在"复位待处理"为真时
       不启动作业（vidJobPump），因此入队与推队列都不会把寄存器写进正在复位的单元；复位成功之后第 6 步推队列，作业按序
       执行、按真实结果报完成。厂商内核同样在失败之后复位单元、再照常执行排着的任务（video_calc.h 的 RkgVidSubmitPlan）。
     按引擎：读的是本引擎的"复位待处理"，登记的是本引擎的"等复位"与计数——引擎 0 复位时引擎 1 的提交照常入队。 */
  Plan = RkgVidSubmitPlan((uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0),
                          ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u);
  if (Plan == RKG_VID_SUB_HOLD) {
    if (InterlockedIncrement(&E->VidSubmitHold) == 1) {
      GpuLog('I', "vdec: submit %u on video context %p: the video engine is being reset: the job is queued and starts "
             "after the reset (the same reason is only counted after this)", J->FenceId, C);
    }
  }
  if (Plan == RKG_VID_SUB_DEFER) {
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    InterlockedExchange(&E->VidJobBlocked, 1);            /* 复位成功那一步才放开 */
    if (InterlockedIncrement(&E->VidSubmitDefer) == 1) {
      GpuLog('W', "vdec: submit %u on video context %p: the video engine is being reset (resetting %u, adapter reset %u): "
             "STATUS_SUCCESS and a deferred completion (the same reason is only counted after this)",
             J->FenceId, C, (ULONG)InterlockedCompareExchange(&E->VidResetAsk, 0, 0),
             (ULONG)(((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u));
    }
    vidJobPush(Dev, EngIx, J);
    /* 复查一次：读到 Ask 之后、入队之前复位可能已经走完（UNBLOCK 已过），那条延迟完成留下的"等复位"没有人再清。
       复查与入口用同一个判据（RkgVidSubmitPlan）：此刻本引擎不在复位、也不在整卡复位里，且队列干净时放开一次并推
       队列；否则留给复位那一步。只看 Ask 不够：整卡复位期间 Ask 可能为 0，那时放开会在 RestartFromTimeout 之前报完成 */
    if ((RkgVidSubmitPlan((uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0),
                          ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u) == RKG_VID_SUB_RUN) &&
        (vidJobQueueClear(Dev, EngIx) != FALSE)) {
      InterlockedExchange(&E->VidJobBlocked, 0);
      vidJobPump(Dev, EngIx);
    }
    return STATUS_SUCCESS;
  }

  if (!Usable && (A->DmaBufferSize == 0u) && (PrivPlan.Reason == RKG_VID_SUB_LEN_EMPTY)) {
    /* 无 DMA 缓冲且无用户态私有数据（上下文切换或系统下发的空提交）：不执行，按序上报完成 */
    J->Flags |= RKG_VID_JOB_F_NOEXEC;
    GpuLog('D', "vdec: submit %u context %p: empty submission (context switch %u, no private data): completed in "
           "order", J->FenceId, C, (ULONG)A->Flags.ContextSwitch);
    goto Queued;
  }
  if (!Usable) {
    /* 私有数据长度不合法（例如解码节点收到 3092 字节）、指针为空或缓冲不可读：计入拒绝并按序完成，每种原因
       （WhyStr，静态字符串）首次出现时写出期望长度与原因 */
    PCSTR WhyStr = (PrivPlan.Reason != RKG_VID_SUB_LEN_OK) ? RkgVidSubPrivReasonName(PrivPlan.Reason)
                                                           : "private data buffer is null or not readable";
    ULONG PrivClaim;

    InterlockedIncrement(&E->VidReject[RKG_VID_REJ_MAGIC]);
    PrivClaim = vidJobClaimField(J, ExpectedUnit, VID_REJ_PRIV_BIT, WhyStr);
    if (PrivClaim == RKG_VID_REJ_CLAIM_FULL) {
      vidJobRejFullLog(J, ExpectedUnit, VID_REJ_PRIV_BIT, WhyStr, A->DmaBufferUmdPrivateDataSize);
    } else if (PrivClaim != RKG_VID_REJ_CLAIM_COUNT) {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p private data %p (umd %u bytes of %u) is not a readable "
             "%s write table of unit %u (%s): %s (counted as reason 0)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, C,
             A->pDmaBufferPrivateData, A->DmaBufferUmdPrivateDataSize, A->DmaBufferPrivateDataSize,
             RkgVidSubPrivWantText((uint32_t)CtxUnit), (ULONG)CtxUnit, RkgVidJobUnitName((uint32_t)CtxUnit), WhyStr);
    }
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    goto Queued;
  }

  if (A->DmaBufferSize == 0u && J->Priv->Count == 0u) {
    /* 没有 DMA 缓冲、写表里也没有条目：空提交。条款见 docs\video\engine\jobs\reference.md */
    J->Flags |= RKG_VID_JOB_F_NOEXEC;
    GpuLog('D', "vdec: submit %u context %p: empty submission (context switch %u, %u entries): completed in order",
           J->FenceId, C, (ULONG)A->Flags.ContextSwitch, (ULONG)J->Priv->Count);
    goto Queued;
  }

  /* 校验：头是副本的前 16 字节，条目数组接在头之后；条目上限按上下文的单元号取（解码 384、编码 2048），不按
     RKG_VID_SUB_PRIV 的 384 条数组读。单元号必须是本引擎的单元：节点 1 上出现单元 2 的写表会按 vdec0 的步骤写 AV1
     的寄存器，校验按本引擎的单元选表，头里的单元号不同即按原因码 2 拒绝 */
  Code = RkgVidValidSubmit(J->Priv, &J->Priv->Entry[0], J->MaxEntries, (uint32_t)ExpectedUnit, ResvStart, ResvSize,
                           &Res);
  if (Code != RKG_VID_VALID_OK) {
    vidJobReject(Dev, EngIx, J, Code, &Res, ResvStart, ResvSize);
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    goto Queued;
  }
  InterlockedIncrement(&E->VidSubmitOk);
  J->Count = J->Priv->Count;
  J->IovaCount = RkgVidValidIovaCountMax(J->Priv, J->MaxEntries);
  if ((LONG)J->Count > InterlockedCompareExchange(&E->VidEntryMax, 0, 0)) {
    InterlockedExchange(&E->VidEntryMax, (LONG)J->Count);       /* 只记最大值 */
  }
  /* 影子目录地址在这里取值：进程可能在完成之前销毁，到场再查不到。vdec0 与编码核 0 用第 2 版目录的物理地址（写进两组的
     DTE_ADDR），节点 2（AV1）用 VSI 的 PTA 页物理地址（写进 0x38C）。为 0 时不得启动——写 0 等于打开分页却指向物理 0，
     作业仍按序完成，原因行只写第一次（vidJobGoRefused） */
  J->ShadPa = (P != NULL) ? ((D->ShadFmt == RKG_VID_HELD_FMT_VSI) ? (ULONG64)P->VidShadVsiPta
                                                                    : (ULONG64)P->VidShadPa) : 0ull;
  /* GPU 页表根只给页错误的读回诊断用（与影子比较同一地址的物理页）：SetRootPageTable 给的值优先，没有时用根级
     UPDATE 观察到的值（与 Escape 0xE02 走表同一取法）。不取 AsLock：8 字节对齐的读是原子的，诊断只要一个快照 */
  if (P != NULL) {
    J->RootPa = ((P->Vm != NULL) && (P->Vm->RootPa != 0ull)) ? P->Vm->RootPa : P->RootPaSeen;
  }
  if (J->ShadPa == 0ull) {
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    vidJobGoRefused(Dev, EngIx, RKG_VID_JOB_GO_NODIR, J, 0ull);
    goto Queued;
  }
  /* 地址在影子里有没有映射（提交时、影子在手）：写表里每条写了非 0 地址的地址寄存器，都必须在本次作业要用的那份
     影子页表里有映射。单元只能按那张 4 GiB 的目录寻址，影子没有映射的地址在单元读到时是没有映射的页——IOMMU 页错误，
     或者停在那里等不到完成，用户态一直等到超时也拿不到原因。影子同步不覆盖的地址（4 GiB 以上、最上面 2 MiB、预留区）、
     以及"复制页表项"清掉之后还没回填的地址都属于这一档：这一笔当场判失败（不执行、按失败上报，结果环里因此是 hwfail），
     不让单元读到没映射的页。
     只在影子已经存在时判（上面刚拦过 ShadPa 为 0）；只看地址寄存器里写了值的条目，写 0 的跳过（video_calc.h 的
     RkgVidShadUnmapped 的注释说了理由）。 */
  {
    uint32_t BadIdx = 0u;
    uint32_t BadReg = 0u;
    uint32_t BadVa = 0u;

    if (RkgVidShadUnmappedOf(P, (uint32_t)D->ShadFmt, (uint32_t)ExpectedUnit, J->Priv, &J->Priv->Entry[0],
                             J->MaxEntries, &BadIdx, &BadReg, &BadVa) != 0u) {
      RtlZeroMemory(&Res, sizeof(Res));
      Res.Code = RKG_VID_REJ_IOVA_MAP;
      Res.Entry = BadIdx;
      Res.Reg = BadReg;
      Res.Value = BadVa;
      vidJobReject(Dev, EngIx, J, RKG_VID_REJ_IOVA_MAP, &Res, ResvStart, ResvSize);
      J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
      goto Queued;
    }
  }
  /* SRAM 行缓冲（video_rcb_calc.h）：开关为 1、本进程的第 2 版影子已映射两个窗口、且（本引擎有窗口时）这个格式能受理的
     最大帧装得进固定表时，本作业带替换标志（换不换在启动时按引擎描述的 Rcb 定）。影子建在开关打开之前、或窗口映射失败
     时不带标志：本进程的作业照常运行，用户态给的行缓冲地址仍在影子里。本设备第一次遇到时写一行 D 给出进程与原因（两种
     原因从这一位分不出来，附上窗口映射失败的次数），之后只计数。
     格式这一档是 A11.4 的修正：内核没有帧宽高（见 RkgVidRcbFmtFits 的头注），固定表按 8192×4352 算定，H.264 能受理
     到 16384×16384，宽 8193 起的行类与高 4353 起的列类都会写穿自己的段。取不到宽度的格式整帧回到系统内存——一个作业
     只在提交时定一次，启动与读回都跟着这一位，不逐笔再看格式。 */
  if (Dev->Vid->RcbOn != 0ul) {
    if (RkgVidShadSramMapped(P) == 0u) {
      InterlockedIncrement(&Dev->Vid->RcbNoWin);
      if (InterlockedCompareExchange(&Dev->Vid->RcbNoWinShown, 1, 0) == 0) {
        GpuLog('D', "vdec: submit %u: pid %p has no SRAM row buffer window in its shadow table (built before "
               "Parameters\\VideoSramRcb was turned on, or the window could not be mapped: %u failure(s) on this device); "
               "the job keeps the user row buffer addresses (the same reason is only counted after this)",
               J->FenceId, (PVOID)(ULONG_PTR)J->Pid, Dev->Vid->RcbMapFail);
      }
    } else if ((D->Rcb != NULL) && (RkgVidRcbFmtFits((uint32_t)J->Priv->Format) == 0u)) {
      /* 窗口在、格式放不进固定表：整帧留在系统内存。本设备第一次遇到时写一行 W 给出格式与两组尺寸（之后只计数）：
         这条原因与"影子没有窗口"不同——它不看开关的时机、也不看映射是否失败，换一个格式就恢复。只对本引擎有窗口的
         单元判：AV1、编码核与旧格式单元的作业照旧带标志（它们的写表里也有这些寄存器号，启动时按引擎描述的 Rcb 一笔
         都不替换），日志行不因它们出现 */
      const RKG_VID_RCB_FMT *F = RkgVidRcbFmtOf((uint32_t)J->Priv->Format);

      InterlockedIncrement(&Dev->Vid->RcbNoFmt);
      if (InterlockedCompareExchange(&Dev->Vid->RcbNoFmtShown, 1, 0) == 0) {
        GpuLog('W', "vdec: submit %u: format %u (%s) accepts frames up to %ux%u but the SRAM row buffer table is built "
               "for %ux%u and the kernel has no frame width, so a wider or taller frame would write past its class; the "
               "job keeps the user row buffer addresses (the same reason is only counted after this)",
               J->FenceId, (ULONG)J->Priv->Format, (F != NULL) ? F->Name : "unknown",
               (F != NULL) ? (ULONG)F->MaxW : 0ul, (F != NULL) ? (ULONG)F->MaxH : 0ul,
               (ULONG)RKG_VID_RCB_MAX_W, (ULONG)RKG_VID_RCB_MAX_H);
      }
    } else {
      J->Flags |= RKG_VID_JOB_F_RCB;
    }
  }
  if (A->DmaBufferSize == 0u) {
    /* DMA 缓冲为 0 但写表里有条目：仍然执行（单元不读 DMA 缓冲，作业就是这张表）。这一档每帧都可能命中，
       因此按前 RKG_VID_JOB_LOG_FIRST 次限次，之后只计数 */
    LONG ZeroNth = InterlockedIncrement(&E->VidZeroDma);

    if (ZeroNth <= (LONG)RKG_VID_JOB_LOG_FIRST) {
      GpuLog('W', "vdec: submit %u: 0-byte command buffer with %u write-table entry(ies): executed from the table "
             "(the unit does not read the DMA buffer; such submissions are counted after the first %u)",
             J->FenceId, J->Count, (ULONG)RKG_VID_JOB_LOG_FIRST);
    }
  }
  if (Nth <= (LONG)RKG_VID_JOB_LOG_FIRST) {
    GpuLog('D', "vdec: submit %u queued: context %p pid %p, %u entry(ies) (%u with an address)", J->FenceId, C,
           (PVOID)(ULONG_PTR)J->Pid, J->Count, J->IovaCount);
  }

Queued:
  vidJobPush(Dev, EngIx, J);
  /* 驱动自管的空闲下电（VID-PLAT-RTPM）：提交入队取消本节点的空闲计时器并清"要关闭"——有作业到了，这个节点不能在下
     一次计时期满时关掉（含 F1 期间的受理：那时已经在排上电，取消的计时器不会再来）。两者都为 0 时这一句不起作用 */
  RkgVidRtpmIdleCancel(Dev, (ULONG)C->NodeOrdinal);
  /* 运行时电源：节点已 F1（或 F0 还没完成）时到达的作业照常入队、不启动，由驱动自己把节点带回 F0（video_rtpm.c）。
     两个标志都为 0 时这一句不起作用，VideoRtpm 为 0 时的笔序与起点逐笔相同 */
  if (RkgVidRtpmAccept((Dev->Vid->Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u,
                       (uint32_t)InterlockedCompareExchange(&E->RtpmOff, 0, 0),
                       (uint32_t)InterlockedCompareExchange(&E->RtpmHold, 0, 0)) == RKG_VID_RTPM_ACC_OPEN) {
    (VOID)RkgVidRtpmWantOn(Dev, (ULONG)C->NodeOrdinal);
  }
  vidJobPump(Dev, EngIx);
  return STATUS_SUCCESS;
}

// 作业后补软复位失败的原因行（DPC，DISPATCH）：写出引擎、节点、栅栏号、入口的返回值、判定用的状态读数与作业描述的
//   AfterResetIfClear。全驱动一份计数，前 RKG_VID_SW_LOG_FIRST 次写行，之后只计数。行里不含 " done ("、" failed ("：
//   探针按这两段找完成行与失败行
static volatile LONG vidJobSoftRstFails;

static VOID
vidJobSoftRstFail (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, NTSTATUS Rc)
{
  const RKG_VID_ENG_DESC  *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC  *Job = vidEngJobOf(Dev, D);
  LONG                     Nth = InterlockedIncrement(&vidJobSoftRstFails);

  if (Nth > RKG_VID_SW_LOG_FIRST) {
    return;
  }
  GpuLog('E', "vdec: engine %u (node %u): job %u after-job soft reset error 0x%08x: status 0x%08x has none of "
         "the bits 0x%08x, so the unit is reset before the next job; the job is reported as completed and an "
         "engine reset is queued (n=%ld)", EngIx, vidJobNodeOf(Dev, EngIx), S->FenceId, (uint32_t)Rc, Status,
         (Job != NULL) ? Job->AfterResetIfClear : 0u, Nth);
  (VOID)GpuLogPersistAsync();
}

// 作业写表里某个行缓冲寄存器的最后一条条目：后写的覆盖先写的，与逐条写的语义一致。没有这一条时返回 NULL
static const RKG_VID_REG_ENTRY *
vidJobRcbEntry (const RKG_VID_JOB *J, uint32_t Reg)
{
  uint32_t I;

  if ((J == NULL) || (J->Priv == NULL)) {
    return NULL;
  }
  I = J->Count;
  while (I != 0u) {
    I--;
    if ((uint32_t)(J->Priv->Entry[I].Reg & 0xFFFCu) == Reg) {
      return &J->Priv->Entry[I];
    }
  }
  return NULL;
}

// 读完十个行缓冲寄存器的读回（DPC，持本引擎的 VidJobLock、"在执行"仍为 1：此刻寄存器里还是这个作业的值）。只读
//   寄存器：不取别的锁、不等待、不分配。写值按作业的写表算出（RkgVidRcbValue 换成窗口地址的那一条取窗口地址，其余取
//   用户值；写表里没有这一条时 Have 为 0，日志写 none 且不参与比较）。返回 0 = 单元窗口没有映射、什么都没读
//   （调用者不写行），1 = Read 已填好
static uint32_t
vidJobRcbRead (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, VID_RCB_READ *Read)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  volatile UCHAR        *Win;
  uint32_t               I;

  if ((D == NULL) || (Job == NULL) || (D->Rcb == NULL) || (Read == NULL)) {
    return 0u;
  }
  Win = D->Window(Dev);
  if (Win == NULL) {
    return 0u;
  }
  RtlZeroMemory(Read, sizeof(*Read));
  Read->FenceId = J->FenceId;
  for (I = 0u; I < RKG_VID_RCB_READ_COUNT; I++) {
    uint32_t                 Reg = 0x214u + 4u * I;
    const RKG_VID_REG_ENTRY *Ent;

    Read->Read[I] = (uint32_t)READ_REGISTER_ULONG((volatile ULONG *)(Win + Job->UserBase + Reg));
    Ent = vidJobRcbEntry(J, Reg);
    if (Ent != NULL) {
      Read->Have[I] = 1u;
      Read->Wrote[I] = Ent->Value;
      (VOID)RkgVidRcbValue(D->Rcb, Ent, &Read->Wrote[I]);
    }
  }
  return 1u;
}

// 读回行（DPC 放锁之后、上报完成与启动下一个作业之前）：一行 I 写出引擎、节点、栅栏号与十个行缓冲寄存器的写值、
//   读回值；末尾写 all match，或不相同的那一个（第一个不同的寄存器号，写值与读回值在正文里）。日志取全局日志锁，
//   因此不在引擎锁里写（行文见 docs\video\iommu\sram-rcb\reference.md）
static VOID
vidJobRcbReadLog (PGPU_DEVICE Dev, uint32_t EngIx, const VID_RCB_READ *Read)
{
  CHAR     Txt[448];
  size_t   Len = 0;
  uint32_t I;
  uint32_t Bad = 0xFFFFFFFFu;

  Txt[0] = '\0';
  for (I = 0u; I < RKG_VID_RCB_READ_COUNT; I++) {
    uint32_t Reg = 0x214u + 4u * I;

    if (Read->Have[I] != 0u) {
      (VOID)RtlStringCbPrintfA(Txt + Len, sizeof(Txt) - Len, "%s0x%03x w 0x%08x r 0x%08x",
                               (I == 0u) ? "" : ", ", Reg, Read->Wrote[I], Read->Read[I]);
      if ((Bad == 0xFFFFFFFFu) && (Read->Wrote[I] != Read->Read[I])) {
        Bad = Reg;
      }
    } else {
      (VOID)RtlStringCbPrintfA(Txt + Len, sizeof(Txt) - Len, "%s0x%03x w none r 0x%08x",
                               (I == 0u) ? "" : ", ", Reg, Read->Read[I]);
    }
    (VOID)RtlStringCbLengthA(Txt, sizeof(Txt), &Len);
  }
  if (Bad == 0xFFFFFFFFu) {
    GpuLog('I', "vdec: engine %u (node %u): job %u SRAM row buffer read-back: %s; all match", (ULONG)EngIx,
           (ULONG)vidJobNodeOf(Dev, EngIx), Read->FenceId, Txt);
  } else {
    GpuLog('I', "vdec: engine %u (node %u): job %u SRAM row buffer read-back: %s; first mismatch at 0x%03x",
           (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), Read->FenceId, Txt, Bad);
  }
}

// DPC 的作业分支（各视频引擎的 DPC 入口取走待处理位之后调用）。判定、上报与启动下一个。
//   对待处理位是"取走 + 交接"：0x380 的读数与两组 INT_STATUS 都用 InterlockedExchange 取走，并进 vdec0 队列的
//   VidJobTakeVdec0 / VidJobTakeMmu[]；RkgVidDpc 随后只计这两个字段。一份位因此只判一次、只计一次——只读不取会让
//   另一 CPU 的 DPC 拿上一个作业的位把刚启动的作业判成完成（提前报完成、栅栏错位），也会让"读之后到的位"被计数却
//   从不判定。判过故障的作业带 RKG_VID_JOB_F_FAULT，迟到的位只被忽略（描述的 PfWaitEnd 为真时等硬件看门狗收尾）。
//   先判故障、再判状态：只有 IOMMU 报页错误而状态寄存器一位没置时也必须判出故障——否则单元已经读到不该读的地址，
//   队列却毫无标记，作业留在队首等一个永远不会来的复位。没有在飞作业时不判定（位不属于任何作业）。
//   各视频引擎同一份：状态是 vdec0 的 0x380、AV1 的 swreg1、编码核 0 与编码核 1 的 0x02C、vdec1 的 0x480（同一 IP，位义与
//   vdec0 相同）、VDPU121 的 0x4DC、rkjpegd 的 0x004、VEPU121 的 0x1B4、RGA3 的 STATUS0 与 INT_RAW 以及 IEP2 的检测段；故障是 vdec0、编码核 0 与编码核 1 的两组
//   INT_STATUS、AV1 的 VSI 0x384（描述的 FaultDecode 解成种类与地址）。判定是 RkgVidJobJudge，按本引擎的作业描述判；
//   页错误的动作是 RkgVidPfAction，时机按描述的 PfWaitEnd；行文、出错状态字与结果环取自描述。判为完成且作业描述要求
//   作业后补软复位（RkgVidJobAfterReset）时，在锁内、出队之前执行描述的 JobSoftReset，失败时报完成之后按引擎错误复位。
//   判为失败或硬件超时、且 RkgVidFailSoftRst 为 1 时（描述有 FailSoftReset 的两个编码核），同样在锁内、出队之前执行
//   FailSoftReset：成功则报失败之后直接推队列，不成功才置"等复位"、报完成、排复位工作项。
static VOID
vidJobDpcRun (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Status, uint32_t Fault, uint32_t FaultIst,
              uint32_t FaultGroup)
{
  RKG_VID_JOB_ENG        *E = &Dev->Vid->Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  RKG_VID_JOB_JUDGE       Jd;
  RKG_VID_JOB            *J;
  RKG_VID_MMU_FAULT       F;
  VID_JOB_SEEN            S;
  KIRQL                   Irql;
  uint32_t                Group = (FaultGroup < RKG_VID_MMU_GROUPS) ? FaultGroup : 0u;
  uint32_t                Ask;
  uint32_t                Act;
  RKG_VID_DEC_ERR         DecErr;
  const RKG_VID_DEC_ERR  *Err = NULL;              /* 只在判出完成、错误或超时、且描述有 DecErrSnap 时非 NULL */
  NTSTATUS                SoftRc = STATUS_SUCCESS; /* 作业后补软复位的结果：没有补时保持成功 */
  VID_RCB_READ            RcbRead;                 /* 本次 DPC 的 SRAM 行缓冲读回（RcbShow 为 1 时有效） */
  uint32_t                RcbShow = 0u;            /* 1 = 本作业是本引擎第一个替换过行缓冲地址、判为完成的作业 */
  uint32_t                FailSync = 0u;           /* 1 = 失败作业的同步软复位已在锁内成功：不排复位工作项 */
  uint32_t                FailEnd;                 /* RkgVidFailEnd 的收尾动作（只在调过同步软复位时取值） */

  RtlZeroMemory(&F, sizeof(F));                    /* 没有故障时 F.Kind 保持 0（RkgVidPfAction 按它忽略） */
  RtlZeroMemory(&DecErr, sizeof(DecErr));
  RtlZeroMemory(&S, sizeof(S));

  if (FaultIst != 0u) {
    D->FaultDecode(Dev, FaultIst, Group, &F);
  }
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  Ask = (uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) == 0) || IsListEmpty(&E->VidJobs)) {
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    /* 没有在飞的作业：读数不属于任何作业，不动队列。复位期间到达的故障只计数；其余故障计数并写一行 W（只写第一次）：
       没有可填的 FaultedFenceId，按 FENCE_INVALID 上报会抬本节点的完成值，可能把一个正常作业判成失败 */
    Act = RkgVidPfAction((D->PfWaitEnd != FALSE) ? 1u : 0u, 0u, Ask, F.Kind, 0u, 0u);
    if (Act == RKG_VID_PFA_COUNT) {
      InterlockedIncrement(&E->VidPfDuringReset);
    } else if (Act == RKG_VID_PFA_LOG) {
      if ((D->PfMasked != FALSE) && ((Fault & RKG_VID_MMU_INT_PAGE) != 0u)) {
        /* ISR 已把两组屏蔽写 0、没发"页错误已处理"：IOMMU 停在页错误状态。复位重新打开分页并补写屏蔽，否则之后的
           页错误都不再上报 */
        vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_FAULT);
      }
      if (InterlockedIncrement(&E->VidPfNoJob) == 1) {
        D->Log->PfNoJob(Dev, EngIx, &F, Group);
      }
    }
    return;
  }
  J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
  /* 作业的字段在这一刻拷成值：FAULT 那一支放锁之后作业还在队首，另一个 CPU 的清队列可能已经把它释放，
     那之后再读 J 就是读后使用 */
  S.FenceId = J->FenceId;
  S.Pid = J->Pid;
  S.Ctx = J->Ctx;
  S.HProcess = J->HProcess;
  S.ResvStart = J->ResvStart;
  S.ResvSize = J->ResvSize;
  S.ShadPa = J->ShadPa;
  S.RootPa = J->RootPa;
  S.T0 = J->T0;
  S.Rcb = ((J->Flags & RKG_VID_JOB_F_RCB) != 0u) ? 1u : 0u;
  if ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) {
    /* 这个作业已经判过故障：等复位，迟到的完成位不算。描述的 PfWaitEnd 为真时（编码核，照厂商）页错误之后作业不立刻
       复位，而是等硬件看门狗或软件超时把它结束：看门狗到了就在这一段把它摘出队列，放锁之后按失败上报，再排一次
       页错误那一档的复位（先定论失败、再复位，页错误在复位清队列之后上报）。等看门狗期间又到达的故障只计数，不读
       也不写任何 MMIO */
    Act = RkgVidPfAction((D->PfWaitEnd != FALSE) ? 1u : 0u, 1u, Ask, F.Kind, 1u,
                         ((Status & Job->TimeoutBit) != 0u) ? 1u : 0u);
    if (Act == RKG_VID_PFA_END) {
      if (D->EncSnap != NULL) {
        D->EncSnap(Dev, J, RKG_VID_JOB_TIMEOUT, &Status);
      }
      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      InterlockedIncrement(&E->VidReportHold);     /* 出队待报：vidJobFinish 上报之后减一 */
      InterlockedExchange(&E->VidJobBusy, 0);
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      InterlockedIncrement(&E->VidJobFail);
      D->Log->PfEnd(Dev, &S, Status, (ULONG)E->VidPfGroup, E->VidPfIova);
      vidJobDump(Dev, EngIx, J, "page fault, hardware watchdog");
      /* 看门狗结束的这一项按 TIMEOUT 上报（与超时那一支同名），结果环读状态段时单元仍在运行 */
      vidJobFinish(Dev, EngIx, J, RKG_VID_JOB_TIMEOUT, NULL, 1u, &Status);
      vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_FAULT);
      return;
    }
    if (Act == RKG_VID_PFA_COUNT) {
      InterlockedIncrement(&E->VidPfDuringReset);  /* 等看门狗期间又报的故障：只计数，不改屏蔽、不报 */
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    return;
  }
  /* 描述的 JudgeAfterStart 为真时（编码核）判定之前要确认启动位已经写出：编码的启动序列里 0x020（中断使能）在 0x028
     （清全部中断）之前写，那一段里 0x02C 上的位可能还是上一个作业留下的（RkgVidVencJudgeGate 的说明）。那一段丢掉，
     不判给在飞作业，也不留日志——下一次中断会带新的位 */
  if ((D->JudgeAfterStart != FALSE) && (RkgVidVencJudgeGate(1u, 1u, S.T0) == 0u)) {
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    return;
  }
  (VOID)RkgVidJobJudge(Job, Status, Fault, &Jd);
  /* 诊断：记下最近一次判过的状态读数，RkgVidJobsLog 打它。这里是无条件写——状态为 0 而只有 IOMMU 报故障时，"最近的
     状态一位都没置"就是事实；超时那一条不经过这里（定时器判，不读状态），因此那种情况下留着的是上一个作业的位 */
  InterlockedExchange(&E->VidLastStatus, (LONG)Status);
  if (Jd.Verdict == RKG_VID_JOB_FAULT) {
    J->Flags |= RKG_VID_JOB_F_FAULT;               /* 作业留在队首，等待复位路径上报；记录此刻的状态读数供解码结果环使用 */
    J->FaultStatus = Status;
    J->FaultMmu = (D->ShadFmt == RKG_VID_HELD_FMT_VSI) ? FaultIst : Fault;
    InterlockedExchange(&E->VidJobBlocked, 1);
  } else if (Jd.Verdict != RKG_VID_JOB_NONE) {
    /* 解码核的出错状态字在出队之前读：此刻"在执行"仍为 1，别的处理器上的推队列不会启动下一个作业，读到的一定是
       这个作业留下的值。出队并清"在执行"之后再读，下一个作业可能已经开始 */
    if (D->DecErrSnap != NULL) {
      D->DecErrSnap(Dev, &DecErr);
      Err = &DecErr;
      /* 结果环要的码流错误随作业锁存：结果环在放锁之后由 vidJobFinish 写，那时寄存器可能已属于下一个作业 */
      J->HaveDecErr = RkgVidDecErrRead(&DecErr);
      J->DecStreamErr = RkgVidDecStreamErr(&DecErr, Status);
      J->DecErrMbs = J->HaveDecErr ? DecErr.ErrMbCount : 0u;   /* 没读到出错状态字时为 0，不存占位的全 1 */
    }
    if (D->EncSnap != NULL) {
      D->EncSnap(Dev, J, Jd.Verdict, &Status);
    }
    /* SRAM 行缓冲的读回：本引擎第一个替换过行缓冲地址、判为完成的作业，在出队与启动下一个之前读一次十个行缓冲寄存器。
       与出错状态字同一个位置（"在执行"仍为 1、寄存器里还是这个作业的值），只读寄存器；行在放锁之后写 */
    if ((Jd.Verdict == RKG_VID_JOB_DONE) && ((J->Flags & RKG_VID_JOB_F_RCB) != 0u) && (D->Rcb != NULL) &&
        (J->RcbSteps != 0u) && (E->RcbReadback == 0)) {
      E->RcbReadback = 1;                          /* 每个引擎一次：启动设备与 RkgVidJobInit 都清零 */
      RcbShow = vidJobRcbRead(Dev, EngIx, J, &RcbRead);
    }
    /* 作业后补软复位（作业描述的 AfterResetIfClear，只在判为完成时）：同样在出队之前做——"在执行"仍为 1，别的处理器上
       的推队列不会在复位当中启动下一个作业。此刻持 VidJobLock，IRQL 是 DISPATCH：入口只写寄存器与有界的短轮询。
       失败时在同一段锁里置"等复位"，放锁之后推队列也不会再启动；描述要补而没有入口时同样按失败处理 */
    if ((Jd.Verdict == RKG_VID_JOB_DONE) && (RkgVidJobAfterReset(Job, Status) != 0u)) {
      SoftRc = (D->JobSoftReset != NULL) ? D->JobSoftReset(Dev) : STATUS_NOT_IMPLEMENTED;
      if (!NT_SUCCESS(SoftRc)) {
        InterlockedExchange(&E->VidJobBlocked, 1);
      }
    }
    /* 失败作业的同步软复位（引擎描述的 FailSoftReset，只有两个编码核有）：判为失败或硬件超时、本引擎没有复位在排队或
       执行、整卡复位没有进行、也不在"等复位"时（RkgVidFailSoftRst），同样在出队之前、持锁做。结果已由上面的 EncSnap
       锁存。成功时放锁之后报失败、直接推队列，不置"复位待处理"：紧随其后到达的提交照常入队执行，不必等复位
       工作项做完；同一段锁里丢掉本引擎残留的状态待处理位（FailPendDrop，原因见 RkgVidFailEnd），下一个作业不会被
       失败那一帧迟到的位判掉。失败时在锁内置"等复位"，放锁之后走下面的异步复位路径 */
    if (RkgVidFailSoftRst((D->FailSoftReset != NULL) ? 1u : 0u, Jd.Verdict, Ask,
                          ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u,
                          (InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) != 0) ? 1u : 0u) != 0u) {
      FailEnd = RkgVidFailEnd(1u, NT_SUCCESS(D->FailSoftReset(Dev)) ? 1u : 0u);
      if ((FailEnd & RKG_VID_FAIL_END_BLOCK) != 0u) {
        InterlockedExchange(&E->VidJobBlocked, 1);
      }
      if (((FailEnd & RKG_VID_FAIL_END_DROP) != 0u) && (D->FailPendDrop != NULL)) {
        D->FailPendDrop(Dev);
      }
      FailSync = ((FailEnd & RKG_VID_FAIL_END_PUMP) != 0u) ? 1u : 0u;
    }
    RemoveEntryList(&J->Link);
    InterlockedDecrement(&E->VidQueueDepth);
    InterlockedIncrement(&E->VidReportHold);       /* 出队待报：vidJobFinish 上报之后减一 */
    InterlockedExchange(&E->VidJobBusy, 0);
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);

  switch (Jd.Verdict) {
  case RKG_VID_JOB_NONE:
    /* 这一批位不结束作业（编码核 0 只有链表节点完成、安全清除完成一类的位；vdec0 与 AV1 只在读数为 0 时）：作业继续
       跑，等下一次中断或软件超时 */
    break;
  case RKG_VID_JOB_DONE:
    /* 本引擎第一个替换过行缓冲地址的作业：读回行排在完成行之前（两者都在上报完成与启动下一个之前） */
    if (RcbShow != 0u) {
      vidJobRcbReadLog(Dev, EngIx, &RcbRead);
    }
    /* 描述有结果环时先读状态段写进结果环，再上报 */
    if (!NT_SUCCESS(SoftRc)) {
      /* 作业本身已完成、结果可用，照常报完成；单元没有复位干净，按引擎错误排一次复位（与失败那一支同一顺序：先写行、
         再报完成、后排复位），复位完成之前不启动下一个 */
      vidJobSoftRstFail(Dev, EngIx, &S, Status, SoftRc);
      vidJobFinish(Dev, EngIx, J, Jd.Verdict, Err, 1u, &Status);
      vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_ERROR);
      break;
    }
    vidJobFinish(Dev, EngIx, J, Jd.Verdict, Err, 1u, &Status);
    vidJobPump(Dev, EngIx);
    break;
  case RKG_VID_JOB_FAIL:
  case RKG_VID_JOB_TIMEOUT:
    /* 错误位与硬件超时：这一帧的结果不可用。写一行 E 记下哪几位置起（行文与读数按引擎），上报完成（系统按栅栏号
       推进），之后按两条路之一复位：
       - 锁内的同步软复位已成功（FailSync，两个编码核）：单元已经复位，直接推队列，与厂商在失败任务收尾时先同步复位、
         再标完成同一次序。
       - 其余：置"等复位"，再排一次复位（原因"解码器错误"，编码核写 encoder error）。复位由本模块自己排：不排的话
         下一个作业停在"等复位"，节点两秒之后被系统判超时（TDR），系统做单引擎复位并把提交它的设备置为出错，那个设备
         之后的每次提交都返回 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE。先报完成、后排复位：先排复位可能让复位工作项
         在别的处理器上推进队列，后面的栅栏号先于本作业报出。从排上复位到复位工作项做完第 5 步，本引擎的提交照常入队、
         不启动（RkgVidSubmitPlan 的 HOLD），复位成功之后由第 6 步按序启动；用户态在本作业的栅栏完成之后立即提交的
         下一帧落在这一段里 */
    {
      RKG_ETW_VID_JOB_FAIL Etf;

      InterlockedIncrement(&E->VidJobFail);
      D->Log->Fail(Dev, &S, Jd.Verdict, Status, Jd.FailBits, Err);
      if (Jd.Verdict == RKG_VID_JOB_TIMEOUT) {
        vidJobTmoReadout(Dev, EngIx, J, Status, Jd.FailBits);   /* 只多一行 W：硬件超时的归属读数 */
      }
      /* VideoJobFailed 事件：上一行失败日志的结构化副本。同一位置（失败日志之后、排复位之前）、同一 IRQL（DISPATCH，
         DPC）、同一组取值（栅栏号、判定值与状态读数；原因值 0～4 与日志行的判定名一一对应，见 etw.h） */
      RkgEtwVidJobFailFill(vidJobNodeOf(Dev, EngIx), (uint32_t)Jd.Verdict, (uint32_t)S.FenceId, Status, &Etf);
      RkgEtwVideoJobFail(&Etf);
    }
    if (FailSync == 0u) {
      InterlockedExchange(&E->VidJobBlocked, 1);
    }
    vidJobDump(Dev, EngIx, J, RkgVidJobVerdictName(Jd.Verdict));   /* J 已经出队，归本函数独占，完成之后释放 */
    /* 结果环：错误位与硬件超时也在上报之前写一项（有 EncSnap 的引擎用锁内的锁存值，其余此时读状态段，单元仍在运行） */
    vidJobFinish(Dev, EngIx, J, Jd.Verdict, Err, 1u, &Status);
    if (FailSync != 0u) {
      vidJobPump(Dev, EngIx);
      break;
    }
    vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_ERROR);
    break;
  default:                                         /* RKG_VID_JOB_FAULT：作业留在队首 */
    /* 页错误或总线错。作业留在队首、这里不报完成——它的栅栏号要等复位之后按故障上报推进；本引擎的后续作业与全部栅栏
       在这里停住，直到复位或下电/进程销毁的清队列（RkgVidJobPurge）动手。
       归属：故障属于读出这几组寄存器的那个引擎，肇事作业是它的队首。上报要经同步例程、要 PASSIVE，因此只把值拷进
       本引擎的字段（vidPfScene）：先由复位路径清队列时报完成，再在那里报页错误。描述的 PfWaitEnd 为假时随即排本引擎
       的复位；为真时（编码核）作业照常执行到硬件看门狗或软件超时，之后由上面已判故障那一支或超时那一支按失败上报
       并复位。复位期间到达的故障只计数——它属于下一个作业 */
    InterlockedIncrement(&E->VidJobFail);
    if ((D->Log->PfHit != NULL) && (InterlockedCompareExchange(&E->VidFaultLogged, 1, 0) == 0)) {
      D->Log->PfHit(Dev, EngIx, &S, Status, Fault);
    }
    Act = RkgVidPfAction((D->PfWaitEnd != FALSE) ? 1u : 0u, 1u, Ask, F.Kind, 0u, 0u);
    if (Act == RKG_VID_PFA_REPORT) {
      vidPfScene(Dev, EngIx, &S, &F, Group, Status);
      if (D->PfWaitEnd == FALSE) {
        vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_FAULT);
      }
    } else {
      InterlockedIncrement(&E->VidPfDuringReset);
      if ((D->Log->PfInReset != NULL) && (InterlockedCompareExchange(&E->VidPfResetShown, 1, 0) == 0)) {
        D->Log->PfInReset(Dev, EngIx, &F, Group);
      }
    }
    break;
  }
}

// vdec0 的 DPC 入口（video_hw.c 的 RkgVidDpcAll 先调它、再调 RkgVidDpc）：取走 0x380 与两组 INT_STATUS 的待处理读数并交接给 RkgVidDpc，
//   再把同一份读数交给按引擎的判定。本函数之后到达的位留在待处理位里，等下一次 DPC（ISR 每次都排 DPC）。
//   vdec1、VDPU121、rkjpegd、VEPU121 四核、RGA3 两核与 IEP2 的待处理位（IrqPendVdec1、IrqPendV121、IrqPendJpgd、每核
//   的 IrqPendJpege 与 IrqPendRga3、IrqPendIep2 及各自的 INT_STATUS，各自的 ISR 并进来的）也在这里由 vidVdec1JobDpc、
//   vidV121JobDpc、vidJpgdJobDpc、vidJpegeJobDpc、vidRga3JobDpc、vidIep2JobDpc 取走：判各自的引擎并交接计数。这些
//   函数是那些字段唯一的取走者，取走之后到达的位同样留给下一次 DPC
VOID
RkgVidJobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E0 = &Dev->Vid->Eng[RKG_VID_ENGINE_VDEC0];
  uint32_t     Status;
  uint32_t     Fault = 0u;
  uint32_t     FaultIst = 0u;
  uint32_t     FaultGroup = 0u;
  ULONG        I;

  /* 取走 0x380 的待处理位并交给交接字段：RkgVidDpc（同一轮里排在本函数之后）只计这个字段，
     一份位因此只判一次、只计一次 */
  Status = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendVdec0, 0);
  if (Status != 0u) {
    InterlockedOr(&E0->VidJobTakeVdec0, (LONG)Status);
  }
  for (I = 0ul; I < RKG_VID_MMU_GROUPS; I++) {
    LONG Ist = InterlockedExchange(&Dev->Vid->IrqPendMmu[I], 0);

    if (Ist != 0) {
      InterlockedOr(&E0->VidJobTakeMmu[I], Ist);     /* 同样交给 RkgVidDpc 计数，一组一份 */
      if (FaultIst == 0u) {
        FaultIst = (uint32_t)Ist;                    /* 归属取第一组：两组同时报故障时按组 0 的现场上报 */
        FaultGroup = (uint32_t)I;
      }
      Fault |= (uint32_t)Ist;
    }
  }
  if (Status != 0u || Fault != 0u) {
    vidJobDpcRun(Dev, RKG_VID_ENGINE_VDEC0, Status, Fault, FaultIst, FaultGroup);
  }
  vidVdec1JobDpc(Dev);                               /* vdec1（引擎 3）：取走、判定并计数 */
  vidV121JobDpc(Dev);                                /* VDPU121（引擎 5）：取走、判定并交接计数 */
  vidJpgdJobDpc(Dev);                                /* rkjpegd（引擎 6）：取走、判定并交接计数 */
  vidJpegeJobDpc(Dev);                               /* VEPU121 四核（引擎 7～10）：取走、判定并交接计数 */
  vidRga3JobDpc(Dev);                                /* RGA3 两核（引擎 11、12）：取走、判定并计数 */
  vidIep2JobDpc(Dev);                                /* IEP2（引擎 13）：取走、判定并计数 */
}

// VEPU121 一个核的 DPC 分支：取走它的 0x1B4 与一组 INT_STATUS 的待处理读数，交接给本核引擎的 VidJobTakeVdec0 /
//   VidJobTakeMmu[0] 供 video_jpege_hw.c 的 RkgVidJpegeDpc 计数，再交给本核引擎的作业判定（vidJobDpcRun；引擎描述
//   vidEngDesc[RKG_VID_ENGINE_JPEGE0 + Core] 的窗口、作业描述与故障解码是它自己的）。本函数是这两个待处理字段唯一的
//   取走者：一份位只判一次、只计一次（与 vdec0、VDPU121 的做法相同）。没有在飞作业时 vidJobDpcRun 不动队列：状态位只
//   计数，故障按"没有作业"计数并写一行 W；页错误时另排一次本核引擎的复位（ISR 已把那一组的屏蔽写 0）。四个核上电而
//   各自的节点没有报出（没有上下文）时同样走这一支
static VOID
vidJpegeCoreJobDpc (PGPU_DEVICE Dev, uint32_t Core)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[RKG_VID_ENGINE_JPEGE0 + Core];
  uint32_t         Status;
  uint32_t         Fault;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendJpege[Core], 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendJpegeMmu[Core], 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  /* 交接给计数的那一侧（RkgVidJpegeDpc 在同一个 DPC 里随后取走这两个字段）。取走与交接之间到达的位留在 IrqPend*，
     下一次 DPC 再判，不会被这一次一并计掉 */
  InterlockedOr(&E->VidJobTakeVdec0, (LONG)Status);
  InterlockedOr(&E->VidJobTakeMmu[0], (LONG)Fault);
  vidJobDpcRun(Dev, RKG_VID_ENGINE_JPEGE0 + Core, Status, Fault, Fault, 0u);
}

// VEPU121 四核的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH，排在 video_jpege_hw.c 的 RkgVidJpegeDpc 之前）：按核号
//   0～3 依次取走、判定并交接计数。核号是唯一的差别，循环体不按核号分支
static VOID
vidJpegeJobDpc (PGPU_DEVICE Dev)
{
  uint32_t Core;

  for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
    vidJpegeCoreJobDpc(Dev, Core);
  }
}

// VDPU121 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH，排在 video_v121_hw.c 的 RkgVidV121Dpc 之前）：取走它的 0x4DC 与
//   一组 INT_STATUS 的待处理读数，交接给引擎 5 的 VidJobTakeVdec0 / VidJobTakeMmu[0] 供 RkgVidV121Dpc 计数，再交给引擎 5
//   的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_VDPU121] 的窗口、作业描述与故障解码是它自己的）。
//   本函数是这两个待处理字段唯一的取走者：一份位只判一次、只计一次（与 vdec0 的做法相同）。没有在飞作业时
//   vidJobDpcRun 不动队列：状态位只计数，故障按"没有作业"计数并写一行 W；页错误时另排一次引擎 5 的复位（ISR 已把
//   那一组的屏蔽写 0）。VDPU121 由 VideoLegacy 上电而不收作业（没有上下文）时同样走这一支
static VOID
vidV121JobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[RKG_VID_ENGINE_VDPU121];
  uint32_t         Status;
  uint32_t         Fault;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendV121, 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendV121Mmu, 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  /* 交接给计数的那一侧（RkgVidV121Dpc 在同一个 DPC 里随后取走这两个字段）。取走与交接之间到达的位留在 IrqPend*，
     下一次 DPC 再判，不会被这一次一并计掉 */
  InterlockedOr(&E->VidJobTakeVdec0, (LONG)Status);
  InterlockedOr(&E->VidJobTakeMmu[0], (LONG)Fault);
  vidJobDpcRun(Dev, RKG_VID_ENGINE_VDPU121, Status, Fault, Fault, 0u);
}

// rkjpegd 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH，排在 video_jpgd_hw.c 的 RkgVidJpgdDpc 之前）：取走它的 0x004 与
//   一组 INT_STATUS 的待处理读数，交接给引擎 6 的 VidJobTakeVdec0 / VidJobTakeMmu[0] 供 RkgVidJpgdDpc 计数，再交给引擎 6
//   的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_JPEGD] 的窗口、作业描述与故障解码是它自己的）。
//   本函数是这两个待处理字段唯一的取走者：一份位只判一次、只计一次（与 vdec0、VDPU121 的做法相同）。没有在飞作业时
//   vidJobDpcRun 不动队列：状态位只计数，故障按"没有作业"计数并写一行 W；页错误时另排一次引擎 6 的复位（ISR 已把那一
//   组的屏蔽写 0）。rkjpegd 由 VideoJpeg 上电而不收作业（没有上下文）时同样走这一支
static VOID
vidJpgdJobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[RKG_VID_ENGINE_JPEGD];
  uint32_t         Status;
  uint32_t         Fault;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendJpgd, 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendJpgdMmu, 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  /* 交接给计数的那一侧（RkgVidJpgdDpc 在同一个 DPC 里随后取走这两个字段）。取走与交接之间到达的位留在 IrqPend*，
     下一次 DPC 再判，不会被这一次一并计掉 */
  InterlockedOr(&E->VidJobTakeVdec0, (LONG)Status);
  InterlockedOr(&E->VidJobTakeMmu[0], (LONG)Fault);
  vidJobDpcRun(Dev, RKG_VID_ENGINE_JPEGD, Status, Fault, Fault, 0u);
}

// vdec1 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH）：取走 vdec1 的 0x480 与两组 INT_STATUS 的待处理读数，
//   交给引擎 3 的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_VDEC1] 的窗口、作业描述与故障解码
//   是 vdec1 自己的），随后按 vdec0 的同一张解码表逐位计数并写第一行（行文固定，探针与记录按行找）。本函数是这三个
//   待处理字段唯一的取走者：DPC 里没有别的函数读或清它们，一份位因此只判一次、只计一次。
//   判定放在计数之前（vdec0 的次序也是判定在前、RkgVidDpc 计数在后）。没有待处理的读数时什么都不做。
//   没有在飞作业时（例如 VideoEnable 为 0 而 VideoDec1 为 1：vdec1 上电却不收作业）vidJobDpcRun 不动队列、不报
//   完成：状态位只计数，故障按"没有作业"计数并写一行 W（只写第一次）；页错误时另排一次引擎 3 的复位（ISR 已把两组
//   屏蔽写 0，复位重新打开分页并补写屏蔽，与 vdec0 同一规则；复位工作项由上电链建立）
static VOID
vidVdec1JobDpc (PGPU_DEVICE Dev)
{
  // 0x480 的位义与 vdec0 相同（同一 IP，布局相同）：名称表与解码用 vdec0 的同一套（RkgVidVdec0StBits）
  static PCSTR const Vdec1Name[RKG_VID_VDEC0_ST_COUNT] = {
    "ready", "bus", "error", "timeout", "buffer empty", "colmv ref error", "cabac end", "soft reset ready"
  };
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_MMU_FAULT F;
  LONG              GrpIst[RKG_VID_MMU_GROUPS];
  uint32_t          Idx[RKG_VID_VDEC0_ST_COUNT];
  uint32_t          Kinds;
  uint32_t          N;
  uint32_t          I;
  uint32_t          K;
  uint32_t          Status;
  uint32_t          Fault = 0u;
  uint32_t          FaultIst = 0u;
  uint32_t          FaultGroup = 0u;

  /* 取走待处理读数：判定与计数各一次。取走与判定之间到达的位留给下一次 DPC（ISR 每次都排 DPC） */
  Status = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendVdec1, 0);
  for (I = 0ul; I < RKG_VID_MMU_GROUPS; I++) {
    GrpIst[I] = InterlockedExchange(&Dev->Vid->IrqPendVdec1Mmu[I], 0);
    if (GrpIst[I] != 0) {
      if (FaultIst == 0u) {
        FaultIst = (uint32_t)GrpIst[I];              /* 归属取第一组：两组同时报故障时按组 0 的现场上报 */
        FaultGroup = (uint32_t)I;
      }
      Fault |= (uint32_t)GrpIst[I];
    }
  }
  if (Status != 0u || Fault != 0u) {
    vidJobDpcRun(Dev, RKG_VID_ENGINE_VDEC1, Status, Fault, FaultIst, FaultGroup);
  }
  /* 逐位计数与第一行：读数已取走，这里只计这一份 */
  if (Status != 0u) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVdec1DpcCount);
    N = RkgVidVdec0StBits(Status, Idx);
    for (I = 0u; I < N; I++) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVdec1Count[Idx[I]]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqVdec1Shown[Idx[I]], 1, 0) == 0) {
        GpuLog('D', "video: vdec1 status bit %lu (%s) set, 0x380 = 0x%08x (first time; later ones are only counted)",
               (ULONG)(Idx[I] + RKG_VID_VDEC0_ST_FIRST), Vdec1Name[Idx[I]], Status);
      }
    }
  }
  for (I = 0ul; I < RKG_VID_MMU_GROUPS; I++) {
    if (GrpIst[I] == 0) {
      continue;
    }
    InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVdec1DpcCount);
    RkgVidMmuFault((uint32_t)GrpIst[I], Dev->Vid->IrqVdec1Status[I], Dev->Vid->IrqVdec1Iova[I], &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqVdec1MmuCount[I][K]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid->IrqVdec1MmuShown[I][K], 1, 0) == 0) {
        GpuLog('E', "video: vdec1 group %lu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later "
               "ones are only counted)", (ULONG)I, FaultName[K], F.Iova, (uint32_t)GrpIst[I],
               Dev->Vid->IrqVdec1Status[I]);
      }
    }
  }
}

// RGA3 两核的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH）：取走每核的 INT_RAW 与一组 INT_STATUS 的待处理读数，交给
//   本核引擎（RKG_VID_ENGINE_RGA3_0 + Core）的作业判定（vidJobDpcRun；引擎描述 vidEngDesc 的窗口、作业描述与故障
//   解码是本核自己的），随后按故障解码的记法把 IOMMU 一组的读数按种类计数（IrqRga3MmuCount，复位完成一行与诊断写
//   它）。本函数是这两个待处理字段唯一的取走者：一份位只判一次、只计一次（与 vdec0、vdec1 的做法相同）。
//   没有在飞作业时 vidJobDpcRun 不动队列：状态位只计数，故障按"没有作业"计数并写一行 W（只写第一次）；页错误时另排
//   一次本核引擎的复位（ISR 已把那一组的屏蔽写 0，复位重新打开分页并补写屏蔽，与 vdec0 同一规则；复位工作项由上电
//   链建立）。两核上电而 "RGA3" 节点没有报出（没有上下文）时同样走这一支
static VOID
vidRga3CoreJobDpc (PGPU_DEVICE Dev, uint32_t Core)
{
  RKG_VID_MMU_FAULT F;
  uint32_t          Status;
  uint32_t          Fault;
  uint32_t          Kinds;
  uint32_t          K;

  if (Core >= RKG_VID_RGA3_CORES) {
    return;
  }
  /* 取走待处理读数：判定与计数各一次。取走与判定之间到达的位留给下一次 DPC（ISR 每次都排 DPC） */
  Status = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendRga3[Core], 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendRga3Mmu[Core], 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  if (Status != 0u || Fault != 0u) {
    vidJobDpcRun(Dev, RKG_VID_ENGINE_RGA3_0 + Core, Status, Fault, Fault, 0u);
  }
  /* 逐种类的页错误计数：读数已取走，这里只计这一份（故障的解码读 ISR 记下的那一核的组，与判定同一现场） */
  if (Fault != 0u) {
    vidEngRga3FaultCore(Dev, Core, Fault, &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) != 0u) {
        InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqRga3MmuCount[Core][K]);
      }
    }
  }
}

// RGA3 两核的 DPC 入口：按核号 0～1 依次取走、判定并计数。核号是唯一的差别，循环体不按核号分支
static VOID
vidRga3JobDpc (PGPU_DEVICE Dev)
{
  uint32_t Core;

  for (Core = 0u; Core < RKG_VID_RGA3_CORES; Core++) {
    vidRga3CoreJobDpc(Dev, Core);
  }
}

// IEP2 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH）：取走 INT_STS 的待处理位与一组 INT_STATUS 的待处理读数，交给
//   引擎 13 的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_IEP2] 的窗口、作业描述与故障解码是它自己
//   的），随后按故障解码的记法把这一组的页错误按种类计数（IrqIep2MmuCount，复位完成一行写它）。本函数是这两个待处理
//   字段唯一的取走者：一份位只判一次、只计一次（与 vdec0、VDPU121、RGA3 的做法相同）。没有在飞作业时 vidJobDpcRun
//   不动队列：状态位只计数，故障按"没有作业"计数并写一行 W（只写第一次）；页错误之后作业不立刻复位，等硬件超时把它
//   结束（描述的 PfWaitEnd，照厂商），之后由复位工作项复位。IEP2 上电而 "IEP2" 节点没有报出（没有上下文）时同样走
//   这一支
static VOID
vidIep2JobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_MMU_FAULT F;
  uint32_t          Status;
  uint32_t          Fault;
  uint32_t          Kinds;
  uint32_t          K;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendIep2, 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid->IrqPendIep2Mmu, 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_IEP2, Status, Fault, Fault, 0u);
  // 逐种类的页错误计数：读数已取走，这里只计这一份（故障的解码读 ISR 记下的那一组的 STATUS 与故障地址，与判定同一现场）
  if (Fault != 0u) {
    vidEngIep2Fault(Dev, Fault, 0u, &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) != 0u) {
        InterlockedIncrement((volatile LONG *)&Dev->Vid->IrqIep2MmuCount[K]);
      }
    }
  }
}

// AV1 的 DPC 入口（video_av1_hw.c 的 RkgVidAv1Dpc 取走待处理位之后调用）：把 swreg1 与 VSI 0x384 的读数交给按引擎的
//   判定。VSI 的三个状态位不区分种类，任一置起都按 RKG_VID_JOB_MMU_FAULT 交给 RkgVidJobJudge；同时把 0x384 的
//   原值作为故障状态传给 vidJobDpcRun（引擎 1 用 RkgVidVsiFault 解出种类与地址，地址取 ISR 记下的 0x380 读数）。
//   故障的种类、地址、进程与上下文归属见 VID-ENG-RST 与 VID-MMU-PF。没有待处理位时什么都不做。
VOID
RkgVidAv1JobDpc (PGPU_DEVICE Dev, uint32_t Sw1, uint32_t Ist)
{
  uint32_t Fault = ((Ist & RKG_VID_VSI_IRQ_MASK) != 0u) ? RKG_VID_JOB_MMU_FAULT : 0u;

  if (Sw1 == 0u && Fault == 0u) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_AV1, Sw1, Fault, Ist, 0u);
}

// 编码核 0 的 DPC 入口（video_venc_hw.c 的 RkgVidVencDpc 取走待处理位之后调用）：把 0x02C 的读数与两组的故障读数
//   交给按引擎的判定。Stat 为 0 而故障非 0 时同样进入（只有 IOMMU 报页错误、0x02C 一位没置）。故障的种类、地址、
//   进程与上下文归属见 VID-MMU-PF 的编码核一节：故障之后作业不立刻复位，等硬件看门狗或软件超时把它结束
//   （video_calc.h 的 RkgVidPfAction，引擎描述的 PfWaitEnd）。没有待处理的读数时什么都不做。
VOID
RkgVidVencJobDpc (PGPU_DEVICE Dev, uint32_t Stat, uint32_t FaultIst, uint32_t FaultGroup, uint32_t Fault)
{
  if ((Stat == 0u) && (Fault == 0u)) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_VENC0, Stat, Fault, FaultIst, FaultGroup);
}

// 编码核 1 的 DPC 入口（video_venc_hw.c 的 RkgVidVenc1Dpc 取走待处理位之后调用）：与核 0 的 RkgVidVencJobDpc 同一实现，
//   引擎号为 4。引擎描述 vidEngDesc[RKG_VID_ENGINE_VENC1] 给核 1 的窗口、在运行标志、故障解码、页错误现场与结果环，
//   判定、上报与下一个作业的启动都走 vidJobDpcRun 的同一段代码
VOID
RkgVidVenc1JobDpc (struct _GPU_DEVICE *Dev, uint32_t Stat, uint32_t FaultIst, uint32_t FaultGroup, uint32_t Fault)
{
  if ((Stat == 0u) && (Fault == 0u)) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_VENC1, Stat, Fault, FaultIst, FaultGroup);
}

// 诊断汇总行（docs\video\engine\jobs\reference.md）：五项按固定顺序打成一行——节点数、作业计数、拒绝计数
//   （校验拒绝与拒绝启动各一档的合计）、超时计数、最后一个作业的状态位。下电链完成与复位完成各调用一次，见
//   video_hw.c 的 RkgVidLifeDown 与 vid_reset.c 的 vidRecoverRun。只读 GPU_VIDEO 的计数、不清零；一行一次，不受"同一原因只
//   写第一次"与启动、完成的限次影响，也不必落盘（它跟着的那两行都是 I 级，两份日志里都有）。这行只供事后查日志：
//   gpudiag 的 video_jobs 不解它，读的是 Escape 0xE08 VIDEO_STATE（escape.c 的 RkgEscVideoState）；日志量大时这一行
//   会被覆盖，Escape 读计数本身，不受影响。词与出参 rkgpu_video_state 的字段一一对应，改行文要一起对。
VOID
RkgVidJobsLog (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E0 = &Dev->Vid->Eng[RKG_VID_ENGINE_VDEC0];
  ULONG        Reject = 0ul;
  ULONG        NoStart = 0ul;
  ULONG        I;

  /* 汇总行读 vdec0 的队列计数；每个引擎的计数各自一套，AV1 与编码核 0 的不在这一行 */
  for (I = 0ul; I < RKG_VID_REJ_TOTAL; I++) {
    Reject += (ULONG)E0->VidReject[I];
  }
  for (I = 0ul; I < RKG_VID_JOB_GO_TOTAL; I++) {
    NoStart += (ULONG)E0->VidRefused[I];
  }
  GpuLog('I', "vdec: jobs: nodes %lu, submit %lu, ok %lu, start %lu, done %lu, fail %lu, timeout %lu, reject %lu, "
         "nostart %lu, queued %lu, preempt %lu, last 0x%08x",
         (ULONG)Dev->Vid->NodeCount, (ULONG)E0->VidSubmit, (ULONG)E0->VidSubmitOk,
         (ULONG)E0->VidJobStart, (ULONG)E0->VidJobDone, (ULONG)E0->VidJobFail,
         (ULONG)E0->VidTimeout, Reject, NoStart, (ULONG)E0->VidQueueDepth,
         (ULONG)E0->VidPreemptDone, (ULONG)E0->VidLastStatus);
}
