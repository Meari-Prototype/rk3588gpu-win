/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_kmt.h：解码探针的输出、Escape、提交与读日志、适配器与设备上下文、命令缓冲。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe.c 原样搬出。只由 vdecprobe.c 在 APP、STEPCOUNT 与 g_pass/g_fail 之后原位包含，
 * 单独包含会缺前置定义；vdecprobe_dec.h 及其后的各组片段头用这里的函数。
 */

#ifndef VDECPROBE_KMT_H
#define VDECPROBE_KMT_H

/* ---- 输出 -------------------------------------------------------------------------------------------------------- */

static void
Test (const char *Name, int Ok, const char *Why)
{
  /* 失败说明只写在 FAIL 行上。PASS 行带上这段话时，读结果的人会把通过读成失败。 */
  if (Ok != 0) {
    printf("TEST %s PASS\n", Name);
    g_pass++;
    return;
  }
  printf("TEST %s FAIL%s%s\n", Name, ((Why != NULL) && (Why[0] != '\0')) ? "  " : "",
         ((Why != NULL) && (Why[0] != '\0')) ? Why : "");
  g_fail++;
}

static void
Info (const char *Fmt, ...)
{
  va_list Ap;

  printf("INFO  ");
  va_start(Ap, Fmt);
  vprintf(Fmt, Ap);
  va_end(Ap);
  printf("\n");
}

/* 日志里的原文带换行，打出来之前把控制字符换成 '.'（一行一条，不影响比对用的子串） */
static const char *
OneLine (const char *S)
{
  static char Buf[4][512];
  static int  Slot;
  size_t      I;

  Slot = (Slot + 1) & 3;
  for (I = 0; (I + 1u < sizeof(Buf[0])) && (S[I] != '\0') && (S[I] != '\n'); I++) {
    Buf[Slot][I] = ((S[I] >= 0x20) && (S[I] < 0x7f)) ? S[I] : '.';
  }
  Buf[Slot][I] = '\0';
  return Buf[Slot];
}

static const char *
NtStr (NTSTATUS Nt)
{
  static char Buf[4][32];
  static int  Slot;

  Slot = (Slot + 1) & 3;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX", (unsigned long)(ULONG)Nt);
  return Buf[Slot];
}

static const char *
LuidStr (LUID L)
{
  static char Buf[2][32];
  static int  Slot;

  Slot = (Slot + 1) & 1;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX:0x%08lX", (unsigned long)(ULONG)L.HighPart, (unsigned long)L.LowPart);
  return Buf[Slot];
}

/* ---- Escape：共享头里的信封；本程序发 0x801 GET_LOG、0xE02 PT_WALK 与 0xE08 VIDEO_STATE
   （0x801 与 0xE02 是管理级码，0xE08 是公开只读码），以及要求视频上下文的 0xE0C VIDEO_IEP_RESULT
   （经 EscSendCtx） ------------------------------------------------------------ */

/* 一次 Escape 调用。Ctx 是 D3DKMT_ESCAPE 的 hContext：0x801、0xE02 与 0xE08 不带上下文（传 0），
   0xE0A～0xE0C 三个结果读回码的处理函数按它找上下文的单元号（传本程序的视频上下文）。 */
static NTSTATUS
EscSendCtx (APP *A, D3DKMT_HANDLE Ctx, uint32_t Code, const void *In, uint32_t InSize, void *Out, uint32_t OutCap,
            uint32_t *OutSize, int32_t *EscStatus)
{
  static uint8_t           Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_log_out) + VP_LOG_CHUNK];
  rkgpu_esc_hdr           *H = (rkgpu_esc_hdr *)Buf;
  D3DKMT_ESCAPE            E;
  NTSTATUS                 Nt;
  uint32_t                 Total;

  Total = (uint32_t)RKGPU_ESC_ARGS_OFFSET + ((InSize > OutCap) ? InSize : OutCap);
  memset(Buf, 0, Total);
  if ((In != NULL) && (InSize != 0u)) {
    memcpy(Buf + RKGPU_ESC_ARGS_OFFSET, In, InSize);
  }
  H->magic = RKGPU_ESC_MAGIC;
  H->abi = RKGPU_WDDM_ABI_VERSION;
  H->total_size = Total;
  H->args_size = InSize;
  H->status = 0;
  H->code = Code;
  H->user_tag = 0x56444350ull ^ Code;             /* 'VDCP' ^ code，工具私用，内核原样回写 */
  memset(&E, 0, sizeof(E));
  E.hAdapter = A->hAdapter;
  E.hDevice = A->hDevice;
  E.hContext = Ctx;
  E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
  E.Flags.HardwareAccess = 0;                     /* 0x801 的码表属性是 ADMIN，不带 LEVEL2 */
  /* 只读的三个码（0xE08 VIDEO_STATE、0x801 GET_LOG、0xE02 PT_WALK）不碰视频寄存器也不改设备状态，
     每次往返不必先等适配器上的作业排空：不置这一位时一次往返要几百毫秒（-file 路径每帧两次 0xE08
     因此是 1.2～1.5 s，而解码本身不到 1 ms）。写类码仍按缺省同步。 */
  if ((Code == RKGPU_ESC_VIDEO_STATE) || (Code == RKGPU_ESC_GET_LOG) || (Code == RKGPU_ESC_PT_WALK)) {
    E.Flags.NoAdapterSynchronization = 1;
  }
  E.pPrivateDriverData = Buf;
  E.PrivateDriverDataSize = Total;
  Nt = D3DKMTEscape(&E);
  *EscStatus = (Nt == 0) ? H->status : 0;
  *OutSize = (Nt == 0) ? H->args_size : 0u;
  if ((Nt == 0) && (H->status == 0) && (Out != NULL) && (*OutSize > InSize) && (*OutSize <= OutCap)) {
    memcpy(Out, Buf + RKGPU_ESC_ARGS_OFFSET, *OutSize);
  }
  return Nt;
}

/* 不带上下文的 Escape（0x801、0xE02、0xE08）。 */
static NTSTATUS
EscSend (APP *A, uint32_t Code, const void *In, uint32_t InSize, void *Out, uint32_t OutCap, uint32_t *OutSize,
         int32_t *EscStatus)
{
  return EscSendCtx(A, 0, Code, In, InSize, Out, OutCap, OutSize, EscStatus);
}

/* Escape 0xE08 VIDEO_STATE：公开级、只读，读节点数与作业计数（不碰视频寄存器）。返回 1 = 读到；
   NTSTATUS 与信封状态从 NtOut、StatusOut 带出，读不到时调用方据此写原因。 */
static int
VideoState (APP *A, rkgpu_video_state *St, NTSTATUS *NtOut, int32_t *StatusOut)
{
  uint32_t OutSize = 0;
  int32_t  St2 = 0;
  NTSTATUS Nt;

  if (NtOut != NULL) {
    *NtOut = 0;
  }
  if (StatusOut != NULL) {
    *StatusOut = 0;
  }
  memset(St, 0, sizeof(*St));
  Nt = EscSend(A, RKGPU_ESC_VIDEO_STATE, NULL, 0, St, (uint32_t)sizeof(*St), &OutSize, &St2);
  if (NtOut != NULL) {
    *NtOut = Nt;
  }
  if (StatusOut != NULL) {
    *StatusOut = St2;
  }
  /* 只用到版本 3 的前缀（144 字节）：驱动按版本 3 回包时同样读得出来 */
  if (Nt != 0 || St2 != 0 || OutSize < RKGPU_VIDEO_STATE_SIZE_V3) {
    return 0;
  }
  return 1;
}

/* 版本 8 的 RGA3 段：0xE08 VIDEO_STATE 在版本 7 的前缀（运行时电源段，1048 字节）之后追加一段，
   它的第一项是这个节点的提交计数（每个受理的单元 7 作业加 1）。共享头还没有这一段时读到的版本是 7，
   探针不核路径、只比像素。 */
#define VP_VIDEO_STATE_RGA3_VERSION  8u

/*
 * 读一次 RGA3 提交计数。回 1 = 读到，*Count 是计数、*Version 是读到的版本；0 = 无从核对，*Why 写原因：
 * 版本不带 RGA3 段（照题面写成 `VIDEO_STATE version <v> has no RGA3 section`），或 Escape 读不到
 * （写 KMT 句柄、NT 码与信封状态）。Out 的缓冲比共享头多留 4 字节，版本 8 的驱动回得更长也能读到。
 */
static int
VideoStateRga3 (APP *A, uint32_t *Count, uint32_t *Version, char *Why, size_t Cap)
{
  static uint8_t Buf[RKGPU_VIDEO_STATE_SIZE_V7 + 4u];
  const rkgpu_video_state *St = (const rkgpu_video_state *)Buf;
  uint32_t OutSize = 0u;
  int32_t  Status = 0;
  NTSTATUS Nt;

  *Count = 0u;
  *Version = 0u;
  if (A->hAdapter == 0) {
    snprintf(Why, Cap, "no KMT adapter and device are open for Escape 0xE08");
    return 0;
  }
  memset(Buf, 0, sizeof(Buf));
  Nt = EscSend(A, RKGPU_ESC_VIDEO_STATE, NULL, 0, Buf, (uint32_t)sizeof(Buf), &OutSize, &Status);
  if ((Nt != 0) || (Status != 0) || (OutSize < RKGPU_VIDEO_STATE_SIZE_V3)) {
    snprintf(Why, Cap, "Escape 0xE08 VIDEO_STATE is not readable: nt=%s envelope status=0x%08lX backfill=%u byte(s)",
             NtStr(Nt), (unsigned long)(ULONG)Status, (unsigned)OutSize);
    return 0;
  }
  *Version = St->Version;
  if ((St->Version < VP_VIDEO_STATE_RGA3_VERSION) || (OutSize < RKGPU_VIDEO_STATE_SIZE_V7 + 4u)) {
    snprintf(Why, Cap, "VIDEO_STATE version %u has no RGA3 section", (unsigned)St->Version);
    return 0;
  }
  memcpy(Count, Buf + RKGPU_VIDEO_STATE_SIZE_V7, sizeof(uint32_t));
  return 1;
}

/* 一次提交前后的两个计数：Submit 在驱动提交入口的第一行加一（下发了才动），Reject 在校验拒绝时加一 */
static int
VidCounters (APP *A, uint32_t *Submit, uint32_t *Reject)
{
  rkgpu_video_state St;

  *Submit = 0;
  *Reject = 0;
  if (VideoState(A, &St, NULL, NULL) == 0) {
    return 0;
  }
  *Submit = St.Submit;
  *Reject = St.Reject;
  return 1;
}

/* 从 From 读一段日志。*Next 是下一次的 From；*Len 是文本字节数（不含 16 字节的 rkgpu_esc_log_out）。 */
static int
LogReadAt (APP *A, UINT64 From, char *Text, size_t Cap, size_t *Len, UINT64 *Next, UINT64 *Dropped)
{
  static uint8_t Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_log_out) + VP_LOG_CHUNK];
  const rkgpu_esc_log_out *Lo;
  uint64_t                 F = From;
  uint32_t                 OutSize = 0;
  int32_t                  St = 0;
  NTSTATUS                 Nt;

  *Len = 0;
  *Next = From;
  *Dropped = 0;
  Nt = EscSend(A, RKGPU_ESC_GET_LOG, &F, (uint32_t)sizeof(F), Buf, (uint32_t)(sizeof(rkgpu_esc_log_out) + VP_LOG_CHUNK),
               &OutSize, &St);
  if (Nt != 0 || St != 0) {
    Info("log: GET_LOG (0x801) failed: nt=%s status=0x%08lX; the code is admin-level, run this probe elevated",
         NtStr(Nt), (unsigned long)(ULONG)St);
    return 0;
  }
  if (OutSize < (uint32_t)sizeof(rkgpu_esc_log_out)) {
    Info("log: GET_LOG returned %u bytes, less than rkgpu_esc_log_out (%u)", OutSize,
         (unsigned)sizeof(rkgpu_esc_log_out));
    return 0;
  }
  Lo = (const rkgpu_esc_log_out *)Buf;
  *Next = Lo->Next;
  *Dropped = Lo->Dropped;
  *Len = (size_t)(OutSize - (uint32_t)sizeof(rkgpu_esc_log_out));
  if (*Len > Cap) {
    *Len = Cap;
  }
  memcpy(Text, Buf + sizeof(rkgpu_esc_log_out), *Len);
  return 1;
}

/* 把一段文本追加进本轮汇总。上限与日志环相同（2 MiB）：本轮新增文本一超过它，环里更早的部分已经被覆盖，
   StepRead 会先打一行 "log: N byte(s) of the log were overwritten"，才不会悄悄丢证据 */
static void
RunAppend (APP *A, const char *Text, size_t Len)
{
  size_t Room = sizeof(A->Run) - 1u - A->RunLen;

  if (Len > Room) {
    Len = Room;
  }
  memcpy(A->Run + A->RunLen, Text, Len);
  A->RunLen += Len;
  A->Run[A->RunLen] = '\0';
}

/* 读日志的新增部分，追加进 Step 与本轮汇总。返回读到的字节数 */
static size_t
StepRead (APP *A)
{
  char   Text[VP_LOG_CHUNK + 1];
  size_t Len = 0;
  size_t Total = 0;
  UINT64 Next = A->LogPos;
  UINT64 Dropped = 0;

  for (;;) {
    if (LogReadAt(A, Next, Text, sizeof(Text) - 1u, &Len, &Next, &Dropped) == 0) {
      break;
    }
    if (Dropped != 0u) {
      Info("log: %llu byte(s) of the log were overwritten before this probe read them", (unsigned long long)Dropped);
    }
    if (Len == 0u) {
      break;
    }
    Text[Len] = '\0';
    if (A->StepLen + Len < sizeof(A->Step) - 1u) {
      memcpy(A->Step + A->StepLen, Text, Len);
      A->StepLen += Len;
      A->Step[A->StepLen] = '\0';
    }
    RunAppend(A, Text, Len);
    Total += Len;
  }
  A->LogPos = Next;
  return Total;
}

/* 日志位置对齐到末尾（GET_LOG 的 From 传 UINT64_MAX 只回位置，不回文本）。对齐到的位置也是
   本次运行的第一条日志：往前查"第一次"行时读到它为止。 */
static int
LogSeekEnd (APP *A)
{
  char   Text[2];
  size_t Len = 0;
  UINT64 Next = 0;
  UINT64 Dropped = 0;

  if (LogReadAt(A, ~(UINT64)0, Text, 1u, &Len, &Next, &Dropped) == 0) {
    return 0;
  }
  A->LogPos = Next;
  A->LogStart = Next;
  return 1;
}

/* 读本次运行开始之前的日志：从环里最老的内容读到 A->LogStart。探针启动时由 LogSeekEnd 对齐到末尾，
   此前的日志仍留在环里；环是 2 MiB，落盘文件与它同样覆盖这一段。*Dropped 回被环覆盖掉的字节数：
   非 0 时更早的内容已经读不到，设备启动行可能就在那一段里。文本按读出的次序写进 Text（以 '\0' 结尾），
   长度写进 *Len。返回 1 = 读完（本次运行之前没有日志时 *Len 为 0），0 = GET_LOG 失败（LogReadAt
   已写出失败的一步与返回码）。 */
static int
LogReadBeforeRun (APP *A, char *Text, size_t Cap, size_t *Len, UINT64 *Dropped)
{
  char   Chunk[VP_LOG_CHUNK + 1];
  size_t Total = 0u;
  size_t Got = 0u;
  size_t Keep;
  UINT64 Next = 0u;
  UINT64 Lost = 0u;

  Text[0] = '\0';
  *Len = 0u;
  *Dropped = 0u;
  while (Next < A->LogStart) {
    if (LogReadAt(A, Next, Chunk, sizeof(Chunk) - 1u, &Got, &Next, &Lost) == 0) {
      return 0;
    }
    *Dropped += Lost;
    if (Got == 0u) {
      break;
    }
    Keep = VpLogKeep(Got, Next, A->LogStart);
    if (Keep == 0u) {
      /* 环已把本次运行之前的日志整段覆盖（读的起点被夹到 A->LogStart 之后）：没有可留的内容 */
      break;
    }
    if (Total + Keep > Cap) {
      Keep = Cap - Total;                        /* 放不下时只留靠前的部分：末尾的设备启动行读不到，按没有设备启动行记 SKIP */
    }
    memcpy(Text + Total, Chunk, Keep);
    Total += Keep;
    Text[Total] = '\0';
    if (Total >= Cap) {
      break;
    }
  }
  *Len = Total;
  return 1;
}

/* ---- 提交一张写表 ---------------------------------------------------------------------------------------------- */

/* 提交一次。CommandLength 就是 DXGKARG_SUBMITCOMMANDVIRTUAL 的 DmaBufferSize。视频单元不读 DMA 缓冲，
   但系统的提交入口要求一块命令缓冲：非 0 时 Commands 填命令缓冲的 GPU 虚拟地址（内容全 0，单元不读），
   0 只用于核对"0 字节的提交不下发"（docs/video/engine/jobs/reference.md）。
   SpSize 是提交私有数据的长度：各单元各报自己的一份（解码 3088、编码与 IEP2 16408），由调用方给。 */
static NTSTATUS
VidSubmitSized (APP *A, const void *Sp, UINT SpSize, UINT CommandLength, UINT *PrivateSize)
{
  D3DKMT_SUBMITCOMMAND Sc;

  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = (CommandLength != 0u) ? A->CmdVa : 0;
  Sc.CommandLength = CommandLength;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = A->hContext;
  Sc.pPrivateDriverData = (VOID *)Sp;
  Sc.PrivateDriverDataSize = SpSize;
  *PrivateSize = Sc.PrivateDriverDataSize;
  return D3DKMTSubmitCommand(&Sc);
}

/* 解码各单元（私有数据 RKG_VID_SUB_PRIV 的 3088 字节）的提交；其余调用方用 VidSubmitSized。 */
static NTSTATUS
VidSubmit (APP *A, const RKG_VID_SUB_PRIV *Sp, UINT CommandLength, UINT *PrivateSize)
{
  return VidSubmitSized(A, Sp, (UINT)sizeof(*Sp), CommandLength, PrivateSize);
}

/* 一行里同时含 Head 与 Tail 片段，并且（RequirePid 非 0 时）带本进程的 pid。定义在下面，RunStep 先用到 */
static const char *LineFind (APP *A, const char *Text, const char *Head, const char *Tail, int RequirePid);

/* 给这一次非空提交建立完成边界：在同一视频上下文排入监视栅栏值 1，等到它再读计数。
   每次新建对象，因此初值与信号值固定为 0 和 1。超时那次内核的异步等待还引用事件，不关闭事件；
   同步对象本身交给 D3DKMTDestroySynchronizationObject 收尾。 */
static int
CountFenceWait (APP *A, const char *Name, STEPCOUNT *Cnt)
{
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  volatile UINT64 *FenceCpu = NULL;
  HANDLE   Ev = NULL;
  UINT64   Value = 1u;
  ULONGLONG T0;
  NTSTATUS Nt;
  DWORD    Wr;

  Cnt->FenceAttempted = 1;
  Cnt->FenceStage = "create";
  Cnt->FenceWait = WAIT_FAILED;
  memset(&Cf, 0, sizeof(Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2(&Cf);
  Cnt->FenceNt = Nt;
  FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (FenceCpu == NULL)) {
    Info("%s: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p", Name,
         NtStr(Nt), (unsigned)Cf.hSyncObject, (void *)FenceCpu);
    goto Done;
  }

  Cnt->FenceStage = "event";
  Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Cnt->FenceWait = GetLastError();
    Info("%s: CreateEvent for the completion fence failed: gle=%lu", Name, (unsigned long)Cnt->FenceWait);
    goto Done;
  }

  Cnt->FenceStage = "signal";
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = A->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &Cf.hSyncObject;
  Sg.MonitoredFenceValueArray = &Value;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  Cnt->FenceNt = Nt;
  if (Nt != 0) {
    Info("%s: D3DKMTSignalSynchronizationObjectFromGpu(fence 1) failed: nt=%s", Name, NtStr(Nt));
    CloseHandle(Ev);
    Ev = NULL;
    goto Done;
  }

  Cnt->FenceStage = "wait";
  memset(&W, 0, sizeof(W));
  W.hDevice = A->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &Cf.hSyncObject;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  T0 = GetTickCount64();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  Cnt->FenceNt = Nt;
  if (Nt != 0) {
    Cnt->FenceMs = (DWORD)(GetTickCount64() - T0);
    Info("%s: D3DKMTWaitForSynchronizationObjectFromCpu(fence 1) failed: nt=%s", Name, NtStr(Nt));
    CloseHandle(Ev);
    Ev = NULL;
    goto Done;
  }
  Wr = WaitForSingleObject(Ev, A->TimeoutMs);
  Cnt->FenceWait = Wr;
  Cnt->FenceMs = (DWORD)(GetTickCount64() - T0);
  if (Wr == WAIT_OBJECT_0) {
    Cnt->FenceOk = 1;
    Cnt->FenceStage = "done";
    CloseHandle(Ev);
    Ev = NULL;
  } else {
    Cnt->FenceStage = (Wr == WAIT_TIMEOUT) ? "timeout" : "wait";
    Info("%s: completion fence 1 did not arrive within %u ms: wait=0x%lX now=%llu gle=%lu; the event is left open "
         "for the pending kernel wait", Name, (unsigned)A->TimeoutMs, (unsigned long)Wr,
         (unsigned long long)*FenceCpu, (unsigned long)GetLastError());
  }

Done:
  if (Cf.hSyncObject != 0) {
    memset(&Ds, 0, sizeof(Ds));
    Ds.hSyncObject = Cf.hSyncObject;
    (void)D3DKMTDestroySynchronizationObject(&Ds);
  }
  return Cnt->FenceOk;
}

/* 提交一次并把这一步之内写出的日志读进 A->Step；Want 非空时读到它出现为止（上限 A->TimeoutMs，只认本进程 pid 的行）。
   每个非空提交都先等自己的监视栅栏，再读日志和计数：前一笔已经完成，后一笔的前后差值才不会混入前一笔。
   D3DKMTSubmitCommand 返回不表示系统已经调用驱动。0 字节提交是"不应下发"的负例，没有驱动作业可等，
   仍轮询 Submit 与 Reject 到 A->TimeoutMs。 */
static void
RunStep (APP *A, const char *Name, const RKG_VID_SUB_PRIV *Sp, UINT CommandLength, const char *Want, STEPCOUNT *Cnt)
{
  UINT       PrivSize = 0;
  DWORD      Deadline = GetTickCount() + A->TimeoutMs;
  DWORD      CntDeadline;
  STEPCOUNT Sync;
  int        Found = 0;

  memset(&Sync, 0, sizeof(Sync));
  if (Cnt != NULL) {
    memset(Cnt, 0, sizeof(*Cnt));
    Cnt->Have0 = VidCounters(A, &Cnt->Submit0, &Cnt->Reject0);
  }
  A->StepLen = 0;
  A->Step[0] = '\0';
  A->StepNt = VidSubmit(A, Sp, CommandLength, &PrivSize);
  if ((CommandLength != 0u) && (A->StepNt == 0)) {
    (void)CountFenceWait(A, Name, (Cnt != NULL) ? Cnt : &Sync);
  }
  for (;;) {
    (void)StepRead(A);
    Found = ((Want == NULL) || (LineFind(A, A->Step, Want, "", 1) != NULL)) ? 1 : 0;
    if (Found != 0) {
      break;
    }
    if ((long)(Deadline - GetTickCount()) <= 0) {
      break;
    }
    Sleep(VP_POLL_MS);
  }
  if (Cnt != NULL) {
    Cnt->Have1 = VidCounters(A, &Cnt->Submit1, &Cnt->Reject1);
    CntDeadline = GetTickCount() + A->TimeoutMs;
    while ((CommandLength == 0u) && (Cnt->Submit1 == Cnt->Submit0) && (Cnt->Reject1 == Cnt->Reject0) &&
           ((long)(CntDeadline - GetTickCount()) > 0)) {
      Sleep(VP_POLL_MS);
      Cnt->Have1 = VidCounters(A, &Cnt->Submit1, &Cnt->Reject1);
    }
  }
  Info("%s: submit nt=%s priv=%u cmd_len=%u; log: %u byte(s)%s", Name, NtStr(A->StepNt), PrivSize, CommandLength,
       (unsigned)A->StepLen, (Found == 0) ? " (the expected line did not appear)" : "");
  if ((Cnt != NULL) && (Cnt->FenceOk != 0)) {
    Info("%s: completion fence 1 reached in %lu ms", Name, (unsigned long)Cnt->FenceMs);
  }
}

/* 本次提交的日志里有这一句；没有时退到本轮汇总。两处都只认带本进程 pid 的行（同一原因每个进程只写第一次：
   同一进程早先的提交写掉的那一行在本轮汇总里找；别的进程写下的行不带本进程的 pid，不会命中） */
static int
SawSince (APP *A, const char *Pattern, int *FromEarlier)
{
  *FromEarlier = 0;
  if (LineFind(A, A->Step, Pattern, "", 1) != NULL) {
    return 1;
  }
  if (LineFind(A, A->Run, Pattern, "", 1) != NULL) {
    *FromEarlier = 1;
    return 1;
  }
  return 0;
}

/* 日志是同一个环，别的模块也写 ") failed:" 与 " timed out" 一类的片段（热调频、显示翻转、固件、组）。
   判定因此按行做，要求同一行里既有 Head 片段、又有 Tail 片段。RequirePid 非 0 时这一行还必须带本进程的
   PidTag：拒绝原因行与作业行都写 pid，按它过滤之后别的进程写下的行不会使本进程的用例通过。复位行不带 pid
   （设备级状态），健康判定按 RequirePid = 0 查。 */
static const char *
LineFind (APP *A, const char *Text, const char *Head, const char *Tail, int RequirePid)
{
  const char *P = Text;

  while ((P != NULL) && (*P != '\0')) {
    const char *End = strchr(P, '\n');
    size_t      Len = (End != NULL) ? (size_t)(End - P) : strlen(P);
    char        Buf[512];
    size_t      N = (Len < sizeof(Buf) - 1u) ? Len : sizeof(Buf) - 1u;

    memcpy(Buf, P, N);
    Buf[N] = '\0';
    if ((strstr(Buf, Head) != NULL) && (strstr(Buf, Tail) != NULL) &&
        ((RequirePid == 0) || (strstr(Buf, A->PidTag) != NULL))) {
      return P;
    }
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  return NULL;
}

/* ---- 适配器、设备、节点 1 的上下文 ---------------------------------------------------------------------------- */

static NTSTATUS
Qai (D3DKMT_HANDLE hAdapter, KMTQUERYADAPTERINFOTYPE Type, void *Buf, UINT Size)
{
  D3DKMT_QUERYADAPTERINFO Q;

  memset(&Q, 0, sizeof(Q));
  Q.hAdapter = hAdapter;
  Q.Type = Type;
  Q.pPrivateDriverData = Buf;
  Q.PrivateDriverDataSize = Size;
  return D3DKMTQueryAdapterInfo(&Q);
}

/* 是不是本驱动：UMDRIVERPRIVATE 的应答头返回 QKGR 标识块（共享头） */
static int
IsOurs (D3DKMT_HANDLE hAdapter)
{
  uint8_t         Priv[256];
  RKG_QAI_PRIV_HDR H;
  D3DKMT_ADAPTERTYPE Type;

  memset(Priv, 0, sizeof(Priv));
  memset(&H, 0, sizeof(H));
  H.Magic = RKG_QAI_PRIV_MAGIC;
  H.Version = (uint16_t)RKG_QAI_PRIV_VERSION;
  H.Type = (uint16_t)RKG_QAI_VERSION;
  memcpy(Priv, &H, sizeof(H));
  if (Qai(hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Priv, (UINT)sizeof(Priv)) != 0) {
    return 0;
  }
  memcpy(&H, Priv, sizeof(H));
  if (H.Magic != RKG_QAI_PRIV_MAGIC) {
    return 0;
  }
  /* 软件适配器（WARP 一类）也走不到这里，但仍按 ADAPTERTYPE 挡一次：选错适配器时后续每项都会失败 */
  memset(&Type, 0, sizeof(Type));
  if (Qai(hAdapter, KMTQAITYPE_ADAPTERTYPE, &Type, (UINT)sizeof(Type)) == 0 && Type.SoftwareDevice != 0) {
    return 0;
  }
  return 1;
}

/* EnumAdapters3（含只计算与只显示的适配器）→ 失败退回 EnumAdapters2；各 hAdapter 由调用方关 */
static NTSTATUS
EnumAdapters (D3DKMT_ADAPTERINFO **Arr, ULONG *Count, const char **Via)
{
  typedef NTSTATUS(APIENTRY *PFN_EnumAdapters3)(D3DKMT_ENUMADAPTERS3 *);
  PFN_EnumAdapters3   Enum3 = (PFN_EnumAdapters3)(void *)GetProcAddress(GetModuleHandleA("gdi32.dll"),
                                                                       "D3DKMTEnumAdapters3");
  D3DKMT_ADAPTERINFO *A;
  D3DKMT_ENUMADAPTERS3 E3;
  D3DKMT_ENUMADAPTERS2 E2;
  NTSTATUS             Nt;

  *Arr = NULL;
  *Count = 0;
  if (Enum3 != NULL) {
    memset(&E3, 0, sizeof(E3));
    E3.Filter.IncludeComputeOnly = 1;
    E3.Filter.IncludeDisplayOnly = 1;
    Nt = Enum3(&E3);
    if ((Nt == 0 || Nt == (NTSTATUS)0xC0000023L || Nt == (NTSTATUS)0x80000005L) && E3.NumAdapters != 0) {
      A = (D3DKMT_ADAPTERINFO *)calloc(E3.NumAdapters, sizeof(*A));
      if (A != NULL) {
        E3.pAdapters = A;
        if (Enum3(&E3) == 0) {
          *Arr = A;
          *Count = E3.NumAdapters;
          *Via = "EnumAdapters3(compute-only+display-only)";
          return 0;
        }
        free(A);
      }
    }
  }
  memset(&E2, 0, sizeof(E2));
  Nt = D3DKMTEnumAdapters2(&E2);
  if ((Nt != 0 && Nt != (NTSTATUS)0xC0000023L && Nt != (NTSTATUS)0x80000005L) || E2.NumAdapters == 0) {
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  A = (D3DKMT_ADAPTERINFO *)calloc(E2.NumAdapters, sizeof(*A));
  if (A == NULL) {
    return (NTSTATUS)0xC000009AL;
  }
  E2.pAdapters = A;
  if (D3DKMTEnumAdapters2(&E2) != 0) {
    free(A);
    return (NTSTATUS)0xC0000001L;
  }
  *Arr = A;
  *Count = E2.NumAdapters;
  *Via = "EnumAdapters2(default)";
  return 0;
}

/* "0x12345678:0x9ABCDEF0" 或 "0x123456789ABCDEF0"（照 tools/kmtsmoke.c 的 ParseLuid） */
static int
ParseLuid (const char *S, LUID *Out)
{
  unsigned long long Hi = 0;
  unsigned long long Lo = 0;
  const char        *Colon = strchr(S, ':');
  char              *End;

  if (Colon != NULL) {
    char Head[64];

    if ((size_t)(Colon - S) >= sizeof(Head) || Colon == S) {
      return 0;
    }
    memcpy(Head, S, (size_t)(Colon - S));
    Head[Colon - S] = '\0';
    Hi = strtoull(Head, &End, 16);
    if (*End != '\0') {
      return 0;
    }
    Lo = strtoull(Colon + 1, &End, 16);
    if (*End != '\0' || Colon[1] == '\0') {
      return 0;
    }
  } else {
    unsigned long long V = strtoull(S, &End, 16);

    if (*End != '\0' || End == S) {
      return 0;
    }
    Hi = V >> 32;
    Lo = V & 0xFFFFFFFFull;
  }
  Out->HighPart = (LONG)(ULONG)Hi;
  Out->LowPart = (ULONG)Lo;
  return 1;
}

/* 按 -Luid 打开；不给时枚举并选第一个本驱动的适配器。返回 1 = 成功 */
static int
OpenAdapter (APP *A, const char *LuidArg)
{
  D3DKMT_ADAPTERINFO *Arr = NULL;
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CLOSEADAPTER C;
  ULONG   N = 0;
  ULONG   I;
  const char *Via = "";
  NTSTATUS Nt = 0;
  int     Found = -1;

  memset(&O, 0, sizeof(O));
  if (LuidArg != NULL) {
    if (ParseLuid(LuidArg, &A->Luid) == 0) {
      Info("adapter: -Luid \"%s\" is not a LUID (write 0x<high>:0x<low> or one 64-bit value)", LuidArg);
      return 0;
    }
    O.AdapterLuid = A->Luid;
    Nt = D3DKMTOpenAdapterFromLuid(&O);
    if (Nt != 0) {
      Info("adapter: OpenAdapterFromLuid(%s) failed: nt=%s", LuidStr(A->Luid), NtStr(Nt));
      return 0;
    }
    A->hAdapter = O.hAdapter;
    if (IsOurs(A->hAdapter) == 0) {
      Info("adapter: luid=%s opened but it does not answer QKGR (another vendor's adapter)", LuidStr(A->Luid));
      return 0;
    }
    Info("adapter: luid=%s mode=manual", LuidStr(A->Luid));
    return 1;
  }
  Nt = EnumAdapters(&Arr, &N, &Via);
  if (Nt != 0) {
    Info("adapter: enum failed: nt=%s", NtStr(Nt));
    return 0;
  }
  for (I = 0; I < N; I++) {
    int Ours;

    memset(&O, 0, sizeof(O));
    O.AdapterLuid = Arr[I].AdapterLuid;
    if (D3DKMTOpenAdapterFromLuid(&O) != 0) {
      goto Next;
    }
    Ours = IsOurs(O.hAdapter);
    if (Ours != 0 && Found < 0) {
      Found = (int)I;
      A->Luid = Arr[I].AdapterLuid;
      A->hAdapter = O.hAdapter;                    /* 留着用，这一项不再关 */
      goto Next;
    }
    memset(&C, 0, sizeof(C));
    C.hAdapter = O.hAdapter;
    D3DKMTCloseAdapter(&C);
Next:
    memset(&C, 0, sizeof(C));
    C.hAdapter = Arr[I].hAdapter;                  /* 枚举给的句柄逐个关掉 */
    D3DKMTCloseAdapter(&C);
  }
  free(Arr);
  if (Found < 0) {
    Info("adapter: %u adapter(s) via %s, none answers QKGR (the driver is not installed or not running)", N, Via);
    return 0;
  }
  Info("adapter: luid=%s mode=auto index=%d of %u via %s", LuidStr(A->Luid), Found, N, Via);
  return 1;
}

/* 一个节点的元数据。D3DKMT_NODEMETADATA.NodeOrdinalAndAdapterIndex 的低 16 位是节点序、高 16 位是适配器序。
   查不到返回 0。Name 与 EngineType 只在查到时填写；Name 可以为 NULL（只问在不在）。 */
static int
QueryNode (APP *A, UINT Node, char *Name, size_t NameCap, UINT *EngineType)
{
  D3DKMT_NODEMETADATA Q;

  if (Name != NULL && NameCap != 0) {
    Name[0] = '\0';
  }
  if (EngineType != NULL) {
    *EngineType = 0xFFFFFFFFu;
  }
  memset(&Q, 0, sizeof(Q));
  Q.NodeOrdinalAndAdapterIndex = Node;            /* 适配器序 0 */
  if (Qai(A->hAdapter, KMTQAITYPE_NODEMETADATA, &Q, (UINT)sizeof(Q)) != 0) {
    return 0;
  }
  if (EngineType != NULL) {
    *EngineType = Q.NodeData.EngineType;
  }
  if (Name != NULL && NameCap > 1) {
    if (WideCharToMultiByte(CP_UTF8, 0, Q.NodeData.FriendlyName, -1, Name, (int)NameCap - 1, NULL, NULL) <= 0) {
      Name[0] = '\0';
    }
  }
  return 1;
}

/* 建视频上下文（节点 1）。EngineAffinity 先 1，回 INVALID_PARAMETER 且还是 1 时换 0 再试一次
   （照 tools/kmtsmoke.c 的 CreateCtx） */
static NTSTATUS
CreateVideoContext (APP *A)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1;

  memset(&Cp, 0, sizeof(Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = RKG_VID_SUB_UNIT_VDPU381;
  Cp.Flags = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset(&Cc, 0, sizeof(Cc));
    Cc.hDevice = A->hDevice;
    Cc.NodeOrdinal = VP_NODE_VIDEO;
    Cc.EngineAffinity = Aff;
    Cc.Flags.Value = 0;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof(Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual(&Cc);
    if (Nt == (NTSTATUS)0xC000000DL && Aff == 1) {
      Aff = 0;
      continue;
    }
    break;
  }
  A->hContext = Cc.hContext;
  return Nt;
}

/* ---- 命令缓冲 -------------------------------------------------------------------------------------------------- */

/* 等分页栅栏到 Value。D3DKMTMapGpuVirtualAddress 回 STATUS_PENDING 时映射只排进了分页队列，要等
   PagingFenceValue 在设备的分页栅栏上到点，GPU 才能使用这段地址（见 design.md 的"映射返回 STATUS_PENDING 时"）。
   句柄 hPagingSync 是建分页队列时返回的 monitored fence，用带事件的异步等待，上限 VP_PAGING_MS。
   返回 1 = 到点；0 = 调用被拒或超时，两种情况都写出 nt 或当前栅栏值。 */
static int
PageFenceWait (APP *A, UINT64 Value)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE   Ev;
  NTSTATUS Nt;
  DWORD    Wr;

  Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Info("cmdbuf: CreateEvent failed: gle=%lu", GetLastError());
    return 0;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = A->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &A->hPagingSync;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    Info("cmdbuf: D3DKMTWaitForSynchronizationObjectFromCpu(fence %llu) failed: nt=%s",
         (unsigned long long)Value, NtStr(Nt));
    CloseHandle(Ev);
    return 0;
  }
  Wr = WaitForSingleObject(Ev, VP_PAGING_MS);
  if (Wr != WAIT_OBJECT_0) {
    Info("cmdbuf: the mapping did not finish within %u ms (paging fence %llu, now %llu)", VP_PAGING_MS,
         (unsigned long long)Value, (unsigned long long)*A->FenceCpu);
    /* 超时那次内核的异步等待还挂着事件，不关（与 tools/kmtsmoke.c 的 WaitFence 同法） */
    return 0;
  }
  CloseHandle(Ev);
  return 1;
}

/* 建一块 64 KiB 的分配当命令缓冲：建分页队列 → 建分配 → 映射 GPU 虚拟地址 → 等映射完成 → Lock2 锁住并清零。
   这块不驻留：视频单元不读它，系统的提交入口只要一个 GPU 虚拟地址，内容全 0。只映射、锁住而不驻留时 VidMm 不写
   页表项，单元要读的分配必须另做 D3DKMTMakeResident（vdecprobe_dec.h 的 VpdBlockCreate）。
   任何一步失败返回 0，调用方把 cmdbuf 判 FAIL 并不执行测试组：没有命令缓冲时每次提交都带 0 字节，
   到不了驱动，测试组都没有可判的东西。 */
static int
CmdSetup (APP *A)
{
  D3DKMT_CREATEPAGINGQUEUE    Pq;
  D3DKMT_CREATEALLOCATION     Ca;
  D3DDDI_ALLOCATIONINFO2      Ai;
  D3DDDI_MAPGPUVIRTUALADDRESS M;
  D3DKMT_LOCK2                L;
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;

  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = A->hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0 || Pq.hPagingQueue == 0 || Pq.FenceValueCPUVirtualAddress == NULL) {
    Info("cmdbuf: D3DKMTCreatePagingQueue failed: nt=%s hPagingQueue=0x%X fence=%p", NtStr(Nt),
         (unsigned)Pq.hPagingQueue, Pq.FenceValueCPUVirtualAddress);
    return 0;
  }
  A->hPagingQueue = Pq.hPagingQueue;
  A->hPagingSync = Pq.hSyncObject;
  A->FenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;

  memset(&P, 0, sizeof(P));
  P.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P.Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | 0x56440000ull;   /* 'VD'，只作诊断 */
  P.Size = VP_CMD_BYTES;
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &P;
  Ai.PrivateDriverDataSize = (UINT)sizeof(P);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = A->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2(&Ca);
  if (Nt != 0 || Ai.hAllocation == 0) {
    Info("cmdbuf: D3DKMTCreateAllocation2(%u bytes) failed: nt=%s hAllocation=0x%X", VP_CMD_BYTES, NtStr(Nt),
         (unsigned)Ai.hAllocation);
    return 0;
  }
  A->hCmdAlloc = Ai.hAllocation;

  memset(&M, 0, sizeof(M));
  M.hPagingQueue = A->hPagingQueue;
  M.hAllocation = A->hCmdAlloc;
  M.SizeInPages = VP_CMD_BYTES / VP_PAGE_BYTES;
  M.Protection.Write = 1;
  M.DriverProtection = RKG_PROT_NOEXEC;
  Nt = D3DKMTMapGpuVirtualAddress(&M);
  if (Nt == STATUS_PENDING && M.VirtualAddress != 0) {
    /* 映射已排进分页队列，地址已给出，但要用之前必须等 PagingFenceValue 到点（见本函数末尾的等待） */
    Info("cmdbuf: D3DKMTMapGpuVirtualAddress(%u pages) is queued: nt=%s va=0x%llX paging_fence=%llu",
         (unsigned)M.SizeInPages, NtStr(Nt), (unsigned long long)M.VirtualAddress,
         (unsigned long long)M.PagingFenceValue);
  } else if (Nt != 0 || M.VirtualAddress == 0) {
    Info("cmdbuf: D3DKMTMapGpuVirtualAddress(%u pages) failed: nt=%s va=0x%llX", (unsigned)M.SizeInPages,
         NtStr(Nt), (unsigned long long)M.VirtualAddress);
    return 0;
  }
  if (M.PagingFenceValue != 0u) {
    if (PageFenceWait(A, M.PagingFenceValue) == 0) {
      return 0;
    }
  }
  A->CmdVa = M.VirtualAddress;

  memset(&L, 0, sizeof(L));
  L.hDevice = A->hDevice;
  L.hAllocation = A->hCmdAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    Info("cmdbuf: D3DKMTLock2 failed: nt=%s pData=%p", NtStr(Nt), L.pData);
    return 0;
  }
  A->CmdCpu = L.pData;
  memset(A->CmdCpu, 0, VP_CMD_BYTES);              /* 视频单元不读它，清零只为让内容确定 */
  Info("cmdbuf: va=0x%llX size=%u, locked (the unit does not read it)", (unsigned long long)A->CmdVa, VP_CMD_BYTES);
  return 1;
}

/* 命令缓冲的收尾：解锁 → 销毁分配 → 销毁分页队列。销毁上下文与设备之前调用 */
static void
CmdTeardown (APP *A)
{
  D3DKMT_UNLOCK2           U;
  D3DKMT_DESTROYALLOCATION2 Da;
  D3DDDI_DESTROYPAGINGQUEUE Dq;
  D3DKMT_HANDLE             hAlloc;

  if (A->hCmdAlloc != 0) {
    if (A->CmdCpu != NULL) {
      memset(&U, 0, sizeof(U));
      U.hDevice = A->hDevice;
      U.hAllocation = A->hCmdAlloc;
      (void)D3DKMTUnlock2(&U);
      A->CmdCpu = NULL;
    }
    hAlloc = A->hCmdAlloc;
    memset(&Da, 0, sizeof(Da));
    Da.hDevice = A->hDevice;
    Da.phAllocationList = &hAlloc;
    Da.AllocationCount = 1;
    (void)D3DKMTDestroyAllocation2(&Da);
    A->hCmdAlloc = 0;
  }
  if (A->hPagingQueue != 0) {
    memset(&Dq, 0, sizeof(Dq));
    Dq.hPagingQueue = A->hPagingQueue;
    (void)D3DKMTDestroyPagingQueue(&Dq);
    A->hPagingQueue = 0;
    A->hPagingSync = 0;
  }
}

#endif /* VDECPROBE_KMT_H */
