// dispout_irq.c：VOP2 中断的初始化、ISR 分支、DPC 上报与 ControlInterrupt。
// 文档：DSP-SCAN-VSYNC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 中断源有两类，共用 VOP2 的一根中断线：
//   * VP 中断：三个 VP 各开 FS_FIELD（两个 HDMI 口的 VP2、VP1 与目标 2 的 VP0）。ISR 量帧长、按整笔写组与本口
//     CFG_DONE 自清确认翻页生效，DPC 逐目标报 CRTC_VSYNC（第 3 版多平面翻页交来的那一帧报
//     CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2）；关着的目标（关停、口没有就绪）由任一在出帧的口的这次垂直同步代报。
//     类型判据与填写在 dispout_calc.c、dispout_flip.c。
//   * 系统中断：SYS0/SYS1 只开总线错误位 BUS_ERRPR。ISR 读清两组状态、计数，DPC 第一次看到时写一行 W，之后只计数
//     [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:927-934、2429-2439]。
// ISR 在 DIRQL：不写日志、不分配、不拿锁、不调会睡眠的函数，只用 Interlocked 读写计数与标志。
// 寄存器偏移与写编码取 dispout_regs.h 与 dispout_calc.c（同一份纯函数，主机单测已核对）。
#include "dispout.h"
#include "dispout_mpo.h"                            // 一笔提交的记账结构与通知的平面项（纯头，无内核头）
#include "vopmmu.h"                                  // vop_mmu 的故障中断分支与风暴保护（同一根中断线，按寄存器状态认领）
#include "wddmif.h"                                  // RkgNotifyInterrupt（NotifyInterrupt → QueueDpc 的唯一路径）
#include "etw.h"                                    // 翻页完成事件

// 本驱动认识的 VP 中断位：FS、LINE_FLAG0/1、POST_BUF_EMPTY、FS_FIELD、DSP_HOLD_VALID（dispout_regs.h）。
// 0x7D = BIT(0) | BIT(2)～BIT(6)；BIT(1) 不是已知位，不要动它。初始化时一次屏蔽并清这几个位；
// 使能只开 FS_FIELD（Linux 用它报 vblank）。
#define RKG_DISP_VOP2_INT_KNOWN   0x0000007Du

// Reg 选择子与 dispout_calc.c RkgDispCalcVpIntOff 一致：0 = INT_EN、1 = INT_CLR、2 = INT_STATUS。
#define RKG_DISP_VP_INT_EN        0u
#define RKG_DISP_VP_INT_CLR       1u
#define RKG_DISP_VP_INT_STATUS    2u

// DPC 读已生效的一笔（RkgDispMpoScanRead）四次都没读到一致的一份时，这一帧这个目标不报：照用读到一半的一份会把
// 不属于同一笔的地址与各层编号报给系统。下一次垂直同步再读。第一次写一行 W，之后只计数。
static volatile LONG RkgDispScanReadTorn;

static VOID
RkgDispScanReadTornNote (_In_ ULONG Source, _In_ ULONG Target, _In_ PCSTR Where)
{
  LONG N = InterlockedIncrement(&RkgDispScanReadTorn);

  if (N == 1) {
    GpuLog('W', RKG_DISP_LOG_IRQ " %s: source %lu target %lu: the scanned record changed during all 4 reads "
           "(MpoScanGen kept moving), this vsync is not reported for the target (logged once, later ones counted)",
           Where, Source, Target);
  }
}

// 本口中断寄存器的读写经 VOP2 访问层（dispout_vop2.c）。RkgDispCalcVpIntOff 对非法 VP 返回 0（0 不是合法偏移），
// 这时不读不写。中断寄存器不在软件缓存区间内，读的都是硬件。
static ULONG
RkgDispVpRead (_In_ PRKG_DISP Disp, _In_ ULONG Vp, _In_ ULONG Reg)
{
  ULONG Off = RkgDispCalcVpIntOff(Vp, Reg);

  return (Off == 0) ? 0 : (ULONG)RkgDispVop2ReadReg(Disp, Off);
}

// 只写中断寄存器（计划：只许写 VOP2 的中断屏蔽、清除、使能位）。写值由 dispout_calc.c 的纯函数给出，
// 高半字是写使能、低半字是数据；别的位不动。
static VOID
RkgDispVpWrite (_In_ PRKG_DISP Disp, _In_ ULONG Vp, _In_ ULONG Reg, _In_ ULONG Val)
{
  ULONG Off = RkgDispCalcVpIntOff(Vp, Reg);

  if (Off != 0) {
    RkgDispVop2WriteReg(Disp, Off, Val);
  }
}

// 读 VOP2 主窗里的一个寄存器的硬件值（没映射或偏移越界时返回 0）。
static ULONG
RkgDispVop2Read (_In_ PRKG_DISP Disp, _In_ ULONG Off)
{
  return (ULONG)RkgDispVop2ReadReg(Disp, Off);
}

// 当前实际在扫描出帧（会产生垂直同步）的目标位图（bit0 端口 0、bit1 端口 1、bit2 目标 2）。
// 经纯函数 RkgDispCalcReadyMask 计算，中断确认、垂直同步代报与全部翻页路径共用本函数。任意 IRQL，只读状态与原子标志。
uint32_t
RkgDispReadyMask (_In_opt_ PRKG_DISP Disp)
{
  if (Disp == NULL) {
    return 0u;
  }
  return RkgDispCalcReadyMask(RkgDispCalcScanAddrUsable(Disp->FwScanPa),
                              (uint32_t)InterlockedCompareExchange(&Disp->Port0LeftOff, 0, 0),
                              (uint32_t)InterlockedCompareExchange(&Disp->Port0VpStandby, 0, 0),
                              RkgDispVpLit(Disp, RKG_DISP_PORT1) ? 1u : 0u,
                              (Disp->DpAppliedValid != 0) ? 1u : 0u);
}

// 收集全部已报告显示源的目标位图，折叠进 RkgDispCalcVsyncOffTargets 的两个位图入参。任意 IRQL。
static VOID
RkgDispIrqAllTargetMasks (_In_ PRKG_DISP Disp, _Out_ uint32_t *OutMask0, _Out_ uint32_t *OutMask1)
{
  ULONG SrcCount = RkgDispSourceCount(Disp);
  ULONG s;
  uint32_t Extra = 0u;

  for (s = 2u; s < SrcCount && s < RKG_DISP_SRC_COUNT; s++) {
    Extra |= (uint32_t)Disp->Src[s].TargetMask;
  }
  *OutMask0 = ((SrcCount > 0u) ? (uint32_t)Disp->Src[0].TargetMask : 0u) | Extra;
  *OutMask1 = (SrcCount > 1u) ? (uint32_t)Disp->Src[1].TargetMask : 0u;
}

// 关停位图：PortPowerOff 非 0 的口。与翻页那条路径按 RkgDispCalcPowerEvent
// （RKG_DISP_PWR_EV_FLIP 的 RECORD 处置）计算的关停集合同一口径。
static ULONG
RkgDispIrqPowerOffMask (_In_ PRKG_DISP Disp)
{
  return ((Disp->PortPowerOff[RKG_DISP_PORT0] != 0) ? RKG_DISP_PORT_BIT(RKG_DISP_PORT0) : 0) |
         ((Disp->PortPowerOff[RKG_DISP_PORT1] != 0) ? RKG_DISP_PORT_BIT(RKG_DISP_PORT1) : 0);
}

ULONG
RkgDispConfirmTargets (_In_ PRKG_DISP Disp, _In_ ULONG Source)
{
  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return 0u;
  }
  return RkgDispCalcFlipWriteTargets(Disp->Src[Source].TargetMask, RkgDispReadyMask(Disp)) &
         ~RkgDispIrqPowerOffMask(Disp);
}

// 一个源待生效的一笔整笔生效没有（判定见 dispout_calc.c 的 RkgDispCalcFlipConfirmed），生效就整笔搬成已生效
// （RkgDispMpoLatch）。需要确认的口 = 要写的口（按源的 TargetMask 与就绪位图取）中 PortPowerOff 为 0 的口；为 0 时
// （显示器关停、口没有就绪）没有帧起点可确认，写组已发布就整笔生效：那一笔的寄存器写进了不扫描的口，或根本没写。
// 两个源都在每个口的中断里判，为关着的口提供画面的源由还在出帧的口的中断搬。DIRQL，在 ISR 里。
// 目标 2 的确认另判：要写的目标里有它时，VP0 的帧起点必须先锁存到这一笔的写组序号（MpoLatchDp，RkgDispIsrVp0 写，
// 读 CFG_DONE 的 VP0 位已自清）。纯函数的两个锁存参数只对两个口，所以交给它之前把 bit2 去掉。
static VOID
RkgDispIsrConfirm (_Inout_ PRKG_DISP Disp, _In_ ULONG Source)
{
  ULONG Needed;
  LONG  Tag = InterlockedCompareExchange(&Disp->MpoFlipTag[Source], 0, 0);
  LONG  Latch;

  if (Tag == 0) {
    return;
  }
  Needed = RkgDispConfirmTargets(Disp, Source);
  if ((Needed & RKG_DISP_TGT_BIT_DP) != 0u) {
    Latch = InterlockedCompareExchange(&Disp->MpoLatchDp[Source], 0, 0);
    if ((int32_t)((uint32_t)Latch - (uint32_t)Tag) < 0) {
      return;                                    // VP0 还没在帧起点取走这一笔
    }
  }
  if (RkgDispCalcFlipConfirmed(Needed & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1)), Tag,
                               InterlockedCompareExchange(&Disp->MpoCommitSeq[Source], 0, 0),
                               InterlockedCompareExchange(&Disp->MpoLatchSeq[Source][RKG_DISP_PORT0], 0, 0),
                               InterlockedCompareExchange(&Disp->MpoLatchSeq[Source][RKG_DISP_PORT1], 0, 0)) != 0u) {
    // 需要确认的口为 0（显示器关停、口没有就绪）：这一笔在途时口关了，没有帧起点确认它，各层编号记已取消。
    RkgDispMpoLatch(Disp, Source, (Needed != 0u) ? TRUE : FALSE);
  }
}

typedef struct _RKG_DISP_NOSCAN_SYNC_CTX {
  PRKG_DISP Disp;
  ULONG     Source;
} RKG_DISP_NOSCAN_SYNC_CTX;

// 在中断同步内确认无扫描端口源的待生效翻页，并在整张适配器无任何端口出帧时排队一次代报 DPC。DIRQL。
static BOOLEAN
RkgDispNoScanVsyncSync (_In_ PVOID Ctx)
{
  RKG_DISP_NOSCAN_SYNC_CTX *C = (RKG_DISP_NOSCAN_SYNC_CTX *)Ctx;
  PRKG_DISP                 Disp = C->Disp;
  PGPU_DEVICE               Dev = Disp->Owner;
  ULONG                     Ready = RkgDispReadyMask(Disp);
  ULONG                     Off = RkgDispIrqPowerOffMask(Disp);
  ULONG                     Needed = RkgDispCalcFlipWriteTargets(Disp->Src[C->Source].TargetMask, Ready) & ~Off;

  if (Needed != 0u) {
    return TRUE;
  }
  RkgDispIsrConfirm(Disp, C->Source);
  if ((Ready & ~Off) == 0u && Disp->GpuDisplay != 0 &&
      (Disp->IrqEnable & RKG_DISP_VOP2_INT_FS_FIELD) != 0 &&
      Dev != NULL && Dev->IrqConnected) {
    InterlockedOr((volatile LONG *)&Disp->IsrPending, (LONG)RKG_DISP_PEND_OFF_SYNTH);
    if (Dev->Iface.DxgkCbQueueDpc != NULL && Dev->DxgkDeviceHandle != NULL) {
      (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
    }
  }
  return TRUE;
}

VOID
RkgDispQueueNoScanVsync (_Inout_ PRKG_DISP Disp, _In_ ULONG Source)
{
  RKG_DISP_NOSCAN_SYNC_CTX C;
  ULONG                    Ready;
  ULONG                    Off;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Disp->Src[Source].TargetMask == 0u) {
    return;
  }
  Ready = RkgDispReadyMask(Disp);
  Off = RkgDispIrqPowerOffMask(Disp);
  if ((RkgDispCalcFlipWriteTargets(Disp->Src[Source].TargetMask, Ready) & ~Off) != 0u) {
    return;
  }
  C.Disp = Disp;
  C.Source = Source;
  RkgDispMpoRecSync(Disp, RkgDispNoScanVsyncSync, &C);
}

// 一个口的 ISR 分支（两个口各一份）：只读 STATUS、清本口源、计数、记本口的锁存序号，按目标置待报位，再判两个源的
// 待生效的一笔。本口扫的是 Tgt[Port].Feed 那个源的缓冲；待报位按目标——端口 p 的帧开始置目标 p。
// 生效确认逐口做：本口 CFG_DONE 位已自清时记下本口的锁存序号，需要确认的口都锁存到了待生效那一笔的写组序号，
// 就把这一笔整笔搬成已生效（RkgDispIsrConfirm）。
// 两个口各量自己的帧时刻与帧长（PortVsync100ns/PortPeriod100ns），供 GetScanLine 按目标取；扩展时两个口的刷新率可以
// 不同。MeasureFrame = TRUE 的口（第一个口）另计 VsyncCount。硬件翻转队列另记一份 KeQueryPerformanceCounter 的
// 帧开始计数与帧长（Hwfq.Clk）：系统的 TargetFlipTime 用这种单位，与上面 100 ns 的中断时间不能混用。
// 确认之后调 RkgDispHwfqIsr 回放队列里已到时的项。
// DIRQL：不写日志、不拿锁、不分配。
static BOOLEAN
RkgDispIsrSource (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN MeasureFrame)
{
  ULONG   Vp = RkgDispPortHw[Port].Vp;
  ULONG   Source;
  ULONG   Status;
  ULONG   Bits;
  ULONG64 Qpc;
  ULONG64 Prev;
  ULONG64 Perf;
  LONG    Commit;

  Status = RkgDispVpRead(Disp, Vp, RKG_DISP_VP_INT_STATUS);
  if ((Status & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_VOP2_INT_LINE_FLAG1)) == 0) {
    return FALSE;
  }
  // 清源写 (bits << 16) | bits；清掉本次读到的全部已知位，免得未使能前设过的位把电平线留住。
  RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_CLR, RkgDispCalcIntClear(Status & RKG_DISP_VOP2_INT_KNOWN));
  // 行标志 1（周期帧通知）：只记次数与"待报"位，帧长与生效确认都不经过它。这一位单独到时下面直接返回 TRUE，
  // 不再走帧开始（场）那一段记账。
  if ((Status & RKG_DISP_VOP2_INT_LINE_FLAG1) != 0) {
    RkgDispIsrPfnLine1(Disp, Port);
  }
  if ((Status & RKG_DISP_VOP2_INT_FS_FIELD) == 0) {
    return TRUE;
  }
  // vop_mmu 的页错误计数按"自上次垂直同步"清零；风暴保护之后由同一个入口恢复两组的 INT_MASK（认领标志置起时才做）。
  RkgVopMmuIrqFrame();

  // 每口量帧：相邻两次 FS_FIELD 的间隔就是本口一帧的长度（刷新率的倒数），扫描行查询按目标取本口的一份。
  // 第一次同步没有上一次可减；时钟没前进时不更新，免得把 0 或回绕值当成周期。
  Qpc = KeQueryInterruptTimePrecise(&Qpc);
  Prev = (ULONG64)InterlockedExchange64((volatile LONG64 *)&Disp->PortVsync100ns[Port], (LONG64)Qpc);
  if (Prev != 0 && Qpc > Prev) {
    InterlockedExchange64((volatile LONG64 *)&Disp->PortPeriod100ns[Port], (LONG64)(Qpc - Prev));
  }
  // 硬件翻转队列的帧开始时钟：同一次取的计数用于本帧的日志时间戳（Hwfq.IsrNow），相邻两次之差是本口的帧长。
  Perf = (ULONG64)KeQueryPerformanceCounter(NULL).QuadPart;
  Prev = (ULONG64)InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.Clk[Port].Fs, (LONG64)Perf);
  if (Prev != 0 && Perf > Prev) {
    InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.Clk[Port].Period, (LONG64)(Perf - Prev));
  }
  InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.IsrNow, (LONG64)Perf);
  if (MeasureFrame) {
    // 第一个口另记计数（10 秒重写回按它判第一个口还在不在出帧）。
    InterlockedIncrement64((volatile LONG64 *)&Disp->VsyncCount);
  }
  InterlockedIncrement((volatile LONG *)&Disp->IsrCount);
  // 周期帧通知的帧开始行：帧开始（场）中断触发时的当前行，比较行从这一行往前推。读得早一点，离中断触发时刻更近。
  RkgDispIsrPfnFrameStart(Disp, Port);
  // 本口由 Tgt[Port].Feed 那个源提供画面；没有路径（例如复制时目标 1 的 VP1 待机）时不置待报位、不记锁存序号。
  Source = Disp->Tgt[Port].Feed;
  if (Source < RKG_DISP_SRC_COUNT) {
    // 待报位按目标。端口 p 的帧开始置目标 p。
    Bits = (Port == RKG_DISP_PORT0) ? (ULONG)RKG_DISP_PEND_TARGET0 : (ULONG)RKG_DISP_PEND_TARGET1;
    InterlockedOr((volatile LONG *)&Disp->IsrPending, (LONG)Bits);
    // 生效按整笔写组与本口 CFG_DONE 位自清判 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2028-2036、
    // 2347-2358]：先读本源的写组发布序号，再读 CFG_DONE；本口位已清，说明读之前发布的写组（寄存器与它的 CFG_DONE 都在
    // 发布之前写完）都已进了硬件，本口的锁存序号记成读到的发布序号。不读窗口的 MST 与 WIN_EN：同一缓冲连续两次呈现时
    // 地址分不出新旧一笔。写方（设扫描地址的 DDI，PASSIVE 的那几次经 RkgDispMpoRecSync）与本函数都在中断同步里，读到的
    // 待生效记录是完整的。
    Commit = InterlockedCompareExchange(&Disp->MpoCommitSeq[Source], 0, 0);
    if ((RkgDispVop2Read(Disp, RKG_DISP_VOP2_CFG_DONE) & RKG_DISP_VOP2_CFG_DONE_BIT(Port)) == 0) {
      InterlockedExchange(&Disp->MpoLatchSeq[Source][Port], Commit);
    }
  }
  {
    ULONG SrcCount = RkgDispSourceCount(Disp);

    for (Source = 0; Source < SrcCount; Source++) {
      RkgDispIsrConfirm(Disp, Source);
    }
  }
  // 确认之后写本口的帧长：端口 p 的帧开始就是目标 p 的帧开始。放在回放之前，回放的翻页要把这一帧缩到当前行之后。
  RkgDispVrrOnFrameStart(Disp, (uint32_t)Port);
  // 生效确认之后按硬件翻转队列的规则回放本帧已到时的项（未声明或队列空时什么也不做）。
  RkgDispHwfqIsr(Disp);
  return TRUE;
}

// 目标 2 的 ISR 分支（VP0）：与两个口同一个口径，只认帧开始（场）。目标 2 不在出帧时只清源、不记账：关掉目标 2 的
// 那一瞬间可能留下一个置起的帧开始位，电平中断要先清掉，不然中断线会一直被它留住。本 VP 扫的是 Tgt[2].Feed 那个源
// 的缓冲；待报位置 bit2。
// 生效确认同两个口：先读本源的写组发布序号，再读 CFG_DONE 的 VP0 位，已自清时记进 MpoLatchDp[源]。目标 2 单独
// 出帧时没有 VP2/VP1 的帧开始，三个源的确认都在这里再做一遍；纯函数仍要求各自的 MpoLatchSeq 到位，HDMI 源不会提前生效。
// DIRQL：不写日志、不拿锁、不分配。
static BOOLEAN
RkgDispIsrVp0 (_Inout_ PRKG_DISP Disp)
{
  ULONG Status;
  ULONG Source;
  LONG  Commit;

  Status = RkgDispVpRead(Disp, RKG_DISP_VP0, RKG_DISP_VP_INT_STATUS);
  if ((Status & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_VOP2_INT_LINE_FLAG1)) == 0) {
    return FALSE;
  }
  RkgDispVpWrite(Disp, RKG_DISP_VP0, RKG_DISP_VP_INT_CLR, RkgDispCalcIntClear(Status & RKG_DISP_VOP2_INT_KNOWN));
  // 行标志 1（目标 2 的周期帧通知）：先记次数与"待报"位，目标 2 待机时也照报一次。
  if ((Status & RKG_DISP_VOP2_INT_LINE_FLAG1) != 0) {
    RkgDispIsrPfnLine1(Disp, RKG_DISP_TGT_DP);
  }
  if ((Status & RKG_DISP_VOP2_INT_FS_FIELD) == 0) {
    return TRUE;
  }
  RkgVopMmuIrqFrame();                             // 目标 2 单独出帧时这是唯一的一帧起点，计数与风暴恢复都靠它
  if (Disp->DpAppliedValid == 0) {
    return TRUE;                                 // 清掉待机前后留下的位，不再记账
  }
  InterlockedIncrement((volatile LONG *)&Disp->IsrCount);
  // 目标 2 的帧时刻与帧长（100 ns 的中断时间）：与两个口同一个口径，GetScanLine 按目标 2 取这一份估算扫描行。
  {
    ULONG64 Stamp;
    ULONG64 Now = KeQueryInterruptTimePrecise(&Stamp);
    ULONG64 Prev = (ULONG64)InterlockedExchange64((volatile LONG64 *)&Disp->PortVsync100ns[RKG_DISP_TGT_DP],
                                                 (LONG64)Now);

    if (Prev != 0 && Now > Prev) {
      InterlockedExchange64((volatile LONG64 *)&Disp->PortPeriod100ns[RKG_DISP_TGT_DP], (LONG64)(Now - Prev));
    }
  }
  // 目标 2 的帧开始行（VP0 的 dsp_vcnt）：与两个口同一个口径，比较行从这一行往前推。
  RkgDispIsrPfnFrameStart(Disp, RKG_DISP_TGT_DP);
  // 目标 2 的帧开始时钟：VP0 的帧起点另记一份 KeQueryPerformanceCounter 的计数与帧长，同两个口的口径
  // （PortVsync100ns/PortPeriod100ns 是 100 ns 的中断时间，不能用于 TargetFlipTime）。
  {
    ULONG64 Perf = (ULONG64)KeQueryPerformanceCounter(NULL).QuadPart;
    ULONG64 Prev = (ULONG64)InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.Clk[RKG_DISP_TGT_DP].Fs,
                                                 (LONG64)Perf);

    if (Prev != 0 && Perf > Prev) {
      InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.Clk[RKG_DISP_TGT_DP].Period, (LONG64)(Perf - Prev));
    }
    InterlockedExchange64((volatile LONG64 *)&Disp->Hwfq.IsrNow, (LONG64)Perf);
  }
  Source = Disp->Tgt[RKG_DISP_TGT_DP].Feed;
  if (Source < RKG_DISP_SRC_COUNT) {
    InterlockedOr((volatile LONG *)&Disp->IsrPending, (LONG)RKG_DISP_PEND_TARGET2);
    Commit = InterlockedCompareExchange(&Disp->MpoCommitSeq[Source], 0, 0);
    if ((RkgDispVop2Read(Disp, RKG_DISP_VOP2_CFG_DONE) & RKG_DISP_VOP2_CFG_DONE_VP0_BIT) == 0) {
      InterlockedExchange(&Disp->MpoLatchDp[Source], Commit);
    }
  }
  {
    ULONG SrcCount = RkgDispSourceCount(Disp);

    for (Source = 0; Source < SrcCount; Source++) {
      RkgDispIsrConfirm(Disp, Source);
    }
  }
  // 目标 2 的帧开始（VP0）：与两个口同一套帧长处理，索引是目标号。
  RkgDispVrrOnFrameStart(Disp, RKG_DISP_TGT_DP);
  // 生效确认之后按硬件翻转队列的规则回放本帧已到时的项（未声明或队列空时什么也不做）。
  RkgDispHwfqIsr(Disp);
  return TRUE;
}

// 初始化与恢复重设共用的判定：按 RkgDispCalcIrqSetup 决定写不写 VP 中断寄存器，并取出显示上下文。
// 返回 RKG_DISP_IRQ_SETUP_NONE 时 *DispOut 为 NULL。
static uint32_t
RkgDispIrqSetup (_In_opt_ PGPU_DEVICE Dev, _Out_ PRKG_DISP *DispOut)
{
  PRKG_DISP Disp = (Dev != NULL) ? Dev->Disp : NULL;

  *DispOut = Disp;
  return RkgDispCalcIrqSetup((Disp != NULL) ? 1u : 0u, (Disp != NULL && Disp->Vop2 != NULL) ? 1u : 0u);
}

// ---- 中断使能：镜像与三个 VP 的 INT_EN ----
// Disp->IrqEnable 记全局 CRTC_VSYNC 开关（FS_FIELD 位）、"第二个口在运行"（RKG_DISP_IRQ_PORT1）、"目标 2 在运行"
// （RKG_DISP_TGT_BIT_DP）与每目标的"行标志 1 在跑"（RKG_DISP_IRQ_LINE1，周期帧通知），是三个 VP INT_EN 的唯一依据。
// 四个改动方（初始化、恢复重设、RkgDispIrqPort1、ControlInterrupt）与周期帧通知的建毁都在 Disp->Lock 内先改镜像，
// 再经
// RkgDispIrqApply 按镜像写三个 VP，所以硬件总等于 RkgDispCalcIrqRearmPorts(镜像)，不会因两方交错停在与镜像相反的
// 状态。ControlInterrupt 在 PASSIVE 调，可以等这把锁 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
// threading-and-synchronization-second-level.md:13-25]。ISR 与 DPC 只读镜像，不取锁；DPC 另有
// RkgDispIrqVp0OnDemand 按目标 2 的状态改镜像的 RKG_DISP_TGT_BIT_DP（只原子改这一位，不整字写回）。RkgDispIrqPort1
// 与 ControlInterrupt 同样只原子改自己那几位，与它交错时不会覆盖对方刚改的位。
// VP0 的 INT_EN 只在中断同步里写，每一方写完都按镜像收尾（RkgDispIrqVp0Reconcile）：开不开只看
// RkgDispCalcIrqRearmPorts(镜像) 是否含目标 2，与 RkgDispIrqApply 对 VP0 的结论相同；任一交错之后都收敛到镜像，
// 不会停在镜像要开而硬件屏蔽的状态。

// 目标 2 的 VP0 帧开始（场）使能按镜像收尾。只在中断同步例程里调（DIRQL）：不写日志、不取锁、不等待、不分配。
// Want 取 RkgDispCalcIrqRearmPorts(镜像) 含目标 2 的那一位，与 RkgDispIrqApply 对 VP0 的判定同一个来源；读一次
// VP0 的 INT_EN，与 Want 相同则一笔不写。要开而关着时先清 pending 再开（电平中断先清后开）；不开而开着时写屏蔽值，
// 并把目标 2 还没报的待报位丢掉，DPC 不会用待机前的待报位再报目标 2（与第二个口同一条规则）。
static VOID
RkgDispIrqVp0Reconcile (_Inout_ PRKG_DISP Disp)
{
  ULONG   Mirror = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->IrqEnable, 0, 0);
  BOOLEAN Want = ((RkgDispCalcIrqRearmPorts(Mirror) & RKG_DISP_TGT_BIT_DP) != 0u) ? TRUE : FALSE;
  BOOLEAN Cur = ((RkgDispVpRead(Disp, RKG_DISP_VP0, RKG_DISP_VP_INT_EN) & RKG_DISP_VOP2_INT_FS_FIELD) != 0u) ? TRUE
                                                                                                       : FALSE;

  if (Want == Cur) {
    return;                                    // 已经一致：一笔不写
  }
  if (Want) {
    RkgDispVpWrite(Disp, RKG_DISP_VP0, RKG_DISP_VP_INT_CLR, RkgDispCalcIntClear(RKG_DISP_VOP2_INT_FS_FIELD));
    RkgDispVpWrite(Disp, RKG_DISP_VP0, RKG_DISP_VP_INT_EN, RkgDispCalcIntEnable(RKG_DISP_VOP2_INT_FS_FIELD));
  } else {
    RkgDispVpWrite(Disp, RKG_DISP_VP0, RKG_DISP_VP_INT_EN, RkgDispCalcIntMask(RKG_DISP_VOP2_INT_FS_FIELD));
    (VOID)InterlockedAnd((volatile LONG *)&Disp->IsrPending, (LONG)~(ULONG)RKG_DISP_PEND_TARGET2);
  }
}

// 按镜像写三个 VP 的 INT_EN，在中断同步例程里执行。上下文带镜像的前值 Prev、后值 New 与日志用的 En。
// En[口] 回该 VP 现在的使能写值（包括行标志 1 的位）；下标 0、1 是两个 HDMI 口，RKG_DISP_TGT_DP 是目标 2 的 VP0。
// 每个 VP 的使能值 = 帧开始（场）位 | （镜像的行标志 1 位开着时）行标志 1。行标志 1 的位在周期帧通知的路径里
// 改（建或毁本目标的通知、点亮本口），本函数只按镜像落笔：口一直开着而只有这一位变了时只改写这一位的写使能与数据，
// 不动帧开始（场）位——系统可能正屏蔽着它，重写会把已屏蔽的帧开始重新打开。
// 写完三个 VP 再按当前镜像收尾 VP0：Prev 可能与硬件不符（RkgDispIrqVp0OnDemand 在锁外改过镜像的目标 2 位），
// 收尾不依赖 Prev 对 VP0 的准确。DIRQL：不写日志、不取锁、不等待、不分配。
typedef struct _RKG_DISP_IRQ_APPLY_SYNC {
  PRKG_DISP Disp;
  ULONG     Prev;
  ULONG     New;
  ULONG    *En;
} RKG_DISP_IRQ_APPLY_SYNC;

static BOOLEAN
RkgDispIrqApplySync (_In_ PVOID Ctx)
{
  RKG_DISP_IRQ_APPLY_SYNC *C = (RKG_DISP_IRQ_APPLY_SYNC *)Ctx;
  PRKG_DISP                Disp = C->Disp;
  ULONG                    Prev = C->Prev;
  ULONG                    New = C->New;
  ULONG                   *En = C->En;
  ULONG   Entry;
  ULONG   Vp;
  ULONG   Bits;
  ULONG   Mask;
  BOOLEAN Line1;
  BOOLEAN PrevLine1;

  for (Entry = 0; Entry < RKG_DISP_TGT_COUNT; Entry++) {
    Vp = (Entry < RKG_DISP_PORT_COUNT) ? RkgDispPortHw[Entry].Vp : RKG_DISP_VP0;
    Line1 = ((New & RKG_DISP_IRQ_LINE1(Entry)) != 0u) ? TRUE : FALSE;
    PrevLine1 = ((Prev & RKG_DISP_IRQ_LINE1(Entry)) != 0u) ? TRUE : FALSE;
    Bits = RKG_DISP_VOP2_INT_FS_FIELD | ((Line1 != FALSE) ? RKG_DISP_VOP2_INT_LINE_FLAG1 : 0u);
    // 屏蔽时把上一次开着的行标志 1 一起关掉，并先清它的 pending（电平源）：没有周期帧通知的口一个位都不多写，
    // 与本位出现之前逐字相同。
    Mask = (PrevLine1 != FALSE) ? (Bits | RKG_DISP_VOP2_INT_LINE_FLAG1) : Bits;
    if (PrevLine1 != FALSE && Line1 == FALSE) {
      RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_CLR, RkgDispCalcIntClear(RKG_DISP_VOP2_INT_LINE_FLAG1));
    }
    switch (RkgDispCalcIrqPortAct(Prev, New, Entry)) {
      case RKG_DISP_IRQ_ACT_OPEN:
        // 电平中断先清 pending 再开，否则开之前设下的位立刻进中断。
        RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_CLR, RkgDispCalcIntClear(Bits));
        En[Entry] = RkgDispCalcIntEnable(Bits);
        RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_EN, En[Entry]);
        break;
      case RKG_DISP_IRQ_ACT_KEEP:
        En[Entry] = RkgDispCalcIntEnable(Bits);
        if (Line1 != PrevLine1) {
          // 这一笔只改行标志 1：写使能与数据位只带这一位（清的时候数据位是 0），帧开始（场）位一个都不访问。
          RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_EN,
                         RkgDispCalcIntMask(RKG_DISP_VOP2_INT_LINE_FLAG1) |
                             ((Line1 != FALSE) ? RKG_DISP_VOP2_INT_LINE_FLAG1 : 0u));
        }
        break;
      default:
        En[Entry] = RkgDispCalcIntMask(Mask);
        RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_EN, En[Entry]);
        break;
    }
  }
  RkgDispIrqVp0Reconcile(Disp);
  return TRUE;
}

// 按镜像写三个 VP 的 INT_EN（见上面的同步例程体）。调用方持 Disp->Lock，并已把镜像从 Prev 更新为 New（Prev 是硬件
// 当前对应的镜像，刚整组屏蔽过时传 0）。写寄存器在中断同步里做：已持锁的调用方在 PASSIVE 或 DISPATCH 经
// RkgDispMpoRecSync 进入（先 mutex 后中断自旋锁），已在 DIRQL 的调用方直接执行。
VOID
RkgDispIrqApply (_Inout_ PRKG_DISP Disp, _In_ ULONG Prev, _In_ ULONG New, _Out_writes_(RKG_DISP_TGT_COUNT) ULONG *En)
{
  RKG_DISP_IRQ_APPLY_SYNC C;

  C.Disp = Disp;
  C.Prev = Prev;
  C.New = New;
  C.En = En;
  RkgDispMpoRecSync(Disp, RkgDispIrqApplySync, &C);
}

// ---- 硬件翻转队列的保持位（IrqEnable 的 RKG_DISP_IRQ_HWFQ_HOLD） -------------------------------------------------------
// 系统关掉 CRTC_VSYNC 而队列里还有待回放的项时，VP 的帧开始（场）中断要留着：ISR 靠它按目标时刻回放，队列空了
// 再由工作项撤掉。镜像只在 Disp->Lock 内改（与初始化、恢复重设、第二个口、ControlInterrupt 四方一致），INT_EN
// 也只在那把锁内经 RkgDispIrqApply 写。DPC 只判"要不要排工作项"；工作项在 PASSIVE 的系统工作线程里持锁重新读
// 队列状态，不信任排队时的判断。
static IO_WORKITEM_ROUTINE_EX RkgDispHwfqHoldWorker;

// 排一次保持位的工作项。同一时刻至多一个在排队或执行（WorkPending）；设备停止时先排空 DPC，再等 WorkIdle 之后
// 释放工作项。没有工作项（建上下文时分配失败）时计数并只写第一次原因行。DISPATCH（DPC）调用。
static VOID
RkgDispHwfqWorkQueue (_Inout_ PRKG_DISP Disp)
{
  if (Disp->Hwfq.WorkItem == NULL) {
    LONG Calls = InterlockedIncrement(&Disp->Hwfq.WorkMissingCalls);

    if (InterlockedExchange(&Disp->Hwfq.WorkMissing, 1) == 0) {
      GpuLog('W', "disp.irq: no work item for the hardware flip queue hold bit (allocation failed at device start): "
             "a queued flip cannot turn the frame start (field) interrupts on until the next device start; "
             "%ld such requests", Calls);
    }
    return;
  }
  if (InterlockedCompareExchange(&Disp->Hwfq.WorkPending, 1, 0) != 0) {
    return;                                    // 已有一个在排队或执行：它持锁后会重新读队列
  }
  KeClearEvent(&Disp->Hwfq.WorkIdle);
  IoQueueWorkItemEx(Disp->Hwfq.WorkItem, RkgDispHwfqHoldWorker, DelayedWorkQueue, Disp);
}

// 工作项例程：持锁重新读队列与镜像，置或撤保持位，再按镜像重写三个 VP。每次改变写一行 I（置位与撤位各一行，
// 带镜像与三个 VP 的 INT_EN 写值）。退出时先清 WorkPending 再置空闲事件：停止设备等到事件之后才反初始化并释放
// 工作项；系统在例程返回之前保持驱动映像加载（IoObject 是驱动对象）。
static VOID
RkgDispHwfqHoldWorker (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  PRKG_DISP Disp = (PRKG_DISP)Context;
  ULONG     Prev;
  ULONG     New;
  ULONG     En[RKG_DISP_TGT_COUNT];
  BOOLEAN   Want;
  BOOLEAN   Stopping = FALSE;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  if (Disp != NULL) {
    RkgLockAcquire(&Disp->Lock);
    Prev = Disp->IrqEnable;
    // 保持位只在系统关着 CRTC_VSYNC 时有意义：系统又打开时它没有用，与清它一起收敛。
    Want = (((Prev & RKG_DISP_VOP2_INT_FS_FIELD) == 0u) && (RkgDispHwfqQueueNonEmpty(Disp) != FALSE)) ? TRUE : FALSE;
    // 设备已经停止（销毁路径把 Dev->Disp 清空之后）：只清镜像的保持位，不写 INT_EN——中断已由停止路径屏蔽，
    // VOP2 的映射马上要放掉，这里再打开帧开始（场）中断会留下一条没人认领的电平。
    Stopping = (Disp->Owner == NULL || Disp->Owner->Disp != Disp) ? TRUE : FALSE;
    if (Stopping != FALSE) {
      Want = FALSE;
    }
    if (Want) {
      (VOID)InterlockedOr((volatile LONG *)&Disp->IrqEnable, (LONG)RKG_DISP_IRQ_HWFQ_HOLD);
    } else {
      (VOID)InterlockedAnd((volatile LONG *)&Disp->IrqEnable, (LONG)~(ULONG)RKG_DISP_IRQ_HWFQ_HOLD);
    }
    New = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->IrqEnable, 0, 0);
    if (Stopping == FALSE) {
      RkgDispIrqApply(Disp, Prev, New, En);
    } else {
      RtlZeroMemory(En, sizeof(En));
    }
    RkgLockRelease(&Disp->Lock);
    if (((Prev ^ New) & RKG_DISP_IRQ_HWFQ_HOLD) != 0u) {
      if ((New & RKG_DISP_IRQ_HWFQ_HOLD) != 0u) {
        GpuLog('I', "disp.irq: hardware flip queue hold set: CRTC_VSYNC is off but the flip queue still holds item(s), "
               "the frame start (field) interrupts stay enabled until the queue runs empty (IrqEnable 0x%02x -> 0x%02x, "
               "VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x)",
               Prev, New, RkgDispPortHw[RKG_DISP_PORT0].Vp, En[RKG_DISP_PORT0], RkgDispPortHw[RKG_DISP_PORT1].Vp,
               En[RKG_DISP_PORT1], RKG_DISP_VP0, En[RKG_DISP_TGT_DP]);
      } else {
        GpuLog('I', "disp.irq: hardware flip queue hold cleared: %s (IrqEnable 0x%02x -> 0x%02x, VP%u INT_EN 0x%08x, "
               "VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x)",
               (Stopping != FALSE) ? "the device is stopping, the INT_EN registers are left alone"
                                   : "the flip queue is empty, CRTC_VSYNC stays off and the frame start (field) "
                                     "interrupts go back to the mirror",
               Prev, New, RkgDispPortHw[RKG_DISP_PORT0].Vp,
               En[RKG_DISP_PORT0], RkgDispPortHw[RKG_DISP_PORT1].Vp, En[RKG_DISP_PORT1], RKG_DISP_VP0,
               En[RKG_DISP_TGT_DP]);
      }
    }
    InterlockedExchange(&Disp->Hwfq.WorkPending, 0);
    KeSetEvent(&Disp->Hwfq.WorkIdle, IO_NO_INCREMENT, FALSE);
  }
}

// DPC 起点的判定（放在"没有显示源、FS_FIELD 关着就返回"之前：系统关着 CRTC_VSYNC 时 DPC 走不到上报那一段，
// 保持位必须在这里收尾）。镜像与队列状态不一致时排一次工作项：
//   * 队列有项、FS_FIELD 与保持位都关着（入队时中断没开），或
//   * 队列空了、保持位还开着（队列从不空变空）。
// 系统开着 FS_FIELD 时保持位不该置（ControlInterrupt 开时已撤），不排。DISPATCH。
static VOID
RkgDispHwfqHoldSettle (_Inout_ PRKG_DISP Disp)
{
  ULONG   Mirror;
  BOOLEAN NonEmpty;
  BOOLEAN Hold;

  Mirror = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->IrqEnable, 0, 0);
  if ((Mirror & RKG_DISP_VOP2_INT_FS_FIELD) != 0u) {
    return;
  }
  NonEmpty = RkgDispHwfqQueueNonEmpty(Disp);
  Hold = ((Mirror & RKG_DISP_IRQ_HWFQ_HOLD) != 0u) ? TRUE : FALSE;
  if ((NonEmpty != FALSE) == Hold) {
    return;                                    // 一致：队列有项而保持位开着，或队列空而保持位关着
  }
  RkgDispHwfqWorkQueue(Disp);
}

// 屏蔽并清 SYS0/SYS1 的全部位。Sys 非空时 Sys[2n] / Sys[2n+1] 回屏蔽前 SYSn 的 INT_EN 与 INT_STATUS 读数（固件或上一次
// 留下的状态只能这样在日志里看到）。调用方持 Disp->Lock。
static VOID
RkgDispIrqSysMask (_Inout_ PRKG_DISP Disp, _Out_writes_opt_(2 * RKG_DISP_VOP2_SYS_INT_COUNT) ULONG *Sys)
{
  ULONG n;
  ULONG En;
  ULONG St;

  for (n = 0; n < RKG_DISP_VOP2_SYS_INT_COUNT; n++) {
    En = RkgDispVop2Read(Disp, RKG_DISP_VOP2_SYS_INT_EN(n));
    St = RkgDispVop2Read(Disp, RKG_DISP_VOP2_SYS_INT_STATUS(n));
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_SYS_INT_EN(n), RkgDispCalcIntMask(RKG_DISP_VOP2_SYS_INT_ALL));
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_SYS_INT_CLR(n), RkgDispCalcIntClear(St));
    if (Sys != NULL) {
      Sys[2 * n] = En;
      Sys[2 * n + 1] = St;
    }
  }
}

// 初始化与恢复重设共用：整组屏蔽并清 VP0～VP3 的已知位与 SYS0/SYS1 的全部位，再照参考只开两组的总线错误位，开之前
// 先清（电平中断先清后开）[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:927-934]。系统中断与 VP 中断共用一根
// 中断线，固件留下的使能与状态位因此先整组清掉，之后 ISR 认得的只有 FS_FIELD 与总线错误。调用方持 Disp->Lock。
// 本函数不进中断同步：它的两个调用方（初始化、恢复重设）紧接着都调 RkgDispIrqApply，由后者在同步里按镜像写三个 VP
// 并收尾 VP0，这里写入的屏蔽值只是过渡状态，不要求与镜像一致。
// Sys 同 RkgDispIrqSysMask。
static VOID
RkgDispIrqReset (_Inout_ PRKG_DISP Disp, _Out_writes_(2 * RKG_DISP_VOP2_SYS_INT_COUNT) ULONG *Sys)
{
  ULONG Vp;
  ULONG n;

  for (Vp = 0; Vp <= RKG_DISP_VP3; Vp++) {
    RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_EN, RkgDispCalcIntMask(RKG_DISP_VOP2_INT_KNOWN));
  }
  for (Vp = 0; Vp <= RKG_DISP_VP3; Vp++) {
    RkgDispVpWrite(Disp, Vp, RKG_DISP_VP_INT_CLR, RkgDispCalcIntClear(RKG_DISP_VOP2_INT_KNOWN));
  }
  RkgDispIrqSysMask(Disp, Sys);
  for (n = 0; n < RKG_DISP_VOP2_SYS_INT_COUNT; n++) {
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_SYS_INT_CLR(n), RkgDispCalcIntClear(RKG_DISP_VOP2_SYS_INT_BUS_ERR));
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_SYS_INT_EN(n), RkgDispCalcIntEnable(RKG_DISP_VOP2_SYS_INT_BUS_ERR));
  }
}

// 拆除显示上下文之前调（RkgDispDestroy）：屏蔽并清 SYS0/SYS1。上下文清空之后 ISR 不再读 VOP2，总线错误位开着会把
// 电平中断线留住、无人认领。PASSIVE；自己持 Disp->Lock。
VOID
RkgDispIrqSysOff (_Inout_ PRKG_DISP Disp)
{
  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  RkgDispIrqSysMask(Disp, NULL);
  RkgLockRelease(&Disp->Lock);
}

// ISR 的系统中断分支：读两组 INT_STATUS，非 0 就按读到的值清（参考同样整值清），记下状态；总线错误位置起的那一组
// 计数加 1。返回 TRUE = 认领（至少一组有总线错误）。DIRQL：只读写寄存器与 Interlocked 计数。
static BOOLEAN
RkgDispIsrSys (_Inout_ PRKG_DISP Disp)
{
  ULONG St[RKG_DISP_VOP2_SYS_INT_COUNT];
  ULONG Claim;
  ULONG n;

  for (n = 0; n < RKG_DISP_VOP2_SYS_INT_COUNT; n++) {
    St[n] = RkgDispVop2Read(Disp, RKG_DISP_VOP2_SYS_INT_STATUS(n));
    if (St[n] != 0) {
      RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_SYS_INT_CLR(n), RkgDispCalcIntClear(St[n]));
      (VOID)InterlockedExchange(&Disp->BusErrStatus[n], (LONG)St[n]);
    }
  }
  Claim = RkgDispCalcSysIrqClaim(St[0], St[1]);
  for (n = 0; n < RKG_DISP_VOP2_SYS_INT_COUNT; n++) {
    if ((Claim & (1u << n)) != 0) {
      (VOID)InterlockedIncrement(&Disp->BusErrCount[n]);
    }
  }
  return (Claim != 0) ? TRUE : FALSE;
}

// 0xE03 的中断块（RKG_DISP_IRQ_STATE）：搬计数与最近的状态，不读寄存器。PASSIVE。
VOID
RkgDispIrqStateFill (_In_opt_ PRKG_DISP Disp, _Out_ RKG_DISP_IRQ_STATE *Out)
{
  ULONG n;

  RtlZeroMemory(Out, sizeof(*Out));
  Out->Size = sizeof(*Out);
  Out->Version = RKG_DISP_IRQ_STATE_VERSION;
  if (Disp == NULL) {
    return;
  }
  for (n = 0; n < RKG_DISP_VOP2_SYS_INT_COUNT; n++) {
    Out->BusErr[n] = (ULONG)InterlockedCompareExchange(&Disp->BusErrCount[n], 0, 0);
    Out->BusErrStatus[n] = (ULONG)InterlockedCompareExchange(&Disp->BusErrStatus[n], 0, 0);
  }
}

// DPC 里写总线错误的那一行：每次设备启动以来第一次看到计数非 0 时写一行 W，带两组的次数与最近的状态；之后只计数
// （计数经 RkgDispIrqStateFill 交给诊断查询，初始化与恢复重设两行也写出）。DISPATCH。
static VOID
RkgDispDpcBusErrNote (_Inout_ PRKG_DISP Disp)
{
  ULONG Count0 = (ULONG)InterlockedCompareExchange(&Disp->BusErrCount[0], 0, 0);
  ULONG Count1 = (ULONG)InterlockedCompareExchange(&Disp->BusErrCount[1], 0, 0);

  if (Disp->BusErrLogged != 0 || (Count0 | Count1) == 0) {
    return;
  }
  Disp->BusErrLogged = 1;
  GpuLog('W', RKG_DISP_LOG_IRQ " vop2 bus error (BUS_ERRPR): SYS0 %lu time(s) status 0x%08x, SYS1 %lu time(s) status "
         "0x%08x; the vop2 reported an AXI error while fetching or writing a buffer (logged once, later ones only "
         "counted)", Count0, (ULONG)InterlockedCompareExchange(&Disp->BusErrStatus[0], 0, 0), Count1,
         (ULONG)InterlockedCompareExchange(&Disp->BusErrStatus[1], 0, 0));
}

// 设备启动时的初始化。PASSIVE（StartDevice 成功后）；自己持 Disp->Lock。
// 第二个口的 FS_FIELD 平时在 VP1 点亮时由 RkgDispIrqPort1 打开，待机/关输出时关掉。第二个口在 StartDevice 里先于
// 本函数点亮时，RkgDispIrqPort1 只记下了 RKG_DISP_IRQ_PORT1；这里保留它并一起开 VP1，点亮与初始化谁先谁后结果都一样。
// 目标 2 的 VP0 同理：镜像的 RKG_DISP_TGT_BIT_DP 原样保留（轻载时的那一份），VP0 的 FS_FIELD 之后由
// RkgDispIrqVp0OnDemand 按目标 2 是否在出帧收尾。
// 顺序：电平中断先屏蔽、清 pending，再使能，否则一开就风暴。镜像先记上再开硬件：使能后立刻来的 DPC 按已使能处理。
// Vop2Irq = 1 且没有显示源（GpuDisplay = 0）时也照样使能：ISR 只计数，DPC 不上报。
NTSTATUS
RkgDispIrqInit (_Inout_ PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  ULONG     Prev;
  ULONG     Bits;
  ULONG     En[RKG_DISP_TGT_COUNT];
  ULONG     Sys[2 * RKG_DISP_VOP2_SYS_INT_COUNT];
  uint32_t  Setup;

  Setup = RkgDispIrqSetup(Dev, &Disp);
  if (Setup == RKG_DISP_IRQ_SETUP_NONE || Disp == NULL) {
    return STATUS_SUCCESS;                       // 两个开关都为 0：没有上下文，不访问寄存器、不记日志
  }
  if (Setup == RKG_DISP_IRQ_SETUP_NOT_MAPPED) {
    GpuLog('W', "disp.irq: VOP2 not mapped: interrupts left disabled");
    return STATUS_DEVICE_NOT_READY;
  }

  RkgLockAcquire(&Disp->Lock);
  RkgDispIrqReset(Disp, Sys);
  Prev = Disp->IrqEnable;
  Bits = RkgDispCalcIrqInitEnable(Prev);
  (VOID)InterlockedExchange((volatile LONG *)&Disp->IrqEnable, (LONG)Bits);
  RkgDispIrqApply(Disp, 0u, Bits, En);
  RkgLockRelease(&Disp->Lock);

  GpuLog('I', "disp.irq: VP0-VP3 INT_EN masked, pending cleared (bits 0x%02x); SYS0 INT_EN 0x%08x STATUS 0x%08x, "
         "SYS1 INT_EN 0x%08x STATUS 0x%08x before masking (both masked and cleared, then BUS_ERRPR enabled 0x%08x, "
         "bus errors %lu/%lu); VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x (IrqEnable 0x%02x -> 0x%02x, "
         "GpuDisplay %lu, Vop2Irq %lu): %s", RKG_DISP_VOP2_INT_KNOWN, Sys[0], Sys[1], Sys[2], Sys[3],
         RkgDispCalcIntEnable(RKG_DISP_VOP2_SYS_INT_BUS_ERR),
         (ULONG)InterlockedCompareExchange(&Disp->BusErrCount[0], 0, 0),
         (ULONG)InterlockedCompareExchange(&Disp->BusErrCount[1], 0, 0), RkgDispPortHw[RKG_DISP_PORT0].Vp,
         En[RKG_DISP_PORT0], RkgDispPortHw[RKG_DISP_PORT1].Vp, En[RKG_DISP_PORT1], RKG_DISP_VP0, En[RKG_DISP_TGT_DP],
         Prev, Bits, Disp->GpuDisplay, Disp->Vop2Irq,
         ((Bits & RKG_DISP_IRQ_PORT1) != 0) ? "second port was lit before init, its FS_FIELD request is kept"
                                            : "second port not lit, VP1 opens when it lights up");
  return STATUS_SUCCESS;
}

// 恢复接管时重设垂直同步中断。PASSIVE；自己持 Disp->Lock。
// 写不写与 RkgDispIrqInit 同一个判定（RkgDispIrqSetup）：有显示上下文且 VOP2 已映射就写，只设 Vop2Irq 时也写。
// 固件在电源循环中可能改过 INT_EN。系统恢复后不重发 ControlInterrupt，所以硬件按 IrqEnable 镜像写回：
// 镜像有 FS_FIELD（系统开着 CRTC_VSYNC）时开 VP2，第二个口的位也在时另开 VP1；系统关着时两个口保持屏蔽。
// 镜像不改：它记的是系统与点亮路径设下的状态，本函数只让硬件与它一致。次序与 RkgDispIrqInit 相同。
NTSTATUS
RkgDispIrqRearm (_Inout_ PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  ULONG     Mirror;
  ULONG     Ports;
  ULONG     En[RKG_DISP_TGT_COUNT];
  ULONG     Sys[2 * RKG_DISP_VOP2_SYS_INT_COUNT];
  uint32_t  Setup;

  Setup = RkgDispIrqSetup(Dev, &Disp);
  if (Setup == RKG_DISP_IRQ_SETUP_NONE || Disp == NULL) {
    return STATUS_SUCCESS;                       // 没有显示上下文：不访问寄存器、不记日志
  }
  if (Setup == RKG_DISP_IRQ_SETUP_NOT_MAPPED) {
    GpuLog('W', RKG_DISP_LOG_IRQ " re-arm: VOP2 not mapped: INT_EN not written (IrqEnable 0x%02x)", Disp->IrqEnable);
    return STATUS_DEVICE_NOT_READY;
  }

  RkgLockAcquire(&Disp->Lock);
  RkgDispIrqReset(Disp, Sys);
  // 周期帧通知：S3/S4 之后 VOP2 的寄存器可能被复位，行标志 1 的比较行按当前帧开始行重写一遍，再按镜像打开中断。
  RkgDispPfnRearmLines(Disp);
  Mirror = Disp->IrqEnable;
  Ports = RkgDispCalcIrqRearmPorts(Mirror);
  RkgDispIrqApply(Disp, 0u, Mirror, En);
  RkgLockRelease(&Disp->Lock);

  GpuLog('I', RKG_DISP_LOG_IRQ " re-arm: VP0-VP3 INT_EN masked, pending cleared (bits 0x%02x); SYS0 INT_EN 0x%08x "
         "STATUS 0x%08x, SYS1 INT_EN 0x%08x STATUS 0x%08x before masking, then BUS_ERRPR enabled (bus errors %lu/%lu); "
         "IrqEnable 0x%02x kept; VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x: %s",
         RKG_DISP_VOP2_INT_KNOWN, Sys[0], Sys[1], Sys[2], Sys[3],
         (ULONG)InterlockedCompareExchange(&Disp->BusErrCount[0], 0, 0),
         (ULONG)InterlockedCompareExchange(&Disp->BusErrCount[1], 0, 0), Mirror,
         RkgDispPortHw[RKG_DISP_PORT0].Vp, En[RKG_DISP_PORT0], RkgDispPortHw[RKG_DISP_PORT1].Vp, En[RKG_DISP_PORT1],
         RKG_DISP_VP0, En[RKG_DISP_TGT_DP],
         (Ports == 0u) ? "CRTC_VSYNC is off, every video port stays masked until ControlInterrupt enables it"
         : ((Ports & RKG_DISP_TGT_BIT_DP) != 0)
             ? (ULONG)((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0)
                   ? "CRTC_VSYNC is on, FS_FIELD enabled on both ports and on vp0 for target 2"
                   : "CRTC_VSYNC is on, FS_FIELD enabled on the first port and on vp0 for target 2; VP1 stays masked"
             : (ULONG)((Ports & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0)
                   ? "CRTC_VSYNC is on, FS_FIELD enabled on both ports; target 2 is not running, VP0 stays masked"
                   : "CRTC_VSYNC is on, FS_FIELD enabled on the first port; second port and target 2 not running");
  return STATUS_SUCCESS;
}

// ISR 的显示分支（DIRQL，hw.c 在 HwOn 判断之前调）：只读 STATUS、清自己的源、计数、记 QPC、QueueDpc。
// 不写日志、不拿锁、不分配、不调会睡眠的函数。三个 VP 各认自己的 FS_FIELD：第一个口（VP2）量帧长，两个口与
// 目标 2 的 VP0 都按 Tgt[].Feed 确认提供缓冲的那个源的翻页（源号与端口号不一定相同；VP1、VP0 的 FS_FIELD 只在
// 点亮时开着）。系统中断每次都读：总线错误与 FS_FIELD 可能同时到，各自清各自的源。
BOOLEAN
RkgDispIsr (_Inout_ PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  BOOLEAN   Claimed = FALSE;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  if (RkgDispIsrSource(Disp, RKG_DISP_PORT0, TRUE)) {
    Claimed = TRUE;
  }
  if (RkgDispIsrSource(Disp, RKG_DISP_PORT1, FALSE)) {
    Claimed = TRUE;
  }
  if (RkgDispIsrVp0(Disp)) {
    Claimed = TRUE;
  }
  if (RkgDispIsrSys(Disp)) {
    Claimed = TRUE;
  }
  // vop_mmu 与 VOP2 共用这根中断线：认领标志置起（接管路径打开分页之后）才读它两组的 INT_STATUS，页错误在 ISR 内
  // 清整表、发"页错误已处理"并清源；超过风暴阈值时把两组 INT_MASK 写 0。
  if (RkgVopMmuIrqHandle() != 0u) {
    Claimed = TRUE;
  }
  if (!Claimed) {
    return FALSE;
  }

  if (Dev->Iface.DxgkCbQueueDpc != NULL && Dev->DxgkDeviceHandle != NULL) {
    (VOID)Dev->Iface.DxgkCbQueueDpc(Dev->DxgkDeviceHandle);
  }
  return TRUE;
}

// 返回某个源当前场同步与翻页确认取自的端口说明，供拓扑或就绪态变化时的日志使用。
static PCSTR
RkgDispSrcVsyncProviderName (_In_ ULONG Needed, _In_ ULONG ActiveScan)
{
  ULONG Hdmi = Needed & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));

  if (Hdmi == (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1))) {
    return ((Needed & RKG_DISP_TGT_BIT_DP) != 0u) ? "ports 0, 1 and vp0" : "ports 0 and 1";
  }
  if (Hdmi == RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) {
    return ((Needed & RKG_DISP_TGT_BIT_DP) != 0u) ? "port 0 and vp0" : "port 0";
  }
  if (Hdmi == RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) {
    return ((Needed & RKG_DISP_TGT_BIT_DP) != 0u) ? "port 1 and vp0" : "port 1";
  }
  if ((Needed & RKG_DISP_TGT_BIT_DP) != 0u) {
    return "vp0";
  }
  return (ActiveScan != 0u) ? "other scanning port (off-target report)" : "synthetic dpc (no scanning port)";
}

// 翻页生效确认的集合变化行：写出源、TargetMask、就绪位图、关停位图与需要确认的口，并记录该源场同步取自的端口。
// ISR 在 DIRQL 上 GpuLog 丢弃日志，这一行放在 DPC 里按同一套输入计算集合并对比签名写出；集合只随提交、
// 接管、点亮与显示器关停变化，不会每帧都写。
static VOID
RkgDispDpcConfirmLog (_Inout_ PRKG_DISP Disp)
{
  ULONG SrcCount = RkgDispSourceCount(Disp);
  ULONG Ready = RkgDispReadyMask(Disp);
  ULONG Off = RkgDispIrqPowerOffMask(Disp);
  ULONG ActiveScan = Ready & ~Off;
  ULONG Source;
  ULONG Mask;
  ULONG Needed;
  ULONG Sig;
  ULONG VsyncSig;

  for (Source = 0; Source < SrcCount; Source++) {
    Mask = Disp->Src[Source].TargetMask;
    Needed = RkgDispCalcFlipWriteTargets(Mask, Ready) & ~Off;
    Sig = ((Mask & 0xFu) << 12) | ((Ready & 0xFu) << 8) | ((Off & 0xFu) << 4) | (Needed & 0xFu);
    if (Disp->FlipConfirmReported[Source] != Sig) {
      Disp->FlipConfirmReported[Source] = Sig;
      if (Mask != 0) {
        // 源不在拓扑里（位图 0）不写：没有翻页，也没有需要确认的口。
        GpuLog('I', RKG_DISP_LOG_FLIP " source %lu flip confirm: targets 0x%lx ready 0x%lx off 0x%lx confirm 0x%lx",
               Source, Mask, Ready, Off, Needed);
      }
    }
    if (Mask == 0u) {
      Disp->SrcVsyncReported[Source] = 0u;
      continue;
    }
    VsyncSig = 0x80000000u | ((Mask & 0xFu) << 8) | ((Needed & 0xFu) << 4) | ((ActiveScan != 0u) ? 1u : 0u);
    if (Disp->SrcVsyncReported[Source] != VsyncSig) {
      Disp->SrcVsyncReported[Source] = VsyncSig;
      GpuLog('I', RKG_DISP_LOG_IRQ " source %lu vsync provider: %s (targets 0x%lx, ready 0x%lx, off 0x%lx)",
             Source, RkgDispSrcVsyncProviderName(Needed, ActiveScan), Mask, Ready, Off);
    }
  }
}

// 一个目标的垂直同步上报：提供像素的源是 Tgt[t].Feed。源的 TargetMask 含 t、目标 t 没有关停时报一张 CRTC_VSYNC，
// 目标号 t。系统拿 VidPnTargetId 与翻页项的目标号比对，目标号不对那张翻页永远不完成（之后超时恢复，0x117/0x116）。
// 关停是两种（RkgDispCalcVsyncOffTargets）：PortPowerOff 非 0；或在某个源的位图里而本目标没有就绪。两种都由
// RkgDispDpcReportOff 代报，含目标 2：目标 2 没有 HDMI 口那种关停位，子设备 D3、断开或点亮失败都由 DpAppliedValid
// 清 0 反映到就绪位图的 bit2。扩展与单路径时每个源只接一个目标；复制时一个源接多个目标，两个口各用自己的
// 帧开始，各报一张。目标 2 的帧开始来自 VP0。拓扑变化后的第一次上报写一行 I：目标、提供节拍的端口、源与源的
// TargetMask。
static VOID
RkgDispDpcReportTarget (_Inout_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_ ULONG Target)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA     Data;
  DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 Info[RKG_DISP_MPO_MAX_PLANES];
  RKG_DISP_HWFQ_INFO3                 Info3[RKG_DISP_MPO_MAX_PLANES];
  ULONG                           Source;
  ULONG                           Mask;
  ULONG                           Off;
  ULONG                           Port;
  ULONG                           Sig;
  ULONG64                         ScanPa;
  RKG_DISP_MPO_SET                Scan;
  uint32_t                        Kind;
  BOOLEAN                         Hdmi;
  BOOLEAN                         Notify = TRUE;

  if (Target >= RKG_DISP_TGT_COUNT) {
    return;
  }
  Source = Disp->Tgt[Target].Feed;
  if (Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Mask = Disp->Src[Source].TargetMask;
  if ((Mask & RKG_DISP_PORT_BIT(Target)) == 0) {
    Disp->VsyncReported[Target] = 0;             // 目标不在拓扑里：复位签名，回到拓扑时再记一行
    return;
  }
  Hdmi = (RkgDispCalcTgtIsHdmiPort(Target) != 0u) ? TRUE : FALSE;
  {
    uint32_t Mask0 = 0u;
    uint32_t Mask1 = 0u;

    RkgDispIrqAllTargetMasks(Disp, &Mask0, &Mask1);
    Off = RkgDispCalcVsyncOffTargets(RkgDispIrqPowerOffMask(Disp), Mask0, Mask1, RkgDispReadyMask(Disp));
    if ((Off & RKG_DISP_PORT_BIT(Target)) != 0) {
      Disp->VsyncReported[Target] = 0;           // 关着的目标由 RkgDispDpcReportOff 代报（含目标 2）
      return;
    }
  }
  if (Hdmi) {
    Port = Target;                               // 提供节拍的端口：目标 t 的帧开始来自端口 t
  } else {
    Port = RKG_DISP_TGT_DP;                      // 目标 2 的帧开始来自 VP0；位图 bit2 与这里同一个目标
  }
  Sig = Source | (Port << 1) | ((Mask & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) |
                                          RKG_DISP_TGT_BIT_DP))
                                << 2);
  if (Disp->VsyncReported[Target] != Sig) {
    Disp->VsyncReported[Target] = Sig;
    if (Hdmi) {
      GpuLog('I', RKG_DISP_LOG_IRQ " target %lu vsync from port %lu source %lu target mask 0x%lx", Target, Port, Source,
             Mask);
    } else {
      GpuLog('I', RKG_DISP_LOG_IRQ " target %lu vsync from vp0 source %lu target mask 0x%lx", Target, Source, Mask);
    }
  }
  ScanPa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].ScanPa, 0, 0);
  // 已生效的一笔：各层编号来自同一笔（序号锁读），层 0 的编号定类型
  if (!RkgDispMpoScanRead(Disp, Source, &Scan)) {
    RkgDispScanReadTornNote(Source, Target, "vsync");
    return;
  }
  Kind = RkgDispCalcVsyncKindEx((uint32_t)Disp->MpoCapsOn, Scan.Id[0],
                              (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].PendingPa, 0, 0),
                              (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].PendingPresentId, 0, 0),
                              (RkgDispHwfqDeclared(Disp) != FALSE) ? 1u : 0u,
                              (RkgDispHwfqLogBufAny(Disp, Source) != FALSE) ? 1u : 0u);
  // 口没接管到 / 交还失败时不按不存在的地址排翻转计时。两处例外：被拒翻转记成已扫的地址可能
  // 不可用（0、越界、非页对齐），而系统手里的翻页项记的正是这个值，这一份记录要照报（ScanRefused = 1）；
  // 带 PresentId 的通知只比编号，地址不参与，也不挡；类型 18 只报各层的日志下标，地址同样不参与。
  if (RkgDispCalcScanAddrUsable(ScanPa) == 0 && Disp->Src[Source].ScanRefused == 0 &&
      Kind != RKG_DISP_VSYNC_MPO2 && Kind != RKG_DISP_VSYNC_MPO3) {
    return;                                      // 口没接管到 / 交还失败：不按不存在的地址排翻转计时
  }
  // 类型 18 受镜像的 FS_FIELD 与中断目标控制：FS_FIELD 开着且有一层的中断目标不是 UINT64_MAX 时每次帧开始都报
  // （系统按上报次数数刷新，目标编号还没到的帧开始也要报）。不上报时这一个目标这一次不调 RkgNotifyInterrupt，
  // 回放与写日志照旧（ISR 里已做），计数也照增（Fill 里计）。
  if (Kind == RKG_DISP_VSYNC_MPO3) {
    Notify = RkgDispHwfqNotifyWanted(Disp, Source);
  }
  RtlZeroMemory(Info3, sizeof(Info3));
  RkgDispVsyncFill(Disp, Source, Target, ScanPa, &Scan, Kind, Notify, &Data, Info, Info3);
  if (Notify != FALSE) {
    (VOID)RkgNotifyInterrupt(Dev, &Data);       // 内部经 SynchronizeExecution → NotifyInterrupt → QueueDpc
  }
  // 一次上报记一条事件，目标数 1、扫描地址与这张 CRTC_VSYNC 一致。DPC 里只写事件，不做别的。
  RkgEtwFlipDone(Source, 1, ScanPa,
                 (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->VsyncCount, 0, 0));
}

// 关着或未扫描出帧的目标的完成上报，含两类原因：PortPowerOff 非 0（显示器电源关停）；或在某个源的 TargetMask 里而本口未在
// 扫描出帧（VP 待机、上电失败关输出或拔线至重提交之间）。代报来源分两种：存在其他正在扫描出帧的端口时借该口的垂直同步 DPC 代报；
// 整张适配器无任何扫描端口时由翻页发布或打开中断排队的合成 DPC（RKG_DISP_PEND_OFF_SYNTH）上报。
// 每个目标按原因与上报方式仅在第一次输出一行完整日志，此后仅累加计数。DPC（DISPATCH_LEVEL）：不获取锁、不分配内存。
static VOID
RkgDispDpcReportOff (_Inout_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_ LONG Pending)
{
  DXGKARGCB_NOTIFY_INTERRUPT_DATA     Data;
  DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 Info[RKG_DISP_MPO_MAX_PLANES];   // 同 RkgDispDpcReportTarget
  RKG_DISP_HWFQ_INFO3                 Info3[RKG_DISP_MPO_MAX_PLANES];  // 同 RkgDispDpcReportTarget
  PRKG_DISP_SOURCE                    Src;
  uint32_t                            Targets[RKG_DISP_TGT_COUNT];
  uint32_t                            Mask0 = 0u;
  uint32_t                            Mask1 = 0u;
  ULONG                               PowerOff = RkgDispIrqPowerOffMask(Disp);
  ULONG                               Ready = RkgDispReadyMask(Disp);
  ULONG                               Off;
  ULONG                               Count;
  ULONG                               Target;
  ULONG                               Feed;
  ULONG                               i;
  ULONG64                             ScanPa;
  ULONG64                             Pa = 0;
  RKG_DISP_MPO_SET                    Scan;
  uint32_t                            Kind;
  BOOLEAN                             Synth =
      ((Pending & (RKG_DISP_PEND_TARGET0 | RKG_DISP_PEND_TARGET1 | RKG_DISP_PEND_TARGET2)) == 0) ? TRUE : FALSE;
  BOOLEAN                             Notify = TRUE;

  RkgDispIrqAllTargetMasks(Disp, &Mask0, &Mask1);
  Off = RkgDispCalcVsyncOffTargets(PowerOff, Mask0, Mask1, Ready);
  if (Off != Disp->OffReported) {
    Disp->OffReported = Off;
    GpuLog('I', RKG_DISP_LOG_IRQ " vsync off-report targets 0x%lx: target 0 %s (source %lu), target 1 %s (source %lu); "
           "off reports 0 %lu, 1 %lu", Off,
           ((Off & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0) ?
             ((PowerOff & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0 ? "powered off" : "port not ready") : "-",
           Disp->Tgt[RKG_DISP_PORT0].Feed,
           ((Off & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0) ?
             ((PowerOff & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0 ? "powered off" : "port not ready") : "-",
           Disp->Tgt[RKG_DISP_PORT1].Feed,
           (ULONG)InterlockedCompareExchange(&Disp->OffReports[RKG_DISP_PORT0], 0, 0),
           (ULONG)InterlockedCompareExchange(&Disp->OffReports[RKG_DISP_PORT1], 0, 0));
  }
  Count = RkgDispCalcVsyncTargets(Off, Targets, RKG_DISP_TGT_COUNT);
  for (i = 0; i < Count; i++) {
    ULONG SeenBit;
    LONG  OldSeen;
    LONG  TotalOff;
    LONG  TotalSynth = 0;

    Target = Targets[i];
    Feed = Disp->Tgt[Target].Feed;
    if (Feed >= RKG_DISP_SRC_COUNT) {
      continue;                                  // 没有源为这个目标提供画面：没有地址可报
    }
    Src = &Disp->Src[Feed];
    if (!RkgDispMpoScanRead(Disp, Feed, &Scan)) {
      RkgDispScanReadTornNote(Feed, Target, "off-target report");
      continue;
    }
    ScanPa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->ScanPa, 0, 0);
    Kind = RkgDispCalcVsyncKindEx((uint32_t)Disp->MpoCapsOn, Scan.Id[0], 0u, 0u,
                                (RkgDispHwfqDeclared(Disp) != FALSE) ? 1u : 0u,
                                (RkgDispHwfqLogBufAny(Disp, Feed) != FALSE) ? 1u : 0u);
    if (RkgDispCalcOffTargetReportable(Kind, ScanPa,
                                       (uint32_t)InterlockedCompareExchange(&Src->ScanRefused, 0, 0),
                                       (int32_t)InterlockedCompareExchange(&Src->ScanSeq, 0, 0),
                                       (int32_t)InterlockedCompareExchange(&Src->CommitSeq, 0, 0), &Pa) == 0u) {
      continue;
    }
    // 类型 18 同样受 FS_FIELD 与中断目标控制：不上报时这一次代报不调 RkgNotifyInterrupt，计数与日志照增。
    Notify = TRUE;
    if (Kind == RKG_DISP_VSYNC_MPO3) {
      Notify = RkgDispHwfqNotifyWanted(Disp, Feed);
    }
    RtlZeroMemory(Info3, sizeof(Info3));
    RkgDispVsyncFill(Disp, Feed, Target, Pa, &Scan, Kind, Notify, &Data, Info, Info3);
    if (Notify != FALSE) {
      (VOID)RkgNotifyInterrupt(Dev, &Data);
    }
    TotalOff = InterlockedIncrement(&Disp->OffReports[Target]);
    if (Synth) {
      TotalSynth = InterlockedIncrement(&Disp->OffSynthReports[Target]);
    }
    // 按（原因：关停 / 未扫描出帧）×（方式：其他扫描口代报 / 无扫描口合成 DPC）分 4 位去重，每种组合首次输出一行，此后仅计数。
    SeenBit = (((PowerOff & RKG_DISP_PORT_BIT(Target)) != 0u) ? 1u : 0u) | (Synth ? 2u : 0u);
    OldSeen = InterlockedOr(&Disp->OffReportSeen[Target], (LONG)(1u << SeenBit));
    if ((OldSeen & (LONG)(1u << SeenBit)) == 0) {
      PCSTR Via = Synth ? "synthetic dpc (no scanning port)"
                        : (((Pending & RKG_DISP_PEND_TARGET1) != 0) ? "port 1 vsync"
                           : (((Pending & RKG_DISP_PEND_TARGET0) != 0) ? "port 0 vsync" : "vp0 vsync"));

      GpuLog('I', RKG_DISP_LOG_IRQ " target %lu flip completion reported via %s: source %lu, reason %s, "
             "present id %llu pa 0x%016llx (off reports %ld, no-scan dpc reports %ld; logged once per reason)",
             Target, Via, Feed,
             ((PowerOff & RKG_DISP_PORT_BIT(Target)) != 0u) ? "powered off" : "port not scanning (standby or off)",
             (ULONGLONG)Scan.Id[0], (ULONGLONG)Pa, TotalOff, TotalSynth);
    }
  }
}

// DPC 末尾（hw.c 的 DxgkCbNotifyDpc 之前）：有显示源且 FS_FIELD 仍使能时报 CRTC_VSYNC。
// 上报 ISR 确认过的 ScanPa，不把待生效的 PendingPa 当作已生效。
// 待报位按目标，逐目标上报；没点亮或关停的目标由 RkgDispDpcReportOff 代报（含目标 2）。总线错误的那一行
// 也在这里写。源的 TargetMask 为 0（源不在拓扑里）时不虚构目标。
// 没有显示源（只有 Vop2Irq）时只保留 ISR 计数，不上报。
VOID
RkgDispDpc (_Inout_ PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  LONG      Pending;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  // 多平面翻页在 DIRQL 记下的拒绝行与通过行在这里写出（DISPATCH，GpuLog 可用）。放在待报位判断之前：
  // 有没有垂直同步要报都取一次。
  RkgDispMpoFlipLogDrain(Disp);
  RkgDispHwfqLogDrain(Disp);
  // 帧长引擎的模式变化行（翻页入口与帧开始中断只改模式）。
  RkgDispVrrLogDrain(Disp);
  // 周期帧通知：帧开始行的日志与类型 14 的上报按行标志 1 的"待报"位做，与 CRTC_VSYNC 的开关无关，所以放在下面
  // "没有垂直同步待报就返回"之前。
  RkgDispPfnDpc(Dev, Disp);
  // 硬件翻转队列的保持位与统计行（都在"没有垂直同步待报就返回"之前）：系统关着 CRTC_VSYNC 时 DPC 走不到上报
  // 那一段，保持位与队列状态必须在这里收尾；统计行每 10 秒至多写一次，只在某一层的计数变化时写。
  RkgDispHwfqHoldSettle(Disp);
  RkgDispHwfqStatsDrain(Disp);
  RkgDispDpcBusErrNote(Disp);
  RkgVopMmuIrqLog();                             // 每组第一次的页错误全写，之后只计数；风暴与恢复各一行
  if (Disp->GpuDisplay != 0 && (Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0) {
    // 目标 2 的 VP0 的 FS_FIELD 按"目标 2 在出帧"与镜像的全局位收尾。放在这里：任一在出帧的口的每个 DPC 都会
    // 走到，只有目标 2 一个源时由源 2 的第一次翻页打开（RkgDispIrqVp0OnDemand），两边结论相同。
    RkgDispIrqVp0OnDemand(Disp);
  }
  Pending = InterlockedExchange((volatile LONG *)&Disp->IsrPending, 0);
  if ((Pending & (RKG_DISP_PEND_TARGET0 | RKG_DISP_PEND_TARGET1 | RKG_DISP_PEND_TARGET2 |
                  RKG_DISP_PEND_OFF_SYNTH)) == 0) {
    return;
  }
  if (Disp->GpuDisplay == 0 || (Disp->IrqEnable & RKG_DISP_VOP2_INT_FS_FIELD) == 0) {
    return;
  }

  // 需要确认的口集合变化时写一行（ISR 在 DIRQL 不能写日志，由 DPC 写）。
  RkgDispDpcConfirmLog(Disp);
  // 待报位逐目标：bit0 = 目标 0、bit1 = 目标 1（各由自己那个口的帧开始置），bit2 = 目标 2（VP0 的帧开始）。
  if ((Pending & RKG_DISP_PEND_TARGET0) != 0) {
    RkgDispDpcReportTarget(Dev, Disp, RKG_DISP_PORT0);
  }
  if ((Pending & RKG_DISP_PEND_TARGET1) != 0) {
    RkgDispDpcReportTarget(Dev, Disp, RKG_DISP_PORT1);
  }
  if ((Pending & RKG_DISP_PEND_TARGET2) != 0) {
    RkgDispDpcReportTarget(Dev, Disp, RKG_DISP_TGT_DP);
  }
  // 本次 DPC 来自扫描出帧端口的帧开始或无扫描口时的合成请求：不出帧目标的完成在此处统一上报。放在三个目标之外，
  // 多个待报位同时到达时代报仅执行一次，不会对同一目标重复上报两张通知。
  RkgDispDpcReportOff(Dev, Disp, Pending);
}

// 目标 2 的 VP0 的 FS_FIELD 开关，按当前状态收尾（见 dispout.h 的声明）。镜像的 RKG_DISP_TGT_BIT_DP 与 VP0 的
// INT_EN 一起改，两者的结论相同。Want 由 RkgDispCalcIrqRearmPorts(镜像) 是否含目标 2 决定，与 RkgDispIrqApply 对
// VP0 的结论相同；RkgDispIrqVp0Reconcile 读一次 INT_EN，与 Want 不同时才写。
// 两步都在中断同步里：DISPATCH 或更低的调用方（DPC 与源 2 的翻页）经 RkgDispMpoRecSync 进入，DIRQL 的翻页调用方
// 已在同步里、直接执行。不取 Disp->Lock；镜像只用 InterlockedOr/InterlockedAnd 改 bit2，与持锁的 ControlInterrupt、
// RkgDispIrqPort1 交错时不会整字写回、复活刚清掉的 FS_FIELD 或丢掉刚置上的 PORT1 位。改完重读镜像：系统在这两步
// 之间关掉 FS_FIELD 时按 Want = FALSE 把 VP0 屏蔽。
static BOOLEAN
RkgDispIrqVp0OnDemandSync (_In_ PVOID Ctx)
{
  PRKG_DISP Disp = (PRKG_DISP)Ctx;

  // 先改镜像：Want 只看改后的镜像，改与写之间进来的 DPC 与 ControlInterrupt 按同一个结论判。
  if (Disp->DpAppliedValid != 0) {
    (VOID)InterlockedOr((volatile LONG *)&Disp->IrqEnable, (LONG)RKG_DISP_TGT_BIT_DP);
  } else {
    (VOID)InterlockedAnd((volatile LONG *)&Disp->IrqEnable, (LONG)~(ULONG)RKG_DISP_TGT_BIT_DP);
  }
  RkgDispIrqVp0Reconcile(Disp);
  return TRUE;
}

VOID
RkgDispIrqVp0OnDemand (_Inout_ PRKG_DISP Disp)
{
  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  RkgDispMpoRecSync(Disp, RkgDispIrqVp0OnDemandSync, Disp);
}

// 第二个口的 VSYNC 开关。VP1 点亮并确认在运行后开、进待机/关输出前关。全局 CRTC_VSYNC 还关着时只记意图
// （镜像的 RKG_DISP_IRQ_PORT1），等中断初始化或 ControlInterrupt 打开时按镜像补上。PASSIVE；自己持 Disp->Lock
// （点亮与待机的调用方已持同一把锁，KMUTEX 可重入）。
VOID
RkgDispIrqPort1 (_Inout_ PRKG_DISP Disp, _In_ BOOLEAN Enable)
{
  ULONG Prev;
  ULONG New;
  ULONG En[RKG_DISP_TGT_COUNT];

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  Prev = Disp->IrqEnable;
  if (Enable) {
    (VOID)InterlockedOr((volatile LONG *)&Disp->IrqEnable, (LONG)RKG_DISP_IRQ_PORT1);
  } else {
    (VOID)InterlockedAnd((volatile LONG *)&Disp->IrqEnable, (LONG)~(ULONG)RKG_DISP_IRQ_PORT1);
  }
  New = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->IrqEnable, 0, 0);
  RkgDispIrqApply(Disp, Prev, New, En);
  if (!Enable) {
    // VP1 屏蔽之后把目标 1 还没报的待报位丢掉，DPC 不会用待机前的待报位再报目标 1。
    (VOID)InterlockedAnd((volatile LONG *)&Disp->IsrPending, (LONG)~(ULONG)RKG_DISP_PEND_TARGET1);
  }
  RkgLockRelease(&Disp->Lock);

  if (Enable && (New & RKG_DISP_VOP2_INT_FS_FIELD) == 0) {
    if ((Prev & RKG_DISP_IRQ_PORT1) == 0) {
      GpuLog('I', RKG_DISP_LOG_IRQ " VP1 FS_FIELD requested (CRTC_VSYNC is still off; IrqInit or ControlInterrupt will "
             "enable it)");
    }
    return;
  }
  if (Enable || (Prev & RKG_DISP_IRQ_PORT1) != 0) {
    GpuLog('I', RKG_DISP_LOG_IRQ " VP1 FS_FIELD %s for the second port (INT_EN 0x%08x, IrqEnable 0x%02x -> 0x%02x)",
           Enable ? "enabled" : "disabled", En[RKG_DISP_PORT1], Prev, New);
  }
}

// ControlInterrupt（PASSIVE）：只实做 CRTC_VSYNC 的开/关，其余仍 NOT_IMPLEMENTED。
// Disp == NULL 时回 NOT_IMPLEMENTED，不访问硬件。
// 全局开关同时管 VP2、VP1 与目标 2 的 VP0：在 Disp->Lock 内改镜像的 FS_FIELD 位，再按镜像写三个 VP（VP1 只在
// RKG_DISP_IRQ_PORT1 置位时打开，VP0 只在 RKG_DISP_TGT_BIT_DP 置位时打开）。只动 INT_EN 的 FS_FIELD 写使能位；
// 由关变开时先清 pending。
// 停用已经是停用状态时仍写一次屏蔽，但不重复记日志（停设备时 ddi.c 与 Destroy 都会关一次）。
NTSTATUS
APIENTRY
RkgDispControlInterrupt (IN_CONST_HANDLE hAdapter, IN_CONST_DXGK_INTERRUPT_TYPE InterruptType, IN_BOOLEAN EnableInterrupt)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP   Disp;
  ULONG       Prev;
  ULONG       New;
  ULONG       En[RKG_DISP_TGT_COUNT];

  if (InterruptType != DXGK_INTERRUPT_CRTC_VSYNC) {
    return STATUS_NOT_IMPLEMENTED;
  }
  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Disp->Vop2 == NULL) {
    return STATUS_NOT_IMPLEMENTED;
  }

  RkgLockAcquire(&Disp->Lock);
  Prev = Disp->IrqEnable;
  if (EnableInterrupt) {
    (VOID)InterlockedOr((volatile LONG *)&Disp->IrqEnable, (LONG)RKG_DISP_VOP2_INT_FS_FIELD);
    // 系统重新打开 CRTC_VSYNC：保持位不再需要（类型 18 的上报已由 FS_FIELD 控制），与清全局位一起撤掉。
    (VOID)InterlockedAnd((volatile LONG *)&Disp->IrqEnable, (LONG)~(ULONG)RKG_DISP_IRQ_HWFQ_HOLD);
  } else {
    (VOID)InterlockedAnd((volatile LONG *)&Disp->IrqEnable, (LONG)~(ULONG)RKG_DISP_VOP2_INT_FS_FIELD);
    // 关掉 CRTC_VSYNC 而队列还有待回放的项：帧开始（场）中断保持打开，ISR 继续按目标时刻回放，队列空了再由
    // RkgDispHwfqHoldSettle 排的工作项撤掉。队列的读只取原子 Count。
    if (RkgDispHwfqQueueNonEmpty(Disp) != FALSE) {
      (VOID)InterlockedOr((volatile LONG *)&Disp->IrqEnable, (LONG)RKG_DISP_IRQ_HWFQ_HOLD);
    }
  }
  New = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->IrqEnable, 0, 0);
  RkgDispIrqApply(Disp, Prev, New, En);
  RkgLockRelease(&Disp->Lock);

  if (((Prev ^ New) & RKG_DISP_IRQ_HWFQ_HOLD) != 0u) {
    GpuLog('I', "disp.irq: hardware flip queue hold %s (ControlInterrupt CRTC_VSYNC %s): IrqEnable 0x%02x -> 0x%02x, "
           "%s", ((New & RKG_DISP_IRQ_HWFQ_HOLD) != 0u) ? "set" : "cleared", EnableInterrupt ? "enable" : "disable",
           Prev, New, ((New & RKG_DISP_IRQ_HWFQ_HOLD) != 0u)
                          ? "the flip queue still holds item(s), the frame start (field) interrupts stay enabled"
                          : "the frame start (field) interrupts follow the mirror again");
  }
  if (!EnableInterrupt && (Prev & RKG_DISP_VOP2_INT_FS_FIELD) == 0) {
    return STATUS_SUCCESS;                       // 已停用：硬件再屏蔽一次，不重复记日志
  }
  GpuLog('I', "disp.irq: CRTC_VSYNC %s (VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x, VP%u INT_EN 0x%08x, "
         "IrqEnable 0x%02x -> 0x%02x)", EnableInterrupt ? "enabled" : "disabled", RkgDispPortHw[RKG_DISP_PORT0].Vp,
         En[RKG_DISP_PORT0], RkgDispPortHw[RKG_DISP_PORT1].Vp, En[RKG_DISP_PORT1], RKG_DISP_VP0, En[RKG_DISP_TGT_DP],
         Prev, New);
  // 当系统重新启用 CRTC_VSYNC 且整张适配器当前无任何端口在扫描出帧时，在锁外为各源检查并排队一次合成 DPC，
  // 使中断屏蔽期间到达的翻页立即上报完成。
  if (EnableInterrupt && (RkgDispReadyMask(Disp) & ~RkgDispIrqPowerOffMask(Disp)) == 0u) {
    ULONG SrcCount = RkgDispSourceCount(Disp);
    ULONG s;

    for (s = 0; s < SrcCount; s++) {
      RkgDispQueueNoScanVsync(Disp, s);
    }
  }
  return STATUS_SUCCESS;
}
