/*
 * vdecprobe_vlunit.h：VDPU121（单元 4）与 rkjpegd（单元 5）两个单元的直接提交公共段，-vp8 与 -jpeg 两组共用。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 这两个单元各有自己的视频节点，节点序不固定（按开关与启动时的引擎集合排），由 Escape 0xE08 VIDEO_STATE 的
 * LegNode、JpgNode 给出（0 = 这次启动没有为它报节点）；本段另按 KMTQAITYPE_NODEMETADATA 核对该节点的名字是
 * "VDPU121" 或 "RKJPEGD"。组开始时在该节点上建一个视频上下文（私有数据的 Unit 写单元号 4 或 5），把 A->hContext
 * 换过去：VidSubmit 与栅栏信号都落在这个上下文上，组结束时换回节点 1 的上下文（与 -av1 组的节点 2 同一做法）。
 *
 * 一帧的判据与节点 1 的五条相同：提交返回成功、5 秒内等到监视栅栏、作业计数符合完成、输出与期望相同、护栏页不变。
 * 计数取 0xE08 里本单元那一段（版本 5 起追加）：Done 加 1，Fail、Timeout 不变，Last（本单元最近一次判过的状态读数）
 * 有完成位、没有错误位。VDPU121 的状态是寄存器 55（0x0DC）：完成 bit4，错误 bit5、6、8、12、13；rkjpegd 的状态是
 * 0x004：完成 bit9，错误 bit10～13（依据：驱动 driver/video_v121_calc.h 与 video_jpgd_calc.h 的 JOB_DONE_BIT、
 * JOB_ERR_MASK，探针本地固化同值）。输出与护栏由各组自己判。
 *
 * 本文件是 vdecprobe.c 的一部分：在 vdecprobe_dec.h、vdecprobe_av1dec.h 之后包含，直接用其中的 VpdBlockCreate、
 * VpdBlockDestroy、VpdReservation、VpdFenceWait、VpdJobLine 与 vdecprobe_kmt.h 的 VideoState、QueryNode、VidSubmit、
 * StepRead、Info 与 vdecprobe_fault.h 的 VpDeviceRebuild。不单独编译，没有纯逻辑段。
 */
#ifndef VDECPROBE_VLUNIT_H
#define VDECPROBE_VLUNIT_H

#define VPU_V121_DONE_BIT   0x00000010u   /* VDPU121 寄存器 55 bit4：作业完成 */
#define VPU_V121_ERR_MASK   0x00003160u   /* bit5、6、8、12、13：四种错误与硬件超时 */
#define VPU_JPGD_DONE_BIT   0x00000200u   /* rkjpegd 0x004 bit9：作业完成 */
#define VPU_JPGD_ERR_MASK   0x00003C00u   /* bit10～13：四种错误 */
#define VPU_LABEL_AUX       0x56530006ull /* 分配标签：每帧的辅助块（VP8 概率表、JPEG 表缓冲） */
#define VPU_LABEL_SEGMAP    0x56530007ull /* 分配标签：VP8 的分段图 */
#define VPU_LABEL_OUTPUT    0x56530008ull /* 分配标签：JPEG 的输出 */

/* 0xE08 里一个单元的读数。Have 为 0 时本次没读到，或驱动回的结构短于版本 5（没有这两段）。 */
typedef struct {
  int      Have;
  uint32_t Submit;
  uint32_t Done;
  uint32_t Fail;
  uint32_t Timeout;
  uint32_t Reject;
  uint32_t Fault;
  uint32_t Last;
  uint32_t Node;
} VPU_COUNT;

/* 一个单元在本组里的上下文与监视栅栏。Node1 是组开始时节点 1 的上下文，组结束时还给 A->hContext。 */
typedef struct {
  uint16_t           Unit;          /* RKG_VID_SUB_UNIT_VDPU121 或 RKG_VID_SUB_UNIT_RKJPEGD */
  const char        *Name;          /* 节点名："VDPU121" 或 "RKJPEGD" */
  UINT               Node;          /* 节点序（0xE08 的 LegNode 或 JpgNode） */
  D3DKMT_HANDLE      Node1;
  D3DKMT_HANDLE      Ctx;
  D3DKMT_HANDLE      hFence;
  volatile UINT64   *FenceCpu;
  UINT64             FenceValue;
  uint64_t           ResvStart;
  uint64_t           ResvSize;
  UINT64             MinAddress;
} VPU_UNIT;

/* 从 0xE08 的读数取本单元的一段。 */
static void
VpuCountOf (const rkgpu_video_state *St, uint16_t Unit, VPU_COUNT *C)
{
  memset (C, 0, sizeof (*C));
  if (St->Size < RKGPU_VIDEO_STATE_SIZE_V5) {
    return;
  }
  C->Have = 1;
  if (Unit == RKG_VID_SUB_UNIT_VDPU121) {
    C->Submit = St->LegSubmit;
    C->Done = St->LegDone;
    C->Fail = St->LegFail;
    C->Timeout = St->LegTimeout;
    C->Reject = St->LegReject;
    C->Fault = St->LegFault;
    C->Last = St->LegLast;
    C->Node = St->LegNode;
  } else {
    C->Submit = St->JpgSubmit;
    C->Done = St->JpgDone;
    C->Fail = St->JpgFail;
    C->Timeout = St->JpgTimeout;
    C->Reject = St->JpgReject;
    C->Fault = St->JpgFault;
    C->Last = St->JpgLast;
    C->Node = St->JpgNode;
  }
}

/* 读一次 0xE08 并取本单元的一段。回 1 = 读到且结构含这一段。 */
static int
VpuCountRead (APP *A, uint16_t Unit, VPU_COUNT *C)
{
  rkgpu_video_state St;

  memset (C, 0, sizeof (*C));
  if (VideoState (A, &St, NULL, NULL) == 0) {
    return 0;
  }
  VpuCountOf (&St, Unit, C);
  return C->Have;
}

/* 判据的第三条：两次读数都有，Done 正好加 1，Fail、Timeout 不变，Last 有完成位、没有错误位。 */
static int
VpuStateOk (uint16_t Unit, const VPU_COUNT *B, const VPU_COUNT *Af)
{
  uint32_t DoneBit = (Unit == RKG_VID_SUB_UNIT_VDPU121) ? VPU_V121_DONE_BIT : VPU_JPGD_DONE_BIT;
  uint32_t ErrMask = (Unit == RKG_VID_SUB_UNIT_VDPU121) ? VPU_V121_ERR_MASK : VPU_JPGD_ERR_MASK;

  if ((B->Have == 0) || (Af->Have == 0)) {
    return 0;
  }
  if (((uint32_t)(Af->Done - B->Done) != 1u) || (Af->Fail != B->Fail) || (Af->Timeout != B->Timeout)) {
    return 0;
  }
  return (((Af->Last & DoneBit) != 0u) && ((Af->Last & ErrMask) == 0u)) ? 1 : 0;
}

/* 在 U->Node 上建视频上下文（Unit = U->Unit）。EngineAffinity 先 1，回 INVALID_PARAMETER 时换 0 再试一次，
   与节点 1、节点 2 的建法相同。 */
static NTSTATUS
VpuCtxCreate (APP *A, VPU_UNIT *U)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1;

  U->Ctx = 0;
  memset (&Cp, 0, sizeof (Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = U->Unit;
  Cp.Flags = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset (&Cc, 0, sizeof (Cc));
    Cc.hDevice = A->hDevice;
    Cc.NodeOrdinal = U->Node;
    Cc.EngineAffinity = Aff;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof (Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual (&Cc);
    if ((Nt == (NTSTATUS)0xC000000DL) && (Aff == 1)) {
      Aff = 0;
      continue;
    }
    break;
  }
  if ((Nt == 0) && (Cc.hContext != 0)) {
    U->Ctx = Cc.hContext;
  }
  return Nt;
}

/* 建本单元的监视栅栏（GPU 可访问，作业完成由本单元的上下文信号）。 */
static int
VpuFenceCreate (APP *A, VPU_UNIT *U)
{
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  NTSTATUS                            Nt;

  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    Info ("%s: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X", U->Name, NtStr (Nt),
          (unsigned)Cf.hSyncObject);
    return 0;
  }
  U->hFence = Cf.hSyncObject;
  U->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  U->FenceValue = 0u;
  return 1;
}

static void
VpuFenceDestroy (VPU_UNIT *U)
{
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;

  if (U->hFence != 0) {
    memset (&Ds, 0, sizeof (Ds));
    Ds.hSyncObject = U->hFence;
    (void)D3DKMTDestroySynchronizationObject (&Ds);
  }
  U->hFence = 0;
  U->FenceCpu = NULL;
}

static void
VpuCtxDestroy (VPU_UNIT *U)
{
  D3DKMT_DESTROYCONTEXT Dc;

  if (U->Ctx != 0) {
    memset (&Dc, 0, sizeof (Dc));
    Dc.hContext = U->Ctx;
    (void)D3DKMTDestroyContext (&Dc);
  }
  U->Ctx = 0;
}

/* 组开始：读 0xE08 取节点序，核对节点名，建上下文与栅栏，读预留区，把 A->hContext 换到本单元。
   失败时 *Why 写一句原因（组用它写每一项的 FAIL），回 0；成功回 1。 */
static int
VpuBegin (APP *A, VPU_UNIT *U, uint16_t Unit, const char *Name, char *Why, size_t Cap)
{
  rkgpu_video_state St;
  VPU_COUNT         C;
  NTSTATUS          E08Nt = 0;
  int32_t           E08St = 0;
  char              NodeName[64];
  UINT              Engine = 0u;
  NTSTATUS          Nt;
  const char       *Switch = (Unit == RKG_VID_SUB_UNIT_VDPU121) ? "VideoLegacy" : "VideoJpeg";

  memset (U, 0, sizeof (*U));
  U->Unit = Unit;
  U->Name = Name;
  U->Node1 = A->hContext;
  if (VideoState (A, &St, &E08Nt, &E08St) == 0) {
    snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE is not readable (nt=%s status=0x%08lX), the %s node ordinal is unknown",
              NtStr (E08Nt), (unsigned long)(ULONG)E08St, Name);
    return 0;
  }
  VpuCountOf (&St, Unit, &C);
  if (C.Have == 0) {
    snprintf (Why, Cap, "VIDEO_STATE is %u bytes (version %u), shorter than version 5 (%u bytes) that carries the %s "
              "segment; the driver is older than this probe", (unsigned)St.Size, (unsigned)St.Version,
              (unsigned)RKGPU_VIDEO_STATE_SIZE_V5, Name);
    return 0;
  }
  if (C.Node == 0u) {
    snprintf (Why, Cap, "VIDEO_STATE reports no %s node (%sNode = 0, nodes=%u VideoEnable=%u Running=%u); set "
              "Parameters\\%s=1 and restart the GPU device", Name, (Unit == RKG_VID_SUB_UNIT_VDPU121) ? "Leg" : "Jpg",
              (unsigned)St.Nodes, (unsigned)St.VideoEnable, (unsigned)St.Running, Switch);
    return 0;
  }
  U->Node = C.Node;
  if (QueryNode (A, U->Node, NodeName, sizeof (NodeName), &Engine) != 0) {
    Info ("%s: node %u metadata: \"%s\" engine type %u", Name, (unsigned)U->Node, NodeName, (unsigned)Engine);
    if (strcmp (NodeName, Name) != 0) {
      snprintf (Why, Cap, "VIDEO_STATE names node %u for %s but KMTQAITYPE_NODEMETADATA calls it \"%s\"", (unsigned)U->Node,
                Name, NodeName);
      return 0;
    }
  } else {
    Info ("%s: KMTQAITYPE_NODEMETADATA is not readable for node %u; the node ordinal from VIDEO_STATE is used as is", Name,
          (unsigned)U->Node);
  }
  Nt = VpuCtxCreate (A, U);
  if ((Nt != 0) || (U->Ctx == 0)) {
    snprintf (Why, Cap, "D3DKMTCreateContextVirtual on node %u (unit %u, %s) returned %s, hContext=0x%X (the ddi: create "
              "context line in the driver log names the reason)", (unsigned)U->Node, (unsigned)Unit, Name, NtStr (Nt),
              (unsigned)U->Ctx);
    return 0;
  }
  if (VpuFenceCreate (A, U) == 0) {
    VpuCtxDestroy (U);
    snprintf (Why, Cap, "the monitored fence for the %s context could not be created (INFO above)", Name);
    return 0;
  }
  if (VpdReservation (A, &U->ResvStart, &U->ResvSize) == 0) {
    U->ResvStart = 0u;
    U->ResvSize = 0u;
  }
  U->MinAddress = (U->ResvSize != 0u) ? (U->ResvStart + U->ResvSize) : VPD_LOW_ADDRESS;
  if (U->MinAddress < VPD_LOW_ADDRESS) {
    U->MinAddress = VPD_LOW_ADDRESS;
  }
  A->hContext = U->Ctx;
  Info ("%s: node %u context 0x%X created (unit %u); node 1 context 0x%X is kept for the end of the group; reservation "
        "[0x%llX,+0x%llX), allocations map in [0x%llX, 0x%llX)", Name, (unsigned)U->Node, (unsigned)U->Ctx, (unsigned)Unit,
        (unsigned)U->Node1, (unsigned long long)U->ResvStart, (unsigned long long)U->ResvSize,
        (unsigned long long)U->MinAddress, (unsigned long long)VPD_TOP_ADDRESS);
  return 1;
}

/* 组结束：拆栅栏与本单元的上下文，把节点 1 的上下文还给 A->hContext。 */
static void
VpuEnd (APP *A, VPU_UNIT *U)
{
  VpuFenceDestroy (U);
  VpuCtxDestroy (U);
  A->hContext = U->Node1;
}

/* 设备被系统置为出错之后重建：拆本单元的上下文与栅栏，经 VpDeviceRebuild 重建设备与节点 1 的上下文，再建本单元的。
   分配属于旧设备，调用方在调用之前拆掉、之后重建。回 1 = 重建成功。 */
static int
VpuRebuild (APP *A, VPU_UNIT *U, const char *Tag)
{
  NTSTATUS Nt;

  VpuFenceDestroy (U);
  VpuCtxDestroy (U);
  A->hContext = U->Node1;
  if (VpDeviceRebuild (A, Tag) == 0) {
    return 0;
  }
  U->Node1 = A->hContext;
  Nt = VpuCtxCreate (A, U);
  if ((Nt != 0) || (U->Ctx == 0)) {
    Info ("%s: the %s context on node %u could not be created on the new device: nt=%s", Tag, U->Name, (unsigned)U->Node,
          NtStr (Nt));
    return 0;
  }
  if (VpuFenceCreate (A, U) == 0) {
    VpuCtxDestroy (U);
    return 0;
  }
  A->hContext = U->Ctx;
  Info ("%s: the %s context 0x%X on node %u is new", Tag, U->Name, (unsigned)U->Ctx, (unsigned)U->Node);
  return 1;
}

/* 一个作业：读 0xE08 → 清本步日志 → 提交 → 信号栅栏 → 等 → 读日志、读 0xE08 → 找完成行 → 判计数。
   R 里填 SubmitOk、SubmitNt、SignalNt、FenceOk、FenceValue、FenceMs、StateOk 与完成行；B、Af 是前后两次读数。
   回 1 = 提交成功、栅栏到点且计数符合完成。 */
static int
VpuRun (APP *A, VPU_UNIT *U, const RKG_VID_SUB_PRIV *Sp, VPD_FRAME_RESULT *R, VPU_COUNT *B, VPU_COUNT *Af)
{
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  UINT                                      PrivSize = 0u;

  memset (B, 0, sizeof (*B));
  memset (Af, 0, sizeof (*Af));
  (void)VpuCountRead (A, U->Unit, B);
  A->StepLen = 0u;
  A->Step[0] = '\0';
  R->SubmitNt = VidSubmit (A, Sp, VP_CMD_BYTES, &PrivSize);
  R->SubmitOk = (R->SubmitNt == 0) ? 1 : 0;
  if (R->SubmitOk == 0) {
    Info ("%s: the submission returned %s%s; the write table has %u entries", U->Name, NtStr (R->SubmitNt),
          VpdNtMeaning (R->SubmitNt), (unsigned)Sp->Count);
    if (R->SubmitNt == VPD_NT_GPU_EXCEPTION) {
      A->DeviceLost = 1;
    }
    return 0;
  }
  U->FenceValue++;
  R->FenceValue = U->FenceValue;
  memset (&Sg, 0, sizeof (Sg));
  Sg.hContext = U->Ctx;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &U->hFence;
  Sg.MonitoredFenceValueArray = &R->FenceValue;
  R->SignalNt = D3DKMTSignalSynchronizationObjectFromGpu (&Sg);
  if (R->SignalNt != 0) {
    Info ("%s: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s", U->Name,
          (unsigned long long)R->FenceValue, NtStr (R->SignalNt));
  }
  R->FenceOk = (R->SignalNt == 0) ? VpdFenceWait (A, U->hFence, R->FenceValue, &R->FenceMs) : 0;
  (void)StepRead (A);
  R->E08Ok = VpuCountRead (A, U->Unit, Af) & B->Have;
  VpdJobLine (A, R);
  R->Last = Af->Last;
  R->StateOk = VpuStateOk (U->Unit, B, Af);
  return (R->SubmitOk && R->FenceOk && R->StateOk) ? 1 : 0;
}

/* 一个作业的读数行：栅栏、计数前后、完成行。 */
static void
VpuRunInfo (const char *Name, const VPU_UNIT *U, const VPD_FRAME_RESULT *R, const VPU_COUNT *B, const VPU_COUNT *Af)
{
  Info ("%s: fence %llu in %u ms; %s done %u->%u fail %u->%u timeout %u->%u fault %u->%u last=0x%08X%s%s", Name,
        (unsigned long long)R->FenceValue, (unsigned)R->FenceMs, U->Name, (unsigned)B->Done, (unsigned)Af->Done,
        (unsigned)B->Fail, (unsigned)Af->Fail, (unsigned)B->Timeout, (unsigned)Af->Timeout, (unsigned)B->Fault,
        (unsigned)Af->Fault, (unsigned)Af->Last, (R->E08Ok == 0) ? " (0xE08 not read)" : "",
        VpJobNote (R->JobFound, R->JobSearched));
  if (R->JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s", Name, R->JobVerdict, R->JobUs,
          (R->JobNotExecuted != 0) ? ", not executed" : "");
  }
}

/* 一个作业判失败时的第一处原因（写进 FAIL 行）。 */
static void
VpuRunWhy (const VPU_UNIT *U, const VPD_FRAME_RESULT *R, const VPU_COUNT *B, const VPU_COUNT *Af, char *Why, size_t Cap)
{
  if (R->SubmitOk == 0) {
    snprintf (Why, Cap, "the submission to node %u returned %s%s", (unsigned)U->Node, NtStr (R->SubmitNt),
              VpdNtMeaning (R->SubmitNt));
  } else if (R->FenceOk == 0) {
    snprintf (Why, Cap, "the fence %llu was not reached within %u ms (signal nt=%s)", (unsigned long long)R->FenceValue,
              (unsigned)VPD_FRAME_MS, NtStr (R->SignalNt));
  } else if (R->E08Ok == 0) {
    snprintf (Why, Cap, "Escape 0xE08 VIDEO_STATE was not read before and after the job; the %s counters cannot be judged",
              U->Name);
  } else {
    snprintf (Why, Cap, "%s counters: done %u->%u (want +1), fail %u->%u, timeout %u->%u, last=0x%08X (want the done bit "
              "0x%X and none of 0x%X)", U->Name, (unsigned)B->Done, (unsigned)Af->Done, (unsigned)B->Fail,
              (unsigned)Af->Fail, (unsigned)B->Timeout, (unsigned)Af->Timeout, (unsigned)Af->Last,
              (unsigned)((U->Unit == RKG_VID_SUB_UNIT_VDPU121) ? VPU_V121_DONE_BIT : VPU_JPGD_DONE_BIT),
              (unsigned)((U->Unit == RKG_VID_SUB_UNIT_VDPU121) ? VPU_V121_ERR_MASK : VPU_JPGD_ERR_MASK));
  }
}

/* 一帧在设备上失败之后，等驱动在本步写出复位完成一行（行里有 "reset (" 与 " done"），上限 VPD_RESET_WAIT_MS；
   下一帧不落在复位进行中的那一段里。等不到时写一行说明，不判失败。 */
static void
VpuWaitReset (APP *A, const char *Name)
{
  DWORD T0 = GetTickCount ();

  for (;;) {
    if (LineFind (A, A->Step, "reset (", " done", 0) != NULL) {
      return;
    }
    if ((GetTickCount () - T0) >= VPD_RESET_WAIT_MS) {
      Info ("%s: no engine reset done line within %u ms after the failed job", Name, (unsigned)VPD_RESET_WAIT_MS);
      return;
    }
    Sleep (VP_POLL_MS);
    (void)StepRead (A);
  }
}

#endif /* VDECPROBE_VLUNIT_H */
