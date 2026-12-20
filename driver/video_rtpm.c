// video_rtpm.c：视频单元的运行时电源——节点切换的执行体。组件表、开关换算、一次切换的动作判定与空闲判定在
//   video_rtpm_calc.h（纯逻辑，主机单测直接包含），本文件只做"按判定动硬件"的部分：启动设备时分配工作项，提交发现
//   引擎由运行时电源关闭时置"要打开"并排工作项，工作项在 PASSIVE 持 CtlLock、按组件的节点调用各单元描述的 ChainUp /
//   ChainDown（video.h 的 RKG_VID_UNIT_DESC），停止设备与 D3 之前停工作项、之后重同步。
//   锁与 IRQL 照 docs\video\platform\runtime-power\design.md：请求字段只在本文件的自旋锁下读写（DDI 与 DPC 以后经同一
//   把锁记请求，不取 CtlLock、不碰硬件）；工作项取 CtlLock 之后才调用链；等待"已排队"归 0 的一侧在锁外每 1 ms 读一次，
//   与 vdec.c 的 RkgVidRstDone 同一写法。实例数是设备级的一份（GPU_VIDEO 的 Rtpm 与 Rtpm* 字段）。
//   本文件接驱动自己的"要打开"（F1 期间到达的提交）、驱动自管的空闲计时器（开关为 2：每组件一个 KTIMER 与 KDPC）
//   与系统的 F 状态请求，三者共用同一个工作项。
// 文档：VID-PLAT-RTPM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "render.h"          // RKG_ENGINE：整卡复位进行中的标志（Eng->Tdr.Active，一次切换要按它拒绝）
#include "wddmif.h"          // RkgDiagCountDdi / RKG_DDI_*（两个运行时电源 DDI 的计数）与入参判定的纯函数
// 显示控制器组件交显示一侧的入口 RkgDispPwrFState / RkgDispPwrControl 声明在 rk3588gpu.h（实现在 dispout_pwr.c）

// 等"已排队"归 0 的上限：与 vdec.c 的 RKG_VID_RST_WAIT_ROUNDS 同为 1 s（每轮 1 ms）。一次切换最长是一条链（最坏
//   100 ms 量级），停止一侧等不到时只写一行 W，工作项指针保留到下一次启动设备复用
#define RKG_VID_RTPM_WAIT_ROUNDS  1000u

// 日志行数上限：本设备成功完成的下电与上电的前这么多次各写一行 I，之后只计数。写入的每行都给出组件、节点、方向、
//   结果与耗时，供开发板核对（docs\video\platform\runtime-power\reference.md 的日志行）
#define RKG_VID_RTPM_LOG_FIRST    64

// 拒绝原因（每个组件各写第一次）：下表是日志与去重位用的编号
#define RKG_VID_RTPM_WHY_BUSY     0u
#define RKG_VID_RTPM_WHY_RESET    1u
#define RKG_VID_RTPM_WHY_TDR      2u
#define RKG_VID_RTPM_WHY_STOPPING 3u
#define RKG_VID_RTPM_WHY_TOTAL    4u

static IO_WORKITEM_ROUTINE_EX vidRtpmWorkRoutine;
_Function_class_(KDEFERRED_ROUTINE)
static VOID    vidRtpmIdleDpc(PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2);
static VOID    vidRtpmTimerArm(PGPU_DEVICE Dev, ULONG K);
static VOID    vidRtpmTimersStop(PGPU_DEVICE Dev);
static VOID    vidRtpmRun(PGPU_DEVICE Dev, ULONG *Done, ULONG *DoneN);
static BOOLEAN vidRtpmHoldNode(PGPU_DEVICE Dev, ULONG Node, uint32_t Set, uint32_t *Why, uint32_t *QueueEmpty,
                                uint32_t *Inflight, uint32_t *ResetAsk, uint32_t *Blocked);
static VOID    vidRtpmReleaseNode(PGPU_DEVICE Dev, ULONG Node, uint32_t Set);

// 节点序 → 组件序（组件 k 的节点序是 k，但按 Node 查找更稳：以后组件序与节点序分开时这里不用改）。没有这一项时回
//   RKG_VID_RTPM_COMP_MAX
static ULONG
vidRtpmIxOfNode (PGPU_DEVICE Dev, ULONG Node)
{
  const RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG                K;

  for (K = 0u; K < R->Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    if (R->Comp[K].Node == Node) {
      return K;
    }
  }
  return (ULONG)RKG_VID_RTPM_COMP_MAX;
}

// 这一次切换的链要不要省略 D 行诊断日志：一次节点的下电或上电正在进行，且这个组件的切换次数已经不是 0。
//   第 1 次切换照常写 D 行——那是第一次上电挂死时指出最后一步的唯一线索。它只管 D 行；要不要同步写穿磁盘由
//   RkgVidSeqSyncPersist 单独决定（运行期按需切换一律异步，即使是第 1 次）。任何 IRQL
uint32_t
RkgVidSeqQuiet (PGPU_DEVICE Dev)
{
  return ((Dev->Vid.RtpmSwitching != 0) && (Dev->Vid.RtpmQuiet != 0)) ? 1u : 0u;
}

// 这一次切换的链起点要不要同步写穿磁盘（GpuLogPersist）：只有非运行期路径（启动设备的冷启动、探针、
//   硬件失败回退与复位，RtpmSwitching == 0）返回 1。运行期按需电源切换（RtpmSwitching != 0）一律返回 0，
//   即使是该组件本次加载的第一次 F1→F0 / F0→F1：首次按需 F0 的同步写穿把 F0 拖长约 100 ms，撞死 100 ms
//   热路径；改走 GpuLogPersistAsync（只叫醒落盘线程，微秒级返回）。与 RkgVidSeqQuiet 解耦：运行期第一次仍写
//   D 行诊断记录，只是不同步落盘。任何 IRQL
uint32_t
RkgVidSeqSyncPersist (PGPU_DEVICE Dev)
{
  return (Dev->Vid.RtpmSwitching == 0) ? 1u : 0u;
}

// 自旋锁只初始化一次：StartDevice、两个 DDI、停止设备的补调都可能先到（控制请求可能在启动设备之前），都经这里。
//   不取锁、可重入。任何 IRQL
static VOID
vidRtpmLockEnsure (PGPU_DEVICE Dev)
{
  if (InterlockedCompareExchange(&Dev->Vid.RtpmLockInit, 1, 0) == 0) {
    KeInitializeSpinLock(&Dev->Vid.RtpmLock);
  }
}

// 调一次系统的完成回调。不持任何驱动锁（说明页允许同步或异步；持锁调用时电源框架可能在下一次切换里回来取
//   同一把锁）。组件 0 不调（见调用点）。回调表没存或没有 DeviceHandle 时只返回：此时设备还没启动或已经拆掉，
//   Pending 已清，停止一侧不会再补调
static VOID
vidRtpmComplete (PGPU_DEVICE Dev, ULONG K)
{
  if (Dev->Iface.DxgkCbCompleteFStateTransition != NULL && Dev->DxgkDeviceHandle != NULL) {
    Dev->Iface.DxgkCbCompleteFStateTransition(Dev->DxgkDeviceHandle, (UINT)K);
  }
}

// GUID 的内存布局 → 文本（三段小端）。控制请求的拒绝行要写 GUID 原文
static VOID
vidRtpmGuidText (const uint8_t *B, char *Out, size_t Cap)
{
  (VOID)RtlStringCchPrintfA(Out, Cap, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                            (unsigned)((uint32_t)B[0] | ((uint32_t)B[1] << 8) | ((uint32_t)B[2] << 16) |
                                       ((uint32_t)B[3] << 24)),
                            (unsigned)((uint32_t)B[4] | ((uint32_t)B[5] << 8)),
                            (unsigned)((uint32_t)B[6] | ((uint32_t)B[7] << 8)),
                            B[8], B[9], B[10], B[11], B[12], B[13], B[14], B[15]);
}

// 记一个不支持的控制请求 GUID：同一个 GUID 只在第一次写 W 行，表满之后只计数。返回 TRUE = 第一次见到。
//   不高于 DISPATCH：只在自旋锁下比较与拷贝 16 字节，不写日志
static BOOLEAN
vidRtpmCtlNote (PGPU_DEVICE Dev, const uint8_t *Guid)
{
  KIRQL   Irql;
  ULONG   I;
  ULONG   N;
  BOOLEAN First = FALSE;

  vidRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  N = (ULONG)Dev->Vid.RtpmCtlShownCount;
  if (N > 8u) {
    N = 8u;
  }
  for (I = 0ul; I < N; I++) {
    if (RtlCompareMemory(Dev->Vid.RtpmCtlShown[I].B, Guid, 16u) == 16u) {
      break;
    }
  }
  if (I == N && N < 8u) {
    RtlCopyMemory(Dev->Vid.RtpmCtlShown[N].B, Guid, 16u);
    InterlockedExchange(&Dev->Vid.RtpmCtlShownCount, (LONG)(N + 1u));
    First = TRUE;
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  return First;
}

// 一次节点切换的互斥：工作项先写自己的"切换中"，再读整卡复位进行中的标志。整卡复位一侧先写 Tdr.Active 再每 1 ms
//   读"切换中"（RkgVidTdrReset），两边都用互锁操作，因此至少有一边看到对方：要么这一次切换不做，要么复位等它做完。
//   返回 TRUE = 可以动硬件。调用者做完（或决定不动硬件）之后调 vidRtpmEndSwitch
static VOID vidRtpmEndSwitch(PGPU_DEVICE Dev);

static BOOLEAN
vidRtpmBeginSwitch (PGPU_DEVICE Dev, ULONG K)
{
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 1);
  InterlockedExchange(&Dev->Vid.RtpmSwitchComp, (LONG)K);
  if (Dev->Eng != NULL && InterlockedCompareExchange(&Dev->Eng->Tdr.Active, 0, 0) != 0) {
    vidRtpmEndSwitch(Dev);
    return FALSE;
  }
  return TRUE;
}

// 清"切换中"与正在切换的组件序（幂等；节点下电与上电函数内部也置与清一次，这里覆盖判定失败与不动硬件的分支）
static VOID
vidRtpmEndSwitch (PGPU_DEVICE Dev)
{
  InterlockedExchange(&Dev->Vid.RtpmSwitchComp, -1);
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
}


// 启动设备时一次：初始化自旋锁（只一次）并分配工作项。分配失败写一行 W（同一原因只写第一次，之后只计数）：之后的
//   请求不排工作项，系统请求由 F 状态那一侧同步完成，驱动自己的"要打开"由提交侧留着作业等下一次启动设备。
//   工作项以本驱动的驱动对象作 IoObject（RkgDriverObject）：工作项在排队或正在执行时系统为这个对象保持一份引用，
//   例程返回之前本驱动映像不会被卸载；交给 IoQueueWorkItemEx 的工作项可以绑驱动对象，ACPI 的物理设备对象不行。
//   驱动对象没有登记时不分配工作项，写一行 W。
//   上一次启动留下的工作项还在队列里（停止一侧等满上限放弃了它）时复用，不清"已排队"：那一项要么还在队列里，
//   要么正在执行，两种都还会走一遍例程；这时清掉，下一次排入就会再排同一个工作项，而它已经在队列里，第二次排队会被
//   内核丢掉，收尾时也不再按"收尾再排一次"处理。复用不丢请求：旧例程要取 CtlLock，而 StartDevice 一直持着它，因此
//   旧例程在本次启动之后才执行；那时设备已启动，它收尾时清"已排队"、按"收尾再排一次"再排一次，这一段里到来的请求
//   由 RkgVidRtpmKick 置"收尾再排一次"，不丢。PASSIVE（启动设备的上下文）
VOID
RkgVidRtpmInit (PGPU_DEVICE Dev)
{
  KIRQL          Irql;
  PIO_WORKITEM   Work;
  PDRIVER_OBJECT Drv;
  ULONG          K;
  BOOLEAN        Queued = FALSE;                   // 复用了上一次留下的工作项，且它还在队列里或正在执行
  BOOLEAN        Shown = FALSE;

  vidRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  InterlockedExchange(&Dev->Vid.RtpmStopping, 0);
  InterlockedExchange(&Dev->Vid.RtpmRequeue, 0);
  for (K = 0u; K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 0);   // 上一次启动设备的空闲请求不带过来（计时器由停止一侧取消）
  }
  if (Dev->Vid.RtpmWork == NULL) {
    InterlockedExchange(&Dev->Vid.RtpmQueued, 0);        // 没有旧工作项：队列状态重新开始
  } else if (Dev->Vid.RtpmQueued != 0) {
    Queued = TRUE;                                       // 旧例程收尾时自己清"已排队"
    Shown = (InterlockedIncrement(&Dev->Vid.RtpmReuseShown) == 1) ? TRUE : FALSE;
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmSwitchComp, -1);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, 0);
  if (Queued != FALSE && Shown != FALSE) {
    GpuLog('W', "video: rtpm: the runtime power work item of the previous start is still queued; it is reused after "
           "it finishes (the same reason is only written once)");
  }
  if (Dev->Vid.RtpmWork != NULL) {
    return;                                        // 上一次启动设备留下的工作项直接复用
  }
  Drv = RkgDriverObject();
  if (Drv == NULL) {
    if (InterlockedIncrement(&Dev->Vid.RtpmWorkFail) == 1) {
      GpuLog('W', "video: rtpm: no driver object registered by DriverEntry (RkgDriverObject() = NULL): no runtime "
             "power work item, the system requests complete without touching the hardware and the driver's own requests "
             "wait for the next start device (the same reason is only counted after this)");
    }
    return;
  }
  Work = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_POOL_TAG);
  if (Work == NULL) {
    if (InterlockedIncrement(&Dev->Vid.RtpmWorkFail) == 1) {
      GpuLog('W', "video: rtpm: the runtime power work item could not be allocated (driver object %p): the system "
             "requests complete without touching the hardware and the driver's own requests wait for the next start "
             "device (the same reason is only counted after this)", (PVOID)Drv);
    }
    return;
  }
  IoInitializeWorkItem(Drv, Work);
  Dev->Vid.RtpmWork = Work;
}

// 停止设备与 D3 之前调用（不持 CtlLock：工作项要取它）：置"停止中"，取消全部空闲计时器并 KeFlushQueuedDpcs，
//   再在锁外每 1 ms 读一次"已排队"。读到 0 就返回；等满上限时写一行 W，工作项指针保留（宁可多留一个对象，也不在
//   可能仍在执行的例程上释放它）。置"停止中"之后任何提交、DDI 与 DPC 都不再排队（与 vdec.c 的 RkgVidRstDone 同一
//   规则：计时器的 DPC 在设置它的处理器上运行，KeFlushQueuedDpcs 只排空当前处理器，两者靠同一把锁闭合）
VOID
RkgVidRtpmSuspend (PGPU_DEVICE Dev)
{
  KIRQL Irql;
  ULONG Round;

  if (Dev->Vid.RtpmLockInit == 0) {
    return;                                        // 启动设备还没跑到 RkgVidRtpmInit
  }
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  InterlockedExchange(&Dev->Vid.RtpmStopping, 1);
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  vidRtpmTimersStop(Dev);
  for (Round = 0ul; Round < RKG_VID_RTPM_WAIT_ROUNDS; Round++) {
    if (InterlockedCompareExchange(&Dev->Vid.RtpmQueued, 0, 0) == 0) {
      return;
    }
    GpuSleepMs(1);
  }
  GpuLog('W', "video: rtpm: a runtime power switch is still queued after %lu ms; the work item is kept for the next "
         "start device", (ULONG)RKG_VID_RTPM_WAIT_ROUNDS);
}

// 下电链与上电链之后清全部运行时电源状态：各引擎的 RtpmOff 与 RtpmHold、各组件的 Cur、每组件的"要打开"与切换标志。
//   单元此刻都已断电（停止设备、D3）或刚按 D0 的链上电，队列里留下的作业随下一次上电的 RkgVidRstInit 清掉或照常启动。
//   系统请求的 SysPending 不清：停止设备一侧由 RkgVidRtpmStopComplete 补调完成回调，D3 之后的 D0 由
//   RkgVidRtpmResume 的 Kick 再把工作项排一次（那时组件已回到 F0，F0 的请求一次完成，F1 的请求按当时的状态判定）。
//   组件项的 Cur 与"要打开"在 RtpmLock 内写：诊断出参、空闲边沿的 DPC 与任意 IRQL 的忙判定都在读它们。自旋锁
//   没有建立（启动设备还没跑到 RkgVidRtpmInit）时组件表为空、没有读者，照旧不取锁。
//   任何 IRQL
VOID
RkgVidRtpmResync (PGPU_DEVICE Dev)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  KIRQL         Irql;
  ULONG         K;

  for (K = 0u; K < (ULONG)RKG_VID_ENGINE_COUNT; K++) {
    InterlockedExchange(&Dev->Vid.Eng[K].RtpmOff, 0);
    InterlockedExchange(&Dev->Vid.Eng[K].RtpmHold, 0);
  }
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmSwitchComp, -1);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, 0);
  if (Dev->Vid.RtpmLockInit != 0) {
    KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
    for (K = 0u; K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
      R->Comp[K].Cur = RKG_VID_RTPM_F0;
      InterlockedExchange(&Dev->Vid.RtpmWantUp[K], 0);
      InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 0);   // 驱动自管的空闲请求也不跨过停止与 D3（D0 之后重新布置）
    }
    InterlockedExchange(&Dev->Vid.RtpmRequeue, 0);
    KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  }
}

// D0 之后：清"停止中"并重同步，此后提交可以再排工作项；D3 之前没做完的系统请求在这里再排一次（见 Resync 的说明）。
//   驱动自管时重新布置空闲计时器：D3 与停止设备取消了它们，D0 之后由调用者紧接 RkgVidRtpmOnDemandArm 置回 F1。
//   PASSIVE
VOID
RkgVidRtpmResume (PGPU_DEVICE Dev)
{
  KIRQL Irql;

  if (Dev->Vid.RtpmLockInit != 0) {
    KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
    InterlockedExchange(&Dev->Vid.RtpmStopping, 0);
    KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  }
  RkgVidRtpmResync(Dev);
  RkgVidRtpmKick(Dev);
  RkgVidRtpmIdleStart(Dev);
}

// 没有真正断电的恢复（电源循环被拒、未动硬件的两条路径）：只清"停止中"、重排待处理请求，并为仍处于 F0 的组件重新布置
//   空闲计时器，不调 RkgVidRtpmResync——硬件未断电，按需上电下仍在 F1、未上电的组件必须保持 F1 与 RtpmOff = 1，避免
//   随后 100 ms 窗口内新上下文不上电、作业按"未运行且未置 RtpmOff"被拒。PASSIVE
VOID
RkgVidRtpmUnsuspend (PGPU_DEVICE Dev)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  KIRQL         Irql;
  ULONG         K;

  if (Dev->Vid.RtpmLockInit != 0) {
    KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
    InterlockedExchange(&Dev->Vid.RtpmStopping, 0);
    KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  }
  RkgVidRtpmKick(Dev);
  if (R->Mode != RKG_VID_RTPM_MODE_WDDM) {
    for (K = 1u; K < R->Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
      if (R->Comp[K].Kind == RKG_RTPM_KIND_DISPLAY || R->Comp[K].StateCount < 2u) {
        continue;
      }
      if ((uint32_t)InterlockedCompareExchange((volatile LONG *)&R->Comp[K].Cur, 0, 0) == RKG_VID_RTPM_F0) {
        vidRtpmTimerArm(Dev, K);
      }
    }
  }
}

// 有推迟或新排进来的请求时排一次工作项（整卡复位的 RestartFromTimeout 末尾与 D0 之后调用）：停止中不排；工作项
//   已经在队列里或正在执行时置"收尾再排一次"，由它自己再排。不高于 DISPATCH
VOID
RkgVidRtpmKick (PGPU_DEVICE Dev)
{
  KIRQL   Irql;
  ULONG   K;
  BOOLEAN Queue = FALSE;
  BOOLEAN Wanted = FALSE;

  if (Dev == NULL) {
    return;
  }
  vidRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  for (K = 0u; K < Dev->Vid.Rtpm.Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    if (Dev->Vid.RtpmSysPending[K] != 0 || Dev->Vid.RtpmWantUp[K] != 0) {
      Wanted = TRUE;
      break;
    }
  }
  if (Dev->Vid.RtpmStopping != 0 || Dev->Vid.RtpmWork == NULL || Wanted == FALSE) {
    /* 停止中由停止一侧补调；没有请求时什么都不做 */
  } else if (InterlockedCompareExchange(&Dev->Vid.RtpmQueued, 0, 0) == 0) {
    InterlockedExchange(&Dev->Vid.RtpmQueued, 1);
    Queue = TRUE;
  } else {
    InterlockedExchange(&Dev->Vid.RtpmRequeue, 1);   // 正在执行的那一次会再排一次
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  if (Queue != FALSE) {
    IoQueueWorkItemEx(Dev->Vid.RtpmWork, vidRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
}

// 停止设备停工作项之后调用（调用者不持任何驱动锁；工作项已经退出）：对每个"完成回调未调"的组件按电源管理状态
//   补调一次或只清标记。不动硬件。说明页允许同步或异步完成；STOPPED 之后驱动不应再调任何电源运行时函数，那一支
//   只清标记并写一行 W。PASSIVE（StopDevice 的拆除路径）
VOID
RkgVidRtpmStopComplete (PGPU_DEVICE Dev)
{
  RKG_VID_RTPM *R;
  ULONG         Done[RKG_VID_RTPM_COMP_MAX];
  ULONG         N = 0ul;
  ULONG         K;
  ULONG         I;
  LONG          Pm;
  uint32_t      Plan;
  KIRQL         Irql;

  if (Dev == NULL || Dev->Vid.RtpmLockInit == 0) {
    return;
  }
  R = &Dev->Vid.Rtpm;
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  Pm = Dev->Vid.RtpmPmState;
  for (K = 0u; K < R->Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX && N < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    if (InterlockedExchange(&Dev->Vid.RtpmSysPending[K], 0) != 0) {
      Done[N++] = K;
    }
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  for (I = 0ul; I < N; I++) {
    K = Done[I];
    Plan = RkgRtpmStopPlan(1u, (uint32_t)Pm);
    if (Plan == RKG_RTPM_STOP_CALL) {
      InterlockedIncrement(&Dev->Vid.RtpmStopCall);
      GpuLog('I', "video: rtpm: component %lu (node %lu) completes the F state transition left pending at stop device "
             "(power management state %ld); no hardware is touched", K, (ULONG)R->Comp[K].Node, Pm);
      vidRtpmComplete(Dev, K);
    } else {
      InterlockedIncrement(&Dev->Vid.RtpmStopSkip);
      GpuLog('W', "video: rtpm: component %lu (node %lu) drops the F state transition left pending at stop device: the "
             "power management state is %ld (stopped), the runtime power functions are not called after it",
             K, (ULONG)R->Comp[K].Node, Pm);
    }
  }
}

// 停止设备拆硬件时释放工作项。调用前应当已经 RkgVidRtpmSuspend；这里仍按 1 s 上限等一次"已排队"归 0（启动设备的失败
//   撤销里从来没有排过，立即返回）。等不到时不释放：宁可多留一个对象，也不释放可能仍在执行的例程。PASSIVE
VOID
RkgVidRtpmFree (PGPU_DEVICE Dev)
{
  PIO_WORKITEM Work;
  KIRQL        Irql;
  ULONG        Round;

  if (Dev->Vid.RtpmLockInit == 0) {
    return;
  }
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  InterlockedExchange(&Dev->Vid.RtpmStopping, 1);
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  vidRtpmTimersStop(Dev);                            // 空闲计时器的 DPC 与"停止中"在同一把锁下闭合
  for (Round = 0ul; Round < RKG_VID_RTPM_WAIT_ROUNDS; Round++) {
    if (InterlockedCompareExchange(&Dev->Vid.RtpmQueued, 0, 0) == 0) {
      break;
    }
    GpuSleepMs(1);
  }
  if (Round == RKG_VID_RTPM_WAIT_ROUNDS) {
    GpuLog('W', "video: rtpm: the work item is still queued after %lu ms; it is kept for the next start device",
           (ULONG)RKG_VID_RTPM_WAIT_ROUNDS);
    return;
  }
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  Work = Dev->Vid.RtpmWork;
  Dev->Vid.RtpmWork = NULL;                        // 指针先清：此后没有任何执行体再排它
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  if (Work != NULL) {
    IoUninitializeWorkItem(Work);
    ExFreePoolWithTag(Work, RKG_POOL_TAG);
  }
}

// 提交发现引擎"由运行时电源关闭"（或 F0 还没完成）时调用：在自旋锁下置本组件的"要打开"，没有排着的工作项时排一次；
//   工作项已经在队列里或正在执行时置"收尾再排一次"（RtpmRequeue）：正在执行的那一次可能已经走过本组件的"要打开"，
//   不再排就要等别的请求才会处理它。任何 IRQL。"停止中"时不排工作项，但仍在锁下置 RtpmWantUp[K]：诊断 escape
//   POWER_CYCLE 挂起窗口（RkgVidRtpmSuspend 之后等 CtlLock 或被拒）里到达的提交与上下文打开不丢上电请求，随后的
//   RkgVidRtpmUnsuspend -> RkgVidRtpmKick 会把节点带回 F0；真停止设备与 D3 路径的 RkgVidRtpmResync 会把它清零。
//   返回 TRUE = 已受理这次排入。
//   ArrivedInF1 与"第一次受理"的那一行只是提交的计数与行：打开这个节点的视频上下文也走同一条排入（Submitted 为
//   FALSE），它不占提交数——VIDEO_STATE 的 ArrivedInF1 含义是"节点在 F1 时到达的提交数"，把上下文算进去会让同一个长度
//   的用例出现两倍的数（test/kshim 的 jobs-only-queue-in-F1 就是按提交数判的）
static BOOLEAN
vidRtpmWantOnCommon (PGPU_DEVICE Dev, ULONG Node, BOOLEAN Submitted)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG         K = vidRtpmIxOfNode(Dev, Node);
  KIRQL         Irql;
  LONG          Mode;
  LONG          Nth;

  if (K >= (ULONG)RKG_VID_RTPM_COMP_MAX || R->Comp[K].StateCount < 2u) {
    return FALSE;                                  // 没有这个组件，或组件 0（只有 F0）：不需要上电
  }
  InterlockedIncrement(&Dev->Vid.RtpmArrived);
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  if (Submitted != FALSE) {
    InterlockedIncrement((volatile LONG *)&R->Comp[K].ArrivedInF1); // 提交侧在 PASSIVE 与 DISPATCH 都会调用
  }
  if (Dev->Vid.RtpmStopping != 0 || Dev->Vid.RtpmWork == NULL) {
    if (Dev->Vid.RtpmStopping != 0) {
      InterlockedExchange(&Dev->Vid.RtpmWantUp[K], 1); // 挂起窗口里保留上电请求：Unsuspend 的 Kick 会补排，真停止/D3 由 Resync 清零
    }
    KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
    return FALSE;
  }
  InterlockedExchange(&Dev->Vid.RtpmWantUp[K], 1);
  if (Dev->Vid.RtpmQueued == 0) {
    InterlockedExchange(&Dev->Vid.RtpmQueued, 1);
    IoQueueWorkItemEx(Dev->Vid.RtpmWork, vidRtpmWorkRoutine, DelayedWorkQueue, Dev);
  } else {
    InterlockedExchange(&Dev->Vid.RtpmRequeue, 1);   // 正在执行的那一次收尾时再排
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  if (Submitted == FALSE) {
    return TRUE;                                   // 打开上下文：只排上电，不占提交计数、不写受理行
  }
  // 第一次受理写一行：开关为 1 时是 W（系统没有在提交之前先把组件带回 F0，驱动自己这一支生效），为 2 时是 I（正常路径）
  Mode = (LONG)R->Mode;
  Nth = InterlockedIncrement(&Dev->Vid.RtpmArrivedShown);
  if (Nth == 1) {
    GpuLog((RkgVidRtpmModeEffective((uint32_t)Mode) == RKG_VID_RTPM_MODE_DRIVER) ? 'I' : 'W',
           "video: rtpm: component %lu (node %lu) received a submission while the node is powered off: the job is queued "
           "and the node is brought back to F0 by the driver (mode %ld; the same reason is only counted after this)",
           K, Node, Mode);
  }
  return TRUE;
}

// 提交发现引擎"由运行时电源关闭"（或 F0 还没完成）时调用（vdec.c 的提交入口）：计一次提交并排上电
BOOLEAN
RkgVidRtpmWantOn (PGPU_DEVICE Dev, ULONG Node)
{
  return vidRtpmWantOnCommon(Dev, Node, TRUE);
}

// 打开视频设备的上下文时调用（ddi.c 的 RkgCreateVideoContext）：这是"用到这个节点"的第一个事件之一，与第一笔提交同样
//   把节点带回 F0，但不计提交数、不写提交的受理行。任何 IRQL
BOOLEAN
RkgVidRtpmWantOnOpen (PGPU_DEVICE Dev, ULONG Node)
{
  return vidRtpmWantOnCommon(Dev, Node, FALSE);
}

// 一列引擎的"队列为空"与"有作业在执行"（出参口径与 vidRtpmHoldNode 相同：全部为空才 1，任一在执行即 1）。
//   取每个引擎的 VidJobLock 一次、放掉再取下一个，不嵌套。引擎的队列还没有建立（VidJobReady 为 0）时按空处理、
//   不取锁——那时没有任何作业能在它上面排队，而锁由第一个视频上下文的 RkgVidJobInit 初始化，可能正在初始化。任何 IRQL
static VOID
vidRtpmNodeQueue (PGPU_DEVICE Dev, uint32_t Set, uint32_t *QueueEmpty, uint32_t *Inflight)
{
  uint32_t Eng[RKG_VID_ENGINE_COUNT];
  ULONG    N;
  ULONG    I;
  uint32_t Qe = 1u;
  uint32_t In = 0u;

  N = RkgVidRtpmNodeOrder(Set, 0u, Eng, (uint32_t)RKG_VID_ENGINE_COUNT);
  for (I = 0ul; I < N; I++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[Eng[I]];
    KIRQL            Irql;

    if (E->VidJobReady == 0) {
      continue;                                    // 队列还没有建立：按空处理，不取锁
    }
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    if (!IsListEmpty(&E->VidJobs)) {
      Qe = 0u;
    }
    if (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) {
      In = 1u;
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
  }
  if (QueueEmpty != NULL) {
    *QueueEmpty = Qe;
  }
  if (Inflight != NULL) {
    *Inflight = In;
  }
}

// 布置一个组件的空闲计时器：相对时间 RKG_VID_RTPM_IDLE_DUE（100 ms）。计时器与 DPC 还没有建立时什么都不做（开关不为
//   2、或启动设备的组件表是空的）。不高于 DISPATCH；重复布置只把到期时间推后
static VOID
vidRtpmTimerArm (PGPU_DEVICE Dev, ULONG K)
{
  RKG_VID_RTPM_TIMER *T;
  LARGE_INTEGER       Due;

  if (K >= (ULONG)RKG_VID_RTPM_COMP_MAX) {
    return;
  }
  T = &Dev->Vid.RtpmTimer[K];
  if (InterlockedCompareExchange(&T->Inited, 0, 0) == 0) {
    return;
  }
  Due.QuadPart = (LONGLONG)RKG_VID_RTPM_IDLE_DUE;
  (VOID)KeSetTimer(&T->Timer, Due, &T->Dpc);
}

// 取消全部空闲计时器并排空当前处理器上已排队的 DPC。停止设备与 D3 之前、以及释放工作项之前调用（PASSIVE）。
//   与 DPC 的先后照 vdec.c 的 RkgVidRstDone：调用者已经在 RtpmLock 下置"停止中"，DPC 在同一个临界区里核它，因此本函数
//   之后不会再有新的排入；KeFlushQueuedDpcs 只排空当前处理器，别的处理器上越过核对的那一次已经置了"已排队"，由调用者
//   随后的等待收住
static VOID
vidRtpmTimersStop (PGPU_DEVICE Dev)
{
  ULONG K;

  for (K = 0u; K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    RKG_VID_RTPM_TIMER *T = &Dev->Vid.RtpmTimer[K];

    if (InterlockedCompareExchange(&T->Inited, 0, 0) != 0) {
      (VOID)KeCancelTimer(&T->Timer);
    }
  }
  KeFlushQueuedDpcs();
}

// 空闲计时器到期（DISPATCH）：在运行时电源的自旋锁下核"停止中"，没有停止时置本组件的"要关闭"并按需要排一次工作项。
//   "核对停止中、置已排队、排工作项"与停止一侧的"置停止中"在同一把锁的同一临界区里：停止一侧置起之后本 DPC 不可能再
//   排队，它随后的等待因此不会等一个还没可见的排入。不取 CtlLock、不碰硬件——判定与节点切换都在工作项里（PASSIVE）
_Function_class_(KDEFERRED_ROUTINE)
static VOID
vidRtpmIdleDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2)
{
  RKG_VID_RTPM_TIMER *T = (RKG_VID_RTPM_TIMER *)Context;
  PGPU_DEVICE         Dev;
  ULONG               K;
  KIRQL               Irql;

  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(Arg1);
  UNREFERENCED_PARAMETER(Arg2);
  if (T == NULL || T->Dev == NULL) {
    return;
  }
  Dev = T->Dev;
  K = T->Comp;
  if (K == 0ul || K >= (ULONG)RKG_VID_RTPM_COMP_MAX) {
    return;
  }
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  if (Dev->Vid.RtpmStopping == 0 && Dev->Vid.RtpmWork != NULL &&
      RkgVidRtpmModeEffective(Dev->Vid.Rtpm.Mode) == RKG_VID_RTPM_MODE_DRIVER) {
    InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 1);
    if (Dev->Vid.RtpmQueued == 0) {
      InterlockedExchange(&Dev->Vid.RtpmQueued, 1);
      IoQueueWorkItemEx(Dev->Vid.RtpmWork, vidRtpmWorkRoutine, DelayedWorkQueue, Dev);
    } else {
      InterlockedExchange(&Dev->Vid.RtpmRequeue, 1); // 正在执行的那一次收尾时再排
    }
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
}

// 启动设备建好组件表之后与回到 D0 之后（PASSIVE）：开关为 0 或 2（驱动自管）时为每个视频组件建立空闲计时器（只在第一次
//   建立，回到 D0 复用），再为每个视频组件布置一次——启动之后一直不用的节点也会关闭。开关为 1 时空闲由系统判，这里
//   一笔都不写
VOID
RkgVidRtpmIdleStart (PGPU_DEVICE Dev)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG         K;

  if (R->Mode == RKG_VID_RTPM_MODE_WDDM) {
    return;                                        // 报给系统的那一档空闲由系统判（F 状态请求走两个运行时电源 DDI）
  }
  for (K = 1u; K < R->Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    RKG_VID_RTPM_TIMER *T = &Dev->Vid.RtpmTimer[K];

    if (R->Comp[K].Kind == RKG_RTPM_KIND_DISPLAY) {
      continue;                                    // 显示组件由系统判空闲（F 状态请求走显示一侧），不经视频节点的计时器
    }
    if (R->Comp[K].StateCount < 2u) {
      continue;                                    // 只有 F0 的组件（防御：组件 0 不在这里）
    }
    if (InterlockedCompareExchange(&T->Inited, 0, 0) == 0) {
      T->Dev = Dev;
      T->Comp = K;
      KeInitializeTimerEx(&T->Timer, NotificationTimer);
      KeInitializeDpc(&T->Dpc, vidRtpmIdleDpc, T);
      InterlockedExchange(&T->Inited, 1);          // 对象建好之后才发布：DPC 看到它才可能被 KeSetTimer 排入
    }
    vidRtpmTimerArm(Dev, K);
  }
}

// 按需上电的起点（启动设备建好节点表与组件表之后、每次回到 D0 之后；持 CtlLock、PASSIVE）：把还没有上电的组件的当前
//   F 状态置 F1、把它的引擎的 RtpmOff 置 1，并清这些单元的上电结论。此后一个单元只在被用到时上电：第一个打开这个节点
//   的视频上下文（ddi.c 的 RkgCreateVideoContext）或第一笔视频作业（vdec.c 的提交）经 RkgVidRtpmWantOn 排一次工作项，
//   工作项按单元的 ChainUp 把它带回 F0；空闲计时器到期再按 ChainDown 关掉。单元已经在运行时跳过（D3 之前没有真的断电
//   的路径回到 D0 时不清它的结论）。写一行 I 说明这一次有几个单元等着按需上电
//   为什么在启动设备里做而不是在各单元的链里：一个单元都还没上电时节点表与组件表已经建好（qai.c 的 RkgVidNodesSet），
//   系统看到的节点与"已经上电"无关；组件的 F 状态从这里起算，提交侧的受理判定因此把第一笔作业当"节点在 F1"处理。
VOID
RkgVidRtpmOnDemandArm (PGPU_DEVICE Dev)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG         K;
  KIRQL         Irql;
  ULONG         Armed = 0ul;

  for (K = 1u; K < R->Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    RKG_VID_RTPM_COMP *C = &R->Comp[K];
    uint32_t           Eng[RKG_VID_ENGINE_COUNT];
    ULONG              N;
    ULONG              I;
    BOOLEAN            Running = FALSE;

    if (C->Kind == RKG_RTPM_KIND_DISPLAY || C->StateCount < 2u) {
      continue;
    }
    N = RkgVidRtpmNodeOrder(RkgVidNodeEngines(RkgVidNodeTableGet(Dev), (uint32_t)C->Node), 0u, Eng,
                            (uint32_t)RKG_VID_ENGINE_COUNT);
    for (I = 0ul; I < N; I++) {
      ULONG Unit = RkgVidUnitOfEngine((ULONG)Eng[I]);

      if (Unit < (ULONG)RKG_VID_UNIT_COUNT && Dev->Vid.Unit[Unit].Running != FALSE) {
        Running = TRUE;                            // 这个单元还在运行：不把它记成"没上电"
      }
    }
    if (Running != FALSE) {
      continue;
    }
    KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
    C->Cur = RKG_VID_RTPM_F1;
    KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
    InterlockedExchange(&Dev->Vid.RtpmWantUp[K], 0);          // 请求按组件记：清一次就够
    InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 0);
    for (I = 0ul; I < N; I++) {
      ULONG Unit = RkgVidUnitOfEngine((ULONG)Eng[I]);

      InterlockedExchange(&Dev->Vid.Eng[Eng[I]].RtpmOff, 1); // 提交照常受理、作业排队
      InterlockedExchange(&Dev->Vid.Eng[Eng[I]].RtpmHold, 0);
      if (Unit < (ULONG)RKG_VID_UNIT_COUNT) {
        RkgVidUnitReadyClear(Dev, Unit);          // 这个单元没有上电：结论从"还没有结论"起算（别的单元不动）
      }
    }
    Armed++;
  }
  if (Armed != 0ul) {
    GpuLog('I', "video: rtpm: %lu node(s) wait for first use: no video unit is powered on at start device or D0 "
           "(a video context or the first submission brings the node back to F0, idleness brings it back to F1)", Armed);
  }
}

// 空闲边沿（作业完成并上报之后、本引擎队列为空时由 vdec.c 的 vidJobPump 调用，不高于 DISPATCH）：按组件（节点）判一次
//   RkgVidRtpmIdleArm，为 1 时布置本组件的空闲计时器。一个节点的两个引擎共用一个组件，因此两个引擎的队列与"在执行"合成
//   一组入参：任一引擎忙时不布置（按引擎计时会在一个引擎空闲时关掉另一个仍在用的单元）
VOID
RkgVidRtpmIdleEdge (PGPU_DEVICE Dev, ULONG Node)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG         K;
  uint32_t      Set;
  uint32_t      Qe = 1u;
  uint32_t      In = 0u;

  if (R->Mode == RKG_VID_RTPM_MODE_WDDM) {
    return;                                        // 报给系统的那一档空闲由系统判
  }
  K = vidRtpmIxOfNode(Dev, Node);
  if (K >= (ULONG)RKG_VID_RTPM_COMP_MAX || K >= R->Count || R->Comp[K].StateCount < 2u) {
    return;
  }
  if (InterlockedCompareExchange(&Dev->Vid.RtpmStopping, 0, 0) != 0) {
    return;                                        // 停止中：计时器不再布置（停止一侧已经取消过）
  }
  Set = RkgVidNodeEngines(RkgVidNodeTableGet(Dev), (uint32_t)Node);
  if (Set == 0u) {
    return;
  }
  vidRtpmNodeQueue(Dev, Set, &Qe, &In);
  // 组件的当前 F 状态由节点的切换路径在 RtpmLock 内写（本函数在 DPC 里运行，不取那把锁）：互锁读
  if (RkgVidRtpmIdleArm(R->Mode, (uint32_t)InterlockedCompareExchange((volatile LONG *)&R->Comp[K].Cur, 0, 0),
                        Qe, In) == 0u) {
    return;
  }
  vidRtpmTimerArm(Dev, K);
}

// 提交入队时调用（含 F1 期间的受理，不高于 DISPATCH）：取消本节点的空闲计时器并清"要关闭"——作业到了，这个节点不能在
//   下一次计时期满时关掉。取消与计时器到期竞争时由工作项自己的判定兜底：那一刻队列不空，按"忙"拒绝、不重新布置。
//   开关为 1 时一笔都不写
VOID
RkgVidRtpmIdleCancel (PGPU_DEVICE Dev, ULONG Node)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG         K;

  if (R->Mode == RKG_VID_RTPM_MODE_WDDM || R->Count == 0u) {
    return;
  }
  K = vidRtpmIxOfNode(Dev, Node);
  if (K >= (ULONG)RKG_VID_RTPM_COMP_MAX || K >= R->Count) {
    return;
  }
  if (InterlockedCompareExchange(&Dev->Vid.RtpmTimer[K].Inited, 0, 0) != 0) {
    (VOID)KeCancelTimer(&Dev->Vid.RtpmTimer[K].Timer);
  }
  InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 0);
}

// 运行时电源正在切换（RtpmSwitching）、任一引擎被 RtpmHold 扣着或任一视频单元仍在运行（Running / EncOn / Enc1On）时返回 1：
//   按需探测（持有 CtlLock）的前提是相关域已断电、没有单元正在运行也没有未完成的运行时切换；按需上电下"组件在 F1、
//   RtpmOff 为 1、单元未运行"正是断电空闲态，放行探测，探测结束后单元仍断电、F1 记账不变。出参返回是哪个对象
//   （见 video.h 的说明）：Kind 1 = 正在切换，2 = 单元仍在运行，3 = 引擎被 RtpmHold 扣着，0 = 不忙。任何 IRQL
ULONG
RkgVidRtpmBusyDetail (PGPU_DEVICE Dev, ULONG *Comp, ULONG *Node, ULONG *Eng, ULONG *Kind)
{
  const RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG               K;

  if (InterlockedCompareExchange(&Dev->Vid.RtpmSwitching, 0, 0) != 0) {
    LONG Sw = InterlockedCompareExchange(&Dev->Vid.RtpmSwitchComp, 0, 0);

    if (Comp != NULL) {
      *Comp = (Sw >= 0 && (ULONG)Sw < R->Count && (ULONG)Sw < (ULONG)RKG_VID_RTPM_COMP_MAX)
                  ? (ULONG)Sw : (ULONG)RKG_VID_RTPM_COMP_MAX;
    }
    if (Node != NULL) {
      *Node = (Sw >= 0 && (ULONG)Sw < R->Count && (ULONG)Sw < (ULONG)RKG_VID_RTPM_COMP_MAX)
                  ? (ULONG)R->Comp[Sw].Node : (ULONG)RKG_VID_NODE_3D;
    }
    if (Eng != NULL) {
      *Eng = (ULONG)RKG_VID_ENGINE_COUNT;
    }
    if (Kind != NULL) {
      *Kind = 1ul;
    }
    return 1ul;
  }
  for (K = 0u; K < (ULONG)RKG_VID_ENGINE_COUNT; K++) {
    if (InterlockedCompareExchange(&Dev->Vid.Eng[K].RtpmHold, 0, 0) != 0) {
      if (Comp != NULL) {
        *Comp = (ULONG)RKG_VID_RTPM_COMP_MAX;
      }
      if (Node != NULL) {
        *Node = (ULONG)RkgVidJobNodeOfEngine(RkgVidNodeTableGet(Dev), (uint32_t)K);
      }
      if (Eng != NULL) {
        *Eng = K;
      }
      if (Kind != NULL) {
        *Kind = 3ul;
      }
      return 1ul;
    }
  }
  for (K = 0u; K < (ULONG)RKG_VID_ENGINE_COUNT; K++) {
    ULONG   Unit = RkgVidUnitOfEngine(K);
    BOOLEAN On = FALSE;

    if (Unit < (ULONG)RKG_VID_UNIT_COUNT) {
      if (Dev->Vid.Unit[Unit].Running != FALSE) {
        On = TRUE;
      } else if ((Unit == RKG_VID_UNIT_VENC0 && Dev->Vid.EncOn != FALSE) ||
                 (Unit == RKG_VID_UNIT_VENC1 && Dev->Vid.Enc1On != FALSE)) {
        On = TRUE;
      }
    }
    if (On != FALSE) {
      ULONG Nd = (ULONG)RkgVidJobNodeOfEngine(RkgVidNodeTableGet(Dev), (uint32_t)K);

      if (Comp != NULL) {
        *Comp = (Nd != 0ul) ? vidRtpmIxOfNode(Dev, Nd) : (ULONG)RKG_VID_RTPM_COMP_MAX;
      }
      if (Node != NULL) {
        *Node = Nd;
      }
      if (Eng != NULL) {
        *Eng = K;
      }
      if (Kind != NULL) {
        *Kind = 2ul;
      }
      return 1ul;
    }
  }
  if (Comp != NULL) {
    *Comp = (ULONG)RKG_VID_RTPM_COMP_MAX;
  }
  if (Node != NULL) {
    *Node = (ULONG)RKG_VID_NODE_3D;
  }
  if (Eng != NULL) {
    *Eng = (ULONG)RKG_VID_ENGINE_COUNT;
  }
  if (Kind != NULL) {
    *Kind = 0ul;
  }
  return 0ul;
}

ULONG
RkgVidRtpmBusy (PGPU_DEVICE Dev)
{
  return RkgVidRtpmBusyDetail(Dev, NULL, NULL, NULL, NULL);
}

// 段 0（组件 0，节点 0）在开关 GpuRtpm 不为 0 时改取整个 GPU 运行时电源（GPU_DEVICE.GpuRtpm）的 F 状态与计数：视频的
//   代码按"StateCount 小于 2"跳过组件 0，视频一侧这一段恒为 0，这里不覆盖任何视频的读数。头四项（开关、组件数、电源
//   管理状态、空闲时长）仍是视频的，出参里没有放 GpuRtpm 模式的字段。Refused 是按动作计的拒绝与推迟次数之和（64 位
//   求和再饱和到 32 位）。ArrivedInF1 由提交路径以互锁操作累加（PASSIVE 与 DISPATCH），其余计数由切换路径在 CtlLock
//   下写；诊断只读、不取锁：每项是对齐的 32 位读，读到的是某一时刻
//   的值，各项之间可能差一次切换。不唤醒 GPU、不访问硬件。任何 IRQL
static VOID
vidRtpmGpuSegFill (PGPU_DEVICE Dev, RKG_VID_RTPM_SEG *Seg)
{
  const RKG_GPU_RTPM *G = &Dev->GpuRtpm;
  uint64_t            Sum = 0u;
  ULONG               A;

  if (G->Mode == RKG_GPU_RTPM_MODE_OFF) {
    return;
  }
  for (A = 0u; A < (ULONG)RKG_GPU_RTPM_ACT_COUNT; A++) {
    Sum += (uint64_t)G->Refused[A];
  }
  Seg->Node = RKG_VID_NODE_3D;
  Seg->FState = G->Cur;
  Seg->ToF1 = G->ToF1;
  Seg->ToF0 = G->ToF0;
  Seg->Refused = (Sum > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Sum;
  Seg->ArrivedInF1 = G->ArrivedInF1;
  Seg->Fail = G->Fail;
  Seg->LastDownUs = G->LastDownUs;
  Seg->LastUpUs = G->LastUpUs;
  Seg->MaxUpUs = G->MaxUpUs;
}

// 诊断出参（VIDEO_STATE 第 7 版）的取数：在运行时电源的自旋锁下把开关、组件数、电源管理状态与每个组件的十项拷一份。
//   出参先整块清零，只有建出的组件才填段，其余段保持 0。锁内只做拷贝（不碰硬件、不分配、不写日志）；计数由工作项与
//   空闲计时器的 DPC 累加，这里取的是当时的值。段 0 最后按 vidRtpmGpuSegFill 填（GpuRtpm 为 0 时不动）。任何 IRQL
//   （escape.c 在 PASSIVE 调用）
VOID
RkgVidRtpmStateFill (PGPU_DEVICE Dev, RKG_VID_RTPM_SNAP *Out)
{
  const RKG_VID_RTPM *R;
  KIRQL               Irql;
  ULONG               K;

  if (Out == NULL) {
    return;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (Dev == NULL) {
    return;
  }
  if (Dev->Vid.RtpmLockInit == 0) {
    vidRtpmGpuSegFill(Dev, &Out->Seg[0]);        // 启动设备还没跑到 RkgVidRtpmInit：没有组件表，视频一侧全 0
    return;
  }
  R = &Dev->Vid.Rtpm;
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  Out->Mode = R->Mode;
  Out->Comps = R->Count;
  Out->PmState = (uint32_t)Dev->Vid.RtpmPmState;
  Out->IdleMs = (R->Mode == RKG_VID_RTPM_MODE_WDDM) ? 0u : RKG_VID_RTPM_IDLE_MS;
  for (K = 0u; K < R->Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    const RKG_VID_RTPM_COMP *C = &R->Comp[K];

    Out->Seg[K].Node = C->Node;
    Out->Seg[K].FState = C->Cur;
    Out->Seg[K].ToF1 = C->ToF1;
    Out->Seg[K].ToF0 = C->ToF0;
    Out->Seg[K].Refused = C->Refused;
    Out->Seg[K].ArrivedInF1 = C->ArrivedInF1;
    Out->Seg[K].Fail = C->Fail;
    Out->Seg[K].LastDownUs = C->LastDownUs;
    Out->Seg[K].LastUpUs = C->LastUpUs;
    Out->Seg[K].MaxUpUs = C->MaxUpUs;
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  vidRtpmGpuSegFill(Dev, &Out->Seg[0]);
}

// 节点的引擎集合按引擎号从小到大排列（上电的次序）：返回项数，写入 Eng
static uint32_t
vidRtpmOrderUp (PGPU_DEVICE Dev, ULONG Node, uint32_t *Eng, uint32_t Cap)
{
  uint32_t Set = RkgVidNodeEngines(RkgVidNodeTableGet(Dev), (uint32_t)Node);

  return RkgVidRtpmNodeOrder(Set, 0u, Eng, Cap);
}

// 节点的一次下电判定：在本节点每个引擎的 VidJobLock 下核"队列为空、VidJobBusy 为 0、VidResetAsk 为 0、
//   VidJobBlocked 为 0"，全部成立才在同一临界区里置 RtpmHold。任一不成立时把已经置上的清掉（vidRtpmReleaseNode，
//   Node 是本组件的节点序，供它为期间到达的作业补调度）并返回 FALSE。
//   出参填本次判定的原因与四个判据的真实取值（node 的每个引擎合起来：QueueEmpty 全部为空才为 1，其余任一成立即为 1），
//   调用者据此写拒绝行——拒绝行里的取值因此与刚才的判定同源，不是常数。
//   原因：VidResetAsk 或 VidJobBlocked 非 0 是"复位待处理 / 等复位"（RKG_VID_RTPM_WHY_RESET），其余是"忙"
//   （RKG_VID_RTPM_WHY_BUSY）。PASSIVE，调用者持 CtlLock。置了 RtpmHold 的引擎不再启动作业，此后到达的作业留在队列里，
//   F1 期间一个作业都不会启动
static BOOLEAN
vidRtpmHoldNode (PGPU_DEVICE Dev, ULONG Node, uint32_t Set, uint32_t *Why, uint32_t *QueueEmpty, uint32_t *Inflight,
                 uint32_t *ResetAsk, uint32_t *Blocked)
{
  uint32_t Eng[RKG_VID_ENGINE_COUNT];
  ULONG    N;
  ULONG    I;
  BOOLEAN  Ok = TRUE;
  uint32_t Qe = 1u;
  uint32_t In = 0u;
  uint32_t Ra = 0u;
  uint32_t Bl = 0u;

  N = RkgVidRtpmNodeOrder(Set, 1u, Eng, (uint32_t)RKG_VID_ENGINE_COUNT);
  for (I = 0ul; I < N; I++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[Eng[I]];
    KIRQL            Irql = PASSIVE_LEVEL;
    BOOLEAN          Locked = FALSE;
    BOOLEAN          Free = TRUE;
    BOOLEAN          Empty = TRUE;
    BOOLEAN          Busy = FALSE;

    // 队列还没有建立（VidJobReady 为 0）时不取锁：锁由第一个视频上下文的 RkgVidJobInit 初始化，可能正在初始化；
    //   那时没有任何作业能在这个引擎上排队，按空处理，其余三项照判
    if (E->VidJobReady != 0) {
      KeAcquireSpinLock(&E->VidJobLock, &Irql);
      Locked = TRUE;
      if (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) {
        Busy = TRUE;                               // 有作业在执行
      }
      if (!IsListEmpty(&E->VidJobs)) {
        Empty = FALSE;                             // 队列不空
      }
    }
    if (InterlockedCompareExchange(&E->VidResetAsk, 0, 0) != 0) {
      Ra = 1u;                                     // 复位待处理
    }
    if (InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) != 0) {
      Bl = 1u;                                     // 等复位
    }
    if ((Busy != FALSE) || (Empty == FALSE) || (Ra != 0u) || (Bl != 0u)) {
      Free = FALSE;
    }
    if (Free != FALSE) {
      InterlockedExchange(&E->RtpmHold, 1);        // 与判定同一临界区：此后 pump 看到它不启动
    }
    if (Locked != FALSE) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
    }
    if (Empty == FALSE) {
      Qe = 0u;
    }
    if (Busy != FALSE) {
      In = 1u;
    }
    if (Free == FALSE) {
      Ok = FALSE;
      /* 继续核后面的引擎：拒绝行要写出节点里全部判据的真实取值（两个引擎的节点把两边的都看一遍）。已经置上的
         RtpmHold 在末尾一起清掉 */
    }
  }
  if (Ok == FALSE) {
    vidRtpmReleaseNode(Dev, Node, Set);            // 清掉已经置上的"暂停推队列"，补推这期间到达的作业
    InterlockedIncrement(&Dev->Vid.RtpmBusyRefused);
  }
  if (QueueEmpty != NULL) {
    *QueueEmpty = Qe;
  }
  if (Inflight != NULL) {
    *Inflight = In;
  }
  if (ResetAsk != NULL) {
    *ResetAsk = Ra;
  }
  if (Blocked != NULL) {
    *Blocked = Bl;
  }
  if (Why != NULL) {
    *Why = ((Ra != 0u) || (Bl != 0u)) ? RKG_VID_RTPM_WHY_RESET : RKG_VID_RTPM_WHY_BUSY;
  }
  return Ok;
}

// 清本节点各引擎的 RtpmHold（判定失败与下电完成之后），并为 RtpmHold 期间到达的作业补一次调度：那时的提交与推队列
//   看到 RtpmHold 只把作业留在队列里（提交侧的受理判定为 HOLD，不排上电），放开之后不会再有别处推它。只处理清掉之前
//   确实置着、且此刻队列不空的引擎：没有被运行时电源关掉的（RtpmOff 为 0：判定失败，或这个单元的下电链失败）推一次
//   队列；已被关掉的置本组件的"要打开"，由工作项把节点带回 F0。先清 RtpmHold、再看队列：之后到达的提交看到的已经
//   不是 HOLD，自己排上电或启动。队列为空的引擎不推：推空队列是一次空闲边沿，会重新布置空闲计时器。
//   PASSIVE，调用者持 CtlLock（推队列与 RkgVidRtpmNodeUp 同一条件）
static VOID
vidRtpmReleaseNode (PGPU_DEVICE Dev, ULONG Node, uint32_t Set)
{
  uint32_t Eng[RKG_VID_ENGINE_COUNT];
  uint32_t Empty;
  ULONG    N;
  ULONG    I;
  BOOLEAN  Want = FALSE;

  N = RkgVidRtpmNodeOrder(Set, 0u, Eng, (uint32_t)RKG_VID_ENGINE_COUNT);
  for (I = 0ul; I < N; I++) {
    if (InterlockedExchange(&Dev->Vid.Eng[Eng[I]].RtpmHold, 0) == 0) {
      continue;                                    // 这一次没有置过：它的作业没有被扣住
    }
    vidRtpmNodeQueue(Dev, 1u << Eng[I], &Empty, NULL);
    if (Empty != 0u) {
      continue;
    }
    if (InterlockedCompareExchange(&Dev->Vid.Eng[Eng[I]].RtpmOff, 0, 0) == 0) {
      RkgVidJobResume(Dev, (ULONG)Eng[I]);
    } else {
      Want = TRUE;
    }
  }
  if (Want != FALSE) {
    (VOID)RkgVidRtpmWantOn(Dev, Node);             // 工作项正在执行：置"收尾再排一次"，下一轮处理"要打开"
  }
}

// 一次切换的耗时（µs）：KeQueryInterruptTime 的 100 ns 计数之差
static ULONG64
vidRtpmUs (ULONG64 T0)
{
  return (KeQueryInterruptTime() - T0) / 10ull;
}

// 一次切换写一行（前 RKG_VID_RTPM_LOG_FIRST 次），之后只计数。"结果"一栏写这一次的真实结果：全部单元成功写 ok，
//   有失败写 fail <失败单元数>/<单元数>（失败的单元另有 W 行）。第一次切换的链另外自己写了 D 行
static VOID
vidRtpmLogSwitch (PGPU_DEVICE Dev, ULONG K, uint32_t From, uint32_t To, ULONG64 Us, PCSTR Source, ULONG Failed,
                  ULONG Total)
{
  const RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[K];
  LONG                     Nth = InterlockedIncrement(&Dev->Vid.RtpmSwitchCount);
  char                     Res[24];

  if (Nth > (LONG)RKG_VID_RTPM_LOG_FIRST) {
    return;
  }
  if (Failed != 0ul) {
    (VOID)RtlStringCchPrintfA(Res, ARRAYSIZE(Res), "fail %lu/%lu", Failed, Total);
  } else {
    (VOID)RtlStringCchPrintfA(Res, ARRAYSIZE(Res), "ok");
  }
  GpuLog('I', "video: rtpm: component %lu (node %lu %s) F%u -> F%u: %s in %llu us (%s)", K, (ULONG)C->Node,
         RkgVidRtpmCompText(C->Name), From, To, Res, (unsigned long long)Us, Source);
}

// 记一次拒绝或跳过：组件的 Refused 与当前 F 状态在 RtpmLock 内读改（组件项只在那把锁内写），返回锁内拷出的
//   当前 F 状态。拒绝行在放锁之后写，用它作"从哪个状态"一栏。PASSIVE，调用者持 CtlLock
static uint32_t
vidRtpmCountRefused (PGPU_DEVICE Dev, RKG_VID_RTPM_COMP *C)
{
  KIRQL    Irql;
  uint32_t Cur;

  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  C->Refused++;
  Cur = C->Cur;
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  return Cur;
}

// 一次拒绝或跳过写一行 W：对象、原因与各判据的取值；同一组件同一原因只写第一次。五项判据是队列为空、有作业在执行、
//   VidResetAsk（复位待处理）、VidJobBlocked（等复位）与整卡复位进行中，取值都来自这一次的判定。Cur 是调用者在
//   RtpmLock 内拷贝的当前 F 状态（组件项只在那把锁内写）
static VOID
vidRtpmLogRefuse (PGPU_DEVICE Dev, ULONG K, uint32_t Why, uint32_t Want, uint32_t Cur, uint32_t QueueEmpty,
                  uint32_t Inflight, uint32_t ResetPending, uint32_t BlockedWait, uint32_t Tdr)
{
  const RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[K];
  LONG                     Bit = 1L << Why;

  if ((InterlockedOr(&Dev->Vid.RtpmRefuseShown[K], Bit) & Bit) != 0) {
    return;
  }
  GpuLog('W', "video: rtpm: component %lu (node %lu %s) F%u -> F%u refused (%s): queue empty %u, job in flight %u, "
         "reset pending %u, waiting for the reset %u, adapter reset %u (the same reason is only written once per "
         "component)", K, (ULONG)C->Node, RkgVidRtpmCompText(C->Name), Cur, Want,
         (Why == RKG_VID_RTPM_WHY_BUSY) ? "the node is busy" :
         (Why == RKG_VID_RTPM_WHY_RESET) ? "a reset is pending" :
         (Why == RKG_VID_RTPM_WHY_TDR) ? "an adapter reset is active" : "the device is stopping",
         QueueEmpty, Inflight, ResetPending, BlockedWait, Tdr);
}

// 一次请求的判定（持 CtlLock、PASSIVE）：先写"切换中"、再核整卡复位进行中的标志，然后读本节点各引擎的判据，最后
//   交纯函数 RkgVidRtpmPlan 选动作。整卡复位已经置起时切换先退开（F1 拒绝、F0 推迟），由调用者按动作处理。
//   返回动作；*Tdr 与四个判据出参是这一次判定用到的值（拒绝行据此写真实的取值，不是常数）。调用者做完动作之后
//   调 vidRtpmEndSwitch
static uint32_t
vidRtpmDecide (PGPU_DEVICE Dev, ULONG K, uint32_t Want, uint32_t *Tdr, uint32_t *QueueEmpty, uint32_t *Inflight,
               uint32_t *ResetPending, uint32_t *BlockedWait)
{
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[K];
  uint32_t           Eng[RKG_VID_ENGINE_COUNT];
  uint32_t           Qe = 1u;
  uint32_t           In = 0u;
  uint32_t           Ra = 0u;
  uint32_t           Bl = 0u;
  uint32_t           TdrOn;
  ULONG              N;
  ULONG              I;

  if (vidRtpmBeginSwitch(Dev, K) == FALSE) {
    TdrOn = 1u;                                    // 整卡复位进行中：这一次不动硬件
  } else {
    TdrOn = 0u;
  }
  N = vidRtpmOrderUp(Dev, C->Node, Eng, (uint32_t)RKG_VID_ENGINE_COUNT);
  for (I = 0ul; I < N; I++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[Eng[I]];
    KIRQL            Irql = PASSIVE_LEVEL;
    BOOLEAN          Locked = FALSE;

    // 队列还没有建立（VidJobReady 为 0）时不取锁，按空处理（理由同 vidRtpmHoldNode）
    if (E->VidJobReady != 0) {
      KeAcquireSpinLock(&E->VidJobLock, &Irql);
      Locked = TRUE;
      if (!IsListEmpty(&E->VidJobs)) {
        Qe = 0u;
      }
      if (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) {
        In = 1u;
      }
    }
    if (InterlockedCompareExchange(&E->VidResetAsk, 0, 0) != 0) {
      Ra = 1u;
    }
    if (InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) != 0) {
      Bl = 1u;
    }
    if (Locked != FALSE) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
    }
  }
  if (TdrOn != 0u) {
    vidRtpmEndSwitch(Dev);                         // 明面上的"切换中"不占着：复位不必等一次不动的判定
  }
  if (Tdr != NULL) {
    *Tdr = TdrOn;
  }
  if (QueueEmpty != NULL) {
    *QueueEmpty = Qe;
  }
  if (Inflight != NULL) {
    *Inflight = In;
  }
  if (ResetPending != NULL) {
    *ResetPending = Ra;
  }
  if (BlockedWait != NULL) {
    *BlockedWait = Bl;
  }
  return RkgVidRtpmPlan(C->Cur, Want, Qe, In, Ra, TdrOn,
                        (InterlockedCompareExchange(&Dev->Vid.RtpmStopping, 0, 0) != 0) ? 1u : 0u);
}

// 节点的下电（持 CtlLock、PASSIVE）：判定通过之后置"切换进行中"，按节点的引擎集合从第二引擎起依次调用单元的 ChainDown，
//   完成的单元所属引擎置 RtpmOff，清"切换进行中"，组件进 F1。某个单元失败时其余单元照关、该引擎不置 RtpmOff、计 Fail。
//   本组件的项（Cur、ToF1、Refused、LastDownUs 与 Fail）在 RtpmLock 内写：诊断出参、空闲边沿的 DPC 与任意 IRQL 的
//   忙判定都在读它们。锁内只赋值，拒绝行与切换行在放锁之后写，取值用锁内拷出的局部变量。Fail 是互锁加（读者按对齐的
//   32 位读）。
//   返回 TRUE = 节点已断电
BOOLEAN
RkgVidRtpmNodeDown (PGPU_DEVICE Dev, ULONG K)
{
  RKG_VID_RTPM_COMP *C;
  uint32_t           Eng[RKG_VID_ENGINE_COUNT];
  uint32_t           Why = RKG_VID_RTPM_WHY_BUSY;
  uint32_t           QueueEmpty = 1u;
  uint32_t           Inflight = 0u;
  uint32_t           ResetAsk = 0u;
  uint32_t           Blocked = 0u;
  uint32_t           Tdr;
  ULONG              Failed = 0ul;
  ULONG              N;
  ULONG              I;
  uint32_t           Set;
  ULONG64            T0;
  ULONG64            Us;
  uint32_t           Cur;
  BOOLEAN            Quiet;
  KIRQL              Irql;
  BOOLEAN            All = TRUE;

  if (K >= (ULONG)RKG_VID_RTPM_COMP_MAX || K >= Dev->Vid.Rtpm.Count) {
    return FALSE;
  }
  C = &Dev->Vid.Rtpm.Comp[K];
  if (C->Kind == RKG_RTPM_KIND_DISPLAY) {
    return FALSE;                                  // 显示组件不在视频节点的链里（切换由显示一侧做）
  }
  if (C->StateCount < 2u || C->Cur == RKG_VID_RTPM_F1) {
    return (C->Cur == RKG_VID_RTPM_F1) ? TRUE : FALSE;
  }
  Set = RkgVidNodeEngines(RkgVidNodeTableGet(Dev), (uint32_t)C->Node);
  if (Set == 0u) {
    return FALSE;
  }
  /* 判定与拒绝行同源：这一次判到的原因与四个判据的取值都来自刚才那次核对（不是常数）。"复位待处理"与"等复位"归
     RKG_VID_RTPM_WHY_RESET，其余归 RKG_VID_RTPM_WHY_BUSY */
  if (vidRtpmHoldNode(Dev, (ULONG)C->Node, Set, &Why, &QueueEmpty, &Inflight, &ResetAsk, &Blocked) == FALSE) {
    Tdr = ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u;
    Cur = vidRtpmCountRefused(Dev, C);           // 锁内计数并拷出当前 F 状态，拒绝行在放锁之后写
    vidRtpmLogRefuse(Dev, K, Why, RKG_VID_RTPM_F1, Cur, QueueEmpty, Inflight, ResetAsk, Blocked, Tdr);
    return FALSE;
  }
  // 这一次切换的链要不要静默：这个组件已经切换过就静默（第 1 次照常写 D 行）
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  Quiet = ((C->ToF1 + C->ToF0) != 0u) ? TRUE : FALSE;
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, (Quiet != FALSE) ? 1 : 0);
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 1);
  T0 = KeQueryInterruptTime();
  N = RkgVidRtpmNodeOrder(Set, 1u, Eng, (uint32_t)RKG_VID_ENGINE_COUNT);
  for (I = 0ul; I < N; I++) {
    ULONG                    Unit = RkgVidUnitOfEngine((ULONG)Eng[I]);
    const RKG_VID_UNIT_DESC *U = (Unit < (ULONG)RKG_VID_UNIT_COUNT) ? RkgVidUnitDescOf(Unit) : NULL;
    BOOLEAN                  Ok;

    Ok = (U != NULL && U->ChainDown != NULL) ? U->ChainDown(Dev) : FALSE;
    if (Ok != FALSE) {
      InterlockedExchange(&Dev->Vid.Eng[Eng[I]].RtpmOff, 1);   // 这个单元的提交照常受理、作业排队
      RkgVidUnitReadyOff(Dev, Unit);                           // 结论记录跟着说"这个单元现在没有上电"
    } else {
      All = FALSE;
      Failed++;
      InterlockedIncrement((volatile LONG *)&C->Fail);
      GpuLog('W', "video: rtpm: component %lu (node %lu): engine %lu (unit %lu) could not be powered off; its "
             "submissions are refused as before (the reason line is from the chain)", K, (ULONG)C->Node, Eng[I], Unit);
    }
  }
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, 0);
  Us = vidRtpmUs(T0);
  // 组件进 F1 与三项计数在 RtpmLock 内写（见本函数头的说明），耗时在上面取
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  C->Cur = RKG_VID_RTPM_F1;
  if (All != FALSE) {
    C->ToF1++;
  }
  C->LastDownUs = (uint32_t)Us;
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  vidRtpmLogSwitch(Dev, K, RKG_VID_RTPM_F0, RKG_VID_RTPM_F1, Us, "runtime power", Failed, N);
  // 已下的引擎带着 RtpmOff 排队；这里清"暂停推队列"，并为 RtpmHold 期间到达的作业排上电（下电链失败的引擎推一次队列）
  vidRtpmReleaseNode(Dev, (ULONG)C->Node, Set);
  return All;
}

// 节点的上电（持 CtlLock、PASSIVE）：分两段。
//   1 先给节点的每个引擎置 RtpmHold（推队列暂停），再置"切换进行中"，按节点的引擎集合从主引擎起依次调用单元的
//     ChainUp，记下每个单元的结果。这一段里任何引擎都不启动作业：上电链在中途置"在运行"，之后还要建立超时计时器
//     与复位工作项（RkgVidRstInit）、打开 IOMMU 的中断屏蔽；只看"在运行"的推队列会在这之前启动作业。
//   2 全部单元上电之后组件回 F0，再逐个引擎清 RtpmOff 与 RtpmHold：成功的推一次队列，F1 期间与上电期间到达的作业从
//     队首起启动；失败的按失败清掉它的队列（作业永远启动不了，留着会让抢占与上报停住）。
//   两引擎节点因此在两个单元都上电之后一起开始执行：厂商内核在运行任务之前把同一队列的全部核一起上电
//   [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2_link.c:1690-1722,2201-2220]。
//   逐个单元上电、上电完即推队列时，主引擎在第二引擎的上电链（开发板实测 12～30 ms）结束之前就把这期间到达的作业
//   全部执行完，第二引擎收不到作业。组件先回 F0 再推队列：作业完成时的空闲边沿（RkgVidRtpmIdleEdge）要看到 F0
//   才布置空闲计时器，否则节点上电之后一直不再下电，直到下一个作业完成。本组件的项（Cur、ToF0、LastUpUs、MaxUpUs、
//   Fail）与下电同一规则写在 RtpmLock 内，锁内只赋值
BOOLEAN
RkgVidRtpmNodeUp (PGPU_DEVICE Dev, ULONG K)
{
  RKG_VID_RTPM_COMP *C;
  uint32_t           Eng[RKG_VID_ENGINE_COUNT];
  BOOLEAN            Up[RKG_VID_ENGINE_COUNT] = { FALSE };   // 第 1 段各单元 ChainUp 的结果（下标同 Eng）
  ULONG              N;
  ULONG              I;
  uint32_t           Set;
  ULONG64            T0;
  ULONG64            Us;
  uint32_t           UpUs;
  BOOLEAN            Quiet;
  KIRQL              Irql;
  ULONG              Failed = 0ul;
  BOOLEAN            All = TRUE;

  if (K >= (ULONG)RKG_VID_RTPM_COMP_MAX || K >= Dev->Vid.Rtpm.Count) {
    return FALSE;
  }
  C = &Dev->Vid.Rtpm.Comp[K];
  if (C->Kind == RKG_RTPM_KIND_DISPLAY || C->StateCount < 2u) {
    return FALSE;                                  // 组件 0 只有 F0；显示组件不在视频节点的链里
  }
  Set = RkgVidNodeEngines(RkgVidNodeTableGet(Dev), (uint32_t)C->Node);
  if (Set == 0u) {
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  Quiet = ((C->ToF1 + C->ToF0) != 0u) ? TRUE : FALSE;
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, (Quiet != FALSE) ? 1 : 0);
  N = RkgVidRtpmNodeOrder(Set, 0u, Eng, (uint32_t)RKG_VID_ENGINE_COUNT);
  // 第 1 段：先扣住整个节点再上电。RtpmHold 在 ChainUp 置"在运行"之前写好（互锁操作，全屏障）：推队列在 VidJobLock
  //   内读到"在运行"时一定也读到扣住，受理判定为 HOLD，不启动；读到不在运行时判定为 OPEN，提交侧排的上电请求由
  //   正在执行的这一次工作项收尾时再排一次，那时组件已在 F0，只清请求。两种情形的作业都由第 2 段推起来
  for (I = 0ul; I < N; I++) {
    InterlockedExchange(&Dev->Vid.Eng[Eng[I]].RtpmHold, 1);
  }
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 1);
  T0 = KeQueryInterruptTime();
  for (I = 0ul; I < N; I++) {
    ULONG                    Unit = RkgVidUnitOfEngine((ULONG)Eng[I]);
    const RKG_VID_UNIT_DESC *U = (Unit < (ULONG)RKG_VID_UNIT_COUNT) ? RkgVidUnitDescOf(Unit) : NULL;
    ULONG64                  UnitT0 = KeQueryInterruptTime();
    uint32_t                 Step = RKG_VID_UNIT_STEP_NONE;
    PCSTR                    Why = NULL;
    ULONG                    UnitMs;

    /* 每个单元的上电结论（设计判断第 7 条）：先判开关与失效状态，再执行这个单元的链；三种拒绝各写自己的步骤，链失败
       写链停在第几步与那一笔的期望与读数。判据读这一行与 Escape 0xE11，不解析整份日志去推断。失败只隔离这个单元
       ——同节点的另一个单元照常上电，别的节点与 GPU 不受影响 */
    if (U == NULL || U->ChainUp == NULL || Unit >= (ULONG)RKG_VID_UNIT_COUNT) {
      Step = RKG_VID_UNIT_STEP_STATE;
      Why = "no power-on chain for this engine";
      Up[I] = FALSE;
    } else if (Dev->Vid.Unit[Unit].Enable == 0u) {
      Step = RKG_VID_UNIT_STEP_SWITCH;
      Why = "the unit switch is 0";                 // 回到 D0 之后改了开关：节点表不重建，这里按当时的取值拒绝
      Up[I] = FALSE;
    } else if (Dev->Vid.Unit[Unit].State == RKG_VID_ST_BROKEN) {
      Step = RKG_VID_UNIT_STEP_STATE;
      Why = "the unit is marked broken";
      Up[I] = FALSE;
    } else {
      Dev->Vid.Unit[Unit].SeqFailStep = 0u;          // 清上一次的失败步：这一次的结论只写这一次的读数
      Up[I] = U->ChainUp(Dev);
      if (Up[I] == FALSE) {
        uint32_t Own = (uint32_t)Dev->Vid.Ready[Unit].Step;    // 链自己在拒绝的那一支记下的步骤

        if (Own == RKG_VID_UNIT_STEP_HWSCH || Own == RKG_VID_UNIT_STEP_PREREQ ||
            Own == RKG_VID_UNIT_STEP_STATE) {
          Step = Own;
          Why = (Own == RKG_VID_UNIT_STEP_HWSCH) ? "hardware scheduling is on"
                : ((Own == RKG_VID_UNIT_STEP_STATE) ? "the unit state does not allow a power-on"
                                                   : "a prerequisite for this unit is not met");
        } else if (Dev->Vid.Unit[Unit].SeqFailStep == 0u) {
          Step = RKG_VID_UNIT_STEP_PREREQ;                      // 一笔都没执行：拒在上电链之前
          Why = "a prerequisite for this unit is not met (no power-on step ran)";
        } else {
          Step = RKG_VID_UNIT_STEP_CHAIN;
          Why = "the power-on chain did not finish";
        }
      }
    }
    UnitMs = (ULONG)(vidRtpmUs(UnitT0) / 1000ull);
    if (Unit < (ULONG)RKG_VID_UNIT_COUNT) {
      RkgVidUnitReadyLog(Dev, Unit, Up[I], UnitMs, 0u, Step, Why, Dev->Vid.Unit[Unit].SeqFailStep,
                         Dev->Vid.Unit[Unit].SeqFailExpect, Dev->Vid.Unit[Unit].SeqFailLast);
    }
  }
  // 第 2 段：组件先回 F0（此后的空闲边沿才会布置计时器），再逐个引擎放开。放开仍在"切换进行中"之内，与原先逐个
  //   单元放开时相同：清队列与推队列的规则不变。组件项的写在 RtpmLock 内（与下电同一规则）
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  C->Cur = RKG_VID_RTPM_F0;
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  for (I = 0ul; I < N; I++) {
    ULONG Unit = RkgVidUnitOfEngine((ULONG)Eng[I]);

    InterlockedExchange(&Dev->Vid.Eng[Eng[I]].RtpmOff, 0);
    InterlockedExchange(&Dev->Vid.Eng[Eng[I]].RtpmHold, 0);
    if (Up[I] != FALSE) {
      RkgVidJobResume(Dev, (ULONG)Eng[I]);                // F1 期间与上电期间排着的作业从队首起启动
    } else {
      All = FALSE;
      Failed++;
      InterlockedIncrement((volatile LONG *)&C->Fail);
      (VOID)RkgVidJobPurgeOne(Dev, Eng[I], "runtime power on (the unit could not be powered on)");
      GpuLog('W', "video: rtpm: component %lu (node %lu): engine %lu (unit %lu) could not be powered on; its queued "
             "jobs are cleared and reported failed (the reason line is from the chain)", K, (ULONG)C->Node, Eng[I], Unit);
    }
  }
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, 0);
  Us = vidRtpmUs(T0);
  UpUs = (uint32_t)Us;
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  if (All != FALSE) {
    C->ToF0++;
  }
  C->LastUpUs = UpUs;
  if (C->MaxUpUs < UpUs) {
    C->MaxUpUs = UpUs;
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  vidRtpmLogSwitch(Dev, K, RKG_VID_RTPM_F1, RKG_VID_RTPM_F0, Us, "runtime power", Failed, N);
  return All;
}

// 工作项的处理体（持 CtlLock）：对每个组件依次处理驱动自己的"要打开"、驱动自管的"要关闭"与系统的 F 状态请求。三个
//   请求都经 vidRtpmDecide 选动作（判定与"切换中"的互斥在同一处）；系统请求做了动作（含拒绝与已在目标状态）之后把
//   组件记进 Done，由调用者在放掉 CtlLock 之后调完成回调——回调不在持任何驱动锁时调用。
//   推迟（整卡复位）与停止中的请求留着：前者由 RkgVidTdrRestart 末尾的 Kick 再排，后者由 RkgVidRtpmStopComplete 补调
static VOID
vidRtpmRun (PGPU_DEVICE Dev, ULONG *Done, ULONG *DoneN)
{
  RKG_VID_RTPM *R = &Dev->Vid.Rtpm;
  ULONG         K;

  *DoneN = 0ul;
  for (K = 0u; K < R->Count && K < (ULONG)RKG_VID_RTPM_COMP_MAX; K++) {
    RKG_VID_RTPM_COMP *C = &R->Comp[K];
    uint32_t           QueueEmpty;
    uint32_t           Inflight;
    uint32_t           ResetPending;
    uint32_t           BlockedWait;
    uint32_t           Tdr;
    uint32_t           Act;
    uint32_t           Want;
    uint32_t           Cur;

    /* (a) 驱动自己的"要打开"（F1 期间到达的提交）：先做，系统请求随后按此时的状态判定（要 F1 时因此看到刚到达
       的作业，按"忙"被拒） */
    if (InterlockedCompareExchange(&Dev->Vid.RtpmWantUp[K], 0, 0) != 0) {
      Act = vidRtpmDecide(Dev, K, RKG_VID_RTPM_F0, &Tdr, &QueueEmpty, &Inflight, &ResetPending, &BlockedWait);
      switch (Act) {
      case RKG_VID_RTPM_ACT_UP:
        (VOID)RkgVidRtpmNodeUp(Dev, K);
        InterlockedExchange(&Dev->Vid.RtpmWantUp[K], 0);
        break;
      case RKG_VID_RTPM_ACT_NONE:
        InterlockedExchange(&Dev->Vid.RtpmWantUp[K], 0);     // 已经在 F0
        break;
      case RKG_VID_RTPM_ACT_SKIP_STOPPING:
      case RKG_VID_RTPM_ACT_DEFER_TDR:
        break;                                               // 留着请求，停止一侧或 RestartFromTimeout 之后再做
      default:
        /* 要 F0 的请求不会得到"忙"与"复位待处理"（那一支只在目标为 F1 时出现）：真出现时按拒绝记一次，不启动 */
        Cur = vidRtpmCountRefused(Dev, C);
        vidRtpmLogRefuse(Dev, K, (Act == RKG_VID_RTPM_ACT_REFUSE_TDR) ? RKG_VID_RTPM_WHY_TDR :
                                 (Act == RKG_VID_RTPM_ACT_REFUSE_RESET) ? RKG_VID_RTPM_WHY_RESET :
                                 RKG_VID_RTPM_WHY_BUSY,
                         RKG_VID_RTPM_F0, Cur, QueueEmpty, Inflight, ResetPending, BlockedWait, Tdr);
        InterlockedExchange(&Dev->Vid.RtpmWantUp[K], 0);
        break;
      }
      vidRtpmEndSwitch(Dev);
    }

    /* (c) 驱动自管的"要关闭"（空闲计时器的 DPC 在开关为 0 或 2 时置）：按 Want = F1 判定。忙、复位待处理与整卡复位都拒绝，
       不重新布置——那说明刚有作业到达，作业完成之后自然有下一次空闲边沿（设计判断第 2 条） */
    if (R->Mode != RKG_VID_RTPM_MODE_WDDM && InterlockedCompareExchange(&Dev->Vid.RtpmWantDown[K], 0, 0) != 0) {
      Act = vidRtpmDecide(Dev, K, RKG_VID_RTPM_F1, &Tdr, &QueueEmpty, &Inflight, &ResetPending, &BlockedWait);
      switch (Act) {
      case RKG_VID_RTPM_ACT_DOWN:
        (VOID)RkgVidRtpmNodeDown(Dev, K);                    // 内部的判定仍可回"忙"：这一次不动硬件，也不重新布置
        break;
      case RKG_VID_RTPM_ACT_NONE:
        break;                                               // 已经在 F1
      default:
        {
          uint32_t Why = RKG_VID_RTPM_WHY_BUSY;

          if (Act == RKG_VID_RTPM_ACT_SKIP_STOPPING) {
            Why = RKG_VID_RTPM_WHY_STOPPING;
          } else if (Act == RKG_VID_RTPM_ACT_REFUSE_TDR) {
            Why = RKG_VID_RTPM_WHY_TDR;
          } else if (Act == RKG_VID_RTPM_ACT_REFUSE_RESET) {
            Why = RKG_VID_RTPM_WHY_RESET;
          }
          Cur = vidRtpmCountRefused(Dev, C);
          vidRtpmLogRefuse(Dev, K, Why, RKG_VID_RTPM_F1, Cur, QueueEmpty, Inflight, ResetPending, BlockedWait, Tdr);
        }
        break;
      }
      InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 0);
      vidRtpmEndSwitch(Dev);
    }

    /* (b) 系统的 F 状态请求 */
    if (InterlockedCompareExchange(&Dev->Vid.RtpmSysPending[K], 0, 0) == 0) {
      continue;
    }
    Want = (uint32_t)InterlockedCompareExchange(&Dev->Vid.RtpmSysTarget[K], 0, 0);
    Act = vidRtpmDecide(Dev, K, Want, &Tdr, &QueueEmpty, &Inflight, &ResetPending, &BlockedWait);
    switch (Act) {
    case RKG_VID_RTPM_ACT_DOWN:
      (VOID)RkgVidRtpmNodeDown(Dev, K);                      // 内部的判定仍可回"忙"：这一次照样完成（不动硬件）
      break;
    case RKG_VID_RTPM_ACT_UP:
      (VOID)RkgVidRtpmNodeUp(Dev, K);
      break;
    case RKG_VID_RTPM_ACT_NONE:
      break;                                                 // 已在目标状态
    case RKG_VID_RTPM_ACT_REFUSE_BUSY:
    case RKG_VID_RTPM_ACT_REFUSE_RESET:
    case RKG_VID_RTPM_ACT_REFUSE_TDR:
      Cur = vidRtpmCountRefused(Dev, C);
      vidRtpmLogRefuse(Dev, K, (Act == RKG_VID_RTPM_ACT_REFUSE_TDR) ? RKG_VID_RTPM_WHY_TDR :
                              (Act == RKG_VID_RTPM_ACT_REFUSE_RESET) ? RKG_VID_RTPM_WHY_RESET :
                              RKG_VID_RTPM_WHY_BUSY,
                       Want, Cur, QueueEmpty, Inflight, ResetPending, BlockedWait, Tdr);
      break;
    case RKG_VID_RTPM_ACT_DEFER_TDR:
      break;                                                 // 留着请求，RestartFromTimeout 末尾再排
    default:
      break;                                                 // SKIP_STOPPING：停止一侧补调
    }
    vidRtpmEndSwitch(Dev);
    if (RkgRtpmSysCompletes((Act == RKG_VID_RTPM_ACT_DEFER_TDR) ? 1u : 0u,
                            (Act == RKG_VID_RTPM_ACT_SKIP_STOPPING) ? 1u : 0u) != 0u) {
      KIRQL Irql;

      /* 先清 Pending、后调回调（回调由调用者在放掉 CtlLock 之后做）：系统可能在回调返回后立刻下发同一个组件的
         下一次切换，届时这个标记必须是 0 */
      KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
      InterlockedExchange(&Dev->Vid.RtpmSysPending[K], 0);
      KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
      Done[(*DoneN)++] = K;
    }
  }
}

// 工作项（PASSIVE）：第一句在 RtpmLock 内核对"停止中"，为真就直接走到退出（不碰硬件，也不取 CtlLock——下电一侧持着
//   CtlLock 在等"已排队"归零，这里再去取它就是死等）。之后取 CtlLock 并重查"停止中"，逐组件处理；放掉 CtlLock 之后
//   才调完成回调，最后在锁下清"已排队"（收尾时若又排进来了请求就再排一次）。写法照 vdec.c 的 vidRstWorkRoutine
static VOID
vidRtpmWorkRoutine (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  KIRQL       Irql;
  BOOLEAN     Stopping;
  BOOLEAN     Queue = FALSE;
  ULONG       Done[RKG_VID_RTPM_COMP_MAX];
  ULONG       DoneN = 0ul;
  ULONG       I;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  Stopping = (Dev->Vid.RtpmStopping != 0) ? TRUE : FALSE;
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  if (Stopping == FALSE) {
    RkgLockAcquire(&Dev->CtlLock);
    if (InterlockedCompareExchange(&Dev->Vid.RtpmStopping, 0, 0) == 0) {
      vidRtpmRun(Dev, Done, &DoneN);
    }
    RkgLockRelease(&Dev->CtlLock);
  }
  for (I = 0ul; I < DoneN; I++) {
    vidRtpmComplete(Dev, Done[I]);                 // 不持任何驱动锁
  }
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  InterlockedExchange(&Dev->Vid.RtpmQueued, 0);
  if (Dev->Vid.RtpmStopping != 0) {
    InterlockedExchange(&Dev->Vid.RtpmRequeue, 0);
  } else if (Dev->Vid.RtpmWork != NULL && InterlockedCompareExchange(&Dev->Vid.RtpmRequeue, 0, 0) != 0) {
    InterlockedExchange(&Dev->Vid.RtpmRequeue, 0);
    InterlockedExchange(&Dev->Vid.RtpmQueued, 1);
    Queue = TRUE;
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  if (Queue != FALSE) {
    IoQueueWorkItemEx(Dev->Vid.RtpmWork, vidRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
}

// =====================================================================================================================
// 两个运行时电源 DDI（无条件登记；能力位为假时系统不会调用它们）。不高于 DISPATCH：只在自旋锁下记请求、排工作项，
//   不碰硬件、不取 CtlLock。完成回调在放掉自旋锁之后调（同步完成的那一支也一样）。见 d3dkmddi 的
//   nc-d3dkmddi-dxgkddisetpowercomponentfstate.md 与 nc-d3dkmddi-dxgkcb_completefstatetransition.md
// =====================================================================================================================

// 系统要某个组件进某个 F 状态：入参越界返回 STATUS_INVALID_PARAMETER（不调完成回调）；组件 0 的 F0 收下、不动作；
//   视频组件在自旋锁下记目标与"未完成"，排一次工作项，返回 STATUS_SUCCESS，完成回调由工作项在放掉全部锁之后调。
//   工作项没有分配（分配失败）或设备正在停止时不动硬件，在 DDI 里同步调一次完成回调并写一行 W
NTSTATUS
RkgDxgkSetPowerComponentFState (IN_CONST_HANDLE DriverContext, UINT ComponentIndex, UINT FState)
{
  PGPU_DEVICE   Dev = (PGPU_DEVICE)DriverContext;
  RKG_VID_RTPM *R;
  ULONG         K = (ULONG)ComponentIndex;
  uint32_t      StateCount;
  uint32_t      Plan;
  BOOLEAN       Accepted = FALSE;
  BOOLEAN       Queue = FALSE;
  KIRQL         Irql;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_SETPOWERCOMPONENTFSTATE);
  R = &Dev->Vid.Rtpm;
  // 组件 0 在 GpuRtpm = 1 时报两个 F 状态，请求交整个 GPU 的运行时电源（gpu_rtpm.c）：组件表里它的 StateCount 仍是 1，
  //   因此在 RkgFStateRequestPlan 之前分派，不进视频的工作项。模式 0 与 2 回 PASS，照旧走下面的判定
  if (K == 0ul && R->Reported != 0u) {
    Plan = RkgGpuRtpmRequestPlan(Dev->GpuRtpm.Mode, (uint32_t)FState);
    if (Plan == RKG_GPU_RTPM_REQ_BAD_F) {
      if (InterlockedIncrement(&Dev->GpuRtpm.DdiBadF) == 1) {
        GpuLog('W', "gpu rtpm: SetPowerComponentFState: component 0: F state %u is not below the state count %u "
               "(GpuRtpm mode %u) -> STATUS_INVALID_PARAMETER (the same reason is only written once)", (ULONG)FState,
               RKG_GPU_RTPM_STATE_COUNT, Dev->GpuRtpm.Mode);
      }
      return STATUS_INVALID_PARAMETER;
    }
    if (Plan == RKG_GPU_RTPM_REQ_OK) {
      RkgGpuRtpmSysRequest(Dev, (ULONG)FState);
      return STATUS_SUCCESS;
    }
  }
  StateCount = (K < (ULONG)RKG_VID_RTPM_COMP_MAX) ? R->Comp[K].StateCount : 0u;
  Plan = RkgFStateRequestPlan(R->Reported, K, StateCount, (uint32_t)FState);
  if (Plan == RKG_FSTATE_REQ_BAD_COMP) {
    if (InterlockedIncrement(&Dev->Vid.RtpmDdiBadComp) == 1) {
      GpuLog('W', "video: rtpm: SetPowerComponentFState: component %u is not below the reported component count %u "
             "(F state %u) -> STATUS_INVALID_PARAMETER (the same reason is only written once)",
             (ULONG)ComponentIndex, R->Reported, (ULONG)FState);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Plan == RKG_FSTATE_REQ_BAD_F) {
    if (InterlockedIncrement(&Dev->Vid.RtpmDdiBadF) == 1) {
      GpuLog('W', "video: rtpm: SetPowerComponentFState: component %u: F state %u is not below the state count %u "
             "-> STATUS_INVALID_PARAMETER (the same reason is only written once)",
             (ULONG)ComponentIndex, (ULONG)FState, StateCount);
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (Plan == RKG_FSTATE_REQ_NOACT) {
    return STATUS_SUCCESS;                         // 组件 0 只有 F0：收下、不动作、不调完成回调
  }
  // 显示控制器的组件：组件序与状态号已经按组件表核对过，交显示一侧执行。显示一侧自己记目标状态并调完成回调，
  //   这里不记 SysPending、不排视频的工作项（显示组件的切换不经视频单元的链）。
  if (Dev->Vid.RtpmDispComp != (ULONG)RKG_RTPM_INDEX_NONE && K == Dev->Vid.RtpmDispComp) {
    RkgDispPwrFState(Dev, (ULONG)FState);
    return STATUS_SUCCESS;
  }
  vidRtpmLockEnsure(Dev);
  KeAcquireSpinLock(&Dev->Vid.RtpmLock, &Irql);
  if (Dev->Vid.RtpmStopping == 0 && Dev->Vid.RtpmWork != NULL) {
    InterlockedExchange(&Dev->Vid.RtpmSysTarget[K], (LONG)FState);
    InterlockedExchange(&Dev->Vid.RtpmSysPending[K], 1);
    if (Dev->Vid.RtpmQueued == 0) {
      InterlockedExchange(&Dev->Vid.RtpmQueued, 1);
      Queue = TRUE;
    } else {
      InterlockedExchange(&Dev->Vid.RtpmRequeue, 1);   // 正在执行的那一次收尾时再排
    }
    Accepted = TRUE;
  }
  KeReleaseSpinLock(&Dev->Vid.RtpmLock, Irql);
  if (Queue != FALSE) {
    IoQueueWorkItemEx(Dev->Vid.RtpmWork, vidRtpmWorkRoutine, DelayedWorkQueue, Dev);
  }
  if (Accepted == FALSE) {
    if (InterlockedIncrement(&Dev->Vid.RtpmDdiSync) == 1) {
      GpuLog('W', "video: rtpm: SetPowerComponentFState: component %u F%u: no work item (allocation failed or still "
             "being set up) or the device is stopping: the transition completes synchronously without touching the "
             "hardware (the same reason is only written once)", (ULONG)ComponentIndex, (ULONG)FState);
    }
    vidRtpmComplete(Dev, K);                       // 不持任何驱动锁
  }
  return STATUS_SUCCESS;
}

// PEP 与 dxgkrnl 的控制请求：三个电源管理 GUID 各记一个状态（1 准备启动、2 已启动、3 已停止，拷进诊断出参），
//   返回成功并把 BytesReturned 写 0；其余 GUID 返回 STATUS_NOT_SUPPORTED，写一行 W 带 GUID 原文与两段缓冲长度（同一
//   GUID 只写第一次）；空指针返回 STATUS_INVALID_PARAMETER。不高于 DISPATCH：只在自旋锁下比较与拷贝 GUID
NTSTATUS
RkgDxgkPowerRuntimeControlRequest (IN_CONST_HANDLE DriverContext, IN LPCGUID PowerControlCode, IN OPTIONAL PVOID InBuffer,
                                   IN SIZE_T InBufferSize, OUT OPTIONAL PVOID OutBuffer, IN SIZE_T OutBufferSize,
                                   OUT OPTIONAL PSIZE_T BytesReturned)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)DriverContext;
  uint32_t    State;
  CHAR        Text[40];
  LONG        Nth;

  UNREFERENCED_PARAMETER(InBuffer);
  UNREFERENCED_PARAMETER(OutBuffer);
  if (Dev == NULL) {
    return STATUS_NOT_SUPPORTED;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_POWERRUNTIMECONTROLREQUEST);
  InterlockedIncrement(&Dev->Vid.RtpmCtlCount);
  if (PowerControlCode == NULL) {
    if (InterlockedIncrement(&Dev->Vid.RtpmCtlInvalid) == 1) {
      GpuLog('W', "video: rtpm: PowerRuntimeControlRequest: the power control code is NULL -> STATUS_INVALID_PARAMETER "
             "(the same reason is only written once)");
    }
    return STATUS_INVALID_PARAMETER;
  }
  State = RkgRtpmCtlState((const uint8_t *)PowerControlCode);
  if (State != RKG_RTPM_CTL_NONE) {
    InterlockedExchange(&Dev->Vid.RtpmPmState, (LONG)State);
    if (BytesReturned != NULL) {
      *BytesReturned = 0;
    }
    Nth = InterlockedIncrement(&Dev->Vid.RtpmCtlKnown);
    if (Nth <= 8) {
      vidRtpmGuidText((const uint8_t *)PowerControlCode, Text, sizeof(Text));
      GpuLog('I', "video: rtpm: power management state %u from guid %s (1 prepared, 2 started, 3 stopped)",
             State, Text);
    }
    // 显示控制器组件也听这两个状态：STARTED 之后由点亮路径取活跃引用，STOPPED 之后不再调任何运行时电源回调。
    //   记录与日志已在上面做过，这一步只把状态转给显示一侧（这里只记状态，不动硬件）。
    if (State == RKG_RTPM_CTL_STARTED || State == RKG_RTPM_CTL_STOPPED) {
      RkgDispPwrControl(Dev, State);
    }
    return STATUS_SUCCESS;
  }
  InterlockedIncrement(&Dev->Vid.RtpmCtlUnknown);
  if (vidRtpmCtlNote(Dev, (const uint8_t *)PowerControlCode) != FALSE) {
    vidRtpmGuidText((const uint8_t *)PowerControlCode, Text, sizeof(Text));
    GpuLog('W', "video: rtpm: PowerRuntimeControlRequest: guid %s is not supported (input %llu byte(s), output %llu "
           "byte(s)) -> STATUS_NOT_SUPPORTED (the same GUID is only written once)",
           Text, (unsigned long long)InBufferSize, (unsigned long long)OutBufferSize);
  }
  return STATUS_NOT_SUPPORTED;
}
