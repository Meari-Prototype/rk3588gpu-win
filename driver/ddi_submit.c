// ddi_submit.c：提交与抢占（原 ddi.c 第 4 节）。SubmitCommandVirtual 按上下文类型分派，PreemptCommand 转 submit.c。
//   挂表与 RkgLog* 包装在 ddi.c。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-FENCE、KMD-SCH-CTX
//
// 主要函数：
//   （唯一的上报路径 RkgNotifyInterrupt 与每节点的上报器 RkgReport* 在 report.c，本文件的抢占应答调 RkgReportPreempted）
//   RkgDxgkSubmitCommandVirtual     分页包同步执行；普通提交转 RkgSubmitUser（Flags.Resubmission 认领被抢占保留的原提交）；
//                                    系统与空上下文的空包按空操作完成；带 Flags.VirtualMachineData 的提交计数（RkgPvNoteSubmit）
//   RkgDxgkPreemptCommand           转 submit.c 的抢占：切下退役表里没完成的项，对仍在执行被切下包的组发 SUSPEND，
//                                    组离槽后才报 DMA_PREEMPTED
#include "ddi_priv.h"         // 本组几份共用的内部声明（句柄 → 上下文、观察日志限频、互调的原型）
#include "video.h"            // GPU_VIDEO 的定义与视频域入口（RkgVidEncResDetach 等提交、复位、上下文的视频一半；
                              //   DestroyProcess 清视频作业的 RkgVidJobPurge）
#include "dispout.h"          // RkgDispIrqInit / RkgDispControlInterrupt（显示中断与 ControlInterrupt）
#include "hwq.h"              // 硬件调度开关 HwSch 的取值归一、特性握手判定与节点元数据的三个位
#include "jobseq.h"           // JsStreamRangeOk：提交核对里命令流范围的 48 位上限

// =====================================================================================================================
// 4. 提交与抢占（SubmitCommandVirtual 按上下文类型分派：分页包在提交线程同步执行，普通提交交 submit.c 的调度，
//    空上下文按序报完成；PreemptCommand 转 submit.c）
// =====================================================================================================================

// 系统上下文空包（ContextSwitch / DmaBufferSize = 0）按空操作完成的次数：计数并入 Dev->Diag.NullSubmits（rk3588gpu.h），
// 不进 0xE01，随每条 'I' 日志与 RkgDiagLogCounters 打出

// 软件调度的分页包（RkgDxgkSubmitCommandVirtual 同步执行）的执行次数，给执行结果那一行限频
static LONG RkgDdiPagingRuns;

// RkgSubmitUser 核对通过的那一行。按提交频率出现：前 32 次 I，之后每 1024 次一行 D，见 rk3588gpu.h 的 GpuLogSampled。
// Nth 是按上下文的 C->Submits（与 RkgSubmitUser 开头那一行的 #Nth 同一个数），所以每个上下文各有前 32 次。
// 单独成函数是为了不让 RkgSubmitUser 的圈复杂度超过 tools/ci/ccn-baseline.txt 登记的上限。
static VOID
RkgSubmitUserLogQueued (_In_ const DXGKARG_SUBMITCOMMANDVIRTUAL *A, _In_ const RKG_SUB_PRIV *S, _In_ uint32_t Class, _In_ LONG Nth)
{
  if (!GpuLogSampled(Nth, 32)) {
    return;
  }
  GpuLog(Nth <= 32 ? 'I' : 'D', "ddi: submit fence %u: %u queue submission(s), q[0] index %u stream %llx+%u flush %x%s (#%ld)",
         A->SubmissionFenceId, S->QueueCount, S->Queues[0].QueueIndex, S->Queues[0].StreamAddr, S->Queues[0].StreamSize,
         S->Queues[0].LatestFlush, (Class == RKG_DISP_SUB_PBLT) ? " (present blt)" :
                                  ((S->Flags & RKG_SUB_F_EMPTY_SYNC) ? " (empty sync)" : ""), Nth);
}

// 普通上下文的提交。D3D 用户态驱动的 RKG_SUB_PRIV 在 pDmaBufferPrivateData **开头**、长度 = DmaBufferUmdPrivateDataSize
// （dxgkrnl 按 ContextInfo.DmaBufferPrivateDataSize 分好缓冲、把用户态驱动的私有数据拷进来）。拷到栈上核（不留指针）：Magic/Version/Flags、
// QueueCount 1..8 且私有数据装得下、每个子队列项（QueueIndex < 组的队列数、LatestFlush bit24..30 = 0、StreamAddr 64 B 对齐与
// StreamSize 8 B 倍数且同为 0 或同非 0、命令流整个落在 48 位 GPU 地址空间里、空流要 F_EMPTY_SYNC）。对不上 → 'W' + STATUS_INVALID_PARAMETER。
// 合格 → submit.c RkgWddmSubmit（建作业与退役表项、HwGate 共享 → SchedLock、入队 / 就地推入、唤醒）。
// FenceGpuVa/FenceValue 忽略（监控栅栏由 GPU 内核驱动写，不由队列写），非 0 记 'W'。上下文上的空包（ContextSwitch / 无 DMA 又无
// 私有数据）按空操作按序完成；带 Present 类标志且无 DMA 或无用户态驱动私有数据的包（dxgkrnl 在 Flip 类 Present 返回成功后提交的）同样按空包完成。
// 分包由 dispout_calc.c 的纯函数 RkgDispCalcSubmitClass 判（四类：空包、用户态普通提交、内核写的呈现记录、分类即拒绝），
// 本函数只按分类结果走。呈现记录是 DxgkDdiPresent 的 GPU 拷贝路线写的 RKG_SUB_PRIV：带 RKG_SUB_F_PRESENT_BLT、
// 用户态段为 0、头就在私有数据缓冲开头；它照同一套校验（长度取内核段）后交 RkgWddmSubmit。
// 计数进停设备的 "present blt submit counts" 行（RKG_DISP.Present.PBltSubmits / PBltNullPkts / PBltBadPkts / PBltPktRejects）。
// 核对通过、交 RkgWddmSubmit 之前的那一行由上面的 RkgSubmitUserLogQueued 写。
static NTSTATUS
RkgSubmitUser (_In_ PGPU_DEVICE Dev, _In_ PRKG_CONTEXT C, _In_ const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  PRKG_ENGINE  Eng = RkgEng(Dev);
  RKG_GROUP   *G = C->Group;
  const UCHAR *Pd = (const UCHAR *)A->pDmaBufferPrivateData;
  ULONG        Umd = A->DmaBufferUmdPrivateDataSize;
  ULONG        Kmd = A->DmaBufferPrivateDataSize;
  ULONG64      Head = 0;
  RKG_DISP_SUB_PACKET Pkt;
  RKG_SUB_PRIV S;
  LONG         Nth = InterlockedIncrement(&C->Submits);
  ULONG        Need;
  ULONG        SubLen;
  ULONG        Allowed;
  ULONG        i;
  NTSTATUS     St;
  uint32_t     Class;
  uint32_t     Reason = RKG_DISP_SUB_R_OK;
  PCSTR        Why = NULL;
  BOOLEAN      Pres = (BOOLEAN)(A->Flags.Present || A->Flags.RedirectedPresent || A->Flags.Flip || A->Flags.FlipWithNoWait);

  if (Pd != NULL && Umd >= sizeof(ULONG64) && Kmd >= sizeof(ULONG64)) {
    RtlCopyMemory(&Head, Pd, sizeof(Head));
  }
  GpuLog(Nth <= 32 ? 'I' : 'D', "ddi: submit fence %u context %p (group %u, #%ld) flags 0x%x dma va %llx size %u; private %p kmd %u umd %u "
         "head %016llx; pid %p", A->SubmissionFenceId, C, (G != NULL) ? G->Handle : 0, Nth, A->Flags.Value, A->DmaBufferVirtualAddress,
         A->DmaBufferSize, Pd, Kmd, Umd, Head, PsGetCurrentProcessId());
  // 把纯函数要用的原值摆好。头的三个字段只在整块放得下固定头时才读，免得越界读私有数据缓冲。
  RtlZeroMemory(&Pkt, sizeof(Pkt));
  Pkt.ContextSwitch = (ULONG)A->Flags.ContextSwitch;
  Pkt.PresentLike   = (ULONG)(Pres ? 1 : 0);
  Pkt.DmaSize       = A->DmaBufferSize;
  Pkt.KmdSize       = Kmd;
  Pkt.UmdSize       = Umd;
  if (Pd != NULL && Kmd >= (ULONG)FIELD_OFFSET(RKG_SUB_PRIV, Queues)) {
    const RKG_SUB_PRIV *H = (const RKG_SUB_PRIV *)Pd;

    Pkt.PrivMagic   = H->Magic;
    Pkt.PrivVersion = H->Version;
    Pkt.PrivFlags   = H->Flags;
  }
  Class = RkgDispCalcSubmitClass(&Pkt, &Reason);
  if (Pres) {
    LONG PNth;                                       // Flip 类 Present 返回成功后每帧一条，限频（前 16 + 每 256）

    if (RkgObs(RKG_OBS_PRESENT_FLAGS, &PNth)) {
      GpuLog('W', "ddi: submit #%ld fence %u context %p: present/flip flags 0x%x on a render-only adapter (handled as %s)",
             PNth, A->SubmissionFenceId, C, A->Flags.Value, RkgDispCalcSubmitClassName(Class));
    }
  }

  // 带 Present 类标志、又没有可执行的呈现记录（或没有 DMA）的包只能来自 dxgkrnl 的 Present 路——本 GPU 内核驱动的
  // DxgkDdiPresent 只在 GPU 拷贝路线写 DMA 与私有数据（那时头是 RKG_SUB_PRIV 且带新标志），其余情况一字节都不写
  // （RkgDxgkPresentStub）。dxgkrnl 对 0 字节 Present DMA 只记 triage、仍然提交（反汇编 DXGCONTEXT::SubmitPresentWithDmaBuffer）。
  // 这类包没进私有数据校验，一律按空包按序完成；落进 RKG_SUB_PRIV 校验会返回 INVALID_PARAMETER、fence 不退役 → TDR。
  // D3D 用户态驱动自己的提交不带这些标志。
  if (Class == RKG_DISP_SUB_NULL) {
    if (Pres && Dev->Disp != NULL) {
      InterlockedIncrement(&Dev->Disp->Present.PBltNullPkts);
      // Present 包带了 DMA 却没有可认的记录：写了 DMA 却没认出记录，要么头不是 RKG_SUB_PRIV，要么没有新标志。
      // 这类包不进环（按空包完成），前 4 次逐条写原因，之后每 256 次一条，计数一直在。
      if (A->DmaBufferSize != 0 && Umd == 0) {
        LONG Bad = InterlockedIncrement(&Dev->Disp->Present.PBltBadPkts);

        if (Bad <= 4 || (Bad % 256) == 0) {
          GpuLog('W', "ddi: submit fence %u context %p: present package has dma %u but no present blt record "
                 "(magic %08x version %u flags %x kmd %u umd %u): completed as a null package",
                 A->SubmissionFenceId, C, A->DmaBufferSize, Pkt.PrivMagic, Pkt.PrivVersion, Pkt.PrivFlags, Kmd, Umd);
        }
      }
    }
    // 空包：没有要执行的东西，按序完成（与分页包同一条退役表）。旧组在可恢复冷路径里丢了上下文时，
    // 这一项改报冷丢失故障——不执行、仍按序登记，提交照旧返回成功。
    RkgLockAcquire(&Dev->PagingLock);
    if (G != NULL && G->ColdLost) {
      RkgRetireColdLostNow(Dev, A->SubmissionFenceId, G, "null(user)");
    } else {
      RkgRetireCompleteNow(Dev, A->SubmissionFenceId, "null(user)");
    }
    RkgLockRelease(&Dev->PagingLock);
    InterlockedIncrement(&Eng->WStat.NullUser);
    GpuLog(Nth <= 32 ? 'I' : 'D', "ddi: submit fence %u context %p: null submission (context switch %u, dma %u, umd %u): %s",
           A->SubmissionFenceId, C, (ULONG)A->Flags.ContextSwitch, A->DmaBufferSize, Umd,
           (G != NULL && G->ColdLost) ? "context lost in the cold power cycle, reported as a fault"
                                      : "no-op, retired in order");   /* 级别按前 32 次 I、之后 D（Flip 空包每帧一条） */
    return STATUS_SUCCESS;
  }
  if (Class == RKG_DISP_SUB_REJECT) {
    // 记录自身的标志或版本自相矛盾：拒绝并写原因（对象是这次提交，字段是头里的三个值与两个长度）。
    // 每次帧都会被拒时按前 4 次逐条、之后每 256 次一条，计数一直在。
    LONG Rej = 0;

    if (Dev->Disp != NULL) {
      Rej = InterlockedIncrement(&Dev->Disp->Present.PBltPktRejects);
    }
    InterlockedIncrement(&Eng->WStat.SubmitRejected);
    if (Dev->Disp == NULL || Rej <= 4 || (Rej % 256) == 0) {
      GpuLog('W', "ddi: submit fence %u context %p: present blt record refused: %s (magic %08x version %u flags %x; "
             "dma %u kmd %u umd %u) -> STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C, RkgDispCalcSubmitReasonName(Reason),
             Pkt.PrivMagic, Pkt.PrivVersion, Pkt.PrivFlags, A->DmaBufferSize, Kmd, Umd);
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 呈现记录在内核段（Present 时由内核写在缓冲开头），其余提交的 RKG_SUB_PRIV 在用户态段。
  if (Class == RKG_DISP_SUB_PBLT) {
    SubLen  = Kmd;
    Allowed = RKG_SUB_F_EMPTY_SYNC | RKG_SUB_F_PRESENT_BLT;   // 记录带 bit1；空流同步位由下面按项核
  } else {
    SubLen  = Umd;
    Allowed = RKG_SUB_F_EMPTY_SYNC;
  }
  RtlZeroMemory(&S, sizeof(S));
  if (G == NULL) {
    Why = "context has no group";
  } else if (Pd == NULL || SubLen < (ULONG)FIELD_OFFSET(RKG_SUB_PRIV, Queues) || SubLen > Kmd) {
    Why = "private data missing / shorter than the RKG_SUB_PRIV header / UMD size above the buffer size";
  } else {
    RtlCopyMemory(&S, Pd, min(SubLen, (ULONG)sizeof(S)));
    Need = (ULONG)FIELD_OFFSET(RKG_SUB_PRIV, Queues) + S.QueueCount * (ULONG)sizeof(RKG_SUB_QUEUE);
    if (S.Magic != RKG_SUB_PRIV_MAGIC || S.Version != RKG_SUB_PRIV_VERSION || (S.Flags & ~Allowed) != 0) {
      Why = "bad magic / version / flags";
    } else if (S.QueueCount == 0 || S.QueueCount > RKG_MAX_CS_PER_CSG || SubLen < Need) {
      Why = "QueueCount out of range or UMD private data too short for it";
    } else {
      for (i = 0; i < S.QueueCount && Why == NULL; i++) {
        const RKG_SUB_QUEUE *Q = &S.Queues[i];

        if (Q->QueueIndex >= G->QueueCount) {
          Why = "QueueIndex >= the context's QueueCount";
        } else if (Q->LatestFlush & 0x7F000000u) {
          Why = "LatestFlush bits 24..30 set";
        } else if ((Q->StreamSize == 0) != (Q->StreamAddr == 0)) {
          Why = "StreamAddr / StreamSize: one is 0, the other is not";
        } else if ((Q->StreamAddr & 63) || (Q->StreamSize & 7)) {
          Why = "StreamAddr not 64-byte aligned or StreamSize not a multiple of 8";
        } else if (!JsStreamRangeOk(Q->StreamAddr, Q->StreamSize)) {
          Why = "StreamAddr / StreamSize: the stream does not fit in the 48-bit GPU address space";
        } else if (Q->StreamSize == 0 && (S.Flags & RKG_SUB_F_EMPTY_SYNC) == 0) {
          Why = "empty stream without RKG_SUB_F_EMPTY_SYNC";
        } else if (Q->FenceGpuVa != 0 || Q->FenceValue != 0) {
          LONG FNth;

          if (RkgObs(RKG_OBS_SUB_FENCE, &FNth)) {    // 每个提交都可能带：限频，行里 #N = 累计次数
            GpuLog('W', "ddi: submit fence %u queue %u: FenceGpuVa %llx / FenceValue %llu ignored (monitored fences are "
                   "signalled by the kernel, not by the queue) #%ld", A->SubmissionFenceId, i, Q->FenceGpuVa, Q->FenceValue,
                   FNth);
          }
        }
      }
    }
  }
  if (Why != NULL) {
    InterlockedIncrement(&Eng->WStat.SubmitRejected);
    GpuLog('W', "ddi: submit fence %u context %p: %s (magic %08x version %u flags %x queues %u; kmd %u umd %u) -> "
           "STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C, Why, S.Magic, S.Version, S.Flags, S.QueueCount, Kmd, Umd);
    return STATUS_INVALID_PARAMETER;
  }
  RkgSubmitUserLogQueued(A, &S, Class, Nth);       // 按提交频率出现，每个上下文前 32 次与每 1024 次一行（见该函数）
  St = RkgWddmSubmit(Dev, G, &S, A->SubmissionFenceId, (BOOLEAN)A->Flags.Resubmission);   // 重提交先认领保留的原提交
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "ddi: submit fence %u context %p: queueing failed 0x%08x (nothing registered)", A->SubmissionFenceId, C, St);
  } else if (Class == RKG_DISP_SUB_PBLT && Dev->Disp != NULL) {
    InterlockedIncrement(&Dev->Disp->Present.PBltSubmits);   // 呈现记录成功入队的次数
  }
  return St;
}

// 空上下文上的提交——不上 GPU；与分页包 / 空包同一条路（PagingLock → RkgRetireCompleteNow → RetireLock：表空当场报，
// 否则登记"已完成"项压在更早的未完成提交后面、只报连续完成段）。私有数据前 32 字节先拷出（完成后 dxgkrnl 可能回收），日志按 RkgObs 限频。
// 私有数据里的 'DBLT' 记录与随后的写栅栏记录交 GDI 队列同一个执行端（RkgHwqExecGdiRecord）：执行条件只看私有数据，
// 不看 DmaBufferSize（Present 不写 DMA 时系统的空提交 DmaBufferSize = 0）。
static NTSTATUS
RkgSubmitNull (_In_ PGPU_DEVICE Dev, _In_ PRKG_CONTEXT C, _In_ const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  ULONG64  Head[4] = { 0 };                          // 4 个小端 u64，同 RkgSubmitUser 的 head 打法
  LONG     Mine = InterlockedIncrement(&C->Submits);
  LONG     Nth;
  uint32_t Plan = RKG_HWQ_GDI_NOP;
  ULONG    Executed;

  if (A->pDmaBufferPrivateData != NULL) {
    RtlCopyMemory(Head, A->pDmaBufferPrivateData, min(A->DmaBufferPrivateDataSize, (UINT)sizeof(Head)));
  }
  RkgLockAcquire(&Dev->PagingLock);
  /* 这个空上下文此前提交的呈现都已按序处理完（同一个 PagingLock + 退役表顺序），此刻用 CPU 做拷贝/填充不会盖掉更早的
     目的写入；先执行，再登记 DMA_COMPLETED（RkgRetireCompleteNow）。执行失败不改提交结果（DMA 已提交，返回失败会让
     VidSch 卡住），执行端只计 PresentReject 并记日志。 */
  Executed = RkgHwqExecGdiRecord(Dev, C, "null context", A->pDmaBufferPrivateData, A->DmaBufferPrivateDataSize,
                                 A->SubmissionFenceId, &Plan);
  RkgRetireCompleteNow(Dev, A->SubmissionFenceId, "null(gdi)");
  RkgLockRelease(&Dev->PagingLock);
  InterlockedIncrement(&RkgEng(Dev)->WStat.NullCtxSubmits);
  if (RkgObs(RKG_OBS_NULLSUBMIT, &Nth)) {
    GpuLog('I', "ddi: null submit #%ld fence %u context %p (#%ld) flags 0x%x dma va %llx size %u; private %u (umd %u) head %016llx "
           "%016llx %016llx %016llx; vidpn %u pid %p: %s, retired in order", Nth, A->SubmissionFenceId, C, Mine, A->Flags.Value,
           A->DmaBufferVirtualAddress, A->DmaBufferSize, A->DmaBufferPrivateDataSize, A->DmaBufferUmdPrivateDataSize, Head[0], Head[1],
           Head[2], Head[3], A->VidPnSourceId, PsGetCurrentProcessId(),
           (Executed != 0) ? "blt/fill record executed" : (Plan == RKG_HWQ_GDI_NOP) ? "no-op" : "blt/fill record not executed");
  }
  return STATUS_SUCCESS;
}

/* 半虚拟化提交的观测——带 Flags.VirtualMachineData 的提交计入 Eng->Pv.SubmitCount，第一次另记一行（上下文与
 * DMA 长度），之后只计数（同一个原因只写第一次）。开关关时系统不会带这一位（它不把本适配器
 * 当可半虚拟化的适配器），所以缺省路径上这一行不出现。判定用整 Flags.Value 的形式
 * （vmpolicy.h 的 RkgPvSubmitFlagsVirtual，位 0x100 [SDK: shared/d3dkmddi.h 的 DXGK_SUBMITCOMMANDFLAGS]）。 */
static VOID
RkgPvNoteSubmit (PGPU_DEVICE Dev, IN_CONST_PDXGKARG_SUBMITCOMMANDVIRTUAL A)
{
  PRKG_ENGINE  Eng = RkgEng(Dev);
  RKG_PV_OBS  *O;
  ULONG        Old;
  LONG         Nth;

  if (Eng == NULL || A == NULL || !RkgPvSubmitFlagsVirtual(A->Flags.Value)) {
    return;
  }
  O = &Eng->Pv;
  Old = (ULONG)InterlockedOr(&O->SubmitSeen, 1L);
  Nth = InterlockedIncrement(&O->SubmitCount);
  if (RkgPvFirstLog((int32_t)Old, 0)) {
    GpuLog('I', "ddi: virtual machine submission #%ld fence %u context %p flags 0x%x dma %u bytes (private %u, umd %u); "
           "later submissions with VirtualMachineData are only counted", Nth, A->SubmissionFenceId, A->hContext,
           A->Flags.Value, A->DmaBufferSize, A->DmaBufferPrivateDataSize, A->DmaBufferUmdPrivateDataSize);
  }
}

/* 分页提交（Flags.Paging）到达非系统上下文时记一行：上下文、种类（普通 / 空 / 视频）、建上下文的标志与这次提交的标志、
   栅栏号与长度。只记录、不拒绝，供上板确认"分页提交只发给系统上下文"之后再定是否拒绝。 */
static VOID
RkgPagingNoteContext (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  static volatile LONG Unknown;                      // 句柄不是本适配器上下文的次数
  PRKG_CONTEXT         C = RkgContextFromHandle(A->hContext);
  LONG                 Nth;

  if (C != NULL && C->Dev == Dev) {
    if (C->System || InterlockedCompareExchange(&C->PagingNoted, 1, 0) != 0) {
      return;
    }
    GpuLog('W', "ddi: paging submission fence %u on a non-system context %p (kind %s, create flags 0x%x, group %u, rt "
           "context %p): submit flags 0x%x dma %u private %u; executed as paging, not refused (written once per context)",
           A->SubmissionFenceId, C, C->Null ? "null" : (C->Video ? "video" : "user"), C->CreateFlags,
           (C->Group != NULL) ? C->Group->Handle : 0u, C->hRtContext, A->Flags.Value, A->DmaBufferSize,
           A->DmaBufferPrivateDataSize);
    return;
  }
  Nth = InterlockedIncrement(&Unknown);
  if (Nth == 1) {
    GpuLog('W', "ddi: paging submission fence %u on context handle %p that is not a context of this adapter: submit flags 0x%x "
           "dma %u private %u; executed as paging, not refused (later ones only counted)", A->SubmissionFenceId, A->hContext,
           A->Flags.Value, A->DmaBufferSize, A->DmaBufferPrivateDataSize);
  }
}

/* d3dkmddi.h 的 DXGKDDI_SUBMITCOMMANDVIRTUAL（PASSIVE）。普通上下文的提交走 RkgSubmitUser；分页包 / 系统上下文空包在 PagingLock 下同步执行，
   但不当场直报 DMA_COMPLETED——执行完登记退役表、按"连续完成的最大 fence"报（RkgRetireCompleteNow；没有未完成的普通提交时与逐包直报等价） */
NTSTATUS APIENTRY RkgDxgkSubmitCommandVirtual(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SUBMITCOMMANDVIRTUAL pSubmitCommand)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    PUCHAR      P;
    ULONG       Left;
    ULONG       N;
    ULONG       i;
    ULONG       Done = 0;
    ULONG       Rejected = 0;
    ULONG       Stale = 0;                                              /* TLB 失效没做成的记录数（RKG_PG_ST_WAIT_RESET） */
    LONG        Run;                                                    /* 分页包的累计执行次数（RkgDdiPagingRuns） */
    NTSTATUS    St;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_SUBMITCOMMANDVIRTUAL);                 /* 每个入口先计数 */
    if (pSubmitCommand == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgPvNoteSubmit(Dev, pSubmitCommand);                               /* 虚拟机提交只记第一次，之后只计数 */
    /* 视频上下文（节点 1）的提交走 vdec.c 的 RkgVidSubmit——校验、入队、启动。视频单元没有命令处理器、
       不建组（C->Group 为 NULL），所以不能落到下面的 3D 路径上。判据是上下文的 Video 字段，分页包也一并交给它拒绝
       （视频上下文从来没有分页记录）。 */
    {
        PRKG_CONTEXT VC = RkgContextFromHandle(pSubmitCommand->hContext);

        if (VC != NULL && VC->Dev == Dev && VC->Video) {
            return RkgVidSubmit(Dev, VC, pSubmitCommand);
        }
    }
    if (!pSubmitCommand->Flags.Paging) {
        /* 系统上下文上的空包（ContextSwitch = 1 或 DmaBufferSize = 0：VidSch 切到空上下文等）按空操作：
           没有要执行的东西，在 PagingLock 下按分页包同一序列登记退役表并按序上报 DMA_COMPLETED、返回 SUCCESS、计数 + 'I' 日志。
           返回 NOT_SUPPORTED 对 VidSch 可能是致命的（TDR/0x119）。 */
        PRKG_CONTEXT C = RkgContextFromHandle(pSubmitCommand->hContext);

        if (C != NULL && C->Dev == Dev && C->System &&
            (pSubmitCommand->Flags.ContextSwitch || pSubmitCommand->DmaBufferSize == 0)) {
            LONG Nth;

            RkgLockAcquire(&Dev->PagingLock);
            RkgRetireCompleteNow(Dev, pSubmitCommand->SubmissionFenceId, "null(system)");   /* 登记退役表、按序报 */
            RkgLockRelease(&Dev->PagingLock);
            Nth = InterlockedIncrement(&Dev->Diag.NullSubmits);   /* 并入 RKG_DIAG 的计数 */
            GpuLog('I', "ddi: submit fence %u context %p flags 0x%x dma %u bytes: null submission #%ld on the system context "
                   "(context switch %u): no-op, retired in order", pSubmitCommand->SubmissionFenceId,
                   pSubmitCommand->hContext, pSubmitCommand->Flags.Value, pSubmitCommand->DmaBufferSize, Nth,
                   (ULONG)pSubmitCommand->Flags.ContextSwitch);
            return STATUS_SUCCESS;
        }
        if (C != NULL && C->Dev == Dev && !C->System) {               /* 普通上下文；空上下文 */
            return C->Null ? RkgSubmitNull(Dev, C, pSubmitCommand) : RkgSubmitUser(Dev, C, pSubmitCommand);
        }
        /* 其余非分页提交（系统上下文上的非空包、不认识的上下文）仍 NOT_SUPPORTED；'W' 日志带 Flags.Value 与 DmaBufferSize */
        GpuLog('W', "ddi: submit fence %u context %p%s flags 0x%x dma %u bytes: non-paging submission on the system / an unknown "
               "context, STATUS_NOT_SUPPORTED", pSubmitCommand->SubmissionFenceId, pSubmitCommand->hContext,
               (C != NULL) ? "" : " (unknown context)", pSubmitCommand->Flags.Value, pSubmitCommand->DmaBufferSize);
        return STATUS_NOT_SUPPORTED;
    }

    /* 分页提交按约定只发给系统上下文，但 SDK 与文档都没有写明（未查明）；先记下实际到达的上下文，不拒绝：贸然拒绝会
       停住分页。每个上下文只写一行（上下文对象上的标志）；句柄不是本适配器的上下文时按全局计数只写第一次。 */
    RkgPagingNoteContext(Dev, pSubmitCommand);
    /* 记录条数 = DmaBufferSize / 8；记录在私有数据里首尾相接，步进 = FIELD_OFFSET(Pte) + DataBytes；
       累计步进不超过 DmaBufferPrivateDataSize；RkgPagingExecute 的返回值只记日志、继续执行并仍然按序完成。
       例外：有记录返回 RKG_PG_ST_WAIT_RESET（页表已写、TLB 失效没做成）时，整个分页包压到 GPU 复位之后再报完成
       （RkgRetireHoldForReset；理由见 wddmif.h 该码的说明） */
    RkgLockAcquire(&Dev->PagingLock);
    /* 中途抢占的切点之后已同步执行过的分页包，VidSch 带 Resubmission 重提交时不再执行（重放会盖掉之后的包已写的结果） */
    if (RkgRetirePagingResubmit(Dev, pSubmitCommand->SubmissionFenceId, (BOOLEAN)pSubmitCommand->Flags.Resubmission)) {
        /* 不执行这一包，此后也不再执行（栅栏随认领登记为已完成）：按令牌结束它的记录锁住的页表页。认领的是首次提交时
           已逐条执行过的包，令牌都已结束，通常是无操作（判据与各调用点的结论见 paging.c 第 2.9 节节首） */
        (VOID)RkgPagingDropRecords(Dev, pSubmitCommand->pDmaBufferPrivateData, pSubmitCommand->DmaBufferPrivateDataSize,
                                   pSubmitCommand->DmaBufferSize);
        RkgLockRelease(&Dev->PagingLock);
        return STATUS_SUCCESS;
    }
    N = pSubmitCommand->DmaBufferSize / RKG_PAGING_DMA_TOKEN_BYTES;
    P = (PUCHAR)pSubmitCommand->pDmaBufferPrivateData;
    Left = (P != NULL) ? pSubmitCommand->DmaBufferPrivateDataSize : 0;
    for (i = 0; i < N; i++) {
        const RKG_PAGING_REC *Rec = (const RKG_PAGING_REC *)P;
        ULONG                 Bytes;

        /* 记录头字节数与步进都取 wddmif.h 的宏，与 paging.c 生产端同一份定义 */
        if (Left < RKG_PAGING_REC_HDR_BYTES || Rec->DataBytes > Left - RKG_PAGING_REC_HDR_BYTES) {
            GpuLog('E', "ddi: paging fence %u: record %u/%u runs past the private data (%u bytes left): rest skipped",
                   pSubmitCommand->SubmissionFenceId, i, N, Left);
            /* 剩下的记录定位不到：RkgPagingDropRecords 会停在同一条检查上、一把锁也结束不了，所以不调；它们的令牌由设备
               停止时的 RkgPagingPtLocksDrain 收回（paging.c 第 2.9 节节首） */
            break;
        }
        Bytes = RKG_PAGING_REC_BYTES(Rec);
        St = RkgPagingExecute(Dev, Rec);
        if (St == RKG_PG_ST_WAIT_RESET) {
            Stale++;
        } else if (!NT_SUCCESS(St)) {
            Rejected++;
            GpuLog('W', "ddi: paging fence %u: record %u op %u rejected 0x%08x (continuing)", pSubmitCommand->SubmissionFenceId,
                   i, Rec->Op, St);
        }
        Done++;
        P += Bytes;
        Left -= Bytes;
    }
    if (Stale != 0) {
        RkgRetireHoldForReset(Dev, pSubmitCommand->SubmissionFenceId, Stale);   /* 不报完成，等复位清表 */
    } else {
        RkgRetireCompleteNow(Dev, pSubmitCommand->SubmissionFenceId, "paging"); /* 登记退役表、按序报 */
    }
    RkgLockRelease(&Dev->PagingLock);
    /* 按提交频率出现，首次与每 1024 次一行，见 rk3588gpu.h 的 GpuLogSampled。执行数不等于记录数、有拒绝、有 TLB 失效
       没做成、重提交的照常每次写；行尾 paging run #n 是累计执行次数。 */
    Run = InterlockedIncrement(&RkgDdiPagingRuns);
    if (Done != N || Rejected != 0 || Stale != 0 || pSubmitCommand->Flags.Resubmission || GpuLogSampled(Run, 1)) {
        GpuLog('D', "ddi: paging fence %u: %u/%u record(s) executed, %u rejected, %u left the TLB stale%s (paging run #%ld)",
               pSubmitCommand->SubmissionFenceId, Done, N, Rejected, Stale,
               pSubmitCommand->Flags.Resubmission ? " (resubmission)" : "", Run);
    }
    return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_PREEMPTCOMMAND（头注 DISPATCH_LEVEL；LowIrqlPreemptCommand=1 时系统在低 IRQL 调）。≤ DISPATCH。
   按节点序分派（wddmif.h 的 RkgPreemptRoute），应答一律经该节点的上报器（RkgReportPreempted），载荷属于请求所在的节点：
   - 节点 0：调度线程在运行时只做原子操作（记 PreemptionFenceId、置请求位、唤醒调度线程）。调度线程切下没完成的包扣在
     所属组上，对仍在执行被切下包的组发 CSG SUSPEND，这些组都离槽后报 DMA_PREEMPTED（submit.c 的 RkgSchedPreemptRequest /
     RkgSchedPreemptTake / RkgRetireAdvanceLocked）。没有调度线程（引擎 OFF）时节点上不可能有未完成包，在 RetireLock 下当场应答。
   - 节点 1～3（视频）：交 vid_mcore.c 的 RkgVidPreempt，按节点表取该节点的视频引擎。
   - 其余节点序：不是报给系统的节点，返回 STATUS_INVALID_PARAMETER，第一次写出节点序与节点数，之后计数。 */
static volatile LONG RkgPreemptBadNode;

NTSTATUS APIENTRY RkgDxgkPreemptCommand(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_PREEMPTCOMMAND pPreemptCommand)
{
    PGPU_DEVICE                     Dev = (PGPU_DEVICE)hAdapter;
    PRKG_ENGINE                     Eng;
    UINT                            Node;
    UINT                            Nodes;
    UINT                            Last = 0;
    KIRQL                           Irql = PASSIVE_LEVEL;

    if (Dev == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_PREEMPTCOMMAND);                 /* 每个入口先计数 */
    if (pPreemptCommand == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    Node = pPreemptCommand->NodeOrdinal;
    Nodes = (UINT)Dev->Vid->NodeCount;
    switch (RkgPreemptRoute(Node, Nodes)) {
    case RKG_PREEMPT_ROUTE_VIDEO:
        return RkgVidPreempt(Dev, Node, pPreemptCommand->PreemptionFenceId, pPreemptCommand->EngineOrdinal);
    case RKG_PREEMPT_ROUTE_3D:
        break;
    default:
        if (InterlockedIncrement(&RkgPreemptBadNode) == 1) {
            GpuLog('W', "ddi: preempt fence %u refused: field NodeOrdinal %u is not a reported node (node count %u) -> "
                   "STATUS_INVALID_PARAMETER; later occurrences of this reason are only counted",
                   pPreemptCommand->PreemptionFenceId, Node, Nodes);
        }
        return STATUS_INVALID_PARAMETER;
    }
    Eng = Dev->Eng;
    if (Eng != NULL && Eng->SchedThread != NULL && Eng->State != RKGPU_ENGINE_OFF) {
        // 记 fence、计数、请求位与唤醒收在 submit.c 一处做，连带记下当前 PreemptGen。
        // 单引擎复位会让 PreemptGen 加一；直接写这三个字段的请求在取请求处会被当成过期的丢掉。
        RkgSchedPreemptRequest(Eng, pPreemptCommand->PreemptionFenceId);
        GpuLog('I', "ddi: preempt fence %u node 0: request handed to the scheduler", pPreemptCommand->PreemptionFenceId);
        return STATUS_SUCCESS;
    }
    if (Eng != NULL) {
        KeAcquireSpinLock(&Eng->RetireLock, &Irql);
        if (Eng->SuspendResetPending) {
            KeReleaseSpinLock(&Eng->RetireLock, Irql);
            return STATUS_SUCCESS;                   /* 引擎切换状态不解除挂起超时留下的复位等待 */
        }
    }
    (VOID)RkgReportPreempted(Dev, 0u, pPreemptCommand->PreemptionFenceId, &Last);
    if (Eng != NULL) {
        KeReleaseSpinLock(&Eng->RetireLock, Irql);
    }
    GpuLog('I', "ddi: preempt fence %u node 0: engine not running, nothing in flight; DMA_PREEMPTED now (last completed %u)",
           pPreemptCommand->PreemptionFenceId, Last);
    return STATUS_SUCCESS;                           /* 没有未完成包，当场应答成功 */
}
