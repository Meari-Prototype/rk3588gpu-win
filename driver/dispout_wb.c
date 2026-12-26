// dispout_wb.c：画面回读的执行层——取 8 MiB 取帧缓冲、按校准/取帧/读出/释放四个操作跑 VOP2 写回通道，以及
//   Escape 0xE10 的请求与结果。几何与写值全在 dispout_wb_calc.c 的纯函数里，本文件只取前提、写寄存器、等帧开始、
//   核尾段与放缓冲。
// 文档：DSP-SCAN-WB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 设计见 docs/display/scanout/writeback/design.md 的 DSP-SCAN-WB-RUN 一节，寄存器位与厂商做法见同目录 platform.md。
// 序列（持 Disp->Lock）：整段填哨兵 → 寄存器序列 RkgDispCalcWbRun（dispout_wb_calc.c，本文件只接钩子：VOP2 读写、
//   中断同步整表写、等帧开始与逐步记录）→ 写回关上之后读帧区、尾段与 CbCr 停放处 → RkgDispCalcWbJudge 定结论 → 放锁。
//   寄存器序列：门控两位清 0 → 预装填（照厂商 vop2_wb_commit 的写序，提交值 bit14 加本口提交位，整表在中断同步里写，
//   与翻页串行）→ 每个帧开始之后核对地址、因子与 WB_CTRL0 的 [9:1]，最多两个；装不上就不打开、按 NOT_LATCHED 拒绝
//   （备用写法 PORT_SYS 只在诊断开关 Parameters\DiagWbCommitSys 为 1 时才试）→ 打开，每个帧开始之后核对 WB_CTRL0 的
//   生效 bit0，最多两个；没生效按 NOT_LATCHED 关闭并拒绝 → 关闭写表（照厂商 vop2_wb_disable 只写 bit14），等到 bit0
//   读回 0（这一帧随之写完）→ 写回关上才把 LUT_PORT_SEL 写回原值，VAR_FREQ_CTRL 与 AUTO_GATING_CTRL 只换回各自的位。
//   超时同样走关闭。帧区全是哨兵（写回一个字也没写）按 NO_WRITE 拒绝，不记极性、不留这一帧。
//   WB_CBR_MST 不再留复位值 0：0 落在 vop_mmu 的保护区，CbCr 通道写一笔就是页错误（开发板实测 iova 0 写缺页）。
//   开发板两次逐步回读：只写 0x4000C000 时两个地址一直是上电值 0（清掉自动门控也一样），写回按 0
//   写到 iova 0；核对保证没装上时写回不被打开。每次取帧写 disp.wb: latch 几行（每种提交写法、打开与关闭各一行，一行上下文）。
// 帧开始的来源是硬件的行计数 dsp_vcnt（SYS_CTRL_STATUS<VP> 的 [28:16]），看到回绕即一个帧开始：它由扫描产生，
//   与中断使能无关（dispout_irq.c 的每口计数只在 FS_FIELD 使能时递增，ControlInterrupt 关掉垂直同步上报后就停）。
//   全部等待共享一个总预算 RkgDispCalcWbBudget（2 × 最多等待次数 × (帧长 + 睡眠粒度)，睡眠粒度取 KeQueryTimeIncrement）；
//   失败收尾的关闭另有同一算法、两次等待的预算。超时按"等帧开始超时"拒绝。不改中断服务例程。
// 日志前缀 disp.wb:；同一拒绝原因只写第一次（Disp->Wb.WbWhySeen 位图），之后只计数。PASSIVE，每次 Escape 一笔。
#include "wddmif.h"
#include "dispout.h"
#include "dispout_wb.h"
#include "dispout_mpo.h"       // RKG_DISP_MPO_CL_CTRL0_OFF：Cluster 窗口的使能位在块首
#include "vopmmu.h"
#include "escape_calc.h"        // RKG_ESC_PHYS_ON：Parameters\DiagPhysAccess 的判定码

// 尾段的哨兵值：取帧前整段填它，取帧后"期望字节数之后"仍应是它。
#define RKG_DISP_WB_SENTINEL          0x5A5A5A5Au
// 等帧开始的采样间隔（缺省帧长按 60 Hz：RKG_DISP_WB_PERIOD_100NS_DEFAULT）。一个帧周期是 100 ns 的中断时间。
//   1 ms 的睡眠实际按时钟中断取整（缺省 15.625 ms），预算按 KeQueryTimeIncrement 计入。
#define RKG_DISP_WB_POLL_100NS        (-10000ll)          // 1 ms

// 诊断开关：Parameters\DiagWbCommitSys 为 REG_DWORD 1 时，第一种提交写法装不上再试 PORT_SYS（不是厂商写法）。
#define RKG_DISP_WB_REG_COMMIT_SYS    L"DiagWbCommitSys"

// 校准结论在显示上下文里的编码：0 = 还没有结论，1 = 厂商读法，2 = TRM 读法，3 = 两种都不是。与 dispout_wb.h 的
//   RKG_DISP_WB_CALIB_*（0/1/2）分开存：0 在后者表示"厂商读法"，在上下文里还要表示"没有结论"。
#define RKG_WB_STATE_NONE        0u
#define RKG_WB_STATE_VENDOR      (RKG_DISP_WB_CALIB_VENDOR + 1u)
#define RKG_WB_STATE_TRM         (RKG_DISP_WB_CALIB_TRM + 1u)
#define RKG_WB_STATE_NEITHER     (RKG_DISP_WB_CALIB_NEITHER + 1u)

// 显示上下文不在时的拒绝只写第一次（没有 Disp->Wb.WbWhySeen 可用）；没有上下文时各原因的"只写第一次"用它。
static volatile LONG RkgWbNoContextRefusals;
static volatile LONG RkgWbNoDispWhySeen;

// 记一次拒绝：对象（端口、缓冲区、请求）与取值一起写，同一原因只写第一次。没有显示上下文时用文件级的位图。
static VOID
RkgWbRefuse (_In_opt_ PRKG_DISP Disp, _In_ uint32_t Why, _In_ ULONG Port, _In_ uint32_t Step, _In_z_ PCSTR Detail)
{
  volatile LONG *Seen = (Disp != NULL) ? &Disp->Wb.WbWhySeen : &RkgWbNoDispWhySeen;

  if (Why >= 32u) {
    return;
  }
  // 返回旧值：旧值为 0 表示这一位是这一次置上的。
  if (InterlockedBitTestAndSet(Seen, (LONG)Why) == 0) {
    GpuLog('W', "disp.wb: port %lu step %lu refused: %s; %s (later refusals of this reason are only counted)",
           Port, Step, RkgDispCalcWbWhyName(Why), Detail);
  }
}

// 一个窗口的使能位：Cluster 窗口的使能位在块首（RKG_DISP_MPO_CL_CTRL0_OFF），ESMART 窗口在 REGION0_CTRL。
static uint32_t
RkgWbWinOn (_In_ PRKG_DISP Disp, _In_ ULONG No)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t           EnOff = RKG_DISP_WIN_REGION0_CTRL_OFF;

  if (No == RKG_DISP_WIN_CLUSTER0 || No == RKG_DISP_WIN_CLUSTER1 || No == RKG_DISP_WIN_CLUSTER2 ||
      No == RKG_DISP_WIN_CLUSTER3) {
    EnOff = RKG_DISP_MPO_CL_CTRL0_OFF;
  }
  if (RkgDispCalcLayerWindow(No, &Win) == 0u) {
    return 0u;
  }
  return (RkgDispVop2ReadReg(Disp, Win.Offset + EnOff) & RKG_DISP_LAYER_WIN_EN) != 0u ? 1u : 0u;
}

// 该口有没有打开的图层：桌面窗口的 WIN_EN，或该口任一已启用的叠加窗口的 WIN_EN。没有图层时写回不工作。
static uint32_t
RkgWbLayerOn (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  ULONG Slot;
  ULONG No;

  No = Disp->Desk.DeskWin[Port];
  if (No != 0u && RkgWbWinOn(Disp, No) != 0u) {
    return 1u;
  }
  for (Slot = 0u; Slot < 2u; Slot++) {
    No = Disp->Plane.MpoOverlayWin[Port][Slot];
    if (No != 0u && RkgWbWinOn(Disp, No) != 0u) {
      return 1u;
    }
  }
  return 0u;
}

// 该口 VP 正在扫的时序的有效区宽高（只读）。宽取 HACT_ST_END 的高半字（起始）与低半字（结束）之差；高取
//   VACT_ST_END 同一口径，隔行时按两场合计（RkgDispCalcScanActive）。
static uint32_t
RkgWbSourceSize (_In_ PRKG_DISP Disp, _In_ ULONG Vp, _Out_ uint32_t *Width, _Out_ uint32_t *Height)
{
  uint32_t Hact;
  uint32_t Vact;
  uint32_t Hs;
  uint32_t He;
  uint32_t Interlaced;

  *Width = 0u;
  *Height = 0u;
  Hact = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_HACT_ST_END(Vp));
  Vact = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_VACT_ST_END(Vp));
  Hs = Hact >> 16;
  He = Hact & 0xFFFFu;
  Interlaced = ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)) & RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE) != 0u)
                   ? 1u : 0u;
  if (He <= Hs) {
    return 0u;
  }
  *Width = He - Hs;
  *Height = RkgDispCalcScanActive(Vact, Interlaced);
  return (*Width != 0u && *Height != 0u) ? 1u : 0u;
}

// 该口的帧长（100 ns）。还没有实测帧长（垂直同步中断关着时 ISR 不记）按 60 Hz。
static uint32_t
RkgWbPeriod100ns (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  uint64_t Period = (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.PortPeriod100ns[Port], 0, 0);

  return (Period != 0u && Period < 10000000u) ? (uint32_t)Period : (uint32_t)RKG_DISP_WB_PERIOD_100NS_DEFAULT;
}

// 等该口一个帧开始：读行计数 dsp_vcnt，看到它回绕（当前值小于上一次）即一个帧开始。行计数由扫描产生，
//   与 FS_FIELD 中断使能无关；VTOTAL 为 0（寄存器还没有时序）时判不了回绕，按超时。EndTime 是这一次等待的
//   截止时刻（100 ns 中断时间）：一次取帧的全部等待共享一个总预算（RkgDispCalcWbBudget）。
//   返回 1 = 等到；0 = 超时。*Waited 累计这一次等到的次数。
static uint32_t
RkgWbWaitFrameStart (_In_ PRKG_DISP Disp, _In_ ULONG Vp, _In_ uint64_t EndTime, _Inout_ uint32_t *Waited)
{
  uint32_t      VtTotal;
  uint32_t      Prev;
  uint32_t      Cur;
  uint64_t      Now;
  LARGE_INTEGER Interval;

  VtTotal = RkgDispCalcVtTotal(RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp)));
  if (VtTotal == 0u || VtTotal > 0x1FFFu) {
    return 0u;                                     // 没有可用的时序：判不了回绕
  }
  Prev = (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> 16) & 0x1FFFu;
  Prev %= VtTotal;
  Interval.QuadPart = RKG_DISP_WB_POLL_100NS;
  for (;;) {
    Cur = (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> 16) & 0x1FFFu;
    Cur %= VtTotal;
    if (Cur < Prev) {
      (*Waited)++;
      return 1u;
    }
    Prev = Cur;
    Now = KeQueryInterruptTime();
    if (Now >= EndTime) {
      return 0u;
    }
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
}

// 尾段里不是哨兵的字节数：从 ExpectedBytes 到 EndBytes，按 32 位字核。区间不成立（不是 4 的倍数、期望大于终点、
//   越出 8 MiB 缓冲）时返回 0。*TailWords 是核过的字数。
static uint32_t
RkgWbTailDirtyBytes (_In_ PRKG_DISP Disp, _In_ uint32_t ExpectedBytes, _In_ uint32_t EndBytes, _Out_ uint32_t *TailWords)
{
  RKG_DISP_WB_TAIL Tail;
  volatile ULONG  *Buf;
  uint32_t         I;
  uint32_t         Written = 0u;

  *TailWords = 0u;
  if (Disp->Wb.WbVa == NULL ||
      RkgDispCalcWbTailCheck(ExpectedBytes, EndBytes, &Tail) == 0u ||
      Tail.Offset > RKG_VOPMMU_WB_SIZE || Tail.Bytes > RKG_VOPMMU_WB_SIZE - Tail.Offset) {
    return 0u;
  }
  KeMemoryBarrier();                               // DMA 写进来的值先全局可见，再读
  Buf = (volatile ULONG *)((PUCHAR)Disp->Wb.WbVa + Tail.Offset);
  for (I = 0u; I < Tail.Bytes / 4u; I++) {
    if (Buf[I] != (ULONG)RKG_DISP_WB_SENTINEL) {
      Written++;
    }
  }
  *TailWords = Tail.Bytes / 4u;
  return Written * 4u;
}

// 取帧缓冲：第一次校准或取帧时取整段 8 MiB（vop_mmu 自管区），重复调用不再取。取页与映射会睡，调用方在 PASSIVE、
//   不持 Disp->Lock（Escape 由 dxgkrnl 串行，释放只在停机与休眠的单线程里，二者不同时发生）。
static uint32_t
RkgWbEnsureBuffer (_Inout_ PRKG_DISP Disp)
{
  PVOID Va = NULL;

  if (Disp->Wb.WbTaken != 0u && Disp->Wb.WbVa != NULL) {
    return RKG_DISP_WB_OK;
  }
  if (Disp->Wb.WbVa != NULL) {
    // 记录与指针不一致（不该出现）：按没有缓冲处理，不重复映射同一段。
    Disp->Wb.WbTaken = 0u;
    return RKG_DISP_WB_ALLOC;
  }
  if (RkgVopMmuSelfAlloc((uint64_t)RKG_VOPMMU_WB_BASE, (uint32_t)RKG_VOPMMU_WB_SIZE, &Va) == 0u) {
    return RKG_DISP_WB_ALLOC;
  }
  Disp->Wb.WbVa = Va;
  Disp->Wb.WbTaken = 1u;
  Disp->Wb.WbHaveFrame = 0u;
  return RKG_DISP_WB_OK;
}

// ---- 逐步记录（诊断） ----------------------------------------------------------------------------------------------
// 每一步读一次：该口 dsp_vcnt、WB_CTRL0、WB_YRGB_MST、WB_CBR_MST、LUT_PORT_SEL、系统中断 0 的写回三位、该口
//   POST_BUF_EMPTY，以及 vop_mmu 组 0（AXI0，写回所在的总线）的页错误累计。读数是生效值，不是影子：开发板上 WB_CTRL0
//   读回 0x68600000，它的 wb_yrgb_id 字段 0xC 与 iova 0 写缺页的 bus_id 0x0c 相同，而驱动写进影子的是 0xD。看得出
//   预装填与打开各在哪个帧开始生效；页错误累计在哪两步之间增加，写坏地址的那一笔就落在那一段。另记 AUTO_GATING_CTRL
//   的原值、清两位之后的读回与复原之后的读回。每次取帧（成败都）写两行，见 RkgWbTraceLog。
// 步号是 dispout_wb.h 的 RKG_DISP_WB_TRACE_*（寄存器序列在 RkgDispCalcWbRun，经 Trace 钩子回到这里记）：start 填完哨兵、
//   prime 预装填写完、fs1 预装填最后一次核对、arm 打开写完、fs2 打开最后一次核对（使能生效，这一帧被写回）、off 关闭写完、
//   fs3 关闭最后一次核对（关闭生效）。
#define RKG_WB_TRACE_START   RKG_DISP_WB_TRACE_START
#define RKG_WB_TRACE_PRIME   RKG_DISP_WB_TRACE_PRIME
#define RKG_WB_TRACE_STEPS   RKG_DISP_WB_TRACE_STEPS

typedef struct _RKG_WB_TRACE {
  uint32_t Have;                          // 位图：记过的步
  uint32_t Vcnt[RKG_WB_TRACE_STEPS];
  uint32_t Ctrl0[RKG_WB_TRACE_STEPS];
  uint32_t Yrgb[RKG_WB_TRACE_STEPS];
  uint32_t Cbr[RKG_WB_TRACE_STEPS];
  uint32_t Sel[RKG_WB_TRACE_STEPS];
  uint32_t Raw[RKG_WB_TRACE_STEPS];
  uint32_t VpRaw[RKG_WB_TRACE_STEPS];
  uint32_t Mmu[RKG_WB_TRACE_STEPS];       // 组 0 的页错误累计（RkgVopMmuFaultSnap）
  uint32_t Mmu1Start;                     // 组 1 的累计，开头与末尾各一份
  uint32_t Mmu1End;
  uint32_t GateHave;                      // 位 0 = 记过原值，位 1 = 记过清两位之后的读回，位 2 = 记过复原之后的读回
  uint32_t GateOld;                       // AUTO_GATING_CTRL 的原值
  uint32_t GateHeld;                      // 清 bit31 与 bit11 之后的读回
  uint32_t GateEnd;                       // 两位写回原值之后的读回
} RKG_WB_TRACE;

static const char *const RkgWbTraceName[RKG_WB_TRACE_STEPS] = {
    "start", "prime", "fs1", "arm", "fs2", "off", "fs3",
};

static VOID
RkgWbTraceAt (_In_ PRKG_DISP Disp, _In_ ULONG Vp, _Inout_ RKG_WB_TRACE *T, _In_ uint32_t Step)
{
  RKG_VOPMMU_FAULT_SNAP Snap;

  if (Step >= RKG_WB_TRACE_STEPS) {
    return;
  }
  T->Vcnt[Step] = (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> RKG_DISP_VOP2_VCNT_SHIFT) &
                  RKG_DISP_VOP2_VCNT_MASK;
  T->Ctrl0[Step] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_WB_CTRL0);
  T->Yrgb[Step] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_WB_YRGB_MST);
  T->Cbr[Step] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_WB_CBR_MST);
  T->Sel[Step] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_LUT_PORT_SEL);
  T->Raw[Step] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_INTR_RAW_STATUS0) & RKG_DISP_WB_INTR_BITS;
  T->VpRaw[Step] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp)) & RKG_DISP_VOP2_INT_POST_BUF_EMPTY;
  RkgVopMmuFaultSnap(0u, &Snap);
  T->Mmu[Step] = Snap.Total;
  T->Have |= 1u << Step;
}

// 两行：regs 行是每步的 WB_CTRL0/YRGB/CBR/LUT_PORT_SEL 回读；events 行是每步的 dsp_vcnt/写回三位/POST_BUF_EMPTY/
//   组 0 页错误累计之差（相对 start），再接两组页错误之差、组 0 最近一次页错误的 IOVA、方向与 STATUS（[10:6] 主设备号）、
//   尾段、停放处与帧头一页被写的字节数。没记到的步写 "-"。有页错误、新置起的位、停放处被写或序列失败时用 'W'，否则 'I'。
static VOID
RkgWbTraceLog (_In_ ULONG Port, _In_ ULONG Vp, _In_ uint32_t Calib, _In_ const RKG_WB_TRACE *T, _In_ uint32_t Why,
               _In_ uint32_t NewBits, _In_ uint32_t TailDirty, _In_ uint32_t GuardDirty, _In_ uint32_t HeadDirty)
{
  RKG_VOPMMU_FAULT_SNAP Snap;
  CHAR                  Regs[400];
  CHAR                  Ev[400];
  CHAR                  Gate[48];
  CHAR                  One[64];
  uint32_t              I;
  uint32_t              Mmu0 = 0u;
  uint32_t              Base = ((T->Have & 1u) != 0u) ? T->Mmu[RKG_WB_TRACE_START] : 0u;
  CHAR                  Level;

  Regs[0] = '\0';
  Ev[0] = '\0';
  Gate[0] = '\0';
  for (I = 0u; I < RKG_WB_TRACE_STEPS; I++) {
    One[0] = '\0';
    if ((T->Have & (1u << I)) == 0u) {
      (VOID)RtlStringCbPrintfA(One, sizeof(One), " %s -", RkgWbTraceName[I]);
      (VOID)RtlStringCbCatA(Regs, sizeof(Regs), One);
      (VOID)RtlStringCbCatA(Ev, sizeof(Ev), One);
      continue;
    }
    (VOID)RtlStringCbPrintfA(One, sizeof(One), " %s %08lx/%08lx/%08lx/%08lx", RkgWbTraceName[I], (ULONG)T->Ctrl0[I],
                             (ULONG)T->Yrgb[I], (ULONG)T->Cbr[I], (ULONG)T->Sel[I]);
    (VOID)RtlStringCbCatA(Regs, sizeof(Regs), One);
    One[0] = '\0';
    (VOID)RtlStringCbPrintfA(One, sizeof(One), " %s %lu/%lx/%lx/+%lu", RkgWbTraceName[I], (ULONG)T->Vcnt[I],
                             (ULONG)T->Raw[I], (ULONG)T->VpRaw[I], (ULONG)(T->Mmu[I] - Base));
    (VOID)RtlStringCbCatA(Ev, sizeof(Ev), One);
    Mmu0 = T->Mmu[I] - Base;
  }
  RkgVopMmuFaultSnap(0u, &Snap);
  Level = (Mmu0 != 0u || (T->Mmu1End - T->Mmu1Start) != 0u || NewBits != 0u || GuardDirty != 0u ||
           Why != RKG_DISP_WB_OK) ? 'W' : 'I';
  for (I = 0u; I < 3u; I++) {
    One[0] = '\0';
    if ((T->GateHave & (1u << I)) == 0u) {
      (VOID)RtlStringCbPrintfA(One, sizeof(One), "%s-", (I == 0u) ? "" : " -> ");
    } else {
      (VOID)RtlStringCbPrintfA(One, sizeof(One), "%s0x%08lx", (I == 0u) ? "" : " -> ",
                               (ULONG)((I == 0u) ? T->GateOld : ((I == 1u) ? T->GateHeld : T->GateEnd)));
    }
    (VOID)RtlStringCbCatA(Gate, sizeof(Gate), One);
  }
  GpuLog(Level, "disp.wb: trace port=%lu vp=%lu %s regs (WB_CTRL0/YRGB_MST/CBR_MST/LUT_PORT_SEL):%s; "
         "AUTO_GATING_CTRL %s (before/held/restored)", Port, Vp, (Calib != 0u) ? "calibration" : "capture", Regs, Gate);
  GpuLog(Level, "disp.wb: trace port=%lu vp=%lu %s events (vcnt/wb_raw/vp_raw/grp0 faults):%s; grp0 +%lu grp1 +%lu, "
         "grp0 last iova 0x%08lx %s STATUS 0x%08lx bus_id 0x%02lx; tail_dirty=%lu uv_guard_written=%lu "
         "yrgb_head_written=%lu new_bits=0x%lx sequence=%s", Port, Vp, (Calib != 0u) ? "calibration" : "capture", Ev, (ULONG)Mmu0,
         (ULONG)(T->Mmu1End - T->Mmu1Start), (ULONG)Snap.Iova, (Snap.Write != 0u) ? "write" : "read",
         (ULONG)Snap.Status, (ULONG)((Snap.Status >> RKG_VOPMMU_ST_BUS_ID_SHIFT) & RKG_VOPMMU_ST_BUS_ID_MASK),
         (ULONG)TailDirty, (ULONG)GuardDirty, (ULONG)HeadDirty, (ULONG)NewBits, RkgDispCalcWbWhyName(Why));
}

// ---- 写表的发出 ----------------------------------------------------------------------------------------------------
// 预装填与打开的提交值带本口提交位，与每帧翻页写的是同一个口的 CFG_DONE：整表放进中断同步里写（与翻页和 ISR 串行，
//   同 dispout_vop2.c 的 RkgDispVop2CommitSync），本口提交不会把翻页写到一半的组装进去，翻页的提交也不会装进写回写到一半
//   的表。同步例程里写完提交值立刻读一次 CFG_DONE（诊断：看提交位是否置上、之后是否自清）。中断没连上时直接写。
typedef struct _RKG_WB_SYNC {
  PRKG_DISP                 Disp;
  const RKG_DISP_WIN_WRITE *W;
  uint32_t                  N;
  uint32_t                  DoneAfter;    // 写完最后一笔之后立刻读回的 CFG_DONE
} RKG_WB_SYNC;

// 同步例程（DIRQL，持中断锁）：按表的次序逐笔整字写，再读 CFG_DONE。只写寄存器，不拿锁、不分配、不写日志。
static BOOLEAN
RkgWbSyncRun (_In_ PVOID Ctx)
{
  RKG_WB_SYNC *S = (RKG_WB_SYNC *)Ctx;
  uint32_t     I;

  for (I = 0u; I < S->N; I++) {
    RkgDispVop2WriteReg(S->Disp, S->W[I].Off, S->W[I].Val);
  }
  S->DoneAfter = RkgDispVop2ReadReg(S->Disp, RKG_DISP_VOP2_CFG_DONE);
  return TRUE;
}

// 按写表的次序整笔写（装填写表的最后一笔是提交值），回写完之后立刻读到的 CFG_DONE。
static uint32_t
RkgWbWriteSync (_In_ PRKG_DISP Disp, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ uint32_t N)
{
  RKG_WB_SYNC S;
  PGPU_DEVICE Dev = Disp->Owner;

  S.Disp = Disp;
  S.W = W;
  S.N = N;
  S.DoneAfter = 0u;
  if (Dev == NULL || !Dev->IrqConnected || !RkgDxgkSynchronize(Dev, RkgWbSyncRun, &S)) {
    (VOID)RkgWbSyncRun(&S);
  }
  return S.DoneAfter;
}

// ---- 寄存器序列的钩子（dispout_wb_calc.c 的 RkgDispCalcWbRun） ---------------------------------------------------------
// 上下文：显示上下文、口号、主预算的截止时刻（序列开始时定）、失败收尾的预算（第一次用到时才起算）与逐步记录。
typedef struct _RKG_WB_HOOK_CTX {
  PRKG_DISP     Disp;
  ULONG         Vp;
  uint64_t      End;          // 主预算的截止时刻（100 ns 中断时间）
  uint64_t      FailBudget;   // 失败收尾的预算长度
  uint64_t      FailEnd;      // 失败收尾的截止时刻；0 = 还没起算
  uint32_t      Waited;       // RkgWbWaitFrameStart 的计数（与 RKG_DISP_WB_RUN 的 Waited 同数，只留作核对）
  RKG_WB_TRACE *Trace;
} RKG_WB_HOOK_CTX;

static uint32_t
RkgWbHookRead (_In_ void *Ctx, _In_ uint32_t Off)
{
  return RkgDispVop2ReadReg(((RKG_WB_HOOK_CTX *)Ctx)->Disp, Off);
}

static void
RkgWbHookWrite (_In_ void *Ctx, _In_ uint32_t Off, _In_ uint32_t Val)
{
  RkgDispVop2WriteReg(((RKG_WB_HOOK_CTX *)Ctx)->Disp, Off, Val);
}

static uint32_t
RkgWbHookWriteSync (_In_ void *Ctx, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ uint32_t N)
{
  return RkgWbWriteSync(((RKG_WB_HOOK_CTX *)Ctx)->Disp, W, N);
}

static uint32_t
RkgWbHookWaitFs (_In_ void *Ctx, _In_ uint32_t Failsafe)
{
  RKG_WB_HOOK_CTX *C = (RKG_WB_HOOK_CTX *)Ctx;

  if (Failsafe != 0u) {
    if (C->FailEnd == 0u) {
      C->FailEnd = KeQueryInterruptTime() + C->FailBudget;
    }
    return RkgWbWaitFrameStart(C->Disp, C->Vp, C->FailEnd, &C->Waited);
  }
  return RkgWbWaitFrameStart(C->Disp, C->Vp, C->End, &C->Waited);
}

static void
RkgWbHookTrace (_In_ void *Ctx, _In_ uint32_t Step)
{
  RKG_WB_HOOK_CTX *C = (RKG_WB_HOOK_CTX *)Ctx;

  RkgWbTraceAt(C->Disp, C->Vp, C->Trace, Step);
}

static const RKG_DISP_WB_HOOKS RkgWbHooks = {
  RkgWbHookRead, RkgWbHookWrite, RkgWbHookWriteSync, RkgWbHookWaitFs, RkgWbHookTrace,
};

// 诊断开关 Parameters\DiagWbCommitSys：每次校准与取帧之前重读（不持锁，PASSIVE）。只有 REG_DWORD 1 算开，没有这个值、
//   类型不对或别的取值都按关，与 DiagPhysAccess 同一口径。开着时第一种提交写法装不上才再试 PORT_SYS（不是厂商写法）。
static uint32_t
RkgWbDiagCommitSys (VOID)
{
  HANDLE   Key = NULL;
  ULONG    Val = 0;
  NTSTATUS St;

  St = GpuRegOpenParameters(KEY_READ, &Key);
  if (!NT_SUCCESS(St)) {
    return 0u;
  }
  St = GpuRegQueryULong(Key, RKG_DISP_WB_REG_COMMIT_SYS, &Val);
  ZwClose(Key);
  return (NT_SUCCESS(St) && Val == 1u) ? 1u : 0u;
}

// 帧区 [Start, End) 里有没有不是哨兵的字（数到第一个就停）：0 = 整段仍是哨兵，写回一个字也没写进来。区间不成立时返回 0。
static uint32_t
RkgWbAnyWritten (_In_ PRKG_DISP Disp, _In_ uint32_t Start, _In_ uint32_t End)
{
  RKG_DISP_WB_TAIL Range;
  volatile ULONG  *Buf;
  uint32_t         I;

  if (Disp->Wb.WbVa == NULL || RkgDispCalcWbTailCheck(Start, End, &Range) == 0u ||
      Range.Offset > RKG_VOPMMU_WB_SIZE || Range.Bytes > RKG_VOPMMU_WB_SIZE - Range.Offset) {
    return 0u;
  }
  KeMemoryBarrier();                               // DMA 写进来的值先全局可见，再读
  Buf = (volatile ULONG *)((PUCHAR)Disp->Wb.WbVa + Range.Offset);
  for (I = 0u; I < Range.Bytes / 4u; I++) {
    if (Buf[I] != (ULONG)RKG_DISP_WB_SENTINEL) {
      return 1u;
    }
  }
  return 0u;
}

// ---- 装载核对的记录（诊断） ----------------------------------------------------------------------------------------
// 序列的读数在 RKG_DISP_WB_RUN 里：每种预装填写法与打开各一份（写前与写完立刻的 CFG_DONE、写前的 dsp_vcnt、每个帧开始
//   之后的 dsp_vcnt、CFG_DONE 与 WB_CTRL0/XSPD_FACTOR/YRGB_MST/CBR_MST 的生效值），关闭之后等了几个帧开始、写回是否关上、
//   LUT_PORT_SEL 是否写回原值。这里另记一份上下文：POWER_CTRL、该口 SYS_CTRL_STATUS 与 PMU 的写回存储器电源
//   （SUBMEM_PWR_GATE_SFTCON2 的 bit6、SUBMEM_PWR_GATE_STS 的 bit26）。下一次上板据此分开几种假设：提交位写上之后有没有
//   自清、地址与使能是不是晚一帧才装上、全局提交使能 bit15 是否为 1、写回存储器是否断电。
typedef struct _RKG_WB_LATCH_CTX {
  uint32_t PowerCtrl;
  uint32_t Status;                   // 该口 SYS_CTRL_STATUS 原值
  uint32_t PmuHave;                  // 1 = 读到了 PMU 的两个寄存器
  uint32_t PmuSftcon2;
  uint32_t PmuSts;
} RKG_WB_LATCH_CTX;

// 上下文：取帧开始时读一次（只读）。PMU 窗口在设备对象上（Disp->Owner->Pmu），没映射时不读。
static VOID
RkgWbLatchContext (_In_ PRKG_DISP Disp, _In_ ULONG Vp, _Out_ RKG_WB_LATCH_CTX *L)
{
  PGPU_DEVICE Dev = Disp->Owner;

  L->PowerCtrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_POWER_CTRL);
  L->Status = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp));
  L->PmuHave = 0u;
  L->PmuSftcon2 = 0u;
  L->PmuSts = 0u;
  if (Dev != NULL && Dev->Pmu != NULL) {
    L->PmuSftcon2 = (uint32_t)READ_REGISTER_ULONG(&Dev->Pmu[RKG_DISP_PMU1_SUBMEM_SFTCON2 / sizeof(ULONG)]);
    L->PmuSts = (uint32_t)READ_REGISTER_ULONG(&Dev->Pmu[RKG_DISP_PMU1_SUBMEM_STS / sizeof(ULONG)]);
    L->PmuHave = 1u;
  }
}

// 一次写表之后每个帧开始的读数拼成一段：" fs#k vcnt .. CFG_DONE 0x.. reads ctrl0/xspd/yrgb/cbr;"，一个都没等到时写
//   " no frame start seen;"。
static VOID
RkgWbFsText (_Out_writes_(Size) CHAR *Buf, _In_ size_t Size, _In_ const RKG_DISP_WB_TRY *Tr)
{
  CHAR     One[96];
  uint32_t K;

  Buf[0] = '\0';
  for (K = 0u; K < Tr->Seen && K < RKG_DISP_WB_LATCH_FS; K++) {
    One[0] = '\0';
    (VOID)RtlStringCbPrintfA(One, sizeof(One), " fs#%lu vcnt %lu CFG_DONE 0x%08lx reads %08lx/%08lx/%08lx/%08lx;",
                             (ULONG)(K + 1u), (ULONG)Tr->Fs[K].Vcnt, (ULONG)Tr->Fs[K].Done, (ULONG)Tr->Fs[K].Ctrl0,
                             (ULONG)Tr->Fs[K].Xspd, (ULONG)Tr->Fs[K].Yrgb, (ULONG)Tr->Fs[K].Cbr);
    (VOID)RtlStringCbCatA(Buf, Size, One);
  }
  if (Tr->Seen == 0u) {
    (VOID)RtlStringCbCopyA(Buf, Size, " no frame start seen;");
  }
}

// 每种预装填写法一行、打开一行（写过打开表时）、关闭一行、上下文一行。全部一次通过（第一种写法与打开都在第一个帧开始
//   生效、写回关上）是 'I'，其余是 'W'。格式见诊断 escape 参考的 0xE10 一节。
static VOID
RkgWbLatchLog (_In_ ULONG Port, _In_ ULONG Vp, _In_ uint32_t Calib, _In_ uint32_t Flags, _In_ const RKG_DISP_WB_RUN *R,
               _In_ const RKG_WB_LATCH_CTX *L)
{
  CHAR     Fs[200];
  CHAR     Pmu[112];
  uint32_t I;
  CHAR     Level = (R->Why == RKG_DISP_WB_OK && R->Tries == 1u && R->Try[0].Latched != 0u && R->Try[0].Seen == 1u &&
                    R->On.Latched != 0u && R->On.Seen == 1u && R->Closed != 0u) ? 'I' : 'W';
  PCSTR    What = (Calib != 0u) ? "calibration" : "capture";

  for (I = 0u; I < R->Tries && I < RKG_DISP_WB_COMMIT_MODES; I++) {
    const RKG_DISP_WB_TRY *Tr = &R->Try[I];

    RkgWbFsText(Fs, sizeof(Fs), Tr);
    GpuLog(Level, "disp.wb: latch port=%lu vp=%lu %s try %lu/%lu commit 0x%08lx: CFG_DONE 0x%08lx before, 0x%08lx after "
           "the write (vcnt %lu);%s wrote %08lx/%08lx/%08lx/%08lx (WB_CTRL0/XSPD_FACTOR/YRGB_MST/CBR_MST); %s%lu",
           Port, Vp, What, (ULONG)(I + 1u), (ULONG)R->Tries, (ULONG)Tr->Commit, (ULONG)Tr->DoneBefore,
           (ULONG)Tr->DoneAfter, (ULONG)Tr->VcntWrite, Fs, (ULONG)R->Wrote[0], (ULONG)R->Wrote[1], (ULONG)R->Wrote[2],
           (ULONG)R->Wrote[3], (Tr->Latched != 0u) ? "latched at fs#" : "not latched after frame starts: ",
           (ULONG)Tr->Seen);
  }
  if (R->ArmWritten != 0u) {
    RkgWbFsText(Fs, sizeof(Fs), &R->On);
    GpuLog(Level, "disp.wb: latch port=%lu vp=%lu %s enable commit 0x%08lx: CFG_DONE 0x%08lx before, 0x%08lx after the "
           "write (vcnt %lu);%s wrote WB_CTRL0 %08lx; %s%lu", Port, Vp, What, (ULONG)R->On.Commit,
           (ULONG)R->On.DoneBefore, (ULONG)R->On.DoneAfter, (ULONG)R->On.VcntWrite, Fs, (ULONG)(R->Wrote[0] | 1u),
           (R->On.Latched != 0u) ? "enabled at fs#" : "not enabled after frame starts: ", (ULONG)R->On.Seen);
  }
  GpuLog(Level, "disp.wb: latch port=%lu vp=%lu %s close: off table %s, %lu frame start(s) after it, writeback %s, "
         "LUT_PORT_SEL %s; %lu frame start(s) in all, result %s at step %lu", Port, Vp, What,
         (R->OffWritten != 0u) ? "written" : "not needed (never enabled)", (ULONG)R->OffSeen,
         (R->Closed != 0u) ? "off (WB_CTRL0 bit0 reads 0)" : "still enabled (WB_CTRL0 bit0 reads 1)",
         (R->SelRestored != 0u) ? "restored" : "left at the writeback port (vp_id is not switched while it may run)",
         (ULONG)R->Waited, RkgDispCalcWbWhyName(R->Why), (ULONG)R->Step);
  Pmu[0] = '\0';
  if (L->PmuHave != 0u) {
    (VOID)RtlStringCbPrintfA(Pmu, sizeof(Pmu), "PMU SUBMEM_PWR_GATE_SFTCON2 0x%08lx (vopwb_mem_dwn_sftena %lu), STS "
                             "0x%08lx (vopwb_mem_dwn_stat %lu)", (ULONG)L->PmuSftcon2,
                             (ULONG)((L->PmuSftcon2 & RKG_DISP_PMU1_SUBMEM_SFTCON2_VOPWB) != 0u),
                             (ULONG)L->PmuSts, (ULONG)((L->PmuSts & RKG_DISP_PMU1_SUBMEM_STS_VOPWB) != 0u));
  } else {
    (VOID)RtlStringCbCopyA(Pmu, sizeof(Pmu), "PMU not mapped");
  }
  GpuLog(Level, "disp.wb: latch port=%lu vp=%lu %s context: AUTO_GATING_CTRL 0x%08lx -> 0x%08lx, POWER_CTRL 0x%08lx, "
         "VAR_FREQ_CTRL 0x%08lx, LUT_PORT_SEL 0x%08lx, SYS_CTRL_STATUS%lu 0x%08lx, %s, PORT_SYS fallback %s", Port, Vp,
         What, (ULONG)R->GateOld, (ULONG)R->GateHeld, (ULONG)L->PowerCtrl, (ULONG)R->FreqOld, (ULONG)R->SelOld, Vp,
         (ULONG)L->Status, Pmu,
         ((Flags & RKG_DISP_WB_RUN_TRY_SYS) != 0u) ? "on (Parameters\\DiagWbCommitSys is 1)" : "off");
}

// 序列拒绝（NOT_LATCHED）的细节：按停在哪一段写写入值与读回值。
static VOID
RkgWbNotLatchedDetail (_Out_writes_(Size) CHAR *Detail, _In_ size_t Size, _In_ uint32_t Flags,
                       _In_ const RKG_DISP_WB_RUN *R)
{
  Detail[0] = '\0';
  if (R->ArmWritten == 0u && R->Tries != 0u) {
    const RKG_DISP_WB_TRY     *Tr = &R->Try[R->Tries - 1u];
    const RKG_DISP_WB_FS_READ *F = &Tr->Fs[(Tr->Seen != 0u) ? (Tr->Seen - 1u) : 0u];

    (VOID)RtlStringCbPrintfA(Detail, Size,
                             "%lu commit value(s) tried (last 0x%08lx), each waited up to %u frame starts%s; then "
                             "WB_YRGB_MST reads 0x%08lx (wrote 0x%08lx), WB_CBR_MST 0x%08lx (wrote 0x%08lx), WB_CTRL0 "
                             "0x%08lx (wrote 0x%08lx), CFG_DONE 0x%08lx; the writeback is never enabled (see the "
                             "disp.wb: latch lines)", (ULONG)R->Tries, (ULONG)Tr->Commit, (unsigned)RKG_DISP_WB_LATCH_FS,
                             ((Flags & RKG_DISP_WB_RUN_TRY_SYS) != 0u) ? "" :
                                 " (PORT_SYS not tried: Parameters\\DiagWbCommitSys is not 1)",
                             (ULONG)F->Yrgb, (ULONG)R->Wrote[2], (ULONG)F->Cbr, (ULONG)R->Wrote[3], (ULONG)F->Ctrl0,
                             (ULONG)R->Wrote[0], (ULONG)F->Done);
  } else if (R->ArmWritten != 0u && R->On.Latched == 0u) {
    const RKG_DISP_WB_FS_READ *F = &R->On.Fs[(R->On.Seen != 0u) ? (R->On.Seen - 1u) : 0u];

    (VOID)RtlStringCbPrintfA(Detail, Size,
                             "the enable commit 0x%08lx was written, but after %lu frame start(s) WB_CTRL0 reads 0x%08lx "
                             "(wrote 0x%08lx), WB_YRGB_MST 0x%08lx, CFG_DONE 0x%08lx; the off table was written and the "
                             "writeback reads %s (see the disp.wb: latch lines)", (ULONG)R->On.Commit,
                             (ULONG)R->On.Seen, (ULONG)F->Ctrl0, (ULONG)(R->Wrote[0] | 1u), (ULONG)F->Yrgb,
                             (ULONG)F->Done, (R->Closed != 0u) ? "off" : "still enabled");
  } else {
    (VOID)RtlStringCbPrintfA(Detail, Size,
                             "the writeback was enabled at fs#%lu, but WB_CTRL0 bit0 still reads 1 after the off commit "
                             "and %lu frame start(s); LUT_PORT_SEL is left at the writeback port, the frame is not used",
                             (ULONG)R->On.Seen, (ULONG)R->OffSeen);
  }
}

// 跑一次取帧（校准与常规取帧共用）。前提已由调用方核过。Calib = 1 时取半宽帧，尾段核到 SrcW × OutH × 4；
//   否则尾段核到 CbCr 停放处的起点。持 Disp->Lock 跑寄存器序列（RkgDispCalcWbRun）；帧区、尾段与停放处在锁内、
//   写回关上之后读（缓冲不再被硬件写），判定在 RkgDispCalcWbJudge。
//   返回原因码；Out 的固定部分由调用方先填版本，本函数填几何、读数与尾段。
static uint32_t
RkgWbRunCapture (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_WB_PLAN *Plan, _In_ uint32_t SrcW,
                 _In_ uint32_t SrcH, _In_ uint32_t Calib, _Inout_ rkgpu_esc_disp_wb_out *Out)
{
  ULONG                 Vp = Plan->Vp;
  uint32_t              Period = RkgWbPeriod100ns(Disp, Port);
  uint32_t              Tick = (uint32_t)KeQueryTimeIncrement();
  uint32_t              Flags = (RkgWbDiagCommitSys() != 0u) ? RKG_DISP_WB_RUN_TRY_SYS : 0u;
  uint32_t              Step;
  uint32_t              Why;
  uint32_t              FrameWritten = 0u;
  uint32_t              TailDirty = 0u;
  uint32_t              TailWords = 0u;
  uint32_t              GuardDirty = 0u;
  uint32_t              GuardWords = 0u;
  uint32_t              HeadDirty = 0u;
  uint32_t              HeadWords = 0u;
  uint32_t              Polarity = RKG_DISP_WB_POL_UNKNOWN;
  uint32_t              Verdict;
  uint64_t              T0 = GpuNowUs();
  RKG_WB_TRACE          Trace;
  RKG_WB_LATCH_CTX      Lc;
  RKG_WB_HOOK_CTX       Hc;
  RKG_DISP_WB_RUN       R;
  RKG_VOPMMU_FAULT_SNAP Snap1;
  CHAR                  Detail[352];

  RtlZeroMemory(&Trace, sizeof(Trace));
  RtlZeroMemory(&Hc, sizeof(Hc));
  Hc.Disp = Disp;
  Hc.Vp = Vp;
  Hc.Trace = &Trace;
  Hc.FailBudget = RkgDispCalcWbBudget(Period, Tick, RKG_DISP_WB_LATCH_FS);

  RkgLockAcquire(&Disp->Lock);
  Disp->Wb.WbHaveFrame = 0u;

  RtlFillMemory(Disp->Wb.WbVa, (SIZE_T)RKG_VOPMMU_WB_SIZE, 0x5Au);
  KeMemoryBarrier();                               // 哨兵先对写回 DMA 可见，再打开写回

  RkgVopMmuFaultSnap(1u, &Snap1);
  Trace.Mmu1Start = Snap1.Total;
  RkgWbLatchContext(Disp, Vp, &Lc);
  Hc.End = KeQueryInterruptTime() + RkgDispCalcWbBudget(Period, Tick, RKG_DISP_WB_RUN_WAITS(Flags));
  Why = RkgDispCalcWbRun(&RkgWbHooks, &Hc, Plan, Flags, &R);
  Step = R.Step;
  Trace.GateOld = R.GateOld;
  Trace.GateHeld = R.GateHeld;
  Trace.GateEnd = R.GateEnd;
  Trace.GateHave = (R.Tries != 0u) ? 7u : 0u;

  // 帧区、尾段与停放处在锁内读：读完缓冲再放锁，与 RkgDispWbRelease 互斥（释放取同一把锁之后才置空指针并还页）。
  //   序列成功时写回已关上（WB_CTRL0 的生效 bit0 读到 0），缓冲不再被写。CbCr 停放处另数：ARGB888 不该写它，被写只写
  //   日志，不判 TAIL_DIRTY（它不在任何一帧的 YRGB 范围里）。
  if (Why == RKG_DISP_WB_OK) {
    Step = RKGPU_DISP_WB_STEP_TAIL;
    FrameWritten = RkgWbAnyWritten(Disp, 0u, Plan->Bytes);
    GuardDirty = RkgWbTailDirtyBytes(Disp, RKG_DISP_WB_UV_GUARD_OFF, (uint32_t)RKG_VOPMMU_WB_SIZE, &GuardWords);
    if (Calib != 0u) {
      uint32_t End = SrcW * Plan->OutH * RKG_DISP_WB_BYTES_PER_PIXEL;   // 整帧末尾（源宽 × 输出高 × 4）
      TailDirty = RkgWbTailDirtyBytes(Disp, Plan->Bytes, End, &TailWords);
    } else {
      TailDirty = RkgWbTailDirtyBytes(Disp, Plan->Bytes, RKG_DISP_WB_UV_GUARD_OFF, &TailWords);
    }
    Why = RkgDispCalcWbJudge(Calib, FrameWritten, TailWords, TailDirty / 4u, R.NewBits, &Polarity);
    // 极性只在判定给出 VENDOR 或 TRM 时记下；两种都不是时记"都不是"（取帧照样拒绝）；没写、FIFO 满时不动原结论。
    if (Calib != 0u) {
      if (Polarity == RKG_DISP_WB_POL_VENDOR) {
        Disp->Wb.WbCalib = RKG_WB_STATE_VENDOR;
      } else if (Polarity == RKG_DISP_WB_POL_TRM) {
        Disp->Wb.WbCalib = RKG_WB_STATE_TRM;
      } else if (Why == RKG_DISP_WB_CALIB_BAD) {
        Disp->Wb.WbCalib = RKG_WB_STATE_NEITHER;
      }
    }
  }
  // 帧头一页（YRGB 地址处）被写了多少字节，只进追踪行：为 0 时 YRGB 没有写到 WB_YRGB_MST 指的地方。
  HeadDirty = RkgWbTailDirtyBytes(Disp, 0u, (uint32_t)RKG_VOPMMU_PAGE_SIZE, &HeadWords);
  RkgLockRelease(&Disp->Lock);

  // 逐步记录与装载记录在任何结局下都写（含 FIFO 满、没写与超时的拒绝），放在下面按结局返回之前。
  RkgVopMmuFaultSnap(1u, &Snap1);
  Trace.Mmu1End = Snap1.Total;
  RkgWbTraceLog(Port, Vp, Calib, &Trace, Why, R.NewBits, TailDirty, GuardDirty, HeadDirty);
  RkgWbLatchLog(Port, Vp, Calib, Flags, &R, &Lc);

  if (GuardDirty != 0u) {
    GpuLog('W', "disp.wb: port %lu vp %lu: the CbCr channel wrote %lu of the %lu bytes parked at iova 0x%08lx "
           "(WB_CBR_MST) during an ARGB888 %s; ARGB888 should leave them untouched, the frame is judged as usual",
           Port, Vp, GuardDirty, GuardWords * 4u, (ULONG)((uint32_t)RKG_VOPMMU_WB_BASE + RKG_DISP_WB_UV_GUARD_OFF),
           (Calib != 0u) ? "calibration" : "capture");
  }

  Out->FsWaited = R.Waited;
  Out->RawBefore = R.RawBefore;
  Out->RawAfter = R.RawAfter;
  Out->VpRawBefore = R.VpRawBefore;
  Out->VpRawAfter = R.VpRawAfter;
  Out->Step = (Why == RKG_DISP_WB_OK) ? RKGPU_DISP_WB_STEP_NONE : Step;
  Out->TailDirty = 0u;

  Detail[0] = '\0';
  switch (Why) {
    case RKG_DISP_WB_NOT_LATCHED:
      RkgWbNotLatchedDetail(Detail, sizeof(Detail), Flags, &R);
      RkgWbRefuse(Disp, Why, Port, Step, Detail);
      return Why;
    case RKG_DISP_WB_NO_WRITE:
      (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail),
                               "WB_CTRL0 read enabled at fs#%lu after the enable commit 0x%08lx and off again after %lu "
                               "frame start(s), yet the %lu-byte frame at iova 0x%08lx is all sentinel 0x%08lx; neither "
                               "the polarity nor the frame is kept", (ULONG)R.On.Seen, (ULONG)R.On.Commit,
                               (ULONG)R.OffSeen, (ULONG)Plan->Bytes, (ULONG)RKG_VOPMMU_WB_BASE,
                               (ULONG)RKG_DISP_WB_SENTINEL);
      RkgWbRefuse(Disp, Why, Port, Step, Detail);
      return Why;
    case RKG_DISP_WB_FIFO_FULL:
      (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail),
                               "a writeback FIFO-full bit or the port's POST_BUF_EMPTY became set during the capture "
                               "(raw 0x%lx -> 0x%lx, vp raw 0x%lx -> 0x%lx); the frame is discarded", (ULONG)R.RawBase,
                               (ULONG)R.RawAfter, (ULONG)R.VpRawBase, (ULONG)R.VpRawAfter);
      RkgWbRefuse(Disp, Why, Port, Step, Detail);
      return Why;
    case RKG_DISP_WB_OK:
    case RKG_DISP_WB_CALIB_BAD:
    case RKG_DISP_WB_TAIL_DIRTY:
      break;
    default:
      return Why;                                  // 超时与参数错误：调用方按原因写拒绝行
  }

  if (Calib != 0u) {
    Verdict = RkgDispCalcWbCalibVerdict(TailWords, TailDirty / 4u);
    GpuLog('I', "disp.wb: calibration port=%lu vp=%lu src=%lux%lu out=%lux%lu verdict=%s tail_dirty=0 tail_words=%lu "
           "tail_written=%lu fs_waited=%lu us=%lu raw=0x%lx/0x%lx vp_raw=0x%lx/0x%lx uv_guard_written=%lu", Port, Vp,
           SrcW, SrcH, Plan->OutW, Plan->OutH,
           (Verdict == RKG_DISP_WB_CALIB_VENDOR) ? "vendor" : ((Verdict == RKG_DISP_WB_CALIB_TRM) ? "trm" : "neither"),
           TailWords, TailDirty / 4u, R.Waited, (uint32_t)(GpuNowUs() - T0), (ULONG)R.RawBefore, (ULONG)R.RawAfter,
           (ULONG)R.VpRawBefore, (ULONG)R.VpRawAfter, GuardDirty);
    return Why;                                    // OK 或 CALIB_BAD（Step 已是 TAIL）
  }

  Out->TailDirty = TailDirty;
  if (Why == RKG_DISP_WB_TAIL_DIRTY) {
    return Why;
  }
  GpuLog('I', "disp.wb: capture port=%lu vp=%lu src=%lux%lu out=%lux%lu scale_x=%lu ythrow=%lu polarity=%s "
         "fs_waited=%lu us=%lu raw=0x%lx/0x%lx vp_raw=0x%lx/0x%lx tail_dirty=0 uv_guard_written=%lu", Port, Vp, SrcW,
         SrcH, Plan->OutW, Plan->OutH, Plan->ScaleX, Plan->ThrowY,
         (Out->Polarity == RKG_DISP_WB_POL_VENDOR) ? "vendor" : ((Out->Polarity == RKG_DISP_WB_POL_TRM) ? "trm" : "unknown"),
         R.Waited, (uint32_t)(GpuNowUs() - T0), (ULONG)R.RawBefore, (ULONG)R.RawAfter, (ULONG)R.VpRawBefore,
         (ULONG)R.VpRawAfter, GuardDirty);
  return RKG_DISP_WB_OK;
}

// 校准：优先入参的口，其次另一个口；只挑在出帧、有打开的图层且有效宽不超过 1920 的口（两种读法下写出的字节数都
//   不超过缓冲）。已经有的结论直接返回，不访问硬件。
static uint32_t
RkgWbCalibrate (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Inout_ rkgpu_esc_disp_wb_out *Out)
{
  RKG_DISP_WB_PLAN Plan;
  uint32_t         Why = RKG_DISP_WB_PORT_OFF;
  uint32_t         K;
  uint32_t         I;

  if (Disp->Wb.WbCalib == RKG_WB_STATE_VENDOR || Disp->Wb.WbCalib == RKG_WB_STATE_TRM) {
    Out->Polarity = (Disp->Wb.WbCalib == RKG_WB_STATE_VENDOR) ? RKG_DISP_WB_POL_VENDOR : RKG_DISP_WB_POL_TRM;
    Out->Reason = RKG_DISP_WB_OK;
    return RKG_DISP_WB_OK;
  }
  for (I = 0u; I < RKG_DISP_PORT_COUNT; I++) {
    ULONG Cand = (I == 0u) ? Port : ((Port == RKG_DISP_PORT0) ? RKG_DISP_PORT1 : RKG_DISP_PORT0);
    ULONG Vp = RkgDispPortHw[Cand].Vp;
    uint32_t Width;
    uint32_t Height;

    if (Cand >= RKG_DISP_PORT_COUNT || RkgDispVpScanning(Disp, Vp) == 0u || RkgWbLayerOn(Disp, Cand) == 0u) {
      continue;
    }
    if (RkgWbSourceSize(Disp, Vp, &Width, &Height) == 0u) {
      continue;
    }
    if (Width > RKG_DISP_WB_MAX_WIDTH) {
      Why = RKG_DISP_WB_CALIB_WIDE;
      continue;                                    // 这一口太宽，试另一个口
    }
    K = RkgDispCalcWbPlan(Vp, Width, Height, RKG_DISP_WB_POL_VENDOR, 1u, &Plan);
    if (K != RKG_DISP_WB_OK) {
      Why = K;
      continue;
    }
    Out->Port = Cand;
    Out->Vp = Vp;
    Out->SrcW = Width;
    Out->SrcH = Height;
    Out->OutW = Plan.OutW;
    Out->OutH = Plan.OutH;
    Out->Stride = Plan.Stride;
    Out->Format = RKGPU_DISP_WB_FORMAT_ARGB888;
    Out->ScaleX = Plan.ScaleX;
    Out->YThrow = Plan.ThrowY;
    K = RkgWbEnsureBuffer(Disp);
    if (K != RKG_DISP_WB_OK) {
      return K;
    }
    K = RkgWbRunCapture(Disp, Cand, &Plan, Width, Height, 1u, Out);
    Out->Polarity = (Disp->Wb.WbCalib == RKG_WB_STATE_VENDOR)
                        ? RKG_DISP_WB_POL_VENDOR
                        : ((Disp->Wb.WbCalib == RKG_WB_STATE_TRM) ? RKG_DISP_WB_POL_TRM : RKG_DISP_WB_POL_UNKNOWN);
    if (K != RKG_DISP_WB_OK) {
      return K;
    }
    Out->Reason = RKG_DISP_WB_OK;
    return RKG_DISP_WB_OK;
  }
  return Why;
}

// 常规取帧：前提由 Escape 核过，这里取几何、取缓冲、跑序列、核尾段。
static uint32_t
RkgWbCapture (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Inout_ rkgpu_esc_disp_wb_out *Out)
{
  RKG_DISP_WB_PLAN Plan;
  ULONG            Vp = RkgDispPortHw[Port].Vp;
  uint32_t         Width;
  uint32_t         Height;
  uint32_t         Polarity;
  uint32_t         Why;

  if (RkgWbSourceSize(Disp, Vp, &Width, &Height) == 0u) {
    return RKG_DISP_WB_SIZE;
  }
  Polarity = (Disp->Wb.WbCalib == RKG_WB_STATE_VENDOR)
                 ? RKG_DISP_WB_POL_VENDOR
                 : ((Disp->Wb.WbCalib == RKG_WB_STATE_TRM) ? RKG_DISP_WB_POL_TRM : RKG_DISP_WB_POL_UNKNOWN);
  Why = RkgDispCalcWbPlan(Vp, Width, Height, Polarity, 0u, &Plan);
  if (Why != RKG_DISP_WB_OK) {
    return Why;
  }
  Why = RkgWbEnsureBuffer(Disp);
  if (Why != RKG_DISP_WB_OK) {
    return Why;
  }
  Out->Port = Port;
  Out->Vp = Vp;
  Out->SrcW = Width;
  Out->SrcH = Height;
  Out->OutW = Plan.OutW;
  Out->OutH = Plan.OutH;
  Out->Stride = Plan.Stride;
  Out->Format = RKGPU_DISP_WB_FORMAT_ARGB888;
  Out->ScaleX = Plan.ScaleX;
  Out->YThrow = Plan.ThrowY;
  Out->Polarity = Polarity;
  Why = RkgWbRunCapture(Disp, Port, &Plan, Width, Height, 0u, Out);
  if (Why == RKG_DISP_WB_OK) {
    Disp->Wb.WbHaveFrame = 1u;
    Disp->Wb.WbSeq++;
    Disp->Wb.WbTailDirty = Out->TailDirty;
    Disp->Wb.WbSrcW = Width;
    Disp->Wb.WbSrcH = Height;
    Disp->Wb.WbOutW = Plan.OutW;
    Disp->Wb.WbOutH = Plan.OutH;
    Disp->Wb.WbPort = Port;
    Disp->Wb.WbVp = Vp;
    Out->Seq = Disp->Wb.WbSeq;
  }
  return Why;
}

// 释放 8 MiB 取帧缓冲（停设备、设备移除与进休眠时调，可重复调）。取 Disp->Lock 之后放页；页表未建时
//   RkgVopMmuSelfFree 只清小表，不访问硬件。
VOID
RkgDispWbRelease (_Inout_opt_ PRKG_DISP Disp)
{
  PVOID Va;

  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  Va = Disp->Wb.WbVa;
  Disp->Wb.WbVa = NULL;
  Disp->Wb.WbTaken = 0u;
  Disp->Wb.WbHaveFrame = 0u;
  RkgLockRelease(&Disp->Lock);
  if (Va != NULL) {
    RkgVopMmuSelfFree((uint64_t)RKG_VOPMMU_WB_BASE);
    GpuLog('I', "disp.wb: the 8 MiB frame buffer at iova 0x%08x is released; the next capture takes it again",
           (ULONG)RKG_VOPMMU_WB_BASE);
  }
}

// 读出：只拷缓冲，不访问硬件。没有成功的取帧、区间越界、信封装不下都拒绝，并写出 Offset、Bytes 与容量。
static uint32_t
RkgWbRead (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const rkgpu_esc_disp_wb_in *In, _Inout_ PRKG_REQ Req,
           _Inout_ rkgpu_esc_disp_wb_out *Out, _Out_ PULONG OutBytes)
{
  CHAR     Detail[192];
  uint32_t Why;
  uint32_t MaxBytes;

  MaxBytes = (Req->Size >= RKGPU_ESC_ARGS_OFFSET + sizeof(*Out))
                 ? (uint32_t)(Req->Size - RKGPU_ESC_ARGS_OFFSET - sizeof(*Out)) : 0u;
  Why = RkgDispCalcWbReadRange(In->Offset, In->Bytes, (uint32_t)RKG_VOPMMU_WB_SIZE, (uint32_t)RKGPU_DISP_WB_READ_MAX);
  if (Why != RKG_DISP_WB_OK) {
    Detail[0] = '\0';
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail),
                             "Offset 0x%lx + Bytes 0x%lx is outside the %u-byte frame buffer (both must be "
                             "multiples of 4 and Bytes must be nonzero)", (ULONG)In->Offset, (ULONG)In->Bytes,
                             (ULONG)RKG_VOPMMU_WB_SIZE);
    RkgWbRefuse(Disp, Why, Port, RKGPU_DISP_WB_STEP_READ, Detail);
    return Why;
  }
  if (In->Bytes > MaxBytes) {
    Detail[0] = '\0';
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail),
                             "Bytes 0x%lx exceeds the %u bytes left in the escape buffer (request size %lu, "
                             "offset 0x%lx)", (ULONG)In->Bytes, MaxBytes, (ULONG)Req->Size, (ULONG)In->Offset);
    RkgWbRefuse(Disp, RKG_DISP_WB_READ_SIZE, Port, RKGPU_DISP_WB_STEP_READ, Detail);
    return RKG_DISP_WB_READ_SIZE;
  }
  RkgLockAcquire(&Disp->Lock);
  if (Disp->Wb.WbHaveFrame == 0u || Disp->Wb.WbVa == NULL) {
    RkgLockRelease(&Disp->Lock);
    Detail[0] = '\0';
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail),
                             "Offset 0x%lx Bytes 0x%lx: no capture has succeeded yet (WbHaveFrame %lu, WbVa %s)",
                             (ULONG)In->Offset, (ULONG)In->Bytes, (ULONG)Disp->Wb.WbHaveFrame,
                             (Disp->Wb.WbVa == NULL) ? "null" : "present");
    RkgWbRefuse(Disp, RKG_DISP_WB_READ_NONE, Port, RKGPU_DISP_WB_STEP_READ, Detail);
    return RKG_DISP_WB_READ_NONE;
  }
  RtlCopyMemory((PUCHAR)Out + sizeof(*Out), (PUCHAR)Disp->Wb.WbVa + In->Offset, (SIZE_T)In->Bytes);
  Out->Port = Disp->Wb.WbPort;
  Out->Vp = Disp->Wb.WbVp;
  Out->SrcW = Disp->Wb.WbSrcW;
  Out->SrcH = Disp->Wb.WbSrcH;
  Out->OutW = Disp->Wb.WbOutW;
  Out->OutH = Disp->Wb.WbOutH;
  Out->Format = RKGPU_DISP_WB_FORMAT_ARGB888;
  Out->Seq = Disp->Wb.WbSeq;
  Out->TailDirty = Disp->Wb.WbTailDirty;
  RkgLockRelease(&Disp->Lock);
  *OutBytes = (ULONG)(sizeof(*Out) + In->Bytes);
  return RKG_DISP_WB_OK;
}

// 把原因码换成这一笔的 NTSTATUS：入参错误与越界按 INVALID_PARAMETER，开关与未就绪按拒绝口径，超时与尾段
//   被写按硬件错误。
static int32_t
RkgWbStatus (_In_ uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_WB_OK:              return STATUS_SUCCESS;
    case RKG_DISP_WB_BAD_ARG:         return STATUS_INVALID_PARAMETER;
    case RKG_DISP_WB_BAD_PORT:        return STATUS_INVALID_PARAMETER;
    case RKG_DISP_WB_BAD_OP:          return STATUS_INVALID_PARAMETER;
    case RKG_DISP_WB_READ_RANGE:      return STATUS_INVALID_PARAMETER;
    case RKG_DISP_WB_READ_SIZE:       return STATUS_BUFFER_TOO_SMALL;
    case RKG_DISP_WB_PHYS_ACCESS_OFF: return STATUS_ACCESS_DENIED;
    case RKG_DISP_WB_POLARITY:        return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_CALIB_BAD:       return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_CALIB_WIDE:      return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_SIZE:            return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_PORT_OFF:        return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_NO_LAYER:        return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_NOT_D0:          return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_NO_CONTEXT:      return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_MMU_NOT_READY:   return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_READ_NONE:       return STATUS_DEVICE_NOT_READY;
    case RKG_DISP_WB_ALLOC:           return STATUS_INSUFFICIENT_RESOURCES;
    case RKG_DISP_WB_FS_TIMEOUT:      return STATUS_IO_TIMEOUT;
    case RKG_DISP_WB_FIFO_FULL:       return STATUS_DEVICE_HARDWARE_ERROR;
    case RKG_DISP_WB_TAIL_DIRTY:      return STATUS_DEVICE_HARDWARE_ERROR;
    case RKG_DISP_WB_NOT_LATCHED:     return STATUS_DEVICE_HARDWARE_ERROR;
    case RKG_DISP_WB_NO_WRITE:        return STATUS_DEVICE_HARDWARE_ERROR;
    default:                          return STATUS_DEVICE_HARDWARE_ERROR;
  }
}

// =====================================================================================================================
// Escape 0xE10 DISP_WB 的处理入口（原型在 wddmif.h 第 10 节，分发在 escape.c 的 WDDM 段）。权限（管理级 + Level 2、
// hDevice、管理员位、令牌、DiagPhysAccess）里前四项由分发层核过，DiagPhysAccess 在这里每次重读。信封 status 恒为
// 成功，每一笔的成败在出参的 Status 与 Reason。PASSIVE。
// =====================================================================================================================
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS
RkgEscDispWb (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_REQ Req, _Out_ PULONG OutBytes)
{
  rkgpu_esc_disp_wb_in   In;
  rkgpu_esc_disp_wb_out *Out;
  PRKG_DISP              Disp = Dev->Disp;
  CHAR                   Detail[192];
  uint64_t               T0 = GpuNowUs();
  uint32_t               Why;
  ULONG                  PhysState = 0u;
  ULONG                  PhysValue = 0u;
  ULONG                  Port;
  ULONG                  Vp;

  *OutBytes = 0;
  if (Req->In == NULL || Req->InSize < sizeof(In) || Req->Size < RKGPU_ESC_ARGS_OFFSET + sizeof(*Out)) {
    return STATUS_INVALID_PARAMETER;             // 码表已核过，防御
  }
  In = *(const rkgpu_esc_disp_wb_in *)Req->In;
  Out = (rkgpu_esc_disp_wb_out *)((PUCHAR)Req->Buffer + RKGPU_ESC_ARGS_OFFSET);
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Version = RKGPU_DISP_WB_VERSION;
  Out->Port = In.Port;
  Out->Polarity = RKG_DISP_WB_POL_UNKNOWN;
  *OutBytes = sizeof(*Out);

  Why = RkgDispCalcWbArg(In.Op, In.Port);
  if (Why != RKG_DISP_WB_OK) {
    Detail[0] = '\0';
    (VOID)RtlStringCbPrintfA(Detail, sizeof(Detail),
                             "Op %lu (must be 1 calibrate, 2 capture, 3 read or 4 release), Port %lu (port table "
                             "0..%u)", (ULONG)In.Op, (ULONG)In.Port, (ULONG)(RKG_DISP_PORT_COUNT - 1u));
    Out->Reason = Why;
    Out->Status = RkgWbStatus(Why);
    Out->Step = RKGPU_DISP_WB_STEP_GATE;
    RkgWbRefuse(Disp, Why, In.Port, RKGPU_DISP_WB_STEP_GATE, Detail);
    Out->ElapsedUs = (uint32_t)(GpuNowUs() - T0);
    return STATUS_SUCCESS;
  }
  Port = In.Port;
  Vp = RkgDispPortHw[Port].Vp;
  Out->Vp = Vp;

  // 开关 Parameters\DiagPhysAccess 每一笔重读（与 0x811、0x812 同一读法与判据）。
  GpuDiagPhysAccessRefresh(Dev, &PhysState, &PhysValue);
  if (PhysState != RKG_ESC_PHYS_ON) {
    Out->Reason = RKG_DISP_WB_PHYS_ACCESS_OFF;
    Out->Status = STATUS_ACCESS_DENIED;
    Out->Step = RKGPU_DISP_WB_STEP_GATE;
    RkgWbRefuse(Disp, RKG_DISP_WB_PHYS_ACCESS_OFF, Port, RKGPU_DISP_WB_STEP_GATE,
                "Parameters\\DiagPhysAccess is not REG_DWORD 1; the writeback frame buffer is not touched");
    Out->ElapsedUs = (uint32_t)(GpuNowUs() - T0);
    return STATUS_SUCCESS;
  }

  // 释放：没有显示上下文时也算成功（没有可放的缓冲）。
  if (In.Op == RKGPU_DISP_WB_OP_RELEASE) {
    if (Disp != NULL) {
      RkgDispWbRelease(Disp);
      GpuLog('I', "disp.wb: release requested: the 8 MiB frame buffer is released (the next capture takes it again)");
    }
    Out->Reason = RKG_DISP_WB_OK;
    Out->Status = STATUS_SUCCESS;
    Out->ElapsedUs = (uint32_t)(GpuNowUs() - T0);
    return STATUS_SUCCESS;
  }

  if (Disp == NULL) {
    Out->Reason = RKG_DISP_WB_NO_CONTEXT;
    Out->Status = STATUS_DEVICE_NOT_READY;
    Out->Step = RKGPU_DISP_WB_STEP_GATE;
    if (InterlockedIncrement(&RkgWbNoContextRefusals) == 1) {
      GpuLog('W', "disp.wb: refused: the display context is absent (Dev->Disp is NULL), op %lu, port %lu; later "
             "refusals of this reason are only counted", In.Op, Port);
    }
    Out->ElapsedUs = (uint32_t)(GpuNowUs() - T0);
    return STATUS_SUCCESS;
  }

  // 读出：只拷缓冲，不访问硬件。不需要 D0、端口点亮这一组前提（读的是取帧缓冲的映射与内容）。
  if (In.Op == RKGPU_DISP_WB_OP_READ) {
    Why = RkgWbRead(Disp, Port, &In, Req, Out, OutBytes);
    Out->Reason = Why;
    Out->Status = RkgWbStatus(Why);
    Out->Step = (Why == RKG_DISP_WB_OK) ? RKGPU_DISP_WB_STEP_NONE : RKGPU_DISP_WB_STEP_READ;
    Out->ElapsedUs = (uint32_t)(GpuNowUs() - T0);
    return STATUS_SUCCESS;
  }

  // 取帧与校准：前提按文档的次序核对（D0、显示上下文、端口在出帧、该口有图层、vop_mmu 就绪、极性已定）。
  //   校准不受"极性已定"这一条限制（它的目的就是定极性），"端口在出帧、有图层"由它逐口挑的时候核。
  Why = RkgDispCalcWbGate(Port, (Dev->PowerState == PowerDeviceD0) ? 1u : 0u, 1u,
                          (In.Op == RKGPU_DISP_WB_OP_CALIBRATE) ? 1u : RkgDispVpScanning(Disp, Vp),
                          (In.Op == RKGPU_DISP_WB_OP_CALIBRATE) ? 1u : RkgWbLayerOn(Disp, Port), RkgVopMmuReady(),
                          (In.Op == RKGPU_DISP_WB_OP_CALIBRATE)
                              ? RKG_DISP_WB_POL_VENDOR
                              : ((Disp->Wb.WbCalib == RKG_WB_STATE_VENDOR)
                                     ? RKG_DISP_WB_POL_VENDOR
                                     : ((Disp->Wb.WbCalib == RKG_WB_STATE_TRM) ? RKG_DISP_WB_POL_TRM
                                                                               : RKG_DISP_WB_POL_UNKNOWN)));
  if (Why != RKG_DISP_WB_OK) {
    Out->Reason = Why;
    Out->Status = RkgWbStatus(Why);
    Out->Step = RKGPU_DISP_WB_STEP_GATE;
    RkgWbRefuse(Disp, Why, Port, RKGPU_DISP_WB_STEP_GATE,
                (Why == RKG_DISP_WB_PORT_OFF) ? "RkgDispVpScanning reports the port is not scanning" :
                (Why == RKG_DISP_WB_NO_LAYER) ? "the desktop window and the overlay windows of the port are off" :
                (Why == RKG_DISP_WB_MMU_NOT_READY) ? "RkgVopMmuReady is 0" :
                (Why == RKG_DISP_WB_NOT_D0) ? "the adapter power state is not D0" :
                (Why == RKG_DISP_WB_POLARITY) ? "x-scale polarity has no vendor or trm conclusion yet" : "");
    Out->ElapsedUs = (uint32_t)(GpuNowUs() - T0);
    return STATUS_SUCCESS;
  }

  if (In.Op == RKGPU_DISP_WB_OP_CALIBRATE) {
    Why = RkgWbCalibrate(Disp, Port, Out);
    Out->Seq = Disp->Wb.WbSeq;
  } else {
    Why = RkgWbCapture(Disp, Port, Out);
  }
  Out->Reason = Why;
  Out->Status = RkgWbStatus(Why);
  if (Why == RKG_DISP_WB_CALIB_BAD) {
    Out->Polarity = RKG_DISP_WB_POL_UNKNOWN;
    RkgWbRefuse(Disp, Why, Out->Port, (Out->Step != RKGPU_DISP_WB_STEP_NONE) ? Out->Step : RKGPU_DISP_WB_STEP_TAIL,
                "the calibration tail is partly written: neither the vendor read nor the trm read matches");
  } else if (Why != RKG_DISP_WB_OK) {
    RkgWbRefuse(Disp, Why, Port, (Out->Step != RKGPU_DISP_WB_STEP_NONE) ? Out->Step : RKGPU_DISP_WB_STEP_GATE,
                (Why == RKG_DISP_WB_FS_TIMEOUT) ? "the port did not produce the frame starts within the wait budget" :
                (Why == RKG_DISP_WB_FIFO_FULL) ? "a writeback interrupt bit became set during the capture" :
                (Why == RKG_DISP_WB_TAIL_DIRTY) ? "the bytes past the expected frame size are not all the sentinel" :
                (Why == RKG_DISP_WB_NOT_LATCHED) ? "the writeback registers did not take the written values" :
                (Why == RKG_DISP_WB_NO_WRITE) ? "the frame range holds only the sentinel after the writeback ran" :
                (Why == RKG_DISP_WB_CALIB_WIDE) ? "no scanning port is 1920 wide or narrower" :
                (Why == RKG_DISP_WB_ALLOC) ? "RkgVopMmuSelfAlloc could not take the 8 MiB buffer" :
                (Why == RKG_DISP_WB_SIZE) ? "the port timing has no usable active area or the output size is refused" :
                "the sequence failed");
  }
  Out->ElapsedUs = (uint32_t)(GpuNowUs() - T0);
  return STATUS_SUCCESS;
}
