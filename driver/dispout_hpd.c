// dispout_hpd.c：热插拔——HPD 轮询线程、去抖与子设备状态通知（搬自 archive/display/hpd.c）。
// 文档：DSP-MON-HPD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 做法（去抖规则在 dispout_hpd.h）：
//   * 一个 PASSIVE 系统线程每 RKG_DISP_HPD_POLL_MS 读一次 SYS_GRF+0x384 bit24（hdmi1 的 HPD 电平），
//     传入 RkgDispHpdDebStepN（两个方向各 2 个采样）；连续 2 次相同且与稳定态不同才算变化。
//   * 变化时：接上调 RkgDispPort1Connect（只读 EDID、记连接态，不点亮；点亮由系统随后的提交做），拔掉调
//     RkgDispPort1Off（关输出）；然后对 child 1 调 DxgkCbIndicateChildStatus(StatusConnection)。报的连接态取
//     接上/关输出之后的 Tgt[1].Connected。
//   * 拔掉（稳定态 1 → 0）在关输出之后清 Tgt[1] 的 EDID 缓存（EdidValid 与 EdidLen）：换一台显示器
//     或这台重新上电后，模式表与链路上限都要按新的 EDID 算。
//   * 每 RKG_DISP_HPD_WATCH_TICKS 次轮询（1 s）守护一拍第二个口的 SCDC：经 dispout_ddc.c 读显示器
//     的 0x20 配置位、0x21 扰码状态与 0x40 的时钟检测加三条通道锁定，按 RkgDispCalcScdcHealth 判健康，
//     掉配置或没在解扰码时经 RkgDispHdmiQpScdcRestore 重写 0x20。守护不另起线程或定时器，就走这条本来
//     每 250 ms 醒一次的线程。
//   * 点亮/换模式后给显示器留一段锁定宽限期（开关 ScdcGraceMs，缺省 2000 ms）。窗口从扰码
//     状态进入"开"或"开"下字符率变了那一拍起算；窗口内"0x21 还没报解扰"不重写、记 D 行，读写不成只记 W 行，
//     配置位丢失与其它异常照旧。起算与判定由纯函数 RkgDispCalcScdcGraceStart/Active，两个口共用。
//   * 恢复阶梯的第二级：第二个口一段异常里重写 0x20 达 RKG_DISP_SCDC_RELINK_AFTER 次仍不健康时，下一次该重写的那一拍
//     改做链路重建（RkgDispHpdScdcRelink：显示器电源关停与恢复两张表，TMDS 停发期间写好显示器的配置），一段最多
//     RKG_DISP_SCDC_RELINK_MAX 次，之后只重写。判据是纯函数 RkgDispCalcScdcRelink；第一个口不重建。
//   * 同一节拍重读一次测试开关 HdmiTestMask：bit1 让端口 1 的 HPD 读成低（线程的采样、开机播种、
//     上电前提核对与 0xE03 读端口 0 那一位都经纯函数 RkgDispCalcHpdMasked，端口 0 走同一个函数、只是入参
//     是端口 0，任何掩码都改不动它的读数），bit9 每次由 0 变 1 清一次端口 1 显示器的 0x20（模拟显示器重新
//     上电而 HPD 没掉；做不做取守护那一拍的同一份门禁判定，另加"真实 HPD 高"一格）。bit10、bit11 是端口 1 SCDC
//     读写的诊断与对照，由 dispout_ddc.c 读这份缓存。
//     另一个开关 EdidTestPort1 在第二个口读到 EDID 之后顶掉 Tgt[1] 的缓存（RkgDispHpdApplyEdidTest，由
//     dispout_ddc.c 的读收尾调），用来模拟换一台 EDID 不同的显示器。
//   * 同一节拍（每 1 s）重读一次拒绝路径注入开关 FlipRejectOnce（RkgDispFlipRejectOnceRefresh）：翻页路径在任意 IRQL
//     运行、不能在那里读注册表，所以由这条线程把运行中改的值带进上下文，值变了清掉"已命中一次"的记录，下一次翻页
//     按新值，不用重启 GPU 设备。
//   * 开关 Port0Hotplug = 1（缺省）时同一条线程也采 bit16（hdmi0 的 HPD 电平），传入计数去抖
//     RkgDispHpdDebStepN（拔掉要连续 8 个采样、接上 2 个）。翻转之后调 dispout_mode.c 的 RkgDispPort0Hotplug（清缓存、
//     接上时重读 EDID，一个寄存器都不写），再对 child 0 报连接态。开机电平就是 Tgt[0].Connected 的初值。
//     HdmiTestMask 的 bit0 每次由 0 变 1，端口 0 按拔掉读 20 s，到点自己回到真实电平（RkgDispCalcPort0Sample）。
//   * 第二个口的 HPD 脉冲：显示器会自己拉低 HPD 不到 1 s（Pixio 开发板实测 504～800 ms）。规则两档、不看拓扑与点亮
//     状态：去抖后的低电平不超过 2000 ms 回到高，重读 EDID 与缓存逐字节比对，相同写一行 I、不同按一次拔插上报；
//     超过 2000 ms 按拔掉上报（因此晚 2 s 报出）。判据在 dispout_hpd.h 的纯函数（无参考，依据写在那里），记录在
//     RkgDispHpdThread 的 RKG_DISP_HPD_PULSE 里。
//   * 线程起停：RkgDispCalcHpdPorts 给出的口不为空就起（端口 1 在 PortMask 里，或端口 0 要采，或目标 2 在
//     PortMask 里），不管开机时有没有接。RkgDispStart 起、RkgDispDestroy 最先停（先等线程退出，
//     再交还、解映射、放上下文）。
//   * DPA-OUT-TGT-HPD：PortMask 含 bit2 时同一条线程每拍调 RkgDispDpTick（dispout_dptgt.c）：取一次连接器驱动的
//     状态快照，与上一拍比较后处置目标 2 的接上、断开与重连，IRQ_HPD 只记下序号。线程等两个事件：停止事件与连接器
//     的唤醒事件（RkgDispStart 交给 RkgDpConnStart，回调只置它）；连接器有变化时这一拍提前开始，没有事件时照旧
//     每 250 ms 一拍。DP 的 AUX 与读 EDID 在锁外做，可能耗时数百毫秒，排在每一拍的口采样与守护之后。
//
// 并发与生命周期：
//   * 线程不拿 GPU 的 CtlLock。读第二个口的 EDID 经 dispout_mode.c 的 RkgDispPort1EdidRead，它自己持 Disp->Lock
//     读（锁序先 Disp->Lock 后 DdcLock，见 dispout_ddc.c）；线程调它时不持任何锁。
//     对显示器 SCDC 的读写（守护的一拍、测试开关 bit9 的那一笔）都在 Disp->Lock 里经 dispout_ddc.c 的入口做，
//     那一条锁序见下一条。
//   * 守护的锁序：取输入与重写持 Disp->Lock，重写入口内部再拿 DdcLock（持 Disp->Lock
//     时可以拿 DdcLock）；三项读数的读只经由 dispout_ddc.c 的入口拿 Disp->Ddc.DdcLock[1]，那一段不带 Disp->Lock，
//     记进 Disp->Link[1] 的读数与时刻是不加锁的尽力记录（同 DdcScdcFailSeen/Count 的口径，只为日志与诊断）。
//     持 DdcLock 的任何路径都不拿 Disp->Lock。
//   * HpdVa 只归线程访问；HpdDeb 与 HpdDeb0 只归线程访问（起线程之前播种完）；HpdPorts 由 Start 在建线程之前写、
//     Stop 在线程退出之后清，别处只读；HpdNotifies 与 Tgt[].Connected 是
//     单个对齐的量，Interlocked 或普通读写都够。守护那一段的连续次数与去重位在 RkgDispHpdThread 的栈上，
//     也只有线程访问，不进 RKG_DISP、不加锁。测试开关的几格进 RKG_DISP：HdmiTestMask 与三个失败/边沿格都用
//     Interlocked 改读（写它的是热插拔线程每秒那一次，读它的是本文件的采样、开机播种与 dispout_mode.c 的
//     上电前提核对）；EdidTestRejectWritten 与 EdidTestRejects 是不加锁的尽力计数（口径同
//     DdcScdcFailSeen/Count，只给日志读，不参与判定）。
//   * 轮询周期是 KeWaitForSingleObject 的相对超时，不是内核定时器对象：线程栈上没有 KTIMER，退出时没有
//     要 KeCancelTimer 的东西。若在栈上放 KTIMER 而退出时不取消，栈回收后会触发 0xA 蓝屏。
//
// 只读纪律：本文件自己只对硬件做 READ_REGISTER_ULONG 读 SYS_GRF+0x384（不直接写任何寄存器，映射也带
// PAGE_READONLY）。守护那一步与测试开关 bit9 清显示器的 SCDC 都只经 dispout_ddc.c 的入口（I2CM 那几个偏移、
// 时钟守卫与白名单都在那边；bit9 那一笔不写源端的 SCRAMB_CONFIG0），本文件不映射也不读写 HDMI 控制器与 PHY 的
// 窗口。第一个口的 EDID 缓存由 dispout_mode.c 的 RkgDispPort0Hotplug 清与重读（读经 dispout_ddc.c），hdmi0 的寄存器
// 不归本文件动；EdidTestPort1 只替换 Tgt[1]。
//
// 0xE03 的连接态：查询时合成 ConnectedMask。每次查询读一次同一寄存器的 bit16；线程在采端口 0 时端口 0 那一位
// 取 Tgt[0].Connected（与子设备 0 同口径），否则取这一次读到的 bit16。端口 1 取线程维护的 Tgt[1].Connected，
// 目标 2（Type-C 的 DP 输出）取 dispout_dptgt.c 维护的 Tgt[2].Connected。
// HpdForceMask 每次查询重读，只改 0xE03 的报数，不动子设备与 Tgt[].Connected。
#include "dispout.h"
#include "dispout_audio.h"   // 拔插之后（清 EDID 之后）把两个口的连接状态发给音频驱动
#include "dispout_hdmiqp.h"  // 守护要的 SCDC 寄存器号、扰码状态三档与健康判定码（纯函数段，不含内核头）

// ZwWaitForSingleObject 只在 ntifs.h 里声明（ntddk.h / wdm.h 没有），ntoskrnl 导出。照 archive/display/frame.c:47-49
// 的同款声明，避免为一个原型引入 ntifs.h 重编译所有单元。
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(_In_ HANDLE Handle, _In_ BOOLEAN Alertable, _In_opt_ PLARGE_INTEGER Timeout);

// ---- 连接变化模型：上报汇口（docs/display/monitors/connector-change/design.md 的"上报汇口"） ----------------------
// 接口挂着时 RkgDispHpdIndicate 走这里：由 Child 与 Reported 组一条显示器状态，判"通知已开"与"与上次相同"，
// 在 CchgLock 下入队，放锁后调 DxgkCbIndicateConnectorChange。锁内不调回调、不取别的锁、不写日志。
//
// 来源（日志里的 from <来源>）：汇口的签名不变、五个调用方一行不改，所以来源按调用方给的上下文认：
//   * 本文件自己的三处上报（热插拔线程的翻转、第一个口上电失败的延迟上报、第二个口换模式全部失败之后的待报断开）
//     在调用之前写下提示，汇口取走并清掉；
//   * 子设备电源请求那一路（dispout_child.c）在 PowerDdiInFlight 非 0 的 DDI 调用栈里报，按它认；
//   * 目标 2 的两处（热插拔线程与提交路径）都按子设备号认；
//   * 其余是热插拔线程。链路配置类只在设置时序的输出里，不入队，所以没有 "set timings" 这一种。
// 提示是单个对齐的指针，读写都不加锁：它是日志用的说明，两个线程同时到达时最坏让某一行的来源写错，不影响上报。
static PCSTR RkgDispCchgSourceHint;

static PCSTR
RkgDispHpdCchgSource (PRKG_DISP Disp, ULONG Child, ULONG Reported)
{
  PCSTR Hint = RkgDispCchgSourceHint;

  UNREFERENCED_PARAMETER(Reported);
  RkgDispCchgSourceHint = NULL;
  if (Hint != NULL) {
    return Hint;
  }
  if (Child == RKG_DISP_TGT_DP) {
    return "dp target";
  }
  if (InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) != 0) {
    return "child power";
  }
  return "hotplug";
}

// 入队被拒的行：写出对象、字段与取值，同一原因只写第一次，之后只加计数（口径同 HdmiTestMask 一类）。
static VOID
RkgDispHpdCchgReject (PRKG_DISP Disp, uint32_t Result, ULONG Target, uint32_t Status, PCSTR What)
{
  LONG Bit = (Result < RKG_DISP_CCHG_REJ_KINDS) ? (LONG)(1u << Result) : (LONG)(1u << 31);
  LONG Count;

  Count = (Result < RKG_DISP_CCHG_REJ_KINDS) ? InterlockedIncrement(&Disp->ConnChg.CchgRejectCount[Result])
                                             : InterlockedIncrement(&Disp->ConnChg.CchgRejectCount[0]);
  if ((InterlockedCompareExchange(&Disp->ConnChg.CchgRejectSeen, 0, 0) & Bit) != 0) {
    return;
  }
  (VOID)InterlockedOr(&Disp->ConnChg.CchgRejectSeen, Bit);
  GpuLog('W', RKG_DISP_LOG_CCHG " reject: %s: connection change target %lu status %s(%lu) is not queued (targets are 0 "
         "to %u, statuses are 0x8 to 0xA and 0xC to 0xE; %ld of this kind so far)", What, Target,
         RkgDispCalcCchgStatusName(Status), (ULONG)Status, (ULONG)(RKG_DISP_TGT_COUNT - 1u), Count);
}

// 一条入队之后的 I 行（放锁之后写）。
static VOID
RkgDispHpdCchgLogQueued (ULONG Target, uint32_t Status, uint64_t Id, ULONG Pending, PCSTR Source)
{
  GpuLog('I', RKG_DISP_LOG_CCHG " queued id %llu target %lu status %s(%lu) from %s; %lu pending", (ULONGLONG)Id, Target,
         RkgDispCalcCchgStatusName(Status), (ULONG)Status, Source, Pending);
}

// 入队之后通知系统"队列里有新条目"。回调只置位并排一个系统工作项，自身不查询、不调驱动，所以不持任何驱动锁时调
// 都可以（docs/external/dxgkrnl/connection-change.md 的"通知回调"）。失败写 W 并返回 FALSE，计数进 HpdNotifies。
// What 是这一批的来源说明（"child <n>" 或 "enable hpd"），只用于失败行。
static BOOLEAN
RkgDispHpdCchgNotify (PGPU_DEVICE Dev, PRKG_DISP Disp, PCSTR What)
{
  NTSTATUS Status;

  (VOID)InterlockedIncrement(&Disp->Hpd.HpdNotifies);
  Status = Dev->Iface.DxgkCbIndicateConnectorChange(Dev->DxgkDeviceHandle);
  if (!NT_SUCCESS(Status)) {
    (VOID)InterlockedIncrement(&Disp->ConnChg.CchgIndicateFails);
    GpuLog('W', RKG_DISP_LOG_CCHG " DxgkCbIndicateConnectorChange(%s) failed 0x%08x after a change was queued "
           "(%ld failure(s)): the change stays in the queue for the next query", What, (ULONG)Status,
           InterlockedCompareExchange(&Disp->ConnChg.CchgIndicateFails, 0, 0));
    return FALSE;
  }
  return TRUE;
}

// 接口挂着时的上报：组显示器状态、判"通知已开"与"与上次相同"、入队、放锁后通知系统。PASSIVE，调用方不持
// Disp->Lock（子设备电源那一路持 PowerReqLock，系统的回调仅置位，不等待、不回调驱动）。
static BOOLEAN
RkgDispHpdIndicateCchg (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Child, ULONG Reported)
{
  KIRQL    OldIrql;
  uint32_t Status;
  uint32_t LinkType;
  uint32_t Action;
  uint32_t LastStatus = 0u;
  uint32_t Reject = RKG_DISP_CCHG_OK;
  uint64_t LastId = 0u;
  uint64_t Id = 0u;
  ULONG    Pending = 0u;
  ULONG    Mask;
  PCSTR    Source;

  Source = RkgDispHpdCchgSource(Disp, Child, Reported);
  if (Dev->Iface.DxgkCbIndicateConnectorChange == NULL || Dev->DxgkDeviceHandle == NULL) {
    if (InterlockedExchange(&Disp->ConnChg.CchgNoCbSeen, 1) == 0) {
      GpuLog('E', RKG_DISP_LOG_CCHG " cannot report child %lu connected %lu from %s: DxgkCbIndicateConnectorChange %s, "
             "device handle %s (the two connection change slots are hooked): the report is dropped", Child, Reported,
             Source, (Dev->Iface.DxgkCbIndicateConnectorChange == NULL) ? "is NULL" : "is set",
             (Dev->DxgkDeviceHandle == NULL) ? "is NULL" : "is set");
    }
    return FALSE;
  }
  Status = RkgDispCalcCchgMonStatus(Reported);
  LinkType = RkgDispCalcCchgLinkType(Child);
  KeAcquireSpinLock(&Disp->ConnChg.CchgLock, &OldIrql);
  (VOID)RkgDispCalcCchgLast(&Disp->ConnChg.Cchg, Child, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId);
  Action = RkgDispCalcCchgIndicate(1u, (Disp->ConnChg.CchgHpdOn != 0) ? 1u : 0u, (LastId != 0u) ? 1u : 0u, LastStatus, Status);
  if (Action == RKG_DISP_CCHG_ACT_PENDING) {
    // 通知关着：不发新通知，只记下有待报与这一条的状态；下一次 ENABLEHPD 按待报状态补报（DSP-MON-HPD 的停机与启用规则）。
    if (Child < RKG_DISP_TGT_COUNT) {
      Disp->ConnChg.CchgPendingMask |= (LONG)(1u << Child);
      Disp->ConnChg.CchgPendingStatus[Child] = Status;
    }
  } else if (Action == RKG_DISP_CCHG_ACT_QUEUE && Disp->ConnChg.CchgStopped == 0) {
    Reject = RkgDispCalcCchgPush(&Disp->ConnChg.Cchg, Child, Status, LinkType, &Id);
    if (Reject == RKG_DISP_CCHG_OK) {
      Disp->ConnChg.CchgEmptyLogged = 0;                 // 新的一条：下一次空查询重新写一行 D
    }
  }
  Mask = (ULONG)Disp->ConnChg.CchgPendingMask;
  Pending = Disp->ConnChg.Cchg.Count;
  KeReleaseSpinLock(&Disp->ConnChg.CchgLock, OldIrql);

  if (Action == RKG_DISP_CCHG_ACT_SAME) {
    GpuLog('D', RKG_DISP_LOG_CCHG " child %lu connected %lu is the same as the last queued display state (%s(%lu), "
           "id %llu): not queued", Child, Reported, RkgDispCalcCchgStatusName(LastStatus), (ULONG)LastStatus,
           (ULONGLONG)LastId);
    return TRUE;
  }
  if (Action == RKG_DISP_CCHG_ACT_PENDING) {
    GpuLog('I', RKG_DISP_LOG_CCHG " child %lu connected %lu from %s while the notifications are off: kept as pending "
           "(mask 0x%lx), reported at the next ENABLEHPD", Child, Reported, Source, Mask);
    return TRUE;
  }
  if (Action != RKG_DISP_CCHG_ACT_QUEUE || Disp->ConnChg.CchgStopped != 0) {
    return FALSE;                                // 已停止：不再入队，条目随适配器丢弃
  }
  if (Reject != RKG_DISP_CCHG_OK) {
    RkgDispHpdCchgReject(Disp, Reject, Child, Status, "the report hub");
    return FALSE;
  }
  RkgDispHpdCchgLogQueued(Child, Status, Id, Pending, Source);
  {
    CHAR What[24];

    (VOID)RtlStringCbPrintfA(What, sizeof(What), "child %lu", Child);
    return RkgDispHpdCchgNotify(Dev, Disp, What);
  }
}

// 向系统报一个子设备的连接态（UID 与端口同号）。返回 TRUE = 回调成功；回调或设备句柄不可用写 E、回调失败写 W，
// 都带子设备号与要报的连接态。HpdNotifies 计调用回调的次数（含失败的那次）。热插拔线程与子设备电源请求
// （dispout_child.c）共用这一份。PASSIVE，不持锁。
// 连接变化接口挂着时改走队列（RkgDispHpdIndicateCchg）：签名与全部调用方不变，两条上报路径由开关保证只有一条活跃。
_Use_decl_annotations_
BOOLEAN
RkgDispHpdIndicate (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Child, ULONG Reported)
{
  DXGK_CHILD_STATUS ChildStatus;
  NTSTATUS           Status;

  if (Dev == NULL || Disp == NULL) {
    return FALSE;
  }
  if (Disp->ConnChg.CchgHooked != 0u) {
    return RkgDispHpdIndicateCchg(Dev, Disp, Child, Reported);
  }
  RkgDispCchgSourceHint = NULL;                   // 接口没挂：来源提示没有读者，清掉免得留给下一次
  if (Dev->Iface.DxgkCbIndicateChildStatus == NULL || Dev->DxgkDeviceHandle == NULL) {
    GpuLog('E', RKG_DISP_LOG_HPD " cannot report child %lu connected %lu: DxgkCbIndicateChildStatus %s, device handle %s",
           Child, Reported, (Dev->Iface.DxgkCbIndicateChildStatus == NULL) ? "is NULL" : "is set",
           (Dev->DxgkDeviceHandle == NULL) ? "is NULL" : "is set");
    return FALSE;
  }
  (VOID)InterlockedIncrement(&Disp->Hpd.HpdNotifies);
  RtlZeroMemory(&ChildStatus, sizeof(ChildStatus));
  ChildStatus.Type = StatusConnection;
  ChildStatus.ChildUid = (UCHAR)Child;
  ChildStatus.HotPlug.Connected = (Reported != 0) ? TRUE : FALSE;
  Status = Dev->Iface.DxgkCbIndicateChildStatus(Dev->DxgkDeviceHandle, &ChildStatus);
  if (!NT_SUCCESS(Status)) {
    GpuLog('W', RKG_DISP_LOG_HPD " DxgkCbIndicateChildStatus(child %lu, connected %lu) failed 0x%08x", Child, Reported,
           (ULONG)Status);
    return FALSE;
  }
  return TRUE;
}

// ---- 连接变化模型：两个 DDI（PASSIVE；docs/display/monitors/connector-change/reference.md） -------------------------

// DxgkDdiQueryConnectionChange：把编号最小的待取条目交给系统，队列空时返回 STATUS_ALREADY_COMPLETE（系统唯一的正常
// 停止码：返回 STATUS_SUCCESS 而不填变化会让它把清零后的缓冲当成一条状态 0 的变化）。系统不校验编号，队列是唯一的
// 真相；同一次通知之后的连续空查询只写一行 D，避免重复行占满日志。PASSIVE。
NTSTATUS APIENTRY
RkgDispQueryConnectionChange (PVOID MiniportDeviceContext, IN_PDXGKARG_QUERYCONNECTIONCHANGE pQueryConnectionChange)
{
  PGPU_DEVICE         Dev = (PGPU_DEVICE)MiniportDeviceContext;
  PRKG_DISP           Disp;
  RKG_DISP_CCHG_ENTRY Entry;
  KIRQL               OldIrql;
  ULONG               Left = 0u;
  uint32_t            Got;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    GpuLog('W', RKG_DISP_LOG_CCHG " query: rejected: %s",
           (Dev == NULL) ? "the miniport context is NULL"
                         : "the display context is not created (GpuDisplay 0 or no VOP2 mapping)");
    return STATUS_INVALID_PARAMETER;
  }
  if (pQueryConnectionChange == NULL) {
    GpuLog('W', RKG_DISP_LOG_CCHG " query: rejected: pQueryConnectionChange is NULL");
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&Entry, sizeof(Entry));
  KeAcquireSpinLock(&Disp->ConnChg.CchgLock, &OldIrql);
  Got = RkgDispCalcCchgPop(&Disp->ConnChg.Cchg, &Entry);
  Left = Disp->ConnChg.Cchg.Count;
  KeReleaseSpinLock(&Disp->ConnChg.CchgLock, OldIrql);
  if (Got == 0u) {
    if (InterlockedExchange(&Disp->ConnChg.CchgEmptyLogged, 1) == 0) {
      GpuLog('D', RKG_DISP_LOG_CCHG " query: empty");
    }
    return STATUS_ALREADY_COMPLETE;
  }
  (VOID)InterlockedExchange(&Disp->ConnChg.CchgEmptyLogged, 0);
  RtlZeroMemory(&pQueryConnectionChange->ConnectionChange, sizeof(pQueryConnectionChange->ConnectionChange));
  pQueryConnectionChange->ConnectionChange.ConnectionChangeId = Entry.Id;
  pQueryConnectionChange->ConnectionChange.TargetId = Entry.Target;
  pQueryConnectionChange->ConnectionChange.ConnectionStatus = (DXGK_CONNECTION_STATUS)Entry.Status;
  pQueryConnectionChange->ConnectionChange.Reserved = 0;
  pQueryConnectionChange->ConnectionChange.MonitorConnect.LinkTargetType =
      (D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY)Entry.LinkTargetType;
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_0)
  RtlZeroMemory(&pQueryConnectionChange->Usb4MonitorInfo, sizeof(pQueryConnectionChange->Usb4MonitorInfo));
#endif
  GpuLog('I', RKG_DISP_LOG_CCHG " query: id %llu target %lu status %s(%lu) type %lu; %lu left", (ULONGLONG)Entry.Id,
         (ULONG)Entry.Target, RkgDispCalcCchgStatusName(Entry.Status), (ULONG)Entry.Status,
         (ULONG)Entry.LinkTargetType, Left);
  return STATUS_SUCCESS;
}

// 探测控制被拒的行：写出对象、字段与取值，同一原因只写第一次，之后只加计数（槽位见 dispout_calc.h 的
// RKG_DISP_CCHG_WHY_SLOT）。
static VOID
RkgDispHpdCchgDetectReject (PRKG_DISP Disp, uint32_t Why, ULONG Type, ULONG Target, ULONG NonDestructive, uint32_t HpdOn)
{
  uint32_t Slot = RKG_DISP_CCHG_WHY_SLOT + ((Why < RKG_DISP_CCHG_WHY_COUNT) ? Why : 0u);
  LONG     Bit = (LONG)(1u << (Slot & 30u));
  LONG     Count;

  Count = InterlockedIncrement(&Disp->ConnChg.CchgRejectCount[Slot]);
  if ((InterlockedCompareExchange(&Disp->ConnChg.CchgRejectSeen, 0, 0) & Bit) != 0) {
    return;
  }
  (VOID)InterlockedOr(&Disp->ConnChg.CchgRejectSeen, Bit);
  GpuLog('W', RKG_DISP_LOG_CCHG " detect control: reject: %s: type %s(%lu), target %lu, non-destructive %lu, the "
         "reported targets 0x%lx, notifications %s (%ld of this kind so far)", RkgDispCalcCchgDetectWhyName(Why),
         RkgDispCalcCchgDetectTypeName(Type), Type, Target, NonDestructive, Disp->PortMask,
         (HpdOn != 0u) ? "were on" : "were off", Count);
}

// 报过的目标里当前接着的那些（位号 = 目标号），与 DxgkDdiQueryChildStatus 同一口径的三个来源：第一个口取
// RkgDispPort0Connected，目标 1 与目标 2 取 Tgt[].Connected。锁外读。ENABLEHPD 的补报与轮询那一拍的核对共用。PASSIVE。
static uint32_t
RkgDispHpdCchgConnectedMask (PRKG_DISP Disp, uint32_t ReportedMask)
{
  uint32_t Mask = 0u;
  uint32_t i;

  for (i = 0u; i < RKG_DISP_TGT_COUNT; i++) {
    BOOLEAN On;

    if ((ReportedMask & (1u << i)) == 0u) {
      continue;
    }
    if (i == RKG_DISP_PORT0) {
      On = RkgDispPort0Connected(Disp);
    } else {
      On = (InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[i].Connected, 0, 0) != 0) ? TRUE : FALSE;
    }
    if (On != FALSE) {
      Mask |= 1u << i;
    }
  }
  return Mask;
}

// 系统要求轮询之后那一拍的核对行：热插拔线程被 HpdPollEvent 唤醒、三个来源都采完之后写一行 I，写出采样后的连接态、
// 最后给系统的显示器状态与两者不同的目标（判定是纯函数 RkgDispCalcCchgPollDiff）。显示设置里的"检测"经
// D3DKMTPollDisplayChildren 落到 POLLALL，上板判据据此确认这次重新枚举走到了这条线程、驱动与系统看到的连接态一致。
// 不同的目标不在这里补报：去抖未满或通知关着时，变化仍然由上报汇口与下一次 ENABLEHPD 给出。PASSIVE（热插拔线程）。
static VOID
RkgDispHpdCchgPollNote (PRKG_DISP Disp)
{
  KIRQL    OldIrql;
  uint32_t Reported = (uint32_t)(Disp->PortMask & RKG_DISP_TGT_MASK_ALL);
  uint32_t Connected = RkgDispHpdCchgConnectedMask(Disp, Reported);
  uint32_t GivenOn = 0u;
  uint32_t Differ;
  ULONG    Count = 0u;
  uint32_t i;

  KeAcquireSpinLock(&Disp->ConnChg.CchgLock, &OldIrql);
  Differ = RkgDispCalcCchgPollDiff(&Disp->ConnChg.Cchg, Reported, Connected, &GivenOn);
  KeReleaseSpinLock(&Disp->ConnChg.CchgLock, OldIrql);
  for (i = 0u; i < RKG_DISP_TGT_COUNT; i++) {
    if ((Differ & (1u << i)) != 0u) {
      Count++;
    }
  }
  GpuLog('I', RKG_DISP_LOG_CCHG " poll: sampled on request: connected 0x%lx of reported 0x%lx, given to the system as "
         "connected 0x%lx; %lu target(s) differ (0x%lx)", (ULONG)Connected, (ULONG)Reported, (ULONG)GivenOn, Count,
         (ULONG)Differ);
}

// DxgkDdiDisplayDetectControl：系统用它开关通知与要求轮询。判定次序（类型 → 通知开关 → 目标号）由纯函数
// RkgDispCalcCchgDetect 给出，这里只做判定之后的动作：ENABLEHPD 按当前连接态补报（首次启用时每个报过的目标都报，
// 之后只报变了的；关闭期间记下的待报状态优先于锁外采样值）、DISABLEHPD 只关开关不动队列、轮询置请求并唤醒热插拔
// 线程（不等结果）。PASSIVE，每次调用一行。
NTSTATUS APIENTRY
RkgDispDisplayDetectControl (PVOID MiniportDeviceContext,
                             IN_CONST_PDXGKARG_DISPLAYDETECTCONTROL pDisplayDetectControl)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  PRKG_DISP   Disp;
  KIRQL       OldIrql;
  ULONG       Type;
  ULONG       Target;
  ULONG       NonDestructive;
  uint32_t    HpdOn;
  uint32_t    ReportedMask;
  uint32_t    Action = RKG_DISP_CCHG_DETECT_NONE;
  uint32_t    Walk = 0u;
  uint32_t    Why = RKG_DISP_CCHG_WHY_NONE;
  uint32_t    Connected;
  uint32_t    QTarget[RKG_DISP_TGT_COUNT];
  uint32_t    QStatus[RKG_DISP_TGT_COUNT];
  uint64_t    QId[RKG_DISP_TGT_COUNT];
  uint32_t    Qn = 0u;
  uint32_t    LastStatus = 0u;
  uint64_t    LastId = 0u;
  uint32_t    Have;
  uint32_t    Status = 0u;
  uint32_t    Reject = RKG_DISP_CCHG_OK;
  uint32_t    RejectWhy = RKG_DISP_CCHG_OK;
  uint32_t    Rejected = 0u;
  uint32_t    RejectTarget = 0u;
  uint32_t    RejectStatus = 0u;
  uint32_t    i;
  ULONG       Pending = 0u;
  BOOLEAN     NoThread = FALSE;
  NTSTATUS    Result;
  CHAR        Extra[56];

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    GpuLog('W', RKG_DISP_LOG_CCHG " detect control: rejected: %s",
           (Dev == NULL) ? "the miniport context is NULL"
                         : "the display context is not created (GpuDisplay 0 or no VOP2 mapping)");
    return STATUS_INVALID_PARAMETER;
  }
  if (pDisplayDetectControl == NULL) {
    GpuLog('W', RKG_DISP_LOG_CCHG " detect control: rejected: pDisplayDetectControl is NULL");
    return STATUS_INVALID_PARAMETER;
  }
  Type = (ULONG)pDisplayDetectControl->Type;
  Target = (ULONG)pDisplayDetectControl->TargetId;
  NonDestructive = (ULONG)pDisplayDetectControl->NonDestructiveOnly;
  // 报过的目标就是 QueryChildRelations 报出来的那些，位号等于目标号。
  ReportedMask = (uint32_t)(Disp->PortMask & RKG_DISP_TGT_MASK_ALL);
  HpdOn = (InterlockedCompareExchange(&Disp->ConnChg.CchgHpdOn, 0, 0) != 0) ? 1u : 0u;
  Result = (RkgDispCalcCchgDetect((uint32_t)Type, (uint32_t)Target, HpdOn, ReportedMask, &Action, &Walk, &Why) != 0u)
               ? STATUS_INVALID_PARAMETER
               : STATUS_SUCCESS;
  Extra[0] = '\0';

  switch (Action) {
    case RKG_DISP_CCHG_DETECT_ENABLE:
      // 当前连接态在锁外读，与 QueryChildStatus 同一口径的三个来源；入队、每目标记录与待报位在 CchgLock 下。锁外
      // 采样之后、取到锁之前可能有一次翻转，那一路只置了待报位，所以每个目标的要报状态按待报状态与采样值取。
      Connected = RkgDispHpdCchgConnectedMask(Disp, ReportedMask);
      KeAcquireSpinLock(&Disp->ConnChg.CchgLock, &OldIrql);
      Disp->ConnChg.CchgHpdOn = 1;
      for (i = 0u; i < RKG_DISP_TGT_COUNT; i++) {
        uint32_t PendingSet;

        if ((ReportedMask & (1u << i)) == 0u) {
          continue;
        }
        // 关闭期间记下的状态比锁外采样新：一次翻转可能刚好落在采样与取锁之间，它只置了待报位。按待报位取状态，
        // 处理完把该目标的待报位清掉。
        PendingSet = (((uint32_t)Disp->ConnChg.CchgPendingMask & (1u << i)) != 0u) ? 1u : 0u;
        Status = RkgDispCalcCchgEnablePick(PendingSet, Disp->ConnChg.CchgPendingStatus[i],
                                           RkgDispCalcCchgMonStatus(Connected & (1u << i)));
        Disp->ConnChg.CchgPendingMask &= (LONG)~(1u << i);
        Have = (uint32_t)RkgDispCalcCchgLast(&Disp->ConnChg.Cchg, i, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, &LastId);
        if (Disp->ConnChg.CchgStopped != 0 || RkgDispCalcCchgNeedsQueue(Have, LastStatus, Status) == 0u) {
          continue;
        }
        Reject = RkgDispCalcCchgPush(&Disp->ConnChg.Cchg, i, Status, RkgDispCalcCchgLinkType(i), &QId[Qn]);
        if (Reject == RKG_DISP_CCHG_OK) {
          QTarget[Qn] = i;
          QStatus[Qn] = Status;
          Qn++;
          Disp->ConnChg.CchgEmptyLogged = 0;
        } else {
          if (Rejected == 0u) {
            Rejected = 1u;
            RejectWhy = Reject;
            RejectTarget = i;
            RejectStatus = Status;
          }
        }
      }
      Pending = Disp->ConnChg.Cchg.Count;
      KeReleaseSpinLock(&Disp->ConnChg.CchgLock, OldIrql);
      if (Rejected != 0u) {
        RkgDispHpdCchgReject(Disp, RejectWhy, RejectTarget, RejectStatus, "enable hpd");
      }
      for (i = 0u; i < Qn; i++) {
        RkgDispHpdCchgLogQueued(QTarget[i], QStatus[i], QId[i], Pending, "enable hpd");
      }
      if (Qn != 0u) {
        (VOID)RkgDispHpdCchgNotify(Dev, Disp, "enable hpd");
        (VOID)RtlStringCbPrintfA(Extra, sizeof(Extra), ", %lu change(s) queued", (ULONG)Qn);
      }
      break;
    case RKG_DISP_CCHG_DETECT_DISABLE:
      // 只关开关，队列不动：已经入队的变化照样等下一次查询取走（DISABLEHPD 不撤回在途的通知）。
      KeAcquireSpinLock(&Disp->ConnChg.CchgLock, &OldIrql);
      Disp->ConnChg.CchgHpdOn = 0;
      Pending = Disp->ConnChg.Cchg.Count;
      KeReleaseSpinLock(&Disp->ConnChg.CchgLock, OldIrql);
      GpuLog('I', RKG_DISP_LOG_CCHG " notifications off: later reports are kept as pending until the next ENABLEHPD, "
             "the %lu queued change(s) still wait for a query", Pending);
      break;
    case RKG_DISP_CCHG_DETECT_POLL:
      // 只提交请求，不等结果：置请求并唤醒热插拔线程，它醒来这一拍立刻采样一次（去抖照旧，不等 250 ms）。
      // NonDestructiveOnly 不改变做法：本驱动的采样只读 SYS_GRF 的 HPD 位，不破坏画面。
      (VOID)InterlockedExchange(&Disp->ConnChg.CchgPollReq, 1);
      KeSetEvent(&Disp->ConnChg.HpdPollEvent, IO_NO_INCREMENT, FALSE);
      NoThread = (Disp->Hpd.HpdThread == NULL) ? TRUE : FALSE;
      if (NoThread != FALSE) {
        (VOID)RtlStringCbPrintfA(Extra, sizeof(Extra),
                                 ", no poll thread is running: the request is not sampled");
      }
      break;
    default:
      if (Result != STATUS_SUCCESS) {
        RkgDispHpdCchgDetectReject(Disp, Why, Type, Target, NonDestructive, HpdOn);
      }
      break;
  }

  GpuLog('I', RKG_DISP_LOG_CCHG " detect control: type %s(%lu) target %lu non-destructive %lu -> 0x%08lx%s",
         RkgDispCalcCchgDetectTypeName(Type), Type, Target, NonDestructive, (ULONG)Result, Extra);
  return Result;
}

// 第一个口这一拍按低读是谁造成的：日志写出处（RkgDispHpdChangePort0），恢复挂起的解除只认不是恢复造成的那两种。
#define RKG_DISP_P0LOW_NONE     0u   // 真实电平
#define RKG_DISP_P0LOW_TESTMASK 1u   // HdmiTestMask bit0 的 20 s 模拟拔掉
#define RKG_DISP_P0LOW_RECOVER  2u   // 提交失败之后的恢复

// 恢复挂起的解除之一：这个口真的拔掉了一次。挂起位有变化时写一行 I，写出原因与挂起期间的失败数并把计数清 0。
// 提交失败之后的恢复自己造成的按低不算：那不是系统重新要这个口（RkgDispHpdRecoverPort 的注释）。PASSIVE。
static VOID
RkgDispHpdClearHold (PRKG_DISP Disp, ULONG Port, PCSTR Why)
{
  LONG Bit = (LONG)RKG_DISP_PORT_BIT(Port);
  LONG Count;

  if ((InterlockedCompareExchange(&Disp->Recover.RecoverHold, 0, 0) & Bit) == 0) {
    return;
  }
  (VOID)InterlockedAnd(&Disp->Recover.RecoverHold, ~Bit);
  Count = InterlockedExchange(&Disp->Recover.RecoverHeldFails[Port], 0);
  GpuLog('I', RKG_DISP_LOG_HPD " port %lu: commit-fail recovery hold cleared, reported unplugged (%s) (%ld held "
         "failure(s))", Port, (Why != NULL) ? Why : "the real hpd", Count);
}

// 统一向音频驱动与 dxgkrnl 上报第一个口断开，供热插拔拔掉与上电两次失败收口共用。
// 调用条件：PASSIVE，调用方不持任何锁。
// 返回值：无。
static VOID
RkgDispHpdReportPort0Disconnect (PGPU_DEVICE Dev, PRKG_DISP Disp, uint32_t Source, uint32_t Context, PCSTR Why)
{
  ULONG Reported;
  ULONG Conn;

  // 音频：按已写好的 Tgt[0] 连接态与已清空的 EDID 缓存向音频驱动发送未连接状态，并将音频包记为未打开。
  RkgDispAudioPort0Hotplug(Disp, 0u);
  Reported = RkgDispPort0Connected(Disp) ? 1u : 0u;
  // 上电失败的延迟上报与热插拔的拔掉共用这一个入口：只有前者写下来源提示，后者按缺省算热插拔线程。
  if (Source == RKG_DISP_P0DISC_SRC_POWER_FAIL) {
    RkgDispCchgSourceHint = "port0 power-on failure";
  }
  if (!RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, Reported)) {
    return;
  }
  if (Source == RKG_DISP_P0DISC_SRC_HOTPLUG) {
    GpuLog('I', RKG_DISP_LOG_HPD " child 0 reported %s (port 0 output kept%s; source: %s, context: %s, connected %lu)",
           (Reported != 0u) ? "connected" : "disconnected",
           (Reported != 0u) ? ", the os commit applies the mode" : ", the os moves the desktop to the other displays",
           RkgDispCalcPort0DiscSourceName(Source), RkgDispCalcPort0DiscContextName(Context), Reported);
  } else {
    Conn = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0);
    GpuLog('I', RKG_DISP_LOG_HPD " child 0 reported %s (source: %s, context: %s, connected %lu; port 0 output off, "
           "Port0LeftOff %ld, Tgt[0].Connected %lu, Port0PwrDisc %lu%s%s)",
           (Reported != 0u) ? "connected" : "disconnected",
           RkgDispCalcPort0DiscSourceName(Source), RkgDispCalcPort0DiscContextName(Context), Reported,
           InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0), Conn,
           (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0),
           (Why != NULL) ? "; reason: " : "", (Why != NULL) ? Why : "");
  }
}

// 排空第一个口上电失败留下的待报断开请求：确认已离开设置时序与子设备电源 DDI 调用栈后，在不持锁的上下文中上报。
// 调用条件：PASSIVE，调用方不持任何锁。
// 返回值：无。
static VOID
RkgDispHpdDrainPort0PowerDisc (PGPU_DEVICE Dev, PRKG_DISP Disp, uint32_t Context)
{
  LARGE_INTEGER Slice;
  ULONG         Waits = 0u;
  ULONG         Conn;
  ULONG         PwrDisc;
  PCSTR         Why;

  if (Dev == NULL || Disp == NULL) {
    return;
  }
  if (InterlockedCompareExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0, 0) == 0) {
    return;
  }
  // 等待正在执行的时序提交或子设备电源 DDI 返回；等待挂在 HpdStopEvent 上，停止设备时立即返回、不阻塞拆除路径。
  // 若等待满 500 ms 后 DDI 仍未返回，不清除 Port0PwrDiscPending 直接返回，待 DDI 结束递减 PowerDdiInFlight 后再唤醒排空。
  Slice.QuadPart = -10ll * 10000ll;
  while (InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) != 0 && Waits < 50u) {
    if (KeWaitForSingleObject(&Disp->Hpd.HpdStopEvent, Executive, KernelMode, FALSE, &Slice) == STATUS_WAIT_0) {
      break;
    }
    Waits++;
  }
  if (InterlockedCompareExchange(&Disp->Hpd.HpdStop, 0, 0) != 0) {
    (VOID)InterlockedExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0);
    return;
  }
  if (InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) != 0) {
    return;
  }
  // DDI 已返回，再留 10 ms 让系统侧完成本次 DDI 收尾与锁释放；等待后复核 HpdStop 与 PowerDdiInFlight。
  (VOID)KeWaitForSingleObject(&Disp->Hpd.HpdStopEvent, Executive, KernelMode, FALSE, &Slice);
  {
    KIRQL OldIrql;
    LONG  WasPending;

    KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
    if (InterlockedCompareExchange(&Disp->Hpd.HpdStop, 0, 0) != 0) {
      (VOID)InterlockedExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0);
      KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
      return;
    }
    if (InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) != 0) {
      KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
      return;
    }
    WasPending = InterlockedExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0);
    Why = Disp->Port0Disc.Port0PwrDiscWhy;
    KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
    if (WasPending == 0) {
      return;
    }
  }
  RkgLockAcquire(&Disp->Lock);
  Conn = Disp->Tgt[RKG_DISP_PORT0].Connected;
  PwrDisc = Disp->Port0Disc.Port0PwrDisc;
  RkgLockRelease(&Disp->Lock);
  if (Conn != 0u || PwrDisc == 0u) {
    GpuLog('I', RKG_DISP_LOG_HPD " child 0 deferred power-fail disconnect skipped: Tgt[0].Connected %lu, Port0PwrDisc %lu",
           Conn, PwrDisc);
    return;
  }
  RkgDispHpdReportPort0Disconnect(Dev, Disp, RKG_DISP_P0DISC_SRC_POWER_FAIL, Context, Why);
}

static IO_WORKITEM_ROUTINE_EX RkgDispHpdPort0DiscWorkRoutine;

// 热插拔线程未启动时的延迟断开上报工作项例程。
// 同步不变式：
//   1. 工作项由 RkgDispHpdKickPort0PowerDisc 按次独立分配并通过 IoInitializeWorkItem(RkgDriverObject(), Work)
//      绑定本驱动对象 [参考: ext-src/ms-ddi-wdm-workitem/nf-wdm-ioinitializeworkitem.md:55]；系统在回调完全返回前保持本驱动对象
//      引用，闭合卸载（.text 释放）竞态。
//   2. 系统工作线程在进入本回调前已将 IoWorkItem 移出队列，本例程在入口立即反初始化并释放该专属 IoWorkItem
//      [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/system-worker-threads.md:33-36]，
//      后续即便有新的 Kick 也会分配全新 IO_WORKITEM，绝不复用尚未返回的实例。
//   3. 退出判据、清 Port0DiscWorkActive 与置位 Port0DiscIdleEvent 在同一把叶级自旋锁 Port0DiscLock 内原子完成，
//      放锁后立即返回且不再访问 Disp 或 Dev；RkgDispHpdStop 等到 Port0DiscIdleEvent 后再加放一次 Port0DiscLock
//      作为自旋锁屏障，保证本回调的 KeReleaseSpinLock 已完全退出，彻底消除释放 Disp 的 UAF 竞态。
// 调用条件：PASSIVE（系统工作线程），调用方不持任何锁。
// 返回值：无。
static VOID
RkgDispHpdPort0DiscWorkRoutine (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;
  PRKG_DISP   Disp = Dev->Disp;
  KIRQL       OldIrql;

  UNREFERENCED_PARAMETER(IoObject);
  IoUninitializeWorkItem(IoWorkItem);
  ExFreePoolWithTag(IoWorkItem, RKG_DISP_POOL_TAG);

  for (;;) {
    RkgDispHpdDrainPort0PowerDisc(Dev, Disp, RKG_DISP_P0DISC_CTX_WORK_ITEM);
    KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
    if (InterlockedCompareExchange(&Disp->Hpd.HpdStop, 0, 0) != 0 ||
        InterlockedCompareExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0, 0) == 0 ||
        InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) != 0) {
      Disp->Port0Disc.Port0DiscWorkActive = 0u;
      KeSetEvent(&Disp->Port0Disc.Port0DiscIdleEvent, IO_NO_INCREMENT, FALSE);
      KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
      return;
    }
    KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
  }
}

// 当已离开时序提交与电源 DDI 调用栈且存在待报断开请求时，按 RkgDispCalcPort0DiscDispatch 唤醒热插拔线程或排队工作项。
// 工作项模式下每次排队独立分配 IO_WORKITEM 并以本驱动对象初始化，不复用预分配对象也不绑定 ACPI PDO。
// 调用条件：PASSIVE，调用方不持 Disp->Lock（可持或不持 Disp->Mon.PowerReqLock）。
// 返回值：无。
_Use_decl_annotations_
VOID
RkgDispHpdKickPort0PowerDisc (PGPU_DEVICE Dev, PRKG_DISP Disp)
{
  KIRQL          OldIrql;
  PDRIVER_OBJECT Drv;
  PIO_WORKITEM   Work = NULL;
  ULONG          NoWorkCount = 0u;
  BOOLEAN        LogNoWork = FALSE;
  BOOLEAN        WakeThread = FALSE;
  BOOLEAN        NeedQueue = FALSE;
  BOOLEAN        Stopping = FALSE;
  uint32_t       Act;

  if (Dev == NULL || Disp == NULL) {
    return;
  }
  KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
  Act = RkgDispCalcPort0DiscDispatch(
      (InterlockedCompareExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0, 0) != 0) ? 1u : 0u,
      (InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) != 0) ? 1u : 0u,
      (InterlockedCompareExchange(&Disp->Hpd.HpdStop, 0, 0) != 0) ? 1u : 0u,
      (Disp->Hpd.HpdThread != NULL) ? 1u : 0u);
  if (Act == RKG_DISP_P0DISC_ACT_HPD_THREAD) {
    WakeThread = TRUE;
  } else if (Act == RKG_DISP_P0DISC_ACT_WORK_ITEM && Disp->Port0Disc.Port0DiscWorkActive == 0u) {
    Disp->Port0Disc.Port0DiscWorkActive = 1u;
    KeClearEvent(&Disp->Port0Disc.Port0DiscIdleEvent);
    NeedQueue = TRUE;
  }
  KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);

  if (WakeThread) {
    KeSetEvent(&Disp->Port0Disc.Port0DiscEvent, IO_NO_INCREMENT, FALSE);
    return;
  }
  if (!NeedQueue) {
    return;
  }
  // 此处已持有 Port0DiscWorkActive = 1 且 Port0DiscIdleEvent 未置位：并发 RkgDispHpdStop 必等待空闲事件，
  // 不会提前销毁 Disp。按次动态分配并以本驱动对象初始化 IO_WORKITEM。
  Drv = RkgDriverObject();
  if (Drv != NULL) {
    Work = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_DISP_POOL_TAG);
    if (Work != NULL) {
      IoInitializeWorkItem(Drv, Work);
    }
  }
  if (Work == NULL) {
    KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
    Disp->Port0Disc.Port0DiscWorkActive = 0u;
    KeSetEvent(&Disp->Port0Disc.Port0DiscIdleEvent, IO_NO_INCREMENT, FALSE);
    Disp->Port0Disc.Port0DiscNoWorkCount++;
    NoWorkCount = Disp->Port0Disc.Port0DiscNoWorkCount;
    if (Disp->Port0Disc.Port0DiscNoWorkSeen == 0u) {
      Disp->Port0Disc.Port0DiscNoWorkSeen = 1u;
      LogNoWork = TRUE;
    }
    KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
    if (LogNoWork) {
      GpuLog('W', RKG_DISP_LOG_HPD " cannot queue child 0 power-fail disconnect work item: %s "
             "(driver object %p, bytes %lu, HpdThread is NULL; occurrence %lu, logged once)",
             (Drv == NULL) ? "driver object is NULL" : "IO_WORKITEM allocation failed",
             (PVOID)Drv, (ULONG)IoSizeofWorkItem(), NoWorkCount);
    }
    return;
  }
  // 复核是否已进入停止流程：若已停止则直接本地反初始化并释放、归零活动态并置位空闲事件；
  // 若尚未停止，即使紧随放锁后进入停止流程，Port0DiscIdleEvent 仍会挡住停止路径直到本次工作项回调完成。
  KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
  if (InterlockedCompareExchange(&Disp->Hpd.HpdStop, 0, 0) != 0) {
    Stopping = TRUE;
    Disp->Port0Disc.Port0DiscWorkActive = 0u;
    KeSetEvent(&Disp->Port0Disc.Port0DiscIdleEvent, IO_NO_INCREMENT, FALSE);
  }
  KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
  if (Stopping) {
    IoUninitializeWorkItem(Work);
    ExFreePoolWithTag(Work, RKG_DISP_POOL_TAG);
    return;
  }
  IoQueueWorkItemEx(Work, RkgDispHpdPort0DiscWorkRoutine, DelayedWorkQueue, Dev);
}

// 登记第一个口上电两次失败后的待报断开请求，不在此处同步调用 DxgkCbIndicateChildStatus。
// 调用条件：PASSIVE，调用方不持 Disp->Lock（可持或不持 Disp->Mon.PowerReqLock）。
// 返回值：无。
_Use_decl_annotations_
VOID
RkgDispHpdQueuePort0PowerDisc (PGPU_DEVICE Dev, PRKG_DISP Disp, PCSTR Why)
{
  ULONG Conn;
  KIRQL OldIrql;

  if (Dev == NULL || Disp == NULL) {
    return;
  }
  KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
  if (InterlockedCompareExchange(&Disp->Hpd.HpdStop, 0, 0) == 0) {
    Disp->Port0Disc.Port0PwrDiscWhy = Why;
    (VOID)InterlockedExchange(&Disp->Port0Disc.Port0PwrDiscPending, 1);
  }
  KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
  Conn = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0);
  GpuLog('I', RKG_DISP_LOG_CHILD " child 0 disconnect queued after the power request (Tgt[0].Connected %lu, "
         "Port0LeftOff %ld, Port0PwrDisc %lu%s%s; reported outside the DDI)",
         Conn, InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
         (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0),
         (Why != NULL) ? "; reason: " : "", (Why != NULL) ? Why : "");
  RkgDispHpdKickPort0PowerDisc(Dev, Disp);
}

// 第一个口的稳定态翻转之后：dispout_mode.c 的 RkgDispPort0Hotplug 清缓存、接上时重读 EDID（一个寄存器都不写），
// 拔掉方向复用统一断开上报入口 RkgDispHpdReportPort0Disconnect，接上方向发送音频状态并上报子设备 0 已连接。Low 是
// 这一拍按低读的来源（RKG_DISP_P0LOW_*）：NONE 真实电平，TESTMASK HdmiTestMask bit0，RECOVER 提交失败之后的恢复。PASSIVE。
static VOID
RkgDispHpdChangePort0 (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG SocStatus1, int Connected, uint32_t Low)
{
  PCSTR SimWhy = (Low == RKG_DISP_P0LOW_TESTMASK) ? "HdmiTestMask bit0"
                 : (Low == RKG_DISP_P0LOW_RECOVER) ? "the commit-fail recovery"
                                                   : NULL;
  ULONG   Reported;
  ULONG64 Start100ns = GpuNow100ns();

  GpuLog('I', RKG_DISP_LOG_HPD " hdmi0 status change: soc_status1 0x%08lx -> connected %u (child 0%s%s)", SocStatus1,
         (ULONG)Connected, (SimWhy != NULL) ? ", hpd read as low by " : "", (SimWhy != NULL) ? SimWhy : "");
  // 连接变化通知：给登记了 DISPLAY_CHANGE 用途的 CPU 事件对象置位一次（IDD 据此不等 2 s 轮询）。先于处置：
  // 处置里读 EDID 要几十毫秒，通知不必等它；处置之后的连接态由系统另经子设备状态上报拿到。
  RkgCpuEvPost(Dev, NULL, RKG_CPUEV_KIND_DISPLAY_CHANGE, 0u);
  RkgDispPort0Hotplug(Disp, (ULONG)Connected);
  if (Connected == 0) {
    RkgDispHpdReportPort0Disconnect(Dev, Disp, RKG_DISP_P0DISC_SRC_HOTPLUG, RKG_DISP_P0DISC_CTX_HPD_THREAD, SimWhy);
    // 真拔掉与 HdmiTestMask bit0 的模拟拔掉都视为系统重新需要该口：接上之后系统会再次套用配置，那一次再失败可再次恢复。
    if (Low != RKG_DISP_P0LOW_RECOVER) {
      RkgDispHpdClearHold(Disp, RKG_DISP_PORT0,
                          (Low == RKG_DISP_P0LOW_TESTMASK) ? "HdmiTestMask bit0 put port 0 low" : NULL);
    }
    // 拔线处置完成：第一个口拔掉仍占着面板，两个口与目标 2 都不需要硬件时才真的放引用
    RkgDispPwrRelease(Dev, "hpd unplug");
    return;
  }
  RkgDispAudioPort0Hotplug(Disp, (ULONG)Connected);
  Reported = RkgDispPort0Connected(Disp) ? 1u : 0u;
  // 接上的结论行：EDID 已由 RkgDispPort0Hotplug 读完（或按开关没读），点不点亮等系统随后的提交，所以这一行
  // 停在 apply 一步并写出原因；用时从本次热插拔处置开始算。
  RkgDispPortReadyNote(Disp, RKG_DISP_PORT0, FALSE, Start100ns, RKGPU_DISP_READY_STEP_APPLY,
                       (Reported != 0u) ? "connected, waiting for the os commit" : "no sink connected");
  if (RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, Reported)) {
    GpuLog('I', RKG_DISP_LOG_HPD " child 0 reported %s (port 0 output kept%s)",
           (Reported != 0) ? "connected" : "disconnected",
           (Reported != 0) ? ", the os commit applies the mode" : ", the os moves the desktop to the other displays");
  }
}

// 稳定态翻转后的处置：接上读 EDID 或拔掉关输出 → 读回连接态 → 通知 OS。PASSIVE（线程里调）。
static VOID
RkgDispHpdChange (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG SocStatus1, int Connected)
{
  PCSTR              Why = NULL;
  ULONG              Reported;
  ULONG64            Start100ns = GpuNow100ns();

  // 先记变化本身：SOC_STATUS1 原值 + 去抖后的新状态。之后每一步失败的原因另起一行。
  GpuLog('I', RKG_DISP_LOG_HPD " hdmi1 status change: soc_status1 0x%08lx -> connected %u (child 1)", SocStatus1,
         (ULONG)Connected);
  // 连接变化通知（同 RkgDispHpdChangePort0）：read EDID 与关输出都可能要几十毫秒，先置位一次。
  RkgCpuEvPost(Dev, NULL, RKG_CPUEV_KIND_DISPLAY_CHANGE, 0u);

  if (Connected != 0) {
    // 接上只读 EDID、记连接态，不点亮（口开着关着、显示器电源开着关着同一条路）：系统收到上报后立刻查描述符，
    // 那时缓存里已有 EDID，它按这台显示器保存的排列与模式表提交，提交点亮这个口。读失败时照旧上报，描述符回
    // "没有描述符"。
    if (!RkgDispPort1Connect(Disp, &Why)) {
      // 接上入口自己已按对象、字段、取值写过日志；这里补一行说明热插拔这一侧的结论。
      GpuLog('W', RKG_DISP_LOG_HPD " port 1 connect failed (%s): hpd is high but child 1 is reported disconnected",
             (Why != NULL) ? Why : "unknown step");
    }
    // 接上的结论行：EDID 读成没读成、连接态记成什么都在这一行里；点亮等系统随后的提交（停在 apply 一步）。
    RkgDispPortReadyNote(Disp, RKG_DISP_PORT1, FALSE, Start100ns, RKGPU_DISP_READY_STEP_APPLY,
                         (Why == NULL) ? "connected, waiting for the os commit" : "the edid read failed");
  } else {
    ULONG EdidValid;
    ULONG EdidLen;

    RkgDispPort1Off(Disp, TRUE);
    // 关输出已经解绑 ESMART0、也不再输出，但关输出入口只清连接态；这两个标志留 1 会让插回后的 Commit
    // 与绑定入口都以为"还是旧模式、图层还在"，第二个口整块黑。
    // 拔掉还要清掉 Tgt[1] 的 EDID 缓存：换一台显示器或这台重新上电之后，模式表、链路上限与
    // 显示器声明的 SCDC 都要按新的 EDID 算。清完之后的行为与"开机时没接"一致——连接态 0、目标 1 的模式表
    // 只剩 1080p60 回退（RkgDispPortModeTable 每次都按 Tgt[1].Edid 重建）、子设备描述符查询回"没有描述符"、
    // 链路判定按"没有 EDID"只放行 340 MHz 以下。这里只清 Tgt[1]：第一个口的缓存跟着它自己的 HPD 走
    // （RkgDispHpdChangePort0），第二个口拔掉与它无关。
    RkgLockAcquire(&Disp->Lock);
    EdidValid = Disp->Tgt[RKG_DISP_PORT1].EdidValid;
    EdidLen = Disp->Tgt[RKG_DISP_PORT1].EdidLen;
    Disp->Tgt[RKG_DISP_PORT1].EdidValid = 0;
    Disp->Tgt[RKG_DISP_PORT1].EdidLen = 0;
    Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid = 0;    // 解析结果随缓存一起清
    Disp->Tgt[RKG_DISP_PORT1].EdidModeCount = 0;
    RtlZeroMemory(&Disp->Tgt[RKG_DISP_PORT1].EdidInfo, sizeof(Disp->Tgt[RKG_DISP_PORT1].EdidInfo));
    Disp->Port1.Port1LayerBound = 0;
    Disp->Port1.Port1AppliedValid = 0;
    RkgLockRelease(&Disp->Lock);
    if (EdidValid != 0 || EdidLen != 0) {
      GpuLog('I', RKG_DISP_LOG_HPD " port 1 edid cache cleared (Tgt[1].EdidValid %lu, EdidLen %lu): target 1 now "
             "behaves as if nothing was connected at boot, the mode list falls back to 1080p60", EdidValid, EdidLen);
    }
  }
  // 把处置之后的第二个口状态发给音频驱动（拔掉时 Flags 为 0，端点显示未连接）。接上那条路径的
  // 音频配置入口已按 EDID 记过快照，这里再记一次不会重复发；通知在工作项里发，不在热插拔线程里持锁调用。
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);

  // 报的是接上/关输出之后的实际连接态，与 QueryChildStatus、Commit 读的同一份值，免得两处口径不一致。
  RkgLockAcquire(&Disp->Lock);
  Reported = Disp->Tgt[RKG_DISP_PORT1].Connected;
  RkgLockRelease(&Disp->Lock);
  // 这一次上报带着拔插处置之后的实际连接态，换模式全部失败时登记的待报断开由它代替。
  (VOID)InterlockedExchange(&Disp->Port1.Port1DiscPending, 0);

  // 子设备 1 = 目标 1（第二个口）。
  if (RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, Reported) && Reported == 0) {
    GpuLog('I', RKG_DISP_LOG_HPD " child 1 reported disconnected (port 1 output off)");
  }
  // 拔线处置完成：两个口与目标 2 都不需要硬件时释放显示组件的活跃引用（第二个口已关停时这里配对）。
  // 接上那一支不释放：口还接着显示器，引用要留给随后的提交点亮。
  if (Connected == 0) {
    RkgDispPwrRelease(Dev, "hpd unplug");
  }
}

// ---- 每秒守护 SCDC（两个口） ----------------------------------------------------------------------------------------
// 场景：显示器自己关再开、HPD 却没掉时，它那一侧的 TMDS 配置位（0x20 的
// 比率位与扰码位）会清零，而源端还在扰码——显示器解不出信号，第二台黑屏，直到下一次点亮或插拔。Linux 的处理是
// 每 1000 ms 读一次 0x21、掉了就重写 [网页: drivers/gpu/drm/display/drm_hdmi_helper.c 的
// drm_connector_hdmi_scdc_work]，本项目把同一件事放进本来每 250 ms 醒一次的热插拔线程，每 4 次一拍。
// 这一拍的函数体按端口参数化，两个口同一份判据、同一套锁用法（读只持 DdcLock、写在 Disp->Lock 里）。
// 第一个口只由 RkgDispCalcPort0ScdcWatch 放行（开关 Port0ScdcWatch 非 0，它不比扰码状态）：Linkr 的快照
// 148 500 kHz ≤ 340 000 → 扰码状态"关"，那一拍整拍跳过，一次 DDC 事务都不发；两种开关档位下都这样。
// 该不该动、动到哪一步一律取 dispout_calc.c 的 RkgDispCalcScdcWatchStep（健康判定取 RkgDispCalcScdcHealth），
// 本文件不再自己比 0x20、0x21、0x40 的位，也不比扰码状态决定要不要重写（那一格由
// RkgDispHdmiQpScdcRestore 里的 RkgDispCalcLinkSteps 受理）。
// 日志：读成功与重写成功都不写行（每秒一行会把别的行挤掉）；只有丢配置那一段与失败写，写端口、SCDC 偏移、字段与取值，
// 同一个原因只写第一次。读写不成的那一行由守护写、DDC 入口不写，级别由纯函数 RkgDispCalcScdcWatchFailLevel 定：
// 宽限期内 W，宽限期外第一次 E、之后 W。失败的总次数由重写入口记在
// Disp->Link[Port].FailCount；连续异常的一段用 Streak 与去重位图判首末，恢复时补一行。
// 点亮或换模式后的宽限期内，"0x21 还没报解扰"不重写，改记一行 D（每拍一行，带剩余毫秒；不置
// WrittenMask），配置位丢失与其它异常照旧。宽限期的起止只由 RkgDispCalcScdcGraceStart/Active 判，两个口共用。

// WrittenMask 里代表"三项读数没读全""读数不合规范"的两位：判定结果只占 0～3 位（RKG_DISP_SCDC_HEALTH_*）。
#define RKG_DISP_WATCH_BIT_READ_FAIL     0x80u
#define RKG_DISP_WATCH_BIT_READ_INVALID  0x40u
// 代表"读的时候 HPD 低、这一拍跳过"的一位：一段里只写第一次，读到健康时清掉，下一次脉冲再写。
#define RKG_DISP_WATCH_BIT_HPD_LOW       0x20u
// 代表"链路重建的次数已用完、只重写 0x20"的一位：一段里只写第一次，读到健康时清掉。
#define RKG_DISP_WATCH_BIT_RELINK_CAP    0x10u

// 压下的那一行是哪一种（RKG_DISP_HPD_WATCH.HeldKind）与正文的容量（日志单行上限 512 字节，正文另加前缀与行尾括号）。
#define RKG_DISP_WATCH_HELD_READ         1u   // 三项读不全的那一行
#define RKG_DISP_WATCH_HELD_REWRITE      2u   // 重写 0x20 失败的那一行
#define RKG_DISP_WATCH_HELD_CHARS        384u

// 链路重建一次的结果（RkgDispHpdScdcRelink 的返回值）。
#define RKG_DISP_RELINK_CHANGED     0u   // 复核没过：这一秒里换过模式、关了输出或口断开，一笔不写
#define RKG_DISP_RELINK_OK          1u   // 按原模式重新点亮
#define RKG_DISP_RELINK_FALLBACK    2u   // 原模式点不亮，回落 1080p60 点亮（恢复表的回退）
#define RKG_DISP_RELINK_OFF_FAILED  3u   // 关停表没走完，不再点亮（端口 1 的关停五步本身不判失败，防御用）
#define RKG_DISP_RELINK_ON_FAILED   4u   // 点不亮：恢复表已按关输出收口，目标 1 要向系统报断开
#define RKG_DISP_RELINK_DEFERRED    5u   // 持锁复核时整卡复位的显示一段已开始（TdrDisplayHold 1）：一笔不写，下一拍重判

// 一段守护的记录：只有热插拔线程读写，所以放线程栈上（RkgDispHpdThread 的局部量），不进 RKG_DISP、不加锁。
// 重写失败的总次数不在这里记：重写入口已经把它加在 Disp->Link[Port].FailCount 里，失败行读的就是那一格。
// 每个口一份记录（第二个口与第一个口各一份），连续次数与去重位不能共用。
typedef struct _RKG_DISP_HPD_WATCH {
  ULONG Streak;        // 连续异常的次数：健康、跳过或换显示器时清零
  ULONG WrittenMask;   // 这一段里已写过日志的原因位（每个原因只写第一次）
  ULONG FailMask;      // 已写过日志的重写失败原因位（位 = 1u << Disp->Link[Port].LastWhy）
  // 宽限期的上一拍前值与起点。状态从"开"以外变成"开"、或"开"下字符率变了，起点取这一拍的
  // 时刻；跳过的一拍也更新前值，所以门禁判定整拍不看显示器时不会把旧的一段误当成新窗口。
  ULONG GracePrevState;      // 上一拍的扰码状态（RKG_DISP_LINK_STATE_*）
  ULONG GracePrevCharRate;   // 上一拍的字符率（kHz）
  ULONG64 GraceStart100ns;   // 宽限期起点（KeQueryInterruptTime，100 ns）；0 = 还没起过窗口
  // 恢复阶梯的三个计数，只由纯函数 RkgDispCalcScdcRelink 改（新的一次出图时这里清零）；与纯函数的指针同为 uint32_t。
  uint32_t Rewrites;   // 这一段异常里已经重写 0x20 的次数（健康、跳过、重建之后清零）
  uint32_t Relinks;    // 这一段异常里已经做过的链路重建次数（跳过、持续健康够久之后清零）
  uint32_t Calm;       // 连续健康的拍数（到 RKG_DISP_SCDC_RELINK_CALM_BEATS 为止）
  // 压下的一行（RkgDispCalcScdcWatchHold 返回 1 时）：读写失败那一行本应写第一条 E，先存正文，下一拍开头由
  // RkgDispHpdScdcWatchFlush 按这一拍之间 HPD 有没有变低定级别再写。HeldText[0] 为 0 表示没有压着的行。
  uint32_t HeldWhy;      // 失败归类（RKG_DISP_DDC_FAIL_*）
  uint32_t HeldHpdLow;   // 压下之后，热插拔线程的轮询读到本口 HPD 原始电平为低
  ULONG    HeldKind;     // RKG_DISP_WATCH_HELD_READ 或 RKG_DISP_WATCH_HELD_REWRITE（行尾的括号按它写）
  CHAR     HeldText[RKG_DISP_WATCH_HELD_CHARS];
} RKG_DISP_HPD_WATCH;

// 本口这一拍"在不在出图"：端口 1 看驱动生效模式；端口 0 在换模式开关为 1 时看驱动生效模式、为 0 时看接管快照的
// 时钟（固件在扫第一个口，驱动没接管也要有画面要维护）。调用方持 Disp->Lock。
static ULONG
RkgDispHpdPortLit (PRKG_DISP Disp, ULONG Port)
{
  if (Port == RKG_DISP_PORT1) {
    return Disp->Port1.Port1AppliedValid;
  }
  if (Disp->FirstPortModeset != 0u) {
    return Disp->Port0.Port0AppliedValid;
  }
  return (Disp->Port0.Port0SnapClockKhz != 0u) ? 1u : 0u;
}

// 链路重建（恢复阶梯的第二级，只用于第二个口）：持 Disp->Lock 先复核这一拍的输入没变（状态、字符率、在出图、显示器
// 没被系统关掉、目标 1 连着；整卡复位期间的标记置着时返回 RKG_DISP_RELINK_DEFERRED），再按显示器电源关停与恢复的
// 两张步骤表把第二个口关掉、按当前生效模式重新点亮（dispout_mode.c 的 RkgDispPortPowerOff 与 RkgDispPortPowerOn，
// 两张表的顺序不变）。关停表第一步关源端扰码、清显示器的 0x20，随后关图层、撤回 VP1、复位 PHY1，TMDS 停发；
// 恢复表在控制器配置之后、lane 之前写显示器的 0x20 与源端 SCRAMB_CONFIG0，lane 放开之后 TMDS 才恢复。显示器因此在 TMDS 停发期间收到新的配置，这是只重写 0x20 做不到的一步。
// 整段在同一把 Disp->Lock 里做完：系统的提交与显示器电源请求看不到"关着"的中间态，复核与执行之间也插不进换模式。
// 出参：*Mode 是做完之后的生效模式，*NewState 与 *NewCharRate 是做完之后的扰码状态与字符率，*Ms 是整段耗时，*Why 是
// 失败或回落时第一次失败的那一步（各步的寄存器取值在 disp.power 那几行）。只有热插拔线程调，PASSIVE，调用方不持锁。
static ULONG
RkgDispHpdScdcRelink (PRKG_DISP Disp, ULONG State, ULONG CharRate, RKG_DISP_EDID_MODE *Mode, ULONG *NewState,
                      ULONG *NewCharRate, ULONG *Ms, PCSTR *Why)
{
  ULONG64 T0 = KeQueryInterruptTime();
  PCSTR   OffWhy = NULL;
  PCSTR   OnWhy = NULL;
  BOOLEAN OffOk;
  BOOLEAN OnOk = FALSE;
  ULONG   Res;

  *Why = NULL;
  *Ms = 0u;
  RkgLockAcquire(&Disp->Lock);
  *Mode = Disp->Port1.Port1Applied;
  *NewState = Disp->Link[RKG_DISP_PORT1].State;
  *NewCharRate = Disp->Link[RKG_DISP_PORT1].CharRateKhz;
  // 复位期间的标记在持锁时读：调用方锁外读到 0 之后，ResetFromTimeout 可能已经取锁、置标记并做完显示一段。见到它就
  // 一笔不写（不计 RelinkCount），由调用方退回这一拍的计数。
  if (RkgDispCalcScdcRelinkGate(1u, (uint32_t)Disp->Reset.TdrDisplayHold, 0u, NULL, NULL) == RKG_DISP_RELINK_GATE_DEFER) {
    RkgLockRelease(&Disp->Lock);
    return RKG_DISP_RELINK_DEFERRED;
  }
  if (Disp->Link[RKG_DISP_PORT1].State != State || Disp->Link[RKG_DISP_PORT1].CharRateKhz != CharRate ||
      Disp->Port1.Port1AppliedValid == 0u || Disp->Mon.PortPowerOff[RKG_DISP_PORT1] != 0u ||
      Disp->Tgt[RKG_DISP_PORT1].Connected == 0u) {
    RkgLockRelease(&Disp->Lock);
    return RKG_DISP_RELINK_CHANGED;
  }
  Disp->Link[RKG_DISP_PORT1].RelinkCount++;
  OffOk = RkgDispPortPowerOff(Disp, RKG_DISP_PORT1, &OffWhy);
  if (!OffOk) {
    *Why = (OffWhy != NULL) ? OffWhy : "unknown step";
    Res = RKG_DISP_RELINK_OFF_FAILED;
  } else {
    OnOk = RkgDispPortPowerOn(Disp, RKG_DISP_PORT1, &OnWhy);
    *Why = OnWhy;
    Res = !OnOk ? RKG_DISP_RELINK_ON_FAILED : ((OnWhy != NULL) ? RKG_DISP_RELINK_FALLBACK : RKG_DISP_RELINK_OK);
    if (!OnOk && *Why == NULL) {
      *Why = "unknown step";
    }
  }
  *Mode = Disp->Port1.Port1Applied;
  *NewState = Disp->Link[RKG_DISP_PORT1].State;
  *NewCharRate = Disp->Link[RKG_DISP_PORT1].CharRateKhz;
  RkgLockRelease(&Disp->Lock);
  *Ms = (ULONG)RkgDispCalcQpcAgeMs(T0, KeQueryInterruptTime());
  return Res;
}

// 链路重建这一拍延后（整卡复位期间）：每段复位只写第一次一行 I，之后只计数（RKG_DISP.Reset.TdrRelinkDefers，置标记时清 0，
// RestartFromTimeout 清标记时写进日志）。W 里的计数已经退回到这一拍之前。
static VOID
RkgDispHpdRelinkDeferLog (PRKG_DISP Disp, ULONG Port, const RKG_DISP_HPD_WATCH *W, ULONG Health)
{
  if (InterlockedIncrement(&Disp->Reset.TdrRelinkDefers) == 1) {
    GpuLog('I', RKG_DISP_LOG_HPD " scdc watch port %u: link rebuild deferred: a gpu reset is in progress "
           "(ResetFromTimeout took the display, RestartFromTimeout has not released it: TdrDisplayHold 1) and the sink is "
           "still %s; this beat writes nothing and is not counted (link rebuilds %u of %u, rewrites %u), the next beat "
           "decides again (logged once per reset, later beats are counted)", Port, RkgDispCalcScdcHealthName(Health),
           W->Relinks, (UINT)RKG_DISP_SCDC_RELINK_MAX, W->Rewrites);
  }
}

// 写出压下的那一行（没有压着的行时不做任何事）。级别取 RkgDispCalcScdcWatchHeldLevel：压下之后本口 HPD 原始电平
// 变低过就写 I（线缆正在拔或显示器撤销了 HPD，不算故障，不置"写过 E"的位），否则写这个口这个原因的第一条 E 并落盘。
// 守护每一拍开头、第一个口按断开清记录之前与热插拔线程退出之前调。只有热插拔线程调，PASSIVE，调用方不持锁。
static VOID
RkgDispHpdScdcWatchFlush (PRKG_DISP Disp, ULONG Port, RKG_DISP_HPD_WATCH *W)
{
  CHAR    Level;
  BOOLEAN Rewrite;
  PCSTR   Tail;

  if (W->HeldText[0] == '\0') {
    return;
  }
  Rewrite = (BOOLEAN)(W->HeldKind == RKG_DISP_WATCH_HELD_REWRITE);
  Level = RkgDispCalcScdcWatchHeldLevel(W->HeldWhy, W->HeldHpdLow, &Disp->Ddc.ScdcWatchErrSeen[Port]);
  if (Level == 'I') {
    Tail = Rewrite ? " (one line per reason; the hpd went low within one beat after the failure: the cable is being "
                     "pulled or the sink dropped its hpd, not counted as a fault)"
                   : " (the hpd went low within one beat after the failure: the cable is being pulled or the sink "
                     "dropped its hpd, not counted as a fault)";
  } else if (Level == 'E') {
    Tail = Rewrite ? " (one line per reason, first time outside the grace; the hpd stayed high for one beat after the "
                     "failure)"
                   : " (first time outside the grace for this port and reason; the hpd stayed high for one beat after "
                     "the failure)";
  } else {
    Tail = Rewrite ? " (one line per reason)" : "";
  }
  GpuLog(Level, "%s%s", W->HeldText, Tail);
  W->HeldText[0] = '\0';
  W->HeldHpdLow = 0u;
  if (Level == 'E') {
    GpuLogPersist();
  }
}

// 热插拔线程每次轮询读到本口 HPD 原始电平之后调（不经测试开关的掩码）：有压着的行且电平为低时记下。
static VOID
RkgDispHpdScdcWatchSeeHpd (RKG_DISP_HPD_WATCH *W, ULONG RawHpd)
{
  if (W->HeldText[0] != '\0' && RawHpd == 0u) {
    W->HeldHpdLow = 1u;
  }
}

// 读写失败那一行的正文已经格式化在 W->HeldText 里：Hold 非 0 时压下（下一拍开头由 RkgDispHpdScdcWatchFlush 定级别），
// 否则立即按 W 写出。
static VOID
RkgDispHpdScdcWatchEmit (RKG_DISP_HPD_WATCH *W, uint32_t Hold, ULONG Kind, uint32_t Why)
{
  if (Hold != 0u) {
    W->HeldWhy = Why;
    W->HeldHpdLow = 0u;
    W->HeldKind = Kind;
    return;
  }
  GpuLog('W', "%s%s", W->HeldText, (Kind == RKG_DISP_WATCH_HELD_REWRITE) ? " (one line per reason)" : "");
  W->HeldText[0] = '\0';
}

// 一拍的四步：持锁取输入 → 放锁、仅经 DDC 读三项读数 →
// 判健康并在需要时持锁重写 → 按连续次数写日志。重写连续几次仍没恢复时，第二个口改做一次链路重建
// （RkgDispCalcScdcRelink 判，RkgDispHpdScdcRelink 做）；点不亮时经 Dev 向系统报目标 1 断开。
// 读写失败那一行本应是这个口这个原因的第一条 E 时，先压到下一拍开头再定级别（RkgDispHpdScdcWatchFlush）。
// PASSIVE，调用方不得持任何锁。
static VOID
RkgDispHpdScdcWatch (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Port, RKG_DISP_HPD_WATCH *W)
{
  ULONG    State;
  ULONG    Lit;
  ULONG    PowerOff;
  ULONG    CharRate;
  ULONG    Health;
  ULONG    Step;
  ULONG    GraceMs;
  uint32_t InGrace;
  uint32_t Next;                                  // 纯函数给的新的连续次数（入参与出参都是 uint32_t 口径）
  uint32_t Before;
  ULONG    GraceLeftMs;                           // 宽限期内这一拍还剩多少毫秒（只给 D 行）
  ULONG64  Now100ns;
  ULONG64  GraceAgeMs;
  ULONG    Bit;
  ULONG    LastWhy = 0;
  uint32_t HasEdid;
  uint32_t LinkMaxKhz;
  uint32_t ScdcPresent;
  uint32_t SkipNoScdc;
  UCHAR    Cfg = 0;
  UCHAR    Status21 = 0;
  UCHAR    Flags40 = 0;
  NTSTATUS St;
  BOOLEAN  ReadFail = FALSE;
  BOOLEAN  Invalid = FALSE;
  BOOLEAN  Rewritten = FALSE;
  BOOLEAN  Changed = FALSE;
  PCSTR    Why = NULL;
  RKG_DISP_DDC_FAILINFO Info;                     // DDC 入口交给守护的失败细节（读三项或重写的最后一笔）
  uint32_t Relink;                                // 1 = 这一拍改做链路重建（RkgDispCalcScdcRelink 的结论）
  uint32_t RewritesBefore;                        // 判重建之前这一段已经重写的次数（重建行要写）
  uint32_t Gate;                                  // 重建、延后或不重建（RkgDispCalcScdcRelinkGate 的结论）
  uint32_t Hold;                                  // 1 = 读写失败那一行压到下一拍再定级别（RkgDispCalcScdcWatchHold）

  // 上一拍压下的那一行先写出：上一拍到这一拍之间的轮询已经记下 HPD 有没有变低。
  RkgDispHpdScdcWatchFlush(Disp, Port, W);

  // 第 1 步：持 Disp->Lock 取这一拍的输入。扰码状态、是否在出图、显示器关没关、这一拍的字符率与这台显示器
  // 有没有声明 SCDC（EDID 论坛块，走 dispout_mode.c 的同一份输入）都在这一次读出来，之后都按这一份值判。
  RkgLockAcquire(&Disp->Lock);
  State = Disp->Link[Port].State;
  Lit = RkgDispHpdPortLit(Disp, Port);
  PowerOff = Disp->Mon.PortPowerOff[Port];
  CharRate = Disp->Link[Port].CharRateKhz;
  GraceMs = Disp->ScdcGraceMs;
  RkgDispModeLinkInfo(Disp, Port, &HasEdid, &LinkMaxKhz, &ScdcPresent);
  RkgLockRelease(&Disp->Lock);

  // 宽限期的起算与判定。取到状态与字符率之后先看是不是新的一段（刚点亮/换模式），是就把
  // 这一拍的时刻记为起点；前值每一拍都更新，跳过的拍也算——这一拍没读显示器不影响"模式换过了"这件事。
  // 宽限期内只有"0x21 还没报解扰"这一档先不重写，配置位丢失与其它异常照旧（判定在 RkgDispCalcScdcWatchStep）。
  Now100ns = KeQueryInterruptTime();
  if (RkgDispCalcScdcGraceStart(State, W->GracePrevState, CharRate, W->GracePrevCharRate) != 0u) {
    W->GraceStart100ns = Now100ns;
    // 起新窗口时清掉"没报解扰"的去重位：状态一直是"开"、只换字符率时，上一段留下的这一位会把新窗口过后的
    // W 行压掉。只清这一位，配置位丢失、读失败等其它异常位照旧。
    W->WrittenMask &= ~(1u << RKG_DISP_SCDC_HEALTH_NOT_SCRAMB);
    // 系统换了模式或重新点亮：恢复阶梯从头算（状态一直是"开"、只换字符率时中间没有跳过的拍来清零）。
    W->Rewrites = 0u;
    W->Relinks = 0u;
    W->Calm = 0u;
  }
  W->GracePrevState = State;
  W->GracePrevCharRate = CharRate;
  InGrace = RkgDispCalcScdcGraceActive(GraceMs, W->GraceStart100ns, Now100ns);
  GraceAgeMs = RkgDispCalcQpcAgeMs(W->GraceStart100ns, Now100ns);
  GraceLeftMs = (GraceMs > GraceAgeMs) ? (ULONG)(GraceMs - GraceAgeMs) : 0u;

  // 第一个口读 EDID 时，缓存清空与 EDID 没声明 SCDC 都整拍跳过，换显示器的空窗不向新显示器发 DDC 事务。
  // 只有 FirstPortModeset = 0 且没有有效 EDID 时保留例外：这一档没有 EDID 可判，固件 4K60 的配置位仍靠守护恢复。
  Step = RkgDispCalcScdcWatchStep(State, Lit, PowerOff, RKG_DISP_WATCH_NO_READ, InGrace, W->Streak, &Next);
  SkipNoScdc = RkgDispCalcScdcWatchSkip(Port, Disp->FirstPortModeset, HasEdid, ScdcPresent);
  if (SkipNoScdc != 0u) {
    Step = RKG_DISP_WATCH_SKIP;
    Next = 0u;
  }
  W->Streak = Next;
  if (Step == RKG_DISP_WATCH_SKIP) {
    W->WrittenMask = 0;
    (VOID)RkgDispCalcScdcRelink(Port, Step, RKG_DISP_WATCH_NO_READ, RKG_DISP_SCDC_RELINK_AFTER, RKG_DISP_SCDC_RELINK_MAX,
                                RKG_DISP_SCDC_RELINK_CALM_BEATS, &W->Rewrites, &W->Relinks, &W->Calm);
    return;                                     // 一个偏移都不访问：控制器、PHY 与显示器的 SCDC 都不访问
  }

  // 第 2 步：三项读数逐个读。RkgDispDdcScdcRead 自己拿放本口的 DdcLock，里面不拿 Disp->Lock，也不访问 0x960、
  // 0xFC 这两个只写不读的偏移，更不访问控制器自带的 SCDC 块（0x140～0x150，其中 0x148 一读就挂总线）。
  // 第一个口经 SCDC 入口的"只放行 SCDC 地址"例外走到这里（只读从机 0x54）；显示器不认从机 0x54 时那一笔读被 NACK，
  // 走下面"读不到"那一档，只读不重写。三笔都传 Info：入口不写 E 行，失败细节（偏移、原因、超时与 NACK 的笔数）带出来由
  // 这里写。其中两种"这一拍读不了"入口连次数也不计：
  //   * 恢复或关输出途中本口时钟关着：入口一个高位偏移都不访问，返回 STATUS_DEVICE_POWERED_OFF，按"时钟关着"跳过。
  //   * HPD 低：返回 STATUS_DEVICE_NOT_CONNECTED。显示器进扰码模式后会自己撤销 HPD 几百毫秒（开发板实测 Pixio 进 4K60
  //     约 1.4 秒后撤销约 760 ms），每秒一拍的读会落在里面；三笔里任一笔撞上都按这一档。
  St = RkgDispDdcScdcReadEx(Disp, Port, RKG_DISP_SCDC_TMDS_CONFIG, 1u, &Cfg, &Info);
  if (NT_SUCCESS(St)) {
    St = RkgDispDdcScdcReadEx(Disp, Port, RKG_DISP_SCDC_SCRAMBLER_STATUS, 1u, &Status21, &Info);
  }
  if (NT_SUCCESS(St)) {
    St = RkgDispDdcScdcReadEx(Disp, Port, RKG_DISP_SCDC_STATUS_FLAGS, 1u, &Flags40, &Info);
  }
  if (St == STATUS_DEVICE_POWERED_OFF) {
    Step = RkgDispCalcScdcWatchStep(State, Lit, PowerOff, RKG_DISP_WATCH_CLOCK_OFF, InGrace, W->Streak, &Next);
    W->Streak = Next;
    W->WrittenMask = 0;
    (VOID)RkgDispCalcScdcRelink(Port, Step, RKG_DISP_WATCH_CLOCK_OFF, RKG_DISP_SCDC_RELINK_AFTER,
                                RKG_DISP_SCDC_RELINK_MAX, RKG_DISP_SCDC_RELINK_CALM_BEATS, &W->Rewrites, &W->Relinks,
                                &W->Calm);
    return;                                     // 跳过这一拍：读不到不是显示器的问题，下一次点亮之后重新开始一段
  }
  if (St == STATUS_DEVICE_NOT_CONNECTED) {
    // HPD 低的一拍：没读到显示器，不判健康、不重写，连续次数不变（不算进一段异常，也不打断已经在计的一段）。
    // 这一段的读数不记进 Link[Port]。写一行 W 说明原因，一段里只写第一次；HPD 恢复后的下一拍仍然读，
    // 显示器在脉冲里丢了配置位时由那一拍重写。真拔线时热插拔线程去抖后关输出，守护经门禁判定跳过。
    (VOID)RkgDispCalcScdcWatchStep(State, Lit, PowerOff, RKG_DISP_WATCH_HPD_LOW, InGrace, W->Streak, &Next);
    W->Streak = Next;
    if ((W->WrittenMask & RKG_DISP_WATCH_BIT_HPD_LOW) == 0u) {
      GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: hpd is low, this beat is skipped: the sink scdc (0x20, 0x21, "
             "0x40) is not read and nothing is written (char rate %lu khz, state %s), streak %u unchanged; the next "
             "beat reads again", Port, CharRate, RkgDispCalcLinkStateName(State), Next);
      W->WrittenMask |= RKG_DISP_WATCH_BIT_HPD_LOW;
    }
    return;
  }
  if (!NT_SUCCESS(St)) {
    ReadFail = TRUE;
  } else {
    // 结果与时刻记进 Link[Port]：这一段不带 Disp->Lock，是尽力记录（口径同 DdcScdcFailSeen/Count，
    // 只给日志与 0xE04 读，不参与任何判定）。读数不合规范也原样记：诊断要看得出读回是不是旧字节。
    Disp->Link[Port].TmdsConfig = Cfg;
    Disp->Link[Port].ScramblerStatus = Status21;
    Disp->Link[Port].StatusFlags = Flags40;
    Disp->Link[Port].RegTime100ns = KeQueryInterruptTime();
  }

  // 第 3 步：健康判定（读全了且合规范才判，纯函数 RkgDispCalcScdcWatchHealth）与这一拍的动作。读不到或不合规范时
  // 按"判不出"处理：只读、不写。
  Health = ReadFail ? RKG_DISP_WATCH_READ_FAIL : RkgDispCalcScdcWatchHealth(Cfg, Status21, Flags40);
  Invalid = (BOOLEAN)(Health == RKG_DISP_WATCH_READ_INVALID);
  Before = W->Streak;
  Step = RkgDispCalcScdcWatchStep(State, Lit, PowerOff, Health, InGrace, Before, &Next);
  W->Streak = Next;
  // 恢复阶梯：这一拍该重写、而这一段已经重写够次数仍没恢复时，第二个口改做链路重建（次数有上限，第一个口不重建）。
  RewritesBefore = W->Rewrites;
  Relink = RkgDispCalcScdcRelink(Port, Step, Health, RKG_DISP_SCDC_RELINK_AFTER, RKG_DISP_SCDC_RELINK_MAX,
                                 RKG_DISP_SCDC_RELINK_CALM_BEATS, &W->Rewrites, &W->Relinks, &W->Calm);
  // 整卡复位期间不重建（标记在锁外先读一次，避免写重建行、取电源引用；重建入口持锁再判一次）。延后时计数退回。
  Gate = RkgDispCalcScdcRelinkGate(Relink, (uint32_t)InterlockedCompareExchange(&Disp->Reset.TdrDisplayHold, 0, 0),
                                   RewritesBefore, &W->Rewrites, &W->Relinks);

  // 第 4 步：日志。一段连续异常只写第一次，恢复时补一行；中间只计次数。
  if (Health == RKG_DISP_WATCH_READ_FAIL) {
    Bit = RKG_DISP_WATCH_BIT_READ_FAIL;
  } else if (Health == RKG_DISP_WATCH_READ_INVALID) {
    Bit = RKG_DISP_WATCH_BIT_READ_INVALID;
  } else {
    Bit = (Health < 31u) ? (1u << Health) : (1u << 31);
  }
  if (ReadFail) {
    // 宽限期内的 W 一段写一次。宽限期外这个口这个原因的第一条 E 不受这一段写过 W 的影响，但先压下一拍：拔线时显示器
    // 可能在 HPD 线掉之前就不应答，这一拍之间 HPD 变低就改写 I（RkgDispHpdScdcWatchFlush）。不压下时这一行是 W。
    Hold = RkgDispCalcScdcWatchHold(Info.Why, InGrace, &Disp->Ddc.ScdcWatchErrSeen[Port]);
    if (Hold != 0u || (W->WrittenMask & Bit) == 0u) {
      (VOID)RtlStringCbPrintfA(W->HeldText, sizeof(W->HeldText), RKG_DISP_LOG_HPD " scdc watch port %u: cannot read the "
                               "sink scdc (0x20, 0x21, 0x40; char rate %lu khz, state %s): offset 0x%02x count 0x%x "
                               "failed: %s, timeouts %u nacks %u, %lu of %lu ms of grace left, streak %u -> read only",
                               Port, CharRate, RkgDispCalcLinkStateName(State), Info.Reg, Info.Val, Info.Reason,
                               Info.Timeouts, Info.Nacks, GraceLeftMs, GraceMs, Next);
      W->WrittenMask |= Bit;
      RkgDispHpdScdcWatchEmit(W, Hold, RKG_DISP_WATCH_HELD_READ, Info.Why);
    }
  } else if (Invalid) {
    if ((W->WrittenMask & Bit) == 0u) {
      GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: read back values outside the scdc definition (scdc 0x20 0x%02x, "
             "0x21 0x%02x, 0x40 0x%02x: reserved bits set; char rate %lu khz, state %s), streak %u -> read only, nothing "
             "written", Port, Cfg, Status21, Flags40, CharRate, RkgDispCalcLinkStateName(State), Next);
      W->WrittenMask |= Bit;
    }
  } else if (Health == RKG_DISP_SCDC_HEALTH_OK) {
    if (Before != 0u) {
      GpuLog('I', RKG_DISP_LOG_HPD " scdc watch port %u: healthy again after %u beat(s) (scdc 0x20 0x%02x, 0x21 0x%02x, "
             "0x40 0x%02x; char rate %lu khz, rewrites %lu, link rebuilds %lu)", Port, Before, Cfg, Status21, Flags40,
             CharRate, Disp->Link[Port].RestoreCount, Disp->Link[Port].RelinkCount);
    }
    // 读到健康就结束这一段的去重：连续次数为 0 时也清，"HPD 低、跳过"那一位才不会把下一次脉冲的 W 行压掉。
    W->WrittenMask = 0;
  } else if (InGrace != 0u && Health == RKG_DISP_SCDC_HEALTH_NOT_SCRAMB) {
    // 点亮/换模式后的宽限期内，显示器还没报解扰不算掉配置，只留一行 D 记录（每拍可写：
    // 这一行就是要看宽限期有没有把重写压住、还剩多久）。不置 WrittenMask：宽限期过后仍没报时，W 行照旧写第一次。
    GpuLog('D', RKG_DISP_LOG_HPD " scdc watch port %u: sink is not descrambling yet, %lu of %lu ms of grace left "
           "(scdc 0x20 0x%02x, 0x21 0x%02x, 0x40 0x%02x; char rate %lu khz, state %s), streak %u -> read only, "
           "nothing written", Port, GraceLeftMs, GraceMs, Cfg, Status21, Flags40, CharRate,
           RkgDispCalcLinkStateName(State), Next);
  } else if ((W->WrittenMask & Bit) == 0u) {
    GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: %s (scdc 0x20 0x%02x, 0x21 0x%02x, 0x40 0x%02x; char rate %lu khz, "
           "state %s) -> %s", Port, RkgDispCalcScdcHealthName(Health), Cfg, Status21, Flags40, CharRate,
           RkgDispCalcLinkStateName(State),
           (Gate == RKG_DISP_RELINK_GATE_REBUILD) ? "rebuild the link" :
           (Gate == RKG_DISP_RELINK_GATE_DEFER) ? "link rebuild deferred (gpu reset in progress)" :
           ((Step == RKG_DISP_WATCH_REWRITE) ? "rewrite the sink tmds config" : "read only"));
    W->WrittenMask |= Bit;
  }

  if (Step != RKG_DISP_WATCH_REWRITE) {
    return;                                     // 只读的一拍（健康、通道没锁、读不到、未定义的判定值）
  }
  if (Gate == RKG_DISP_RELINK_GATE_DEFER) {
    RkgDispHpdRelinkDeferLog(Disp, Port, W, Health);
    return;                                     // 这一拍不动硬件，也不重写 0x20：计数已退回，下一拍重判
  }

  // 链路重建的次数用完：照旧只重写 0x20，一段里写一行说明为什么不再重建（第二个口才有重建）。
  if (Relink == 0u && Port == RKG_DISP_PORT1 && W->Relinks >= RKG_DISP_SCDC_RELINK_MAX &&
      W->Rewrites > RKG_DISP_SCDC_RELINK_AFTER && (W->WrittenMask & RKG_DISP_WATCH_BIT_RELINK_CAP) == 0u) {
    GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: still %s after %u link rebuild(s) (scdc 0x20 0x%02x, 0x21 0x%02x, "
           "0x40 0x%02x; char rate %lu khz, state %s): the rebuild limit is reached, only the sink tmds config is "
           "rewritten until the link stays healthy for %u beat(s), the mode changes or port %u goes off", Port,
           RkgDispCalcScdcHealthName(Health), W->Relinks, Cfg, Status21, Flags40, CharRate,
           RkgDispCalcLinkStateName(State), (UINT)RKG_DISP_SCDC_RELINK_CALM_BEATS, Port);
    W->WrittenMask |= RKG_DISP_WATCH_BIT_RELINK_CAP;
  }

  if (Gate == RKG_DISP_RELINK_GATE_REBUILD) {
    RKG_DISP_EDID_MODE Mode;
    ULONG              NewState = 0u;
    ULONG              NewCharRate = 0u;
    ULONG              Ms = 0u;
    ULONG              Res;

    // 第二级：链路重建。先写一行再动硬件并落盘：重建要撤回 VP1、复位 PHY1，整机停止响应时日志文件的末行就是这一步。
    RtlZeroMemory(&Mode, sizeof(Mode));
    GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: still %s after %u rewrite(s) (scdc 0x20 0x%02x, 0x21 0x%02x, "
           "0x40 0x%02x; char rate %lu khz, state %s) -> link rebuild %u of %u: port %u off and on again with the "
           "current mode (link off, layer off, vp off, phy reset, then pll, vp, controller, scdc, lane, layer; the "
           "disp.power lines follow)", Port, RkgDispCalcScdcHealthName(Health), RewritesBefore, Cfg, Status21, Flags40,
           CharRate, RkgDispCalcLinkStateName(State), W->Relinks, (UINT)RKG_DISP_SCDC_RELINK_MAX, Port);
    GpuLogPersist();
    // 重新点亮之前取显示组件的活跃引用：本拍不持 Disp->Lock（重建入口自己取），PwrLock 的等待在这里是安全的。
    // 第二个口这一拍在出图，引用一般已经持有，这一次是空操作。
    RkgDispPwrEnsure(Dev, "hpd link rebuild");
    Res = RkgDispHpdScdcRelink(Disp, State, CharRate, &Mode, &NewState, &NewCharRate, &Ms, &Why);
    switch (Res) {
      case RKG_DISP_RELINK_OK:
        // 重新点亮等于一次新的点亮：显示器要重新锁定，宽限期从这一拍重新起算；日志去重也重新开始一段
        //（连续次数不清零，恢复那一行的拍数含重建前后）。前值取重建之后的状态与字符率，下一拍不再当成新窗口。
        W->GraceStart100ns = KeQueryInterruptTime();
        W->GracePrevState = NewState;
        W->GracePrevCharRate = NewCharRate;
        W->WrittenMask = 0u;
        GpuLog('I', RKG_DISP_LOG_HPD " scdc watch port %u: link rebuild %u of %u done in %lu ms: %lux%lu clock %lu khz lit "
               "again (state %s, char rate %lu khz); the sink gets %lu ms of grace again (link rebuilds %lu in total)",
               Port, W->Relinks, (UINT)RKG_DISP_SCDC_RELINK_MAX, Ms, (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay,
               (ULONG)Mode.ClockKhz, RkgDispCalcLinkStateName(NewState), NewCharRate, GraceMs,
               Disp->Link[Port].RelinkCount);
        break;
      case RKG_DISP_RELINK_FALLBACK:
        // 恢复表的回退点亮了 1080p60：扰码状态随之变"关"，下一拍按门禁判定跳过、阶梯清零；画面怎样由系统下一次提交决定。
        GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: link rebuild %u of %u lit port %u at %lux%lu clock %lu khz instead "
               "(the relight of the previous mode failed at %s; values in the disp.power lines above), %lu ms, state %s",
               Port, W->Relinks, (UINT)RKG_DISP_SCDC_RELINK_MAX, Port, (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay,
               (ULONG)Mode.ClockKhz, (Why != NULL) ? Why : "unknown step", Ms, RkgDispCalcLinkStateName(NewState));
        break;
      case RKG_DISP_RELINK_OFF_FAILED:
        GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: link rebuild %u of %u stopped: the port %u off sequence failed "
               "(%s; values in the disp.power lines above), the relight is not tried", Port, W->Relinks,
               (UINT)RKG_DISP_SCDC_RELINK_MAX, Port, (Why != NULL) ? Why : "unknown step");
        break;
      case RKG_DISP_RELINK_ON_FAILED:
        // 恢复表已按关输出收口（Tgt[1].Connected = 0）：与显示器唤醒失败同一口径，放锁之后向系统报断开。
        GpuLog('W', RKG_DISP_LOG_HPD " scdc watch port %u: link rebuild %u of %u failed at %s after %lu ms: port %u is "
               "off, child %u is reported disconnected", Port, W->Relinks, (UINT)RKG_DISP_SCDC_RELINK_MAX,
               (Why != NULL) ? Why : "unknown step", Ms, Port, Port);
        (VOID)RkgDispHpdIndicate(Dev, Disp, Port, 0u);
        break;
      case RKG_DISP_RELINK_DEFERRED:
        // 锁外读到标记为 0 之后整卡复位取了锁：一笔没写，这一拍的计数按延后退回（上面那行重建行之后紧跟延后行）。
        (VOID)RkgDispCalcScdcRelinkGate(1u, 1u, RewritesBefore, &W->Rewrites, &W->Relinks);
        RkgDispHpdRelinkDeferLog(Disp, Port, W, Health);
        break;
      default:
        break;                                  // 复核没过：换模式或关输出那一路已经写了对象与取值，这里不写行
    }
    return;
  }

  // 第 3 步的后半：重写。这一拍持 Disp->Lock，先核一次状态与字符率没变、还在出图、显示器没关——这一秒里换过模式或
  // 关掉输出的话，点亮那一路已经按新的模式写过 SCDC，守护再按旧的字符率重写就是把链路改回去。重写入口内部只动
  // 显示器的 0x20（比率位 → 等 1 ms → 扰码位），不访问源端的 SCRAMB_CONFIG0，受理与否取 RkgDispCalcLinkSteps。
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Link[Port].State != State || Disp->Link[Port].CharRateKhz != CharRate ||
      RkgDispHpdPortLit(Disp, Port) == 0u || Disp->Mon.PortPowerOff[Port] != 0u) {
    Changed = TRUE;
  } else {
    Rewritten = RkgDispHdmiQpScdcRestore(Disp, Port, &Why, &Info);
    LastWhy = Disp->Link[Port].LastWhy;
  }
  RkgLockRelease(&Disp->Lock);
  if (Changed) {
    return;                                     // 不写行：换模式那一路的 link set 行已经写了对象与取值
  }
  if (Rewritten) {
    return;                                     // 重写成功不写日志，恢复时上面那行带出 rewrites
  }
  Bit = (LastWhy < 31u) ? (1u << LastWhy) : (1u << 31);
  // 级别与读不到那一行同一规则（第一条 E 同样压下一拍），"写过 E"的位图也是同一份；W 按链路这一层的原因一个只写一次。
  // 开发板实测：第一个口在 3840x2160 下拔线，守护读到全 0、重写被 NACK 三次，约 2 s 后热插拔线程才去抖报断开，
  // 下一拍读的时候 HPD 已经低；压下一拍后这一行按 I 写。
  Hold = RkgDispCalcScdcWatchHold(Info.Why, InGrace, &Disp->Ddc.ScdcWatchErrSeen[Port]);
  if (Hold != 0u || (W->FailMask & Bit) == 0u) {
    // 失败总次数取 Disp->Link[Port].FailCount：重写入口每失败一笔加一次，本文件不再另记一份只加不读的计数。
    (VOID)RtlStringCbPrintfA(W->HeldText, sizeof(W->HeldText), RKG_DISP_LOG_HPD " scdc watch port %u: rewrite failed "
                             "(%s): offset 0x%02x value 0x%x: %s, timeouts %u nacks %u, scdc 0x20 last read 0x%02x, char "
                             "rate %lu khz, link failures %lu", Port, (Why != NULL) ? Why : "unknown step", Info.Reg,
                             Info.Val, Info.Reason, Info.Timeouts, Info.Nacks, Cfg, CharRate, Disp->Link[Port].FailCount);
    W->FailMask |= Bit;
    RkgDispHpdScdcWatchEmit(W, Hold, RKG_DISP_WATCH_HELD_REWRITE, Info.Why);
  }
}

// ---- 第二个口的两个测试开关 ---------------------------------------------------------------------------------------
// 不插拔线缆、不按面板键也能在开发板上走完守护那两条路径：HdmiTestMask 的 bit1 把端口 1 的 HPD 读成低（模拟
// 拔线与开机时没接），bit9 的上升沿清一次端口 1 显示器的 SCDC 0x20（模拟显示器自己重新上电而 HPD 没掉）；
// EdidTestPort1 用注册表里那份 EDID 顶掉第二个口读到那一份（模拟换一台 EDID 不同的显示器）。
// 判据都在 dispout_calc.c：RkgDispCalcHpdMasked（线程的采样、开机播种、上电前提核对与 0xE03 读端口 0 那一
// 位都调它，端口 0 一律原样返回）、RkgDispCalcTestBitRising（上升沿）、RkgDispCalcEdidTestAccept（那份 EDID
// 算不算数）。
// 与守护的分工：清不清显示器的 SCDC 取守护那一拍的同一份门禁判定（RkgDispCalcScdcWatchStep 的三格 + 这台显示器
// 有没有声明 SCDC 那一格），本模块不另起一套。源端关扰码与清显示器 SCDC 判的是 HPD 的原始电平位、不经这里的
// 掩码，测试开关也不写源端的 SCRAMB_CONFIG0。

// 重读 Parameters\HdmiTestMask 并刷新 Disp->Test.HdmiTestMask。值变了记一行：只有换出旧值的那一个调用者记
// （线程每秒一次与开机那一次上电前提核对共用这份缓存，做法同 RkgDispHpdReadForceMask）。
// 读失败（常见是类型不是 REG_DWORD）按缺省 0，同一个状态码只记第一次、之后只加 HdmiTestBadCount。
// *OldOut 非空时写出换下来的旧值（上升沿按它判）。回这次的取值。PASSIVE。
static ULONG
RkgDispHpdRefreshTestMask (PRKG_DISP Disp, ULONG *OldOut)
{
  ULONG    Val = 0;
  NTSTATUS St;
  LONG     Old;
  LONG     Count;

  St = RkgDispReadParam(RKG_DISP_REG_HDMI_TEST_MASK, &Val);
  if (NT_SUCCESS(St) || St == STATUS_OBJECT_NAME_NOT_FOUND) {
    (VOID)InterlockedExchange(&Disp->Test.HdmiTestBadSt, 0);
  } else {
    Count = InterlockedIncrement(&Disp->Test.HdmiTestBadCount);
    if (InterlockedExchange(&Disp->Test.HdmiTestBadSt, (LONG)St) != (LONG)St) {
      GpuLog('W', RKG_DISP_LOG_HPD " Parameters\\HdmiTestMask not readable (0x%08lx; want a REG_DWORD): using 0 "
             "(%ld read failure(s) so far)", (ULONG)St, Count);
    }
  }
  if (!NT_SUCCESS(St)) {
    Val = RKG_DISP_DEF_HDMI_TEST_MASK;
  }
  Old = InterlockedExchange(&Disp->Test.HdmiTestMask, (LONG)Val);
  InterlockedExchange(&Disp->Test.HdmiTestMaskRead, 1);
  if ((ULONG)Old != Val) {
    GpuLog('I', RKG_DISP_LOG_HPD " HdmiTestMask 0x%lx -> 0x%lx (%s): bit0's 0->1 edge makes port 0 read as unplugged "
           "for %u ms (Port0Hotplug 1 only, recovers by itself), bit1 makes port 1 read its hpd low, bit9's 0->1 edge "
           "clears the sink's scdc 0x20 once, bit10 logs a disp.ddc scdc diag line per port 1 scdc transfer, bit11 drops "
           "the port 1 scdc flush read (comparison only), other bits do nothing; port 0's output is not changed by this "
           "switch", (ULONG)Old, Val, NT_SUCCESS(St) ? "registry" : "default", (UINT)RKG_DISP_HPD_PORT0_FAKE_MS);
  }
  if (OldOut != NULL) {
    *OldOut = (ULONG)Old;
  }
  return Val;
}

// 取 HdmiTestMask 的当前值（上电前提核对与开机播种用）。线程起来之前只有这一条路会读注册表，所以它读一次就
// 把 HdmiTestMaskRead 置上，之后只取缓存：采样、播种与前提核对用的是同一个量，不会出现"守护以为拔了、点亮
// 那一路以为还接着"。上升沿不在这里判——点亮与换模式那两路进来时已经持着 Disp->Lock，不能在它们里面读写
// 显示器的 SCDC，所以边沿只归热插拔线程。PASSIVE。
_Use_decl_annotations_
ULONG
RkgDispHpdTestMask (PRKG_DISP Disp)
{
  if (Disp == NULL) {
    return RKG_DISP_DEF_HDMI_TEST_MASK;
  }
  if (InterlockedCompareExchange(&Disp->Test.HdmiTestMaskRead, 0, 0) == 0) {
    (VOID)RkgDispHpdRefreshTestMask(Disp, NULL);
  }
  return (ULONG)InterlockedCompareExchange(&Disp->Test.HdmiTestMask, 0, 0);
}

// bit9 的上升沿：清一次端口 1 显示器的 SCDC 0x20（写 0），模拟这台显示器重新上电而 HPD 没掉——它那一侧的两位
// 清零、源端还在扰码，正是守护要重写的那种场景，开发板不用去按面板键。
// 做不做取守护那一拍的同一份门禁判定（RkgDispCalcScdcWatchStep 的三格 + EDID 没声明 SCDC 那一格），再加一格
// "真实 HPD 高"：读的是调用方这一拍已经取到的 SOC_STATUS1 原始位，不经 bit1 的掩码（清显示器的 SCDC 只在真实
// HPD 高、且这台显示器声明 SCDC 时做）。源端的 SCRAMB_CONFIG0 一笔不写：写了状态就变成"关"，守护整拍跳过，
// 这一拍清掉的两位没人补回来。
// 传输经 dispout_ddc.c 的入口：它在自己的锁段里过时钟守卫、按原始 HPD 位再判一次，失败按"同一原因每口只写
// 第一次"记。PASSIVE，Disp->Lock 只做这一笔（故障总线上最坏 1 笔 × 2 s，与守护重写同一口径）。
static VOID
RkgDispHpdTestClearSinkScdc (PRKG_DISP Disp, ULONG SocStatus1, ULONG OldMask, ULONG NewMask)
{
  uint32_t State;
  uint32_t Lit;
  uint32_t PowerOff;
  uint32_t HpdHigh;
  uint32_t CharRate;
  uint32_t Step;
  uint32_t Next = 0u;
  uint32_t HasEdid = 0u;
  uint32_t LinkMaxKhz = 0u;
  uint32_t ScdcPresent = 0u;
  BOOLEAN  Do;
  NTSTATUS St = STATUS_SUCCESS;

  RkgLockAcquire(&Disp->Lock);
  State = Disp->Link[RKG_DISP_PORT1].State;
  Lit = Disp->Port1.Port1AppliedValid;
  PowerOff = Disp->Mon.PortPowerOff[RKG_DISP_PORT1];
  CharRate = Disp->Link[RKG_DISP_PORT1].CharRateKhz;
  RkgDispModeLinkInfo(Disp, RKG_DISP_PORT1, &HasEdid, &LinkMaxKhz, &ScdcPresent);
  HpdHigh = (SocStatus1 >> RkgDispPortHpdLevelBit[RKG_DISP_PORT1]) & 1u;
  Step = RkgDispCalcScdcWatchStep(State, Lit, PowerOff, RKG_DISP_WATCH_NO_READ, 0u, 0u, &Next);
  Do = (BOOLEAN)(Step != RKG_DISP_WATCH_SKIP && ScdcPresent != 0u && HpdHigh != 0u);
  if (Do != FALSE) {
    St = RkgDispDdcScdcWrite(Disp, RKG_DISP_PORT1, RKG_DISP_SCDC_TMDS_CONFIG, 0u);
  }
  RkgLockRelease(&Disp->Lock);

  if (Do == FALSE) {
    // 门禁判定没过就不写，但仍写一行：开关已经改了，日志要写得出这一笔为什么没动（对象与取值都给）。
    GpuLog('W', RKG_DISP_LOG_HPD " HdmiTestMask 0x%lx -> 0x%lx: no scdc clear (port 1: the watch gate says %s, "
           "state %s, lit %u, power off %u, sink declares scdc %u, hpd %u, char rate %lu khz) - the sink scdc is "
           "left as it is", OldMask, NewMask, (Step == RKG_DISP_WATCH_SKIP) ? "skip" : "read",
           RkgDispCalcLinkStateName(State), Lit, PowerOff, ScdcPresent, HpdHigh, CharRate);
    return;
  }
  if (NT_SUCCESS(St)) {
    GpuLog('I', RKG_DISP_LOG_HPD " HdmiTestMask 0x%lx -> 0x%lx: cleared the sink scdc once (port 1: scdc 0x20 "
           "written 0x00, state %s, char rate %lu khz, hpd %u) - fakes a monitor that re-powered without dropping "
           "hpd, the watch beat rewrites the two bits", OldMask, NewMask, RkgDispCalcLinkStateName(State), CharRate,
           HpdHigh);
    return;
  }
  // 失败的对象与取值由 disp.ddc: 那侧按"同一原因每口只写第一次"写；这一行只补是哪个开关的哪一次边沿引起的。
  GpuLog('W', RKG_DISP_LOG_HPD " HdmiTestMask 0x%lx -> 0x%lx: the scdc clear failed (status 0x%08x; port 1, scdc "
         "0x20 <- 0x00, char rate %lu khz): the disp.ddc line wrote the reason", OldMask, NewMask, (ULONG)St,
         CharRate);
}

// EdidTestPort1 的拒绝行：写清值名、原因名、字节数与附带的细节，同一原因只写第一次，之后只加
// Disp->Test.EdidTestRejects。位图与次数都不加锁、也不判溢出（尽力计数的口径同 dispout.h 的 DdcScdcFailSeen/Count：
// 只给日志读，不参与任何判定）。这条路径只在第二个口读到 EDID 时走一次，一秒不会超过一次。
static VOID
RkgDispHpdEdidTestReject (PRKG_DISP Disp, ULONG Accept, ULONG Len, PCSTR Detail)
{
  LONG Bit = (LONG)(1u << Accept);
  LONG Count;

  Count = InterlockedIncrement(&Disp->Test.EdidTestRejects);
  if ((Disp->Test.EdidTestRejectWritten & Bit) != 0) {
    return;                                      // 同一个原因已经写过：只加次数
  }
  Disp->Test.EdidTestRejectWritten |= Bit;
  GpuLog('W', RKG_DISP_LOG_HPD " Parameters\\EdidTestPort1 ignored (%s; %s): %lu byte(s), target 1 keeps the edid "
         "it read (%ld rejection(s) so far)", RkgDispCalcEdidTestAcceptName(Accept), Detail, Len, Count);
}

// 读 Parameters\EdidTestPort1（REG_BINARY）并顶掉 Tgt[1] 的 EDID 缓存：第二个口每次读到 EDID 之后调一次
// （不论那一次读成功与否），所以改这个值之后要模拟一次插拔才生效。
// 值没写时一个字节都不动、一行都不写——读 EDID 的那条路径与没有这个开关时逐字节相同。类型不是 REG_BINARY、
// 长度不是 [128, 512] 的整块数、整份校验不过或读不到都按没设处理，并写一行原因（同一原因只写第一次，之后只
// 计数）。替换只动 Tgt[1]：第一个口的缓存与它的已验模式表都不经过这里。PASSIVE，调用方不得持任何锁。
_Use_decl_annotations_
BOOLEAN
RkgDispHpdApplyEdidTest (PRKG_DISP Disp)
{
  PKEY_VALUE_PARTIAL_INFORMATION  Q;
  RKG_DISP_EDID_INFO              EdidInfo;
  RKG_DISP_EDID_LIMITS            Lim;
  ULONG                           InfoOk;
  UNICODE_STRING                  Name;
  HANDLE                          Key = NULL;
  NTSTATUS                        St;
  ULONG                           Need = 0u;
  ULONG                           BufBytes;
  ULONG                           Len = 0u;
  uint32_t                        Blocks = 0u;      // RkgDispEdidValidate 的出参是 uint32_t *
  ULONG                           TypeIsBinary;
  ULONG                           Validate;
  ULONG                           Accept;
  ULONG                           OldLen;
  ULONG                           OldValid;
  uint32_t                        ModeCount = 0u;   // 同上：RkgDispEdidParseEx 的出参
  uint32_t                        FpCount = 0u;
  CHAR                            Mfg[4];
  CHAR                            Detail[32];
  CHAR                            FpList[RKG_DISP_EDID_FP3D_LIST_CHARS];

  if (Disp == NULL) {
    return FALSE;
  }
  // 注册表的原始缓冲放池里（512 B + 头部），解析结果只有几十字节，放栈上。
  BufBytes = (ULONG)FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + RKG_DISP_EDID_TEST_MAX_BYTES;
  Q = (PKEY_VALUE_PARTIAL_INFORMATION)ExAllocatePool2(POOL_FLAG_NON_PAGED, BufBytes, RKG_DISP_POOL_TAG);
  if (Q == NULL) {
    GpuLog('W', RKG_DISP_LOG_HPD " EdidTestPort1 not checked: cannot allocate the registry buffer (%lu bytes): "
           "target 1 keeps the edid it read", BufBytes);
    return FALSE;
  }
  RtlZeroMemory(&EdidInfo, sizeof(EdidInfo));
  FpList[0] = '\0';
  RtlInitUnicodeString(&Name, RKG_DISP_REG_EDID_TEST_PORT1);

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (NT_SUCCESS(St) && Key != NULL) {
    St = ZwQueryValueKey(Key, &Name, KeyValuePartialInformation, Q, BufBytes, &Need);
    ZwClose(Key);
  }
  if (St == STATUS_OBJECT_NAME_NOT_FOUND) {
    ExFreePoolWithTag(Q, RKG_DISP_POOL_TAG);          // 值没写：按没有这个开关走，一个字节不动、一行不写
    return FALSE;
  }
  if (St == STATUS_BUFFER_OVERFLOW || St == STATUS_BUFFER_TOO_SMALL) {
    // 这份值比目标缓存还长（超过 512 字节）：拦下它的是长度，字节数按装下它需要的个数报。
    const ULONG HeadBytes = (ULONG)FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);

    Len = (Need > HeadBytes) ? Need - HeadBytes : 0u;
    RkgDispHpdEdidTestReject(Disp, RKG_DISP_EDID_TEST_BAD_LEN, Len, "it is longer than the target cache");
    ExFreePoolWithTag(Q, RKG_DISP_POOL_TAG);
    return FALSE;
  }
  if (!NT_SUCCESS(St)) {
    // 键打不开、值名不对、内核里的其它读失败：按没设处理。同一个状态码只写第一次，之后只加次数。
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail), "read status 0x%08x", (ULONG)St);
    (VOID)InterlockedIncrement(&Disp->Test.EdidTestRejects);
    if (InterlockedExchange(&Disp->Test.EdidTestBadSt, (LONG)St) != (LONG)St) {
      GpuLog('W', RKG_DISP_LOG_HPD " Parameters\\EdidTestPort1 not readable (%s; want a REG_BINARY of 128..512 "
             "bytes): target 1 keeps the edid it read", Detail);
    }
    ExFreePoolWithTag(Q, RKG_DISP_POOL_TAG);
    return FALSE;
  }
  (VOID)InterlockedExchange(&Disp->Test.EdidTestBadSt, 0);

  Len = Q->DataLength;
  TypeIsBinary = (Q->Type == REG_BINARY) ? 1u : 0u;
  // 判序是类型 → 长度 → 校验（RkgDispCalcEdidTestAccept），前两格拦下时第三格不参与：这时传进来的
  // BAD_PARAM 只是"没算过"的占位，日志写的是前两格的原因。
  Validate = (ULONG)((TypeIsBinary != 0u && Len <= RKG_DISP_EDID_TEST_MAX_BYTES)
                         ? RkgDispEdidValidate(&Q->Data[0], Len, &Blocks) : RKG_DISP_EDID_BAD_PARAM);
  Accept = RkgDispCalcEdidTestAccept(TypeIsBinary, Len, Validate);
  if (Accept != RKG_DISP_EDID_TEST_OK) {
    RkgDispHpdEdidTestReject(Disp, Accept, Len,
                             (Accept == RKG_DISP_EDID_TEST_BAD_EDID)
                                 ? RkgDispEdidStatusName((RKG_DISP_EDID_STATUS)Validate)
                                 : "checked before the bytes");
    ExFreePoolWithTag(Q, RKG_DISP_POOL_TAG);
    return FALSE;
  }

  // 解析一次（与读 EDID 写缓存同一组上限），能力与模式列表随字节一起换进缓存（与 DDC 写缓存那一处相同）；日志的
  // 厂商与型号也取这一份。解析只算不等待，模式列表直接解析进目标缓存，所以在锁里做。
  RkgDispEdidLimitsFor(Disp->HdmiMaxPixelKhz, RkgDispVidpnSetTimings(Disp), &Lim);
  RkgLockAcquire(&Disp->Lock);
  InfoOk = (RkgDispEdidParseEx(&Q->Data[0], Len, &Lim, &EdidInfo, Disp->Tgt[RKG_DISP_PORT1].EdidModes,
                               RKG_DISP_EDID_MAX_MODES, &ModeCount) == RKG_DISP_EDID_OK) ? 1u : 0u;
  OldLen = Disp->Tgt[RKG_DISP_PORT1].EdidLen;
  OldValid = Disp->Tgt[RKG_DISP_PORT1].EdidValid;
  RtlCopyMemory(Disp->Tgt[RKG_DISP_PORT1].Edid, &Q->Data[0], Len);
  Disp->Tgt[RKG_DISP_PORT1].EdidLen = Len;
  Disp->Tgt[RKG_DISP_PORT1].EdidValid = 1;
  Disp->Tgt[RKG_DISP_PORT1].EdidInfo = EdidInfo;
  Disp->Tgt[RKG_DISP_PORT1].EdidModeCount = (InfoOk != 0u && ModeCount <= RKG_DISP_EDID_MAX_MODES) ? ModeCount : 0u;
  Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid = InfoOk;
  Disp->Tgt[RKG_DISP_PORT1].EdidSeq++;           // 描述符的分块查询按它认出缓存换过
  if (InfoOk != 0u) {
    // 在锁内按刚写进缓存的同一份模式表先拼好列表，锁外只写日志，不读可被另一路换掉的缓存。
    FpCount = RkgDispEdidFp3dList(Disp->Tgt[RKG_DISP_PORT1].EdidModes,
                                  Disp->Tgt[RKG_DISP_PORT1].EdidModeCount, FpList, (uint32_t)sizeof(FpList));
  }
  RkgLockRelease(&Disp->Lock);
  RkgDispEdidManufacturerString(EdidInfo.ManufacturerId, Mfg);
  GpuLog('I', RKG_DISP_LOG_HPD " EdidTestPort1 replaced target 1's edid: %lu byte(s) from the registry, vendor %s, "
         "product 0x%04x (the read had left %lu byte(s), valid %lu): target 1's mode list, link ceiling and the "
         "scdc claim now come from these bytes; port 0 and its verified mode table are untouched",
         Len, Mfg, (ULONG)EdidInfo.ProductCode, OldLen, OldValid);
  if (InfoOk != 0u) {
    GpuLog('I', RKG_DISP_LOG_EDID " port %u 3d: present %u multi %u, frame packing modes %u (%s)",
           (ULONG)RKG_DISP_PORT1, (ULONG)EdidInfo.S3dCaps.Present, (ULONG)EdidInfo.S3dCaps.Multi,
           (ULONG)FpCount, FpList);
  }
  ExFreePoolWithTag(Q, RKG_DISP_POOL_TAG);
  return TRUE;
}

// 提交失败之后的恢复，线程每一拍对一个口调一次。请求由 Commit 排（dispout_vidpn.c 的 RkgDispCommitArmRecover：
// RecoverReq 的位与最后一次失败的时刻）。处置由 RkgDispCalcRecoverStart 定：没到点留着请求；目标已有源或口没接着时撤掉
// 请求；目标仍然没有源、口接着时，这个口按拔掉读 RKG_DISP_RECOVER_UNPLUG_TICKS 拍（*Left，已经更长时不缩短），并置
// RecoverReapply 的位，接回之后系统重新套用配置的那一次提交据此不受测试开关影响。那一次再失败时 Commit 把这个口置成
// 挂起（RecoverHold）：挂起的口不再有请求，这里也就不会再开始恢复；挂起由 Commit 套上模式成功或这个口真拔掉一次解除
// （RkgDispHpdClearHold）。Plugged 是这个口去抖后的稳定态（-1 = 未播种，按没接着算）。返回 TRUE 表示这一拍开始了恢复。
// 只归线程调，PASSIVE。
static BOOLEAN
RkgDispHpdRecoverPort (PRKG_DISP Disp, ULONG Port, int Plugged, ULONG *Left)
{
  LONG     Bit = (LONG)RKG_DISP_PORT_BIT(Port);
  LONG64   Then;
  ULONG64  Since;
  ULONG    Feed;
  ULONG    Hidden;
  uint32_t Action;

  if ((InterlockedCompareExchange(&Disp->Recover.RecoverReq, 0, 0) & Bit) == 0) {
    return FALSE;
  }
  Then = InterlockedCompareExchange64(&Disp->Recover.RecoverReqTime[Port], 0, 0);
  Since = RkgDispCalcQpcAgeMs((uint64_t)Then, GpuNow100ns());
  Feed = Disp->Tgt[Port].Feed;
  // 源不可见也按没有源判（RkgDispCalcRecoverFed）：时序提交里报了链路配置失败的路径，系统只把它的源设为不可见、在自己
  // 的记录里删掉路径，不再调驱动；驱动的记录退回了提交前，Feed 仍是源号。
  Hidden = (Feed < RKG_DISP_SRC_COUNT && InterlockedCompareExchange(&Disp->SrcHidden[Feed], 0, 0) != 0) ? 1u : 0u;
  Action = RkgDispCalcRecoverStart((Since > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Since,
                                   RkgDispCalcRecoverFed(Feed, RKG_DISP_SRC_COUNT, Hidden), (Plugged == 1) ? 1u : 0u);
  if (Action == RKG_DISP_RECOVER_WAIT) {
    return FALSE;
  }
  (VOID)InterlockedAnd(&Disp->Recover.RecoverReq, ~Bit);
  // 读时刻到清位之间又有一次提交失败（Commit 先写时刻、再置位）：把位放回去，下一拍按新的时刻重新判。
  if (InterlockedCompareExchange64(&Disp->Recover.RecoverReqTime[Port], 0, 0) != Then) {
    (VOID)InterlockedOr(&Disp->Recover.RecoverReq, Bit);
  }
  switch (Action) {
    case RKG_DISP_RECOVER_START:
      (VOID)InterlockedOr(&Disp->Recover.RecoverReapply, Bit);
      if (*Left < RKG_DISP_RECOVER_UNPLUG_TICKS) {
        *Left = RKG_DISP_RECOVER_UNPLUG_TICKS;
      }
      if (Hidden != 0u) {
        GpuLog('W', RKG_DISP_LOG_HPD " port %lu: target %lu still has no source %llu ms after the failed commit (source "
               "%lu feeds it in the driver's record, but the os made that source invisible and did not show it again: "
               "the os dropped the failed path without another call): port %lu reads as unplugged for %u ms, then "
               "follows its real hpd again; the os applies its saved configuration when the display comes back", Port,
               Port, (ULONGLONG)Since, Feed, Port, (UINT)RKG_DISP_RECOVER_UNPLUG_MS);
      } else {
        GpuLog('W', RKG_DISP_LOG_HPD " port %lu: target %lu still has no source %llu ms after the failed commit (the os "
               "left it without paths): port %lu reads as unplugged for %u ms, then follows its real hpd again; the os "
               "applies its saved configuration when the display comes back", Port, Port, (ULONGLONG)Since, Port,
               (UINT)RKG_DISP_RECOVER_UNPLUG_MS);
      }
      return TRUE;
    case RKG_DISP_RECOVER_IN_TOPO:
      GpuLog('I', RKG_DISP_LOG_HPD " port %lu: target %lu has source %lu again %llu ms after the failed commit (the "
             "source is visible): no recovery", Port, Port, Feed, (ULONGLONG)Since);
      return FALSE;
    default:
      GpuLog('I', RKG_DISP_LOG_HPD " port %lu: reported unplugged %llu ms after the failed commit: no recovery (the os "
             "applies its saved configuration when it is plugged)", Port, (ULONGLONG)Since);
      return FALSE;
  }
}

// ---- 第二个口的 HPD 脉冲 ------------------------------------------------------------------------------------------
// 规则（两档，判据是 dispout_hpd.h 的 RkgDispCalcHpdPulseStep；无参考，依据见那里）：去抖后的低电平在
// RKG_DISP_HPD_PULSE_MS 内回到高，按"EDID 可能变了"重读比对（RkgDispHpdEdidRecheck）；超过阈值按拔掉上报。
// 记录只有热插拔线程读写，放线程栈上（RkgDispHpdThread 的局部量），不进 RKG_DISP、不加锁。时刻都是
// KeQueryInterruptTime 的 100 ns。
typedef struct _RKG_DISP_HPD_PULSE {
  ULONG64 LowSince100ns;   // 原始电平变低的时刻；0 = 当前不是低
  ULONG   LastLowMs;       // 最近一次低电平的时长（原始电平回到高时算）
  ULONG   Pending;         // 1 = 去抖后已是低、还没超过阈值，拔掉处置压着
  ULONG   Ignored;         // 已忽略的脉冲数
  ULONG   IgnoreLogged;    // 1 = 已写过"脉冲忽略"那一行（之后只计数）
  ULONG   SkipLogged;      // 1 = 已写过"缓存为空、没得比对"那一行
  ULONG   FailSeen[8];     // EDID 重读失败写过的状态码（同一状态码只写第一次；8 个之后不再写，DDC 那侧的失败行照旧）
  ULONG   FailSeenN;       // FailSeen 里的个数
} RKG_DISP_HPD_PULSE;

// 这一拍低电平有多长：原始电平还低着时算到这一拍，已经回到高时取最近一次的时长。
static ULONG
RkgDispHpdPulseLowMs (const RKG_DISP_HPD_PULSE *P, ULONG64 Now)
{
  if (P->LowSince100ns != 0u) {
    return (ULONG)RkgDispCalcQpcAgeMs(P->LowSince100ns, Now);
  }
  return P->LastLowMs;
}

// 被忽略的短拉低回到高之后，重读一次 EDID 与缓存逐字节比对（比对本体是 dispout_hpd.h 的 RkgDispCalcHpdEdidSame）。
// 显示器用一次短拉低通知"EDID 变了"时在这里发现：相同只写一行 I；不同按一次拔插处理——报断开、换缓存、报接上，
// 差异行写出第一个不同字节的位置与两边的值。缓存为空（EdidValid = 0）时没有可比对的那一份，不读，写一次原因。
// 读经 dispout_mode.c 的 RkgDispPort1EdidRead：口开着时直接读，口关着时让 PHY1 锁相给出链路时钟再读，读完撤回；
// 读成功时新的一份已在 Disp->Lock 里换进缓存（比对用的是留底的旧缓存与读后的缓存）；读失败时缓存不动，这里按
// 状态码去重写一行 W（FailSeen）。只归热插拔线程调，PASSIVE，调用处不持任何锁。
static VOID
RkgDispHpdEdidRecheck (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG LowMs, RKG_DISP_HPD_PULSE *P)
{
  uint8_t  Old[RKG_DISP_EDID_MAX];
  uint8_t  New[RKG_DISP_EDID_MAX];
  uint32_t OldLen;
  uint32_t NewLen;
  uint32_t Valid;
  uint32_t Idx = 0;
  uint32_t OldVal = 0;
  uint32_t NewVal = 0;
  uint32_t Same;
  uint32_t k;
  BOOLEAN  Seen;
  NTSTATUS St;
  PCSTR    Why = NULL;

  RkgLockAcquire(&Disp->Lock);
  Valid = Disp->Tgt[RKG_DISP_PORT1].EdidValid;
  OldLen = Disp->Tgt[RKG_DISP_PORT1].EdidLen;
  if (OldLen > RKG_DISP_EDID_MAX) {
    OldLen = RKG_DISP_EDID_MAX;            // 防御：缓存长度越界按上限拷，比对不受影响
  }
  if (Valid != 0u) {
    RtlCopyMemory(Old, Disp->Tgt[RKG_DISP_PORT1].Edid, OldLen);
  }
  RkgLockRelease(&Disp->Lock);

  if (Valid == 0u || OldLen == 0u) {
    if (P->SkipLogged == 0u) {
      P->SkipLogged = 1u;
      GpuLog('I', RKG_DISP_LOG_HPD " port 1: no edid re-read after the ignored %lu ms pulse: the cache is empty "
             "(edid valid %lu, %lu byte(s)), nothing to compare; the next connect reads it", LowMs, Valid, OldLen);
    }
    return;
  }
  St = RkgDispPort1EdidRead(Disp, &Why);
  if (!NT_SUCCESS(St)) {
    Seen = FALSE;
    for (k = 0u; k < P->FailSeenN && k < (uint32_t)(sizeof(P->FailSeen) / sizeof(P->FailSeen[0])); k++) {
      if (P->FailSeen[k] == (ULONG)St) {
        Seen = TRUE;
      }
    }
    if (!Seen && P->FailSeenN < (ULONG)(sizeof(P->FailSeen) / sizeof(P->FailSeen[0]))) {
      P->FailSeen[P->FailSeenN++] = (ULONG)St;
      GpuLog('W', RKG_DISP_LOG_HPD " port 1: the edid re-read after the ignored %lu ms pulse failed (%s, status "
             "0x%08x): the cache is kept (edid valid %lu, %lu byte(s)), nothing reported", LowMs,
             (Why != NULL) ? Why : "unknown step", (ULONG)St, Valid, OldLen);
    }
    return;
  }

  // 读成功：取回缓存里换上的那一份（EdidTestPort1 若开着，替换入口在这一步之后已把它顶进去，比对的是顶过的那份）。
  RkgLockAcquire(&Disp->Lock);
  NewLen = Disp->Tgt[RKG_DISP_PORT1].EdidLen;
  if (NewLen > RKG_DISP_EDID_MAX) {
    NewLen = RKG_DISP_EDID_MAX;
  }
  RtlCopyMemory(New, Disp->Tgt[RKG_DISP_PORT1].Edid, NewLen);
  RkgLockRelease(&Disp->Lock);

  Same = RkgDispCalcHpdEdidSame(Old, OldLen, New, NewLen, &Idx, &OldVal, &NewVal);
  if (Same != 0u) {
    GpuLog('I', RKG_DISP_LOG_HPD " port 1: the edid re-read after the ignored %lu ms pulse is identical to the cache "
           "(%u byte(s)): no report, the output and the connection are kept", LowMs, NewLen);
    return;
  }
  if (OldVal != RKG_DISP_HPD_EDID_NO_BYTE && NewVal != RKG_DISP_HPD_EDID_NO_BYTE) {
    GpuLog('W', RKG_DISP_LOG_HPD " port 1: the edid re-read after the ignored %lu ms pulse differs from the cache at "
           "byte %u (cached 0x%02x, read 0x%02x; %u byte(s) cached, %u byte(s) read): the read edid replaces the "
           "cache, reported as one disconnect and connect", LowMs, Idx, OldVal, NewVal, OldLen, NewLen);
  } else {
    GpuLog('W', RKG_DISP_LOG_HPD " port 1: the edid re-read after the ignored %lu ms pulse differs from the cache at "
           "byte %u (%s has no byte there; %u byte(s) cached, %u byte(s) read): the read edid replaces the cache, "
           "reported as one disconnect and connect", LowMs, Idx,
           (OldLen < NewLen) ? "the cache" : "the re-read", OldLen, NewLen);
  }

  // 报断开 → 报接上（换缓存已由读入口完成）。连接态跟着每次报告走，QueryChildStatus 与报告同一口径；输出与后续的
  // 换模式由系统驱动：断开让系统把目标 1 移出拓扑（提交路径关第二个口），接上让系统重新枚举并按新 EDID 提交。
  RkgLockAcquire(&Disp->Lock);
  Disp->Tgt[RKG_DISP_PORT1].Connected = 0;
  RkgLockRelease(&Disp->Lock);
  if (RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, 0)) {
    GpuLog('I', RKG_DISP_LOG_HPD " child 1 reported disconnected (the edid changed during an ignored pulse)");
  }
  RkgLockAcquire(&Disp->Lock);
  Disp->Tgt[RKG_DISP_PORT1].Connected = 1;
  RkgLockRelease(&Disp->Lock);
  (VOID)RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, 1);
  // 音频端点的描述符出自这份缓存，给音频驱动发一次换过缓存之后的状态（与第二个口拔插之后发状态同一个时机）。
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
}

// 开机时第二个口的后台接上：StartDevice 只记了连接态、把锁相与读 EDID 交给线程第一拍（RkgDispHpdStart 之后由
// RkgDispHpdPort1BootConnect 调）。前提复检（含 hdmi1 遗留使能的收尾）→ PHY1 锁相 → 关着读 EDID，做法与热插拔接上
// 同一份（RkgDispPort1Connect）。读完（成功或失败）都清"还没读完"并置事件（系统的描述符查询据此返回），再经连接变化
// 队列报一次连接态；这一读期间显示器被拔掉时不报已连接。用时从 StartDevice 记连接态那一刻算起。只有线程调，PASSIVE，
// 调用处不持锁。
static VOID
RkgDispHpdPort1BootConnect (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG SocStatus1, ULONG TestMask)
{
  PCSTR   Why = NULL;
  ULONG64 Start100ns = Disp->Port1.Port1BootStart100ns;
  ULONG64 ElapsedMs;
  ULONG   Masked;
  ULONG   SocNow;
  ULONG   Reported;
  ULONG   EdidLen;
  ULONG   EdidValid;
  BOOLEAN Ok;

  Masked = RkgDispCalcHpdMasked((SocStatus1 >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u, TestMask, RKG_DISP_PORT1);
  if (Masked == 0u) {
    // 这一拍按低（显示器没接，或 HdmiTestMask bit1 把它读低）：不锁相、不读 EDID，报未接；之后接上由常规的接上处置做。
    RkgLockAcquire(&Disp->Lock);
    Disp->Tgt[RKG_DISP_PORT1].Connected = 0;
    RkgLockRelease(&Disp->Lock);
    RkgDispPort1EdidEnd(Disp, FALSE);
    GpuLog('I', RKG_DISP_LOG_HPD " port 1 boot connect skipped: hpd reads low; no phy1 lock and no edid read, child 1 "
           "reported disconnected; the next hpd rise connects it");
    (VOID)RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, 0u);
    RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
    return;
  }
  Ok = RkgDispPort1Connect(Disp, &Why);
  // 读 EDID 要几十到几百毫秒：这一段里显示器可能被拔掉，而上游的接上入口在 EDID 读失败时也记连接态。按读完那一刻的 HPD
  // 改正，拔掉的线不报成已连接（去抖之后由本线程报断开）。
  SocNow = READ_REGISTER_ULONG((PULONG)((PUCHAR)Disp->Hpd.HpdVa + RKG_DISP_SYS_GRF_SOC_STATUS1_OFF));
  if (RkgDispCalcHpdMasked((SocNow >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u, TestMask, RKG_DISP_PORT1) == 0u) {
    RkgLockAcquire(&Disp->Lock);
    Disp->Tgt[RKG_DISP_PORT1].Connected = 0;
    RkgLockRelease(&Disp->Lock);
    Ok = FALSE;
    Why = "hpd dropped while the edid was read";
  }
  RkgDispPort1EdidEnd(Disp, Ok);
  RkgLockAcquire(&Disp->Lock);
  Reported = Disp->Tgt[RKG_DISP_PORT1].Connected;
  EdidLen = Disp->Tgt[RKG_DISP_PORT1].EdidLen;
  EdidValid = Disp->Tgt[RKG_DISP_PORT1].EdidValid;
  RkgLockRelease(&Disp->Lock);
  ElapsedMs = RkgDispCalcQpcAgeMs(Start100ns, GpuNow100ns());
  GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_HPD " port 1 boot connect: %s in %llu ms (edid %lu byte(s), valid %lu); child 1 "
         "reported %lu, the os commit lights the port", (Why != NULL) ? Why : "edid read ok", ElapsedMs, EdidLen, EdidValid,
         Reported);
  RkgDispPortReadyNote(Disp, RKG_DISP_PORT1, FALSE, Start100ns, RKGPU_DISP_READY_STEP_APPLY,
                       (Why != NULL) ? Why : "connected, waiting for the os commit");
  (VOID)RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, Reported);
  RkgDispAudioStatusSync(Disp, RKG_DISP_PORT1);
}

// 第二个口这一拍的处置：原始低电平计时、去抖（RkgDispHpdDebStepN，两个方向各 2 个采样）与两档脉冲规则
// （RkgDispCalcHpdPulseStep）。Sample 是掩码后的电平。Sim 非 0 表示这一拍按低是提交失败之后的恢复造成的
// （调用方传这一拍减完之前的剩余拍数，非 0 即算）：报出的拔掉不能解除恢复挂起。只有热插拔线程调，PASSIVE。
static VOID
RkgDispHpdPort1Tick (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG SocStatus1, int Sample, uint32_t Sim,
                     RKG_DISP_HPD_PULSE *P)
{
  ULONG64  Now = GpuNow100ns();
  uint32_t Step;
  ULONG    LowMs;
  int      Changed;

  // 原始低电平的起止。脉冲时长从这里算，不从去抖后的稳定态算：去抖要两个采样，晚 500 ms。
  if (Sample == 0) {
    if (P->LowSince100ns == 0u) {
      P->LowSince100ns = Now;
    }
  } else if (P->LowSince100ns != 0u) {
    P->LastLowMs = (ULONG)RkgDispCalcQpcAgeMs(P->LowSince100ns, Now);
    P->LowSince100ns = 0u;
  }

  Changed = RkgDispHpdDebStepN(&Disp->Hpd.HpdDeb, Sample, RKG_DISP_HPD_PORT1_SAMPLES, RKG_DISP_HPD_PORT1_SAMPLES);
  if (Changed >= 0) {
    LowMs = RkgDispHpdPulseLowMs(P, Now);
    Step = RkgDispCalcHpdPulseStep((uint32_t)Changed, LowMs, P->Pending);
    switch (Step) {
      case RKG_DISP_HPD_PULSE_DEFER:
        P->Pending = 1;                    // 低电平还没到阈值：先不关输出、不清缓存、不报告，下一拍再看
        break;
      case RKG_DISP_HPD_PULSE_IGNORE:
        // 阈值内回到高：输出、EDID 缓存与报给系统的连接态都不动；按"EDID 可能变了"重读比对。显示器若因这次拉低
        // 丢了 SCDC 的配置位，由每秒一拍的 SCDC 守护按现有规则重写。
        P->Pending = 0;
        P->Ignored++;
        if (P->IgnoreLogged == 0u) {
          P->IgnoreLogged = 1u;
          GpuLog('I', RKG_DISP_LOG_HPD " port 1 hpd pulse %lu ms ignored (at most %u ms): no output change, no edid "
                 "clear, no report; the edid is read again and compared; further pulses are counted only", LowMs,
                 (UINT)RKG_DISP_HPD_PULSE_MS);
        }
        RkgDispHpdEdidRecheck(Dev, Disp, LowMs, P);
        break;
      case RKG_DISP_HPD_PULSE_REPLUG:
        // 压着的一段在回到高这一拍才知道超过了阈值：先按拔掉上报，再按接上。
        P->Pending = 0;
        GpuLog('I', RKG_DISP_LOG_HPD " port 1 hpd high again after a %lu ms low (over %u ms): handled as an unplug "
               "and a connect", LowMs, (UINT)RKG_DISP_HPD_PULSE_MS);
        RkgDispHpdChange(Dev, Disp, SocStatus1, 0);
        if (Sim == 0u) {
          RkgDispHpdClearHold(Disp, RKG_DISP_PORT1, "a hpd pulse longer than the threshold");
        }
        RkgDispHpdChange(Dev, Disp, SocStatus1, 1);
        break;
      default:
        // CONNECT 或 UNPLUG（UNPLUG 只在阈值为 0 的边界上从这里出；常规的拔掉由下面压着的一段报出）
        P->Pending = 0;
        RkgDispHpdChange(Dev, Disp, SocStatus1, Changed);
        if (Changed == 0 && Sim == 0u) {
          RkgDispHpdClearHold(Disp, RKG_DISP_PORT1, NULL);
        }
        break;
    }
  }

  // 低电平压着的一段：每拍看有没有超过阈值，超过就按拔掉处理并上报（因此比去抖晚到 2 s）。
  if (P->Pending != 0u && Disp->Hpd.HpdDeb.Stable == 0) {
    LowMs = RkgDispHpdPulseLowMs(P, Now);
    if (RkgDispCalcHpdPulseStep(0u, LowMs, 1u) == RKG_DISP_HPD_PULSE_UNPLUG) {
      P->Pending = 0;
      RkgDispHpdChange(Dev, Disp, SocStatus1, 0);
      if (Sim == 0u) {
        RkgDispHpdClearHold(Disp, RKG_DISP_PORT1, NULL);
      }
    }
  }
}

// 第二个口换模式全部失败之后登记的断开（RkgDispPort1SetMode 登记），这一拍的处置由 RkgDispCalcPort1DiscAct 定；做法与
// 依据见 dispout_hpd.h 的待报断开一节。FakeLeft1 = 恢复按拔掉读的剩余拍数（这一拍减完之后）。清登记用比较交换，只清读到
// 的那个计数：读完之后提交又登记了一次时留到下一拍。上报在锁外。只有热插拔线程调，PASSIVE，调用方不持锁。
static VOID
RkgDispHpdPort1PendingDisc (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG FakeLeft1)
{
  LONG     Pending = InterlockedCompareExchange(&Disp->Port1.Port1DiscPending, 0, 0);
  LONG64   Then;
  ULONG64  Age;
  ULONG    Connected;
  ULONG    Hold;
  LONG     Armed;
  uint32_t Act;

  if (Pending == 0) {
    return;
  }
  Then = InterlockedCompareExchange64(&Disp->Port1.Port1DiscTime, 0, 0);
  Age = RkgDispCalcQpcAgeMs((uint64_t)Then, GpuNow100ns());
  RkgLockAcquire(&Disp->Lock);
  Connected = Disp->Tgt[RKG_DISP_PORT1].Connected;
  RkgLockRelease(&Disp->Lock);
  Armed = InterlockedCompareExchange(&Disp->Recover.RecoverReq, 0, 0) & (LONG)RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  Act = RkgDispCalcPort1DiscAct(1u, (Age > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Age,
                                (InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) != 0) ? 1u : 0u,
                                (Armed != 0) ? 1u : 0u, (FakeLeft1 != 0u) ? 1u : 0u,
                                (Disp->Hpd.HpdDeb.Stable == 1) ? 1u : 0u, (Connected != 0u) ? 1u : 0u);
  if (Act != RKG_DISP_P1DISC_DROP && Act != RKG_DISP_P1DISC_REPORT) {
    return;
  }
  if (InterlockedCompareExchange(&Disp->Port1.Port1DiscPending, 0, Pending) != Pending) {
    return;                                      // 读完之后又登记了一次（或拔插处置已清掉）：下一拍按新的登记判
  }
  if (Act == RKG_DISP_P1DISC_DROP) {
    GpuLog('I', RKG_DISP_LOG_HPD " port 1: the queued disconnect of child 1 is dropped after %llu ms: Tgt[1].Connected is "
           "1 again (a later commit lit port 1, or a connect was reported)", (ULONGLONG)Age);
    return;
  }
  Hold = (ULONG)InterlockedCompareExchange(&Disp->Recover.RecoverHold, 0, 0);
  RkgDispCchgSourceHint = "port1 mode change failure";
  if (RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, 0u)) {
    GpuLog('I', RKG_DISP_LOG_HPD " child 1 reported disconnected %llu ms after the port 1 mode change and every retry "
           "failed (port 1 off, Tgt[1].Connected 0, hpd high; no commit-fail recovery is armed or running for port 1, "
           "RecoverHold 0x%lx); child 1 is reported connected again when port 1 is unplugged and plugged",
           (ULONGLONG)Age, Hold);
  }
}

// 轮询线程本体。Context = Dev。退出路径只有停止事件置位（PsTerminateSystemThread 收尾）。
// 轮询周期用等待的超时参数给（相对 250 ms），线程栈上不放任何内核对象。
_Function_class_(KSTART_ROUTINE)
static VOID
RkgDispHpdThread (PVOID Context)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)Context;
  PRKG_DISP            Disp;
  LARGE_INTEGER        Interval;
  NTSTATUS             Wait;
  PVOID                WaitEvents[RKG_DISP_HPD_WAIT_OBJECTS]; // 0 = 停止事件（优先），1 = 连接器状态变化，2 = 第一个口延迟断开上报，
                                                              // 3 = 系统的轮询请求（DxgkDdiDisplayDetectControl 的 POLLONE/POLLALL）
  ULONG                WaitCount;
  BOOLEAN              PollTick;                  // 这一拍由系统的轮询请求唤醒：拍末写一行核对（RkgDispHpdCchgPollNote）
  ULONG                Tick = 0;                  // 守护的节拍：每 RKG_DISP_HPD_WATCH_TICKS 次轮询一拍
  ULONG                Ports;                     // 这条线程采哪几个口（Start 在建线程之前写好，线程存活期间不变）
  ULONG                FakeLeft = 0;              // 第一个口按拔掉读还剩几拍（只有线程读写）
  ULONG                FakeRecover = 0;           // FakeLeft 是谁置的：1 = 提交失败之后的恢复，0 = HdmiTestMask bit0
  ULONG                FakeLeft1 = 0;             // 第二个口按拔掉读还剩几拍（只有提交失败之后的恢复置它）
  RKG_DISP_HPD_WATCH   Watch;                     // 第二个口的一拍记录
  RKG_DISP_HPD_WATCH   WatchP0;                   // 第一个口的一拍记录（Port0ScdcWatch 放行时才用）
  RKG_DISP_HPD_PULSE   Pulse1;                    // 第二个口的 HPD 脉冲记录（只有线程读写）
  RKG_DISP_DP_SNAP     DpPrev;                    // 目标 2 的上一次连接器快照（只有线程读写；初值全 0）
  RKG_DISP_DP_WATCH    DpWatch;                   // 目标 2 的链路守护记录（只有线程读写）

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    PsTerminateSystemThread(STATUS_SUCCESS);
    return;
  }
  Ports = Disp->Hpd.HpdPorts;
  RtlZeroMemory(&Watch, sizeof(Watch));
  RtlZeroMemory(&WatchP0, sizeof(WatchP0));
  RtlZeroMemory(&Pulse1, sizeof(Pulse1));
  RtlZeroMemory(&DpPrev, sizeof(DpPrev));
  // 链路守护的起点取建线程的时刻：训练在之后某时通过时，第一拍就落在"距上次超过 1 s"，接上后立即读一次链路状态。
  RtlZeroMemory(&DpWatch, sizeof(DpWatch));
  DpWatch.Last100ns = GpuNow100ns();
  // 等待对象个数不能超过 MAXIMUM_WAIT_OBJECTS（64，KeWaitForMultipleObjects 的上限）。超过 THREAD_WAIT_OBJECTS
  // （3，每个线程内置的等待块数）时，最后一个参数 WaitBlockArray 必须给调用者自己的等待块数组；传 NULL 时内核以
  // MAXIMUM_WAIT_OBJECTS_EXCEEDED（0xC）蓝屏（开发板实测：0xC，四个参数均为 0）。
  // [SDK: km/wdm.h 的 KeWaitForMultipleObjects、MAXIMUM_WAIT_OBJECTS]
  // 这里有四个对象，用 Disp->ConnChg.HpdWaitBlocks（非分页池，只有本线程使用），等待对象数组与等待块数组必须等长。
  C_ASSERT(RKG_DISP_HPD_WAIT_OBJECTS <= MAXIMUM_WAIT_OBJECTS);
  C_ASSERT(RTL_NUMBER_OF(WaitEvents) == RKG_DISP_HPD_WAIT_OBJECTS);
  C_ASSERT(RTL_NUMBER_OF(((PRKG_DISP)0)->ConnChg.HpdWaitBlocks) == RKG_DISP_HPD_WAIT_OBJECTS);
  Interval.QuadPart = -(LONGLONG)RKG_DISP_HPD_POLL_MS * 10000;   // 负值 = 相对时间，单位 100 ns
  WaitEvents[0] = &Disp->Hpd.HpdStopEvent;
  WaitEvents[1] = &Disp->DpTgt.DpWakeEvent;
  WaitEvents[2] = &Disp->Port0Disc.Port0DiscEvent;
  WaitEvents[3] = &Disp->ConnChg.HpdPollEvent;
  WaitCount = RKG_DISP_HPD_WAIT_OBJECTS;

  for (;;) {
    // 最多四个事件一起等待：停止事件优先（同时置位时按数组顺序返回停止）。Port0DiscEvent 唤醒时仅排空第一个口上电失败
    // 的断开上报，不推进 250 ms 轮询节拍；连接器的状态变化与系统的轮询请求让这一拍提前开始，无事件时保持每 250 ms 一拍。
    Wait = KeWaitForMultipleObjects(WaitCount, WaitEvents, WaitAny, Executive, KernelMode, FALSE, &Interval, Disp->ConnChg.HpdWaitBlocks);
    PollTick = FALSE;
    if (Wait != STATUS_TIMEOUT) {
      if (Wait == STATUS_WAIT_2) {
        KeClearEvent(&Disp->Port0Disc.Port0DiscEvent);
        RkgDispHpdDrainPort0PowerDisc(Dev, Disp, RKG_DISP_P0DISC_CTX_HPD_THREAD);
        continue;
      }
      if (Wait == STATUS_WAIT_3) {
        // 系统要求轮询：清掉请求，这一拍仍然走到下面的采样（去抖照旧），不等 250 ms。
        KeClearEvent(&Disp->ConnChg.HpdPollEvent);
        (VOID)InterlockedExchange(&Disp->ConnChg.CchgPollReq, 0);
        PollTick = TRUE;
      } else if (Wait != STATUS_WAIT_1) {
        // STATUS_WAIT_0 = 停止事件置位。KernelMode、不可警报的等待只会回 WAIT_0～WAIT_3 与 TIMEOUT；
        // 其它值也按退出处理（宁可停止轮询，不空转）。
        break;
      } else {
        // 连接器的事件是通知型：清掉它，下一拍仍然按超时等。事件在处置期间再次置位时下一轮立即醒来。
        KeClearEvent(&Disp->DpTgt.DpWakeEvent);
      }
    }
    if (InterlockedCompareExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0, 0) != 0 &&
        InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) == 0) {
      KeClearEvent(&Disp->Port0Disc.Port0DiscEvent);
      RkgDispHpdDrainPort0PowerDisc(Dev, Disp, RKG_DISP_P0DISC_CTX_HPD_THREAD);
    }
    if (Disp->Hpd.HpdVa == NULL) {
      break;                                                     // 防御：映射被异常清掉就不再读
    }
    {
      ULONG SocStatus1 = READ_REGISTER_ULONG((PULONG)((PUCHAR)Disp->Hpd.HpdVa + RKG_DISP_SYS_GRF_SOC_STATUS1_OFF));
      ULONG MaskOld = 0;
      ULONG MaskNew = (ULONG)InterlockedCompareExchange(&Disp->Test.HdmiTestMask, 0, 0);
      ULONG Rising0 = 0;
      int   Sample;
      int   Changed;

      // 与守护同一节拍（每 RKG_DISP_HPD_WATCH_TICKS 次轮询一次）重读 HdmiTestMask：值变了由
      // RkgDispHpdRefreshTestMask 记一行，bit9 的上升沿在这里清一次显示器的 SCDC（点亮与换模式那两路进来时
      // 已经持着 Disp->Lock，边沿只归这条线程）。放在采样之前，所以这一拍的采样用的就是刚读到的掩码：
      // 改开关到被采样最多差一次轮询。bit0 的上升沿（模拟第一个口拔掉）也在这里取。
      if (Tick == 0u) {
        MaskNew = RkgDispHpdRefreshTestMask(Disp, &MaskOld);
        // 同一拍重读拒绝路径注入开关：翻页在任意 IRQL 运行，只有这条 PASSIVE 线程能读注册表。值变了由 Refresh 清掉
        // "已命中一次"的记录并写一行，下一次翻页按新值。
        (VOID)RkgDispFlipRejectOnceRefresh(Disp);
        if ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u &&
            RkgDispCalcTestBitRising(MaskOld, MaskNew, RKG_DISP_HDMI_TEST_BIT_SCDC_CLEAR) != 0u) {
          RkgDispHpdTestClearSinkScdc(Disp, SocStatus1, MaskOld, MaskNew);
        }
        if ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) {
          Rising0 = RkgDispCalcTestBitRising(MaskOld, MaskNew, RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG);
        }
      }
      // 开机时第二个口的接上与读 EDID（StartDevice 只记了连接态）：线程第一拍做一次，系统的描述符查询在这期间等这一次读完
      // （RkgDispPort1EdidWait）。放在采样与去抖之前：接上之后本拍照常采样，去抖已是"接上"，不重复处置；HPD 掩码用刚才
      // 刷新过的那一份。
      if (InterlockedExchange(&Disp->Port1.Port1BootConnect, 0) != 0) {
        RkgDispHpdPort1BootConnect(Dev, Disp, SocStatus1, MaskNew);
      }
      // 采样取掩码后的电平（纯函数 RkgDispCalcHpdMasked，与开机播种、上电前提核对同一份判据）：bit1 置位时
      // 端口 1 按低读。这个掩码对端口 0 一律原样回；端口 0 的模拟拔掉另走 bit0 的上升沿（下一段）。
      // 提交失败之后的恢复（RkgDispHpdRecoverPort）按拔掉读的那几拍也在这里压低：倒数与第一个口用同一个纯函数
      // （Rising 传 0 时只数剩余拍数），去抖与报告照真拔线走。
      if ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u) {
        uint32_t Masked1 = RkgDispCalcHpdMasked((SocStatus1 >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u, MaskNew,
                                                RKG_DISP_PORT1);
        uint32_t Next1 = 0u;
        uint32_t Before = 0u;                    // 这一拍减完之前的剩余拍数：Sim 要按它判

        (VOID)RkgDispHpdRecoverPort(Disp, RKG_DISP_PORT1, Disp->Hpd.HpdDeb.Stable, &FakeLeft1);
        Before = FakeLeft1;
        Sample = (int)RkgDispCalcPort0Sample(Masked1, 0u, FakeLeft1, &Next1);
        if (FakeLeft1 != 0u && Next1 == 0u) {
          GpuLog('I', RKG_DISP_LOG_HPD " port 1: the simulated unplug of the commit-fail recovery is over, port 1 "
                 "follows its hpd (%u) again", (UINT)Masked1);
        }
        FakeLeft1 = Next1;
        // 稳定态变化过两档脉冲规则：不超过 2000 ms 的低电平回到高时重读 EDID 比对，超过的按拔掉上报。
        // 这一拍按低是恢复造成的时候（Before 非 0，倒数最后一拍减到 0 也算），报出的拔掉不解除恢复挂起。
        RkgDispHpdPort1Tick(Dev, Disp, SocStatus1, Sample, (Before != 0u) ? 1u : 0u, &Pulse1);
        RkgDispHpdScdcWatchSeeHpd(&Watch, (SocStatus1 >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u);
        // 换模式全部失败时登记的断开：放在这一拍的拔插处置之后，处置里上报过的登记已被清掉。
        RkgDispHpdPort1PendingDisc(Dev, Disp, FakeLeft1);
      }
      // 第一个口。采样经 RkgDispCalcPort0Sample（bit0 模拟拔掉的那 20 s 按低读，到点自动回到真实电平），
      // 去抖按方向取连续采样数（拔掉 2 s、接上 0.5 s），翻转之后的处置不写寄存器（RkgDispPort0Hotplug）。
      if ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) {
        ULONG    Raw0 = RkgDispCalcHpdLevel(SocStatus1, RKG_DISP_PORT0);
        uint32_t Next = 0u;                      // 纯函数的出参是 uint32_t *
        ULONG    Sample0;

        // 提交失败之后的恢复与 bit0 的上升沿共用一个倒数；同一拍都有时上升沿的 20 s 生效，日志按它写。
        if (RkgDispHpdRecoverPort(Disp, RKG_DISP_PORT0, Disp->Hpd.HpdDeb0.Stable, &FakeLeft)) {
          FakeRecover = 1;
        }
        if (Rising0 != 0u) {
          FakeRecover = 0;
        }
        Sample0 = RkgDispCalcPort0Sample(Raw0, Rising0, FakeLeft, &Next);
        if (Rising0 != 0u) {
          GpuLog('I', RKG_DISP_LOG_HPD " HdmiTestMask 0x%lx -> 0x%lx: port 0 reads as unplugged for %u ms (real hpd %lu), "
                 "then follows its real hpd again without another switch change", MaskOld, MaskNew,
                 (UINT)RKG_DISP_HPD_PORT0_FAKE_MS, Raw0);
        } else if (FakeLeft != 0u && Next == 0u && FakeRecover == 0) {
          GpuLog('I', RKG_DISP_LOG_HPD " HdmiTestMask bit0: the simulated port 0 unplug is over, port 0 follows its real "
                 "hpd (%lu) again", Raw0);
        } else if (FakeLeft != 0u && Next == 0u) {
          GpuLog('I', RKG_DISP_LOG_HPD " port 0: the simulated unplug of the commit-fail recovery is over, port 0 follows "
                 "its real hpd (%lu) again", Raw0);
        }
        FakeLeft = Next;
        RkgDispHpdScdcWatchSeeHpd(&WatchP0, Raw0);
        Changed = RkgDispHpdDebStepN(&Disp->Hpd.HpdDeb0, (int)Sample0, RKG_DISP_HPD_PORT0_ON_SAMPLES,
                                     RKG_DISP_HPD_PORT0_OFF_SAMPLES);
        if (Changed >= 0) {
          RkgDispHpdChangePort0(Dev, Disp, SocStatus1, Changed,
                                (Sample0 == Raw0) ? RKG_DISP_P0LOW_NONE
                                                  : (FakeRecover != 0) ? RKG_DISP_P0LOW_RECOVER
                                                                       : RKG_DISP_P0LOW_TESTMASK);
        }
      }
      // HDR 开着、源待写序号变了的口重写 DRM 信息帧。入口自己持 Disp->Lock，不拿 DdcLock；
      // 每一拍都调，与守护的 4 拍节拍无关。
      (VOID)RkgDispHdmiQpDrmTick(Disp);
      // 守护排在处置之后：翻转那一拍已经改过扰码状态与 EDID 缓存，这一拍读到的输入才是新的那一份。
      // 守护排在测试开关之后：bit9 清掉两位之后，同一拍的守护读到的就是刚被清掉的 0x20（开发板判据里
      // "清 SCDC 的那一行之后 2 s 内出现守护重写的一行"按这个顺序才成立）。
      Tick++;
      if (Tick >= RKG_DISP_HPD_WATCH_TICKS) {
        Tick = 0;
        if ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u) {
          RkgDispHpdScdcWatch(Dev, Disp, RKG_DISP_PORT1, &Watch);
        }
        // 第一个口复用同一份守护。放行仅由 RkgDispCalcPort0ScdcWatch 按 Port0ScdcWatch 判；那一拍要不要真读
        // 真写由 RkgDispCalcScdcWatchStep 按扰码状态拦下。缺省配置（Linkr 快照 148 500 kHz ≤ 340 000 → 状态"关"）
        // 下这一拍取完状态就整拍跳过，对第一个口一次 DDC 事务都不发。
        // 第一个口按断开报的时段不守护——那边没有显示器可读，输出仍然开着，扰码状态可能仍是"开"。
        // 记录清零：接回来的可能是另一台显示器，按新的一段算。
        if (RkgDispCalcPort0ScdcWatch(Disp->FirstPortModeset, Disp->Port0ScdcWatch) != 0u) {
          if (RkgDispPort0Connected(Disp)) {
            RkgDispHpdScdcWatch(Dev, Disp, RKG_DISP_PORT0, &WatchP0);
          } else {
            RkgDispHpdScdcWatchFlush(Disp, RKG_DISP_PORT0, &WatchP0);
            RtlZeroMemory(&WatchP0, sizeof(WatchP0));
          }
        }
      }
      // DPA-OUT-TGT-HPD：目标 2。连接器的状态以快照为准：每拍查一次，与上一拍比较后处置接上、断开与重连；
      // 同一拍按守护记录判要不要读链路状态与重训（训练通过后每 1 s、IRQ_HPD 立即，SinkGone 按断开处置）。
      // 放在本拍末尾：AUX 与读 EDID 可能耗时数百毫秒，不推迟这一拍已经做完的 HPD 采样与 SCDC 守护。
      if ((Ports & RKG_DISP_TGT_BIT_DP) != 0u) {
        RkgDispDpTick(Dev, Disp, &DpPrev, &DpWatch);
      }
      // 系统要求轮询的这一拍：三个来源都采完（目标 2 在上一段）之后写一行核对。
      if (PollTick != FALSE) {
        RkgDispHpdCchgPollNote(Disp);
      }
    }
  }
  // 退出之前写出两个口压着的行（停机时没等到下一拍）：没见到 HPD 变低就按原规则写。
  RkgDispHpdScdcWatchFlush(Disp, RKG_DISP_PORT1, &Watch);
  RkgDispHpdScdcWatchFlush(Disp, RKG_DISP_PORT0, &WatchP0);
  PsTerminateSystemThread(STATUS_SUCCESS);
}

// 读一次 Parameters\Port0Hotplug（缺省 1）。GpuDisplay = 0 时不读、按缺省记（同 FirstPortModeset）；没有这个值时
// 按缺省，类型不对或键打不开同样按缺省，并由 RkgDispReadSwitchKind 写一行原因。写一行取值与来源。PASSIVE。
static ULONG
RkgDispHpdReadPort0Hotplug (PRKG_DISP Disp)
{
  ULONG FromRegistry = 0;
  ULONG On;

  On = RkgDispReadSwitchKind(Disp->GpuDisplay, RKG_DISP_REG_PORT0_HOTPLUG, RKG_DISP_SW_KIND_ONOFF,
                             RKG_DISP_DEF_PORT0_HOTPLUG, &FromRegistry);
  GpuLog('I', RKG_DISP_LOG_HPD " Port0Hotplug %lu (%s): %s", On, (FromRegistry != 0) ? "registry" : "default",
         (On != 0) ? "port 0 hpd (sys_grf+0x384 bit16) is polled, plug and unplug are reported to the os as child 0, "
                     "the edid is read again on plug; port 0 keeps its output when unplugged"
                   : "child 0 is reported connected all the time and port 0 hpd is not polled");
  return On;
}

// StartDevice 成功路径的显示接线里调（RkgDispStart）：端口 1 在 PortMask 里、或 Port0Hotplug = 1 要采端口 0 时起线程，
// 不管 HPD 现在是高还是低。顺序：读开关 → 只读映射 → 按开机电平播种去抖（端口 0 另写好连接态初值）→ 建线程。
// 失败只记 'E' 并回退已分配的东西，不使 StartDevice 失败；HpdPorts 清 0，子设备 0 退回恒连接。PASSIVE。
_Use_decl_annotations_
VOID
RkgDispHpdStart (PGPU_DEVICE Dev)
{
  PRKG_DISP         Disp;
  PHYSICAL_ADDRESS  Pa;
  HANDLE            Handle = NULL;
  OBJECT_ATTRIBUTES Oa;
  NTSTATUS          Status;
  ULONG             SocStatus1;
  ULONG             TestMask;
  ULONG             Ports;
  int               Initial = -1;                 // 端口 1 的开机电平（-1 = 不采端口 1）
  int               Initial0 = -1;                // 端口 0 的开机电平（-1 = 不采端口 0）

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;                                        // 开关不设（Disp 为 NULL）：不访问硬件、不打日志
  }
  if (Disp->GpuDisplay == 0 || Disp->PortMask == 0) {
    return;                                        // 没有显示口：不读开关、不访问硬件
  }
  if (Disp->Port0Disc.Port0DiscStarted == 0u) {
    KIRQL OldIrql;

    // 必须在 Ports == 0 或映射/建线程失败的早退分支之前清除 HpdStopEvent 与 Port0DiscEvent，
    // 否则无线程回退到工作项模式经历 Stop -> Start 后 HpdStopEvent 仍保持 signaled，会击穿
    // RkgDispHpdDrainPort0PowerDisc 的 PowerDdiInFlight 等待循环与 10 ms 收尾窗口。
    KeClearEvent(&Disp->Hpd.HpdStopEvent);
    KeClearEvent(&Disp->Port0Disc.Port0DiscEvent);
    KeClearEvent(&Disp->ConnChg.HpdPollEvent);
    (VOID)InterlockedExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0);
    // 停止时置上的"不再入队"与轮询请求在这里清回：同一次适配器重启（Stop -> Start）之后连接变化队列仍然工作。
    (VOID)InterlockedExchange(&Disp->ConnChg.CchgStopped, 0);
    (VOID)InterlockedExchange(&Disp->ConnChg.CchgPollReq, 0);
    KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
    InterlockedExchange(&Disp->Hpd.HpdStop, 0);
    Disp->Port0Disc.Port0DiscNoWorkSeen = 0u;
    Disp->Port0Disc.Port0DiscNoWorkCount = 0u;
    KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
    Disp->Port0Disc.Port0DiscStarted = 1u;
  }
  if (Disp->Hpd.HpdThread != NULL || Disp->Hpd.HpdVa != NULL) {
    return;                                        // 已起：重复调是空操作
  }
  // 上一次启动留下的第二个口待报断开不带过来：重启之后第二个口的连接态由启动接线按这时的电平重新记。
  (VOID)InterlockedExchange(&Disp->Port1.Port1DiscPending, 0);
  Disp->Hpd.Port0Hotplug = RkgDispHpdReadPort0Hotplug(Disp);
  Ports = RkgDispCalcHpdPorts(Disp->GpuDisplay, Disp->PortMask, Disp->Hpd.Port0Hotplug);
  if (Ports == 0) {
    return;                                        // Hdmi1Port = 0 且 Port0Hotplug = 0：不起线程
  }

  Pa.QuadPart = (LONGLONG)RKG_DISP_SYS_GRF_PHYS;
  Disp->Hpd.HpdVa = (volatile ULONG *)MmMapIoSpaceEx(Pa, PAGE_SIZE, PAGE_READONLY | PAGE_NOCACHE);
  if (Disp->Hpd.HpdVa == NULL) {
    GpuLog('E', RKG_DISP_LOG_HPD " cannot map sys_grf 0x%016llx (page, read only): child 1 hpd frozen at 0, child 0 "
           "reported connected all the time", (ULONGLONG)RKG_DISP_SYS_GRF_PHYS);
    return;
  }
  // 播种：开机电平即初始稳定态，不通知 OS（开机时已经接上的第二台由 RkgDispStart 读 EDID、记连接态）。
  // 播种的电平也经掩码（与线程的采样、上电前提核对同一份判据）：设了 HdmiTestMask 的 bit1 时，稳定态从"低"
  // 起，第二个口留给下一次"设回 0"的上升沿接上——这条路径就是开发板上"模拟开机时没接"那一步。
  // 不管采哪几个口都先读一次 HdmiTestMask：缓存有了开机时的值，开关开机前就是 1 时线程第一拍看不到 bit0 的上升沿。
  SocStatus1 = READ_REGISTER_ULONG((PULONG)((PUCHAR)Disp->Hpd.HpdVa + RKG_DISP_SYS_GRF_SOC_STATUS1_OFF));
  TestMask = RkgDispHpdTestMask(Disp);
  if ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u) {
    Initial = (int)RkgDispCalcHpdMasked((SocStatus1 >> RKG_DISP_SYS_GRF_HDMI1_HPD_BIT) & 1u, TestMask,
                                        RKG_DISP_PORT1);
    {
      RKG_DISP_HPD_DEB_N Seed1 = RKG_DISP_HPD_DEB_N_INIT;

      (VOID)RkgDispHpdDebStepN(&Seed1, Initial, RKG_DISP_HPD_PORT1_SAMPLES, RKG_DISP_HPD_PORT1_SAMPLES);
      Disp->Hpd.HpdDeb = Seed1;
    }
    // 开机时第二个口已接上（掩码后的 HPD 为高）：连接态先记上——系统的子设备状态查询在启动返回之后就来，而锁相与读
    // EDID 要 155 ms 左右，这两步交给线程第一拍（RkgDispHpdPort1BootConnect）；读完之前到来的描述符查询等这一次读完。
    // 前提核对在启动里没通过时也照样让线程去接（它含 hdmi1 遗留使能的收尾与复检），但这一刻先按未接上报。
    if (Initial != 0) {
      RkgDispPort1EdidBegin(Disp);
      Disp->Port1.Port1BootStart100ns = GpuNow100ns();
      (VOID)InterlockedExchange(&Disp->Port1.Port1BootConnect, 1);
      (VOID)InterlockedExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT1].Connected,
                                (InterlockedCompareExchange(&Disp->Port1.Port1BootReady, 0, 0) != 0) ? 1 : 0);
      GpuLog('I', RKG_DISP_LOG_HPD " port 1 start: hpd high, connection recorded %ld before the edid is read; the hotplug "
             "thread locks phy1 and reads the edid in the background (a descriptor query waits up to %u ms), then reports "
             "child 1 again", (LONG)Disp->Tgt[RKG_DISP_PORT1].Connected, RKG_DISP_PORT1_EDID_WAIT_MS);
    } else {
      (VOID)InterlockedExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT1].Connected, 0);
      GpuLog('I', RKG_DISP_LOG_HPD " port 1 start: hpd low (soc_status1 0x%08lx), child 1 reported disconnected; the "
             "hotplug thread connects it when it goes high", SocStatus1);
    }
  }
  // 端口 0 的连接态初值就是开机电平，写在建线程与系统第一次查子设备之前（此刻还在 StartDevice 里）。
  // 开机没接显示器时从第一次查询起就报断开，系统把主屏放到别的显示器；缓存与模式表按"拔掉"清好，拔着时不访问 DDC。
  if ((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) {
    RKG_DISP_HPD_DEB_N Seed = RKG_DISP_HPD_DEB_N_INIT;

    Initial0 = (int)RkgDispCalcHpdLevel(SocStatus1, RKG_DISP_PORT0);
    (VOID)RkgDispHpdDebStepN(&Seed, Initial0, RKG_DISP_HPD_PORT0_ON_SAMPLES, RKG_DISP_HPD_PORT0_OFF_SAMPLES);
    Disp->Hpd.HpdDeb0 = Seed;
    if (Initial0 != 0) {
      RkgLockAcquire(&Disp->Lock);
      if (InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0) == 0) {
        (VOID)InterlockedExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 1);
        (VOID)InterlockedExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0);
      }
      RkgLockRelease(&Disp->Lock);
    } else {
      RkgDispPort0Hotplug(Disp, 0u);
    }
  }
  Disp->Hpd.HpdInitSocStatus1 = SocStatus1;
  {
    KIRQL OldIrql;

    KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
    InterlockedExchange(&Disp->Hpd.HpdStop, 0);
    KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
  }
  (VOID)InterlockedExchange((volatile LONG *)&Disp->Hpd.HpdPorts, (LONG)Ports); // 线程第一拍之前就要看到；失败的出口都清返回 0

  KeClearEvent(&Disp->Hpd.HpdStopEvent);
  InitializeObjectAttributes(&Oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);   // 内核句柄：不漏进调用进程的句柄表
  Status = PsCreateSystemThread(&Handle, THREAD_ALL_ACCESS, &Oa, NULL, NULL, RkgDispHpdThread, Dev);
  if (!NT_SUCCESS(Status)) {
    (VOID)InterlockedExchange((volatile LONG *)&Disp->Hpd.HpdPorts, 0);
    GpuLog('E', RKG_DISP_LOG_HPD " PsCreateSystemThread failed 0x%08x: child 1 hpd frozen at %d, child 0 reported "
           "connected all the time (soc_status1 0x%08lx)", (ULONG)Status, Initial, SocStatus1);
    // 线程没起：开机这次"等后台读"不会有人做完，置结束让描述符查询立即返回（缓存空着回"没有描述符"）。
    RkgDispPort1EdidEnd(Disp, FALSE);
    MmUnmapIoSpace((PVOID)Disp->Hpd.HpdVa, PAGE_SIZE);
    Disp->Hpd.HpdVa = NULL;
    return;
  }
  {
    PKTHREAD ThreadObj = NULL;
    KIRQL    OldIrql;

    Status = ObReferenceObjectByHandle(Handle, SYNCHRONIZE, *PsThreadType, KernelMode, (PVOID *)&ThreadObj, NULL);
    if (!NT_SUCCESS(Status)) {
      // 叫它退出，并用句柄等它真正退出再解映射（线程只等停止事件（带轮询超时），一置位就退出，不会死锁）。
      KeSetEvent(&Disp->Hpd.HpdStopEvent, IO_NO_INCREMENT, FALSE);
      (VOID)ZwWaitForSingleObject(Handle, FALSE, NULL);
      KeClearEvent(&Disp->Hpd.HpdStopEvent);
      (VOID)InterlockedExchange((volatile LONG *)&Disp->Hpd.HpdPorts, 0);
      GpuLog('E', RKG_DISP_LOG_HPD " ObReferenceObjectByHandle(thread) failed 0x%08x: child 1 hpd frozen at %d, child 0 "
             "reported connected all the time", (ULONG)Status, Initial);
      RkgDispPort1EdidEnd(Disp, FALSE);
      (VOID)ZwClose(Handle);
      MmUnmapIoSpace((PVOID)Disp->Hpd.HpdVa, PAGE_SIZE);
      Disp->Hpd.HpdVa = NULL;
      return;
    }
    KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
    Disp->Hpd.HpdThread = ThreadObj;
    KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
  }
  (VOID)ZwClose(Handle);
  // 第一拍不等到 250 ms 的轮询超时：启动时"第二个口已接上"的接上与读 EDID 等这一次唤醒（线程按超时醒也会做，但系统的
  // 描述符查询可能就在启动返回之后到，早一拍就少等一段）。DpWakeEvent 是通知型、线程醒来时清掉，没有别的语义变化。
  KeSetEvent(&Disp->DpTgt.DpWakeEvent, IO_NO_INCREMENT, FALSE);
  // initial hpd 是 -1 表示这个口不采（Hdmi1Port = 0 或 Port0Hotplug = 0）。
  GpuLog('I', RKG_DISP_LOG_HPD " poll thread started (sys_grf+0x%x every %u ms: port 1 bit%u initial hpd %d, port 0 "
         "bit%u initial hpd %d, debounce %u/%u samples to unplug/plug port 0; soc_status1 0x%08lx)",
         (UINT)RKG_DISP_SYS_GRF_SOC_STATUS1_OFF, (UINT)RKG_DISP_HPD_POLL_MS, (UINT)RKG_DISP_SYS_GRF_HDMI1_HPD_BIT,
         Initial, (UINT)RKG_DISP_SYS_GRF_HDMI0_HPD_BIT, Initial0, (UINT)RKG_DISP_HPD_PORT0_OFF_SAMPLES,
         (UINT)RKG_DISP_HPD_PORT0_ON_SAMPLES, SocStatus1);
}

// StopDevice / RemoveDevice：RkgDispDestroy 的最前面调。顺序：置停止事件 → 等线程对象（= 线程已退出）→
// 放线程对象引用 → 解 SYS_GRF 映射 → 复位去抖状态。已停过时是空操作。PASSIVE。
// 必须先停线程再交还第二个口、解映射：线程会调接上/关输出（拿 Disp->Lock、访问控制器与 PHY 的窗口），
// 线程还在跑就解映射会读到已解除的地址。线程不拿 CtlLock，这里在锁外等它退出，不会死锁。
_Use_decl_annotations_
VOID
RkgDispHpdStop (PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  PKTHREAD  Thread;
  KIRQL     OldIrql;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  // 停止之后不再入队：上报汇口与探测控制的补报都判这一格。队列里没取走的条目随适配器一起丢弃（系统重启适配器时
  // 会再调 ENABLEHPD 按当前连接态补报），轮询请求也不再唤醒线程。这两笔放在早退之前：没起过线程也要落下。
  (VOID)InterlockedExchange(&Disp->ConnChg.CchgStopped, 1);
  (VOID)InterlockedExchange(&Disp->ConnChg.CchgPollReq, 0);
  KeClearEvent(&Disp->ConnChg.HpdPollEvent);
  if (Disp->Hpd.HpdThread == NULL && Disp->Hpd.HpdVa == NULL && Disp->Port0Disc.Port0DiscStarted == 0u) {
    return;                                        // 没起过或已停过：不打日志、不调内核
  }
  KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
  Thread = Disp->Hpd.HpdThread;
  Disp->Hpd.HpdThread = NULL;
  InterlockedExchange(&Disp->Hpd.HpdStop, 1);
  (VOID)InterlockedExchange(&Disp->Port0Disc.Port0PwrDiscPending, 0);
  KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
  KeSetEvent(&Disp->Hpd.HpdStopEvent, IO_NO_INCREMENT, FALSE);
  if (Thread != NULL) {
    KeWaitForSingleObject(Thread, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(Thread);                   // 放掉 Start 里 ObReferenceObjectByHandle 拿的引用
    GpuLog('I', RKG_DISP_LOG_HPD " poll thread stopped (%ld notification(s) total)", Disp->Hpd.HpdNotifies);
  }
  // 开机那次后台读没轮到（线程被停在读之前或读被停止打断）：置结束，等描述符的系统线程立即返回，缓存由 Destroy 清。
  RkgDispPort1EdidEnd(Disp, FALSE);
  // 等待任何在途的延迟断开工作项退出；随后经 Port0DiscLock 加放锁屏障，确保工作项回调中的
  // KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock) 已彻底完成，避免后续释放 Disp 时发生 UAF。
  KeWaitForSingleObject(&Disp->Port0Disc.Port0DiscIdleEvent, Executive, KernelMode, FALSE, NULL);
  KeAcquireSpinLock(&Disp->Port0Disc.Port0DiscLock, &OldIrql);
  KeReleaseSpinLock(&Disp->Port0Disc.Port0DiscLock, OldIrql);
  Disp->Port0Disc.Port0DiscStarted = 0u;
  if (Disp->Hpd.HpdVa != NULL) {
    MmUnmapIoSpace((PVOID)Disp->Hpd.HpdVa, PAGE_SIZE); // 线程已退出，映射没有读者了
    Disp->Hpd.HpdVa = NULL;
  }
  Disp->Hpd.HpdInitSocStatus1 = 0;
  Disp->Hpd.HpdDeb.Stable = -1;
  Disp->Hpd.HpdDeb.Last = -1;
  Disp->Hpd.HpdDeb.Run = 0;
  (VOID)InterlockedExchange((volatile LONG *)&Disp->Hpd.HpdPorts, 0);
  Disp->Hpd.HpdDeb0.Stable = -1;
  Disp->Hpd.HpdDeb0.Last = -1;
  Disp->Hpd.HpdDeb0.Run = 0;
}

// 原子一致地读取决定端口 0 连接态的三项状态量，消除无锁观察撕裂。任意 IRQL，不拿锁。
static VOID
RkgDispPort0ConnSnap (PRKG_DISP Disp, PULONG OutPorts, PULONG OutConn, PULONG OutPwrDisc)
{
  ULONG Ports;
  ULONG Conn;
  ULONG PwrDisc;

  for (;;) {
    Ports = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Hpd.HpdPorts, 0, 0);
    Conn = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0);
    PwrDisc = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0);
    if (Ports == (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Hpd.HpdPorts, 0, 0) &&
        Conn == (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0) &&
        PwrDisc == (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0)) {
      break;
    }
  }
  *OutPorts = Ports;
  *OutConn = Conn;
  *OutPwrDisc = PwrDisc;
}

// 子设备 0（目标 0）对外上报与查询的连接态（判据 RkgDispCalcPort0Connected）。原子一致读取，不拿锁。
_Use_decl_annotations_
BOOLEAN
RkgDispPort0Connected (PRKG_DISP Disp)
{
  ULONG Ports;
  ULONG Conn;
  ULONG PwrDisc;

  RkgDispPort0ConnSnap(Disp, &Ports, &Conn, &PwrDisc);
  return (RkgDispCalcPort0Connected(Ports, Conn, PwrDisc) != 0u) ? TRUE : FALSE;
}

// ---- 0xE03 的连接态 ------------------------------------------------------------------------------------------------

// 重读 Parameters\HpdForceMask。没写这个值时取缺省 0，不记日志；其它读取失败（类型不是 REG_DWORD 等）也按 0，
// 同一个失败码只记一次。取值变化时记一行旧值与新值：两个查询并发时 InterlockedExchange 只让一个看到旧值。
static ULONG
RkgDispHpdReadForceMask (_Inout_ PRKG_DISP Disp)
{
  ULONG    Val = 0;
  NTSTATUS St;
  LONG     Old;

  St = RkgDispReadParam(RKG_DISP_REG_HPD_FORCE_MASK, &Val);
  if (NT_SUCCESS(St) || St == STATUS_OBJECT_NAME_NOT_FOUND) {
    (VOID)InterlockedExchange(&Disp->Hpd.HpdForceBadSt, 0);
  } else if (InterlockedExchange(&Disp->Hpd.HpdForceBadSt, (LONG)St) != (LONG)St) {
    GpuLog('W', RKG_DISP_LOG_HPD " Parameters\\HpdForceMask not readable (0x%08lx; want a REG_DWORD): using 0",
           (ULONG)St);
  }
  if (!NT_SUCCESS(St)) {
    Val = RKG_DISP_DEF_HPD_FORCE_MASK;
  }
  Old = InterlockedExchange(&Disp->HpdForceMask, (LONG)Val);
  if ((ULONG)Old != Val) {
    GpuLog('I', RKG_DISP_LOG_HPD " HpdForceMask 0x%lx -> 0x%lx (%s): escape 0xE03 reports the ports in the mask as "
           "not connected; child devices are unchanged", (ULONG)Old, Val, NT_SUCCESS(St) ? "registry" : "default");
  }
  return Val;
}

// 端口 0 的 HPD 电平（SYS_GRF +0x384 bit16）。每次查询各映射一页、读完就解映射，不借线程的 HpdVa：那个映射只在
// PortMask 含端口 1 时存在，由线程一侧解除。查询约 2 秒一次，映射的开销可以忽略。映射失败时按连接报，与子设备
// 查询对端口 0 恒报连接同一口径；只第一次失败记日志，之后只计数。
static ULONG
RkgDispHpdReadPort0 (_Inout_ PRKG_DISP Disp, _Out_ PULONG SocStatus1)
{
  PHYSICAL_ADDRESS Pa;
  volatile ULONG  *Va;

  *SocStatus1 = 0;
  Pa.QuadPart = (LONGLONG)RKG_DISP_SYS_GRF_PHYS;
  Va = (volatile ULONG *)MmMapIoSpaceEx(Pa, PAGE_SIZE, PAGE_READONLY | PAGE_NOCACHE);
  if (Va == NULL) {
    if (InterlockedIncrement(&Disp->Hpd.Port0HpdMapFails) == 1) {
      GpuLog('W', RKG_DISP_LOG_HPD " escape 0xE03: cannot map sys_grf 0x%016llx (page, read only): port 0 reported "
             "connected without reading its hpd", (ULONGLONG)RKG_DISP_SYS_GRF_PHYS);
    }
    return 1u;
  }
  *SocStatus1 = READ_REGISTER_ULONG((PULONG)((PUCHAR)Va + RKG_DISP_SYS_GRF_SOC_STATUS1_OFF));
  MmUnmapIoSpace((PVOID)Va, PAGE_SIZE);
  // 端口 0 也走同一个纯函数、只是入参是端口 0：判据对端口 0 一律原样回，所以这一位与没有掩码时逐字节相同。
  // 写在这里而不是省略，是为了让"测试开关改不动第一个口的读数"这件事只有一份判据可查（第一个口是远程
  // 验收通道：开发板上按测试开关模拟插拔与模拟开机时没接时，它的画面与远程通道都不能受影响）。
  return RkgDispCalcHpdMasked((*SocStatus1 >> RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) & 1u,
                              RkgDispHpdTestMask(Disp), RKG_DISP_PORT0);
}

// 0xE03 查询时调。PortMask 为 0（只开了 Vop2Irq）时不读注册表、不访问硬件，掩码为 0。
// 序号的共享状态只经比较交换改：比较交换失败说明另一个查询刚改过状态，按读回的值重算；掩码已相同就不再加 1。
// 只有比较交换成功的那个查询记"掩码变化"的日志，一次变化只有一行。
// HwReadable 为 FALSE 时不读 SYS_GRF（适配器 D3 时它的读数没有出处）：端口 0 那一位不来自线程时没有可用的输入，
// 回上一次的掩码与序号，不按缺一位的输入改状态。
_Use_decl_annotations_
VOID
RkgDispHpdQueryConn (PRKG_DISP Disp, BOOLEAN HwReadable, PULONG Mask, PULONG Seq)
{
  ULONG    PortMask;
  ULONG    Port0Hpd = 0;
  ULONG    Port0Conn = 0;
  ULONG    Port0Polled = 0;
  ULONG    Port0PwrDiscActive = 0;
  ULONG    SnapPorts = 0;
  ULONG    SnapConn = 0;
  ULONG    SnapPwrDisc = 0;
  ULONG    Port1Conn = 0;
  ULONG    DpConn = 0;
  ULONG    Force = 0;
  ULONG    SocStatus1 = 0;
  ULONG    New;
  LONG64   Cur;
  LONG64   Seen;
  uint64_t Next;
  PCSTR    Port0Src;

  *Mask = 0;
  *Seq = 0;
  if (Disp == NULL) {
    return;
  }
  PortMask = Disp->PortMask;
  // 线程在采端口 0 时取去抖后的连接态（含 HdmiTestMask bit0 的模拟拔掉）；线程未采端口 0 时，若因上电两次失败
  // 已关输出断开（Port0PwrDisc != 0 且 Connected == 0），与 RkgDispPort0Connected 同口径报 0，其余取本次读到的 HPD。
  // 硬件可读时原始电平仍读一次供日志输出。
  RkgDispPort0ConnSnap(Disp, &SnapPorts, &SnapConn, &SnapPwrDisc);
  Port0Polled = ((SnapPorts & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) ? 1u : 0u;
  Port0PwrDiscActive = (SnapPwrDisc != 0u && SnapConn == 0u) ? 1u : 0u;
  if (!HwReadable && Port0Polled == 0u && Port0PwrDiscActive == 0u &&
      (PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0) {
    Cur = InterlockedCompareExchange64(&Disp->Hpd.ConnState, 0, 0);
    *Mask = (ULONG)(Cur & 0xFFFFFFFF);
    *Seq = (ULONG)RkgDispCalcConnSeqOf((uint64_t)Cur);
    return;
  }
  if (PortMask != 0) {
    Force = RkgDispHpdReadForceMask(Disp);
    if ((PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0 && HwReadable) {
      Port0Hpd = RkgDispHpdReadPort0(Disp, &SocStatus1);
    }
    Port1Conn = *(volatile ULONG *)&Disp->Tgt[RKG_DISP_PORT1].Connected;
    // 目标 2（Type-C 的 DP 输出）：连接态由 DP 目标的接上 / 断开处置写，读完 EDID、有可用模式才是 1，与子设备
    // 查询读同一份值。不算它时只接 DP 显示器时掩码为 0，虚拟显示器会当成没有显示器而报告。
    DpConn = *(volatile ULONG *)&Disp->Tgt[RKG_DISP_TGT_DP].Connected;
  }
  Port0Conn = RkgDispCalcPort0QueryConn(SnapPorts, SnapConn, SnapPwrDisc, Port0Hpd);
  Port0Src = (Port0Polled != 0u) ? "Tgt[0].Connected" : ((Port0PwrDiscActive != 0u) ? "Port0PwrDisc" : "hpd");
  New = RkgDispCalcConnMask(PortMask, Port0Conn, Port1Conn, DpConn, Force);

  Cur = InterlockedCompareExchange64(&Disp->Hpd.ConnState, 0, 0);
  while (RkgDispCalcConnStep((uint64_t)Cur, New, &Next) != 0) {
    Seen = InterlockedCompareExchange64(&Disp->Hpd.ConnState, (LONG64)Next, Cur);
    if (Seen == Cur) {
      GpuLog('I', RKG_DISP_LOG_HPD " escape 0xE03 connected mask 0x%lx -> 0x%lx, seq %lu (port 0 hpd %lu, soc_status1 "
             "0x%08lx, port 0 bit from %s %lu; Tgt[1].Connected %lu; Tgt[2].Connected %lu; PortMask 0x%lx; "
             "HpdForceMask 0x%lx)", (ULONG)(Cur & 0xFFFFFFFF), New, (ULONG)RkgDispCalcConnSeqOf(Next), Port0Hpd,
             SocStatus1, Port0Src, Port0Conn, Port1Conn, DpConn, PortMask, Force);
      Cur = (LONG64)Next;
      break;
    }
    Cur = Seen;
  }
  *Mask = New;
  *Seq = (ULONG)RkgDispCalcConnSeqOf((uint64_t)Cur);
}
