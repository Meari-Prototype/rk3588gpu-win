// test_kmd_sched_term.c：test_kmd_sched 的终止用例：页错误上报的队列句柄、杀组与复位前的 CSG 应答丢失、
//   TermAckDrop 注入矩阵、SUSPEND 的 CSG 先 RESUME 再 TERMINATE。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "test_kmd_sched.h"

// ---- 11. 硬件调度下的页错误上报：运行时队列句柄失效或缺失 ------------------------------------------------------------
// 板上实测（`fresh` 重启 GPU 设备之后的 `fault` 一步注入页错误）：驱动报 HWQUEUE_PAGE_FAULTED，载荷里
// 只带 FaultedHwQueue（没有 FENCE_INVALID、没有 HW_CONTEXT_VALID），dxgmms2 的 VidSchiProcessHwQueuePageFaultedDpc
// 拿它解不出队列对象，经空指针读地址 0x28 蓝屏 0xD1（小转储：句柄
// 0xFFFFA60B1C3DBB60、进度值 1、va 0x111000、PageFaultFlags 0）。FaultedHwQueue 只能填系统在本设备启动之后为这个
// 进程交来的那一个句柄（RkgHwqRtHandleLive）：核不上就降级到组的硬件上下文，再没有就只记日志、不进载荷。
//  - 句柄与进度值都在、但句柄核不上：来源是硬件上下文（FENCE_INVALID + HW_CONTEXT_VALID），载荷里没有那个句柄；
//  - 连硬件上下文都没有：Report = 0，RkgHwqReportPageFaulted 不排队中断（系统不会在那个 DPC 里遇到空对象）；
//  - 句柄核得上：载荷是 FaultedHwQueue + 进度值，标志位没有 FENCE_INVALID（与板上那一轮的差别只在这一位与句柄）。
VOID TestHwSchFaultUnknownQueueHandle(VOID)
{
  KmdCaseBegin("hwsch-pagefault-unknown-queue-handle");
  PGPU_DEVICE             Dev = SchedDevAdd();
  RKG_HWQ_FAULT_SRC       Src;
  RKG_HWQ_FAULT_PLAN      Plan;
  uint32_t                S = 0u;
  HANDLE                  hRt = (HANDLE)(ULONG_PTR)0xFFFFA60B1C3DBB60ull;   // 转储里载荷填的那个值
  HANDLE                  hProc = (HANDLE)(ULONG_PTR)0x7000;
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *N;
  ULONG                   Log = KmdLogMark();
  ULONG                   Notify;

  // 1. 表是空的（本设备启动之后系统还没交来任何句柄）：没有句柄能核上，NULL 也不算
  RkgHwqRtForgetAll();
  KCHECK(RkgHwqRtHandleLive(hRt, hProc) == FALSE && RkgHwqRtHandleLive(hRt, NULL) == FALSE &&
         RkgHwqRtHandleLive(NULL, NULL) == FALSE,
    "empty table: no runtime hw queue handle carries a vouch (live %u), and NULL is never live",
    (ULONG)RkgHwqRtHandleLive(hRt, hProc));

  // 2. 句柄与进度值都在，但句柄核不上：降级到组的硬件上下文，绝不把那个句柄填进载荷
  RtlZeroMemory(&Src, sizeof(Src));
  Src.HwSchActive = 1u;
  Src.JobValid = 1u;
  Src.JobProgress = 1ull;
  Src.JobRtHandle = (uint64_t)(ULONG_PTR)hRt;
  Src.JobRtLive = (RkgHwqRtHandleLive(hRt, hProc) != FALSE) ? 1u : 0u;
  Src.HwContext = 0xFFFF8E05A629A470ull;
  (VOID)RkgHwqFaultAttribute(&Src, &Plan, &S);
  KCHECK(S == RKG_HWQ_FAULT_SRC_HWCTX && Plan.FenceInvalid == 1u && Plan.HwContextValid == 1u &&
         Plan.HwContext == 0xFFFF8E05A629A470ull && Plan.RtHandle == 0ull && Plan.Progress == 0ull && Plan.Report == 1u,
    "handle without a vouch: the group's hw context goes out instead (source %u, hw context %p, progress %llu)",
    S, (PVOID)(ULONG_PTR)Plan.HwContext, Plan.Progress);

  // 3. 连硬件上下文都没有：Report = 0（这一条只记日志）
  RtlZeroMemory(&Src, sizeof(Src));
  Src.HwSchActive = 1u;
  Src.JobValid = 1u;
  Src.JobProgress = 1ull;
  Src.JobRtHandle = (uint64_t)(ULONG_PTR)hRt;
  Src.JobRtLive = (RkgHwqRtHandleLive(hRt, hProc) != FALSE) ? 1u : 0u;
  (VOID)RkgHwqFaultAttribute(&Src, &Plan, &S);
  KCHECK(S == RKG_HWQ_FAULT_SRC_NONE && Plan.Report == 0u && Plan.RtHandle == 0ull &&
         Plan.HwContextValid == 0u && Plan.FenceInvalid == 1u,
    "handle without a vouch and no hw context: source %u, Report %u (no payload is sent)", S, Plan.Report);

  // 4. 送出这条 Report = 0 的载荷：不排队中断，写一行原因（系统在那个 DPC 里不会拿到空对象）
  Notify = KmdNotifyCount();
  RkgHwqReportPageFaulted(Dev, &Plan, 0x111000ull, 0u, 0u, hProc);
  KCHECK(KmdNotifyCount() == Notify && KmdDpcQueued() == 0u &&
         KmdLogFind(Log, "not reported: neither the faulting job") != NULL,
    "Report 0 queues no interrupt and no DPC (notifications %lu, dpc %lu); the reason is logged",
    KmdNotifyCount(), KmdDpcQueued());

  // 5. 句柄核得上时载荷就是板上那一轮的形状：FaultedHwQueue 是它，没有 FENCE_INVALID，进度值与故障地址原样带出
  RtlZeroMemory(&Src, sizeof(Src));
  Src.HwSchActive = 1u;
  Src.JobValid = 1u;
  Src.JobProgress = 1ull;
  Src.JobRtHandle = (uint64_t)(ULONG_PTR)hRt;
  Src.JobRtLive = 1u;
  (VOID)RkgHwqFaultAttribute(&Src, &Plan, &S);
  RkgHwqReportPageFaulted(Dev, &Plan, 0x111000ull, 0u, 0u, hProc);
  N = KmdNotifyAt(Notify);
  KCHECK(S == RKG_HWQ_FAULT_SRC_JOB && KmdNotifyCount() == Notify + 1u && N != NULL &&
         N->InterruptType == DXGK_INTERRUPT_HWQUEUE_PAGE_FAULTED &&
         N->HwQueuePageFaulted.FaultedHwQueue == hRt &&
         N->HwQueuePageFaulted.FaultedFenceId == 1ull &&
         N->HwQueuePageFaulted.FaultedVirtualAddress == 0x111000ull &&
         N->HwQueuePageFaulted.PageFaultFlags == 0u,
    "a vouched handle is what goes out: type %d, queue %p, progress fence %llu, va %llx, flags 0x%x",
    (N != NULL) ? (int)N->InterruptType : -1,
    (N != NULL) ? (PVOID)N->HwQueuePageFaulted.FaultedHwQueue : NULL,
    (N != NULL) ? N->HwQueuePageFaulted.FaultedFenceId : 0ull,
    (N != NULL) ? N->HwQueuePageFaulted.FaultedVirtualAddress : 0ull,
    (N != NULL) ? (UINT)N->HwQueuePageFaulted.PageFaultFlags : 0u);

  RkgHwqRtForgetAll();
  KCHECK(RkgHwqRtHandleLive(hRt, NULL) == FALSE, "forget all drops the table again (live %u)",
    (ULONG)RkgHwqRtHandleLive(hRt, NULL));
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 槽上还有没应答的 CSG 事件时销毁上下文。开发板实测三次形状相同：组在槽上、它的硬件队列
// 一个个拆掉（每个 CS STOP 都应答），紧接着销毁上下文发 TERMINATE，固件 100 ms 不应答，判死后整个引擎复位、同引擎
// 八个槽上的组全丢。固件在同一个 req 字里还有没应答的请求位（事件位、端点配置）时不做新的状态转换，因此驱动要先把这个
// 槽的事件收走再写状态请求（panthor 在 tick_ctx_apply 之前对每个槽跑一遍 sched_process_csg_irq_locked）。
//  - Mode 0：固件的确认要等 host 收走事件位（真固件的行为）：修好之后组当场离槽、引擎不判死、不排复位。
//  - Mode 1：事件位收走之后固件仍然一次也不确认：收走事件后重发一次仍超时，写带判读的超时行与明细行，排复位、组留槽。
// 开发板实测的输入：槽 5、组 15360、CSG 的 req 有 SYNC_UPDATE 事件位未应答、ack 的状态域 START、第一次等满 100 ms。
// 事件位在 host 落笔时清除、固件只在这一刻确认 TERMINATE、重发的 20 ms 上限，都是建模真固件行为与常量的设想值。
static ULONG g_KillEvSlot = 5;
static ULONG g_KillEvMode;
static ULONG g_KillEvDoorbells;    // 全局门铃寄存器被写的次数
static ULONG g_KillEvStateAcks;    // 固件确认状态转换的次数

static BOOLEAN KillEventDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    PRKG_ENGINE            Eng = RkgEng(Dev);
    volatile CSF_CSG_INPUT  *In = Eng->Slots[g_KillEvSlot].In;
    volatile CSF_CSG_OUTPUT *Out = Eng->Slots[g_KillEvSlot].Out;

    g_KillEvDoorbells++;
    Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;        // 门铃取走了
    if (g_KillEvMode != 0) {
      return FALSE;                                  // 固件一次也不确认状态转换
    }
    if (((In->Req ^ Out->Ack) & CSF_CSG_EVT_MASK) != 0) {
      return FALSE;                                  // 还有没应答的事件位：固件不做状态转换
    }
    if ((In->Req & CSF_CSG_STATE_MASK) != (Out->Ack & CSF_CSG_STATE_MASK)) {
      Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | (In->Req & CSF_CSG_STATE_MASK);
      g_KillEvStateAcks++;
    }
  }
  return FALSE;
}

VOID TestKillPendingCsgEvent (ULONG Mode)
{
  KmdCaseBegin(Mode == 0 ? "kill-with-pending-csg-event" : "kill-with-pending-csg-event-fw-silent");
  PGPU_DEVICE            Dev = SchedDevAdd();
  PRKG_ENGINE            Eng = RkgEng(Dev);
  CSF_GLB_INPUT          GlbIn = {0};
  CSF_GLB_OUTPUT         GlbOut = {0};
  CSF_CSG_INPUT          CsgIn = {0};
  CSF_CSG_OUTPUT         CsgOut = {0};
  CSF_CS_INPUT           CsIn[3] = {{0}};
  CSF_CS_OUTPUT          CsOut[3] = {{0}};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP             *G = &Storage.Group;
  RKG_VM                 Vm = {0};
  ULONG                  mark;
  ULONG                  q;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, KillEventDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  g_KillEvSlot = 5;
  g_KillEvMode = Mode;
  g_KillEvDoorbells = 0;
  g_KillEvStateAcks = 0;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 15360;                                 // 开发板实测的组号
  G->Ref = 2;
  G->Slot = 5;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  G->QueueCount = 3;                                 // 三个硬件队列拆掉之后剩下的三个号
  for (q = 0; q < G->QueueCount; q++) {
    Storage.Queues[q].Group = G;
    Storage.Queues[q].Index = q;
    InitializeListHead(&Storage.Queues[q].Pending);
    InitializeListHead(&Storage.Queues[q].InFlight);
    G->Queues[q] = &Storage.Queues[q];
  }
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  // 现场：CSG 5 上 START 已应答，固件又置了 SYNC_UPDATE 事件位（CS 全部停掉、组没活了），host 还没收走。
  Eng->CsSlotCount = 3;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  CsgIn.Req = CSF_CSG_STATE_START | CSF_CSG_SYNC_UPDATE;
  CsgOut.Ack = CSF_CSG_STATE_START;
  for (q = 0; q < Eng->CsSlotCount; q++) {
    CsIn[q].Req = CSF_CS_STATE_STOP;
    CsOut[q].Ack = CSF_CS_STATE_STOP;
    Eng->Slots[5].CsIn[q] = &CsIn[q];
    Eng->Slots[5].CsOut[q] = &CsOut[q];
  }
  Eng->Slots[5].In = &CsgIn;
  Eng->Slots[5].Out = &CsgOut;
  Eng->Slots[5].Group = G;

  // 与 ddi.c 的 DestroyContext 同一次序：HwGate 共享 + SchedLock 下杀组（原因 = 上下文销毁）
  mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgGroupKillLocked(G, RKG_KILL_DESTROY);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  if (Mode == 0) {
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && g_KillEvStateAcks == 1 &&
           ((CsgIn.Req ^ CsgOut.Ack) & CSF_CSG_EVT_MASK) == 0 &&
           ((CsgIn.Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_TERMINATE),
      "pending SYNC_UPDATE on CSG 5, context destroyed: group state %lu, slot %ld (want %d and off the slot), engine "
      "faulted %ld (want 0), firmware state acks %lu (want 1), event acked %u, CSG ack state %u",
      G->State, G->Slot, RKG_GROUP_TERMINATED, Eng->Faulted, g_KillEvStateAcks,
      (ULONG)(((CsgIn.Req ^ CsgOut.Ack) & CSF_CSG_EVT_MASK) == 0), CsgOut.Ack & CSF_CSG_STATE_MASK);
    KCHECK(KmdLogFind(mark, "terminate request timed out") == NULL &&
           KmdLogFind(mark, "terminate request not acked") == NULL &&
           KmdLogFind(mark, "CSG ack timeout") == NULL,
      "the events were acked before the state request: no timeout line, no CSG ack reset (doorbell writes %lu)",
      g_KillEvDoorbells);
  } else {
    // 门铃还没被取走（这个模拟固件从不把 ack 抄成 req，与开发板三次现场的 req==ack 不同）：门铃按翻位信号判，
    // 第一次的 W 行写出判读与现场，重发一次仍超时之后写 E 行，
    // 组留在槽上等复位（内核 BO 不能放：固件可能还在访问那个环与接口页）。
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot == 5 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
           g_KillEvStateAcks == 0 && g_KillEvDoorbells >= 3,
      "firmware silent: group state %lu, slot %ld (want on slot 5), faulted %ld reason %u (want CSG ack timeout), "
      "firmware state acks %lu, doorbell writes %lu (want the first attempt plus one retry)",
      G->State, G->Slot, Eng->Faulted, Eng->FaultReason, g_KillEvStateAcks, g_KillEvDoorbells);
    KCHECK(KmdLogFind(mark, "terminate request not acked in 100 ms (group 15360): doorbell still pending (the firmware "
                            "has not taken the request yet)") != NULL &&
           KmdLogFind(mark, "clearing the slot's events and retrying once (20 ms)") != NULL,
      "the first attempt writes the reading and the verdict before the retry");
    KCHECK(KmdLogFind(mark, "terminate request timed out (group 15360): doorbell still pending (the firmware has not "
                            "taken the request yet), waited ") != NULL &&
           KmdLogFind(mark, "kept in slot until reset") != NULL &&
           KmdLogFind(mark, "terminate ack detail: req ") != NULL &&
           KmdLogFind(mark, "hw on 1 iface ready 1 faulted 0") != NULL,
      "the final line keeps the verdict and the slot note, and the detail line carries req/ack/doorbells/status_state");
  }
  // 用例结束：窗口与门铃由 kshim 在用例末撤销，拆除不再访问硬件（与同文件其余用例同法）。Mode 1 的组按驱动行为还在
  // 槽上（等复位），这里把槽引用与在册链摘掉，免得拆除路径走到用例栈上的组对象。
  Eng->Slots[5].Group = NULL;
  Eng->CsgSlotsUsed = 0;
  G->Slot = -1;
  RemoveEntryList(&G->WddmLink);
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 复位②③（RkgSchedPreReset）按槽跳过 CSG 应答超时的槽。开发板实测（切片
// VID-VKV-ENC:cts-encode）：一个槽的 TERMINATE 等满 100 ms、重发 20 ms 都不应答 → 判死（原因 2）；复位前那一步把原因 2 与
// ping 超时、MCU 页错误并成"固件无响应"，八个槽上的组一个都没发 TERMINATE，桌面那几组（4097～4104）一起丢。
// 现在只跳过记了账的槽（Eng->CsgAckTimeoutMask，group.c 的 RkgSchedNoteCsgAckTimeout），其余槽照常发 TERMINATE、按确认收尾。
//  - Mode 0：槽 5 的固件不确认，其余七个槽确认：七个槽上面板（ack 七次），复位前那行只点名 0x20（槽 5）。
//  - Mode 1：八个槽一个也不确认（账上是全部槽，等同"ping 也不应答"）：一次 TERMINATE 都不写，后缀点名 0xff。
//  - Mode 2：原因 2 但账为 0（固件回了坏状态之类，没有可信的按槽账）：同样一次 TERMINATE 都不写、后缀是固件无响应。
//    这一支不经过"按槽跳过"，是"没有账就不发"的保守回退，Mode 1 走不到它。
// 判据取两样：Mode 0 的确认数（七个槽应答就该有七次 ack）与那行后缀（只点名没应答的那个槽）。
static ULONG g_PreResetNoTermMask;                 // 这些槽的固件不确认 TERMINATE
static ULONG g_PreResetAckSlotMask;                // 确认了 TERMINATE 的槽
static ULONG g_PreResetStateAcks;                  // 确认的状态转换次数

static BOOLEAN PreResetDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;
  ULONG       s;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;          // 门铃取走了
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    volatile CSF_CSG_INPUT  *In = Eng->Slots[s].In;
    volatile CSF_CSG_OUTPUT *Out = Eng->Slots[s].Out;

    if (In == NULL || Out == NULL || Eng->Slots[s].Group == NULL) {
      continue;
    }
    if ((In->Req & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_TERMINATE ||
        (Out->Ack & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_TERMINATE) {
      continue;                                      // 这个槽没有等确认的终止请求
    }
    if ((g_PreResetNoTermMask & (1u << s)) != 0) {
      continue;                                      // 这个槽的固件不确认
    }
    Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | CSF_CSG_STATE_TERMINATE;
    g_PreResetAckSlotMask |= 1u << s;
    g_PreResetStateAcks++;
  }
  return FALSE;
}

VOID TestPreResetCsgAckDrop (ULONG Mode)
{
  KmdCaseBegin((Mode == 0) ? "pre-reset-csg-ack-one-slot"
                      : ((Mode == 1) ? "pre-reset-csg-ack-all-slots" : "pre-reset-csg-ack-no-account"));
  PGPU_DEVICE    Dev = SchedDevAdd();
  PRKG_ENGINE    Eng = RkgEng(Dev);
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  // 与 group.c 的组分配布局一致（RKG_GX 指向 Storage[i].TilerOom）：每组一份，组号与 VM 各用自己的。
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM Vm[RKG_MAX_CSG_SLOTS] = {0};
  ULONG  Mark;
  ULONG  s;
  ULONG  i;
  ULONG  Live = 0;
  ULONG  OnSlot = 0;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, PreResetDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  g_PreResetNoTermMask = (Mode == 0) ? (1u << 5) : ((1u << RKG_MAX_CSG_SLOTS) - 1u);   // Mode 2 不发请求，这一项不参与
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

  // 八个槽各一组，都在 START 已确认的状态上（板的现场：整卡复位前引擎上是桌面那几组）。
  Eng->CsSlotCount = 0;                              // 本用例不摆 CS 槽：终止只看 CSG 状态域
  Eng->CsgSlotCount = RKG_MAX_CSG_SLOTS;
  Eng->CsgSlotsUsed = (LONG)RKG_MAX_CSG_SLOTS;
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    RKG_GROUP *G = &Storage[s].Group;

    Vm[s].Eng = Eng;
    G->Eng = Eng;
    G->Vm = &Vm[s];
    G->Wddm = TRUE;
    G->Handle = 4097u + s;                           // 开发板上桌面那几组 4097～4104
    G->Ref = 2;
    G->Slot = (LONG)s;
    G->State = RKG_GROUP_ACTIVE;
    InitializeListHead(&G->HeldList);
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
    CsgIn[s].Req = CSF_CSG_STATE_START;
    CsgOut[s].Ack = CSF_CSG_STATE_START;
    Eng->Slots[s].In = &CsgIn[s];
    Eng->Slots[s].Out = &CsgOut[s];
    Eng->Slots[s].Group = G;
  }

  // 排复位之前按槽记账（group.c 的 RkgSchedNoteCsgAckTimeout 在杀组路径里做的那一步）：Mode 0 只有槽 5，Mode 1 全部槽，
  // Mode 2 没有账（固件回了坏状态之类）。
  Eng->CsgAckTimeoutMask = (Mode == 0) ? (1u << 5)
                                          : ((Mode == 1) ? ((1u << RKG_MAX_CSG_SLOTS) - 1u) : 0u);
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);

  for (s = 0; s < Eng->CsgSlotCount; s++) {
    if (Storage[s].Group.State == RKG_GROUP_DEAD) {
      Live++;
    }
    if (Storage[s].Group.Slot < 0 && Eng->Slots[s].Group == NULL) {
      OnSlot++;
    }
  }
  KCHECK(Live == (ULONG)Eng->CsgSlotCount && OnSlot == (ULONG)Eng->CsgSlotCount && Eng->CsgSlotsUsed == 0,
    "pre-reset leaves every group DEAD and off its slot (DEAD %lu, off slot %lu of %u; CsgSlotsUsed %ld)",
    Live, OnSlot, (ULONG)Eng->CsgSlotCount, Eng->CsgSlotsUsed);
  KCHECK(Eng->CsgAckTimeoutMask == 0,
    "the per-slot account is used up by this reset (CsgAckTimeoutMask 0x%lx, want 0)", Eng->CsgAckTimeoutMask);

  if (Mode == 0) {
    // 七个还在应答的槽各收到一次 TERMINATE 并 ack，后缀只点名没应答的那个槽。
    KCHECK(g_PreResetStateAcks == 7u && g_PreResetAckSlotMask == ((1u << RKG_MAX_CSG_SLOTS) - 1u) - (1u << 5),
      "the firmware that still answers gets a TERMINATE on each of its slots: state acks %lu (want 7), acked slots 0x%02lx "
      "(want every slot but 5)", g_PreResetStateAcks, g_PreResetAckSlotMask);
    KCHECK((CsgIn[5].Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START &&
           (CsgOut[5].Ack & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_START,
      "the slot whose request timed out gets no TERMINATE at all: req state %u, ack state %u (both want START %u, the "
      "group is left to the reset)",
      CsgIn[5].Req & CSF_CSG_STATE_MASK, CsgOut[5].Ack & CSF_CSG_STATE_MASK, (ULONG)CSF_CSG_STATE_START);
    KCHECK(KmdLogFind(Mark, "sched: pre-reset (reason 2)") != NULL &&
           KmdLogFind(Mark, "(no terminate on CSG mask 0x20: CSG ack timeout, left to the reset)") != NULL &&
           KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
      "the pre-reset line names the one skipped slot and drops the FW-unresponsive suffix (the previous implementation "
      "printed that suffix here)");
    KCHECK(KmdLogFind(Mark, "CSG terminate not acked on slots 05") == NULL,
      "the other slots acked, so no terminal-not-acked line is written");
  } else {
    KCHECK(g_PreResetStateAcks == 0u && g_PreResetAckSlotMask == 0u,
      "no TERMINATE is written (mode %lu: no slot acknowledges or there is no per-slot account): state acks %lu, "
      "acked slots 0x%02lx", Mode, g_PreResetStateAcks, g_PreResetAckSlotMask);
    for (i = 0; i < Eng->CsgSlotCount; i++) {
      if ((CsgIn[i].Req & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_START) {
        break;
      }
    }
    KCHECK(i == Eng->CsgSlotCount,
      "every CSG keeps its request field at START %u (first slot that differs: %lu)", (ULONG)CSF_CSG_STATE_START, i);
    if (Mode == 1) {
      // 账覆盖了全部槽：后缀仍然点名掩码（0xff）——“哪几个槽没应答”与“整个固件不在”
      // 是两件事：账不会因为没发终止就变成固件无响应。
      KCHECK(KmdLogFind(Mark, "(no terminate on CSG mask 0xff: CSG ack timeout, left to the reset)") != NULL &&
             KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
        "an account that covers every slot still names the mask, not the firmware-unresponsive verdict (the mask is "
        "factual; that wording belongs to reason 1/6 or to reason 2 without an account)");
    } else {
      KCHECK(KmdLogFind(Mark, "(no terminate: FW unresponsive)") != NULL &&
             KmdLogFind(Mark, "(no terminate on CSG mask") == NULL,
        "without a per-slot account the pre-reset line says the firmware is unresponsive, never the mask form (the whole "
        "firmware is gone, the same verdict as a ping timeout)");
    }
  }
  KCHECK(KmdLogFind(Mark, "sched: fault injection TermAckDrop") == NULL,
    "the drop injection is off in this case: no injection line (Dev->TermAckDrop %lu)", Dev->TermAckDrop);

  // 用例结束：槽引用与在册链摘掉，免得拆除路径走到用例栈上的组对象。
  for (s = 0; s < Eng->CsgSlotCount; s++) {
    Eng->Slots[s].Group = NULL;
    Eng->Slots[s].In = NULL;
    Eng->Slots[s].Out = NULL;
    RemoveEntryList(&Storage[s].Group.WddmLink);
  }
  Eng->CsgSlotsUsed = 0;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 注入开关 Parameters\TermAckDrop（group.c 的 RkgTermAckDropArmed）：本设备启动里第一次要发状态域 TERMINATE 的槽被定
// 下来，此后这个槽的确认当没到（重发那一次也丢）。杀组路径因此等满 100 ms、重发 20 ms 之后排复位（原因 2），组留在槽上；
// 复位②③ 按记账只跳过这一个槽。复位用过一次之后注入作废，别的槽照常确认。开关为 0 时一次都不丢。
VOID TestTermAckDrop (ULONG Switch)
{
  KmdCaseBegin((Switch != 0) ? "term-ack-drop-injected" : "term-ack-drop-off");
  RkgHostT501SnapReset();                            // 崩溃现场探针的行数预算按设备启动重来（板上由 StartDevice 清）
  PGPU_DEVICE    Dev = SchedDevAdd();
  PRKG_ENGINE    Eng = RkgEng(Dev);
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP *G = &Storage.Group;
  RKG_VM     Vm = {0};
  ULONG      Mark;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, PreResetDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->TermAckDrop = Switch;                         // GpuReadTermAckDropSwitch 读过参数键之后的样子
  Dev->TermAckDropUsed = FALSE;
  g_PreResetNoTermMask = 0;                          // 固件每次都确认：丢的是驱动侧的判定
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4105;
  G->Ref = 2;
  G->Slot = 3;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);
  CsgIn.Req = CSF_CSG_STATE_START;
  CsgOut.Ack = CSF_CSG_STATE_START;
  Eng->CsSlotCount = 0;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[3].In = &CsgIn;
  Eng->Slots[3].Out = &CsgOut;
  Eng->Slots[3].Group = G;

  // 与 ddi.c 的 DestroyContext 同一次序：HwGate 共享 + SchedLock 下杀组（原因 = 上下文销毁）
  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  RkgGroupKillLocked(G, RKG_KILL_DESTROY);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);

  if (Switch != 0) {
    KCHECK(G->Slot == 3 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
           Eng->CsgAckTimeoutMask == (1u << 3) && g_PreResetStateAcks == 1u,
      "the ack the firmware sent is treated as not arrived: group still on slot %ld, faulted %ld reason %u (want the CSG "
      "ack timeout), account 0x%02lx (want slot 3), firmware state acks %lu (want 1: it did ack)",
      G->Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, g_PreResetStateAcks);
    KCHECK(KmdLogFind(Mark, "): CSG 3 TERMINATE ack treated as not arrived") != NULL &&
           KmdLogFind(Mark, "kept in slot until reset") != NULL,
      "the injection line names the slot and the kill path keeps the group on it until the reset");
    // 崩溃现场定位探针（group.c 的 RkgT501SnapSlotLocked）：注入开着时终止带一行槽现场，槽号、组、req/ack 状态域都在行里。
    KCHECK(KmdLogFind(Mark, "X-T501 snap: ack drop injection 0x00000001") != NULL &&
           KmdLogFind(Mark, "X-T501 snap kill slot 3 group 4105") != NULL,
      "the crash-site probe writes one line per slot handled on the kill path (summary %s, slot line %s)",
      KmdLogFind(Mark, "X-T501 snap:") ? "written" : "missing",
      KmdLogFind(Mark, "X-T501 snap kill slot") ? "written" : "missing");

    // 复位②③ 用过一次之后注入作废：另一个槽上的组照常终止，也没有第二行注入。
    {
      struct {
        RKG_GROUP Group;
        RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
        ULONG     TilerOom;
      } Next = {0};
      RKG_GROUP *G2 = &Next.Group;
      RKG_VM     Vm2 = {0};

      // 槽 3 上的旧组按驱动行为留在槽上（等复位）：这里手工摘掉，免得拆除路径走到用例栈上的组对象。
      Eng->Slots[3].Group = NULL;
      G->Slot = -1;
      Eng->CsgSlotsUsed = 0;
      CsgIn.Req = CSF_CSG_STATE_START;
      CsgOut.Ack = CSF_CSG_STATE_START;

      Vm2.Eng = Eng;
      G2->Eng = Eng;
      G2->Vm = &Vm2;
      G2->Wddm = TRUE;
      G2->Handle = 4106;
      G2->Ref = 2;
      G2->Slot = 6;
      G2->State = RKG_GROUP_ACTIVE;
      InitializeListHead(&G2->HeldList);
      InsertTailList(&Eng->WddmGroups, &G2->WddmLink);
      // 固件不再确认那一次请求留下的 req 位：新组的槽从 START 起。
      Eng->Slots[6].In = &CsgIn;
      Eng->Slots[6].Out = &CsgOut;
      Eng->Slots[6].Group = G2;
      Eng->CsgSlotsUsed = 1;
      Eng->Faulted = 0;                              // 复位⑧ 清判死标志（之后才是新的一组）
      Dev->TermAckDropUsed = TRUE;                   // 复位②③ 用过一次的样子
      Mark = KmdLogMark();
      RkgHwGateShared(Eng);
      RkgLockAcquire(&Eng->SchedLock);
      RkgGroupKillLocked(G2, RKG_KILL_DESTROY);
      RkgLockRelease(&Eng->SchedLock);
      RkgHwGateRelease(Eng);
      KCHECK(G2->State == RKG_GROUP_TERMINATED && G2->Slot < 0 && g_PreResetStateAcks == 2u &&
             KmdLogFind(Mark, "sched: fault injection TermAckDrop") == NULL,
        "after the one drop is used up the next terminate is acknowledged as usual: state %lu, slot %ld, state acks %lu "
        "(want 2 in all), injection line %s", G2->State, G2->Slot, g_PreResetStateAcks,
        KmdLogFind(Mark, "sched: fault injection TermAckDrop") ? "written" : "not written");
      Eng->Slots[6].Group = NULL;
      Eng->CsgSlotsUsed = 0;
      RemoveEntryList(&G2->WddmLink);
    }
    Eng->Faulted = 0;
    Eng->CsgAckTimeoutMask = 0;
    RemoveEntryList(&G->WddmLink);
  } else {
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           KmdLogFind(Mark, "sched: fault injection TermAckDrop") == NULL &&
           KmdLogFind(Mark, "X-T501 snap") == NULL,
      "switch off: the group is terminated on the slot and leaves it (state %lu, slot %ld), engine faulted %ld, account "
      "0x%lx, no injection line, probe line %s", G->State, G->Slot, Eng->Faulted, Eng->CsgAckTimeoutMask,
      KmdLogFind(Mark, "X-T501 snap") ? "written" : "not written");
    RemoveEntryList(&G->WddmLink);
  }
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 注入矩阵：Parameters\TermAckDrop 的位域（取值的含义见 docs/kmd/recovery/engine-reset/reference.md） -----------
// 位域（值 >= 2 时）：bit[7:0] 槽掩码（0 = 自动：本设备启动里第一个发出被丢类型状态请求的槽）；bit[11:8] 丢该槽第几次
// 同类状态请求（0 = 每一次，含重发；1 = 只丢第一次、重发照常确认）；bit16 = TERMINATE、bit17 = SUSPEND、
// bit18 = START/RESUME。下面五个用例一个格一个场景，槽的现场与门铃回调沿用 TestPreResetCsgAckDrop 的那一套：
// g_PreResetNoTermMask 的位 = 该槽的固件不确认 TERMINATE（其余槽照常确认），所以每个用例都能同时判"注入把确认当没到"
// 与"复位②③ 只跳过记了账的槽"。注入是驱动侧判定，不动硬件与接口页：固件在门铃回调里照常确认。
#define T501_DROP_TERM  0x00010000u                  // 位 16：丢 TERMINATE 的确认；槽掩码 0 = 自动选槽
#define T501_DROP_SUSP  0x00020000u                  // 位 17：丢 SUSPEND 的确认
#define T501_DROP_FIRST 0x00000100u                  // 位 [11:8] = 1：只丢第一次，重发照常确认
#define T501_SLOT_MASK  ((1u << RKG_MAX_CSG_SLOTS) - 1u)   // 八个槽的掩码

// 注入矩阵的共用现场：引擎 READY、固件在跑（含全局门铃）、First 起的 Count 个槽各一组在 START 已确认上（板上整卡
// 复位前引擎上桌面那几组的样子），Dev->TermAckDrop 写成用例给的位域值，文件级的槽号与计数按设备启动清一遍。
static PGPU_DEVICE MatrixRigUpDoor (T501_GROUP_STORAGE *Storage, RKG_VM *Vms, CSF_CSG_INPUT *In, CSF_CSG_OUTPUT *Out,
                                    CSF_GLB_INPUT *GlbIn, CSF_GLB_OUTPUT *GlbOut, ULONG TermAckDrop, ULONG First,
                                    ULONG Count, KSHIM_MMIO_WRITE_FN *Doorbell)
{
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       s;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, Doorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = GlbIn;
  Dev->Fw.GlbOut = GlbOut;
  Dev->TermAckDrop = TermAckDrop;                    // GpuReadTermAckDropSwitch 读过参数键之后的样子（直接赋值，不读注册表）
  Dev->TermAckDropUsed = FALSE;
  RkgSchedResetTermAckDrop();                        // 每次设备启动清文件级的槽号与注入行计数
  RkgHostTermAckDropArmAt(0);                        // 静默期关掉：用例在设备启动后 1 s 上就发请求（开发板的切片是在
                                                     // StartDevice 二十多秒之后才跑步骤，静默期那一条由 arm-delay 用例单独核）
  g_PreResetNoTermMask = 0;
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

  Eng->CsSlotCount = 0;                              // 本组用例不摆 CS 槽：终止只看 CSG 状态域
  Eng->CsgSlotCount = RKG_MAX_CSG_SLOTS;
  Eng->CsgSlotsUsed = (LONG)Count;
  for (s = 0; s < Count; s++) {
    RKG_GROUP *G = &Storage[s].Group;

    Vms[s].Eng = Eng;
    G->Eng = Eng;
    G->Vm = &Vms[s];
    G->Wddm = TRUE;
    G->Handle = 4097u + s;                           // 板上桌面那几组 4097～4104
    G->Ref = 2;
    G->Slot = (LONG)(First + s);
    G->State = RKG_GROUP_ACTIVE;
    InitializeListHead(&G->HeldList);
    InsertTailList(&Eng->WddmGroups, &G->WddmLink);
    In[s].Req = CSF_CSG_STATE_START;
    Out[s].Ack = CSF_CSG_STATE_START;
    Eng->Slots[First + s].In = &In[s];
    Eng->Slots[First + s].Out = &Out[s];
    Eng->Slots[First + s].Group = G;
  }
  return Dev;
}

// 缺省门铃（只确认 TERMINATE，按槽控制谁不应答）：注入矩阵的那些格子用它。
static PGPU_DEVICE MatrixRigUp (T501_GROUP_STORAGE *Storage, RKG_VM *Vms, CSF_CSG_INPUT *In, CSF_CSG_OUTPUT *Out,
                                CSF_GLB_INPUT *GlbIn, CSF_GLB_OUTPUT *GlbOut, ULONG TermAckDrop, ULONG First,
                                ULONG Count)
{
  return MatrixRigUpDoor(Storage, Vms, In, Out, GlbIn, GlbOut, TermAckDrop, First, Count, PreResetDoorbell);
}

// 用例结束：槽引用与在册链摘掉（组对象在用例栈上，拆除路径不能走到它们），判死标志、按槽的账与注入开关改回去。
static VOID MatrixRigDown (PGPU_DEVICE Dev, T501_GROUP_STORAGE *Storage, ULONG First, ULONG Count)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       s;

  for (s = 0; s < Count; s++) {
    Eng->Slots[First + s].Group = NULL;
    Eng->Slots[First + s].In = NULL;
    Eng->Slots[First + s].Out = NULL;
    RemoveEntryList(&Storage[s].Group.WddmLink);
  }
  Eng->CsgSlotsUsed = 0;
  Eng->Faulted = 0;
  Eng->FaultReason = 0;
  Eng->CsgAckTimeoutMask = 0;
  Dev->TermAckDrop = 0;
  Dev->TermAckDropUsed = FALSE;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
}

// S1（场景表 0x00010000）：单槽终止不应答、槽号自动。本设备启动里第一个要发状态域 TERMINATE 的槽被定下来（这里是唯一走
// 杀组路径的槽 5），固件确认了也当没到：杀组路径等满 100 ms、重发 20 ms 之后排复位（原因 2），组留槽；复位②③ 按记账
// 只跳过这一个槽，其余七个槽照常 TERMINATE 并按确认收尾。后缀点名 0x20，不再是"固件无响应"。
VOID TestMatrixAutoTerm (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-auto-term");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM, 0,
                                       RKG_MAX_CSG_SLOTS);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：丢的是驱动侧的判定（自动选槽应当选中槽 5）
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[5].Group);
  KCHECK(Storage[5].Group.Slot == 5 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
         Eng->CsgAckTimeoutMask == (1u << 5) && Eng->ResetPending == 0,
    "0x%08lx: the auto-chosen slot (the first that has to send TERMINATE) keeps its group on slot %ld, engine faulted "
    "%ld reason %lu (want the CSG ack timeout), account 0x%02lx (want slot 5), ResetPending %ld (nothing is queued: "
    "WDDM waits for the VidSch TDR)",
    T501_DROP_TERM, Storage[5].Group.Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "CSG 5 terminate request timed out") != NULL,
    "the injection line names the drop and the kill path writes the same timeout line as on the board (the group stays "
    "on slot 5 until the reset)");

  // 杀组那一次也走过门铃、也确认过一次 TERMINATE：复位②③ 的计数从零开始，只算它自己发的那一轮。
  g_PreResetStateAcks = 0;
  g_PreResetAckSlotMask = 0;
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
  KCHECK(g_PreResetStateAcks == 7u && g_PreResetAckSlotMask == (T501_SLOT_MASK - (1u << 5)),
    "pre-reset lets the seven slots that still answer terminate (state acks %lu, acked slots 0x%02lx, want 7 and "
    "everything but slot 5)", g_PreResetStateAcks, g_PreResetAckSlotMask);
  KCHECK(KmdLogFind(Mark, "pre-reset group 4102 CSG 5") != NULL,
    "slot 5 is the only one the reset leaves alone: its group is named by the per-group pre-reset line with terminate 0 "
    "(the firmware did ack the kill path's request; the loss is the driver-side injection), line %s",
    KmdLogFind(Mark, "pre-reset group 4102 CSG 5") ? "written" : "missing");
  KCHECK(KmdLogFind(Mark, "(no terminate on CSG mask 0x20: CSG ack timeout, left to the reset)") != NULL &&
         KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
    "the pre-reset line names the one skipped slot and drops the FW-unresponsive suffix");
  KCHECK(Dev->TermAckDropUsed && KmdLogFind(Mark, "used up by this reset") != NULL,
    "this device start's one drop is used up by the reset it caused: later TERMINATEs are acknowledged as usual");
  MatrixRigDown(Dev, Storage, 0, RKG_MAX_CSG_SLOTS);
  KmdCaseEnd();
}

// S2（场景表 0x00020000 / 0x00030000）：单槽挂起不应答。摆法与 TestSuspAckDrop 相同——槽 7 上一笔中途抢占的 SUSPEND
// 已发出、固件也确认了（两边 CSG 状态位相同），位 17 把结论当成没确认：不解绑、不收尾，到上限（中途抢占 900000 us）
// 后按 ESCALATE 升级成终止。升级那一发 TERMINATE 由位 16 决定：
//  - 0x00020000（只丢 SUSPEND）：升级的 TERMINATE 照常确认 → 组离槽、引擎不 faulted、没有账、没有复位；
//  - 0x00030000（SUSPEND 与 TERMINATE 都丢 = 场景表的"同 S1 的后缀与掩码"）：终止也不判到 → 组留槽、原因 2、
//    账 = 这一个槽，复位②③ 只跳过它、后缀点名 0x80。
VOID TestMatrixSuspDrop (ULONG Value)
{
  KmdCaseBegin(((Value & T501_DROP_TERM) != 0) ? "pre-reset-csg-ack-matrix-susp-term"
                                                : "pre-reset-csg-ack-matrix-susp");
  CSF_GLB_INPUT  GlbIn = {0};
  CSF_GLB_OUTPUT GlbOut = {0};
  CSF_CSG_INPUT  CsgIn = {0};
  CSF_CSG_OUTPUT CsgOut = {0};
  // 与 group.c 的组分配布局一致（RKG_GX 指向 Storage.TilerOom），由本用例持有组与槽引用。
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } Storage = {0};
  RKG_GROUP   *G = &Storage.Group;
  RKG_VM       Vm = {0};
  PGPU_DEVICE  Dev = SchedDevAdd();
  PRKG_ENGINE  Eng = RkgEng(Dev);
  ULONG        Mark;

  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, FinishHangDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = &GlbIn;
  Dev->Fw.GlbOut = &GlbOut;
  Dev->TermAckDrop = Value;                          // 位 17 = 丢 SUSPEND；位 16 = 连升级的 TERMINATE 也丢
  Dev->TermAckDropUsed = FALSE;
  RkgSchedResetTermAckDrop();
  RkgHostTermAckDropArmAt(0);                        // 静默期关掉（见 MatrixRigUp 的注释）
  g_PreResetNoTermMask = 0;                          // 固件对槽 7 的 TERMINATE 照常确认（FinishHangDoorbell）
  g_PreResetAckSlotMask = 0;
  g_PreResetStateAcks = 0;

  Vm.Eng = Eng;
  G->Eng = Eng;
  G->Vm = &Vm;
  G->Wddm = TRUE;
  G->Handle = 4105;
  G->Ref = 2;
  G->Slot = 7;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  // 槽 7 上一次中途抢占的 SUSPEND 已发出、固件确认了（与 TestSuspAckDrop 同一现场）。
  CsgIn.Req = 0x30000000u | CSF_CSG_STATE_SUSPEND;
  CsgOut.Ack = CsgIn.Req;
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[7].In = &CsgIn;
  Eng->Slots[7].Out = &CsgOut;
  Eng->Slots[7].Group = G;
  Eng->Slots[7].Susp.Origin = RKG_SUSP_PREEMPT;
  Eng->Slots[7].Susp.SentAt = GpuNow100ns();
  Eng->PreemptWaiting = TRUE;
  Eng->PreemptWaitFenceId = 1;
  Eng->PreemptSuspWaits = 1;
  Dev->LastCompletedFenceId = 5329;
  Dev->LastSubmittedFenceId = 5329;                  // 没有在途提交：升级不扣报，WaitForTdr 为假

  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G->State == RKG_GROUP_ACTIVE && G->Slot == 7 && Eng->Slots[7].Susp.Origin == RKG_SUSP_PREEMPT &&
         KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "CSG 7 SUSPEND ack treated as not arrived") != NULL,
    "0x%08lx: the acknowledged SUSPEND of slot 7 is treated as not arrived (state %lu, slot %ld, origin %02lx kept), "
    "injection line %s", Value, G->State, G->Slot, Eng->Slots[7].Susp.Origin,
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing");

  kshim_clock_advance_us(RKG_PREEMPT_ANSWER_LIMIT_US + 1u);
  Mark = KmdLogMark();
  RkgHwGateShared(Eng);
  RkgLockAcquire(&Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(Eng, NULL);
  RkgLockRelease(&Eng->SchedLock);
  RkgHwGateRelease(Eng);
  KCHECK(G->Timedout && KmdLogFind(Mark, "suspend request not acked") != NULL,
    "past the limit the dropped ack escalates to TERMINATE: Timedout %u, escalation line %s", G->Timedout,
    KmdLogFind(Mark, "suspend request not acked") ? "written" : "missing");

  if ((Value & T501_DROP_TERM) != 0) {
    // 升级的那一发 TERMINATE 也不判到：组留槽等复位，账里只有这一个槽。
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot == 7 && Eng->Faulted != 0 &&
           Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT && Eng->CsgAckTimeoutMask == (1u << 7) &&
           Eng->ResetPending == 0,
      "the escalated TERMINATE is dropped for the same slot: group stays on slot %ld (state %lu), engine faulted %ld "
      "reason %lu (want the CSG ack timeout), account 0x%02lx (want slot 7)", G->Slot, G->State, Eng->Faulted,
      Eng->FaultReason, Eng->CsgAckTimeoutMask);
    g_PreResetStateAcks = 0;                       // 升级那一条路径也走过门铃：复位②③ 的计数从零开始
    g_PreResetAckSlotMask = 0;
    Mark = KmdLogMark();
    RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
    KCHECK(g_PreResetStateAcks == 0u &&
           KmdLogFind(Mark, "(no terminate on CSG mask 0x80: CSG ack timeout, left to the reset)") != NULL &&
           KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
      "pre-reset skips exactly the accounted slot: state acks %lu (want 0: it is the only group), suffix names 0x80",
      g_PreResetStateAcks);
  } else {
    // 只有 SUSPEND 被丢：升级的 TERMINATE 照常确认，组离槽，引擎不判死。
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           Eng->ResetPending == 0,
      "only the SUSPEND is dropped: the escalated TERMINATE is acknowledged, the group leaves the slot (state %lu, "
      "slot %ld), engine faulted %ld (want 0), account 0x%02lx (want 0), ResetPending %ld (want 0)", G->State, G->Slot,
      Eng->Faulted, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  }

  RkgSchedResetTermAckDrop();
  RkgHostTermAckDropArmAt(0);
  Eng->Slots[7].Group = NULL;
  Eng->Slots[7].In = NULL;
  Eng->Slots[7].Out = NULL;
  Eng->CsgSlotsUsed = 0;
  Eng->Faulted = 0;
  Eng->FaultReason = 0;
  Eng->CsgAckTimeoutMask = 0;
  RemoveEntryList(&G->WddmLink);
  Dev->TermAckDrop = 0;
  Dev->TermAckDropUsed = FALSE;
  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// S3（场景表 0x00010003）：两槽同时不应答。槽掩码写两位（槽 0 与槽 1）：两个槽的杀组路径各自等满 100 ms 后都不判死对方，
// 账里攒成 0x03（第二笔复位请求按 RkgResetRequest 的门是空操作，不叠加一次复位）；复位②③ 那行点名 0x03、两组都不发
// TERMINATE、其余六个槽照常确认。
VOID TestMatrixTwoSlots (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-two-slots");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM | 0x3u, 0,
                                       RKG_MAX_CSG_SLOTS);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：两个槽是注入按掩码丢的，不是固件不应答
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);
  KCHECK(Storage[0].Group.Slot == 0 && Eng->Faulted != 0 && Eng->CsgAckTimeoutMask == (1u << 0),
    "the first of the two masked slots is dropped and accounted alone: slot %ld, faulted %ld, account 0x%02lx",
    Storage[0].Group.Slot, Eng->Faulted, Eng->CsgAckTimeoutMask);
  MatrixKill(Eng, &Storage[1].Group);
  KCHECK(Storage[1].Group.Slot == 1 && Eng->Faulted != 0 && Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT &&
         Eng->CsgAckTimeoutMask == 0x3u && Eng->ResetPending == 0,
    "the second masked slot is dropped too and joins the same account: slot %ld, faulted %ld reason %lu, account "
    "0x%02lx (want 0x03), ResetPending %ld (want 0: the second request is a no-op once the engine is faulted)",
    Storage[1].Group.Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogCount(Mark, "fault injection TermAckDrop") >= 2u,
    "both slots are named by the injection lines (%lu lines, want at least 2)",
    KmdLogCount(Mark, "fault injection TermAckDrop"));

  g_PreResetStateAcks = 0;                           // 两次杀组各走过一次门铃：复位②③ 的计数从零开始
  g_PreResetAckSlotMask = 0;
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_CSG_ACK_TIMEOUT);
  KCHECK(g_PreResetStateAcks == 6u && g_PreResetAckSlotMask == (T501_SLOT_MASK - 0x3u),
    "pre-reset lets the six remaining slots terminate (state acks %lu, acked slots 0x%02lx, want 6 and everything but "
    "0 and 1)", g_PreResetStateAcks, g_PreResetAckSlotMask);
  KCHECK(KmdLogFind(Mark, "pre-reset group 4097 CSG 0") != NULL &&
         KmdLogFind(Mark, "pre-reset group 4098 CSG 1") != NULL,
    "both accounted groups are named by the per-group pre-reset lines with terminate 0 (the firmware acked both kill "
    "paths; the loss is the driver-side injection)");
  KCHECK(KmdLogFind(Mark, "(no terminate on CSG mask 0x03: CSG ack timeout, left to the reset)") != NULL &&
         KmdLogFind(Mark, "(no terminate: FW unresponsive)") == NULL,
    "the pre-reset line names both skipped slots and keeps the mask form (the per-slot account is factual)");
  MatrixRigDown(Dev, Storage, 0, RKG_MAX_CSG_SLOTS);
  KmdCaseEnd();
}

// S4（场景表：PING 也不应答）：原因 1（RKGPU_RESET_PING_TIMEOUT）与按槽的账同时在场时，账不能把"整个固件不响应"降成
// "几个槽没应答"：复位②③ 一个 TERMINATE 都不写，后缀是固件无响应。注入（切片的做法是与 TermAckDrop 同时置 1）在这
// 一支里一次都用不上——没有请求可丢，所以没有注入行。
VOID TestMatrixPingUnresponsive (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-ping");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, 1u, 0, RKG_MAX_CSG_SLOTS);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;
  ULONG              i;
  ULONG              Differ = RKG_MAX_CSG_SLOTS;

  Eng->CsgAckTimeoutMask = 1u << 5;                  // 有账：一个槽的请求没应答过（就在 ping 超时之前）
  Mark = KmdLogMark();
  RkgSchedPreReset(Eng, RKGPU_RESET_PING_TIMEOUT);
  for (i = 0; i < (ULONG)Eng->CsgSlotCount; i++) {
    if ((CsgIn[i].Req & CSF_CSG_STATE_MASK) != CSF_CSG_STATE_START) {
      Differ = i;
      break;
    }
  }
  KCHECK(Differ == RKG_MAX_CSG_SLOTS && g_PreResetStateAcks == 0u && g_PreResetAckSlotMask == 0u,
    "a per-slot account does not soften reason 1: no TERMINATE is written on any slot (first slot that differs: %lu, "
    "state acks %lu, acked slots 0x%02lx)", Differ, g_PreResetStateAcks, g_PreResetAckSlotMask);
  KCHECK(KmdLogFind(Mark, "sched: pre-reset (reason 1)") != NULL &&
         KmdLogFind(Mark, "(no terminate: FW unresponsive)") != NULL &&
         KmdLogFind(Mark, "(no terminate on CSG mask") == NULL,
    "the pre-reset line carries the FW-unresponsive suffix, never the mask form");
  KCHECK(KmdLogFind(Mark, "ack treated as not arrived") == NULL && Eng->CsgAckTimeoutMask == 0,
    "nothing is dropped on this path (no drop line) and the account is used up by the reset (CsgAckTimeoutMask 0x%lx)",
    Eng->CsgAckTimeoutMask);
  MatrixRigDown(Dev, Storage, 0, RKG_MAX_CSG_SLOTS);
  KmdCaseEnd();
}

// S5（场景表 0x00010100）：只丢第一次请求，重发照常确认。唯一的组在槽 3（自动选槽选中它）：第一次 TERMINATE 的确认被
// 丢（100 ms 那次），20 ms 的重发照常确认 → 杀组路径不判死：组终止离槽、引擎不 faulted、没有账、没有排复位。
VOID TestMatrixFirstOnly (VOID)
{
  KmdCaseBegin("pre-reset-csg-ack-matrix-first-only");
  T501_GROUP_STORAGE Storage[1] = {{0}};
  RKG_VM             Vms[1] = {{0}};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[1] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[1] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUp(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM | T501_DROP_FIRST,
                                       3, 1);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：这一格丢的是驱动侧的判定，且只丢第一次
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);
  KCHECK(Storage[0].Group.State == RKG_GROUP_TERMINATED && Storage[0].Group.Slot < 0 && Eng->Faulted == 0 &&
         Eng->CsgAckTimeoutMask == 0 && Eng->ResetPending == 0,
    "0x%08lx (drop the first attempt only): the retried TERMINATE is acknowledged, so the kill path does not fault the "
    "engine (state %lu, slot %ld, faulted %ld, account 0x%02lx, ResetPending %ld)",
    T501_DROP_TERM | T501_DROP_FIRST, Storage[0].Group.State, Storage[0].Group.Slot, Eng->Faulted,
    Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "terminate request not acked in 100 ms") != NULL &&
         KmdLogFind(Mark, "terminate confirmed on retry #1") != NULL,
    "the first attempt is treated as not arrived and the retry confirms (injection line %s, first-attempt line %s, "
    "retry line %s)",
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing",
    KmdLogFind(Mark, "terminate request not acked in 100 ms") ? "written" : "missing",
    KmdLogFind(Mark, "terminate confirmed on retry #1") ? "written" : "missing");
  MatrixRigDown(Dev, Storage, 3, 1);
  KmdCaseEnd();
}

// ---- 定因落地：应答状态是 SUSPEND 的 CSG 先 RESUME 再 TERMINATE ----------------------------------------------------
// 开发板实测（切片 VID-VKV-DEC:cts-video，cts-klog.txt 第 74315～74318 行；同一组 5865、同一槽 2）：
// 直接发 TERMINATE 固件不应答（等满 100 ms、重发 20 ms 也不应答）；"先等 STATUS_STATE 的 IS_IDLE 再发"20.8 ms 仍不应答；
// "先 RESUME、等它的 ack、再发 TERMINATE"194 µs 就应答。驱动按定因取后者：ack 状态是 SUSPEND 时先 RESUME。
//
// 固件模型（SuspTermDoorbell）取开发板现场的形状：
//  - 门铃一律被取走（GlbOut->Ack = GlbIn->Req）；
//  - 状态域是 SUSPEND 时收到的 TERMINATE 不确认（状态域不变）——固件不接这次转换；
//  - RESUME 确认并把状态域改回 START；此后的 TERMINATE 确认；
//  - g_SuspTermAckResume = FALSE 时连 RESUME 也不确认（固件真的不响应）；
//  - 这个槽收到的状态请求按先后记进 g_SuspTermOrder，用例据此核次序。
#define T497_SLOT 2u

static ULONG   g_SuspTermOrder[8];
static ULONG   g_SuspTermSteps;
static BOOLEAN g_SuspTermAckResume = TRUE;
static ULONG   g_SuspTermLastReq;                   // 上一笔看到的 req 字（同样的字再来一次不算新请求）
// 在途的那一笔 SUSPEND（term-csg-suspend-in-flight）：进门时 req 状态已经是 SUSPEND、ack 还停在 START。板上那一笔是
// 换槽时发出去的，门铃已经被取走，固件在几十 µs 内做完；kshim 没有"过一会儿自己完成"这一维，所以把完成挂在门铃上：
// 杀组路径开头的事件收位写下的门铃只把门铃取走（ack 还是 START，与板上那一刻一致），下一个门铃才把 SUSPEND 做完
// （ack → SUSPEND）。驱动要是先把 TERMINATE 写进 req（覆写了在途的那一笔），做完那一刻留下的是 req=TERMINATE、
// ack=SUSPEND——板上那个拒收签名；驱动要是先等它落定（RkgCsgWaitStateInFlightLocked 只挂门铃不改 req），做完之后
// req 里还是 SUSPEND，之后才是 RESUME 与 TERMINATE。
static BOOLEAN g_SuspTermInFlight;                  // 进门时那一笔 SUSPEND 还没落定
static ULONG   g_SuspTermBells;                     // 这一个用例里门铃被写了几个（见上一条：第 2 个才做完）

static BOOLEAN SuspTermDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_ENGINE Eng;
  volatile CSF_CSG_INPUT  *In;
  volatile CSF_CSG_OUTPUT *Out;
  ULONG Want, Cur;

  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa != GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    return FALSE;
  }
  Eng = RkgEng(Dev);
  Dev->Fw.GlbOut->Ack = Dev->Fw.GlbIn->Req;          // 门铃取走了（与板上现场一致：门铃两位相同）
  In = Eng->Slots[T497_SLOT].In;
  Out = Eng->Slots[T497_SLOT].Out;
  if (In == NULL || Out == NULL) {
    return FALSE;
  }
  if (g_SuspTermInFlight) {
    if (++g_SuspTermBells >= 2u) {
      // 在途的 SUSPEND：第二个门铃就是固件把它做完的那一刻（ack → SUSPEND）。做完之后 req 里已经不是它了：驱动先写了
      // TERMINATE 的话，这里留下的是 ack=SUSPEND、req=TERMINATE（板上签名），这一笔不算新的状态请求。
      g_SuspTermInFlight = FALSE;
      if (g_SuspTermSteps < RTL_NUMBER_OF(g_SuspTermOrder)) {
        g_SuspTermOrder[g_SuspTermSteps++] = CSF_CSG_STATE_SUSPEND;
      }
      Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | CSF_CSG_STATE_SUSPEND;
      g_SuspTermLastReq = In->Req;
    }
    return FALSE;
  }
  Want = In->Req & CSF_CSG_STATE_MASK;
  Cur = Out->Ack & CSF_CSG_STATE_MASK;
  if (In->Req == g_SuspTermLastReq) {
    return FALSE;                                    // 不是新请求（同一个 req 字的重复门铃）
  }
  g_SuspTermLastReq = In->Req;
  if (g_SuspTermSteps < RTL_NUMBER_OF(g_SuspTermOrder)) {
    g_SuspTermOrder[g_SuspTermSteps++] = Want;
  }
  if (Want == CSF_CSG_STATE_TERMINATE && Cur == CSF_CSG_STATE_SUSPEND) {
    return FALSE;                                    // 停在 SUSPEND 时不接 TERMINATE（板上的签名：ack 状态没变）
  }
  if (Want == CSF_CSG_STATE_RESUME && !g_SuspTermAckResume) {
    return FALSE;                                    // 固件真的不响应
  }
  Out->Ack = (Out->Ack & ~CSF_CSG_STATE_MASK) | Want;
  return FALSE;
}

// 摆一个槽上的组：Acked = 那一刻的状态域（SUSPEND / START），其余与板上现场一致。
static RKG_GROUP *SuspTermRigUp (T501_GROUP_STORAGE *Storage, RKG_VM *Vm, CSF_GLB_INPUT *GlbIn,
                                 CSF_GLB_OUTPUT *GlbOut, CSF_CSG_INPUT *CsgIn, CSF_CSG_OUTPUT *CsgOut,
                                 ULONG Acked, PGPU_DEVICE *DevOut)
{
  PGPU_DEVICE Dev = SchedDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  RKG_GROUP  *G = &Storage->Group;

  g_SuspTermSteps = 0;
  g_SuspTermLastReq = 0;
  g_SuspTermInFlight = FALSE;
  g_SuspTermBells = 0;
  RtlZeroMemory(g_SuspTermOrder, sizeof(g_SuspTermOrder));
  EngineReady(Eng);
  Eng->EngineReset = 1;
  Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, SuspTermDoorbell, Dev);
  Dev->HwOn = TRUE;
  Dev->Fw.IfaceReady = TRUE;
  Dev->Fw.GlbIn = GlbIn;
  Dev->Fw.GlbOut = GlbOut;

  Vm->Eng = Eng;
  G->Eng = Eng;
  G->Vm = Vm;
  G->Wddm = TRUE;
  G->Handle = 5865;                                  // 板上那一组
  G->Ref = 2;
  G->Slot = (LONG)T497_SLOT;
  G->State = RKG_GROUP_ACTIVE;
  InitializeListHead(&G->HeldList);
  InsertTailList(&Eng->WddmGroups, &G->WddmLink);

  CsgIn->Req = 0x20000000u | Acked;                  // 状态域停在这个状态（req 与 ack 相同：已经没有在途的状态转换）
  CsgOut->Ack = CsgIn->Req;
  Eng->CsSlotCount = 0;                              // 终止只看 CSG 状态域
  Eng->CsgSlotCount = 8;
  Eng->CsgSlotsUsed = 1;
  Eng->Slots[T497_SLOT].In = CsgIn;
  Eng->Slots[T497_SLOT].Out = CsgOut;
  Eng->Slots[T497_SLOT].Group = G;
  *DevOut = Dev;
  return G;
}

// Mode 0：应答状态 SUSPEND、固件接 RESUME 再 TERMINATE → 先 RESUME 后 TERMINATE 各一笔，组当场离槽、不判死、不排复位。
// Mode 1：应答状态 SUSPEND、固件连 RESUME 也不确认 → 仍然判死（组留槽、按槽记账），不假装成功。
// Mode 2：应答状态 START（正常组）→ 只发一笔 TERMINATE，不补 RESUME。
VOID TestTermCsgSuspended (ULONG Mode)
{
  KmdCaseBegin((Mode == 0) ? "term-csg-suspended-resume-first"
                      : ((Mode == 1) ? "term-csg-suspended-fw-silent" : "term-csg-running-terminate-only"));
  T501_GROUP_STORAGE Storage = {0};
  RKG_VM             Vm = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn = {0};
  CSF_CSG_OUTPUT     CsgOut = {0};
  PGPU_DEVICE        Dev;
  PRKG_ENGINE        Eng;
  RKG_GROUP         *G;
  ULONG              Mark;
  ULONG              Acked = (Mode == 2u) ? CSF_CSG_STATE_START : CSF_CSG_STATE_SUSPEND;

  g_SuspTermAckResume = (Mode != 1u);
  G = SuspTermRigUp(&Storage, &Vm, &GlbIn, &GlbOut, &CsgIn, &CsgOut, Acked, &Dev);
  Eng = RkgEng(Dev);

  Mark = KmdLogMark();
  MatrixKill(Eng, G);

  if (Mode == 0u) {
    KCHECK(g_SuspTermSteps == 2u && g_SuspTermOrder[0] == CSF_CSG_STATE_RESUME &&
           g_SuspTermOrder[1] == CSF_CSG_STATE_TERMINATE,
      "the slot asked for RESUME first and TERMINATE second (steps %lu: %08lx then %08lx)",
      g_SuspTermSteps, g_SuspTermOrder[0], g_SuspTermOrder[1]);
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           Eng->ResetPending == 0,
      "the group leaves the slot (state %lu, slot %ld), the engine is not faulted (%ld), no slot is accounted (0x%02lx), "
      "nothing is queued (%ld)", G->State, G->Slot, Eng->Faulted, Eng->CsgAckTimeoutMask, Eng->ResetPending);
    KCHECK(KmdLogFind(Mark, "TERMINATE on a group parked in SUSPEND") != NULL &&
           KmdLogFind(Mark, "terminate request timed out") == NULL &&
           KmdLogFind(Mark, "X-T497 term-attempt") == NULL,
      "the log names the SUSPEND-to-RESUME step and reports no timeout (parked line %s, timeout line %s, term-attempt "
      "line %s)",
      KmdLogFind(Mark, "TERMINATE on a group parked in SUSPEND") ? "written" : "missing",
      KmdLogFind(Mark, "terminate request timed out") ? "written" : "missing",
      KmdLogFind(Mark, "X-T497 term-attempt") ? "written" : "missing");
  } else if (Mode == 1u) {
    KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot == (LONG)T497_SLOT && Eng->Faulted != 0 &&
           Eng->FaultReason == RKGPU_RESET_CSG_ACK_TIMEOUT && Eng->CsgAckTimeoutMask == (1u << T497_SLOT) &&
           Eng->ResetPending == 0,
      "a firmware that never comes out of SUSPEND still ends as a timeout: group kept on slot %ld, faulted %ld reason "
      "%lu, accounted 0x%02lx (want slot %u), ResetPending %ld",
      G->Slot, Eng->Faulted, Eng->FaultReason, Eng->CsgAckTimeoutMask, T497_SLOT, Eng->ResetPending);
    KCHECK(KmdLogFind(Mark, "RESUME not acked") != NULL &&
           KmdLogFind(Mark, "terminate request timed out") != NULL &&
           KmdLogFind(Mark, "X-T497 term-attempt") != NULL,
      "what the driver reports: RESUME not acked (%s), the timeout (%s) and the long-term term-attempt line (%s)",
      KmdLogFind(Mark, "RESUME not acked") ? "written" : "missing",
      KmdLogFind(Mark, "terminate request timed out") ? "written" : "missing",
      KmdLogFind(Mark, "X-T497 term-attempt") ? "written" : "missing");
  } else {
    KCHECK(g_SuspTermSteps == 1u && g_SuspTermOrder[0] == CSF_CSG_STATE_TERMINATE,
      "a group that is not parked in SUSPEND gets one TERMINATE and no RESUME (steps %lu: %08lx)",
      g_SuspTermSteps, g_SuspTermOrder[0]);
    KCHECK(G->Slot < 0 && Eng->Faulted == 0 &&
           KmdLogFind(Mark, "TERMINATE on a group parked in SUSPEND") == NULL,
      "it leaves the slot (slot %ld), no fault (%ld), and no parked-in-SUSPEND line (want none)",
      G->Slot, Eng->Faulted);
  }

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  g_SuspTermAckResume = TRUE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 换槽竞态（8 槽满换槽）：换槽那一笔 SUSPEND 只写了 req 与门铃（RkgCsgUpdRingLocked，不等 ack），几十 µs 之内
// DestroyContext 进来终止。进门那一刻 req 的状态域已经是 SUSPEND、ack 还停在 START。驱动要做的不是把 TERMINATE 直接
// 写进 req（那会把固件还没取走的那一笔覆盖掉），而是先等它在 ack 上落定，落定到 SUSPEND 就先 RESUME 再 TERMINATE。
// 板上三处 klog（VID-VKV-ENC:cts-encode、D12-ADV-RT:cts-rtp、VK-RAST-FILL:app-lines）走的都是覆写那一支：
// 固件随后把 Ack 置成 SUSPEND，重试那一轮对着 ack=SUSPEND 发 TERMINATE → 100+20 ms 超时 → 复位、同引擎八槽连坐。
// 固件模型见 SuspTermDoorbell 的 g_SuspTermInFlight 一段（第 2 个门铃做完那一笔）。
VOID TestTermCsgSuspendInFlight (VOID)
{
  KmdCaseBegin("term-csg-suspend-in-flight");
  T501_GROUP_STORAGE Storage = {0};
  RKG_VM             Vm = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn = {0};
  CSF_CSG_OUTPUT     CsgOut = {0};
  PGPU_DEVICE        Dev;
  PRKG_ENGINE        Eng;
  RKG_GROUP         *G;
  ULONG              Mark;

  g_SuspTermAckResume = TRUE;
  // 进门那一刻：req 已经是换槽写下的 SUSPEND，ack 还停在 START（在途，固件还没做完那一笔）。
  G = SuspTermRigUp(&Storage, &Vm, &GlbIn, &GlbOut, &CsgIn, &CsgOut, CSF_CSG_STATE_SUSPEND, &Dev);
  CsgOut.Ack = 0x20000000u | CSF_CSG_STATE_START;
  g_SuspTermInFlight = TRUE;
  Eng = RkgEng(Dev);

  Mark = KmdLogMark();
  MatrixKill(Eng, G);

  // 次序：固件先把在途的 SUSPEND 做完（susp），驱动等它落定之后再 RESUME、最后 TERMINATE。
  KCHECK(g_SuspTermSteps == 3u && g_SuspTermOrder[0] == CSF_CSG_STATE_SUSPEND &&
         g_SuspTermOrder[1] == CSF_CSG_STATE_RESUME && g_SuspTermOrder[2] == CSF_CSG_STATE_TERMINATE,
    "the in-flight SUSPEND lands first, then the slot asks for RESUME and finally TERMINATE (steps %lu: %lu %lu %lu; "
    "want %lu %lu %lu)",
    g_SuspTermSteps,
    (g_SuspTermSteps > 0u) ? g_SuspTermOrder[0] : 0xFFFFFFFFu,
    (g_SuspTermSteps > 1u) ? g_SuspTermOrder[1] : 0xFFFFFFFFu,
    (g_SuspTermSteps > 2u) ? g_SuspTermOrder[2] : 0xFFFFFFFFu,
    CSF_CSG_STATE_SUSPEND, CSF_CSG_STATE_RESUME, CSF_CSG_STATE_TERMINATE);
  KCHECK(G->State == RKG_GROUP_TERMINATED && G->Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
         Eng->ResetPending == 0,
    "the group leaves the slot (state %lu, slot %ld), the engine is not faulted (%ld), no slot is accounted (0x%02lx), "
    "nothing is queued (%ld)", G->State, G->Slot, Eng->Faulted, Eng->CsgAckTimeoutMask, Eng->ResetPending);
  KCHECK(KmdLogFind(Mark, "TERMINATE while a state change was in flight") != NULL,
    "the log names the in-flight state change (%s)",
    KmdLogFind(Mark, "TERMINATE while a state change was in flight") ? "written" : "missing");
  KCHECK(KmdLogFind(Mark, "terminate request timed out") == NULL &&
         KmdLogFind(Mark, "X-T497 term-attempt") == NULL,
    "no timeout and no term-attempt line (timeout line %s, term-attempt line %s)",
    KmdLogFind(Mark, "terminate request timed out") ? "written" : "missing",
    KmdLogFind(Mark, "X-T497 term-attempt") ? "written" : "missing");

  Dev->Fw.IfaceReady = FALSE;
  Dev->Fw.GlbIn = NULL;
  Dev->Fw.GlbOut = NULL;
  Dev->HwOn = FALSE;
  Dev->Regs = NULL;
  g_SuspTermAckResume = TRUE;
  g_SuspTermInFlight = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// S3 的两种情形（主机侧复现开发板 30.26.1215.1226 的判读）：
//  - two-slots-auto（值 0x00012000：位 [15:12] = 2，自动选头两个发终止的槽）：槽号写在低字节不可靠——板上桌面那几组占着
//    CSG 0～5、kmtsmoke 的组落在 CSG 6，掩码 0x03 一次都没命中。这里把组摆在槽 4 与槽 5，两个都被丢、账里是 0x30。
//  - mask-miss（值 0x00010003：掩码写死槽 0 与槽 1）：组在槽 4，注入一次都不命中 → 没有注入行、终止照常确认、不排复位。
//    这一格钉住"读到了开关、注入点走不到"这一类在读数上长什么样（开发板 s3 的 drop-klog 就是它）。
VOID TestTermAckDropSlotPick (BOOLEAN Auto)
{
  KmdCaseBegin(Auto ? "term-ack-drop-two-slots-auto" : "term-ack-drop-mask-miss");
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev = MatrixRigUpDoor(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut,
                                           Auto ? (T501_DROP_TERM | 0x2000u) : (T501_DROP_TERM | 0x3u), 4, 3,
                                           AckCsgDoorbell);
  PRKG_ENGINE        Eng = RkgEng(Dev);
  ULONG              Mark;

  g_PreResetNoTermMask = 0;                          // 固件每次都确认：丢的是驱动侧的判定
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);                // 槽 4
  if (Auto) {
    KCHECK(Storage[0].Group.Slot == (LONG)T497_SLOT + 2 && Eng->CsgAckTimeoutMask == (1u << 4),
      "an automatic pick takes the first slot that asks whatever its number is (slot %ld, account 0x%02lx)",
      Storage[0].Group.Slot, Eng->CsgAckTimeoutMask);
    MatrixKill(Eng, &Storage[1].Group);              // 槽 5：第二个名额
    KCHECK(Eng->CsgAckTimeoutMask == ((1u << 4) | (1u << 5)) && KmdLogCount(Mark, "fault injection TermAckDrop") >= 2u,
      "the second pick joins the account (0x%02lx, want 0x30; %lu injection lines)", Eng->CsgAckTimeoutMask,
      KmdLogCount(Mark, "fault injection TermAckDrop"));
    // 名额（值里 [15:12] = 2）已用完：第三个发终止的槽照常按固件确认收尾，不再进账、组离槽。
    // 自动选槽的计数（位图里有几个位）若少算或多算，这一格会漂回 0x70 / 组留槽。
    MatrixKill(Eng, &Storage[2].Group);              // 槽 6：超出名额
    KCHECK(Eng->CsgAckTimeoutMask == ((1u << 4) | (1u << 5)) && Storage[2].Group.Slot < 0 &&
           Eng->Slots[6].Group == NULL,
      "past the pick quota the third requester is acknowledged as usual: account 0x%02lx (want 0x30), slot %ld (want off "
      "slot), slot group %p", Eng->CsgAckTimeoutMask, Storage[2].Group.Slot, (VOID *)Eng->Slots[6].Group);
  } else {
    KCHECK(Storage[0].Group.Slot < 0 && Eng->Faulted == 0 && Eng->CsgAckTimeoutMask == 0 &&
           KmdLogFind(Mark, "fault injection TermAckDrop") == NULL,
      "a slot mask that names other slots drops nothing: the group leaves the slot (%ld), no fault (%ld), no account "
      "(0x%02lx), no injection line (%s)", Storage[0].Group.Slot, Eng->Faulted, Eng->CsgAckTimeoutMask,
      KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing");
  }
  MatrixRigDown(Dev, Storage, 4, 3);
  KmdCaseEnd();
}

// S5 的开机后静默期（render.h 的 RKG_TERMACK_ARM_DELAY_MS）：设备启动自己会拆掉上一次留在引擎上的上下文，那一笔
// TERMINATE 会把"只丢第一次"的一次性注入吃掉（开发板实测：开关在 282.442 s 读到，283.538 s 就命中了一笔，步骤等到
// 306 s 才跑）。这里摆两次杀组：第一次在静默期里（不丢、也没有重发行），把静默期起点往前挪之后再摆一次（丢第一次、
// 重发确认）。
VOID TestTermAckDropArmDelay (VOID)
{
  T501_GROUP_STORAGE Storage[RKG_MAX_CSG_SLOTS] = {0};
  RKG_VM             Vms[RKG_MAX_CSG_SLOTS] = {0};
  CSF_GLB_INPUT      GlbIn = {0};
  CSF_GLB_OUTPUT     GlbOut = {0};
  CSF_CSG_INPUT      CsgIn[RKG_MAX_CSG_SLOTS] = {{0}};
  CSF_CSG_OUTPUT     CsgOut[RKG_MAX_CSG_SLOTS] = {{0}};
  PGPU_DEVICE        Dev;
  PRKG_ENGINE        Eng;
  ULONG              Mark;

  KmdCaseBegin("term-ack-drop-arm-delay");
  Dev = MatrixRigUpDoor(Storage, Vms, CsgIn, CsgOut, &GlbIn, &GlbOut, T501_DROP_TERM | T501_DROP_FIRST, 4, 2,
                        AckCsgDoorbell);
  Eng = RkgEng(Dev);
  RkgHostTermAckDropArmAt(GpuNow100ns());            // 静默期从此刻算（MatrixRigUp 里把它关掉了）

  g_PreResetNoTermMask = 0;
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[0].Group);                // 静默期里的一次终止
  KCHECK(Storage[0].Group.Slot < 0 && Eng->Faulted == 0 &&
         KmdLogFind(Mark, "fault injection TermAckDrop") == NULL &&
         KmdLogFind(Mark, "terminate confirmed on retry") == NULL,
    "inside the settle window the ack is not dropped: the group leaves its slot (%ld), no fault (%ld), injection line "
    "%s, retry line %s", Storage[0].Group.Slot, Eng->Faulted,
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing",
    KmdLogFind(Mark, "terminate confirmed on retry") ? "written" : "missing");

  RkgHostTermAckDropArmAt(GpuNow100ns() - (ULONG64)(RKG_TERMACK_ARM_DELAY_MS + 1u) * 10000u);   // 静默期已过
  Mark = KmdLogMark();
  MatrixKill(Eng, &Storage[1].Group);
  KCHECK(Storage[1].Group.Slot < 0 && Eng->Faulted == 0 &&
         KmdLogFind(Mark, "fault injection TermAckDrop") != NULL &&
         KmdLogFind(Mark, "terminate confirmed on retry #1") != NULL,
    "past the window the first attempt is dropped and the retry confirms: slot %ld, faulted %ld, injection line %s, "
    "retry line %s", Storage[1].Group.Slot, Eng->Faulted,
    KmdLogFind(Mark, "fault injection TermAckDrop") ? "written" : "missing",
    KmdLogFind(Mark, "terminate confirmed on retry #1") ? "written" : "missing");

  MatrixRigDown(Dev, Storage, 4, 2);
  KmdCaseEnd();
}
