// dispout_cursor.c：硬件光标——光标缓冲、光标图层的启停；形状与位置。
// 文档：DSP-SCAN-CURS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// HwCursor = 1 时取 64 KiB 作光标缓冲：vop_mmu 就绪后由本驱动取 64 KiB 非分页页并映射到自管区的 IOVA
// 0x00400000，扫描地址是 IOVA；未就绪时光标不开，系统画软件光标。
// 两个口各有一个光标窗口，作本口最上层的普通平面：第一个口是
// ESMART3，设备启动时绑上、停止设备时解绑；第二个口是 ESMART1，随第二个口的桌面窗口绑上与撤回。两个口的绑定与撤回是
// dispout_vop2.c 的同一条路径（RkgDispCursorLayerBind / RkgDispCursorLayerUnbind）。
// 两个指针 DDI 把形状转成预乘 ARGB 写进缓冲的一个槽，位置按每个口桌面窗口的几何裁剪、平移或缩放后写光标窗口的
// 扫描地址、尺寸与 DSP_ST，隐藏时关窗口。纯函数在 dispout_calc.c（主机单测 test/hosttest_disp.c）。
//
// 形状与位置按源各记一份：系统对每个源分别调两个 DDI，指针挪去另一台再回来时不一定重发形状。窗口按口开：一个口的
// 窗口显示为它提供画面的那个源（Tgt[].Feed）的形状；复制模式下一个源接两个口，两个口各开一个窗口、扫同一个槽。一个源接着
// 的目标里有一个没有可用的光标图层时，这个源的形状整个不收（那个源由系统画软件光标），别的源不受影响。目标 2（DP）
// 没有光标图层，源同时接着目标 2 时同样整个不收。
// 该开没开的每条原因（RkgDispCalcCursorGate 按固定顺序回的第一条）每个口第一次写一行取值，之后只计数；窗口由关到开、
// 由开到关各写一行。
//
// IRQL 与并发：两个指针 DDI 都是 _IRQL_requires_(PASSIVE_LEVEL) [SDK: d3dkmddi.h]，所以拿 Disp->Lock，与换模式、
// 整组写回、热插拔线程互斥；持锁时不拿 CtlLock，也不分配。位置一帧可能来好几次，日志限频。
// 光标窗口的写组与本口 CFG_DONE 经中断同步（DxgkCbSynchronizeExecution）整笔做，与 DIRQL 的翻页串行，任一方的
// CFG_DONE 都不会提交另一方写到一半的组（RkgDispVop2CommitSync）。
#include "wddmif.h"                                  // RkgDiagCountDdi 与 RKG_DDI_SETPOINTER*（两个 DDI 照旧计次数）
#include "dispout.h"
#include "vopmmu.h"                                  // RKG_VOPMMU_CURSOR_BASE、RkgVopMmuReady 与 RkgVopMmuSelfAlloc / RkgVopMmuSelfFree：光标缓冲的固定 IOVA

#define RKG_DISP_CURSOR_LOG_FIRST  16u     // 指针 DDI 的日志：前 16 次逐条，之后每 256 次一条（同 ddi.c 的 RkgObs）

static volatile LONG64 RkgDispCursorSeen;  // HwCursor = 0 时每个 DDI 第一次被调的标记（只记一行）
static volatile LONG mDpShapeSeen;         // 源 2（DP）没有光标窗口，第一次被拒时写一行（与其他源的形状计数无关）

// 光标缓冲清成全透明（ARGB 全 0）。缓冲在写合并映射的自管区里，只做对齐的 32 位 volatile 写。
// 取页时整块已清零；这里再清一次，绑上之后第一个口一定看不到这块缓冲里的东西。
static VOID
RkgDispCursorClear (_In_ PVOID Va, _In_ ULONG Len)
{
  volatile ULONG *P = (volatile ULONG *)Va;
  ULONG           I;

  for (I = 0; I < Len / sizeof(ULONG); I++) {
    P[I] = 0;
  }
  KeMemoryBarrier();                         // 清零要在 VOP2 开始读这块之前全局可见
}

// 光标缓冲在不在自管区的 IOVA 上：就绪时（vop_mmu 承载可上屏缓冲）缓冲由本驱动取页、
// 映射在光标区间的起点 0x00400000；未就绪时不开硬件光标。
static ULONG
RkgDispCursorMapped (_In_ PRKG_DISP Disp)
{
  return (Disp->Pointer.CursorPa == (ULONG64)RKG_VOPMMU_CURSOR_BASE) ? 1u : 0u;
}

// 第 Slot 个 16 KiB 槽的扫描地址。未就绪时是物理地址，就绪后是自管区的 IOVA（VOP2 分页开着，寄存器要写 IOVA）。
// 参数不合格时返回 0（调用者按"没有可写的地址"处理）。
static uint64_t
RkgDispCursorSlotPa (_In_ PRKG_DISP Disp, _In_ ULONG Slot)
{
  uint64_t Addr = 0;

  if (RkgDispCalcCursorSlotAddr(Disp->Pointer.CursorPa, Slot, RkgDispCursorMapped(Disp), &Addr) == 0u) {
    return 0;
  }
  return Addr;
}

// 按 W 写一个口的光标窗口（读改写只动掩码里的位，底值取软件缓存），再发一笔本口的 CFG_DONE。写组与 CFG_DONE 在
// 中断同步里整笔做（RkgDispVop2Settle），与 DIRQL 的翻页串行：翻页的 CFG_DONE 不会把光标写到一半的组提交出去，
// 光标的 CFG_DONE 也不会提交翻页写到一半的整张表。Wait 时等提交位自清：换形状后旧槽要等 VOP2 换走才能再写。
// 位置更新不等（PASSIVE 也不该每次挪鼠标都睡一帧），下一笔 CFG_DONE 会把没赶上的一起带上。
// 返回 TRUE = 已提交（Wait 时还要自清）；FALSE = 提交没确认（Wait 时 100 ms 内没自清）。
static BOOLEAN
RkgDispCursorEmit (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ uint32_t N,
                   _In_ BOOLEAN Wait)
{
  RKG_DISP_VOP2_SETTLE S;

  return RkgDispVop2Settle(Disp, Port, W, (ULONG)N, Wait ? 0u : RKG_DISP_SETTLE_NOWAIT, 0u, NULL, NULL, &S);
}

// 新形状写进哪个槽：两个源都没在用（这个源自己的旧槽在扫描地址换过去之前还在被扫，另一个源的槽里是它的形状），
// 两个口开着的窗口也没在扫（一次换槽没确认时，口的记录停在旧槽，旧槽可能还在被扫）。三个槽都被占时退回只避开两个源
// 的槽：只在换槽没确认、口多半已不取数时出现。调用方持 Disp->Lock。
static ULONG
RkgDispCursorPickSlot (_In_ PRKG_DISP Disp)
{
  ULONG S;
  ULONG P;
  BOOLEAN Busy;

  for (S = RKG_DISP_CURSOR_SLOT_A; S < RKG_DISP_CURSOR_SLOTS; S++) {
    Busy = (S == Disp->Pointer.CursorSrc[0].Slot || S == Disp->Pointer.CursorSrc[1].Slot) ? TRUE : FALSE;
    for (P = 0; P < RKG_DISP_PORT_COUNT && !Busy; P++) {
      Busy = (Disp->Pointer.CursorPort[P].WinOn != 0 && Disp->Pointer.CursorPort[P].Slot == S) ? TRUE : FALSE;
    }
    if (!Busy) {
      return S;
    }
  }
  return RkgDispCalcCursorFreeSlot(Disp->Pointer.CursorSrc[0].Slot, Disp->Pointer.CursorSrc[1].Slot);
}

// 一个口的光标图层绑着没有。
static ULONG
RkgDispCursorBound (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  return Disp->Pointer.CursorLayer[Port].Bound;
}

// 一个口的光标图层可不可用（收不收接着这个口的源的形状）：有光标缓冲、上一次绑定没有被拒。第二个口的图层随桌面窗口
// 绑上与撤回，口关着或桌面还没绑时不算不可用，形状照收，绑上之后按当前状态写窗口；第一个口在启动时绑，绑定被拒或整组
// 写回之后不重绑时记为被拒。
static ULONG
RkgDispCursorUsable (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  return (Disp->Pointer.CursorPa != 0 && Disp->Pointer.CursorLayer[Port].Failed == 0) ? 1u : 0u;
}

// 为目标 2（DP）提供画面的源。目标 2 没有光标图层：源同时接着它时（复制）形状整个不收，系统对这个源画软件光标，DP 屏上
// 才有指针。目标 2 没有向系统报告（开关 DpPort = 0）时返回 RKG_DISP_FEED_NONE，判定与没有第三个目标时逐项相同。
// 调用方持 Disp->Lock（Tgt[].Feed 的写入方也持这把锁）。
static ULONG
RkgDispCursorDpFeed (_In_ PRKG_DISP Disp)
{
  return RkgDispTargetValid(Disp, RKG_DISP_TGT_DP) ? Disp->Tgt[RKG_DISP_TGT_DP].Feed : RKG_DISP_FEED_NONE;
}

// 一个口桌面窗口的几何：有记录时取记录（源宽高、桌面在本口有效区里的目标矩形）；没有记录时按 1:1 取本口当前窗口的
// 宽高（第一个口 Port0Win、第二个口 Port1Win，换模式与写回都会改它），再不知道时取为本口提供画面的源的提交模式。
// 调用方持 Disp->Lock，几何记录的写入方也持这把锁，直接读。返回 FALSE = 宽高都不知道。
static BOOLEAN
RkgDispCursorGeom (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const PRKG_DISP_SOURCE Src, _Out_ RKG_DISP_WIN_GEOM *Geom)
{
  uint32_t W = 0;
  uint32_t H = 0;
  uint32_t Pitch = 0;
  LONG64   Win;

  if (Disp->Desk.DeskGeomValid[Port] != 0u) {
    *Geom = Disp->Desk.DeskGeom[Port];
    return TRUE;
  }
  Win = InterlockedCompareExchange64((Port == RKG_DISP_PORT0) ? &Disp->Port0.Port0Win : &Disp->Port1.Port1Win, 0, 0);
  if (RkgDispCalcPort0WinUnpack((uint64_t)Win, &W, &H, &Pitch) == 0u && Src != NULL) {
    W = Src->Mode.Width;
    H = Src->Mode.Height;
  }
  RtlZeroMemory(Geom, sizeof(*Geom));
  if (W == 0u || H == 0u) {
    return FALSE;
  }
  RkgDispCalcGeomIdentity(W, H, W * 4u, Geom);
  return TRUE;
}

// 一个口的光标窗口该不该开、开在哪：本口的光标图层绑着、为本口提供画面的源装了形状、系统最近一次对这个源说可见、这个源
// 接的口都有可用的光标图层且不旋转、有一部分在屏内。哪一条不成立由 RkgDispCalcCursorGate 按这个顺序判，*Why 回
// 第一条不成立的（RkgDispCursorWhyLog 照它写取值行）；源核对排在旋转之前。源与口的对应每次都按 Tgt[].Feed 的现值判，
// 插拔与重新提交改了对应，下一次调用就按新对应判。第一个口顺带更新 Cursor.Visible 与 Cursor.X/Y。
static BOOLEAN
RkgDispCursorWant (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ RKG_DISP_CURSOR_PLACE *Place, _Out_ uint32_t *Why)
{
  PRKG_DISP_SOURCE     Src = NULL;
  PRKG_DISP_CURSOR_SRC Cs = NULL;
  RKG_DISP_WIN_GEOM    Geom;
  ULONG                Feed = Disp->Tgt[Port].Feed;
  uint32_t             Res;
  uint32_t             Ports = 0;
  uint32_t             Rotated = 0;
  uint32_t             SourceOk = 0;
  uint32_t             PlaceOk = 0;

  RtlZeroMemory(Place, sizeof(*Place));
  if (Port == RKG_DISP_PORT0) {
    Disp->Pointer.Cursor.Visible = 0;
  }
  if (Feed < RKG_DISP_SRC_COUNT) {
    Src = &Disp->Src[Feed];
    Cs = &Disp->Pointer.CursorSrc[Feed];
    Res = RkgDispCalcCursorPorts(Feed, Disp->Tgt[RKG_DISP_PORT0].Feed, Disp->Tgt[RKG_DISP_PORT1].Feed,
                                 RkgDispCursorDpFeed(Disp), RkgDispCursorUsable(Disp, RKG_DISP_PORT0),
                                 RkgDispCursorUsable(Disp, RKG_DISP_PORT1), Src->Mode.Rotation, &Ports);
    // 源核对与旋转分开拆：回 REJ_SOURCE 或 REJ_UNBOUND 才算源不成立，只带旋转（REJ_ROTATION）时源仍算成立，门禁判定才报得出
    // rotated；两者都不成立时门禁判定按顺序报源。
    SourceOk = (Res == RKG_DISP_CSHAPE_REJ_SOURCE || Res == RKG_DISP_CSHAPE_REJ_UNBOUND) ? 0u : 1u;
    Rotated = (Src->Mode.Rotation != 0u && Src->Mode.Rotation != 1u) ? 1u : 0u;
    if (Cs->ShapeOk != 0 && RkgDispCursorGeom(Disp, Port, Src, &Geom)) {
      PlaceOk = RkgDispCalcCursorPlaceGeom(Cs->ReqX, Cs->ReqY, Cs->Width, Cs->Height, &Geom, Place);
    }
  }
  // 源不可见时这个源的全部平面关着，光标窗口按"隐藏"处理（与指针 DDI 的 Visible = 0 同一条原因）。
  *Why = RkgDispCalcCursorGate(RkgDispCursorBound(Disp, Port), (Cs != NULL) ? Cs->ShapeOk : 0u, (Cs != NULL) ? 1u : 0u,
                               (Cs != NULL && !RkgDispPortHidden(Disp, Port)) ? Cs->ReqVisible : 0u, SourceOk, Rotated,
                               PlaceOk);
  if (*Why != RKG_DISP_CWIN_OK) {
    return FALSE;
  }
  if (Port == RKG_DISP_PORT0) {
    Disp->Pointer.Cursor.Visible = 1;
    Disp->Pointer.Cursor.X = Place->DstX;
    Disp->Pointer.Cursor.Y = Place->DstY;
  }
  return TRUE;
}

// 窗口该开没开的原因：同一个口的同一原因第一次写出判定用到的取值，之后只计数。
// 调用方持 Disp->Lock。
static VOID
RkgDispCursorWhyLog (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Why)
{
  PRKG_DISP_SOURCE     Src;
  PRKG_DISP_CURSOR_SRC Cs;
  RKG_DISP_WIN_GEOM    Geom;
  ULONG                Feed = Disp->Tgt[Port].Feed;

  if (Why >= RKG_DISP_CWIN_REASONS || ++Disp->Pointer.CursorWinRej[Port][Why] != 1u) {
    return;
  }
  Src = (Feed < RKG_DISP_SRC_COUNT) ? &Disp->Src[Feed] : NULL;
  Cs = (Feed < RKG_DISP_SRC_COUNT) ? &Disp->Pointer.CursorSrc[Feed] : NULL;
  switch (Why) {
    case RKG_DISP_CWIN_UNBOUND:
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window stays off: %s (layer bound %lu, bind rejected %lu) "
             "(reason logged once, later ones counted)", Port, RkgDispCalcCursorWinName(Why),
             RkgDispCursorBound(Disp, Port), Disp->Pointer.CursorLayer[Port].Failed);
      break;
    case RKG_DISP_CWIN_NOSHAPE:
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window stays off: %s (source %lu, slot %lu, last declined shape "
             "source %lu, 255 = none) (reason logged once, later ones counted)", Port, RkgDispCalcCursorWinName(Why),
             Feed, (Cs != NULL) ? Cs->Slot : 0u, Disp->Pointer.CursorDeclSrc);
      break;
    case RKG_DISP_CWIN_INVSRC:
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window stays off: %s (target %lu feed %lu) (reason logged once, "
             "later ones counted)", Port, RkgDispCalcCursorWinName(Why), Port, Feed);
      break;
    case RKG_DISP_CWIN_HIDDEN:
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window stays off: %s (source %lu visible request %lu, source "
             "hidden %lu, last request (%ld,%ld)) (reason logged once, later ones counted)", Port,
             RkgDispCalcCursorWinName(Why), Feed, (Cs != NULL) ? Cs->ReqVisible : 0u,
             RkgDispPortHidden(Disp, Port) ? 1u : 0u, (Cs != NULL) ? Cs->ReqX : 0, (Cs != NULL) ? Cs->ReqY : 0);
      break;
    case RKG_DISP_CWIN_NOPORT:
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window stays off: %s (source %lu, target 0 feed %lu usable %lu, "
             "target 1 feed %lu usable %lu, target 2 feed %lu no cursor layer) (reason logged once, later ones counted)",
             Port, RkgDispCalcCursorWinName(Why), Feed, Disp->Tgt[RKG_DISP_PORT0].Feed,
             RkgDispCursorUsable(Disp, RKG_DISP_PORT0), Disp->Tgt[RKG_DISP_PORT1].Feed,
             RkgDispCursorUsable(Disp, RKG_DISP_PORT1), RkgDispCursorDpFeed(Disp));
      break;
    case RKG_DISP_CWIN_ROTATED:
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window stays off: %s (source %lu, rotation %lu) (reason logged "
             "once, later ones counted)", Port, RkgDispCalcCursorWinName(Why), Feed,
             (Src != NULL) ? Src->Mode.Rotation : 0u);
      break;
    case RKG_DISP_CWIN_OFFSCREEN:
      (VOID)RkgDispCursorGeom(Disp, Port, Src, &Geom);
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window stays off: %s (source %lu request (%ld,%ld), shape %lux%lu, "
             "desktop source %lux%lu shown at (%lu,%lu) %lux%lu) (reason logged once, later ones counted)", Port,
             RkgDispCalcCursorWinName(Why), Feed, (Cs != NULL) ? Cs->ReqX : 0, (Cs != NULL) ? Cs->ReqY : 0,
             (Cs != NULL) ? Cs->Width : 0u, (Cs != NULL) ? Cs->Height : 0u, (ULONG)Geom.SrcW, (ULONG)Geom.SrcH,
             (ULONG)Geom.Plan.DstX, (ULONG)Geom.Plan.DstY, (ULONG)Geom.Plan.DstW, (ULONG)Geom.Plan.DstH);
      break;
    default:
      break;                                 // RKG_DISP_CWIN_OK 进不到这里（只在窗口该开没开时调）
  }
}

// 关一个口开着的光标窗口：只把 WIN_EN 写 0（扫描地址仍指记录里的槽，缩放的各格不动），与本口 CFG_DONE 经中断同步
// 一起发出、不等；记录的槽、放置与缩放标志留着，只把 WinOn 清 0，下一次按当前状态写窗口时不走"没变就不写"的捷径、
// 整组重写。窗口关着时一笔不写。图层的绑定不动。What 是关窗口的原因（日志用）。回写了几笔。调用方持 Disp->Lock。
static uint32_t
RkgDispCursorWinOff (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What)
{
  PRKG_DISP_CURSOR_PORT Cp = &Disp->Pointer.CursorPort[Port];
  RKG_DISP_WIN_WRITE    W[RKG_DISP_LAYER_WRITES];
  uint32_t              N;

  if (Cp->WinOn == 0) {
    return 0;
  }
  N = RkgDispCalcCursorWindowWritesWin(RkgDispCalcCursorWindowOf(Port), RkgDispCursorSlotPa(Disp, Cp->Slot), NULL,
                                       RKG_DISP_CURSOR_WR_MOVE, W, RKG_DISP_LAYER_WRITES);
  if (N != 0u) {
    (VOID)RkgDispCursorEmit(Disp, Port, W, N, FALSE);
    Cp->WinOn = 0;
    GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window off: %s, %lu write(s)", Port, What, (ULONG)N);
  }
  return N;
}

// 把一个口的光标窗口写成当前状态该有的样子。Wait 见 RkgDispCursorEmit（换了槽时用）。窗口的开关、放置与槽都没变时
// 一笔不写：系统每个合成帧都可能调一次位置。该开没开的原因由 RkgDispCursorWhyLog 写（同一原因只第一次）；窗口由关到开、
// 由开到关各写一行（不受位置行的限频，开发板据此判断光标是不是硬件窗口画的）。回写了几笔。调用方持 Disp->Lock。
static uint32_t
RkgDispCursorApply (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Wait)
{
  PRKG_DISP_CURSOR_PORT Cp = &Disp->Pointer.CursorPort[Port];
  RKG_DISP_CURSOR_PLACE Place;
  RKG_DISP_WIN_WRITE    W[RKG_DISP_LAYER_WRITES];
  uint32_t              Window = RkgDispCalcCursorWindowOf(Port);
  uint32_t              Why;
  uint32_t              N;
  ULONG                 Slot;

  if (!RkgDispCursorWant(Disp, Port, &Place, &Why)) {
    RkgDispCursorWhyLog(Disp, Port, Why);
    return RkgDispCursorWinOff(Disp, Port, RkgDispCalcCursorWinName(Why));
  }
  Slot = Disp->Pointer.CursorSrc[Disp->Tgt[Port].Feed].Slot;   // 门禁判定通过：为本口提供画面的源号有效、形状已装
  if (Cp->WinOn != 0 && Cp->Slot == Slot && RtlEqualMemory(&Place, &Cp->Place, sizeof(Place))) {
    return 0;
  }
  N = RkgDispCalcCursorWindowWritesWin(Window, RkgDispCursorSlotPa(Disp, Slot), &Place,
                                       (Cp->Scaled != 0) ? RKG_DISP_CURSOR_WR_MOVE_SCL : RKG_DISP_CURSOR_WR_MOVE, W,
                                       RKG_DISP_LAYER_WRITES);
  if (N != 0u) {
    if (!RkgDispCursorEmit(Disp, Port, W, N, Wait)) {
      // 换槽那一笔没确认生效（Wait 时提交位 100 ms 内没自清）：记录保持旧槽、旧放置与旧开关，不记成已生效。
      // 旧槽可能还在被扫，选新形状的槽时照样避开它（RkgDispCursorPickSlot）；下一次位置或形状调用看到槽不同，
      // 按当前状态整组重写。
      if (++Disp->Pointer.CursorSlotTimeout[Port] == 1u) {
        GpuLog('W', RKG_DISP_LOG_CURSOR " port %lu cursor slot switch %lu -> %lu not confirmed: cfg_done did not clear "
               "within the poll budget, the record stays on slot %lu (window %s) and the next call writes again "
               "(reason logged once, later ones counted)", Port, Cp->Slot, Slot, Cp->Slot, (Cp->WinOn != 0) ? "on" : "off");
      }
      return N;
    }
    if (Cp->WinOn == 0) {
      GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window on at (%lu,%lu) %lux%lu from (%lu,%lu) %lux%lu of slot %lu "
             "(source %lu), %lu write(s)", Port, (ULONG)Place.DstX, (ULONG)Place.DstY, (ULONG)Place.DstW, (ULONG)Place.DstH,
             (ULONG)Place.SrcX, (ULONG)Place.SrcY, (ULONG)Place.Width, (ULONG)Place.Height, Slot, Disp->Tgt[Port].Feed,
             (ULONG)N);
    }
    Cp->WinOn = 1;
    Cp->Slot = Slot;
    Cp->Place = Place;
    // 这一次写进去的放置带不带缩放：带的话，之后 1:1 的放置要把缩放的两笔与隔行取位写回不缩放的值。
    Cp->Scaled = (Place.Factor != RKG_DISP_LAYER_SCL_FACTOR || Place.SclCtrl != RKG_DISP_LAYER_SCL_CTRL || Place.Gt != 0u)
                     ? 1u : 0u;
  }
  return N;
}

// 显示器关着的口，寄存器一概不写。光标每笔 CFG_DONE 都要等提交位自清，而关着的口不会自清，每笔写都会等满轮询预算。
// 事件表（RkgDispCalcPowerEvent）判这件事，调用方持 Disp->Lock。
// 跳过要写原因：Action 是被跳过的那一笔（SetPointerShape / SetPointerPosition），
// 第一次跳过写出对象、字段与取值，之后只计数。
static BOOLEAN
RkgDispCursorMayWrite (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR Action)
{
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_CURSOR)) {
    return FALSE;                             // Cluster 域关着（PwrPdOff）：窗口块不读写，按"口关着"处置（原因行由它写一次）
  }
  if (RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_CURSOR, Port, Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
                            Disp->Mon.PortPowerOff[RKG_DISP_PORT1]) == RKG_DISP_PWR_ACT_SKIP) {
    if (++Disp->Mon.CursorSkipped == 1u) {
      GpuLog('I', RKG_DISP_LOG_CURSOR " %s skipped on port %lu: the port is powered off (PortPowerOff[0] %lu, PortPowerOff[1] "
             "%lu), no cursor register written (CFG_DONE never clears while the port is off); window %s, source %lu "
             "(reason logged once, later skips counted)", Action, Port, Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
             Disp->Mon.PortPowerOff[RKG_DISP_PORT1], (Disp->Pointer.CursorPort[Port].WinOn != 0) ? "on" : "off", Disp->Tgt[Port].Feed);
    }
    return FALSE;
  }
  if (Port == RKG_DISP_PORT0 && RkgDispPort0NotScanning(Disp)) {
    if (++Disp->Mon.CursorSkipped == 1u) {
      GpuLog('I', RKG_DISP_LOG_CURSOR " %s skipped on port 0: port 0 is not scanning (Port0LeftOff %ld, "
             "Port0VpStandby %ld), no cursor register written (CFG_DONE never clears while vp2 is in standby or off); "
             "window %s, source %lu (reason logged once, later skips counted)", Action,
             InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
             InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0),
             (Disp->Pointer.CursorPort[Port].WinOn != 0) ? "on" : "off", Disp->Tgt[Port].Feed);
    }
    return FALSE;
  }
  return TRUE;
}

// 当启动接管时第一个口处于不出帧态而延后了光标图层绑定，待第一个口点亮或唤醒恢复出帧后补做一次绑定。
// 调用条件：PASSIVE_LEVEL，调用方持 Disp->Lock。
VOID
RkgDispCursorPort0BindIfNeeded (_Inout_ PRKG_DISP Disp)
{
  if (Disp == NULL) {
    return;
  }
  if (RkgDispCalcPort0CursorLateBind(Disp->HwCursor, Disp->Pointer.CursorPa,
                                     Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound,
                                     Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Failed,
                                     RkgDispPort0NotScanning(Disp) ? 1u : 0u) == 0u) {
    return;
  }
  if (RkgDispCursorLayerBind(Disp, RKG_DISP_PORT0)) {
    RkgDispCursorPortClosed(Disp, RKG_DISP_PORT0);
    GpuLog('I', RKG_DISP_LOG_CURSOR " cursor layer on: esmart3 bound to port 0 after light-up (buffer %s 0x%016llx)",
           (RkgDispCursorMapped(Disp) != 0u) ? "iova" : "pa", (ULONGLONG)Disp->Pointer.CursorPa);
  }
}

// 第一个口唤醒之后按当前形状与位置补写一次。关闭期间跳过的写入没有别的补做路径：位置更新本来就不等提交，
// 下一笔 CFG_DONE 会一起带上，所以这里只调一次 RkgDispCursorApply（不等提交位），不回放关闭期间收到的每一笔。
// 光标没绑（HwCursor = 0 或图层没绑）或端口 0 仍处于不出帧态时是空操作；启动时延后绑定的光标图层在此处补绑。
// 第二个口不走这里：它的图层在关停时随桌面窗口撤回，唤醒时随桌面窗口重绑并重写窗口。PASSIVE，调用方持 Disp->Lock。
VOID
RkgDispCursorAfterPowerOn (_Inout_ PRKG_DISP Disp)
{
  uint32_t N;

  if (Disp == NULL || RkgDispPort0NotScanning(Disp)) {
    return;
  }
  RkgDispCursorPort0BindIfNeeded(Disp);
  // 关闭期间窗口的标志不可信：形状换过槽而窗口没重写。清 0 让下面的写入不看"没变就不写"那条捷径，按当前状态重写一遍。
  Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn = 0;
  N = RkgDispCursorApply(Disp, RKG_DISP_PORT0, FALSE);
  GpuLog('I', RKG_DISP_LOG_CURSOR " power on: port 0 cursor window written back from the current shape and position (%lu "
         "write(s), window %s, skipped writes while a display was off: %lu)", (ULONG)N,
         (Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn != 0) ? "on" : "off", (ULONG)Disp->Mon.CursorSkipped);
}

// 一个口的光标图层刚绑上之后，按为本口提供画面的源当前的形状与位置把窗口写一遍（第二个口随桌面窗口重绑时调）。
// 绑定把窗口留在关着、不缩放的状态，记录先清成这个状态。PASSIVE，调用方持 Disp->Lock。
VOID
RkgDispCursorPortRefresh (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  uint32_t N = 0;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RtlZeroMemory(&Disp->Pointer.CursorPort[Port], sizeof(Disp->Pointer.CursorPort[Port]));
  if (RkgDispCursorMayWrite(Disp, Port, "cursor layer bind")) {
    N = RkgDispCursorApply(Disp, Port, FALSE);
  }
  GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor layer bound: window written from the current shape and position of "
         "source %lu (%lu write(s), window %s)", Port, Disp->Tgt[Port].Feed, (ULONG)N,
         (Disp->Pointer.CursorPort[Port].WinOn != 0) ? "on" : "off");
}

// 第一个口换模式与关停在进待机之前关本口的光标窗口：参考停用 CRTC 时先停用其上的全部平面
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1011-1050]。只关窗口、不撤回图层：Bound 不变，换模式失败的
// 整组写回、唤醒、10 秒重写回与停止设备照旧按 Bound 判重绑。光标没开（HwCursor = 0、图层没绑）或窗口本来关着时
// 一笔不写。PASSIVE，调用方持 Disp->Lock。
VOID
RkgDispCursorPortOff (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->HwCursor == 0 || RkgDispCursorBound(Disp, Port) == 0) {
    return;
  }
  (VOID)RkgDispCursorWinOff(Disp, Port, What);
}

// 换模式成功之后（第 6 步之后）按为本口提供画面的源当前的形状与位置重开本口的光标窗口；屏幕位置按新的桌面几何重算。
// 与 RkgDispCursorPortRefresh 的区别：图层没有重绑，缩放的各格仍是关窗口之前写的值，记录里的缩放标志留着，
// 1:1 的放置照样把缩放写回不缩放的值。口关着时不写。PASSIVE，调用方持 Disp->Lock。
VOID
RkgDispCursorPortOn (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What)
{
  uint32_t N = 0;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->HwCursor == 0 || RkgDispCursorBound(Disp, Port) == 0) {
    return;
  }
  Disp->Pointer.CursorPort[Port].WinOn = 0;
  if (RkgDispCursorMayWrite(Disp, Port, What)) {
    N = RkgDispCursorApply(Disp, Port, FALSE);
  }
  GpuLog('I', RKG_DISP_LOG_CURSOR " port %lu cursor window written again after %s from the current shape and position of "
         "source %lu (%lu write(s), window %s)", Port, What, Disp->Tgt[Port].Feed, (ULONG)N,
         (Disp->Pointer.CursorPort[Port].WinOn != 0) ? "on" : "off");
}

// 源可见性变了之后把这个源接着的每个口的光标窗口按当前状态写一遍：不可见时关（门禁判定回"隐藏"），重新可见时按形状与位置
// 开。口关着时不写（同指针 DDI）。PASSIVE，调用方持 Disp->Lock。
VOID
RkgDispCursorSourceRefresh (_Inout_ PRKG_DISP Disp, _In_ ULONG Source)
{
  ULONG Port;

  if (Disp == NULL || Disp->Pointer.CursorPa == 0) {
    return;
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if (Disp->Tgt[Port].Feed != Source || RkgDispCursorBound(Disp, Port) == 0 ||
        !RkgDispCursorMayWrite(Disp, Port, "source visibility")) {
      continue;
    }
    (VOID)RkgDispCursorApply(Disp, Port, FALSE);
  }
}

// 源进入立体输出时的硬件光标让出：旧形状立即作废，它接着的 HDMI 口窗口按 ShapeOk = 0 重写成关。DP 不在
// RKG_DISP_PORT_COUNT 里。口当前不可写时记录仍先作废，之后补绑/唤醒按没有形状保持关。PASSIVE，调用方持 Disp->Lock。
VOID
RkgDispCursorStereoYield (_Inout_ PRKG_DISP Disp, _In_ ULONG Source)
{
  PRKG_DISP_CURSOR_SRC Cs;
  ULONG                Port;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Cs = &Disp->Pointer.CursorSrc[Source];
  Disp->Pointer.CursorStereoYielded[Source] = 1;
  Disp->Pointer.CursorDeclSrc = Source;
  Cs->ShapeOk = 0;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if (Disp->Tgt[Port].Feed == Source && RkgDispCursorMayWrite(Disp, Port, "stereo yield")) {
      (VOID)RkgDispCursorApply(Disp, Port, FALSE);
    }
  }
}

// 一个口的光标图层撤回之后清本口窗口的记录：撤回已把窗口关掉。调用方持 Disp->Lock。
VOID
RkgDispCursorPortClosed (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RtlZeroMemory(&Disp->Pointer.CursorPort[Port], sizeof(Disp->Pointer.CursorPort[Port]));
}

// 不收某个形状：计一次，同一原因只写第一次，写出源、标志、尺寸与判定用到的各个取值。
// 被拒的源已装的形状作废、它接着的口的窗口关掉（这个源改由系统画软件光标）；别的源的形状与窗口不动。
static VOID
RkgDispCursorReject (_Inout_ PRKG_DISP Disp, _In_ uint32_t Reason, _In_ const DXGKARG_SETPOINTERSHAPE *S, _In_ uint32_t Xor)
{
  ULONG Src = (S->VidPnSourceId < RKG_DISP_SRC_COUNT) ? (ULONG)S->VidPnSourceId : 0u;

  if (Reason >= RKG_DISP_CSHAPE_REASONS || ++Disp->Pointer.CursorRej[Reason] != 1u) {
    return;
  }
  GpuLog('W', RKG_DISP_LOG_CURSOR " SetPointerShape declined: source %lu flags 0x%lx %lux%lu pitch %lu hot (%lu,%lu): %s "
         "(target 0 feed %lu layer usable %lu, target 1 feed %lu layer usable %lu bound %lu, target 2 feed %lu "
         "no cursor layer, rotation %lu, xor pixels %lu); the installed shape of this source is dropped and its "
         "window(s) closed; STATUS_UNSUCCESSFUL, the system draws this pointer in software (reason logged once, later "
         "ones counted)",
         (ULONG)S->VidPnSourceId, (ULONG)S->Flags.Value, (ULONG)S->Width, (ULONG)S->Height, (ULONG)S->Pitch,
         (ULONG)S->XHot, (ULONG)S->YHot, RkgDispCalcCursorShapeName(Reason), (ULONG)Disp->Tgt[RKG_DISP_PORT0].Feed,
         RkgDispCursorUsable(Disp, RKG_DISP_PORT0), (ULONG)Disp->Tgt[RKG_DISP_PORT1].Feed,
         RkgDispCursorUsable(Disp, RKG_DISP_PORT1), Disp->Pointer.CursorLayer[RKG_DISP_PORT1].Bound, RkgDispCursorDpFeed(Disp),
         Disp->Src[Src].Mode.Rotation, (ULONG)Xor);
}

// HwCursor = 1 时由 RkgDispStart 在接管第一个口之后调（StartDevice 里，QueryAdapterInfo 报段之前）。PASSIVE，不拿锁。
_Use_decl_annotations_
VOID
RkgDispCursorStart (PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  uint64_t  Pa = 0;
  PVOID     Va = NULL;
  ULONG     Mapped = 0;                      // 1 = 缓冲是自管区里的一块（缓冲区地址是 IOVA）

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  if (Disp->HwCursor == 0) {
    // 硬件光标关着时 ESMART3 归图层池。第一个口的桌面在接管时就在扫，这里按池启用叠加窗口
    // （写两个读通道号、总线号与窗口延迟）。开关 Mpo 为 0 或池报不出两个平面时是空操作，不写寄存器。
    RkgDispMpoPoolEnable(Disp, RKG_DISP_PORT0);
    return;                                  // 开关为 0：不扣段、不建缓冲
  }
  if (Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound != 0) {
    return;                                  // 已经绑着（同一次启动里再调）
  }
  if (RkgVopMmuReady() == 0u) {
    // 退役连续块之后光圈是唯一可扫描段；vop_mmu 未就绪时光圈不可用，硬件光标不开，系统画软件光标。
    GpuLog('W', RKG_DISP_LOG_CURSOR " hardware cursor not started: vop_mmu not ready, the aperture segment is "
           "unavailable; the system keeps the software cursor");
    return;
  }
  // 就绪：光标缓冲由本驱动取 64 KiB 非分页页（写合并的系统映射）并映射到自管区，
  // 扫描地址是 IOVA 0x00400000 起的 16 页。取页或写表失败时硬件光标整个不开，系统画软件光标。
  if (!RkgVopMmuSelfAlloc((uint64_t)RKG_VOPMMU_CURSOR_BASE, RKG_DISP_CURSOR_BUF_LEN, &Va)) {
    GpuLog('W', RKG_DISP_LOG_CURSOR " hardware cursor not started: the vop_mmu aperture is ready but the 64 KiB cursor "
           "buffer could not be taken and mapped at iova 0x%08x (see the vopmmu lines); the system keeps the software "
           "cursor", (ULONG)RKG_VOPMMU_CURSOR_BASE);
    return;
  }
  Pa = (uint64_t)RKG_VOPMMU_CURSOR_BASE;
  Mapped = 1;
  RkgDispCursorClear(Va, RKG_DISP_CURSOR_BUF_LEN);
  Disp->Pointer.CursorPa = Pa;
  Disp->Pointer.CursorVa = Va;
  Disp->Pointer.CursorLen = RKG_DISP_CURSOR_BUF_LEN;
  Disp->Pointer.Cursor.Width = RKG_DISP_CURSOR_SIZE;
  Disp->Pointer.Cursor.Height = RKG_DISP_CURSOR_SIZE;
  Disp->Pointer.Cursor.Pitch = RKG_DISP_CURSOR_PITCH;
  Disp->Pointer.Cursor.Format = 2;                   // ARGB（RKG_DISP_CURSOR 的约定：1 = 单色，2 = ARGB）
  Disp->Pointer.Cursor.Visible = 0;                  // 形状还没装：全透明
  RtlZeroMemory(Disp->Pointer.CursorSrc, sizeof(Disp->Pointer.CursorSrc));     // 两个源都还没有形状（槽 0）
  RtlZeroMemory(Disp->Pointer.CursorPort, sizeof(Disp->Pointer.CursorPort));
  Disp->Pointer.CursorDeclSrc = RKG_DISP_FEED_NONE;
  Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Failed = 0;
  Disp->Pointer.CursorLayer[RKG_DISP_PORT0].LastWhy = NULL;
  Disp->Pointer.CursorLayer[RKG_DISP_PORT1].Failed = 0;
  Disp->Pointer.CursorLayer[RKG_DISP_PORT1].LastWhy = NULL;
  if (RkgDispCursorLayerBind(Disp, RKG_DISP_PORT0)) {
    // 绑定把窗口留在关着的状态（扫描地址指全透明的槽 0）；形状与位置到了按当前状态开。
    GpuLog('I', RKG_DISP_LOG_CURSOR " cursor layer on: esmart3 bound to port 0, buffer %s 0x%016llx len 0x%lx (cleared to "
           "transparent); pointer caps reported, shapes go to slots 1 to 3 of the buffer; port 1 gets its cursor layer "
           "(esmart1) each time its desktop window is bound",
           (Mapped != 0) ? "iova mapped by the vop page table" : "pa in the scanout segment tail",
           (ULONGLONG)Pa, (ULONG)RKG_DISP_CURSOR_BUF_LEN);
  } else if (Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Failed == 0) {
    // 推迟：第一个口还没出帧。缓冲（就绪时连同它的 IOVA 映射）留着，CursorPa 不动，点亮后补绑直接用它。
    GpuLog('I', RKG_DISP_LOG_CURSOR " cursor layer deferred on port 0: port 0 is not scanning yet (PortPowerOff %lu, "
           "Port0LeftOff %ld, Port0VpStandby %ld), buffer %s 0x%016llx len 0x%lx reserved and cleared; esmart3 binds when "
           "port 0 lights up",
           Disp->Mon.PortPowerOff[RKG_DISP_PORT0], InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
           InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0), (Mapped != 0) ? "iova" : "pa", (ULONGLONG)Pa,
           (ULONG)RKG_DISP_CURSOR_BUF_LEN);
  } else {
    if (Mapped != 0) {
      // 绑定被拒：这一块已经映射进页表，用不上就放掉（下一次启动重新取），不留一块没有扫描方的缓冲。
      RkgVopMmuSelfFree((uint64_t)RKG_VOPMMU_CURSOR_BASE);
      Disp->Pointer.CursorPa = 0;
      Disp->Pointer.CursorVa = NULL;
      Disp->Pointer.CursorLen = 0;
    }
    GpuLog('W', RKG_DISP_LOG_CURSOR " cursor layer not bound (reason in the disp.vop2 lines above); buffer %s 0x%016llx "
           "is %s, the system keeps the software cursor", (Mapped != 0) ? "iova" : "pa", (ULONGLONG)Pa,
           (Mapped != 0) ? "unmapped and released" : "left in the segment");
  }
}

// RkgDispStop 的光标一步：两条线程都停了之后、整组写回之前。没绑时是空操作。PASSIVE，不拿锁。
// 这一步只解绑第一个口的光标图层；第二个口的随它的桌面窗口撤回（关输出与停设备都走 RkgDispLayerUnbind）。
_Use_decl_annotations_
VOID
RkgDispCursorStop (PRKG_DISP Disp)
{
  ULONG Rej[RKG_DISP_CWIN_REASONS];
  ULONG Total = 0;
  ULONG I;

  if (Disp == NULL) {
    return;
  }
  if (Disp->HwCursor == 0) {
    // 硬件光标关着时 ESMART3 归图层池。停设备这一步关掉第一个口的叠加窗口并写回两个读通道号
    // （RkgDispStop 的关表那一步也会调 RkgDispMpoPoolDisableAll，这里可重复）。
    RkgDispMpoPoolDisable(Disp, RKG_DISP_PORT0);
    return;
  }
  if (Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 0 && Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Ctrl1Saved == 0) {
    if (Disp->Pointer.CursorPa == (ULONG64)RKG_VOPMMU_CURSOR_BASE) {
      // 推迟绑定之后第一个口一直没出帧：图层从没绑过、没有窗口扫这块，映射照样放掉，下一次启动才能重新取这段 IOVA。
      RkgVopMmuSelfFree((uint64_t)RKG_VOPMMU_CURSOR_BASE);
      Disp->Pointer.CursorPa = 0;
      Disp->Pointer.CursorVa = NULL;
      Disp->Pointer.CursorLen = 0;
      GpuLog('I', RKG_DISP_LOG_CURSOR " cursor layer was never bound (port 0 did not light up); buffer iova 0x%08x "
             "unmapped and released", (ULONG)RKG_VOPMMU_CURSOR_BASE);
    }
    return;
  }
  for (I = 0; I < RKG_DISP_CWIN_REASONS; I++) {
    Rej[I] = Disp->Pointer.CursorWinRej[RKG_DISP_PORT0][I] + Disp->Pointer.CursorWinRej[RKG_DISP_PORT1][I];
    Total += Rej[I];
  }
  GpuLog('I', RKG_DISP_LOG_CURSOR " pointer counts: shape %lu (taken %lu; declined: flags %lu, size %lu, pitch %lu, pixels "
         "%lu, xor %lu, unbound %lu, source %lu, rotation %lu), position %lu (%lu with register writes), window stays off "
         "on either port %lu (no shape %lu, hidden %lu, no usable layer on a port of the source %lu, rotated %lu, off "
         "screen %lu, unbound %lu, no source %lu)",
         Disp->Pointer.CursorShapeCalls, Disp->Pointer.CursorShapeTaken, Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_FLAGS],
         Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_SIZE], Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_PITCH],
         Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_PIXELS], Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_XOR],
         Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_UNBOUND], Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_SOURCE],
         Disp->Pointer.CursorRej[RKG_DISP_CSHAPE_REJ_ROTATION], Disp->Pointer.CursorPosCalls, Disp->Pointer.CursorPosWrites, Total,
         Rej[RKG_DISP_CWIN_NOSHAPE], Rej[RKG_DISP_CWIN_HIDDEN], Rej[RKG_DISP_CWIN_NOPORT], Rej[RKG_DISP_CWIN_ROTATED],
         Rej[RKG_DISP_CWIN_OFFSCREEN], Rej[RKG_DISP_CWIN_UNBOUND], Rej[RKG_DISP_CWIN_INVSRC]);
  RkgDispCursorLayerUnbind(Disp, RKG_DISP_PORT0);
  RtlZeroMemory(Disp->Pointer.CursorSrc, sizeof(Disp->Pointer.CursorSrc));   // 形状作废：下一次启动重新清缓冲
  if (Disp->Pointer.CursorPa == (ULONG64)RKG_VOPMMU_CURSOR_BASE) {
    // 就绪时的缓冲是自管区的一块：窗口已经关了，改指哑页并把页与系统映射还掉。
    RkgVopMmuSelfFree((uint64_t)RKG_VOPMMU_CURSOR_BASE);
    Disp->Pointer.CursorPa = 0;
    Disp->Pointer.CursorVa = NULL;
    Disp->Pointer.CursorLen = 0;
  }
  GpuLog('I', RKG_DISP_LOG_CURSOR " cursor layer off: esmart3 unbound from port 0 (window closed, mixer alpha and read ids "
         "written back; the write back that follows restores the layer order from the snapshot)");
}

// 整组写回之后的光标一步（RkgDispCalcCursorAfterRestore 决定做什么）。写回把 ESMART3 的 WIN_EN 与光标混合器写成了快照值，
// 不管重不重绑，窗口都关了：先只改记录（RkgDispCursorLayerForget）。换模式失败与 10 秒重写回之后，写回那一笔 CFG_DONE 已自清
// （Committed）时按绑定的同一条路径重绑（核对按写回之后的现值做），再按当前形状与位置写窗口；屏幕尺寸按写回之后的窗口重算
// （换到 720p 失败时窗口回到 1080p）。没自清时不重绑，原因见 RkgDispCalcCursorAfterRestore。整组写回只写第一个口的项，
// 第二个口的光标图层不受影响。
_Use_decl_annotations_
VOID
RkgDispCursorAfterRestore (PRKG_DISP Disp, uint32_t Kind, BOOLEAN Committed)
{
  PCSTR    Where;
  ULONG    Was;
  uint32_t Act;

  if (Disp == NULL) {
    return;
  }
  if (Disp->HwCursor == 0) {
    // 硬件光标关着时 ESMART3 归图层池。整组写回已把它的 REGION0_CTRL（WIN_EN 0）、CTRL0 与混合器 6
    // 写成快照值，叠加窗口是关的。本口的叠加记录按复位同一口径清掉（RkgDispMpoPortReset：池启用记录、本口池窗口与本口
    // 上的源的翻页记录，经中断同步），DPC 不再把关掉的层报成开着。写回那一笔确认自清后按池重新启用（只写窗口延迟，
    // 窗口等翻页打开）；没自清时不重开，等下一次写回。停设备不重开：之后的交回会按快照写整组项。
    RkgDispMpoPortReset(Disp, RKG_DISP_PORT0, "port 0 write back");
    if (Kind != RKG_DISP_RESTORE_KIND_STOP && Committed) {
      RkgDispMpoPoolEnable(Disp, RKG_DISP_PORT0);
    }
    GpuLog('I', RKG_DISP_LOG_CURSOR " after the port 0 write back (%s): HwCursor is 0, esmart3 belongs to the layer pool -> "
           "%s (Mpo %lu)", (Kind == RKG_DISP_RESTORE_KIND_COMMIT_FAIL) ? "commit-fail"
           : ((Kind == RKG_DISP_RESTORE_KIND_RETRY) ? "retry" : "stop"),
           (Kind == RKG_DISP_RESTORE_KIND_STOP) ? "overlay window closed by the write back, no re-enable"
           : (!Committed ? "restore commit not confirmed, no re-enable"
              : ((Disp->Plane.MpoOverlayOn[RKG_DISP_PORT0][0] != 0) ? "overlay window was enabled by the pool"
                 : "overlay stays off: the switch is 0 or the pool declined it")), (ULONG)Disp->Plane.Mpo);
    return;
  }
  Where = (Kind == RKG_DISP_RESTORE_KIND_COMMIT_FAIL) ? "commit-fail"
          : ((Kind == RKG_DISP_RESTORE_KIND_RETRY) ? "retry" : "stop");
  Was = Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound;
  Act = RkgDispCalcCursorAfterRestore(Kind, Was, Disp->Pointer.Cursor.Visible, Committed ? 1u : 0u);
  RkgDispCursorLayerForget(Disp, RKG_DISP_PORT0);
  GpuLog('I', RKG_DISP_LOG_CURSOR " after the port 0 write back (%s): layer was bound %lu, visible %lu -> %s", Where, Was,
         Disp->Pointer.Cursor.Visible,
         (Act == RKG_DISP_CURSOR_AFTER_OPEN) ? "rebind and open the window at the current shape and position"
         : ((Act == RKG_DISP_CURSOR_AFTER_CLOSED) ? "rebind, window stays closed"
            : ((Act == RKG_DISP_CURSOR_AFTER_DROP) ? "no rebind (restore commit not confirmed)"
               : ((Kind == RKG_DISP_RESTORE_KIND_STOP) ? "no rebind (the stop unbinds the cursor first)"
                  : "no rebind (layer not bound)"))));
  if (Act == RKG_DISP_CURSOR_AFTER_DROP) {
    // 写回已把光标窗口关掉；记为不可用之后形状 DDI 返回失败，系统画软件光标。读通道号的撤回值留给停止设备的撤回。
    Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Failed = 1;
    GpuLog('W', RKG_DISP_LOG_CURSOR " cursor stays unbound after the port 0 write back (%s): restore commit not confirmed "
           "(cfg_done did not self clear, see the disp.mode restore line); no rebind, esmart3 keeps the snapshot values the "
           "write back put in, pointer shapes are declined and the system draws the pointer in software", Where);
    return;
  }
  if (Act == RKG_DISP_CURSOR_AFTER_NONE) {
    if (Kind != RKG_DISP_RESTORE_KIND_STOP && Committed) {
      RkgDispCursorPort0BindIfNeeded(Disp);
      if (Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound != 0) {
        RkgDispCursorPortRefresh(Disp, RKG_DISP_PORT0);
      }
    }
    return;
  }
  // OPEN 与 CLOSED 都重绑；窗口开不开由 RkgDispCursorPortRefresh 按当前形状与位置判。
  if (RkgDispCursorLayerBind(Disp, RKG_DISP_PORT0)) {
    RkgDispCursorPortRefresh(Disp, RKG_DISP_PORT0);
  }
}

// ---- 两个指针 DDI（挂表在 ddi.c） -----------------------------------------------------------------------------------
// HwCursor = 0 时两个 DDI 不做动作、返回 STATUS_SUCCESS：dxgkrnl 的 DDI 包装把任何非 0 记成"驱动回了非法状态"，
// 系统隐藏显示源前也会调 SetPointerPosition。驱动能力里不报光标（qai.c），系统用软件光标。
static VOID
RkgDispCursorOffLog (_In_ ULONG DdiIndex, _In_ PCSTR Name)
{
  if (!InterlockedBitTestAndSet64(&RkgDispCursorSeen, (LONG64)DdiIndex)) {
    GpuLog('I', "disp: %s: HwCursor is 0 (no hardware cursor), nothing to do -> STATUS_SUCCESS", Name);
  }
}

// HwCursor = 1：位置记在调用给的那个源上，再把这个源接着的每个口的光标窗口按新位置写一遍；别的源提供画面的口不动。
// 返回值总是 STATUS_SUCCESS：位置一帧可能来好几次，回非 0 每次都会记一条 triage，而且隐藏路径本来就不看它。
// PASSIVE [SDK: d3dkmddi.h]。
NTSTATUS APIENTRY
RkgDispSetPointerPosition (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETPOINTERPOSITION pSetPointerPosition)
{
  PGPU_DEVICE          Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP            Disp;
  PRKG_DISP_CURSOR_SRC Cs;
  ULONG                Source;
  ULONG                Port;
  ULONG                Nth;
  uint32_t             N = 0;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_SETPOINTERPOSITION);
  }
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  if (Disp == NULL || Disp->HwCursor == 0) {
    RkgDispCursorOffLog(RKG_DDI_SETPOINTERPOSITION, "SetPointerPosition");
    return STATUS_SUCCESS;
  }
  if (pSetPointerPosition == NULL) {
    return STATUS_SUCCESS;
  }
  Source = (ULONG)pSetPointerPosition->VidPnSourceId;
  RkgLockAcquire(&Disp->Lock);
  Nth = ++Disp->Pointer.CursorPosCalls;
  if (Source < RkgDispSourceCount(Disp)) {
    Cs = &Disp->Pointer.CursorSrc[Source];
    Cs->ReqVisible = pSetPointerPosition->Flags.Visible ? 1u : 0u;
    if (Cs->ReqVisible != 0) {
      Cs->ReqX = pSetPointerPosition->X;       // Visible 为 0 时 X、Y 不用 [SDK: d3dkmddi.h]
      Cs->ReqY = pSetPointerPosition->Y;
    }
    for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
      if (Disp->Tgt[Port].Feed == Source && RkgDispCursorMayWrite(Disp, Port, "SetPointerPosition")) {
        N += RkgDispCursorApply(Disp, Port, FALSE);
      }
    }
    if (N != 0u) {
      Disp->Pointer.CursorPosWrites++;
    }
  }
  if (Nth <= RKG_DISP_CURSOR_LOG_FIRST || (Nth % 256u) == 0u) {
    GpuLog('I', RKG_DISP_LOG_CURSOR " position #%lu: source %lu (%ld,%ld) visible %lu%s -> port 0 (feed %lu) window %s at "
           "(%lu,%lu) %lux%lu slot %lu, port 1 (feed %lu) window %s at (%lu,%lu) %lux%lu slot %lu, %lu write(s)", Nth,
           Source, (LONG)pSetPointerPosition->X, (LONG)pSetPointerPosition->Y,
           (ULONG)pSetPointerPosition->Flags.Visible,
           (Source < RkgDispSourceCount(Disp)) ? "" : " (source id out of range, ignored)",
           Disp->Tgt[RKG_DISP_PORT0].Feed, Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn ? "on" : "off",
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstX, (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstY,
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstW, (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstH,
           Disp->Pointer.CursorPort[RKG_DISP_PORT0].Slot, Disp->Tgt[RKG_DISP_PORT1].Feed,
           Disp->Pointer.CursorPort[RKG_DISP_PORT1].WinOn ? "on" : "off", (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstX,
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstY, (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstW,
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstH, Disp->Pointer.CursorPort[RKG_DISP_PORT1].Slot, (ULONG)N);
  }
  RkgLockRelease(&Disp->Lock);
  return STATUS_SUCCESS;
}

// HwCursor = 1：形状转成预乘 ARGB，写进两个源都没在用的那个槽，再把这个源接着的每个口的扫描地址换过去并等提交，旧槽
// 之后才能再写。做不出来的形状（反色像素、超过 64×64、源没有接任何口、源带旋转、源接着的目标里有一个没有可用的光标
// 图层，含复制到目标 2）返回 STATUS_UNSUCCESSFUL，这个源已装的形状作废、它的窗口关掉，交给系统画软件光标；别的源不受
// 影响。
// PASSIVE [SDK: d3dkmddi.h]。
NTSTATUS APIENTRY
RkgDispSetPointerShape (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETPOINTERSHAPE pSetPointerShape)
{
  PGPU_DEVICE                    Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP                      Disp;
  const DXGKARG_SETPOINTERSHAPE *S = pSetPointerShape;
  PRKG_DISP_CURSOR_SRC           Cs = NULL;
  volatile ULONG                *Dst;
  uint32_t                       Line[RKG_DISP_CURSOR_SIZE];
  uint32_t                       Kind = 0;
  uint32_t                       Reason;
  uint32_t                       Ports = 0;
  uint32_t                       Xor = 0;
  uint32_t                       Row;
  uint32_t                       X;
  uint32_t                       N = 0;
  ULONG                          Source;
  ULONG                          Port;
  ULONG                          Slot;
  ULONG                          Nth;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_SETPOINTERSHAPE);
  }
  Disp = (Dev != NULL) ? Dev->Disp : NULL;
  if (Disp == NULL || Disp->HwCursor == 0) {
    RkgDispCursorOffLog(RKG_DDI_SETPOINTERSHAPE, "SetPointerShape");
    return STATUS_SUCCESS;
  }
  if (S == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Source = (ULONG)S->VidPnSourceId;
  // 目标 2（DP）没有硬件光标：八个窗口里 CLUSTER0 是它的桌面窗口，没有留给光标的窗口，另一个源的光标图层也不归它。
  // 已报告源 2 时它的形状一律不收，返回 STATUS_UNSUCCESSFUL（与"源接着的口没有可用的光标图层"同一写法，系统改画软件光标）。
  if (Source == RKG_DISP_TGT_DP && Source < RkgDispSourceCount(Disp)) {
    // 一次性标记，不用与其他源共用的 CursorShapeCalls：那个计数到 16 次以后就不再写，HDMI 的光标调用先到 16 次时
    // 源 2 的原因会一次也写不出来。
    if (InterlockedCompareExchange(&mDpShapeSeen, 1, 0) == 0) {
      GpuLog('I', RKG_DISP_LOG_CURSOR " shape: source 2 (displayport) has no cursor window (the dp target scans "
             "cluster0 only): the shape is declined, the system draws the pointer in software");
    }
    return STATUS_UNSUCCESSFUL;
  }
  RkgLockAcquire(&Disp->Lock);
  Nth = ++Disp->Pointer.CursorShapeCalls;
  // 立体源期间硬件光标让出：入口一处拒掉形状并返回失败，系统改画软件光标。若这个源已有硬件形状，把它作废并关掉
  // 它接着的口的窗口，避免与软件光标同时出现。第一次写出对象、字段与取值；离开立体后的第一次形状入口写恢复行。
  if (Source < RkgDispSourceCount(Disp) && Disp->Src[Source].Stereo != 0) {
    if (++Disp->Pointer.CursorStereoRejects[Source] == 1u) {
      GpuLog('W', RKG_DISP_LOG_CURSOR " SetPointerShape declined: source %lu flags 0x%lx %lux%lu pitch %lu hot (%lu,%lu): "
             "Src[%lu].Stereo = 1, target mask 0x%lx; hardware cursor yields while this stereo source is active; "
             "STATUS_UNSUCCESSFUL, the system draws this pointer in software (reason logged once, later ones counted)",
             Source, (ULONG)S->Flags.Value, (ULONG)S->Width, (ULONG)S->Height, (ULONG)S->Pitch, (ULONG)S->XHot,
             (ULONG)S->YHot, Source, (ULONG)Disp->Src[Source].TargetMask);
    }
    RkgDispCursorStereoYield(Disp, Source);
    RkgLockRelease(&Disp->Lock);
    return STATUS_UNSUCCESSFUL;
  }
  if (Source < RkgDispSourceCount(Disp) && Disp->Pointer.CursorStereoYielded[Source] != 0) {
    Disp->Pointer.CursorStereoYielded[Source] = 0;
    GpuLog('I', RKG_DISP_LOG_CURSOR " shape: source %lu Src[%lu].Stereo = 0 after stereo yield: hardware cursor shapes "
           "are usable again", Source, Source);
  }
  if (Source >= RkgDispSourceCount(Disp)) {
    Reason = RKG_DISP_CSHAPE_REJ_SOURCE;
  } else if (Disp->Pointer.CursorVa == NULL) {
    Reason = RKG_DISP_CSHAPE_REJ_UNBOUND;
  } else {
    Cs = &Disp->Pointer.CursorSrc[Source];
    Reason = RkgDispCalcCursorPorts(Source, Disp->Tgt[RKG_DISP_PORT0].Feed, Disp->Tgt[RKG_DISP_PORT1].Feed,
                                    RkgDispCursorDpFeed(Disp), RkgDispCursorUsable(Disp, RKG_DISP_PORT0),
                                    RkgDispCursorUsable(Disp, RKG_DISP_PORT1), Disp->Src[Source].Mode.Rotation, &Ports);
  }
  if (Reason == RKG_DISP_CSHAPE_OK) {
    Reason = RkgDispCalcCursorShapeCheck(S->Flags.Value, S->Width, S->Height, S->Pitch, (S->pPixels != NULL) ? 1u : 0u,
                                         &Kind);
  }
  // 新形状写进两个源都没在用、两个口的窗口也没在扫的槽（RkgDispCursorPickSlot）。
  Slot = RkgDispCursorPickSlot(Disp);
  if (Reason == RKG_DISP_CSHAPE_OK) {
    // 逐行转换后用对齐的 32 位 volatile 写进写合并的缓冲（同 RkgDispCursorClear）；这个槽 VOP2 现在不扫。
    Dst = (volatile ULONG *)((PUCHAR)Disp->Pointer.CursorVa + (SIZE_T)Slot * RKG_DISP_CURSOR_SLOT_LEN);
    for (Row = 0; Row < RKG_DISP_CURSOR_SIZE; Row++) {
      Xor += RkgDispCalcCursorShapeRow(Kind, S->Width, S->Height, S->Pitch, (const uint8_t *)S->pPixels, Row, Line);
      for (X = 0; X < RKG_DISP_CURSOR_SIZE; X++) {
        Dst[Row * RKG_DISP_CURSOR_SIZE + X] = Line[X];
      }
    }
    KeMemoryBarrier();                         // 图要在扫描地址换过来之前全局可见
    if (Xor != 0u) {
      Reason = RKG_DISP_CSHAPE_REJ_XOR;
    }
  }
  if (Reason != RKG_DISP_CSHAPE_OK) {
    RkgDispCursorReject(Disp, Reason, S, Xor);
    if (Cs != NULL) {
      // 只在确有源号的被拒时更新：越界的被拒不清、不写，上一次真实被拒源号的诊断值不被覆盖。
      Disp->Pointer.CursorDeclSrc = Source;
      // 这个源改画软件光标：它已装的形状作废、它接着的口的窗口关掉，免得和软件光标同时出现。形状与窗口按源各记一份，
      // 别的源的不动——指针回到那个源之后系统多半只调位置、不再重发形状。槽号留着：窗口关掉之前它还在被扫。
      Cs->ShapeOk = 0;
      for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
        // 口关着时不写（关掉的窗口唤醒后按当前状态补写）
        if (Disp->Tgt[Port].Feed == Source && RkgDispCursorMayWrite(Disp, Port, "SetPointerShape")) {
          (VOID)RkgDispCursorApply(Disp, Port, FALSE);
        }
      }
    }
    RkgLockRelease(&Disp->Lock);
    return STATUS_UNSUCCESSFUL;
  }
  Cs->ShapeOk = 1;
  Cs->Slot = Slot;
  Cs->Width = S->Width;
  Cs->Height = S->Height;
  Cs->Format = (Kind == RKG_DISP_CPTR_MONOCHROME) ? 1u : 2u;
  Cs->HotX = S->XHot;
  Cs->HotY = S->YHot;
  Disp->Pointer.CursorShapeTaken++;
  if ((Ports & 0x1u) != 0u) {
    Disp->Pointer.Cursor.Width = S->Width;             // 第一个口正在显示的形状（诊断用的一份）
    Disp->Pointer.Cursor.Height = S->Height;
    Disp->Pointer.Cursor.Format = Cs->Format;
    Disp->Pointer.Cursor.HotX = S->XHot;
    Disp->Pointer.Cursor.HotY = S->YHot;
  }
  // 口关着时不写寄存器（每笔 CFG_DONE 都会等满轮询预算）。形状本身照记：唤醒或图层绑上之后按它补写窗口。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Ports & (1u << Port)) != 0u && RkgDispCursorMayWrite(Disp, Port, "SetPointerShape")) {
      N += RkgDispCursorApply(Disp, Port, TRUE);
    }
  }
  if (Nth <= RKG_DISP_CURSOR_LOG_FIRST || (Nth % 256u) == 0u) {
    GpuLog('I', RKG_DISP_LOG_CURSOR " shape #%lu: source %lu flags 0x%lx %lux%lu pitch %lu hot (%lu,%lu) -> slot %lu pa "
           "0x%08lx (premultiplied argb), ports 0x%lx: port 0 window %s at (%lu,%lu) %lux%lu, port 1 window %s at "
           "(%lu,%lu) %lux%lu, %lu write(s)", Nth, Source, (ULONG)S->Flags.Value, (ULONG)S->Width, (ULONG)S->Height,
           (ULONG)S->Pitch, (ULONG)S->XHot, (ULONG)S->YHot, Slot, (ULONG)RkgDispCursorSlotPa(Disp, Slot), (ULONG)Ports,
           Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn ? "on" : "off", (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstX,
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstY, (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstW,
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT0].Place.DstH, Disp->Pointer.CursorPort[RKG_DISP_PORT1].WinOn ? "on" : "off",
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstX, (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstY,
           (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstW, (ULONG)Disp->Pointer.CursorPort[RKG_DISP_PORT1].Place.DstH, (ULONG)N);
  }
  RkgLockRelease(&Disp->Lock);
  return STATUS_SUCCESS;
}
