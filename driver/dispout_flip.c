// dispout_flip.c：翻页——SetVidPnSourceAddress、扫描行查询与直接翻转核对。
// 文档：DSP-SCAN-FLIP、DSP-SCAN-SLINE、DSP-PRES-IFLIP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 入口：SetVidPnSourceAddress（单平面翻页，含模式切换时 ContextCount = 0 的一笔）、两版多平面叠加翻页、扫描行查询与
// 垂直同步的通知填充。
// 每一笔先核对地址（换算成 PA、整面在扫描段内、< 4 GiB、页对齐）与本驱动的分配记录（alloc.c 的 RkgAllocQueryFlip，
// 与提交模式比宽高、行距与格式）；不兼容时不写硬件，把这一笔记成已生效并仍然报完成，硬件停在上一帧。
// 写硬件只写就绪的口（第一个口已接管、第二个口已点亮，显示器电源关着的口不写）：每口的桌面窗口按提交记下的描述与这块
// 缓冲选写法（见下一节），叠加窗口按平面参数写整张表，连同本口 CFG_DONE 一笔发出；写完记进待生效的一笔，DDI 返回时
// 发布，帧起点中断按本口 CFG_DONE 自清判整笔生效（dispout_irq.c）。模式切换那一笔在 PASSIVE 走慢路径
// （dispout_vop2.c 的 RkgDispSwitchDesk，写、提交、等读回确认）。扫描行按最近一次垂直同步的 QPC、本口时序的总行数与
// 帧长度估算（纯函数在 dispout_calc.c）。
//
// 并发：每帧路径可能在 DISPATCH_LEVEL 或 DIRQL，不拿锁、不分配、不睡眠；与中断共享的量只用 Interlocked*。日志在 DIRQL
// 由 GpuLog 丢弃。VOP2 寄存器只经 dispout_vop2.c 的访问层写。段地址的口径见
// docs/kmd/memory/scanout-segment/design.md 的地址换算一节。
#include "wddmif.h"                                  // RkgDiagCountDdi（显示 DDI 也计数）
#include "dispout.h"
#include "dispout_mpo.h"    // Cluster 窗口的整张表（线性 13 笔、AFBC 20 笔）与读通道号表
#include "vopmmu.h"         // 就绪位与光圈的 IOVA 规划（地址核对按光圈口径）

// 每帧都走的路径：前 8 条逐条记，之后降 'D'；成功与拒绝各一个序号，拒绝不挤掉成功。
#define RKG_DISP_FLIP_LOG_FIRST   8
// 扫描行查询随时可被调：成功的每口每 RKG_DISP_SCAN_LOG_GAP_MS 记一行（时间限频），失败的限频。
#define RKG_DISP_SCAN_LOG_FIRST   4
// 交给 RkgDispCalcDirectFlipAlloc 的窗口号"不是 Cluster 或未知"：取一个不是任何窗口编号的值。不能用 0，
// 0 是 CLUSTER0（RKG_DISP_WIN_CLUSTER0），核对会把它当作有 AFBC 解码器的窗口放行 10 位 AFBC。
#define RKG_DISP_FLIP_DF_WIN_NONE 0xFFFFFFFFu

static volatile LONG RkgDispFlipSeq;          // 成功记录日志序号（限频）
static volatile LONG RkgDispFlipRejectSeq;    // 拒绝日志序号（限频）
static volatile LONG RkgDispFlipApSeen;       // 光圈地址核对的各种拒绝已写过详尽的第一次（按原因各一位）
static volatile LONG RkgDispFlipWaitWarnSeq;  // 第一个口待写描述 2 秒没写成那几行的序号（限频）
static volatile LONG64 RkgDispScanLogAt[RKG_DISP_TGT_COUNT];  // 上一次记这一目标成功日志的时刻（100 ns；0 = 还没记）
static volatile LONG RkgDispScanFailSeq;      // 扫描行失败日志序号（限频）
static volatile LONG RkgDispMpoVsync3Held;    // 类型 18 被中断目标抑制的次数（原因只写第一次）

// 核对结果的日志用词（RKG_DISP_FLIP_REJ_*，dispout_regs.h）。判断仍按返回的编码，这里只给一句话。
static PCSTR
RkgDispFlipWhy (uint32_t Rej)
{
  switch (Rej) {
    case RKG_DISP_FLIP_REJ_MODE:
      return "committed mode has no usable geometry or pitch";
    case RKG_DISP_FLIP_REJ_ADDR:
      return "address is 0, at or above 4 GiB, not page aligned, or the surface crosses 4 GiB";
    case RKG_DISP_FLIP_REJ_RANGE:
      return "surface is outside the scanout block";
    case RKG_DISP_FLIP_REJ_FORMAT:
      return "committed mode cannot be scanned directly (format, pitch or size)";
    default:
      return "not usable";
  }
}

// ---- 桌面窗口的唯一写点（两个口相同） ---------------------------------------------------------------------------------
// 每个口的桌面窗口有一份描述：第一个口是待写描述（RKG_DISP 的 Port0Want 一节：换模式第 6 步与"只换窗口"的提交记下，
// 按快照写回与接管时按读回的窗口 1:1 记下），第二个口是提交 VidPn 时记下的描述（RKG_DISP 的 Port1Win 一节：
// Port1Win、Port1WantSeq 与窗口几何记录 DeskGeom[1]，dispout_vidpn.c 的 RkgDispPort1DeskWant）。
// 每一笔翻页按描述与这块缓冲算写法：配得上就写整张窗口表（几何取描述，布局、格式与行距取这块缓冲），与扫描地址同一笔
// CFG_DONE；配不上就不动窗口。参考的平面更新每次写整份窗口状态，再由 CRTC 的一笔 cfg_done 提交
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490 vop2_plane_atomic_update、2014-2039
// vop2_crtc_atomic_flush]。窗口不归本驱动描述时只写扫描地址：第一个口开关 FirstPortModeset 为 0（窗口一直是固件的），
// 第二个口还没绑桌面（绑定随后按这个地址打开窗口）。整张表每帧都写使能位，所以慢路径超时关掉的窗口由下一笔翻页重新打开。

// 选写法：读本口的描述（窗口记录与提交号）与桌面窗口，交给纯函数 RkgDispCalcDeskFlipPlan。第二个口还没绑桌面时不用
// 描述（只写地址，绑定随后按描述与这个地址打开窗口）。回 TABLE 时把 Buf 的布局与窗口源宽高填好（整张表的输入）；
// *WantSeq 回读到的描述提交号，写成之后据此记"已写"。任意 IRQL，只读 Interlocked 量。
static uint32_t
RkgDispFlipDeskPlan (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ LONG CommitSeq, _In_ uint32_t Layout,
                     _Inout_ RKG_DISP_DESK_BUF *Buf, _In_ ULONG64 BufLen, _Out_ uint32_t *Why, _Out_ LONG *WantSeq)
{
  RKG_DISP_DESKFLIP_IN In;
  uint32_t             W = 0u;
  uint32_t             H = 0u;
  uint32_t             P = 0u;
  uint32_t             Plan;
  ULONG                DeskWin = Disp->DeskWin[Port];

  RtlZeroMemory(&In, sizeof(In));
  *WantSeq = 0;
  if (Port == RKG_DISP_PORT0) {
    *WantSeq = InterlockedCompareExchange(&Disp->Port0WantSeq, 0, 0);
    if (Disp->FirstPortModeset != 0) {
      (VOID)RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(&Disp->Port0Win, 0, 0), &W, &H, &P);
    }
  } else if (Disp->Port1LayerBound != 0) {
    *WantSeq = InterlockedCompareExchange(&Disp->Port1WantSeq, 0, 0);
    (VOID)RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(&Disp->Port1Win, 0, 0), &W, &H, &P);
  }
  In.WinW = W;
  In.WinH = H;
  In.WantSeq = (int32_t)*WantSeq;
  In.CommitSeq = (int32_t)CommitSeq;
  In.Layout = Layout;
  In.BufW = Buf->BufW;
  In.BufH = Buf->BufH;
  In.Pitch = Buf->Pitch;
  In.Len = BufLen;
  In.Cluster = (DeskWin == RKG_DISP_WIN_CLUSTER1 || DeskWin == RKG_DISP_WIN_CLUSTER2) ? 1u : 0u;
  Plan = RkgDispCalcDeskFlipPlan(&In, Why);
  if (Plan == RKG_DISP_DESKFLIP_TABLE) {
    Buf->Layout = Layout;
    Buf->Width = W;
    Buf->Height = H;
  }
  return Plan;
}

// ---- 层 0 的几何：翻页一侧的记录、写法选择与日志 ------------------------------------------------------------------------
// 每口记"上一次写进桌面窗口的层 0 几何"（Disp->DeskL0[Port]，只由翻页一侧读写，不拿锁）。这一次层 0 的几何
// 与上一次相同就只换扫描地址（快路径）；不同就写整张表——整幅 1:1 按窗口几何记录（与"回到单层"一支相同），
// 带缩放按复合几何（RkgDispCalcMpoLayer0Geom，与核对同一个纯函数）。换模式与第二个口绑定换过描述之后第一次
// 翻页照现行写整张表（WantSeq 对不上记录就不同）。桌面窗口被关掉时记录已清（RkgDispDeskClose），下一笔翻页
// 重写整张表把窗口重开。

// 这一笔层 0 的写法（判定核心是 RkgDispCalcMpoLayer0How，与单测共用）：只换地址、按窗口几何记录写整张表、
// 按复合几何写整张表。*L0 在 SCALE 时回复合后的几何（核对与翻页共用 RkgDispCalcMpoLayer0Geom；窗口几何记录
// 读不到时按 1:1 复合，与核对的口径相同）。任意 IRQL。
static uint32_t
RkgDispFlipDeskL0Plan (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ LONG WantSeq, _In_ uint32_t Layout,
                       _In_ const RKG_DISP_DESK_BUF *Buf, _In_ ULONG ModeW, _In_ ULONG ModeH,
                       _In_opt_ const RKG_DISP_MPO_CALL *Call, _Out_ RKG_DISP_MPO_LAYER0_GEOM *L0)
{
  RKG_DISP_DESK_L0         Raw;
  RKG_DISP_MPO_L0_REC      Rec;
  RKG_DISP_MPO_PLANE_IN    P;
  RKG_DISP_WIN_GEOM        DeskRec;
  LONG                     Before;
  LONG                     After;
  uint32_t                 SameSeq;
  uint32_t                 Whole;
  uint32_t                 HasRect;
  uint32_t                 How;

  RtlZeroMemory(L0, sizeof(*L0));
  RtlZeroMemory(&P, sizeof(P));
  RtlZeroMemory(&Raw, sizeof(Raw));
  Before = InterlockedCompareExchange(&Disp->DeskL0Seq[Port], 0, 0);
  Raw = Disp->DeskL0[Port];
  After = InterlockedCompareExchange(&Disp->DeskL0Seq[Port], 0, 0);
  SameSeq = ((Before & 1) == 0 && Before == After) ? 1u : 0u;
  // 记录搬到纯函数的副本（两份结构字段一一对应；本头与 dispout_mpo.h 互不包含，各写一份）。
  Rec.WantSeq = Raw.WantSeq;
  Rec.Valid = Raw.Valid;
  Rec.Whole = Raw.Whole;
  Rec.Layout = Raw.Layout;
  Rec.Format = Raw.Format;
  Rec.Pitch = Raw.Pitch;
  Rec.SrcLeft = Raw.SrcLeft;
  Rec.SrcTop = Raw.SrcTop;
  Rec.SrcW = Raw.SrcW;
  Rec.SrcH = Raw.SrcH;
  Rec.DstLeft = Raw.DstLeft;
  Rec.DstTop = Raw.DstTop;
  Rec.DstW = Raw.DstW;
  Rec.DstH = Raw.DstH;
  // 这一层 0 是不是整幅 1:1：没有平面矩形（普通的设扫描地址、第 1 版）按整幅 1:1；第 3 版按平面的矩形——
  // 源是整幅分配、目标铺满本源模式。
  HasRect = (Call != NULL && Call->DeskHasRect != 0u) ? 1u : 0u;
  Whole = 1u;
  if (HasRect != 0u) {
    P.AllocWidth = Buf->BufW;
    P.AllocHeight = Buf->BufH;
    P.Pitch = Buf->Pitch;
    P.SrcLeft = Call->DeskSrcLeft;
    P.SrcTop = Call->DeskSrcTop;
    P.SrcRight = Call->DeskSrcRight;
    P.SrcBottom = Call->DeskSrcBottom;
    P.DstLeft = Call->DeskDstLeft;
    P.DstTop = Call->DeskDstTop;
    P.DstRight = Call->DeskDstRight;
    P.DstBottom = Call->DeskDstBottom;
    // 拉伸质量取层 0 平面的 PlaneAttributes 按 RkgDispCalcMpoFlipQuality 换算后的值：翻页的 Esmart 桌面按它选横向
    // 放大的滤波。
    P.StretchQuality = Call->DeskStretchQuality;
    Whole = (Call->DeskSrcLeft == 0 && Call->DeskSrcTop == 0 &&
             (uint32_t)(Call->DeskSrcRight - Call->DeskSrcLeft) == Buf->BufW &&
             (uint32_t)(Call->DeskSrcBottom - Call->DeskSrcTop) == Buf->BufH &&
             Call->DeskDstLeft == 0 && Call->DeskDstTop == 0 &&
             (uint32_t)(Call->DeskDstRight - Call->DeskDstLeft) == (uint32_t)ModeW &&
             (uint32_t)(Call->DeskDstBottom - Call->DeskDstTop) == (uint32_t)ModeH) ? 1u : 0u;
  }
  How = RkgDispCalcMpoLayer0How(&Rec, SameSeq, WantSeq, Layout, Buf->Format, Buf->Pitch, Whole,
                                (HasRect != 0u) ? &P : NULL);
  if (How == RKG_DISP_MPO_L0_SCALE) {
    // 带缩放：复合几何（核对与翻页共用）。分配宽高、行距与拉伸质量按平面属性，其余属性核对已判，这里只复合。
    RkgDispCalcMpoLayer0Geom(&P, (RkgDispDeskGeomReadOk(Disp, Port, &DeskRec) != 0u) ? &DeskRec : NULL,
                             (uint32_t)ModeW, (uint32_t)ModeH, L0);
  }
  return How;
}

// 记下这一次写进桌面窗口的层 0 几何（整张表写成之后调）：序号保护与窗口几何记录同一写法。任意 IRQL。
static VOID
RkgDispFlipDeskL0Put (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ LONG WantSeq, _In_ uint32_t Layout,
                      _In_ const RKG_DISP_DESK_BUF *Buf, _In_ uint32_t Whole, _In_opt_ const RKG_DISP_MPO_CALL *Call)
{
  RKG_DISP_DESK_L0 Rec;

  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.WantSeq = WantSeq;
  Rec.Valid = 1u;
  Rec.Whole = Whole;
  Rec.Layout = Layout;
  Rec.Format = Buf->Format;
  Rec.Pitch = Buf->Pitch;
  if (Whole == 0u && Call != NULL && Call->DeskHasRect != 0u) {
    Rec.SrcLeft = Call->DeskSrcLeft;
    Rec.SrcTop = Call->DeskSrcTop;
    Rec.SrcW = (uint32_t)(Call->DeskSrcRight - Call->DeskSrcLeft);
    Rec.SrcH = (uint32_t)(Call->DeskSrcBottom - Call->DeskSrcTop);
    Rec.DstLeft = Call->DeskDstLeft;
    Rec.DstTop = Call->DeskDstTop;
    Rec.DstW = (uint32_t)(Call->DeskDstRight - Call->DeskDstLeft);
    Rec.DstH = (uint32_t)(Call->DeskDstBottom - Call->DeskDstTop);
  }
  InterlockedIncrement(&Disp->DeskL0Seq[Port]);
  Disp->DeskL0[Port] = Rec;
  InterlockedIncrement(&Disp->DeskL0Seq[Port]);
}

// 整张表写成之后记下这一次的层 0 几何，并在几何带缩放（或从带缩放回到整幅 1:1）时写一行——DIRQL 上 GpuLog
// 丢弃，这一行经日志环由 DPC 写出（RkgDispMpoDeskGeomNote），每口前 32 次写出，之后只计数。
//   SCALE：layer 0 geometry <源> -> <屏上目标> (scale 0x<hor> 0x<ver>)，矩形与因子取复合几何；
//   RECORD 且上一次写的是带缩放的几何：layer 0 geometry whole allocation 1:1；
//   其余（上一次也是整幅、或还没有记录）不写：正常桌面整幅 1:1 不变，日志里没有 layer 0 geometry 行。
// 任意 IRQL。
static VOID
RkgDispFlipDeskL0Done (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _In_ LONG WantSeq,
                       _In_ const RKG_DISP_DESK_BUF *Buf, _In_ uint32_t L0How,
                       _In_opt_ const RKG_DISP_MPO_LAYER0_GEOM *L0, _In_opt_ const RKG_DISP_MPO_CALL *Call)
{
  RKG_DISP_DESK_L0 Rec;
  CHAR             Txt[160];
  LONG             Before;
  LONG             After;

  if (L0How == RKG_DISP_MPO_L0_SCALE && L0 != NULL) {
    (VOID)RtlStringCbPrintfA(Txt, sizeof(Txt),
                             "layer 0 geometry %ld,%ld %lux%lu -> %ld,%ld %lux%lu (scale 0x%lx 0x%lx)",
                             L0->SrcLeft, L0->SrcTop, (ULONG)L0->SrcW, (ULONG)L0->SrcH,
                             L0->DstLeft, L0->DstTop, (ULONG)(L0->DstRight - L0->DstLeft),
                             (ULONG)(L0->DstBottom - L0->DstTop), (ULONG)L0->FactorX, (ULONG)L0->FactorY);
    RkgDispMpoDeskGeomNote(Disp, Source, Port, Txt);
  } else if (L0How == RKG_DISP_MPO_L0_RECORD) {
    Before = InterlockedCompareExchange(&Disp->DeskL0Seq[Port], 0, 0);
    Rec = Disp->DeskL0[Port];
    After = InterlockedCompareExchange(&Disp->DeskL0Seq[Port], 0, 0);
    if ((Before & 1) == 0 && Before == After && Rec.Valid != 0u && Rec.Whole == 0u) {
      RkgDispMpoDeskGeomNote(Disp, Source, Port, "layer 0 geometry whole allocation 1:1");
    }
  }
  RkgDispFlipDeskL0Put(Disp, Port, WantSeq, Buf->Layout, Buf, (L0How == RKG_DISP_MPO_L0_SCALE) ? 0u : 1u, Call);
}

// 每口最近一次整张表写成的记录，供垂直同步 DPC 补写日志（RkgDispFlipDeskWatch）：翻页在 DIRQL 写表时 GpuLog 丢弃，
// 换了桌面尺寸之后有没有整张表写成，只能由 DPC 按这几项写出来。写成时按"缓冲 → 提交号"的次序写，DPC 先读提交号。
static volatile LONG   RkgDispFlipTableSeq[RKG_DISP_PORT_COUNT];      // 写成时描述的提交号（0 = 还没有）
static volatile LONG64 RkgDispFlipTableBuf[RKG_DISP_PORT_COUNT];      // 那块缓冲的宽高与行距（RkgDispCalcPort0WinPack）
static volatile LONG   RkgDispFlipTableLayout[RKG_DISP_PORT_COUNT];   // 那块缓冲的布局（RKG_DISP_LAYOUT_*）
// DPC 一侧的状态：已写过"写成"一行的提交号、第一次看到的描述提交号与时刻、这份描述是否已写过 W；翻页一侧记最近一次
// 不写本口的原因（RKG_DISP_DESKFLIP_R_*）。
static volatile LONG   RkgDispFlipTableNoted[RKG_DISP_PORT_COUNT];
static volatile LONG   RkgDispFlipTableSeen[RKG_DISP_PORT_COUNT];
static volatile LONG64 RkgDispFlipTableSeenQpc[RKG_DISP_PORT_COUNT];
static volatile LONG   RkgDispFlipTableWarned[RKG_DISP_PORT_COUNT];
static volatile LONG   RkgDispFlipTableWhy[RKG_DISP_PORT_COUNT];

// 不写本口的那一笔：原因记进 Port0WantWhy（第一个口 2 秒守护那一行用）与本口的 RkgDispFlipTableWhy（第二个口的守护用），
// 每口每种原因第一次与之后每 1024 次写 'I'，其余降 'D'。DIRQL 上 GpuLog 丢弃，计数仍然累加。
static volatile LONG RkgDispFlipDeskHoldSeq[RKG_DISP_PORT_COUNT][RKG_DISP_DESKFLIP_R_COUNT];

// 两个口都配不上描述、这一笔一笔不写（目标 2 也不写）的次数：每口的原因由 RkgDispFlipDeskHold 逐口写，这里只写整笔的第一行
// 与之后每 1024 次。DIRQL 上 GpuLog 丢弃，计数仍然累加。
static volatile LONG RkgDispFlipHeldAllSeq;

// 多平面全部平面关闭时关掉了桌面窗口的标记（每口一份）：整张表写点自然写使能位并清它；只写地址的回退分支若见它置起且源可见，
// 补写桌面窗口使能位 1，保证没有窗口描述的口（FirstPortModeset = 0 等）也能在后续翻页重开窗口。读与清经下面的
// RkgDispDeskEnTake / RkgDispDeskEnDone，判定在纯函数 RkgDispCalcDeskEnPlan（与整卡复位关窗标记同一个判定）。
static volatile LONG RkgDispDeskPlaneOffClosed[RKG_DISP_PORT_COUNT];

// ---- 整卡复位关窗之后的开窗（复位关窗标记 RKG_DISP.TdrDeskHold） -------------------------------------------------------
// 复位之后系统撤下光圈映射、逐出复位前的主表面，再重画桌面、送来新翻页 [参考: ext-src/windows-driver-docs/
// windows-driver-docs-pr/display/timeout-detection-and-recovery.md:55-57]；WDK 没有写复位之后系统一定再调
// SetVidPnSourceVisibility(TRUE)。所以三个目标（标记按目标号每个目标一份：两个 HDMI 口与目标 2）的桌面窗口由复位之后
// 这个目标第一笔写本目标窗口的翻页，在写新地址的同一笔里按可见状态打开；在那之前，任何开窗路径都不在旧地址上开窗。
// 目标 2（DP，CLUSTER0 / VP0）的路径：源 2 的翻页与源 0/1 复制到目标 2 的翻页写整张表（FLIP_TABLE），目标 2 没点亮时
// 翻页只记地址（FLIP_RECORD），可见性打开（dispout_vidpn.c 的 RkgDispVisDpApply，VIS_OPEN），提交时点亮 VP0
// （dispout_vidpn.c 的 RkgDispCommitDpMode，REPLAY）。目标 2 的多平面全关只关不开，没有多平面全关标记（按 0 传）。
// 每条路径的处置都由纯函数 RkgDispCalcDeskEnPlan 定，这两个包装只负责读与改标记。Port 是目标号（0、1 与口号相同）。

_Use_decl_annotations_
uint32_t
RkgDispDeskEnTake (PRKG_DISP Disp, ULONG Port, uint32_t Path, RKG_DISP_DESKEN_PLAN *Plan)
{
  uint32_t Tdr;
  ULONG    Feed;
  uint32_t Visible;

  if (Disp == NULL || Port >= RKG_DISP_TGT_COUNT) {
    (VOID)RkgDispCalcDeskEnPlan(RKG_DISP_TDRDESK_NONE, 0u, 0u, RKG_DISP_DESKEN_PATH_COUNT, Plan);
    return RKG_DISP_TDRDESK_NONE;
  }
  Tdr = (uint32_t)InterlockedCompareExchange(&Disp->TdrDeskHold[Port], 0, 0);
  if (Port == RKG_DISP_TGT_DP) {
    // 目标 2 的可见状态取为它提供画面的源的 SrcHidden（与 RkgDispFlipDpTable 写使能位同一个判据）；没有源提供画面时按不可见。
    Feed = Disp->Tgt[RKG_DISP_TGT_DP].Feed;
    Visible = (Feed < RKG_DISP_SRC_COUNT && InterlockedCompareExchange(&Disp->SrcHidden[Feed], 0, 0) == 0) ? 1u : 0u;
    (VOID)RkgDispCalcDeskEnPlan(Tdr, 0u, Visible, Path, Plan);
    return Tdr;
  }
  (VOID)RkgDispCalcDeskEnPlan(Tdr, (InterlockedCompareExchange(&RkgDispDeskPlaneOffClosed[Port], 0, 0) != 0) ? 1u : 0u,
                              RkgDispPortHidden(Disp, Port) ? 0u : 1u, Path, Plan);
  return Tdr;
}

_Use_decl_annotations_
VOID
RkgDispDeskEnDone (PRKG_DISP Disp, ULONG Port, const RKG_DISP_DESKEN_PLAN *Plan, uint32_t TdrWas)
{
  if (Disp == NULL || Port >= RKG_DISP_TGT_COUNT || Plan == NULL) {
    return;
  }
  if (Plan->ClearPlaneOff != 0u && Port < RKG_DISP_PORT_COUNT) {
    InterlockedExchange(&RkgDispDeskPlaneOffClosed[Port], 0);
  }
  if (Plan->TdrNext != TdrWas) {
    (VOID)InterlockedCompareExchange(&Disp->TdrDeskHold[Port], (LONG)Plan->TdrNext, (LONG)TdrWas);
  }
}

// 复位之后第一次写新地址（翻页，或口关着时翻页记下新地址之后的按记录重写）时开窗或保持关的那一行：每个目标每段复位
// 一次（标记清掉之后不再走到）。下标是目标号（0、1 是两个 HDMI 口，2 是目标 2）。PASSIVE 与 DISPATCH 直接写；DIRQL 上
// GpuLog 丢弃，记进下面这几项，由垂直同步 DPC 写出（RkgDispFlipTdrDeskWatch）。
static volatile LONG   RkgDispFlipTdrDeskPend[RKG_DISP_TGT_COUNT];   // 0 = 没有待写；否则 1 + 处置 * 8 + 路径
static volatile LONG64 RkgDispFlipTdrDeskPa[RKG_DISP_TGT_COUNT];
static volatile LONG   RkgDispFlipTdrDeskCount[RKG_DISP_TGT_COUNT];  // 复位之后由翻页处置过的次数（每段复位一次）

static VOID
RkgDispFlipTdrDeskLine (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Path, _In_ uint32_t En, _In_ ULONG64 Pa,
                        _In_ LONG Nth, _In_ PCSTR Late)
{
  if (Port == RKG_DISP_TGT_DP) {
    GpuLog('I', RKG_DISP_LOG_FLIP " target 2 desktop window %lu (cluster0) after the tdr reset: %s with the first address "
           "written after the reset (%s, pa %016llx, source %s; #%ld)%s", (ULONG)RKG_DISP_WIN_CLUSTER0,
           RkgDispCalcDeskEnName(En), RkgDispCalcDeskEnPathName(Path), (ULONGLONG)Pa,
           (En == RKG_DISP_DESKEN_ON) ? "visible" : "not visible", Nth, Late);
    return;
  }
  GpuLog('I', RKG_DISP_LOG_FLIP " port %lu desktop window %lu after the tdr reset: %s with the first address written "
         "after the reset (%s, pa %016llx, source %s; #%ld)%s", Port, Disp->DeskWin[Port], RkgDispCalcDeskEnName(En),
         RkgDispCalcDeskEnPathName(Path), (ULONGLONG)Pa, (En == RKG_DISP_DESKEN_ON) ? "visible" : "not visible", Nth,
         Late);
}

static VOID
RkgDispFlipTdrDeskNote (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Path, _In_ const RKG_DISP_DESKEN_PLAN *Plan,
                        _In_ ULONG64 Pa)
{
  LONG Nth;

  if (Plan->TdrUsed == 0u || Port >= RKG_DISP_TGT_COUNT) {
    return;
  }
  Nth = InterlockedIncrement(&RkgDispFlipTdrDeskCount[Port]);
  if (KeGetCurrentIrql() <= DISPATCH_LEVEL) {
    RkgDispFlipTdrDeskLine(Disp, Port, Path, Plan->En, Pa, Nth, "");
    return;
  }
  InterlockedExchange64(&RkgDispFlipTdrDeskPa[Port], (LONG64)Pa);
  InterlockedExchange(&RkgDispFlipTdrDeskPend[Port], (LONG)(1u + Plan->En * 8u + Path));
}

// 垂直同步 DPC：DIRQL 上记下的那一行补写出来（每个目标一项，后一笔覆盖前一笔；一段复位只有一笔）。Port 是 DPC 报的
// 目标号（目标 2 由 VP0 的帧起点报）。
static VOID
RkgDispFlipTdrDeskWatch (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  LONG Pend;

  if (Port >= RKG_DISP_TGT_COUNT) {
    return;
  }
  Pend = InterlockedExchange(&RkgDispFlipTdrDeskPend[Port], 0);
  if (Pend == 0) {
    return;
  }
  RkgDispFlipTdrDeskLine(Disp, Port, (uint32_t)(Pend - 1) % 8u, (uint32_t)(Pend - 1) / 8u,
                         (ULONG64)InterlockedCompareExchange64(&RkgDispFlipTdrDeskPa[Port], 0, 0),
                         InterlockedCompareExchange(&RkgDispFlipTdrDeskCount[Port], 0, 0),
                         " (written by the vsync dpc, the flip ran at dirql)");
}

// 停设备时把上面三项清 0（RkgDispStop 在热插拔线程退出之后调）。它们是文件级的，不随显示上下文释放：不清时设备停止
// 再启动之后，第一段复位的那一行接着上一次设备的序号写，垂直同步 DPC 还可能补写上一次设备留下的待写行。先清待写
// 再清地址与序号：清的同时进入的 DPC 只用 Interlocked* 读清，最多补写一行地址为 0 的旧行。可重复调。任意 IRQL。
VOID
RkgDispFlipTdrDeskReset (VOID)
{
  ULONG Tgt;

  for (Tgt = 0; Tgt < RKG_DISP_TGT_COUNT; Tgt++) {
    InterlockedExchange(&RkgDispFlipTdrDeskPend[Tgt], 0);
    InterlockedExchange64(&RkgDispFlipTdrDeskPa[Tgt], 0);
    InterlockedExchange(&RkgDispFlipTdrDeskCount[Tgt], 0);
  }
}

// 只写地址的一支按处置补一笔使能位（每帧路径，写进影子寄存器，由随后写地址的同一笔 CFG_DONE 提交）。回写了几；
// 不写时返回 RKG_DISP_DESKEN_NONE。
static uint32_t
RkgDispFlipDeskEnPen (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t En)
{
  RKG_DISP_WIN_WRITE EnW[2];
  uint32_t           EnN;

  if (En != RKG_DISP_DESKEN_ON && En != RKG_DISP_DESKEN_OFF) {
    return RKG_DISP_DESKEN_NONE;
  }
  EnN = RkgDispCalcPort0LayerEnWrite(Disp->DeskWin[Port], (En == RKG_DISP_DESKEN_ON) ? 1u : 0u, EnW, 2u);
  if (EnN == 0u) {
    return RKG_DISP_DESKEN_NONE;
  }
  RkgDispVop2WriteTable(Disp, EnW, EnN);
  return En;
}

// 慢路径与按记录重写的只写地址一支：地址已写成并读回确认之后按处置开窗或关窗（经中断同步写使能笔与本口 CFG_DONE）。
// 不能先把使能笔写进影子寄存器再等写地址那一笔：DIRQL 的翻页或 ISR 可能在两笔之间发 CFG_DONE，让窗口在旧地址上打开。
static VOID
RkgDispFlipDeskEnAfter (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t En)
{
  PCSTR Why = NULL;

  if (En == RKG_DISP_DESKEN_ON) {
    (VOID)RkgDispDeskOpen(Disp, Port, &Why);
  } else if (En == RKG_DISP_DESKEN_OFF) {
    (VOID)RkgDispDeskClose(Disp, Port, FALSE, NULL, NULL, &Why);
  }
  if (Why != NULL) {
    GpuLog('W', RKG_DISP_LOG_FLIP " port %lu desktop window %lu %s after the address was confirmed: %s", Port,
           Disp->DeskWin[Port], (En == RKG_DISP_DESKEN_ON) ? "NOT opened" : "NOT closed", Why);
  }
}

// 这一笔只记地址、不写窗口的口（Ports 是口的位图）：主表面记录与待生效的地址已是这一笔的，复位关窗标记 OLD 置为
// RECORDED，唤醒与绑定此后可以按记录开窗。调用方在记主表面之后调。任意 IRQL。
static VOID
RkgDispFlipTdrRecord (_Inout_ PRKG_DISP Disp, _In_ ULONG Ports)
{
  RKG_DISP_DESKEN_PLAN Plan;
  uint32_t             Was;
  ULONG                Port;

  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Ports & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    Was = RkgDispDeskEnTake(Disp, Port, RKG_DISP_DESKEN_FLIP_RECORD, &Plan);
    RkgDispDeskEnDone(Disp, Port, &Plan, Was);
  }
}

// 目标 2 的复位关窗标记在一笔翻页里的处置（源 2 的翻页，或源 0/1 复制到目标 2 的翻页）。Wrote 为 TRUE：这一笔写成了
// CLUSTER0 的整张表（RkgDispFlipDpTable 已按可见状态写使能位），按 FLIP_TABLE 清标记，复位之后第一次时写一行；不另写
// 一笔使能位。Wrote 为 FALSE 而目标 2 由本源提供画面、还没点亮、不在复位进行中：这一笔的地址已记进本源的扫描记录，按
// FLIP_RECORD 把 OLD 改为 RECORDED，随后提交时点亮 VP0 按这个地址开窗。调用方在记下本源的扫描记录（RkgDispFlipPend、
// RkgDispFlipMarkAccepted 或拒绝记账）之后调：点亮先读标记、后读记录，次序反过来时可能按旧记录开窗。其余情形
// （窗口写不成、目标 2 由别的源提供画面）标记不动。任意 IRQL。
static VOID
RkgDispFlipDpTdrDesk (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Wrote, _In_ ULONG64 Pa)
{
  RKG_DISP_DESKEN_PLAN Plan;
  uint32_t             Was;

  if (Disp == NULL || Disp->Tgt[RKG_DISP_TGT_DP].Feed != Source) {
    return;
  }
  if (Wrote != FALSE) {
    Was = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_FLIP_TABLE, &Plan);
    RkgDispDeskEnDone(Disp, RKG_DISP_TGT_DP, &Plan, Was);
    RkgDispFlipTdrDeskNote(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_FLIP_TABLE, &Plan, Pa);
    return;
  }
  if (Disp->DpAppliedValid != 0 || InterlockedCompareExchange(&Disp->ResetHold, 0, 0) != 0) {
    return;
  }
  Was = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_FLIP_RECORD, &Plan);
  RkgDispDeskEnDone(Disp, RKG_DISP_TGT_DP, &Plan, Was);
}

static VOID
RkgDispFlipDeskHold (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ LONG CommitSeq,
                     _In_ LONG WantSeq, _In_ const RKG_DISP_DESK_BUF *Buf, _In_ uint32_t Layout, _In_ ULONG64 BufLen,
                     _In_ uint32_t Why, _In_ PCSTR Path)
{
  LONG     Nth = 0;
  uint32_t W = 0u;
  uint32_t H = 0u;
  uint32_t P = 0u;

  if (Port == RKG_DISP_PORT0) {
    InterlockedExchange(&Disp->Port0WantWhy, (LONG)Why);
  }
  InterlockedExchange(&RkgDispFlipTableWhy[Port], (LONG)Why);
  if (Why < RKG_DISP_DESKFLIP_R_COUNT) {
    Nth = InterlockedIncrement(&RkgDispFlipDeskHoldSeq[Port][Why]);
  }
  (VOID)RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(
                                      (Port == RKG_DISP_PORT0) ? &Disp->Port0Win : &Disp->Port1Win, 0, 0),
                                  &W, &H, &P);
  GpuLog((Nth == 1 || (Nth % 1024) == 0) ? 'I' : 'D',
         RKG_DISP_LOG_FLIP " source %lu %s (#%ld of this reason): port %lu window not written (%s): window description "
         "%lux%lu pitch %lu of commit #%ld, buffer %lux%lu pitch %lu layout %lu length %llu of commit #%ld; pa %016llx "
         "recorded as scanned, the window keeps what it shows", Source, Path, Nth, Port,
         RkgDispCalcDeskFlipWhyName(Why), (ULONG)W, (ULONG)H, (ULONG)P, WantSeq, (ULONG)Buf->BufW, (ULONG)Buf->BufH,
         (ULONG)Buf->Pitch, (ULONG)Layout, (ULONGLONG)BufLen, CommitSeq, (ULONGLONG)Pa);
}

// 记下这个源这一笔的主表面（RKG_DISP.MainBuf，序号保护）。同一个源的翻页由系统串行送来，只有一个写者。任意 IRQL。
static VOID
RkgDispFlipMainBufNote (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG64 Pa, _In_ LONG CommitSeq,
                        _In_ uint32_t Layout, _In_ const RKG_DISP_DESK_BUF *Buf, _In_ ULONG64 Len,
                        _In_ uint32_t Stereo, _In_ ULONG64 RightOffset, _In_ ULONG64 RightPa)
{
  RKG_DISP_MAIN_BUF *R = &Disp->MainBuf[Source];

  InterlockedIncrement(&Disp->MainBufGen[Source]);
  R->Pa = Pa;
  R->Len = Len;
  R->Seq = CommitSeq;
  R->Layout = Layout;
  R->Format = Buf->Format;
  R->Width = Buf->Width;
  R->Height = Buf->Height;
  R->BufW = Buf->BufW;
  R->BufH = Buf->BufH;
  R->Pitch = Buf->Pitch;
  R->Stereo = Stereo;
  R->RightOffset = RightOffset;
  R->RightPa = RightPa;
  InterlockedIncrement(&Disp->MainBufGen[Source]);
}

// 读一份完整的主表面记录：前后两次序号相同且为偶数才算读到；正赶上改写时重读，四次都没读到返回 FALSE。任意 IRQL。
static BOOLEAN
RkgDispMainBufRead (_In_ PRKG_DISP Disp, _In_ ULONG Source, _Out_ RKG_DISP_MAIN_BUF *Out)
{
  LONG  Before;
  ULONG Try;

  RtlZeroMemory(Out, sizeof(*Out));
  if (Source >= RKG_DISP_SRC_COUNT) {
    return FALSE;
  }
  for (Try = 0; Try < 4u; Try++) {
    Before = InterlockedCompareExchange(&Disp->MainBufGen[Source], 0, 0);
    if ((Before & 1) != 0) {
      continue;
    }
    *Out = Disp->MainBuf[Source];
    if (InterlockedCompareExchange(&Disp->MainBufGen[Source], 0, 0) == Before) {
      return (Out->Pa != 0u) ? TRUE : FALSE;
    }
  }
  RtlZeroMemory(Out, sizeof(*Out));
  return FALSE;
}

ULONG64
RkgDispMainBufPa (_In_ PRKG_DISP Disp, _In_ ULONG Source)
{
  RKG_DISP_MAIN_BUF Rec;

  return (Disp != NULL && RkgDispMainBufRead(Disp, Source, &Rec)) ? Rec.Pa : 0u;
}

// 整张表写成（每帧路径已发出、慢路径已读回确认）之后的记录：第一个口的待写描述仍是进门时读到的那一份时记"已写"，
// 2 秒守护不再报它；两个口都记下这一次的描述提交号与缓冲，由 DPC 写一行。窗口描述只由提交记下，翻页只读不写（第二个口的
// Port1Win 同样不改：表的 VIR 已按缓冲的行距写）。任意 IRQL，只写 Interlocked 量。
static VOID
RkgDispFlipDeskDone (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ LONG WantSeq, _In_ const RKG_DISP_DESK_BUF *Buf)
{
  if (Port == RKG_DISP_PORT0 && InterlockedCompareExchange(&Disp->Port0WantSeq, 0, 0) == WantSeq) {
    InterlockedExchange(&Disp->Port0WantDone, 1);
  }
  if (Port < RKG_DISP_PORT_COUNT && WantSeq != 0) {
    InterlockedExchange64(&RkgDispFlipTableBuf[Port], (LONG64)RkgDispCalcPort0WinPack(Buf->BufW, Buf->BufH, Buf->Pitch));
    InterlockedExchange(&RkgDispFlipTableLayout[Port], (LONG)Buf->Layout);
    InterlockedExchange(&RkgDispFlipTableSeq[Port], WantSeq);
  }
}

// 每帧路径里叠加窗口笔（或关窗）已进影子寄存器、桌面这一笔却不写时，补发本口 CFG_DONE：这几层留在待生效的一笔里
// （RkgDispMpoFlipRefusePages 的 KeepWritten），发布之后由中断按本口 CFG_DONE 自清整笔搬成已生效，与写进去的窗口笔
// 同一个生效点；不补发的话 CFG_DONE 本口位一直是清的，中断会在窗口笔生效之前就把它们记成已生效。桌面窗口保持上一帧。
// 在中断同步里（每帧路径），不等待。
static VOID
RkgDispFlipShadowCommit (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Shadow)
{
  if (Shadow) {
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RkgDispPortHw[Port].CfgDone);
  }
}

static uint32_t RkgDispFlipStereoRightLine(PRKG_DISP Disp, ULONG Port);

// 排并核一张右窗写表：借用关系、右视图起始行、扫描地址的 32 位边界与 VOP2 IOMMU 首页/末页都在这里；返回 0 时
// 调用方必须一笔不写。翻页与唤醒/恢复共用这一份判据，避免恢复路径只重写左窗。任意 IRQL（恢复在 PASSIVE）。
static uint32_t
RkgDispFlipStereoRightWrites (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Source, _In_ uint32_t Format,
                              _In_ uint32_t Pitch, _In_ uint32_t Width, _In_ uint32_t Height, _In_ ULONG64 RightPa,
                              _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max)
{
  ULONG64  ViewLen;
  uint32_t RightLine;
  uint32_t WinNo;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Source >= RKG_DISP_SRC_COUNT || RightPa == 0u ||
      RightPa >= RKG_DISP_PA_MAX || Width == 0u || Height == 0u) {
    return 0u;
  }
  // 借到没有看借用记录（借来的窗口可以是 CLUSTER0，编号 0）
  if ((ULONG)InterlockedCompareExchange(&Disp->StereoRightOwner[Port], 0, 0) != Source + 1u) {
    return 0u;
  }
  WinNo = (uint32_t)InterlockedCompareExchange(&Disp->StereoRightWin[Port], 0, 0);
  RightLine = RkgDispFlipStereoRightLine(Disp, Port);
  ViewLen = (ULONG64)Pitch * Height;
  if (RightLine == 0u || ViewLen == 0u || RightPa + ViewLen - 1u >= RKG_DISP_PA_MAX ||
      (RkgVopMmuReady() != 0u && RkgVopMmuScanCheck(RightPa, ViewLen) != RKG_VOPMMU_SCAN_OK)) {
    return 0u;
  }
  return RkgDispMpoStereoRightWrites(Disp, Port, WinNo, Format, Pitch, Width, Height, RightLine, RightPa, Out, Max);
}

// ---- 立体慢路径的合组桌面写点（PASSIVE） ---------------------------------------------------------------------------
// RkgDispSwitchDesk 只认识桌面窗口的一张表；立体右窗不能先在 PASSIVE 逐笔写进影子寄存器再等它提交，否则 DIRQL
// 翻页或 ISR 可能在这两笔之间发 CFG_DONE。这里把桌面笔与右窗笔合成一个数组，一次交给 RkgDispVop2Settle：写组与
// 本口 CFG_DONE 在同一个中断同步例程里发出。非立体路径仍调 RkgDispSwitchDesk。
#define RKG_DISP_FLIP_SLOW_GROUP_WRITES (RKG_DISP_MPO_CL_AFBC_WRITES + RKG_DISP_MPO_WIN_MAX_WRITES)

// 只写地址的一支在 dispout_vop2.c 里是文件内函数；这里用同一个纯函数排清单，去掉最后的 CFG_DONE（提交由 Settle 补）。
static uint32_t
RkgDispFlipSlowAddrWrites (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Layout, _In_ ULONG64 Pa,
                           _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max)
{
  RKG_DISP_BASE_WRITE B[RKG_DISP_BASE_WRITE_COUNT_AFBC];
  uint32_t            N;
  uint32_t            I;

  N = RkgDispCalcBaseWriteTableLayout((uint32_t)Port, (uint32_t)Disp->DeskWin[Port], Layout, Pa, B,
                                      RKG_DISP_BASE_WRITE_COUNT_AFBC);
  if (N < 2u || N > RKG_DISP_BASE_WRITE_COUNT_AFBC || Max < N - 1u) {
    return 0u;
  }
  for (I = 0u; I + 1u < N; I++) {
    Out[I].Off = B[I].Off;
    Out[I].Mask = RKG_DISP_LAYER_ANY;
    Out[I].Val = B[I].Val;
  }
  return N - 1u;
}

// RkgDispSwitchDesk 的立体支：语义与它相同（成功等本口桌面 MST 读回；整张表超时关桌面，只写地址超时回写旧地址），
// 只是桌面笔与右窗笔在同一个中断同步写组、同一笔 CFG_DONE。超时或注入超时时右窗不按新地址继续扫：先保守关右窗，
// 再按桌面写法做关窗或回写。右窗关不上时 StereoRightHwOpen 保持 1。
static NTSTATUS
RkgDispFlipSwitchDeskStereo (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf,
                             _In_ ULONG How, _In_ BOOLEAN InjectTimeout, _Out_opt_ BOOLEAN *Undone,
                             _In_reads_(RightN) const RKG_DISP_WIN_WRITE *RightW, _In_ uint32_t RightN,
                             _In_ uint32_t RightWin)
{
  RKG_DISP_WIN_WRITE   W[RKG_DISP_FLIP_SLOW_GROUP_WRITES];
  RKG_DISP_VOP2_SETTLE S;
  RKG_DISP_VOP2_SETTLE RbSettle;
  ULONG64              OldPa;
  BOOLEAN              Table = (BOOLEAN)(How != RKG_DISP_DESK_SW_ADDR);
  BOOLEAN              Ok;
  BOOLEAN              RightShut;
  uint32_t             N;
  uint32_t             RbN;

  if (Undone != NULL) {
    *Undone = FALSE;
  }
  if (Disp == NULL || Disp->Vop2 == NULL || Buf == NULL || Port >= RKG_DISP_PORT_COUNT || RightW == NULL ||
      RightN == 0u || RightN > RKG_DISP_MPO_WIN_MAX_WRITES) {
    return STATUS_INVALID_PARAMETER;
  }
  N = Table ? RkgDispVop2DeskTableWrites(Disp, Port, Buf, Pa, W, RKG_DISP_MPO_CL_AFBC_WRITES)
            : RkgDispFlipSlowAddrWrites(Disp, Port, Buf->Layout, Pa, W, RKG_DISP_BASE_WRITE_COUNT_AFBC);
  if (N == 0u || N > RKG_DISP_MPO_CL_AFBC_WRITES || N + RightN > RKG_DISP_FLIP_SLOW_GROUP_WRITES) {
    GpuLog('W', RKG_DISP_LOG_FLIP " port %lu stereo mode switch: the synchronized desktop/right-view write group "
           "cannot be built (desktop writes %u, right writes %u); nothing written", Port, N, RightN);
    return STATUS_INVALID_PARAMETER;
  }
  RtlCopyMemory(W + N, RightW, RightN * sizeof(W[0]));
  N += RightN;
  OldPa = RkgDispReadBase(Disp, Port);
  Ok = RkgDispVop2Settle(Disp, Port, W, N, RKG_DISP_SETTLE_MST, Pa, NULL, NULL, &S);
  GpuLog((Ok && !InjectTimeout) ? 'I' : 'W',
         RKG_DISP_LOG_VOP2 " stereo switch port %lu 0x%08x -> 0x%08x %s: %s %lu write(s) in one synchronized group "
         "(right view %s), polls %lu %lu ms, readback 0x%08x cfg_done 0x%08x", Port, (ULONG)OldPa, (ULONG)Pa,
         Ok ? (InjectTimeout ? "TIMEOUT (injected by FlipRejectOnce 3)" : "confirmed") : "TIMEOUT",
         Table ? ((Buf->Layout == RKG_DISP_LAYOUT_AFBC) ? "whole afbc table" : "whole linear table")
               : ((Buf->Layout == RKG_DISP_LAYOUT_AFBC) ? "address only (afbc)" : "address only"),
         (ULONG)N, RkgDispCalcMpoWinLabel(RightWin), S.Polls, S.ElapsedMs, S.Last, S.CfgDone);
  if (Ok && !InjectTimeout) {
    InterlockedExchange(&Disp->StereoRightHwOpen[Port], 1);
    return STATUS_SUCCESS;
  }

  // 失败时不能让右窗按新视图继续扫：先关右窗。桌面整张表仍按原语义关窗；只写地址仍回写旧地址。
  RightShut = RkgDispMpoStereoRightClose(Disp, Port, RightWin);
  InterlockedExchange(&Disp->StereoRightHwOpen[Port], RightShut ? 0 : 1);
  if (!RightShut) {
    GpuLog('W', RKG_DISP_LOG_FLIP " port %lu stereo mode switch failure: right view %s close is not confirmed; the "
           "window is treated as possibly open", Port, RkgDispCalcMpoWinLabel(RightWin));
  }
  if (Table) {
    PCSTR   CloseWhy = NULL;
    BOOLEAN Shut = RkgDispDeskClose(Disp, Port, TRUE, NULL, NULL, &CloseWhy);

    if (Undone != NULL) {
      *Undone = Shut;
    }
    GpuLog(Shut ? 'W' : 'E', RKG_DISP_LOG_VOP2 " port %lu desktop window %s after the stereo table timeout%s%s", Port,
           Shut ? "closed" : "NOT closed", (CloseWhy != NULL) ? ": " : "", (CloseWhy != NULL) ? CloseWhy : "");
    return STATUS_UNSUCCESSFUL;
  }
  RbN = RkgDispFlipSlowAddrWrites(Disp, Port, Buf->Layout, OldPa, W, RKG_DISP_BASE_WRITE_COUNT_AFBC);
  if (RbN == 0u) {
    GpuLog('E', RKG_DISP_LOG_VOP2 " port %lu stereo rollback skipped: old value 0x%016llx is not a usable scan address",
           Port, (ULONGLONG)OldPa);
    return STATUS_UNSUCCESSFUL;
  }
  Ok = RkgDispVop2Settle(Disp, Port, W, RbN, RKG_DISP_SETTLE_MST, OldPa, NULL, NULL, &RbSettle);
  if (Undone != NULL) {
    *Undone = Ok;
  }
  GpuLog(Ok ? 'W' : 'E', RKG_DISP_LOG_VOP2 " port %lu stereo rollback -> 0x%08x %s: polls %lu %lu ms, readback 0x%08x "
         "cfg_done 0x%08x (right view close %s)", Port, (ULONG)OldPa, Ok ? "confirmed" : "TIMEOUT", RbSettle.Polls,
         RbSettle.ElapsedMs, RbSettle.Last, RbSettle.CfgDone, RightShut ? "confirmed" : "NOT confirmed");
  return STATUS_UNSUCCESSFUL;
}

// 翻页之外重写一个口的桌面窗口（声明处有约定）。缓冲与它的提交号取这个源最近一次翻页记下的主表面，写法与翻页同一个
// 判定（RkgDispFlipDeskPlan → RkgDispCalcDeskFlipPlan），写点是慢路径 RkgDispSwitchDesk（写组经中断同步，等读回）。
// 参考在恢复时按每个平面的整份状态重写窗口 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490]。
// 配不上描述时与翻页一样不写本口，不改扫固件帧缓冲。PASSIVE，调用方持 Disp->Lock。
uint32_t
RkgDispDeskRewrite (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ ULONG64 *Pa, _Out_ PCSTR *Why)
{
  RKG_DISP_MAIN_BUF Rec;
  RKG_DISP_DESK_BUF Buf;
  uint32_t          Plan;
  uint32_t          Hold = RKG_DISP_DESKFLIP_R_OK;
  uint32_t          How;
  LONG              WantSeq = 0;
  ULONG             Feed;
  BOOLEAN           Undone = FALSE;
  NTSTATUS          St;
  RKG_DISP_WIN_WRITE StereoW[RKG_DISP_MPO_WIN_MAX_WRITES];
  uint32_t          StereoN = 0u;
  uint32_t          RightWin = 0u;
  PCSTR             StereoWhy = NULL;
  RKG_DISP_DESKEN_PLAN EnPlan;
  uint32_t          TdrWas;

  *Pa = 0;
  *Why = NULL;
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    *Why = "no display context or the port is out of range";
    return RKG_DISP_DESK_RW_SKIP;
  }
  Feed = Disp->Tgt[Port].Feed;
  if (Feed >= RKG_DISP_SRC_COUNT) {
    *Why = "no source feeds the port";
    return RKG_DISP_DESK_RW_SKIP;
  }
  if (Port == RKG_DISP_PORT1 && Disp->Port1LayerBound == 0) {
    *Why = "the desktop is not bound (reason in the disp.mode bind line)";
    return RKG_DISP_DESK_RW_SKIP;
  }
  // 整卡复位关窗标记：OLD 时记录里是复位前的主表面（系统已撤下它的映射），整条不做，窗口留给复位之后的第一笔翻页。
  // 先读标记、后读记录：翻页先记主表面、后改标记，读到 RECORDED 时读到的记录已是复位之后的。
  TdrWas = RkgDispDeskEnTake(Disp, Port, RKG_DISP_DESKEN_REPLAY, &EnPlan);
  if (EnPlan.En == RKG_DISP_DESKEN_HOLD) {
    *Why = "the desktop window stays closed until the first flip after the reset writes a new address";
    return RKG_DISP_DESK_RW_SKIP;
  }
  if (!RkgDispMainBufRead(Disp, Feed, &Rec) || RkgDispCalcScanAddrUsable(Rec.Pa) == 0u) {
    *Why = "the source has no usable main surface recorded by a flip";
    return RKG_DISP_DESK_RW_SKIP;
  }
  *Pa = Rec.Pa;
  RtlZeroMemory(&Buf, sizeof(Buf));
  Buf.Layout = RKG_DISP_LAYOUT_LINEAR;
  Buf.Format = Rec.Format;
  Buf.Width = Rec.Width;
  Buf.Height = Rec.Height;
  Buf.BufW = Rec.BufW;
  Buf.BufH = Rec.BufH;
  Buf.Pitch = Rec.Pitch;
  // 仍是立体源时，恢复不能只重写左窗。先核对最近一次翻页记下的右窗扫描地址与本口借用关系，并排好右窗写表；
  // 信息不够或表排不出时整次恢复失败，左窗也一笔不写，避免只恢复半个立体画面。
  if (Disp->Src[Feed].Stereo != 0) {
    RightWin = (uint32_t)InterlockedCompareExchange(&Disp->StereoRightWin[Port], 0, 0);
    if (Rec.RightPa == 0u) {
      StereoWhy = "the main surface record has no right-view scan address";
    } else if ((ULONG)InterlockedCompareExchange(&Disp->StereoRightOwner[Port], 0, 0) != Feed + 1u) {
      // 借用有没有看 Owner：借来的窗口可以是 CLUSTER0（编号 0）
      StereoWhy = "the right-view overlay borrow is missing or owned by another source";
    } else {
      StereoN = RkgDispFlipStereoRightWrites(Disp, Port, Feed, Rec.Format, Rec.Pitch, Rec.Width, Rec.Height,
                                             Rec.RightPa, StereoW, RKG_DISP_MPO_WIN_MAX_WRITES);
      if (StereoN == 0u) {
        StereoWhy = "the right-view scan pages or window table are not usable";
      }
    }
    if (StereoN == 0u) {
      *Why = StereoWhy;
      GpuLog('W', RKG_DISP_LOG_FLIP " stereo rewrite port %lu source %lu failed before any write: %s (right pa "
             "0x%016llx, borrowed window %lu, main pa 0x%016llx)", Port, Feed, StereoWhy, (ULONGLONG)Rec.RightPa,
             (ULONG)RightWin, (ULONGLONG)Rec.Pa);
      return RKG_DISP_DESK_RW_FAIL;
    }
  }
  Plan = RkgDispFlipDeskPlan(Disp, Port, Rec.Seq, Rec.Layout, &Buf, Rec.Len, &Hold, &WantSeq);
  if (Plan == RKG_DISP_DESKFLIP_HOLD) {
    if (Port == RKG_DISP_PORT0) {
      InterlockedExchange(&Disp->Port0WantWhy, (LONG)Hold);
    }
    InterlockedExchange(&RkgDispFlipTableWhy[Port], (LONG)Hold);
    *Why = RkgDispCalcDeskFlipWhyName(Hold);
    return RKG_DISP_DESK_RW_SKIP;
  }
  How = (Plan == RKG_DISP_DESKFLIP_ADDR) ? RKG_DISP_DESK_SW_ADDR
                                         : ((Rec.Layout == RKG_DISP_LAYOUT_AFBC) ? RKG_DISP_DESK_SW_AFBC
                                                                                 : RKG_DISP_DESK_SW_LINEAR);
  if (How == RKG_DISP_DESK_SW_ADDR && StereoN == 0u && RkgDispReadBase(Disp, Port) == Rec.Pa) {
    // 复位关窗标记为 RECORDED 时这个地址已是复位之后的：按可见状态开窗（复位关掉的窗口没有别的路径重开）。
    if (EnPlan.TdrUsed != 0u) {
      RkgDispFlipDeskEnAfter(Disp, Port, EnPlan.En);
      RkgDispDeskEnDone(Disp, Port, &EnPlan, TdrWas);
      RkgDispFlipTdrDeskNote(Disp, Port, RKG_DISP_DESKEN_REPLAY, &EnPlan, Rec.Pa);
    }
    *Why = "the window is not described by the driver and the port already scans the main surface, no write";
    return RKG_DISP_DESK_RW_DONE;
  }
  St = (StereoN != 0u)
           ? RkgDispFlipSwitchDeskStereo(Disp, Port, Rec.Pa, &Buf, How, FALSE, &Undone, StereoW, StereoN, RightWin)
           : RkgDispSwitchDesk(Disp, Port, Rec.Pa, &Buf, How, FALSE, &Undone);
  if (!NT_SUCCESS(St)) {
    if (St == STATUS_INVALID_PARAMETER) {
      *Why = "the window table is rejected (reason in the disp.vop2 line above), nothing written";
    } else if (How == RKG_DISP_DESK_SW_ADDR) {
      *Why = Undone ? "the address was not confirmed, the old address is back"
                    : "the address was not confirmed and the rollback failed";
    } else {
      *Why = Undone ? "the table timed out, the desktop window is closed"
                    : "the table timed out and closing the window also failed";
    }
    return RKG_DISP_DESK_RW_FAIL;
  }
  InterlockedExchange(&Disp->DeskState[Port], RKG_DISP_DESK_LAYFMT(Buf.Layout, Buf.Format));
  if (How != RKG_DISP_DESK_SW_ADDR) {
    RkgDispFlipDeskDone(Disp, Port, WantSeq, &Buf);
  }
  // 复位关窗标记为 RECORDED：整张表的使能位已按可见状态写；只写地址时在地址确认之后按可见状态开窗。两种都清标记。
  if (EnPlan.TdrUsed != 0u) {
    if (How == RKG_DISP_DESK_SW_ADDR) {
      RkgDispFlipDeskEnAfter(Disp, Port, EnPlan.En);
    }
    RkgDispDeskEnDone(Disp, Port, &EnPlan, TdrWas);
    RkgDispFlipTdrDeskNote(Disp, Port, RKG_DISP_DESKEN_REPLAY, &EnPlan, Rec.Pa);
  }
  *Why = (How == RKG_DISP_DESK_SW_ADDR) ? "address written (the window is not described by the driver), the readback matches"
                                        : "whole window table written, the readback matches";
  return RKG_DISP_DESK_RW_DONE;
}

// 慢路径整张表失败时的拒绝原因：[口][关窗口是否生效][是否开关 FlipRejectOnce 值 3 的注入]。都是字符串常量。
static PCSTR const RkgDispFlipTableFailWhy[RKG_DISP_PORT_COUNT][2][2] = {
  { { "port 0 window table timed out and closing the desktop window also failed",
      "port 0 window table timed out and closing the desktop window also failed (FlipRejectOnce 3)" },
    { "port 0 window table timed out, the desktop window is closed",
      "port 0 window table timed out, the desktop window is closed (FlipRejectOnce 3)" } },
  { { "port 1 window table timed out and closing the desktop window also failed",
      "port 1 window table timed out and closing the desktop window also failed (FlipRejectOnce 3)" },
    { "port 1 window table timed out, the desktop window is closed",
      "port 1 window table timed out, the desktop window is closed (FlipRejectOnce 3)" } },
};

// 每口第一次切到 AFBC、第一次切回线性各写一行（窗口、格式、结果），之后只计数。
static volatile LONG RkgDispFlipAfbcLog[RKG_DISP_PORT_COUNT];
static volatile LONG RkgDispFlipLinearLog[RKG_DISP_PORT_COUNT];

static VOID
RkgDispFlipLayoutSwitchLog (_In_ ULONG Port, _In_ uint32_t OldLayout, _In_ uint32_t NewLayout, _In_ uint32_t Format,
                            _In_ PCSTR Path, _In_ PCSTR Result)
{
  volatile LONG *Seq;
  LONG           Nth;

  if (OldLayout == NewLayout || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Seq = (NewLayout == RKG_DISP_LAYOUT_AFBC) ? &RkgDispFlipAfbcLog[Port] : &RkgDispFlipLinearLog[Port];
  Nth = InterlockedIncrement(Seq);
  if (Nth == 1) {
    GpuLog('I', RKG_DISP_LOG_FLIP " port %lu desktop window switched to %s (format %lu) on the %s path: %s; later "
           "switches of this kind on this port are counted only", Port,
           (NewLayout == RKG_DISP_LAYOUT_AFBC) ? "afbc" : "linear", Format, Path, Result);
  }
}

// 最近一次翻页本体拒绝的原因（都是字符串常量）。多平面设扫描地址交给本体的那一次被拒时，按它写拒绝行：
// 本体的日志在 DIRQL 被 GpuLog 丢弃，多平面那一路的拒绝行经日志环写得出来。
static PCSTR volatile RkgDispFlipLastWhy;

// 就绪时光圈地址核对的拒绝原因各写全第一次：源、段号、地址、整面长度与光圈的基址、长度（拒绝要写原因）。
// Rej 取 RKG_DISP_AP_*；4 表示"已就绪而表未建"，5 表示"首页或末页的表项是哑页"。之后只计数，
// 拒绝行与 FlipReject 仍然记。
static VOID
RkgDispFlipApNote (_In_ ULONG Source, _In_ uint32_t Rej, _In_ ULONG64 Addr, _In_ ULONG64 Len, _In_ ULONG64 Base,
                   _In_ uint32_t Size)
{
  uint32_t Bit = 1u << (Rej & 7u);
  LONG     Prev;

  Prev = InterlockedOr(&RkgDispFlipApSeen, (LONG)Bit);
  if ((Prev & (LONG)Bit) != 0) {
    return;
  }
  if (Rej == 4u) {
    GpuLog('W', RKG_DISP_LOG_FLIP " source %lu flip address rejected: vop_mmu is ready but its page table is not "
           "built; address %016llx of %llu bytes", Source, Addr, Len);
  } else if (Rej == 5u) {
    GpuLog('W', RKG_DISP_LOG_FLIP " source %lu flip address rejected in the aperture (a dummy page in the first or "
           "last page table entry): segment 1, address %016llx of %llu bytes; the aperture is base %016llx of 0x%x "
           "bytes", Source, Addr, Len, Base, Size);
  } else if (Rej == RKG_DISP_AP_FORM) {
    GpuLog('W', RKG_DISP_LOG_FLIP " source %lu flip address rejected in the aperture (segment-offset form 2): "
           "segment 1, address %016llx of %llu bytes is below the aperture base %016llx of 0x%x bytes", Source, Addr,
           Len, Base, Size);
  } else {
    GpuLog('W', RKG_DISP_LOG_FLIP " source %lu flip address rejected in the aperture (outside the aperture or not "
           "page aligned): segment 1, address %016llx of %llu bytes; the aperture is base %016llx of 0x%x bytes",
           Source, Addr, Len, Base, Size);
  }
}

// 首末页核对（RkgVopMmuScanCheck）失败时的拒绝原因与第一次写全：回拒绝行用的英文原因串。Rej 是它的结论。
static PCSTR
RkgDispFlipScanWhy (_In_ ULONG Source, _In_ uint32_t Rej, _In_ ULONG64 Addr, _In_ ULONG64 Len, _In_ ULONG64 Base,
                    _In_ uint32_t Size)
{
  if (Rej == RKG_VOPMMU_SCAN_DUMMY) {
    RkgDispFlipApNote(Source, 5u, Addr, Len, Base, Size);
    return "the first or last page table entry is a dummy page (that page is not mapped for display)";
  }
  if (Rej == RKG_VOPMMU_SCAN_NOTREADY) {
    RkgDispFlipApNote(Source, 4u, Addr, Len, Base, Size);
    return "vop_mmu is ready but its page table is not built";
  }
  RkgDispFlipApNote(Source, RKG_DISP_AP_RANGE, Addr, Len, Base, Size);
  return "surface is outside the aperture segment";
}

// 拒绝一次翻页：计 FlipReject（0xE03），前几条限频记日志。Disp 非空由调用者保证。
// 这一行经 GpuLog 写，DIRQL 上被丢弃。多平面那一路（Call 非空）只计数、写诊断记录与 LastWhy，不写这一行——
// 入口经日志环写的那一条（RkgDispMpoFlipRefuseNote）带同样的原因与完成说明，两条并存会在 PASSIVE/DISPATCH 下
// 各出一行。How 是"这笔怎样报完成"的一句话，接在原文之后；不接受完成的那一支传 NULL。
// 返回 STATUS_INVALID_PARAMETER 只给没有源记录可写的那一支（源号越界）。
static NTSTATUS
RkgDispFlipRejectNote (_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Segment, _In_ ULONG64 Addr, _In_ PCSTR Why,
                       _In_opt_ PCSTR How, _In_ BOOLEAN Log)
{
  LONG Seq = InterlockedIncrement(&RkgDispFlipRejectSeq);

  RkgDispFlipLastWhy = Why;
  InterlockedIncrement((volatile LONG *)&Disp->FlipReject);
  if (Log != FALSE) {
    if (How != NULL) {
      GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'W' : 'D',
             RKG_DISP_LOG_FLIP " source %lu flip rejected (%s): segment %lu addr %016llx; %s", Source, Why, Segment, Addr,
             How);
    } else {
      GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'W' : 'D',
             RKG_DISP_LOG_FLIP " source %lu flip rejected (%s): segment %lu addr %016llx", Source, Why, Segment, Addr);
    }
  }
  // 拒绝也记一条诊断（分类占位 rejected）。拒绝时还没有分配记录可读。
  RkgDispFlipTraceRecord(Disp, Source, 0u, 0u, RKG_DISP_FLIP_CLASS_OTHER, NULL, NULL, Addr, 0u, 0u, 0u, 0u, 1u);
  return STATUS_INVALID_PARAMETER;
}

static NTSTATUS
RkgDispFlipReject (_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Segment, _In_ ULONG64 Addr, _In_ PCSTR Why)
{
  return RkgDispFlipRejectNote(Disp, Source, Segment, Addr, Why, NULL, TRUE);
}

// 层 0 的源记录改写（不写寄存器），在中断同步里做：与 ISR 的生效搬运互斥（RkgDispMpoRecSync）。
typedef struct _RKG_DISP_FLIP_REC_CTX {
  PRKG_DISP                   Disp;
  ULONG                       Source;
  LONG                        CommitSeq;
  const RKG_DISP_FLIP_REFUSE *Plan;        // 非空：记成已生效（RkgDispFlipRefuseMarkSync）
  ULONG64                     PresentId;   // Plan 为空：记进待生效的一笔的编号与地址（RkgDispFlipPendSync）
  ULONG64                     Pa;
} RKG_DISP_FLIP_REC_CTX;

// 记账的内容由纯函数定（主机单测逐项核对），这里只把六项写回源记录：先清待确认，再写已扫。层 0 从待生效的一笔里
// 去掉（这一笔已直接记成已生效，帧起点的生效搬运不能再把旧编号搬回去）。
static BOOLEAN
RkgDispFlipRefuseMarkSync (_In_ PVOID Ctx)
{
  RKG_DISP_FLIP_REC_CTX *C = (RKG_DISP_FLIP_REC_CTX *)Ctx;
  RKG_DISP_FLIP_RECORD   Rec;
  PRKG_DISP_SOURCE       Src = &C->Disp->Src[C->Source];

  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.PendingPa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->PendingPa, 0, 0);
  Rec.PendingPresentId = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->PendingPresentId, 0, 0);
  Rec.PendingSeq = InterlockedCompareExchange(&Src->PendingSeq, 0, 0);
  (VOID)RkgDispCalcFlipRefuseApply(C->Plan, C->CommitSeq, &Rec);
  InterlockedExchange(&Src->PendingSeq, Rec.PendingSeq);
  InterlockedExchange64((volatile LONG64 *)&Src->PendingPa, (LONG64)Rec.PendingPa);
  RkgDispMpoPendDrop(C->Disp, C->Source, 1u);
  InterlockedIncrement(&C->Disp->MpoScanGen[C->Source]);   // 已生效的一笔正在改（奇数），DPC 读到时重读
  InterlockedExchange64((volatile LONG64 *)&Src->ScanPa, (LONG64)Rec.ScanPa);
  InterlockedExchange64((volatile LONG64 *)&Src->ScanPresentId, (LONG64)Rec.ScanPresentId);
  InterlockedIncrement(&C->Disp->MpoScanGen[C->Source]);
  InterlockedExchange(&Src->ScanSeq, Rec.ScanSeq);
  InterlockedExchange(&Src->ScanRefused, (LONG)Rec.ScanRefused);
  return TRUE;
}

// 把纯函数算好的一笔记账写回源记录（不写寄存器）。返回 1 = 写好了。
uint32_t
RkgDispFlipRefuseMarkPlan (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_DISP_FLIP_REFUSE *Plan,
                           _In_ LONG CommitSeq)
{
  RKG_DISP_FLIP_REC_CTX C;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Plan == NULL) {
    return 0;                                    // 没有源记录可写：调用方保留原返回码
  }
  RtlZeroMemory(&C, sizeof(C));
  C.Disp = Disp;
  C.Source = Source;
  C.CommitSeq = CommitSeq;
  C.Plan = Plan;
  RkgDispMpoRecSync(Disp, RkgDispFlipRefuseMarkSync, &C);
  // 层 0 这一笔记成已扫、没有等帧起点：翻页日志记成已取消（编号非 0 才写）。降级、口关着、源不可见与拒绝都经这里。
  if (Plan->ScanPresentId != 0u) {
    ULONG64 Ids[RKG_HWFQ_LAYERS];

    RtlZeroMemory(Ids, sizeof(Ids));
    Ids[0] = Plan->ScanPresentId;
    RkgDispHwfqRetire(Disp, Source, 1u, Ids, FALSE);
  }
  return 1;
}

// 层 0 的这一笔写进了硬件（或口都关着、只记账）：编号进待生效的一笔并打写组序号，再记地址与它的提交号。帧起点中断
// 判这一笔整笔生效时一起搬（RkgDispMpoLatch）。
static BOOLEAN
RkgDispFlipPendSync (_In_ PVOID Ctx)
{
  RKG_DISP_FLIP_REC_CTX *C = (RKG_DISP_FLIP_REC_CTX *)Ctx;
  PRKG_DISP_SOURCE       Src = &C->Disp->Src[C->Source];

  RkgDispMpoPend(C->Disp, C->Source, 0, C->PresentId, 0, FALSE);
  InterlockedExchange(&Src->PendingSeq, C->CommitSeq);
  InterlockedExchange64((volatile LONG64 *)&Src->PendingPa, (LONG64)C->Pa);
  return TRUE;
}

static VOID
RkgDispFlipPend (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ LONG CommitSeq, _In_ ULONG64 PresentId, _In_ ULONG64 Pa)
{
  RKG_DISP_FLIP_REC_CTX C;

  RtlZeroMemory(&C, sizeof(C));
  C.Disp = Disp;
  C.Source = Source;
  C.CommitSeq = CommitSeq;
  C.PresentId = PresentId;
  C.Pa = Pa;
  RkgDispMpoRecSync(Disp, RkgDispFlipPendSync, &C);
}

// 被接受、不等垂直同步读回确认就记成已扫的一笔：计划由纯函数 RkgDispCalcFlipAcceptPlan 给（地址与编号是这一笔、
// 不强制上报），写回与被拒的一笔同一个函数（RkgDispFlipRefuseMarkPlan：待确认两项清 0、提交号与本次提交同号）。
static VOID
RkgDispFlipMarkAccepted (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG64 Pa, _In_ ULONG64 PresentId,
                         _In_ LONG CommitSeq)
{
  RKG_DISP_FLIP_REFUSE Plan;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT ||
      RkgDispCalcFlipAcceptPlan(Pa, PresentId, Disp->Src[Source].TargetMask, &Plan) == 0u) {
    return;
  }
  (VOID)RkgDispFlipRefuseMarkPlan(Disp, Source, &Plan, CommitSeq);
}

// 多平面入口用：按地址/编号算记账（RkgDispCalcFlipRefuse）再写回。地址与编号、要不要强制上报、这次由谁报，
// 全由纯函数定；这里只读源记录里的目标位图与就绪口。
uint32_t
RkgDispFlipRefuseMark (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ uint64_t Addr, _In_ uint64_t Pa,
                       _In_ uint64_t PresentId, _In_ LONG CommitSeq, _Out_opt_ RKG_DISP_FLIP_REFUSE *Plan)
{
  RKG_DISP_FLIP_REFUSE_IN In;
  RKG_DISP_FLIP_REFUSE    Out;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return 0;                                    // 没有源记录可写：调用方保留原返回码
  }
  In.Addr = Addr;
  In.Pa = Pa;
  In.PresentId = PresentId;
  In.Targets = Disp->Src[Source].TargetMask;
  In.ReadyMask = RkgDispReadyMask(Disp);
  if (RkgDispCalcFlipRefuse(&In, &Out) == 0) {
    return 0;
  }
  if (RkgDispFlipRefuseMarkPlan(Disp, Source, &Out, CommitSeq) == 0) {
    return 0;
  }
  if (Plan != NULL) {
    *Plan = Out;
  }
  return 1;
}

// 被拒翻转的一次拒绝行要补的那一句：这笔由谁、在什么时候报完成，记成已扫的地址与编号是多少。
// 回的是静态字符串以外的东西（地址与编号），所以写在调用方给的缓冲里；缓冲不够时截断，不分配。
static VOID
RkgDispFlipRefuseHow (_In_ const RKG_DISP_FLIP_REFUSE *Plan, _In_ uint32_t Wrote, _Out_writes_(Len) PCHAR Text,
                      _In_ ULONG Len)
{
  (VOID)RtlStringCbPrintfA(Text, Len, "%s, pa %016llx present id %llu recorded as scanned (targets 0x%lx), %s",
                           RkgDispCalcFlipWroteName(Wrote), (ULONGLONG)Plan->ScanPa,
                           (ULONGLONG)Plan->ScanPresentId, Plan->Targets, RkgDispCalcFlipRefuseName(Plan->Report));
}

// 选支的基准输入：所有判据都当"通过"，调用点只改它那一支不成立的那一项。目标位图与就绪口按当前状态填。
static RKG_DISP_FLIP_BRANCH_IN
RkgDispFlipBranchBase (_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG64 Addr, _In_ ULONG64 Pa,
                       _In_ ULONG64 PresentId)
{
  RKG_DISP_FLIP_BRANCH_IN B;

  RtlZeroMemory(&B, sizeof(B));
  B.PortReady = 1u;
  B.SegmentIsScanout = 1u;
  B.SegPresent = 1u;
  B.Span = 1u;
  B.ModeOk = 1u;
  B.ConvertOk = 1u;
  B.Check = RKG_DISP_FLIP_OK;
  B.WriteOk = 1u;
  B.Addr = Addr;
  B.Pa = Pa;
  B.PresentId = PresentId;
  if (Disp != NULL && Source < RKG_DISP_SRC_COUNT) {
    B.Targets = Disp->Src[Source].TargetMask;
  }
  B.ReadyMask = RkgDispReadyMask(Disp);
  return B;
}

// 拒绝一笔翻转之后仍然报完成（维护者决定）。支号、返回码、已写入的笔与记账全部取纯函数 RkgDispCalcFlipBranch
// 的结论：拒绝行与 FlipReject 计数保留，行尾补一句这笔怎样报完成以及已经写进硬件的是什么；图层 0 的地址与编号
// 记成已扫，带叠加层的调用把各层编号也记成已扫；返回 Br->Status（被拒的各支是 STATUS_SUCCESS），系统的翻页项
// 不再留在队列里每帧重发。带 Call 的那一路把"由谁报"与"已写了什么"回填进 Call，由入口经日志环写一行
// （RkgDispMpoFlipRefuseNote），本体自己的 GpuLog 行不写（否则 PASSIVE/DISPATCH 下会出两行）。
static NTSTATUS
RkgDispFlipRefuse (_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Segment, _In_ ULONG64 Addr, _In_ PCSTR Why,
                   _In_ const RKG_DISP_FLIP_BRANCH *Br, _In_opt_ RKG_DISP_MPO_CALL *Call)
{
  LONG CommitSeq = (Source < RKG_DISP_SRC_COUNT)
                       ? InterlockedCompareExchange(&Disp->Src[Source].CommitSeq, 0, 0)
                       : 0;
  CHAR How[256];

  if (Br == NULL) {
    return STATUS_SUCCESS;
  }
  (VOID)RkgDispFlipRefuseMarkPlan(Disp, Source, &Br->Refuse, CommitSeq);
  if (Call != NULL) {
    // 这一笔带叠加层：把平面表里各层的编号也记成已扫（开着的与关掉的都算），并置 Call->Refused，让两个多平面
    // 入口不把这一次算成放行；回填给入口写拒绝行用的两项。叠加窗口笔已进影子寄存器时（Wrote 含 SHADOW）那几层留在
    // 待生效的一笔里，随之后任一笔本口 CFG_DONE 生效。
    (VOID)RkgDispMpoFlipRefusePages(Disp, Call, (BOOLEAN)((Br->Wrote & RKG_DISP_FLIP_WROTE_SHADOW) != 0u));
    Call->RefuseReport = Br->Refuse.Report;
    Call->RefuseWrote = RkgDispCalcFlipWroteName(Br->Wrote);
  }
  RkgDispFlipRefuseHow(&Br->Refuse, Br->Wrote, How, sizeof(How));
  (VOID)RkgDispFlipRejectNote(Disp, Source, Segment, Addr, Why, How, (BOOLEAN)(Call == NULL));
  return (NTSTATUS)Br->Status;
}

// 一次拒绝：先按调用点填好的输入选支（RkgDispCalcFlipBranch），再按结论记账、写日志、返回它的返回码。
static NTSTATUS
RkgDispFlipRefuseBranch (_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Segment, _In_ ULONG64 Addr,
                         _In_ PCSTR Why, _In_ RKG_DISP_FLIP_BRANCH_IN B, _In_opt_ RKG_DISP_MPO_CALL *Call)
{
  RKG_DISP_FLIP_BRANCH Br;

  if (RkgDispCalcFlipBranch(&B, &Br) == 0) {
    return STATUS_SUCCESS;                       // 防御：参数不可用时照旧返回成功，不把翻转留在队列里
  }
  return RkgDispFlipRefuse(Disp, Source, Segment, Addr, Why, &Br, Call);
}

// 分配记录读到之后的第二道光圈核对。入口先做的一道只能按提交模式估一个线性长度；AFBC 的头表与数据区、以及
// 模式切换送来的大分配都按分配记录的 BufW/BufH/Pitch 决定真实尾页。BufLen 与 ModeSpan 相同时第一道已经核过，
// 直接放行；不同则按同一组光圈边界与首页/末页规则重核。核对失败时本函数走同一个拒绝分支并回它的返回值，
// *Pass 置 FALSE；调用点此时还没有写任何寄存器。任意 IRQL。
static NTSTATUS
RkgDispFlipAllocScanCheck (_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Segment, _In_ ULONG64 Addr,
                           _In_ ULONG64 PresentId, _In_ const RKG_VOPMMU_PLAN *ApPlan, _In_ ULONG64 ModeSpan,
                           _In_ ULONG64 BufLen, _Inout_ uint32_t *Form, _In_opt_ RKG_DISP_MPO_CALL *Call,
                           _Out_ BOOLEAN *Pass)
{
  RKG_DISP_AP_CHK Ap;
  uint32_t        Rej;

  *Pass = TRUE;
  if (BufLen == ModeSpan) {
    return STATUS_SUCCESS;
  }
  RtlZeroMemory(&Ap, sizeof(Ap));
  Ap.Segment = Segment;
  Ap.Base = ApPlan->ApertureBase;
  Ap.Size = ApPlan->ApertureSize;
  Ap.Addr = Addr;
  Ap.Len = BufLen;
  Rej = RkgDispCalcApCheck(&Ap, Form);
  if (Rej != RKG_DISP_AP_OK) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

    RkgDispFlipApNote(Source, Rej, Addr, BufLen, ApPlan->ApertureBase, ApPlan->ApertureSize);
    B.ConvertOk = 0u;
    *Pass = FALSE;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr,
                                   (Rej == RKG_DISP_AP_FORM)
                                       ? "segment address is the segment-offset form (2): below the aperture base"
                                       : "surface is outside the aperture segment",
                                   B, Call);
  }
  Rej = RkgVopMmuScanCheck(Addr, BufLen);
  if (Rej != RKG_VOPMMU_SCAN_OK) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

    B.ConvertOk = 0u;
    *Pass = FALSE;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr,
                                   RkgDispFlipScanWhy(Source, Rej, Addr, BufLen, ApPlan->ApertureBase,
                                                      ApPlan->ApertureSize),
                                   B, Call);
  }
  return STATUS_SUCCESS;
}

// 分配记录读不到的原因（日志用）。读不到记录时不核对、照原路径写硬件，所以这不是拒绝。
static PCSTR
RkgDispFlipNoRecordWhy (uint32_t Cause)
{
  switch (Cause) {
    case RKG_DISP_FLIP_NOREC_EMPTY:
      return "the handle is empty";
    case RKG_DISP_FLIP_NOREC_GONE:
      return "the allocation was destroyed";
    case RKG_DISP_FLIP_NOREC_UNFILLED:
      return "the record is not filled (width, height, pitch or format is 0)";
    default:
      return "the handle is not an allocation record of this driver";
  }
}

// ---- 翻页诊断（Parameters\FlipTrace） -------------------------------------------------------------------------------
// 每帧翻页多在 DIRQL 进来，GpuLog 在那里丢弃，逐条日志到不了 64 MB 环。这里先写两份无锁记录（结构见
// dispout.h 的 RKG_DISP_FLIP_TRACE_ENTRY 一节），停设备时由 RkgDispFlipTraceDump 在 PASSIVE 转储：
//   * 环形：最近 RKG_DISP_FLIP_TRACE_N 条翻页（含拒绝路径），记层号、窗口、分配句柄、私有标志、分类、驻留段与
//     四个状态位。层 0 由设扫描地址与多平面翻页的层 0 记，叠加层由 RkgDispFlipTraceOverlays 记；
//   * 类别转变表：按（源、层）记 dwm 主表面 → 可显示分配 的每次转变。直接翻转发生与否从这张表一眼看出。
// 并发口径：序号用 InterlockedIncrement 取槽，槽内写入无锁——同一时刻两个 CPU 各写各的槽，转储时最多读到
// 半写的条目（照打，序号能认出）。不拿锁、不分配，任意 IRQL 可调。开关关时 FlipTrace 为 NULL，一笔不写。
_Use_decl_annotations_
VOID
RkgDispFlipTraceRecord (PRKG_DISP Disp, ULONG Source, ULONG Layer, ULONG Window, uint32_t Class,
                        const RKG_DISP_FLIP_ALLOC *Alloc, HANDLE hAllocation, ULONG64 Addr, uint32_t ContextCount,
                        uint32_t Ifex, uint32_t Downgrade, uint32_t NoRecord, uint32_t Reject)
{
  RKG_DISP_FLIP_TRACE_ENTRY *Ring;
  volatile LONG *Last;
  LONG   Seq;
  uint8_t Flags = 0;

  if (Disp == NULL || Disp->FlipTrace == NULL) {
    return;
  }
  if (ContextCount != 0u) {
    Flags |= RKG_DISP_FLIP_TF_PERFRAME;
  }
  if (Ifex != 0u) {
    Flags |= RKG_DISP_FLIP_TF_IFEX;
  }
  if (Downgrade != 0u) {
    Flags |= RKG_DISP_FLIP_TF_DOWNGRADE;
  }
  if (NoRecord != 0u) {
    Flags |= RKG_DISP_FLIP_TF_NORECORD;
  }
  if (Reject != 0u) {
    Flags |= RKG_DISP_FLIP_TF_REJECT;
    Class = RKG_DISP_FLIP_TF_CLASS_REJECT;
  }
  Seq = InterlockedIncrement(&Disp->FlipTraceSeq);
  Ring = &Disp->FlipTrace[(ULONG)(Seq - 1) % RKG_DISP_FLIP_TRACE_N];
  RkgDispCalcFlipTraceFill(Ring, (uint32_t)Seq, (uint64_t)(ULONG_PTR)hAllocation, Addr,
                           (Alloc != NULL) ? (uint32_t)Alloc->OwnerPid : 0u, Source, Layer, Window, Class, Alloc, Flags);
  // 拒绝不改变"该源这一层现在扫什么"的分类，不进转变表。转变按（源、层）分别判。
  if (Reject == 0u && Source < RKG_DISP_SRC_COUNT && Layer < RKG_DISP_FLIP_TRACE_LAYERS) {
    // 只读上一个分类（CompareExchange(0,0) = 原子读）。层 0 的 FlipLastClass 在 RkgDispCreate 里初始化成 NONE；
    // 叠加层的 FlipOvLastClass 存"分类 + 1"，0 = 还没有（RKG_DISP 整块清零即是初值）。
    LONG     Stored;
    uint32_t Prev;

    Last = (Layer == 0u) ? &Disp->FlipLastClass[Source] : &Disp->FlipOvLastClass[Source][Layer - 1u];
    Stored = InterlockedCompareExchange(Last, 0, 0);
    Prev = (Layer == 0u) ? (uint32_t)Stored : RkgDispCalcFlipOvLastPrev((uint32_t)Stored);
    if (RkgDispCalcFlipTransRecord(Prev, Class) != 0u) {
      LONG Nth = InterlockedIncrement(&Disp->FlipTransN);

      InterlockedExchange(Last, (Layer == 0u) ? (LONG)Class : (LONG)RkgDispCalcFlipOvLastStore(Class));
      if (Nth > (LONG)RKG_DISP_FLIP_TRANS_N) {
        InterlockedIncrement(&Disp->FlipTransOverflow);   // 满了：只计数，不覆盖已记的转变
      } else {
        // 转变表：空槽分配（索引 Nth-1）写入，与环形同样的无锁口径。
        RKG_DISP_FLIP_TRANS *T = &Disp->FlipTrans[Nth - 1];

        if (Alloc != NULL) {
          T->Handle = (uint64_t)(ULONG_PTR)hAllocation;
          T->PrivFlags = (uint8_t)Alloc->PrivFlags;
          T->ResSeg = (uint8_t)Alloc->ResSeg;
          T->OwnerPid = (uint32_t)Alloc->OwnerPid;
        } else {
          T->Handle = (hAllocation != NULL) ? (uint64_t)(ULONG_PTR)hAllocation : 0u;
          T->PrivFlags = 0u;
          T->ResSeg = 0u;
          T->OwnerPid = 0u;
        }
        T->Seq = (uint32_t)Seq;
        T->Source = (uint16_t)Source;
        T->Prev = (uint8_t)Prev;
        T->Cur = (uint8_t)Class;
        T->Layer = (uint8_t)Layer;
        T->Window = (uint8_t)Window;
        // 现场日志（≤ DISPATCH 才落环；DIRQL 的那条由停设备转储补）：转变是直接翻转发生的时刻，值得占一行。
        GpuLog('I', RKG_DISP_LOG_FLIP " source %lu layer %lu window %s flip class changed: %s -> %s (allocation handle %p, "
               "priv 0x%x, resseg %lu); displayable allocation = the app buffer is flipped to the screen, dwm primary "
               "surface = DWM composed",
               Source, Layer, RkgDispCalcMpoWinLabel((uint32_t)Window), RkgDispCalcFlipTransPrevName((uint32_t)Layer, Prev),
               RkgDispCalcFlipTraceClassName(Class), hAllocation, (Alloc != NULL) ? (unsigned)Alloc->PrivFlags : 0u,
               (Alloc != NULL) ? Alloc->ResSeg : 0u);
      }
    }
  }
}

// 停设备时转储（PASSIVE；由 ddi.c 的 RkgDiagLogCounters 调）：转变表全量（'I'）、环形尾部最多
// RKG_DISP_FLIP_TRACE_DUMP_N 条（'D'）、头部一行说明怎么读。开关关时是空操作。
_Use_decl_annotations_
VOID
RkgDispFlipTraceDump (PRKG_DISP Disp)
{
  LONG Total;
  LONG Trans;
  LONG First;
  LONG i;

  if (Disp == NULL || Disp->FlipTrace == NULL) {
    return;
  }
  Total = InterlockedCompareExchange(&Disp->FlipTraceSeq, 0, 0);
  Trans = InterlockedCompareExchange(&Disp->FlipTransN, 0, 0);
  GpuLog('I', RKG_DISP_LOG_FLIP " trace dump: %ld flips recorded, class transitions %ld (overflow %ld); "
         "displayable allocation = the app buffer is flipped to the screen (direct flip), dwm primary surface = DWM "
         "composed and flipped its own primary, rejected = the flip DDI returned an error; layer 0 = desktop plane, "
         "layer 1/2 = overlay planes of the multiplane flip",
         Total, Trans, InterlockedCompareExchange(&Disp->FlipTransOverflow, 0, 0));
  for (i = 1; i <= Trans && i <= (LONG)RKG_DISP_FLIP_TRANS_N; i++) {
    const RKG_DISP_FLIP_TRANS *T = &Disp->FlipTrans[i - 1];

    GpuLog('I', RKG_DISP_LOG_FLIP " trace trans #%ld: flip %u source %u layer %u window %s: %s -> %s, handle %016llx, "
           "priv 0x%x, resseg %u, owner %u",
           i, T->Seq, (ULONG)T->Source, (ULONG)T->Layer, RkgDispCalcMpoWinLabel(T->Window),
           RkgDispCalcFlipTransPrevName(T->Layer, T->Prev), RkgDispCalcFlipTraceClassName(T->Cur),
           T->Handle, (unsigned)T->PrivFlags, (ULONG)T->ResSeg, T->OwnerPid);
  }
  // 环形尾部：只打最近 RKG_DISP_FLIP_TRACE_DUMP_N 条，更早的只在这行的条数里。
  if (Total <= 0) {
    return;
  }
  First = (Total > (LONG)RKG_DISP_FLIP_TRACE_DUMP_N) ? (Total - (LONG)RKG_DISP_FLIP_TRACE_DUMP_N + 1) : 1;
  if (First > 1) {
    GpuLog('D', RKG_DISP_LOG_FLIP " trace tail: first %ld flips not listed (ring holds %u)", First - 1,
           RKG_DISP_FLIP_TRACE_N);
  }
  for (i = First; i <= Total; i++) {
    const RKG_DISP_FLIP_TRACE_ENTRY *E = &Disp->FlipTrace[(ULONG)(i - 1) % RKG_DISP_FLIP_TRACE_N];

    GpuLog('D', RKG_DISP_LOG_FLIP " trace #%u: source %u layer %u window %s class %s, handle %016llx, priv 0x%x, std %u, "
           "segset 0x%x, resseg %u, owner %u, flags 0x%02x%s%s%s%s%s, pa %016llx", E->Seq, (ULONG)E->Source,
           (ULONG)E->Layer, RkgDispCalcMpoWinLabel(E->Window),
           RkgDispCalcFlipTraceClassName(E->Class), E->Handle, (unsigned)E->PrivFlags, (unsigned)E->StdType,
           (unsigned)E->SegSet, (ULONG)E->ResSeg, E->OwnerPid, (unsigned)E->Flags,
           ((E->Flags & RKG_DISP_FLIP_TF_PERFRAME) != 0) ? " per-frame" : " mode-switch",
           ((E->Flags & RKG_DISP_FLIP_TF_IFEX) != 0) ? " ifex" : "",
           ((E->Flags & RKG_DISP_FLIP_TF_DOWNGRADE) != 0) ? " downgraded" : "",
           ((E->Flags & RKG_DISP_FLIP_TF_NORECORD) != 0) ? " no-record" : "",
           ((E->Flags & RKG_DISP_FLIP_TF_REJECT) != 0) ? " rejected" : "", E->Pa);
  }
}

RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_TRACE_LAYERS == RKG_DISP_MPO_FLIP_OVERLAYS + 1u &&
                      RKG_DISP_FLIP_TRACE_LAYERS == RKG_DISP_MPO_MAX_PLANES,
                      "flip trace layers: desktop layer plus the overlay layers of a port");

// 第 3 版多平面翻页写通的叠加层各记一条诊断（开关 Parameters\FlipTrace 开着时）。调用点：只写叠加窗口的
// RkgDispMpoOverlayFlip 与翻页本体每帧路径里写叠加窗口的那一支，两处都在写清单进了影子寄存器（或口关着、源不可见时
// 直接记成已扫）之后调。只看 Flip 里 OvPresent = 1 的层，这次关掉或没提的层不记。每层：
//   1. 按平面上下文数据的分配句柄读分配记录（RkgAllocQueryFlip，与层 0 同一个只读快照），按层 0 的规则分类：
//      dwm 主表面 / 可显示分配 / 其它；记录读不到或没填记"其它"并置 no-record 位；
//   2. 该层按分类计数（FlipOvClass，停设备的 "disp flip counts" 行打出）；
//   3. 记一条环形：层号、写表选的窗口、写表算出的 MST（线性是缓冲首地址，AFBC 是头的首地址）作地址。
// 开关关时一笔不动（不读记录、不计数）。中断同步里跑：不拿锁、不分配，计数只用 Interlocked*。
static VOID
RkgDispFlipTraceOverlays (PRKG_DISP Disp, const RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_FLIP *Flip)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  RKG_DISP_FLIP_ALLOC                   Alloc;
  HANDLE                                hAlloc;
  NTSTATUS                              QuerySt;
  uint32_t                              Class;
  uint32_t                              NoRecord;
  ULONG                                 Slot;
  ULONG                                 i;

  if (Disp == NULL || Disp->FlipTrace == NULL || Call == NULL || Flip == NULL || Call->ppPlanes == NULL ||
      Call->Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  for (i = 0; i < Call->PlaneCount && i < RKG_DISP_MPO_MAX_PLANES; i++) {
    P = Call->ppPlanes[i];
    if (P == NULL || P->LayerIndex == 0u || P->LayerIndex >= RKG_DISP_FLIP_TRACE_LAYERS) {
      continue;
    }
    Slot = (ULONG)P->LayerIndex - 1u;
    if (Flip->OvPresent[Slot] == 0u) {
      continue;
    }
    hAlloc = NULL;
    if (P->ContextCount >= 1u && P->ppContextData != NULL && P->ppContextData[0] != NULL) {
      hAlloc = P->ppContextData[0]->hAllocation;
    }
    QuerySt = RkgAllocQueryFlip(hAlloc, Call->Dev, &Alloc);
    if (!NT_SUCCESS(QuerySt) || Alloc.Width == 0 || Alloc.Height == 0 || Alloc.Pitch == 0 || Alloc.Format == 0) {
      NoRecord = 1u;
      Class = RKG_DISP_FLIP_CLASS_OTHER;
    } else {
      NoRecord = 0u;
      Class = RkgDispCalcFlipClass(Alloc.StdType, Alloc.PrivFlags, Alloc.Surf);
    }
    if (Class >= RKG_DISP_FLIP_COUNT_CLASSES) {
      Class = RKG_DISP_FLIP_CLASS_OTHER;
    }
    InterlockedIncrement(&Disp->FlipOvClass[Slot][Class]);
    RkgDispFlipTraceRecord(Disp, Call->Source, (ULONG)P->LayerIndex, (ULONG)Flip->OvWin[Slot], Class, &Alloc, hAlloc,
                           (ULONG64)Flip->OvMst[Slot], (uint32_t)P->ContextCount, 0u, 0u, NoRecord, 0u);
  }
}

// SetVidPnSourceAddress：只认光圈段（段号 1）与第一个口。段地址是光圈的 IOVA；由 RkgDispCalcApCheck 核段号、
// 整面在光圈内与口径：地址小于光圈基址时按段内偏移口径（2）拒绝。vop_mmu 未就绪时光圈
// 不可用，翻页在入口拒绝并写原因，不进到这里换算。口径写进 AddrForm 供 0xE03 核对。
// 任一不满足就不写、计一次拒绝并限频记 'W'。其它段、块不存在、口没接管、模式不可用与慢路径超时都走同一条
// 拒绝路径：不写寄存器、把这次翻页的地址与编号记成已扫、返回 STATUS_SUCCESS，由垂直同步的 DPC 报一次完成
// （RkgDispFlipRefuse；系统的翻页项等不到完成会每帧重发，约 2 秒后超时恢复）。源号越界没有源记录可写，仍回
// STATUS_INVALID_PARAMETER。
// 提交模式不能直接扫（不是 32 位 RGB、行距与尺寸不可用）时同样走拒绝路径，不写硬件。
// 提交模式核对之后按 hAllocation 的分配记录再核分配本身的宽高、行距与格式；不兼容时不写硬件、记为
// 已扫、返回 STATUS_SUCCESS（这一支不是拒绝，不写拒绝行）。
// 本体由设扫描地址的三个入口共用。PresentId 是第 3 版给的图层 0 的编号（普通翻页与第 1 版为 0），跟地址一起记进
// 源的 PendingPresentId / ScanPresentId：带多平面标志的翻页要按它报完成（RkgDispCalcVsyncKind）。
// Flip 非空时这一帧是两平面提交：每帧那条写点里，在写桌面地址与那笔 CFG_DONE 之前先把叠加平面的
// 窗口寄存器写进去，两层内容同一个帧起点生效。单平面路径传 NULL，只写桌面窗口。
// 关平面与平面数变化用到的两个函数，函数体在后文"关平面与平面数变化"一节，写点在 RkgDispFlipApply
// 里，所以先声明。
static BOOLEAN RkgDispMpoCloseWin(PRKG_DISP Disp, ULONG Port, ULONG Layer, uint32_t *WinNo, uint32_t *Ctrl);
static ULONG RkgDispMpoClosePort(PRKG_DISP Disp, ULONG Port, ULONG Source, ULONG Layer, uint32_t WinNo, uint32_t Ctrl,
                                 BOOLEAN Commit);
static VOID RkgDispMpoRecordScanned(PRKG_DISP Disp, ULONG Source, const RKG_DISP_MPO_FLIP *Flip);
// 早退分支（一个口都没写、桌面描述配不上、降级）里这次提交的叠加层记账（定义在后文 RkgDispMpoRecordScanned 之后）。
static VOID RkgDispFlipEarlyNote(PRKG_DISP Disp, ULONG Source, RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_FLIP *Flip);
static VOID RkgDispMpoCloseRun(PRKG_DISP Disp, ULONG Source, ULONG Port);
static BOOLEAN RkgDispMpoDirect(_In_ PRKG_DISP Disp, _In_ ULONG Port);
// 源 2（DP）的翻页另走一支：目标 2 的桌面窗口是 CLUSTER0、视频端口是 VP0，都不在按口号定长的表里。
static NTSTATUS RkgDispFlipDp(PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Source, ULONG Segment, ULONG64 Addr,
                              ULONG64 PresentId, const DXGKARG_SETVIDPNSOURCEADDRESS *Set, RKG_DISP_MPO_CALL *Call);
// 复制到目标 2：源 0/1 的翻页也要写 CLUSTER0（函数体在后文"源 2（DP）的翻页"一节）。
static BOOLEAN RkgDispFlipDpCopy(PRKG_DISP Disp, ULONG Source, ULONG64 Pa, const RKG_DISP_DESK_BUF *Buf,
                                 uint32_t Width, uint32_t Height);
// 目标 2 表面记录的地址被这一笔翻页的缓冲用上时，按这一笔的描述重写记录（函数体在同一节）。
static VOID RkgDispDpSurfRefresh(_In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf);
// 第一个口待写描述的 2 秒守护，挂在本文件的垂直同步上报里（定义在后文）。
static VOID RkgDispFlipPort0Watch(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
static VOID RkgDispFlipDeskWatch(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// ---- 上板开关 FlipRejectOnce 的测试钩子 -------------------------------------------------------------------------------
// 翻页本体在入口、每帧写点与慢路径写点各问一次"这一处按注入处理吗"，判定与只命中一次都在这里：命中判定是纯函数
// RkgDispCalcFlipInject / RkgDispCalcFlipInjectSlow（值 1 在入口按段号拒绝、2 在每帧写点之前按写点拒绝、3 在慢路径
// 写点写入并读回之后按超时），命中时用比较交换把"已命中一次"位并进同一个字，保证每次设定之后只命中一笔。开关不设时
// 只读一次字。设定侧（写入 Escape 0xE0F 与每 1 s 的注册表重读）整字换值，"并上已命中位"的比较交换因此同时核对值没被
// 换过：先写的一方作废、后写的一方生效，不会丢掉新设的值、也不会命中两次。
// 慢路径要回写旧地址的写法（只写地址、第二个口）先核写点之前的扫描地址能否回写，不能时这一笔不注入并写一行原因；
// 第一个口的整张表超时关窗口，不需要旧地址（Table 为 TRUE）。任意 IRQL，不拿锁。
BOOLEAN
RkgDispFlipInjectHit (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _In_ uint32_t Path, _In_ uint32_t Shadow,
                      _In_ uint32_t Issued, _In_ BOOLEAN Table, _In_ uint32_t CurLayout)
{
  uint32_t Want = (Path == RKG_DISP_FLIP_PATH_ENTRY)      ? RKG_DISP_FLIP_INJECT_ENTRY
                  : (Path == RKG_DISP_FLIP_PATH_PERFRAME) ? RKG_DISP_FLIP_INJECT_PERFRAME
                                                          : RKG_DISP_FLIP_INJECT_SLOW;
  uint32_t Packed;
  uint32_t Switch;
  uint32_t Done;
  uint32_t Hit;

  Packed = (uint32_t)InterlockedCompareExchange(&Disp->FlipRejectOnce, 0, 0);
  Switch = RKG_DISP_FLIP_REJECT_VALUE(Packed);
  if (Switch == 0u) {
    return FALSE;
  }
  Done = RKG_DISP_FLIP_REJECT_ISDONE(Packed);
  if (Path == RKG_DISP_FLIP_PATH_SLOW) {
    ULONG64  OldPa = 0;
    uint32_t OldUsable = 1u;

    if (RkgDispCalcFlipInject(Switch, Path, 0u, 0u, Done) != RKG_DISP_FLIP_INJECT_SLOW) {
      return FALSE;
    }
    if (!Table) {
      OldPa = RkgDispReadBase(Disp, Port);
      OldUsable = (RkgDispCalcBaseWriteTableLayout((uint32_t)Port, Disp->DeskWin[Port], CurLayout, OldPa, NULL, 0) != 0)
                      ? 1u
                      : 0u;
    }
    Hit = RkgDispCalcFlipInjectSlow(Switch, OldUsable, Done);
    if (OldUsable == 0u) {
      GpuLog('I', RKG_DISP_LOG_FLIP " source %lu mode switch on port %lu not injected (FlipRejectOnce 3): the scan "
             "address before the write 0x%016llx is not a usable rollback target (window %lu, layout %lu); the next "
             "slow-path flip is tried", Source, Port, (ULONGLONG)OldPa, (ULONG)Disp->DeskWin[Port], (ULONG)CurLayout);
    }
  } else {
    Hit = RkgDispCalcFlipInject(Switch, Path, Shadow, Issued, Done);
  }
  return (BOOLEAN)(Hit == Want &&
                   InterlockedCompareExchange(&Disp->FlipRejectOnce, (LONG)(Packed | RKG_DISP_FLIP_REJECT_DONE),
                                              (LONG)Packed) == (LONG)Packed);
}

// 立体翻页标志的内部位：bit0 立体、bit1 临时单目、bit2 优先右视图。两个入口的字段名相同，值只在本文件用。
#define RKG_DISP_S3D_FLIP_STEREO      0x1u
#define RKG_DISP_S3D_FLIP_TEMP_MONO   0x2u
#define RKG_DISP_S3D_FLIP_PREFER_R    0x4u

// 把一个入口的翻页标志收成本文件的三位。
static uint32_t
RkgDispFlipS3dFlags (uint32_t FlipStereo, uint32_t FlipStereoTemporaryMono, uint32_t FlipStereoPreferRight)
{
  uint32_t R = 0u;

  if (FlipStereo != 0u) {
    R |= RKG_DISP_S3D_FLIP_STEREO;
  }
  if (FlipStereoTemporaryMono != 0u) {
    R |= RKG_DISP_S3D_FLIP_TEMP_MONO;
  }
  if (FlipStereoPreferRight != 0u) {
    R |= RKG_DISP_S3D_FLIP_PREFER_R;
  }
  return R;
}

// 本口帧封装的右视图起始行。生效模式记录仍是二维时序，VTotal 正是右视图起点；没有生效记录时返回 0，
// 右视图写表预核失败，这次翻页不写寄存器。
static uint32_t
RkgDispFlipStereoRightLine (PRKG_DISP Disp, ULONG Port)
{
  const RKG_DISP_EDID_MODE *M;
  ULONG                   Valid;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return 0u;
  }
  M = (Port == RKG_DISP_PORT0) ? &Disp->Port0Applied : &Disp->Port1Applied;
  Valid = (Port == RKG_DISP_PORT0) ? Disp->Port0AppliedValid : Disp->Port1AppliedValid;
  return (Valid != 0) ? M->VTotal : 0u;
}

// RkgDispFlipApply 跨阶段传递的上下文。原来同一个函数里的局部变量按原样收在这里，由下面几个只在本文件用的
// 内部子函数按阶段读写；没有文件级状态。
typedef struct _RKG_FLIP_APPLY_CTX {
  PGPU_DEVICE                         Dev;
  const DXGKARG_SETVIDPNSOURCEADDRESS *Set;
  ULONG64                             PresentId;
  const RKG_DISP_MPO_FLIP            *Flip;
  RKG_DISP_MPO_CALL                  *Call;
  uint32_t                            S3dFlags;
  PRKG_DISP                           Disp;
  PRKG_DISP_SOURCE                    Src;
  RKG_DISP_MODE                       Mode;
  RKG_DISP_MODE_DESC                  Desc;
  RKG_DISP_FLIP_ALLOC                 Alloc;
  RKG_DISP_DFLIP_MODE                 DfMode;
  uint32_t                            DfWindow;
  RKG_S3D_WIN_IN                      S3dIn;
  RKG_S3D_WIN_OUT                     S3dOut;
  uint32_t                            S3dAllocStereo;
  uint32_t                            S3dVerdict;
  ULONG64                             S3dBasePa;
  ULONG64                             S3dRightPa;
  RKG_DISP_WIN_WRITE                  StereoW[RKG_DISP_PORT_COUNT][RKG_DISP_MPO_WIN_MAX_WRITES];
  uint32_t                            StereoN[RKG_DISP_PORT_COUNT];
  uint32_t                            StereoNeed[RKG_DISP_PORT_COUNT];
  ULONG                               Source;
  ULONG                               Segment;
  ULONG                               Mask;
  ULONG                               WriteMask;
  ULONG                               PortOff;
  ULONG                               ResetHold;
  ULONG                               SrcMask;
  ULONG64                             Addr;
  ULONG64                             Pa;
  ULONG64                             Span;
  ULONG64                             BufLen;
  uint32_t                            BufPitch;
  ULONG                               MmuReady;
  RKG_DISP_AP_CHK                     Ap;
  RKG_VOPMMU_PLAN                     ApPlan;
  LONG                                WantSeq[RKG_DISP_PORT_COUNT];
  ULONG                               Held;
  uint32_t                            HeldWhy;
  ULONG                               Issued;
  BOOLEAN                             Shadow;
  BOOLEAN                             DpWrote;
  uint32_t                            Form;
  uint32_t                            Class;
  uint32_t                            DfReason;
  uint32_t                            NoRecordCause;
  LONG                                CommitSeq;
  BOOLEAN                             NoRecord;
  BOOLEAN                             Downgrade;
  BOOLEAN                             DpCopy;
  ULONG                               How[RKG_DISP_PORT_COUNT];
  RKG_DISP_DESK_BUF                   DeskBuf[RKG_DISP_PORT_COUNT];
  uint32_t                            L0How[RKG_DISP_PORT_COUNT];
  RKG_DISP_MPO_LAYER0_GEOM            L0Geom[RKG_DISP_PORT_COUNT];
  RKG_DISP_DESK_BUF                   CopyBuf;
  uint32_t                            CurLayout[RKG_DISP_PORT_COUNT];
  uint32_t                            NewLayout;
  RKG_DISP_DESKEN_PLAN                EnPlan[RKG_DISP_PORT_COUNT];
  uint32_t                            TdrWas[RKG_DISP_PORT_COUNT];
  uint32_t                            EnWrote;
  NTSTATUS                            Status;
} RKG_FLIP_APPLY_CTX;

// 入口与拓扑/状态前置校验：写点之前的检查全部在这一段，命中拒绝或提前收尾时返回 TRUE 并把返回码放在 Ctx->Status。
static BOOLEAN
RkgDispFlipApplyPrecheck (RKG_FLIP_APPLY_CTX *Ctx)
{
  LONG  Seq;
  ULONG Port;
  ULONG Ready;
  ULONG WantMask;

  if (Ctx->Dev == NULL || Ctx->Set == NULL) {
    Ctx->Status = STATUS_INVALID_PARAMETER;
    return TRUE;
  }
  RkgDiagCountDdi(Ctx->Dev, RKG_DDI_SETVIDPNSOURCEADDRESS);
  Ctx->Disp = Ctx->Dev->Disp;
  if (Ctx->Disp == NULL || Ctx->Disp->GpuDisplay == 0) {
    // 挂表仅在 GpuDisplay = 1 时发生；运行中把开关置为 0 时返回 STATUS_NOT_IMPLEMENTED，不访问记录与计数。
    Ctx->Status = STATUS_NOT_IMPLEMENTED;
    return TRUE;
  }
  Ctx->MmuReady = RkgVopMmuReady();
  RtlZeroMemory(&Ctx->Ap, sizeof(Ctx->Ap));
  RtlZeroMemory(&Ctx->ApPlan, sizeof(Ctx->ApPlan));
  RtlZeroMemory(Ctx->EnPlan, sizeof(Ctx->EnPlan));
  Ctx->Source = Ctx->Set->VidPnSourceId;
  Ctx->Segment = Ctx->Set->PrimarySegment;
  Ctx->Addr = (ULONG64)Ctx->Set->PrimaryAddress.QuadPart;
  if (Ctx->Source >= RkgDispSourceCount(Ctx->Disp)) {
    Ctx->Status = RkgDispFlipReject(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "source out of range");
    return TRUE;
  }
  // 源号与端口号不一定相同。每个目标 t 的扫描寄存器写在本口的 VPt / ESMART 上，Mask 是本源提供画面的目标。
  // 复制时一个源接两个目标，两个口各写自己的扫描地址。
  Ctx->Src = &Ctx->Disp->Src[Ctx->Source];
  // 上板开关 FlipRejectOnce 的入口注入（RkgDispFlipInjectHit）：命中时按"段号不是 2"走完整的拒绝路径。
  if (RkgDispFlipInjectHit(Ctx->Disp, Ctx->Source, 0u, RKG_DISP_FLIP_PATH_ENTRY, 0u, 0u, FALSE, 0u)) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

    B.Forced = 1u;
    Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                   "primary segment is not the scanout segment (2) (FlipRejectOnce)", B, Ctx->Call);
    return TRUE;
  }
  Ctx->SrcMask = Ctx->Src->TargetMask;
  // 源 2（DP）只接目标 2：地址写 CLUSTER0、提交写 VP0 的 CFG_DONE，走另一支（按口号定长的表里都没有它）。
  if (Ctx->Source == RKG_DISP_TGT_DP) {
    Ctx->Status = RkgDispFlipDp(Ctx->Dev, Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, Ctx->PresentId, Ctx->Set, Ctx->Call);
    return TRUE;
  }
  // 复位进行中（Disp->ResetHold = 1）按"口关着"同一规则：本笔只记地址、不写寄存器（两个口都在被复位，写 MST 会与
  // 关窗竞争，IOMMU 也可能已经停用）。下面关断判定、目标 2 的复制与 MmuReady 判据都看这一位。
  Ctx->ResetHold = (InterlockedCompareExchange(&Ctx->Disp->ResetHold, 0, 0) != 0) ? 1u : 0u;
  // 复制到目标 2：源 0/1 的目标位图含 bit2 时，这一笔在写两个 HDMI 口之外还要写 CLUSTER0 的窗口与混合级。
  // 目标 2 由本源提供像素且已点亮才写（Ready 的口径与中断里的确认相同）；复制时目标 2 未点亮不拒绝这次翻页，仅写两个 HDMI 口；
  // 源 0/1 单独驱动目标 2（Mask 为 0 且位图含 bit2）而目标 2 未点亮时，与源 2 同样经过未就绪拒绝分支将本次编号记为已扫描，
  // 避免队列等待超时。
  Ctx->DpCopy = (BOOLEAN)((Ctx->Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0 && Ctx->Disp->Tgt[RKG_DISP_TGT_DP].Feed == Ctx->Source &&
                     Ctx->Disp->DpAppliedValid != 0 && Ctx->ResetHold == 0u);
  // 就绪位图取全 1：这一步只要位图本身，就绪的筛选在下面做。
  Ctx->Mask = RkgDispCalcFlipWriteTargets(Ctx->SrcMask,
                                     RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));
  if (Ctx->Mask == 0 && Ctx->DpCopy == FALSE && (Ctx->Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0 &&
      (Ctx->SrcMask & RKG_DISP_TGT_BIT_DP) != 0 && Ctx->Disp->Tgt[RKG_DISP_TGT_DP].Feed == Ctx->Source) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);
    NTSTATUS                St;

    B.PortReady = 0u;
    St = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "target 2 is not lit yet", B, Ctx->Call);
    // 地址已记成本源的扫描记录：目标 2 的复位关窗标记按"只记地址"处置（复位进行中不改）。
    RkgDispFlipDpTdrDesk(Ctx->Disp, Ctx->Source, FALSE, 0u);
    Ctx->Status = St;
    return TRUE;
  }
  if (Ctx->Mask == 0 && Ctx->DpCopy == FALSE) {
    // 源不在拓扑里：两个口都不换地址。第一个口因此停在最后一帧（时序与开关都不能动）。
    // 日志写出用来判断的两样：源记录的位图与它来自哪次提交，开发板上能分清是没路径还是位图还没记上。
    Seq = InterlockedIncrement(&RkgDispFlipSeq);
    GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
           RKG_DISP_LOG_FLIP " source %lu flip ignored: no target to write (targets 0x%lx; source target mask 0x%lx "
           "recorded by commit #%ld)", Ctx->Source, Ctx->Mask, Ctx->SrcMask, InterlockedCompareExchange(&Ctx->Src->CommitSeq, 0, 0));
    // 一个目标都不写：平面表里的叠加层同样要记成已扫（同"一个口都没写"那一支），否则叠加层的编号进了 500 ms
    // 守护的 MpoAccId 却永远没有垂直同步上报它。
    RkgDispFlipEarlyNote(Ctx->Disp, Ctx->Source, Ctx->Call, Ctx->Flip);
    Ctx->Status = STATUS_SUCCESS;
    return TRUE;
  }
  // 口要先就绪：第一个口在接管时读回了可用的固件扫描地址；第二个口要先点亮（时序与接口位已写）。
  // 第二个口没点亮时写 MST 是给一个还没有时序的口换地址。
  // 显示器关闭时已停的口不写硬件、也不拒绝这次翻页（拒绝会让系统每帧重发、等到超时恢复）。哪些口关着由
  // 事件表 RkgDispCalcPowerEvent 定（单测逐格核对），它们从写入位图里去掉，地址只记进源的 PendingPa。
  Ctx->PortOff = 0;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Ctx->Mask & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    if (RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, Port, Ctx->Disp->PortPowerOff[RKG_DISP_PORT0] | Ctx->ResetHold,
                              Ctx->Disp->PortPowerOff[RKG_DISP_PORT1] | Ctx->ResetHold) == RKG_DISP_PWR_ACT_RECORD) {
      Ctx->PortOff |= RKG_DISP_PORT_BIT(Port);
    }
  }
  // 两个 HDMI 口的扫描就绪位图统一由 RkgDispReadyMask 给出（此处仅取 bit0 与 bit1，目标 2 的 CLUSTER0 复制由 DpCopy 单独处理）。
  Ready = RkgDispReadyMask(Ctx->Disp) & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));
  // 要写的口 = 位图去掉关停的口，再只留就绪的口。位图里有口而一个都不就绪时才拒绝；至少一个
  // 就绪时只写就绪的口，不拒绝——拔线到系统重新提交之间、点亮失败期间，另一个口仍然翻页，没就绪的目标由关着的
  // 目标代报（dispout_irq.c 的 DPC）。拒绝走判断表（RkgDispFlipRefuseBranch 的 PortReady 支）：返回成功、这笔仍然
  // 记账报完成；原因串不变，端口 0 先看。
  WantMask = Ctx->Mask & ~Ctx->PortOff;
  Ctx->WriteMask = RkgDispCalcFlipWriteTargets(Ctx->SrcMask, Ready) & ~Ctx->PortOff;
  if (WantMask != 0 && Ctx->WriteMask == 0 && Ctx->DpCopy == FALSE) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

    B.PortReady = 0u;
    if ((WantMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0) {
      if (RkgDispCalcScanAddrUsable(Ctx->Disp->FwScanPa) == 0) {
        Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "port 0 was not taken over", B, Ctx->Call);
        return TRUE;
      }
      if (InterlockedCompareExchange(&Ctx->Disp->Port0LeftOff, 0, 0) != 0) {
        Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "port 0 output is off (Port0LeftOff 1)", B, Ctx->Call);
        return TRUE;
      }
      if (InterlockedCompareExchange(&Ctx->Disp->Port0VpStandby, 0, 0) != 0) {
        Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "port 0 vp2 is in standby", B, Ctx->Call);
        return TRUE;
      }
    }
    Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "port 1 is not lit yet", B, Ctx->Call);
    return TRUE;
  }
  if (Ctx->Segment != RkgDispCalcFlipSeg(Ctx->MmuReady)) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

    B.SegmentIsScanout = 0u;
    Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                   (Ctx->MmuReady != 0u) ? "primary segment is not the aperture segment (1)"
                                                    : "primary segment is not the scanout segment (2)",
                                   B, Ctx->Call);
    return TRUE;
  }
  if (Ctx->MmuReady == 0u && Ctx->ResetHold == 0u) {
    // 退役连续块之后光圈是唯一可扫描段；vop_mmu 未就绪时光圈不可用，这次翻页拒绝并写原因（对象、字段、取值）。
    // 复位进行中不拒绝：光圈是复位自己停下来的，这一笔按"口关着"只记地址（下面"一个口都不写"的分支），免得复位期间
    // 每帧重发、等满超时。
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

    B.SegPresent = 0u;
    Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                   "vop_mmu not ready: aperture segment unavailable, this surface cannot be scanned",
                                   B, Ctx->Call);
    return TRUE;
  }

  return FALSE;
}

// 模式、段地址与分配核对，以及立体窗口判定。返回 TRUE 表示这一笔已拒绝并记成已扫，返回码在 Ctx->Status。
static BOOLEAN
RkgDispFlipApplyMode (RKG_FLIP_APPLY_CTX *Ctx)
{
  uint32_t              Rej;
  ULONG                 Port;
  NTSTATUS              QueryStatus;
  static volatile LONG  S3dVerdictSeen = 0;

  Ctx->CommitSeq = InterlockedCompareExchange(&Ctx->Src->CommitSeq, 0, 0);
  // 提交模式可能正被 PASSIVE 侧的 CommitVidPn 改：先整份拷到本地再核，半更新的值只会被核对拒绝。
  Ctx->Mode = Ctx->Src->Mode;
  Ctx->Span = RkgDispCalcFlipSpan(Ctx->Mode.Width, Ctx->Mode.Height, Ctx->Mode.Pitch);
  if (Ctx->Span == 0) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

    B.Span = 0u;
    Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, RkgDispFlipWhy(RKG_DISP_FLIP_REJ_MODE), B, Ctx->Call);
    return TRUE;
  }
  // 直接翻转把交换链的缓冲直接交给 VOP2 扫，没有 blit 改格式与行距。提交模式不是 32 位 RGB 或整面
  // 尺寸不可用时，这份分配与提交模式不兼容：不写硬件，走拒绝路径（记成已扫、返回 STATUS_SUCCESS）。分配本身的
  // 格式与行距在 SetVidPnSourceAddress 里看不到（DDI 只给段号与段内地址），所以核提交模式。
  Ctx->Desc.Width = Ctx->Mode.Width;
  Ctx->Desc.Height = Ctx->Mode.Height;
  Ctx->Desc.Pitch = Ctx->Mode.Pitch;
  Ctx->Desc.Format = Ctx->Mode.Format;
  if (RkgDispCalcDirectFlipMode(&Ctx->Desc) == 0) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);
    NTSTATUS                St;

    B.ModeOk = 0u;
    St = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, RkgDispFlipWhy(RKG_DISP_FLIP_REJ_FORMAT), B, Ctx->Call);

    if (RkgDispFlipRejectSeq <= RKG_DISP_FLIP_LOG_FIRST) {
      // 拒绝原因里的三项数值单独记一行：只在提交模式不配直接翻转时出现，限频跟拒绝日志同一个门槛。
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu mode %lux%lu pitch %lu fmt %lu cannot be scanned directly",
             Ctx->Source, Ctx->Mode.Width, Ctx->Mode.Height, Ctx->Mode.Pitch, Ctx->Mode.Format);
    }
    Ctx->Status = St;
    return TRUE;
  }
  // 就绪之后段地址是光圈的 IOVA，按光圈核对：段号是 1，地址与整面都要在光圈内，
  // 小于光圈基址的数值按段内偏移口径（2）拒绝。规划在建表时定下、之后只读，DIRQL 可以取一份。
  if (Ctx->MmuReady != 0u) {
    if (RkgVopMmuTablePlan(&Ctx->ApPlan) == 0 || Ctx->ApPlan.ApertureBase == 0u) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

      RkgDispFlipApNote(Ctx->Source, 4u, Ctx->Addr, Ctx->Span, 0, 0);
      B.ConvertOk = 0u;
      Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                     "vop_mmu is ready but its page table is not built", B, Ctx->Call);
      return TRUE;
    }
    Ctx->Ap.Segment = Ctx->Segment;
    Ctx->Ap.Base = Ctx->ApPlan.ApertureBase;
    Ctx->Ap.Size = Ctx->ApPlan.ApertureSize;
    Ctx->Ap.Addr = Ctx->Addr;
    Ctx->Ap.Len = Ctx->Span;
    Rej = RkgDispCalcApCheck(&Ctx->Ap, &Ctx->Form);
    if (Rej != RKG_DISP_AP_OK) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

      RkgDispFlipApNote(Ctx->Source, Rej, Ctx->Addr, Ctx->Span, Ctx->ApPlan.ApertureBase, Ctx->ApPlan.ApertureSize);
      B.ConvertOk = 0u;
      Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                     (Rej == RKG_DISP_AP_FORM)
                                         ? "segment address is the segment-offset form (2): below the aperture base"
                                         : "surface is outside the aperture segment",
                                     B, Ctx->Call);
      return TRUE;
    }
    // 首页与末页的表项：撤下之后它们指向 VidMm 的哑页，这时写扫描地址会扫到哑页内容。
    Rej = RkgVopMmuScanCheck(Ctx->Addr, Ctx->Span);
    if (Rej != RKG_VOPMMU_SCAN_OK) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, 0, Ctx->PresentId);

      B.ConvertOk = 0u;
      Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                     RkgDispFlipScanWhy(Ctx->Source, Rej, Ctx->Addr, Ctx->Span, Ctx->ApPlan.ApertureBase,
                                                        Ctx->ApPlan.ApertureSize),
                                     B, Ctx->Call);
      return TRUE;
    }
    Ctx->Pa = Ctx->Addr;                                  // 段地址就是 IOVA：MST、上报与诊断都用它
  }
  // 按 hAllocation 的分配记录分类，并与提交模式核对。句柄为空、不是本驱动记录、已销毁或记录没填时不判
  // 不兼容：读不到记录不能冻结桌面，照原路径写硬件，分类记"其它"，每种原因只写第一行。
  QueryStatus = RkgAllocQueryFlip(Ctx->Set->hAllocation, Ctx->Dev, &Ctx->Alloc);
  if (!NT_SUCCESS(QueryStatus)) {
    Ctx->NoRecord = TRUE;
    Ctx->NoRecordCause = (QueryStatus == STATUS_DELETE_PENDING) ? RKG_DISP_FLIP_NOREC_GONE
                    : (Ctx->Set->hAllocation == NULL) ? RKG_DISP_FLIP_NOREC_EMPTY
                                                                   : RKG_DISP_FLIP_NOREC_FOREIGN;
    Ctx->Class = RKG_DISP_FLIP_CLASS_OTHER;
  } else {
    Ctx->Class = RkgDispCalcFlipClass(Ctx->Alloc.StdType, Ctx->Alloc.PrivFlags, Ctx->Alloc.Surf);
    if (Ctx->Alloc.Width == 0 || Ctx->Alloc.Height == 0 || Ctx->Alloc.Pitch == 0 || Ctx->Alloc.Format == 0) {
      Ctx->NoRecord = TRUE;
      Ctx->NoRecordCause = RKG_DISP_FLIP_NOREC_UNFILLED;
      Ctx->Class = RKG_DISP_FLIP_CLASS_OTHER;
    }
  }
  switch (Ctx->Class) {
    case RKG_DISP_FLIP_CLASS_MAIN:
      InterlockedIncrement(&Ctx->Disp->FlipMain);
      break;
    case RKG_DISP_FLIP_CLASS_DISPLAYABLE:
      InterlockedIncrement(&Ctx->Disp->FlipDisplayable);
      break;
    default:
      InterlockedIncrement(&Ctx->Disp->FlipOther);
      break;
  }
  if (Ctx->Set->Flags.IndependentFlipExclusive != 0) {
    InterlockedIncrement(&Ctx->Disp->FlipIfex);
  }
  if (Ctx->NoRecord) {
    LONG Prev;

    InterlockedIncrement(&Ctx->Disp->FlipNoRecord);
    Prev = InterlockedOr(&Ctx->Disp->FlipNoRecordSeen, (LONG)(1u << Ctx->NoRecordCause));
    if ((Prev & (LONG)(1u << Ctx->NoRecordCause)) == 0) {
      // 第一次每种原因写一行：哪个源、句柄、读不到的原因、分类。之后只计数（FlipNoRecord）。
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu allocation record not usable (%s): handle %p, class %s; not checked, "
             "the flip continues on the normal path", Ctx->Source, RkgDispFlipNoRecordWhy(Ctx->NoRecordCause),
             Ctx->Set->hAllocation, RkgDispCalcFlipClassName(Ctx->Class));
    }
  } else {
    Ctx->DfMode.Width = Ctx->Mode.Width;
    Ctx->DfMode.Height = Ctx->Mode.Height;
    Ctx->DfMode.Pitch = Ctx->Mode.Pitch;
    Ctx->DfMode.Format = Ctx->Mode.Format;
    Ctx->DfMode.Rotation = Ctx->Mode.Rotation;
    // 10 位 AFBC 只在 Cluster 桌面窗口上扫：本帧要写的口全是 Cluster 时才把窗口交给核对；有一个不是就按
    // 非 Cluster 处理，让核对降级并写原因。没有要写的 HDMI 口时，只写 CLUSTER0 的复制到目标 2 也算 Cluster。
    // 窗口编号 0 是 CLUSTER0（有 AFBC 解码器），所以"不是 Cluster 或未知"用 RKG_DISP_FLIP_DF_WIN_NONE 表示。
    Ctx->DfWindow = RKG_DISP_FLIP_DF_WIN_NONE;
    for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
      if ((Ctx->WriteMask & RKG_DISP_PORT_BIT(Port)) == 0) {
        continue;
      }
      if (Ctx->Disp->DeskWin[Port] != RKG_DISP_WIN_CLUSTER1 && Ctx->Disp->DeskWin[Port] != RKG_DISP_WIN_CLUSTER2) {
        Ctx->DfWindow = RKG_DISP_FLIP_DF_WIN_NONE;
        break;
      }
      Ctx->DfWindow = (uint32_t)Ctx->Disp->DeskWin[Port];
    }
    if (Ctx->DfWindow == RKG_DISP_FLIP_DF_WIN_NONE && Ctx->WriteMask == 0u && Ctx->DpCopy != FALSE) {
      Ctx->DfWindow = RKG_DISP_WIN_CLUSTER0;
    }
    Ctx->DfReason = RkgDispCalcDirectFlipAlloc(&Ctx->DfMode, &Ctx->Alloc, Ctx->Class, Ctx->DfWindow);
    Ctx->Downgrade = (BOOLEAN)(Ctx->DfReason != RKG_DISP_DFLIP_R_OK);
  }
  // 立体分配与翻页标志先算一次：单目源扫立体分配时主窗口可改扫右视图；立体源的两个视图由桌面窗口与
  // 借来的叠加窗口同扫。RightLine 只是右窗坐标，结论码不随它变。
  RtlZeroMemory(&Ctx->S3dIn, sizeof(Ctx->S3dIn));
  RtlZeroMemory(&Ctx->S3dOut, sizeof(Ctx->S3dOut));
  Ctx->S3dAllocStereo = (Ctx->NoRecord == 0u && Ctx->Alloc.Stereo != 0u) ? 1u : 0u;
  Ctx->S3dIn.Width = Ctx->Mode.Width;
  Ctx->S3dIn.Height = Ctx->Mode.Height;
  Ctx->S3dIn.RightLine = RkgDispFlipStereoRightLine(Ctx->Disp, (Ctx->WriteMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u ?
                                                 RKG_DISP_PORT0 : RKG_DISP_PORT1);
  Ctx->S3dIn.SourceStereo = (Ctx->Src->Stereo != 0) ? 1u : 0u;
  Ctx->S3dIn.AllocationStereo = Ctx->S3dAllocStereo;
  Ctx->S3dIn.FlipStereo = (Ctx->S3dFlags & RKG_DISP_S3D_FLIP_STEREO) != 0u ? 1u : 0u;
  Ctx->S3dIn.FlipStereoTemporaryMono = (Ctx->S3dFlags & RKG_DISP_S3D_FLIP_TEMP_MONO) != 0u ? 1u : 0u;
  Ctx->S3dIn.FlipStereoPreferRight = (Ctx->S3dFlags & RKG_DISP_S3D_FLIP_PREFER_R) != 0u ? 1u : 0u;
  RkgS3dWindows(&Ctx->S3dIn, &Ctx->S3dOut);
  Ctx->S3dVerdict = Ctx->S3dOut.Verdict;
  if (Ctx->S3dVerdict < 5u) {
    ULONG Bit = 1u << Ctx->S3dVerdict;
    if ((InterlockedOr(&S3dVerdictSeen, (LONG)Bit) & (LONG)Bit) == 0) {
      static const char *const Names[5] = { "both views", "mono on stereo", "prefer right", "left",
                                            "temporary mono unexpected" };
      GpuLog((Ctx->S3dVerdict == RKG_S3D_WIN_TEMPMONO_UNEXPECTED) ? 'W' : 'I',
             RKG_DISP_LOG_FLIP " source %lu stereo: %s (first verdict %u, alloc stereo %u, right offset 0x%llx, flags 0x%x)",
             Ctx->Source, Names[Ctx->S3dVerdict], Ctx->S3dVerdict, Ctx->S3dAllocStereo,
             (unsigned long long)Ctx->Alloc.RightOffset, Ctx->S3dFlags);
    }
  }
  Ctx->S3dBasePa = Ctx->Pa;
  if (Ctx->S3dVerdict == RKG_S3D_WIN_PREFER_RIGHT && Ctx->S3dAllocStereo != 0u) {
    Ctx->Pa += Ctx->Alloc.RightOffset;
  }
  // 右窗扫什么由这一次翻页的结论决定：BOTH 扫右视图，MONO_ON_STEREO 与 TEMPMONO 扫左视图。即使本笔因口关着
  // 不写硬件，也把这份几何记进主表面记录，唤醒重写时按同一份恢复，不重新猜翻页标志。
  if (Ctx->Src->Stereo != 0) {
    Ctx->S3dRightPa = Ctx->S3dBasePa + ((Ctx->S3dVerdict == RKG_S3D_WIN_BOTH && Ctx->S3dAllocStereo != 0u) ? Ctx->Alloc.RightOffset : 0u);
  }
  // 只有真的扫右视图时才核右视图：BOTH（立体源两窗各扫各的）与 PREFER_RIGHT（单目源只扫右视图）。
  // MONO_ON_STEREO / TEMPMONO 两个窗口都扫左视图，不能因为右视图越界误拒；光圈路径另核右视图首页与末页。
  if (Ctx->S3dAllocStereo != 0u &&
      (Ctx->S3dVerdict == RKG_S3D_WIN_BOTH || Ctx->S3dVerdict == RKG_S3D_WIN_PREFER_RIGHT)) {
    ULONG64 RightScanPa = Ctx->S3dBasePa + Ctx->Alloc.RightOffset;
    ULONG64 ViewLen = (ULONG64)((Ctx->NoRecord != 0u) ? Ctx->Mode.Pitch : Ctx->Alloc.Pitch) * Ctx->Mode.Height;

    if (RightScanPa >= RKG_DISP_PA_MAX || ViewLen == 0u || RightScanPa + ViewLen - 1u >= RKG_DISP_PA_MAX ||
        (Ctx->MmuReady != 0u && RkgVopMmuScanCheck(RightScanPa, ViewLen) != RKG_VOPMMU_SCAN_OK)) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, Ctx->Pa, Ctx->PresentId);

      B.WriteOk = 0u;
      B.Wrote = RKG_DISP_FLIP_WROTE_NONE;
      Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "stereo right-view scan pages are not ready", B, Ctx->Call);
      return TRUE;
    }
  }

  return FALSE;
}

// 翻页诊断、分配长度与桌面/复制缓冲描述、选窗与立体右窗预排。返回 TRUE 表示已提前收尾，返回码在 Ctx->Status。
static BOOLEAN
RkgDispFlipApplyPlan (RKG_FLIP_APPLY_CTX *Ctx)
{
  ULONG    TraceWin;
  ULONG64  ScanLen;
  NTSTATUS QueryStatus;
  ULONG    Port;

  // 翻页诊断记一条（开关 Parameters\FlipTrace；任意 IRQL，只写自己的槽，日志由停设备转储）。
  // 分类、降级、记录读不到与 ifex 都已定；地址用换算后的 PA（这里还没写硬件，与后面各路径无关）。
  // 分配快照查询失败时已被 RkgAllocQueryFlip 清零（字段全 0），UNFILLED 时还带着私有标志，都照传。
  // 这一条是层 0；窗口记本帧要写的第一个口的桌面窗口（没有要写的口时 0）。
  TraceWin = 0u;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Ctx->WriteMask & RKG_DISP_PORT_BIT(Port)) != 0) {
      TraceWin = Ctx->Disp->DeskWin[Port];
      break;
    }
  }
  RkgDispFlipTraceRecord(Ctx->Disp, Ctx->Source, 0u, TraceWin, Ctx->Class, &Ctx->Alloc, Ctx->Set->hAllocation, Ctx->Pa,
                         Ctx->Set->ContextCount,
                         (Ctx->Set->Flags.IndependentFlipExclusive != 0) ? 1u : 0u,
                         (Ctx->Downgrade != FALSE) ? 1u : 0u, (Ctx->NoRecord != FALSE) ? 1u : 0u, 0u);
  // 这块缓冲的真实行距与长度取分配记录（分配可能与提交模式不同）；读不到记录时按提交模式。两个口的整张线性表都按它写
  // VIR。AFBC 的整面长度取分配的总长（头长向 128 对齐后的数据区偏移加数据区长），不按行距 × 高；AFBC 表的行距由写表
  // 按 Wb × 64 定。
  Ctx->BufPitch = Ctx->NoRecord ? (uint32_t)Ctx->Mode.Pitch : Ctx->Alloc.Pitch;
  Ctx->NewLayout = Ctx->NoRecord ? RKG_DISP_LAYOUT_LINEAR : (uint32_t)Ctx->Alloc.Layout;
  Ctx->BufLen = (Ctx->NewLayout == RKG_DISP_LAYOUT_AFBC)
               ? RkgDispCalcAfbcTotal(Ctx->Alloc.Width, Ctx->Alloc.Height)
               : (Ctx->NoRecord ? (ULONG64)Ctx->Mode.Pitch * Ctx->Mode.Height : (ULONG64)Ctx->Alloc.Pitch * Ctx->Alloc.Height);
  ScanLen = RkgDispCalcFlipSpanLayout((Ctx->NoRecord != FALSE) ? (uint32_t)Ctx->Mode.Width : Ctx->Alloc.Width,
                                      (Ctx->NoRecord != FALSE) ? (uint32_t)Ctx->Mode.Height : Ctx->Alloc.Height, Ctx->BufPitch,
                                      Ctx->NewLayout);
  // 入口的光圈核对只能按提交模式估长度；读到分配记录之后按真实 BufW/BufH/Pitch/Layout 重核尾页。模式切换不会
  // 因分配与模式不兼容而降级，AFBC 与大分配的这一道不能省。每帧翻页已判降级时任何口都不会写，仍走降级收尾，
  // 不做这道光圈核对。
  if (Ctx->MmuReady != 0u && (Ctx->Downgrade == FALSE || Ctx->Set->ContextCount == 0)) {
    BOOLEAN ScanOk = FALSE;

    QueryStatus = RkgDispFlipAllocScanCheck(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, Ctx->PresentId, &Ctx->ApPlan, Ctx->Span, ScanLen, &Ctx->Form,
                                            Ctx->Call, &ScanOk);
    if (!ScanOk) {
      Ctx->Status = QueryStatus;
      return TRUE;
    }
  }
  // 先按"线性、本帧格式与行距"填好：窗口不归本驱动描述的口据此只写地址（线性）；写整张表的口由下面的选写法覆盖
  // 布局与窗口源宽高。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    Ctx->DeskBuf[Port].Layout = RKG_DISP_LAYOUT_LINEAR;
    Ctx->DeskBuf[Port].Format = Ctx->NoRecord ? (uint32_t)Ctx->Mode.Format : (uint32_t)Ctx->Alloc.Format;
    Ctx->DeskBuf[Port].Width = Ctx->NoRecord ? (uint32_t)Ctx->Mode.Width : (uint32_t)Ctx->Alloc.Width;
    Ctx->DeskBuf[Port].Height = Ctx->NoRecord ? (uint32_t)Ctx->Mode.Height : (uint32_t)Ctx->Alloc.Height;
    Ctx->DeskBuf[Port].BufW = Ctx->DeskBuf[Port].Width;
    Ctx->DeskBuf[Port].BufH = Ctx->DeskBuf[Port].Height;
    Ctx->DeskBuf[Port].Pitch = Ctx->BufPitch;
  }
  // 复制到目标 2 每帧都写整张表，缓冲描述按本源本帧的分配自己组：布局取本帧分配的布局，其余取分配记录（读不到时
  // 按提交模式）。不能取两个口的 DeskBuf：它只在本帧为那个口写整张表时才换成本笔的布局，其余时候是线性的初值——
  // 源 1 只为第二个口提供画面、或两个口都不写时，CLUSTER0 会按线性扫一块 AFBC 缓冲，点亮用的记录也记成线性。
  Ctx->CopyBuf.Layout = Ctx->NewLayout;
  Ctx->CopyBuf.Format = Ctx->NoRecord ? (uint32_t)Ctx->Mode.Format : (uint32_t)Ctx->Alloc.Format;
  Ctx->CopyBuf.Width = Ctx->NoRecord ? (uint32_t)Ctx->Mode.Width : (uint32_t)Ctx->Alloc.Width;
  Ctx->CopyBuf.Height = Ctx->NoRecord ? (uint32_t)Ctx->Mode.Height : (uint32_t)Ctx->Alloc.Height;
  Ctx->CopyBuf.BufW = Ctx->CopyBuf.Width;
  Ctx->CopyBuf.BufH = Ctx->CopyBuf.Height;
  Ctx->CopyBuf.Pitch = Ctx->BufPitch;
  // 目标 2 的表面记录只按地址核对。这块缓冲用上了记录里的地址（旧分配已释放、光圈地址分给了这一块）时，按这一笔的描述
  // 重写记录，不论这一笔写不写 CLUSTER0：目标 2 下一次点亮按本源最近一次翻页的地址取记录。
  RkgDispDpSurfRefresh(Ctx->Pa, &Ctx->CopyBuf);
  // 两个口的桌面窗口是同一条路径：每个口一份提交时记下的窗口描述（第一个口 Port0Want 一节，第二个口 Port1Win 一节），
  // 这里是唯一的写点。按描述与这块缓冲选写法（RkgDispFlipDeskPlan）：配得上就写整张窗口表，与扫描地址同一笔
  // CFG_DONE；窗口不归本驱动描述时只写地址；配不上（例如提交换了源模式，送来的还是上一次提交的缓冲）时这一笔不写本口
  // （窗口保持原样、地址记成已扫），原因写一行。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    uint32_t Why = RKG_DISP_DESKFLIP_R_OK;
    uint32_t Plan;

    Ctx->CurLayout[Port] = RKG_DISP_DESK_LAYFMT_LAYOUT(InterlockedCompareExchange(&Ctx->Disp->DeskState[Port], 0, 0));
    if ((Ctx->WriteMask & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    Plan = RkgDispFlipDeskPlan(Ctx->Disp, Port, Ctx->CommitSeq, Ctx->NewLayout, &Ctx->DeskBuf[Port], Ctx->BufLen, &Why, &Ctx->WantSeq[Port]);
    if (Plan == RKG_DISP_DESKFLIP_TABLE) {
      Ctx->How[Port] = (Ctx->NewLayout == RKG_DISP_LAYOUT_AFBC) ? RKG_DISP_DESK_SW_AFBC : RKG_DISP_DESK_SW_LINEAR;
      // 层 0 的几何：与上一次写进桌面窗口的相同就只换扫描地址（快路径）；不同写整张表——整幅 1:1 按窗口几何
      // 记录（现行），带缩放按复合几何（与核对同一张表，写点与预核都用带 L0 的那份排表函数）。
      Ctx->L0How[Port] = RkgDispFlipDeskL0Plan(Ctx->Disp, Port, Ctx->WantSeq[Port], Ctx->NewLayout, &Ctx->DeskBuf[Port], Ctx->Src->Mode.Width,
                                          Ctx->Src->Mode.Height, Ctx->Call, &Ctx->L0Geom[Port]);
      if (Ctx->L0How[Port] == RKG_DISP_MPO_L0_ADDR) {
        Ctx->How[Port] = RKG_DISP_DESK_SW_ADDR;
        Ctx->DeskBuf[Port].Layout = Ctx->NewLayout;          // 只换地址：AFBC 的缓冲连 AFBCD_HDR_PTR 一起写
      }
      continue;
    }
    if (Plan == RKG_DISP_DESKFLIP_ADDR) {
      continue;                                // How 保持 ADDR，DeskBuf 是线性
    }
    Ctx->WriteMask &= ~RKG_DISP_PORT_BIT(Port);
    Ctx->Held |= RKG_DISP_PORT_BIT(Port);
    Ctx->HeldWhy = Why;
    RkgDispFlipDeskHold(Ctx->Disp, Ctx->Source, Port, Ctx->Pa, Ctx->CommitSeq, Ctx->WantSeq[Port], &Ctx->DeskBuf[Port], Ctx->NewLayout, Ctx->BufLen, Why,
                        (Ctx->Set->ContextCount == 0) ? "mode switch" : "flip");
    // 模式切换（普通的设扫描地址）只留主平面：本口翻页写过的叠加窗口照样关掉，关窗口连同本口 CFG_DONE 在中断同步里
    // 一笔写出（RkgDispMpoCloseRun）。
    if (Ctx->Flip == NULL && Ctx->Set->ContextCount == 0 && KeGetCurrentIrql() == PASSIVE_LEVEL) {
      RkgDispMpoCloseRun(Ctx->Disp, Ctx->Source, Port);
    }
  }
  // 有口这一笔配不上描述、其余的口也不写：不写硬件，地址记成已扫（下一个垂直同步报完成）。目标 2 也不写。这一笔与降级
  // 同一组计数（原因码只在核对不兼容时才有），整笔的原因写一行；每口的原因由 RkgDispFlipDeskHold 逐口写。
  if (Ctx->Held != 0 && Ctx->WriteMask == 0) {
    LONG WholeNth;

    if (Ctx->DfReason > RKG_DISP_DFLIP_R_OK && Ctx->DfReason < RKG_DISP_DFLIP_R_COUNT) {
      (VOID)InterlockedIncrement(&Ctx->Disp->FlipDownReasons[Ctx->DfReason]);
    }
    InterlockedIncrement(&Ctx->Disp->FlipDowngrade);
    WholeNth = InterlockedIncrement(&RkgDispFlipHeldAllSeq);
    GpuLog((WholeNth == 1 || (WholeNth % 1024) == 0) ? 'I' : 'D',
           RKG_DISP_LOG_FLIP " source %lu flip (#%ld of this kind): no port written (%s)%s; pa %016llx recorded as "
           "scanned%s",
           Ctx->Source, WholeNth, RkgDispCalcDeskFlipWhyName(Ctx->HeldWhy),
           (Ctx->Downgrade != FALSE) ? ", the allocation is also incompatible with the mode" : "", (ULONGLONG)Ctx->Pa,
           (Ctx->DpCopy != FALSE) ? ", cluster0 not written for target 2" : "");
    RkgDispFlipMarkAccepted(Ctx->Disp, Ctx->Source, Ctx->Pa, Ctx->PresentId, Ctx->CommitSeq);   // 被接受的地址记成已扫，不强制上报
    // 两平面提交时这一笔一笔寄存器都没写：平面表里的叠加层也记成已扫并置 Call->Refused（入口据此跳过收下记录）。
    // 少了这一笔，叠加层的编号只进 500 ms 守护的 MpoAccId、永远等不到垂直同步上报，约 2 秒后按翻页队列超时复位。
    RkgDispFlipEarlyNote(Ctx->Disp, Ctx->Source, Ctx->Call, Ctx->Flip);
    InterlockedIncrement((volatile LONG *)&Ctx->Disp->FlipCount);
    if (Ctx->Set->ContextCount == 0 && KeGetCurrentIrql() == PASSIVE_LEVEL) {
      RkgDispMpoProbeExitCheck(Ctx->Dev, "mode switch");
    }
    Ctx->Status = STATUS_SUCCESS;
    return TRUE;
  }

  // 立体源的右视图窗口先预排：写表排不出来时一笔寄存器不写。桌面笔还没有写，拒绝路径不会留下半个右窗；
  // 真正写进影子寄存器后与桌面窗口同一笔 CFG_DONE 生效。
  if (Ctx->Src->Stereo != 0) {
    for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
      RKG_S3D_WIN_IN  PIn;
      RKG_S3D_WIN_OUT POut;
      uint32_t        RLine;
      ULONG64         RightPa;

      if ((Ctx->WriteMask & RKG_DISP_PORT_BIT(Port)) == 0u) {
        continue;
      }
      RLine = RkgDispFlipStereoRightLine(Ctx->Disp, Port);
      if (RLine == 0u ||
          (ULONG)InterlockedCompareExchange(&Ctx->Disp->StereoRightOwner[Port], 0, 0) != Ctx->Source + 1u ||
          Ctx->NewLayout != RKG_DISP_LAYOUT_LINEAR) {
        RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, Ctx->Pa, Ctx->PresentId);

        B.WriteOk = 0u;
        B.Wrote = RKG_DISP_FLIP_WROTE_NONE;
        Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                       "stereo right-view window is not available for a linear scanout", B, Ctx->Call);
        return TRUE;
      }
      PIn = Ctx->S3dIn;
      PIn.RightLine = RLine;
      RtlZeroMemory(&POut, sizeof(POut));
      RkgS3dWindows(&PIn, &POut);
      if (POut.Right.Enable == 0u) {
        continue;
      }
      RightPa = Ctx->S3dRightPa;
      Ctx->StereoN[Port] = RkgDispFlipStereoRightWrites(Ctx->Disp, Port, Ctx->Source, Ctx->DeskBuf[Port].Format, Ctx->DeskBuf[Port].Pitch,
                                                   Ctx->DeskBuf[Port].Width, Ctx->DeskBuf[Port].Height, RightPa,
                                                   Ctx->StereoW[Port], RKG_DISP_MPO_WIN_MAX_WRITES);
      if (Ctx->StereoN[Port] == 0u) {
        RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, Ctx->Pa, Ctx->PresentId);

        B.WriteOk = 0u;
        B.Wrote = RKG_DISP_FLIP_WROTE_NONE;
        Ctx->Status = RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "stereo right-view window table cannot be built",
                                       B, Ctx->Call);
        return TRUE;
      }
      Ctx->StereoNeed[Port] = 1u;
    }
  }

  return FALSE;
}

// 不写硬件的收尾：只记地址的路径（口关着或降级）在这里记成已扫并返回；继续写硬件时返回 FALSE。
static BOOLEAN
RkgDispFlipApplyNoHw (RKG_FLIP_APPLY_CTX *Ctx)
{
  LONG  Seq;
  ULONG Port;

  InterlockedExchange((volatile LONG *)&Ctx->Src->AddrForm, (LONG)Ctx->Form);              // 先记口径

  // 一个口都写不了（都关着）：只把地址记进待生效的一笔（与本次提交同号），不写硬件、不拒绝。需要确认的口为 0，发布之后
  // 还在出帧的那个口的中断把它整笔搬成已生效（dispout_irq.c 的 RkgDispIsrConfirm），完成由那个口的 DPC 代报
  // （按 OffReports 计数）；主表面记下来，唤醒时由端口电源那一步按它写桌面窗口（RkgDispDeskRewrite）。
  if (Ctx->WriteMask == 0) {
    RkgDispFlipMainBufNote(Ctx->Disp, Ctx->Source, Ctx->Pa, Ctx->CommitSeq, Ctx->NewLayout, &Ctx->DeskBuf[RKG_DISP_PORT0], Ctx->BufLen,
                           Ctx->S3dAllocStereo, Ctx->Alloc.RightOffset, Ctx->S3dRightPa);
    RkgDispFlipTdrRecord(Ctx->Disp, Ctx->PortOff);
    // 复制到目标 2：两个 HDMI 口都不写时，目标 2 仍要跟着这一笔换 CLUSTER0。源只接目标 2 时只有这里写窗口。
    // 判据与源 2 的翻页相同：分配与提交模式不兼容时 CLUSTER0 一笔不写（目标 2 停在上一帧，地址照上面记成已扫），
    // 不按线性退回（AFBC 缓冲按线性扫是画面错乱）。原因只在第一次写出，计数与下面降级那一笔同一组。
    if (Ctx->DpCopy != FALSE && Ctx->Downgrade != FALSE) {
      LONG Nth = 0;

      if (Ctx->DfReason > RKG_DISP_DFLIP_R_OK && Ctx->DfReason < RKG_DISP_DFLIP_R_COUNT) {
        Nth = InterlockedIncrement(&Ctx->Disp->FlipDownReasons[Ctx->DfReason]);
      }
      InterlockedIncrement(&Ctx->Disp->FlipDowngrade);
      Ctx->DpCopy = FALSE;                   // 不兼容：下面按它挡住写点，CLUSTER0 一笔不写
      if (Nth == 1) {
        GpuLog('W', RKG_DISP_LOG_FLIP " source %lu copied to target 2: cluster0 not written (%s): pa %016llx, alloc "
               "%lux%lu pitch %lu fmt %lu layout %lu, handle %p; the address is recorded as scanned",
               Ctx->Source, RkgDispCalcFlipDownReasonName(Ctx->DfReason), (ULONGLONG)Ctx->Pa, Ctx->Alloc.Width, Ctx->Alloc.Height, Ctx->Alloc.Pitch,
               Ctx->Alloc.Format, Ctx->Alloc.Layout, Ctx->Set->hAllocation);
      }
    }
    // 门：目标 2 由本源提供像素且已点亮才写 CLUSTER0，不兼容时上面那一支已把 DpCopy 清掉；DpWrote 按实际写没写记。
    Ctx->DpWrote = (Ctx->DpCopy != FALSE)
                  ? RkgDispFlipDpCopy(Ctx->Disp, Ctx->Source, Ctx->Pa, &Ctx->CopyBuf, (uint32_t)Ctx->Mode.Width, (uint32_t)Ctx->Mode.Height)
                  : FALSE;
    Seq = InterlockedIncrement(&RkgDispFlipSeq);
    RkgDispFlipPend(Ctx->Disp, Ctx->Source, Ctx->CommitSeq, Ctx->PresentId, Ctx->Pa);
    // 两平面提交时本口一层都没写（口关着）：叠加层照写点同一口径直接记成已扫（与上面的直记分支和
    // RkgDispMpoOverlayFlip 一致），不置 Call->Refused——层 0 仍等本口的垂直同步确认，叠加层随它一起报出。
    if (Ctx->Flip != NULL) {
      RkgDispMpoRecordScanned(Ctx->Disp, Ctx->Source, Ctx->Flip);
    }
    RkgDispFlipDpTdrDesk(Ctx->Disp, Ctx->Source, Ctx->DpWrote, Ctx->Pa);             // 目标 2 的复位关窗标记（记下地址之后）
    InterlockedExchange(&Ctx->Src->ScanRefused, 0);                   // 这一次等恢复后的垂直同步确认，不再强制上报旧记录
    InterlockedIncrement((volatile LONG *)&Ctx->Disp->FlipCount);
    for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
      if ((Ctx->PortOff & RKG_DISP_PORT_BIT(Port)) != 0) {
        InterlockedIncrement(&Ctx->Disp->OffFlips[Port]);
      }
    }
    if (Seq <= RKG_DISP_FLIP_LOG_FIRST) {
      GpuLog('I', RKG_DISP_LOG_FLIP " source %lu flip recorded, no register written%s: port(s) 0x%lx off (port 0 off "
             "%lu, port 1 off %lu), segment %lu addr %016llx -> pa %016llx form %lu alloc %p class %s commit #%ld "
             "(powered off)", Ctx->Source, (Ctx->DpWrote != FALSE) ? ", cluster0 written for target 2" : "", Ctx->PortOff,
             Ctx->Disp->PortPowerOff[RKG_DISP_PORT0], Ctx->Disp->PortPowerOff[RKG_DISP_PORT1], Ctx->Segment, Ctx->Addr, Ctx->Pa, (ULONG)Ctx->Form,
             Ctx->Set->hAllocation, RkgDispCalcFlipClassName(Ctx->Class), Ctx->CommitSeq);
    }
    Ctx->Status = STATUS_SUCCESS;
    return TRUE;
  }

  // 每帧翻页核对不兼容时不写任何口、不拒绝，仍然报完成。照端口 0 扫固件帧缓冲的成功路径把本次地址记成
  // 已扫：PendingPa 清 0、ScanPa 记 Pa、ScanSeq 跟本次提交同号，DPC 在下一个垂直同步报这个地址，dxgmms2 按地址
  // 匹配推进这次翻页。硬件仍停在上一帧。被拒或不报的翻页每帧重发，dwm 会一直等待。模式切换（ContextCount = 0）
  // 不降级：下面照旧写硬件。
  if (Ctx->Downgrade && Ctx->Set->ContextCount != 0) {
    LONG Nth = 0;

    if (Ctx->DfReason > RKG_DISP_DFLIP_R_OK && Ctx->DfReason < RKG_DISP_DFLIP_R_COUNT) {
      Nth = InterlockedIncrement(&Ctx->Disp->FlipDownReasons[Ctx->DfReason]);
    }
    InterlockedIncrement(&Ctx->Disp->FlipDowngrade);
    RkgDispFlipMarkAccepted(Ctx->Disp, Ctx->Source, Ctx->Pa, Ctx->PresentId, Ctx->CommitSeq);     // 被接受的地址记成已扫，不强制上报
    // 降级时不写任何寄存器：平面表里的叠加层也记成已扫并置 Call->Refused（同上面"一个口都没写"那一支）。
    RkgDispFlipEarlyNote(Ctx->Disp, Ctx->Source, Ctx->Call, Ctx->Flip);
    InterlockedIncrement((volatile LONG *)&Ctx->Disp->FlipCount);
    if (Nth == 1) {
      // 第一次每种原因写一行完整原因：源、分类、模式与分配的宽高/行距/格式/布局、窗口、旋转、句柄、段集合、驻留段、属主进程。
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu flip downgraded (%s): class %s, mode %lux%lu pitch %lu fmt %lu rot %lu, "
             "alloc %lux%lu pitch %lu fmt %lu layout %lu, handle %p, segset 0x%x resseg %lu owner %p, window %s; no "
             "register written, pa recorded as scanned, the display stays on the previous frame",
             Ctx->Source, RkgDispCalcFlipDownReasonName(Ctx->DfReason), RkgDispCalcFlipClassName(Ctx->Class), Ctx->Mode.Width, Ctx->Mode.Height,
             Ctx->Mode.Pitch, Ctx->Mode.Format, Ctx->Mode.Rotation, Ctx->Alloc.Width, Ctx->Alloc.Height, Ctx->Alloc.Pitch, Ctx->Alloc.Format, Ctx->Alloc.Layout,
             Ctx->Set->hAllocation, Ctx->Alloc.SegSet, Ctx->Alloc.ResSeg, (PVOID)(ULONG_PTR)Ctx->Alloc.OwnerPid,
             RkgDispCalcMpoWinLabel(Ctx->DfWindow));
    }
    Ctx->Status = STATUS_SUCCESS;
    return TRUE;
  }

  return FALSE;
}

// 模式切换（ContextCount = 0，PASSIVE）的慢路径：写后轮询确认，超时回写或关窗口。
static NTSTATUS
RkgDispFlipApplySlow (RKG_FLIP_APPLY_CTX *Ctx)
{
  LONG  Seq;
  ULONG Port;

    BOOLEAN  RollbackOk = TRUE;
  BOOLEAN  TableFail = FALSE;      // 失败在整张表（超时之后关的是窗口，不是回写旧地址）
  ULONG    FailPort = 0;           // 失败的口（原因串按它选）
  BOOLEAN  PreOk = TRUE;           // 写点的参数预核：不通过时那几笔一笔都不写（失败不是超时）
  BOOLEAN  InjectTimeout = FALSE;  // 这一次慢路径写点按超时处理（开关 FlipRejectOnce 的值 3）
  BOOLEAN  Injected3 = FALSE;      // 同一次调用真的注入了：失败原因串据此加开关值
  NTSTATUS St = STATUS_SUCCESS;

  // 探查档的自退出：超时恢复之后 dwm 重建设备，紧接着就有一次模式切换（开发板每次 RestartFromTimeout 完成之后
  // 0.04～0.11 s 都有一次），这里是 PASSIVE，能写注册表。开关不是 2 或没有超时恢复时直接返回。
  RkgDispMpoProbeExitCheck(Ctx->Dev, "mode switch");

  // 写点的参数预核（与写点内部同一个判据）：只写地址核地址与 VIR；整张表用同一个排表函数（电源、读通道号、几何
  // 都核一遍）。不通过时那几笔一笔都不写，失败原因与超时分开记。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Ctx->WriteMask & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    if (Ctx->How[Port] == RKG_DISP_DESK_SW_ADDR) {
      if (RkgDispCalcBaseWriteTableLayout((uint32_t)Port, Ctx->Disp->DeskWin[Port], Ctx->DeskBuf[Port].Layout, Ctx->Pa, NULL, 0) == 0) {
        PreOk = FALSE;
      }
    } else {
      RKG_DISP_WIN_WRITE PreW[RKG_DISP_MPO_CL_AFBC_WRITES];

      if (RkgDispVop2DeskTableWrites(Ctx->Disp, Port, &Ctx->DeskBuf[Port], Ctx->Pa, PreW, RKG_DISP_MPO_CL_AFBC_WRITES) == 0u) {
        PreOk = FALSE;
      }
    }
  }
  // 同一路源可能为一个或两个目标提供画面（复制时只为 VP2 那个口提供画面：Mask 已去掉复制目标）。正常拓扑最多一个口。
  // 关着的口在 WriteMask 之外，一笔不写（它们的地址已在 PendingPa 里）。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    BOOLEAN Undone = FALSE;

    if ((Ctx->WriteMask & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    InjectTimeout = FALSE;
    // 普通的设扫描地址（没有清单）在模式切换时同样关掉本口两层还开着的叠加窗口：WDK 规定普通的设扫描地址只留主平面，
    // 超时恢复之后系统先发的也是这一次。这一路在 PASSIVE，关窗口连同本口 CFG_DONE 在中断同步里一笔写出
    // （RkgDispMpoCloseRun），与 DIRQL 的翻页串行；桌面窗口随后由 RkgDispSwitchDesk 另发一笔。
    if (Ctx->Flip == NULL) {
      RkgDispMpoCloseRun(Ctx->Disp, Ctx->Source, Port);
    }
    // 上板开关 FlipRejectOnce 值 3 的慢路径注入（RkgDispFlipInjectHit）：写点写入并读回之后按超时处理。
    if (PreOk != FALSE &&
        RkgDispFlipInjectHit(Ctx->Disp, Ctx->Source, Port, RKG_DISP_FLIP_PATH_SLOW, 0u, 0u,
                             (BOOLEAN)(Ctx->How[Port] != RKG_DISP_DESK_SW_ADDR), Ctx->DeskBuf[Port].Layout)) {
      InjectTimeout = TRUE;
      Injected3 = TRUE;
    }
    // 立体右窗笔不能先逐笔进影子寄存器：Stereo 支把桌面笔与右窗笔合成一个数组，由同一次中断同步写组与同一笔
    // CFG_DONE 发出；非立体路径保持原 RkgDispSwitchDesk 不变。
    St = (Ctx->StereoNeed[Port] != 0u)
             ? RkgDispFlipSwitchDeskStereo(Ctx->Disp, Port, Ctx->Pa, &Ctx->DeskBuf[Port], Ctx->How[Port], InjectTimeout, &Undone,
                                           Ctx->StereoW[Port], Ctx->StereoN[Port],
                                           (uint32_t)InterlockedCompareExchange(&Ctx->Disp->StereoRightWin[Port], 0, 0))
             : RkgDispSwitchDesk(Ctx->Disp, Port, Ctx->Pa, &Ctx->DeskBuf[Port], Ctx->How[Port], InjectTimeout, &Undone);
    if (!NT_SUCCESS(St)) {
      TableFail = (BOOLEAN)(Ctx->How[Port] != RKG_DISP_DESK_SW_ADDR);
      RollbackOk = Undone;
      FailPort = Port;
      break;
    }
    // 写成之后记下本口当前的布局与格式（蓝屏路径读它）；第一个口记下描述已写成。
    RkgDispFlipLayoutSwitchLog(Port, Ctx->CurLayout[Port], Ctx->DeskBuf[Port].Layout, Ctx->DeskBuf[Port].Format, "mode switch",
                               "confirmed by the readback in the switch line above");
    InterlockedExchange(&Ctx->Disp->DeskState[Port], RKG_DISP_DESK_LAYFMT(Ctx->DeskBuf[Port].Layout, Ctx->DeskBuf[Port].Format));
    if (Ctx->How[Port] != RKG_DISP_DESK_SW_ADDR) {
      // 整张表的使能位已按可见状态写：两个标记清掉（复位关窗标记置着时写一行）。
      Ctx->TdrWas[Port] = RkgDispDeskEnTake(Ctx->Disp, Port, RKG_DISP_DESKEN_FLIP_TABLE, &Ctx->EnPlan[Port]);
      RkgDispDeskEnDone(Ctx->Disp, Port, &Ctx->EnPlan[Port], Ctx->TdrWas[Port]);
      RkgDispFlipTdrDeskNote(Ctx->Disp, Port, RKG_DISP_DESKEN_FLIP_TABLE, &Ctx->EnPlan[Port], Ctx->Pa);
      RkgDispFlipDeskDone(Ctx->Disp, Port, Ctx->WantSeq[Port], &Ctx->DeskBuf[Port]);
      // 慢路径写的整张表按窗口几何记录（整幅 1:1）：记下它，这一笔之后的翻页才能走只换地址的快路径。
      RkgDispFlipDeskL0Put(Ctx->Disp, Port, Ctx->WantSeq[Port], Ctx->DeskBuf[Port].Layout, &Ctx->DeskBuf[Port], 1u, Ctx->Call);
    } else {
      // 只写地址：地址已读回确认，按处置开窗或关窗（多平面全关关掉的窗口、整卡复位关掉的窗口）。第二个口没绑桌面时
      // 窗口由随后的绑定按这个地址打开，这里只把复位关窗标记记成"新地址已记下"。
      Ctx->TdrWas[Port] = RkgDispDeskEnTake(Ctx->Disp, Port,
                                       (Port == RKG_DISP_PORT0 || Ctx->Disp->Port1LayerBound != 0)
                                           ? RKG_DISP_DESKEN_FLIP_ADDR
                                           : RKG_DISP_DESKEN_FLIP_RECORD,
                                       &Ctx->EnPlan[Port]);
      RkgDispFlipDeskEnAfter(Ctx->Disp, Port, Ctx->EnPlan[Port].En);
      RkgDispDeskEnDone(Ctx->Disp, Port, &Ctx->EnPlan[Port], Ctx->TdrWas[Port]);
      RkgDispFlipTdrDeskNote(Ctx->Disp, Port, RKG_DISP_DESKEN_FLIP_ADDR, &Ctx->EnPlan[Port], Ctx->Pa);
    }
  }
  if (!NT_SUCCESS(St)) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, Ctx->Pa, Ctx->PresentId);

    if (PreOk == FALSE) {
      // 写点核参数时就拒了：那几笔一笔都没写，落到第 12 支（写点拒绝）。
      B.WriteOk = 0u;
      B.Wrote = RKG_DISP_FLIP_WROTE_NONE;
      return RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                     "mode switch write point rejected (the field and its value are in the base "
                                     "write rejected line), nothing written",
                                     B, Ctx->Call);
    }
    B.SlowTimeout = 1u;
    B.Wrote = RKG_DISP_FLIP_WROTE_ADDR;
    if (TableFail) {
      return RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                     RkgDispFlipTableFailWhy[FailPort][RollbackOk ? 1 : 0][Injected3 ? 1 : 0], B,
                                     Ctx->Call);
    }
    // 开关值 3 的注入按超时记账，原因串末尾加开关值；回写与轮询是写点做的真实动作。
    return RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr,
                                   RollbackOk
                                       ? (Injected3 ? "mode switch timed out, the old address is confirmed back "
                                                      "(FlipRejectOnce 3)"
                                                    : "mode switch timed out, the old address is confirmed back")
                                       : (Injected3 ? "mode switch timed out and the rollback is not confirmed "
                                                      "(FlipRejectOnce 3)"
                                                    : "mode switch timed out and the rollback is not confirmed"),
                                   B, Ctx->Call);
  }
  // 复制到目标 2：模式切换写完之后同样按这块缓冲换 CLUSTER0 的窗口与混合级。慢路径的读回只确认两个 HDMI 口，
  // 目标 2 在 VP0 的帧起点确认（与源 2 的翻页相同）。
  Ctx->DpWrote = RkgDispFlipDpCopy(Ctx->Disp, Ctx->Source, Ctx->Pa, &Ctx->CopyBuf, (uint32_t)Ctx->Mode.Width, (uint32_t)Ctx->Mode.Height);
  RkgDispFlipMarkAccepted(Ctx->Disp, Ctx->Source, Ctx->Pa, Ctx->PresentId, Ctx->CommitSeq);     // 慢路径读回已确认：记成已扫
  RkgDispFlipDpTdrDesk(Ctx->Disp, Ctx->Source, Ctx->DpWrote, Ctx->Pa);                     // 目标 2 的复位关窗标记（记下地址之后）
  InterlockedIncrement((volatile LONG *)&Ctx->Disp->FlipCount);
  Seq = InterlockedIncrement(&RkgDispFlipSeq);
  GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
         RKG_DISP_LOG_FLIP " source %lu mode switch: targets 0x%lx segment %lu addr %016llx -> pa %016llx form %lu "
         "alloc %p class %s commit #%ld flags 0x%x present id %llu (confirmed)", Ctx->Source, Ctx->Mask, Ctx->Segment, Ctx->Addr, Ctx->Pa,
         (ULONG)Ctx->Form, Ctx->Set->hAllocation, RkgDispCalcFlipClassName(Ctx->Class), Ctx->CommitSeq,
         Ctx->Set->Flags.Value, Ctx->PresentId);
  // 这块地址若属于为目标 1 提供画面 的源，第二个口还没绑时在这里绑（PASSIVE，地址刚确认）；已绑时是空操作。
  // 第二个口关着时不绑（绑图层要等提交位，待机中的口不会自清）。
  if (Ctx->Disp->Tgt[RKG_DISP_PORT1].Feed == Ctx->Source && (Ctx->PortOff & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) == 0) {
    RkgDispPort1Bind(Ctx->Disp, Ctx->Source, "mode switch");
  }
  return STATUS_SUCCESS;
}

// 每帧路径（可在 DIRQL 调）：桌面窗口按选好的写法写，成功之后交给本口 ISR 按垂直同步确认。
static NTSTATUS
RkgDispFlipApplyFrame (RKG_FLIP_APPLY_CTX *Ctx)
{
  ULONG    Layer;
  ULONG    Port;
  uint32_t WinNo;
  uint32_t Ctrl;
  LONG     Seq;

  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    RKG_DISP_WIN_WRITE PreW[RKG_DISP_MPO_CL_AFBC_WRITES];   // 预核用，不写

    if ((Ctx->WriteMask & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    // 写点的参数核对全部在写任何一笔之前做（与慢路径的预核同一组函数）：桌面这一笔不合格时整次拒绝，叠加窗口笔与关窗
    // 一笔都不进影子寄存器。此后写点不会因参数拒绝（同一组输入、同一个判据）。
    if (Ctx->How[Port] == RKG_DISP_DESK_SW_ADDR
            ? RkgDispCalcBaseWriteTableLayout((uint32_t)Port, Ctx->Disp->DeskWin[Port], Ctx->DeskBuf[Port].Layout, Ctx->Pa, NULL, 0) == 0
            : ((Ctx->L0How[Port] == RKG_DISP_MPO_L0_SCALE)
                   ? RkgDispVop2DeskTableWritesL0(Ctx->Disp, Port, &Ctx->DeskBuf[Port], Ctx->Pa, &Ctx->L0Geom[Port], PreW,
                                                  RKG_DISP_MPO_CL_AFBC_WRITES, NULL) == 0u
                   : RkgDispVop2DeskTableWrites(Ctx->Disp, Port, &Ctx->DeskBuf[Port], Ctx->Pa, PreW,
                                                RKG_DISP_MPO_CL_AFBC_WRITES) == 0u)) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, Ctx->Pa, Ctx->PresentId);

      B.WriteOk = 0u;
      B.Wrote = (Ctx->Issued != 0u) ? (uint32_t)RKG_DISP_FLIP_WROTE_PRIOR : (uint32_t)RKG_DISP_FLIP_WROTE_NONE;
      return RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "base write rejected", B, Ctx->Call);
    }
    // 两平面提交时先把叠加平面的窗口寄存器写进影子寄存器，紧接着写桌面窗口并发 CFG_DONE，两层内容同一个帧起点生效。
    // 单平面（Flip == NULL）时这条分支不存在。
    if (Ctx->Flip != NULL && Ctx->Flip->Port == Port && RkgDispMpoDirect(Ctx->Disp, Port)) {
      // 为本口提供画面的源不可见（关着的口不在 WriteMask 里）：叠加层不开，编号直接记成已扫；桌面窗口下面照写（使能位写 0）。
      RkgDispMpoRecordScanned(Ctx->Disp, Ctx->Source, Ctx->Flip);
      RkgDispFlipTraceOverlays(Ctx->Disp, Ctx->Call, Ctx->Flip);   // 翻页诊断：叠加层各记一条（开关关时不动）
    } else if (Ctx->Flip != NULL && Ctx->Flip->Port == Port) {
      RkgDispMpoFlipEmit(Ctx->Disp, Port, Ctx->Source, Ctx->Flip);
      Ctx->Shadow = TRUE;
      RkgDispFlipTraceOverlays(Ctx->Disp, Ctx->Call, Ctx->Flip);   // 翻页诊断：叠加层各记一条（开关关时不动）
      // 这次提了而关着的叠加层、这次要让出来的窗口，关窗的笔已经在清单里（第 0 笔桌面地址之后、各层的写表之前），
      // 与桌面地址同一笔 CFG_DONE；记账由 RkgDispMpoFlipEmit 一起做。没提的层照旧显示：WDK 规定前一次开着、这一次
      // 没提的平面要继续显示、不翻页，所以这里不动它们。
    } else if (Ctx->Flip == NULL) {
      // 普通的设扫描地址与第 1 版（没有清单）：本口两层还开着的叠加窗口都关掉。WDK 规定普通的设扫描地址要关掉全部
      // 非主平面；第 1 版这里只写平面 0。关窗口那一笔进影子寄存器，由下面写桌面窗口的同一笔 CFG_DONE 提交
      // （桌面这一笔已在上面核过）。（Flip 非空而口对不上时两层都不动：那张清单是别的口的。）
      for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
        Ctrl = 0;
        WinNo = 0u;
        if (RkgDispMpoCloseWin(Ctx->Disp, Port, Layer, &WinNo, &Ctrl) == FALSE) {
          continue;
        }
        (VOID)RkgDispMpoClosePort(Ctx->Disp, Port, Ctx->Source, Layer, WinNo, Ctrl, FALSE);
        Ctx->Shadow = TRUE;
      }
    }
    // 上板开关 FlipRejectOnce 值 2 的每帧注入（RkgDispFlipInjectHit）：写点之前已有叠加窗口笔进影子寄存器或前一个口
    // 已写时，按"写点拒绝"处理，Wrote 按已经写进硬件的部分填。
    if (RkgDispFlipInjectHit(Ctx->Disp, Ctx->Source, Port, RKG_DISP_FLIP_PATH_PERFRAME, (Ctx->Shadow != FALSE) ? 1u : 0u, Ctx->Issued, FALSE,
                             0u)) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, Ctx->Pa, Ctx->PresentId);

      B.WriteOk = 0u;
      B.Wrote = (Ctx->Shadow ? (uint32_t)RKG_DISP_FLIP_WROTE_SHADOW : 0u) |
                ((Ctx->Issued != 0u) ? (uint32_t)RKG_DISP_FLIP_WROTE_PRIOR : 0u);
      RkgDispFlipShadowCommit(Ctx->Disp, Port, Ctx->Shadow);
      return RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "base write rejected (FlipRejectOnce 2)", B, Ctx->Call);
    }
    // 只写地址的一支：多平面全关或整卡复位关掉的桌面窗口，按处置把使能笔写进影子寄存器，与下面写地址的同一笔 CFG_DONE
    // 生效（新地址与开窗同一个帧起点）。第二个口没绑桌面时窗口由随后的绑定按这个地址打开，这里不写使能位。
    Ctx->EnWrote = RKG_DISP_DESKEN_NONE;
    if (Ctx->How[Port] == RKG_DISP_DESK_SW_ADDR) {
      Ctx->TdrWas[Port] = RkgDispDeskEnTake(Ctx->Disp, Port,
                                       (Port == RKG_DISP_PORT0 || Ctx->Disp->Port1LayerBound != 0) ? RKG_DISP_DESKEN_FLIP_ADDR
                                                                                              : RKG_DISP_DESKEN_FLIP_RECORD,
                                       &Ctx->EnPlan[Port]);
      Ctx->EnWrote = RkgDispFlipDeskEnPen(Ctx->Disp, Port, Ctx->EnPlan[Port].En);
    }
    // 立体源的右视图窗口笔在注入判定之后、桌面窗口之前进同一组影子寄存器：注入或写点拒绝时左右两窗都保持
    // 上一帧，正常路径则与桌面窗口同一笔 CFG_DONE 生效。写表已在任何写入之前排好。
    if (Ctx->StereoNeed[Port] != 0u) {
      RkgDispVop2WriteTable(Ctx->Disp, Ctx->StereoW[Port], Ctx->StereoN[Port]);
      Ctx->Shadow = TRUE;
    }
    // 整张表用 RkgDispIssueDeskTable（整张线性表或 AFBC 表与本帧地址同一笔 CFG_DONE，表按这块缓冲写行距）；窗口不归
    // 本驱动描述时用 RkgDispIssueBaseLayout 只写地址。
    if (Ctx->How[Port] == RKG_DISP_DESK_SW_ADDR
            ? !RkgDispIssueBaseLayout(Ctx->Disp, Port, Ctx->Pa, Ctx->DeskBuf[Port].Layout)
            : !(Ctx->L0How[Port] == RKG_DISP_MPO_L0_SCALE
                    ? RkgDispIssueDeskTableL0(Ctx->Disp, Port, &Ctx->DeskBuf[Port], Ctx->Pa, &Ctx->L0Geom[Port])
                    : RkgDispIssueDeskTable(Ctx->Disp, Port, &Ctx->DeskBuf[Port], Ctx->Pa))) {
      // 参数已在写叠加窗口之前核过，这里不应走到；走到时前面的叠加窗口笔已经进了影子寄存器（Wrote 含 SHADOW，
      // 那几层留在待生效的一笔里）；同一次调用若已写过前一个口，那边也发过 CFG_DONE。上面补过开窗的使能笔时改回关：
      // 地址没写成，补发的 CFG_DONE 不能让窗口在旧地址上打开。
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Ctx->Disp, Ctx->Source, Ctx->Addr, Ctx->Pa, Ctx->PresentId);

      if (Ctx->EnWrote == RKG_DISP_DESKEN_ON) {
        (VOID)RkgDispFlipDeskEnPen(Ctx->Disp, Port, RKG_DISP_DESKEN_OFF);
      }
      B.WriteOk = 0u;
      B.Wrote = (Ctx->Shadow ? (uint32_t)RKG_DISP_FLIP_WROTE_SHADOW : 0u) |
                ((Ctx->Issued != 0u) ? (uint32_t)RKG_DISP_FLIP_WROTE_PRIOR : 0u);
      RkgDispFlipShadowCommit(Ctx->Disp, Port, Ctx->Shadow);
      return RkgDispFlipRefuseBranch(Ctx->Disp, Ctx->Source, Ctx->Segment, Ctx->Addr, "base write rejected", B, Ctx->Call);
    }
    if (Ctx->StereoNeed[Port] != 0u) {
      InterlockedExchange(&Ctx->Disp->StereoRightHwOpen[Port], 1);
    }
    // 写成之后记下本口当前的布局与格式（只写地址与整张表都按这次写进去的），蓝屏路径读它。
    RkgDispFlipLayoutSwitchLog(Port, Ctx->CurLayout[Port], Ctx->DeskBuf[Port].Layout, Ctx->DeskBuf[Port].Format, "flip",
                               "no readback on the per-frame path (the next vsync confirms the address)");
    InterlockedExchange(&Ctx->Disp->DeskState[Port], RKG_DISP_DESK_LAYFMT(Ctx->DeskBuf[Port].Layout, Ctx->DeskBuf[Port].Format));
    // 写成之后按处置改两个标记：整张表的使能位已按可见状态写；只写地址的一支按上面补的使能笔。
    if (Ctx->How[Port] != RKG_DISP_DESK_SW_ADDR) {
      Ctx->TdrWas[Port] = RkgDispDeskEnTake(Ctx->Disp, Port, RKG_DISP_DESKEN_FLIP_TABLE, &Ctx->EnPlan[Port]);
    }
    RkgDispDeskEnDone(Ctx->Disp, Port, &Ctx->EnPlan[Port], Ctx->TdrWas[Port]);
    RkgDispFlipTdrDeskNote(Ctx->Disp, Port, (Ctx->How[Port] != RKG_DISP_DESK_SW_ADDR) ? RKG_DISP_DESKEN_FLIP_TABLE
                                                                           : RKG_DISP_DESKEN_FLIP_ADDR,
                           &Ctx->EnPlan[Port], Ctx->Pa);
    if (Ctx->How[Port] != RKG_DISP_DESK_SW_ADDR) {
      RkgDispFlipDeskDone(Ctx->Disp, Port, Ctx->WantSeq[Port], &Ctx->DeskBuf[Port]);
      // 记下这一次写进桌面窗口的层 0 几何；带缩放（或从带缩放回到整幅）的那几笔经日志环由 DPC 写一行。
      RkgDispFlipDeskL0Done(Ctx->Disp, Ctx->Source, Port, Ctx->WantSeq[Port], &Ctx->DeskBuf[Port], Ctx->L0How[Port], &Ctx->L0Geom[Port], Ctx->Call);
    }
    Ctx->Issued++;
  }
  // 复制到目标 2：两个 HDMI 口写完之后按同一块分配写 CLUSTER0 的窗口与混合级并发 VP0 的 CFG_DONE。
  // 目标 2 没点亮或由别的源提供画面时这一笔是空操作（DpCopy 为 FALSE，函数内部再核一次源）。
  Ctx->DpWrote = RkgDispFlipDpCopy(Ctx->Disp, Ctx->Source, Ctx->Pa, &Ctx->CopyBuf, (uint32_t)Ctx->Mode.Width, (uint32_t)Ctx->Mode.Height);
  // 寄存器与本口 CFG_DONE 都已写完：这一笔进待生效的一笔，DDI 返回时发布，帧起点中断按 CFG_DONE 自清判生效。
  RkgDispFlipPend(Ctx->Disp, Ctx->Source, Ctx->CommitSeq, Ctx->PresentId, Ctx->Pa);
  RkgDispFlipDpTdrDesk(Ctx->Disp, Ctx->Source, Ctx->DpWrote, Ctx->Pa);                       // 目标 2 的复位关窗标记（记下地址之后）
  InterlockedIncrement((volatile LONG *)&Ctx->Disp->FlipCount);
  Seq = InterlockedIncrement(&RkgDispFlipSeq);
  GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
         RKG_DISP_LOG_FLIP " source %lu flip issued: targets 0x%lx segment %lu addr %016llx -> pa %016llx form %lu "
         "alloc %p class %s commit #%ld flags 0x%x present id %llu (waits for vsync)", Ctx->Source, Ctx->Mask, Ctx->Segment, Ctx->Addr,
         Ctx->Pa, (ULONG)Ctx->Form, Ctx->Set->hAllocation, RkgDispCalcFlipClassName(Ctx->Class), Ctx->CommitSeq,
         Ctx->Set->Flags.Value, Ctx->PresentId);
  // 目标 1 的图层第一次绑定时用 PendingPa（与本次提交同号）；已绑时是空操作。DIRQL 下不绑：图层绑定要等提交位。
  // 第二个口关着时不绑（同上面模式切换那一处）。
  if (KeGetCurrentIrql() == PASSIVE_LEVEL && Ctx->Disp->Tgt[RKG_DISP_PORT1].Feed == Ctx->Source &&
      (Ctx->PortOff & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) == 0) {
    RkgDispPort1Bind(Ctx->Disp, Ctx->Source, "flip");
  }
  return STATUS_SUCCESS;
}

static NTSTATUS
RkgDispFlipApply (PGPU_DEVICE Dev, const DXGKARG_SETVIDPNSOURCEADDRESS *pSetVidPnSourceAddress, ULONG64 PresentId,
                  const RKG_DISP_MPO_FLIP *Flip, RKG_DISP_MPO_CALL *Call, uint32_t S3dFlags)
{
  RKG_FLIP_APPLY_CTX Ctx;

  RtlZeroMemory(&Ctx, sizeof(Ctx));
  Ctx.Dev = Dev;
  Ctx.Set = pSetVidPnSourceAddress;
  Ctx.PresentId = PresentId;
  Ctx.Flip = Flip;
  Ctx.Call = Call;
  Ctx.S3dFlags = S3dFlags;
  Ctx.Class = RKG_DISP_FLIP_CLASS_OTHER;
  Ctx.DfReason = RKG_DISP_DFLIP_R_OK;
  Ctx.NoRecordCause = RKG_DISP_FLIP_NOREC_FOREIGN;
  Ctx.S3dVerdict = RKG_S3D_WIN_LEFT;
  Ctx.Form = RKG_SEG_FORM_NONE;
  Ctx.HeldWhy = RKG_DISP_DESKFLIP_R_OK;
  Ctx.EnWrote = RKG_DISP_DESKEN_NONE;

  if (RkgDispFlipApplyPrecheck(&Ctx)) {
    return Ctx.Status;
  }
  if (RkgDispFlipApplyMode(&Ctx)) {
    return Ctx.Status;
  }
  if (RkgDispFlipApplyPlan(&Ctx)) {
    return Ctx.Status;
  }
  if (RkgDispFlipApplyNoHw(&Ctx)) {
    return Ctx.Status;
  }
  // 这一笔的主表面记下来（降级的那一笔不记：它不会写进硬件）：翻页之外重写桌面窗口（恢复、显示器唤醒）按它与翻页同一个
  // 判定选写法（RkgDispDeskRewrite）。
  RkgDispFlipMainBufNote(Ctx.Disp, Ctx.Source, Ctx.Pa, Ctx.CommitSeq, Ctx.NewLayout, &Ctx.DeskBuf[RKG_DISP_PORT0],
                         Ctx.BufLen, Ctx.S3dAllocStereo, Ctx.Alloc.RightOffset, Ctx.S3dRightPa);
  RkgDispFlipTdrRecord(Ctx.Disp, Ctx.PortOff);
  // 模式切换（ContextCount = 0）：走 PASSIVE 的慢路径，写后轮询确认。DDI 允许在 DISPATCH_LEVEL 调，那里不能睡眠
  // （KeDelayExecutionThread 会蓝屏），这时退回每帧的轻量路径，由本口的 FS_FIELD 确认。
  // 两个口都经 RkgDispSwitchDesk：整张表超时关窗口（下一笔翻页写整张表重开），只写地址的一支超时回写旧地址。
  if (Ctx.Set->ContextCount == 0 && KeGetCurrentIrql() == PASSIVE_LEVEL) {
    return RkgDispFlipApplySlow(&Ctx);
  }
  return RkgDispFlipApplyFrame(&Ctx);
}

// ---- 目标 2 的翻页门：DIRQL 写入段与 PASSIVE 拆除段的汇合点 ----------------------------------------------------------
// bit31 开放位、低 31 位未完成数，迁移规则在 dispout_dp.h 的纯函数里。Enter/Leave 只包写 CLUSTER0 与 VP0 CFG_DONE
// 的微秒段：不关 VOP2 电源、不拿锁、不等待。拆除侧先在目标 2 操作锁内关开放位，再等到计数归零；此后才允许
// 关窗、进待机、清接口位与关输出。点亮成功且 DpAppliedValid 已发布后重新开门。
BOOLEAN
RkgDispDpFlipGateEnter (_Inout_ PRKG_DISP Disp)
{
  LONG     oldState;
  uint32_t next;

  for (;;) {
    oldState = InterlockedCompareExchange(&Disp->DpFlipGate, 0, 0);
    if (RkgDpCalcFlipGateTryEnter((uint32_t)oldState, &next) == 0u) {
      return FALSE;
    }
    if (InterlockedCompareExchange(&Disp->DpFlipGate, (LONG)next, oldState) == oldState) {
      return TRUE;
    }
  }
}

VOID
RkgDispDpFlipGateLeave (_Inout_ PRKG_DISP Disp)
{
  LONG     oldState;
  uint32_t next;

  for (;;) {
    oldState = InterlockedCompareExchange(&Disp->DpFlipGate, 0, 0);
    if (RkgDpCalcFlipGateLeave((uint32_t)oldState, &next) == 0u) {
      return;                                  // 配对错误：不向下计数，诊断以外没有可做的恢复
    }
    if (InterlockedCompareExchange(&Disp->DpFlipGate, (LONG)next, oldState) == oldState) {
      return;
    }
  }
}

// 关开放位并等门内翻页离开。只在 PASSIVE、目标 2 操作锁内调；等待上限是寄存器写段的微秒级，不设超时日志。
VOID
RkgDispDpFlipGateCloseAndDrain (_Inout_ PRKG_DISP Disp)
{
  LONG     oldState;
  uint32_t next;

  if (Disp == NULL) {
    return;
  }
  for (;;) {
    oldState = InterlockedCompareExchange(&Disp->DpFlipGate, 0, 0);
    (VOID)RkgDpCalcFlipGateClose((uint32_t)oldState, &next);
    if (InterlockedCompareExchange(&Disp->DpFlipGate, (LONG)next, oldState) == oldState) {
      break;
    }
  }
  while (RkgDpCalcFlipGateDrained((uint32_t)InterlockedCompareExchange(&Disp->DpFlipGate, 0, 0)) == 0u) {
    KeStallExecutionProcessor(1);
  }
}

// 点亮成功之后重新开放。计数不为 0 是生命周期错误：拒绝开门，输出宁可不出帧也不与拆除段交错。
VOID
RkgDispDpFlipGateOpen (_Inout_ PRKG_DISP Disp)
{
  LONG     oldState;
  uint32_t next;

  if (Disp == NULL) {
    return;
  }
  for (;;) {
    oldState = InterlockedCompareExchange(&Disp->DpFlipGate, 0, 0);
    if (RkgDpCalcFlipGateOpen((uint32_t)oldState, &next) == 0u) {
      return;
    }
    if (InterlockedCompareExchange(&Disp->DpFlipGate, (LONG)next, oldState) == oldState) {
      return;
    }
  }
}

// =====================================================================================================================
// 源 2（DP）的翻页：CLUSTER0 的扫描地址与 VP0 的提交
// =====================================================================================================================
// 源 2 只接目标 2（RkgDispCalcPathAllowed）。目标 2 的桌面窗口是 CLUSTER0、视频端口是 VP0，两者都不在按口号定长的
// 表里（DeskWin、DeskState、PortPowerOff 与 RkgDispPortHw 都只有两个 HDMI 口），所以源 2 的翻页单独走这一支，
// 与两个口共用同一组核对、拒绝记账与完成上报：段与地址的换算、模式与地址的核对都调同一组函数，拒绝走
// RkgDispFlipRefuseBranch（记成已扫、返回成功），写成之后由 RkgDispFlipPend 记进待生效的一笔，VP0 的帧起点中断确认
// （dispout_irq.c 的 RkgDispIsrVp0），DPC 按 Tgt[2].Feed 报 CRTC_VSYNC。
//
// 源 0/1 接目标 2（复制）时走两个口的本体，CLUSTER0 由 RkgDispFlipDpCopy 随后补写：目标 2 由本源提供画面且已点亮时，
// 在写完两个 HDMI 口之后按同一块分配写窗口与混合级、发 VP0 的 CFG_DONE。复制时目标 2 与另一个口共用同一块缓冲，
// 布局、格式、分配宽高与行距取该源的分配记录，与源 2 的翻页同表同口径（AFBC 20 笔、线性 13 笔）。目标 2 没点亮
// 或由别的源提供画面时只写两个 HDMI 口；源只接目标 2 时两个 HDMI 口一笔不写，只写 CLUSTER0。
//
// 窗口每帧写整张表：点亮（dispout_vop2.c 的 RkgDispDpLightUp）在有扫描地址时写过一次，没有地址时窗口与混合级
// 一笔没写（那一笔翻页送地址时由这里补绑）。之后每帧按同一份表写，与两个口的整张表写点同一份代价，也就不必记窗口
// 的状态。表按这块缓冲的布局排：AFBC 缓冲写 Cluster 的 20 笔 AFBC 表（RkgDispCalcMpoClusterAfbcWrites），线性缓冲写
// 13 笔线性表（RkgDispCalcMpoClusterOpenWrites），两张表与两个 HDMI 口的桌面窗口共用（dispout_mpo_calc.c），窗口
// 编号换成 CLUSTER0、读通道号换成总线 0 的 2/3。块里的混合级四笔与窗口同一组提交（点亮时它们也同在一组），窗口与
// 混合器因此不会停在固件留下的取值上。窗口的转换位（WIN_CTRL0 的 bit9 R2Y 与 [11:10] CSC）也在这张表里：按目标 2
// 记录的编码与色彩空间并进那一笔，与点亮同一份规则（RkgDispCalcWinTableYuv）。点亮只有在送过扫描地址时才写窗口，
// 系统先提交模式再送扫描地址时首帧翻页的这张表是窗口与转换位第一次写成的地方。
//
// 这块缓冲的布局、格式、分配宽高与行距在写成之后记进一张记录（RkgDispDpSurfNote），点亮 VP0 时按扫描地址取回：
// 那些地址属于这一笔翻页，点亮写窗口要按同一份布局与几何写，否则 AFBC 的主表面会按线性扫一遍。源 2 与复制到
// 目标 2 的源 0/1 都写这张记录。

// 目标 2 桌面缓冲的记录：写入在中断同步里的翻页路径（源 2 的翻页，或复制到目标 2 的源 0/1 的翻页），读取在
// PASSIVE 的点亮（RkgDispFlipDpSurface，声明在 dispout_calc.h）。序号前后各加 1（奇数 = 正在写），读到奇数或前后
// 不同就不回，调用方按线性写。只有为目标 2 提供画面 的那个源写它（Tgt[2].Feed），记录不按源分开：读按扫描地址核对，
// 地址对不上就返回 0。
static volatile LONG64 RkgDispDpSurfPa;
static volatile LONG   RkgDispDpSurfSeq;
static volatile LONG   RkgDispDpSurfLayout;
static volatile LONG   RkgDispDpSurfFormat;
static volatile LONG   RkgDispDpSurfBufW;
static volatile LONG   RkgDispDpSurfBufH;
static volatile LONG   RkgDispDpSurfPitch;

static VOID
RkgDispDpSurfNote (_In_ ULONG64 Pa, _In_ uint32_t Layout, _In_ uint32_t Format, _In_ uint32_t BufW,
                   _In_ uint32_t BufH, _In_ uint32_t Pitch)
{
  (VOID)InterlockedIncrement(&RkgDispDpSurfSeq);
  (VOID)InterlockedExchange(&RkgDispDpSurfLayout, (LONG)Layout);
  (VOID)InterlockedExchange(&RkgDispDpSurfFormat, (LONG)Format);
  (VOID)InterlockedExchange(&RkgDispDpSurfBufW, (LONG)BufW);
  (VOID)InterlockedExchange(&RkgDispDpSurfBufH, (LONG)BufH);
  (VOID)InterlockedExchange(&RkgDispDpSurfPitch, (LONG)Pitch);
  (VOID)InterlockedExchange64(&RkgDispDpSurfPa, (LONG64)Pa);
  (VOID)InterlockedIncrement(&RkgDispDpSurfSeq);
}

// 记录是文件静态的、只按地址核对：目标 2 不出帧期间（拔线、关输出）本源的翻页不写它，旧分配释放之后光圈地址可能分给
// 另一块布局或尺寸不同的缓冲；设备重启之后光圈从头分配，同一个地址也会再出现。目标 2 再点亮时按地址命中旧记录，
// 会把线性缓冲按 AFBC 表扫，或按旧的宽高扫过新分配的尾。两个 HDMI 口的翻页遇到记录里的地址时，按这一笔的分配
// 重写记录（同一个光圈地址同一时刻只属于一块分配，最近一次翻页的描述就是现值）；布局既不是线性也不是 AFBC 时
// 把记录作废，点亮按线性、提交模式写。写在翻页路径里，与 RkgDispDpSurfNote 同一个写者上下文。
_Use_decl_annotations_
static VOID
RkgDispDpSurfRefresh (_In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf)
{
  if (Pa == 0u || Buf == NULL || (ULONG64)InterlockedCompareExchange64(&RkgDispDpSurfPa, 0, 0) != Pa) {
    return;
  }
  if (Buf->Layout != RKG_DISP_LAYOUT_LINEAR && Buf->Layout != RKG_DISP_LAYOUT_AFBC) {
    RkgDispDpSurfNote(0u, 0u, 0u, 0u, 0u, 0u);
    return;
  }
  RkgDispDpSurfNote(Pa, Buf->Layout, Buf->Format, Buf->BufW, Buf->BufH, Buf->Pitch);
}

uint32_t
RkgDispFlipDpSurface (uint64_t Pa, uint32_t *Layout, uint32_t *Format, uint32_t *BufW, uint32_t *BufH,
                      uint32_t *Pitch)
{
  LONG     Before;
  LONG     After;
  ULONG64  RecPa;
  uint32_t L;
  uint32_t F;
  uint32_t W;
  uint32_t H;
  uint32_t P;

  if (Layout != NULL) {
    *Layout = 0u;
  }
  if (Format != NULL) {
    *Format = 0u;
  }
  if (BufW != NULL) {
    *BufW = 0u;
  }
  if (BufH != NULL) {
    *BufH = 0u;
  }
  if (Pitch != NULL) {
    *Pitch = 0u;
  }
  if (Pa == 0u || Layout == NULL || Format == NULL || BufW == NULL || BufH == NULL || Pitch == NULL) {
    return 0u;
  }
  Before = InterlockedCompareExchange(&RkgDispDpSurfSeq, 0, 0);
  L = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfLayout, 0, 0);
  F = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfFormat, 0, 0);
  W = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfBufW, 0, 0);
  H = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfBufH, 0, 0);
  P = (uint32_t)InterlockedCompareExchange(&RkgDispDpSurfPitch, 0, 0);
  RecPa = (ULONG64)InterlockedCompareExchange64(&RkgDispDpSurfPa, 0, 0);
  After = InterlockedCompareExchange(&RkgDispDpSurfSeq, 0, 0);
  if ((Before & 1) != 0 || Before != After || RecPa != Pa) {
    return 0u;
  }
  *Layout = L;
  *Format = F;
  *BufW = W;
  *BufH = H;
  *Pitch = P;
  return 1u;
}

// 目标 2 这一刻在出的线路编码与窗口 CSC：编码取 DpWire 记录（点亮按它配 VP0 与 DP0，RkgDispDpWireOf 写；记录无效时
// 按 RGB），CSC 取目标 2 的输出色彩空间（RkgDispCalcYuvCsc）。与点亮取的是同一份规则。
// 翻页在 DIRQL、记录写在 PASSIVE 的换模式与电源请求里，三项一律按原子读取（与 RkgDispFlipDpSurface 读同一条记录的
// 方式相同），不持 Disp->Lock。
static VOID
RkgDispFlipDpWireNow (_In_ PRKG_DISP Disp, _Out_ uint32_t *Encoding, _Out_ uint32_t *Csc)
{
  LONG Valid = InterlockedCompareExchange((volatile LONG *)&Disp->DpWire.Valid, 0, 0);
  LONG Enc   = InterlockedCompareExchange((volatile LONG *)&Disp->DpWire.Encoding, 0, 0);
  LONG Cs    = InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_TGT_DP].SetTimingColorSpace, 0, 0);

  *Encoding = (Valid != 0) ? (uint32_t)Enc : RKG_DISP_WIRE_RGB;
  *Csc = RkgDispCalcYuvCsc((uint32_t)Cs);
}

// 一次写组：CLUSTER0 的整张窗口表（线性 13 笔或 AFBC 20 笔）与 4 笔混合级，再一笔 CFG_DONE（提交值不在数组里）。
#define RKG_DISP_DP_CL_WRITES   (RKG_DISP_MPO_CL_AFBC_WRITES + RKG_DISP_MPO_MIX_COUNT)

// CLUSTER0 的桌面窗口写表与混合级。窗口表由 dispout_mpo_calc.c 的两个纯函数排（与两个 HDMI 口的桌面窗口同一处）：
// 布局为 AFBC 时 20 笔、几何与 AFBC 解码按 RkgDispCalcDeskAfbcGeom 填，线性时 13 笔、几何按 RkgDispCalcDeskLinearGeom
// 填；窗口编号、读通道号与电源核对都按 CLUSTER0。排好之后再经 RkgDispCalcDeskClCtrl1 核 WIN_CTRL1 的隔行取位，
// 再按目标 2 记录的编码与色彩空间把 R2Y（bit9）与 CSC（[11:10]）并进 WIN_CTRL0 那一笔（RkgDispCalcWinTableYuv，
// 与点亮同一份规则；RGB 时两位清 0）。
// 回笔数（含混合级），0 = 参数不合格；Why 写出字段、取值与要求（拒绝行要写出这些）。
// 任意 IRQL，不拿锁。
static uint32_t
RkgDispFlipDpTable (_In_ PRKG_DISP Disp, _In_ const RKG_DISP_WIN_GEOM *Geom, _In_ uint32_t Layout,
                    _In_ uint32_t Format, _In_ uint32_t BufW, _In_ uint32_t BufH, _In_ ULONG64 Pa,
                    _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max, _Out_writes_(WhyLen) PCHAR Why,
                    _In_ size_t WhyLen)
{
  RKG_DISP_MPO_CL_IN        ClIn;
  RKG_DISP_MPO_CL_PLAN      ClPlan;
  RKG_DISP_MPO_CL_AFBC_IN   AfIn;
  RKG_DISP_MPO_CL_AFBC_PLAN AfPlan;
  RKG_DISP_MPO_ALPHA_CFG    Cfg;
  RKG_DISP_WRITE_WHY        Field;
  uint32_t                  V[RKG_DISP_MPO_MIX_COUNT];
  uint32_t                  Bus = 0u;
  uint32_t                  Yrgb = 0u;
  uint32_t                  Uv = 0u;
  uint32_t                  Enc;
  uint32_t                  Csc;
  uint32_t                  R;
  uint32_t                  N;
  uint32_t                  I;

  if (Out == NULL || Max < RKG_DISP_DP_CL_WRITES) {
    (VOID)RtlStringCbPrintfA(Why, WhyLen, "the write group holds %lu write(s), for %u write(s)", (ULONG)Max,
                             (UINT)RKG_DISP_DP_CL_WRITES);
    return 0;
  }
  // 读通道号按同一张表取：CLUSTER0 在总线 0、2/3。
  if (RkgDispCalcMpoWinIds(RKG_DISP_WIN_CLUSTER0, &Bus, &Yrgb, &Uv) == 0u) {
    (VOID)RtlStringCbPrintfA(Why, WhyLen, "cluster0 (window %u) is not in the axi read id table",
                             (UINT)RKG_DISP_WIN_CLUSTER0);
    return 0;
  }
  if (Layout == RKG_DISP_LAYOUT_AFBC) {
    // 隔行取的档位由几何带来（RkgDispCalcDeskAfbcGeom 取 Geom->Plan.Skip），这里不另传：目标 2 的窗口只按 1:1 写，
    // 几何由 RkgDispCalcGeomIdentity 造、档位恒为不隔行取，而隔行取只在竖向缩小 2 倍以上出现。
    RtlZeroMemory(&AfIn, sizeof(AfIn));
    AfIn.Window = RKG_DISP_WIN_CLUSTER0;
    AfIn.Format = Format;
    AfIn.YrgbId = Yrgb;
    AfIn.UvId = Uv;
    (VOID)RkgDispCalcDeskAfbcGeom(Geom, BufW, BufH, &AfIn);
    AfIn.Pa = Pa;
    AfIn.SysStatus0 = RkgDispReadSysStatus0(Disp);
    R = RkgDispCalcMpoClusterAfbcWrites(&AfIn, &AfPlan);
    if (R != RKG_DISP_MPO_CL_OK) {
      RkgDispCalcMpoClWhy(R, NULL, &AfIn, &Field);
      (VOID)RtlStringCbPrintfA(Why, WhyLen, "the cluster0 afbc table was rejected: %s = 0x%llx (%llu), needs %s",
                               (Field.Field != NULL) ? Field.Field : "unknown", (ULONGLONG)Field.Value,
                               (ULONGLONG)Field.Value, (Field.Need != NULL) ? Field.Need : "");
      return 0;
    }
    N = AfPlan.Writes;
    if (N == 0u || N > Max) {
      (VOID)RtlStringCbPrintfA(Why, WhyLen, "the cluster0 afbc table has %lu write(s), the group holds %lu",
                               (ULONG)N, (ULONG)Max);
      return 0;
    }
    for (I = 0u; I < N; I++) {
      Out[I] = AfPlan.W[I];
    }
  } else {
    RtlZeroMemory(&ClIn, sizeof(ClIn));
    ClIn.Window = RKG_DISP_WIN_CLUSTER0;
    ClIn.Format = Format;
    ClIn.YrgbId = Yrgb;
    ClIn.UvId = Uv;
    (VOID)RkgDispCalcDeskLinearGeom(Geom, &ClIn);
    ClIn.Pa = Pa;
    ClIn.SysStatus0 = RkgDispReadSysStatus0(Disp);
    R = RkgDispCalcMpoClusterOpenWrites(&ClIn, &ClPlan);
    if (R != RKG_DISP_MPO_CL_OK) {
      RkgDispCalcMpoClWhy(R, &ClIn, NULL, &Field);
      (VOID)RtlStringCbPrintfA(Why, WhyLen, "the cluster0 linear table was rejected: %s = 0x%llx (%llu), needs %s",
                               (Field.Field != NULL) ? Field.Field : "unknown", (ULONGLONG)Field.Value,
                               (ULONGLONG)Field.Value, (Field.Need != NULL) ? Field.Need : "");
      return 0;
    }
    N = ClPlan.Writes;
    if (N == 0u || N > Max) {
      (VOID)RtlStringCbPrintfA(Why, WhyLen, "the cluster0 linear table has %lu write(s), the group holds %lu",
                               (ULONG)N, (ULONG)Max);
      return 0;
    }
    for (I = 0u; I < N; I++) {
      Out[I] = ClPlan.W[I];
    }
  }
  (VOID)RkgDispCalcDeskClCtrl1(Out, N, RKG_DISP_WIN_CLUSTER0);
  // 转换位随这张表写：点亮只在送过扫描地址时写过窗口（dispout_vop2.c 的 RkgDispDpLightUp），首帧翻页这一笔是窗口
  // 与转换位第一次写成的地方，之后每帧写同值。
  RkgDispFlipDpWireNow(Disp, &Enc, &Csc);
  (VOID)RkgDispCalcWinTableYuv(Out, N, RKG_DISP_WIN_CLUSTER0, Enc, Csc);
  // 混合级：单窗口模式下 win0 是目标、win1 是全 0 的源，目标的像素 Alpha 原样往主混合器传。取值与别的 Cluster
  // 窗口同一份（RkgDispCalcMpoAlpha）。
  Cfg.SrcPremul = 0u;
  Cfg.DstPremul = 0u;
  Cfg.SrcPixelAlpha = 0u;
  Cfg.DstPixelAlpha = 1u;
  Cfg.SrcGlobal = 0u;
  Cfg.DstGlobal = 0xFFFFu;
  if (RkgDispCalcMpoAlpha(&Cfg, V) == 0u) {
    (VOID)RtlStringCbPrintfA(Why, WhyLen, "the cluster0 mixer values were rejected");
    return 0;
  }
  for (I = 0u; I < RKG_DISP_MPO_MIX_COUNT; I++) {
    Out[N].Off = RKG_DISP_MPO_CLMIX_BASE + I * 4u;
    Out[N].Mask = RKG_DISP_LAYER_ANY;
    Out[N].Val = V[I];
    N++;
  }
  if (Disp->Tgt[RKG_DISP_TGT_DP].Feed < RKG_DISP_SRC_COUNT &&
      InterlockedCompareExchange(&Disp->SrcHidden[Disp->Tgt[RKG_DISP_TGT_DP].Feed], 0, 0) != 0) {
    (VOID)RkgDispCalcWinTableHide(Out, N, RKG_DISP_WIN_CLUSTER0);
  }
  return N;
}

// 复制到目标 2 的两个原因各只写第一次日志（bit0 = 布局既不是线性也不是 AFBC，bit1 = 窗口表被拒绝）。
static volatile LONG RkgDispDpCopyWarnSeen;
// 复制到目标 2 因源尺寸与目标 2 的模式不同而不写 CLUSTER0 的次数：第一次与之后每 1024 次写一行，其余只计数。
static volatile LONG RkgDispDpCopySizeSkip;

// 复制到目标 2：源 0/1 的翻页在目标 2 由本源提供像素且已点亮时，按这块分配写 CLUSTER0 的窗口与混合级并发 VP0 的
// CFG_DONE。窗口表与源 2 的翻页同一张（AFBC 20 笔、线性 13 笔），缓冲描述也记进点亮用的同一份记录。
// Buf 必须是本源本帧自己的分配描述（布局取本帧分配的布局）；两个口各选的 DeskBuf 不能拿来用：那里的布局只在本帧
// 为那个口写整张表时才有效，其余时候是线性的初值。
// 返回 TRUE = 写成；FALSE = 这一笔不归目标 2、源尺寸与目标 2 的模式不同（只能 1:1 写），或窗口写不成（原因只写
// 第一次）。Pa 是本源本帧的扫描地址：vop_mmu 就绪时它已经是光圈的 IOVA，未就绪时是第 2 段换算出的物理地址；
// 两种情形都原样写进 CLUSTER0 的窗口，本函数不另换地址。
// 任意 IRQL（每帧翻页在 DIRQL、模式切换在 PASSIVE），不拿锁、不分配。
static BOOLEAN
RkgDispFlipDpCopy (PRKG_DISP Disp, ULONG Source, ULONG64 Pa, const RKG_DISP_DESK_BUF *Buf, uint32_t Width,
                   uint32_t Height)
{
  RKG_DISP_WIN_GEOM   Geom;
  RKG_DISP_WIN_WRITE  W[RKG_DISP_DP_CL_WRITES];
  RKG_DISP_SCALE_PLAN Plan;
  uint32_t            N;
  LONG                Prev;
  BOOLEAN             GateIn = FALSE;
  CHAR                Why[224];

  if (Disp == NULL || Buf == NULL || Disp->Tgt[RKG_DISP_TGT_DP].Feed != Source || Disp->DpAppliedValid == 0) {
    return FALSE;
  }
  // CLUSTER0 在复制时只按 1:1 写（几何取源模式的宽高，RkgDispCalcGeomIdentity），VP0 的有效区是目标 2 点亮的模式。
  // 源尺寸与目标 2 的模式不同（例如源经缩放送到某个 HDMI 口）时 1:1 的窗口填不满或超出有效区：不写 CLUSTER0，
  // 目标 2 停在上一帧。判据与目标 2 路径的缩放核对同一个函数（不经缩放器的路径只接受同尺寸的 Identity）。
  if (RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_NONE, Width, Height,
                           (uint32_t)Disp->DpApplied.HDisplay, (uint32_t)Disp->DpApplied.VDisplay, &Plan,
                           NULL) != RKG_DISP_PATH_SCALE_OK) {
    LONG Nth = InterlockedIncrement(&RkgDispDpCopySizeSkip);

    if (Nth == 1 || (Nth % 1024) == 0) {
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu copied to target 2 (#%ld of this kind): cluster0 not written: the "
             "source size %lux%lu differs from the target 2 mode %lux%lu (%s); cluster0 is only written 1:1, pa "
             "%016llx", Source, Nth, (ULONG)Width, (ULONG)Height, (ULONG)Disp->DpApplied.HDisplay,
             (ULONG)Disp->DpApplied.VDisplay, RkgDispCalcScaleName(Plan.Result), (ULONGLONG)Pa);
    }
    return FALSE;
  }
  if (Buf->Layout != RKG_DISP_LAYOUT_LINEAR && Buf->Layout != RKG_DISP_LAYOUT_AFBC) {
    Prev = InterlockedOr(&RkgDispDpCopyWarnSeen, 1);
    if ((Prev & 1) == 0) {
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu copied to target 2: layout %lu is neither linear nor afbc; cluster0 "
             "not written (pa %016llx, %lux%lu pitch %lu format %lu)", Source, (ULONG)Buf->Layout, (ULONGLONG)Pa,
             (ULONG)Buf->Width, (ULONG)Buf->Height, (ULONG)Buf->Pitch, (ULONG)Buf->Format);
    }
    return FALSE;
  }
  // 先记描述再排表：点亮按扫描地址取回，与源 2 的翻页同一份记录、同一个口径。
  RkgDispDpSurfNote(Pa, Buf->Layout, Buf->Format, Buf->BufW, Buf->BufH, Buf->Pitch);
  RkgDispCalcGeomIdentity(Width, Height, Buf->Pitch, &Geom);
  N = RkgDispFlipDpTable(Disp, &Geom, Buf->Layout, Buf->Format, Buf->BufW, Buf->BufH, Pa, W, RKG_DISP_DP_CL_WRITES,
                         Why, sizeof(Why));
  if (N == 0u) {
    Prev = InterlockedOr(&RkgDispDpCopyWarnSeen, 2);
    if ((Prev & 2) == 0) {
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu copied to target 2: cluster0 window for pa %016llx rejected: %s",
             Source, (ULONGLONG)Pa, Why);
    }
    return FALSE;
  }
  // 进入翻页门之后再核一次目标仍由本源提供画面、模式仍生效且没有复位：拆除段关门并排干之后才动 CLUSTER0/VP0，
  // 门内的这一段因此不可能与关窗、待机或接口位收尾交错。门关着时只不写目标 2，两个 HDMI 口仍然出图。
  GateIn = RkgDispDpFlipGateEnter(Disp);
  if (!GateIn || Disp->Tgt[RKG_DISP_TGT_DP].Feed != Source || Disp->DpAppliedValid == 0 ||
      InterlockedCompareExchange(&Disp->ResetHold, 0, 0) != 0) {
    if (GateIn != FALSE) {
      RkgDispDpFlipGateLeave(Disp);
    }
    return FALSE;
  }
  KeMemoryBarrier();
  RkgDispVop2WriteTable(Disp, W, N);
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_CFG_DONE_VP0);
  RkgDispDpFlipGateLeave(Disp);
  // 目标 2 可能只有这一个源在出帧：按目标 2 的状态收尾一次 VP0 的 FS_FIELD（与源 2 的翻页相同）。
  RkgDispIrqVp0OnDemand(Disp);
  return TRUE;
}

// 源 2 的一次翻页。与两个口的每帧路径同一组判定次序：目标就绪 → 段号 → 段存在 → 模式可用 → 模式能直接扫 →
// 地址换算 → 地址核对 → 分配记录（读不到不核、照原路径写）。写出之后记账、开 VP0 的 FS_FIELD 并写日志。
// 任意 IRQL（每帧翻页在 DIRQL、模式切换在 PASSIVE），不拿锁、不分配、不写日志以外的等待。
static NTSTATUS
RkgDispFlipDp (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Source, ULONG Segment, ULONG64 Addr, ULONG64 PresentId,
               const DXGKARG_SETVIDPNSOURCEADDRESS *Set, RKG_DISP_MPO_CALL *Call)
{
  PRKG_DISP_SOURCE    Src = &Disp->Src[Source];
  RKG_DISP_MODE       Mode;
  RKG_DISP_MODE_DESC  Desc;
  RKG_DISP_FLIP_ALLOC Alloc;
  RKG_DISP_DFLIP_MODE DfMode;
  RKG_DISP_WIN_GEOM   Geom;
  RKG_DISP_WIN_WRITE  W[RKG_DISP_DP_CL_WRITES];
  RKG_VOPMMU_PLAN     ApPlan;                          // 光圈的 IOVA 规划（建表之后只读）
  RKG_DISP_AP_CHK     Ap;                              // 就绪时的地址核对入参
  ULONG               MmuReady;                        // 1 = vop_mmu 就绪：段地址是光圈的 IOVA
  uint32_t            Form = RKG_SEG_FORM_NONE;
  uint32_t            Layout = RKG_DISP_LAYOUT_LINEAR;
  uint32_t            Format;
  uint32_t            Pitch;
  uint32_t            BufW;
  uint32_t            BufH;
  uint32_t            N;
  uint64_t            Pa = 0;
  uint64_t            Span;
  uint64_t            ScanLen;
  uint32_t            Rej;
  uint32_t            DfReason;
  uint32_t            Class = RKG_DISP_FLIP_CLASS_OTHER;
  uint32_t            NoRecordCause = RKG_DISP_FLIP_NOREC_FOREIGN;
  BOOLEAN             NoRecord = FALSE;
  BOOLEAN             GateIn = FALSE;
  LONG                CommitSeq;
  LONG                Seq;
  CHAR                Why[224];
  NTSTATUS            QueryStatus;

  if ((Src->TargetMask & RKG_DISP_TGT_BIT_DP) == 0u) {
    // 源 2 不在拓扑里（提交尚未记上，或目标 2 被摘出）：不写窗口，写出用来判断的两样。
    Seq = InterlockedIncrement(&RkgDispFlipSeq);
    GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
           RKG_DISP_LOG_FLIP " source %lu flip ignored: no target to write (source target mask 0x%lx recorded by "
           "commit #%ld)", Source, Src->TargetMask, InterlockedCompareExchange(&Src->CommitSeq, 0, 0));
    return STATUS_SUCCESS;
  }
  // 复位进行中（Disp->ResetHold = 1）按主路径同一规则：只把地址记进已扫、代报完成，不写寄存器。这时整张 CLUSTER0
  // 表也不能写：使能位写 1 会把停口刚关的窗口又打开，与停 IOMMU 的次序冲突。
  if (InterlockedCompareExchange(&Disp->ResetHold, 0, 0) != 0) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

    B.PortReady = 0u;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr, "display reset in progress", B, Call);
  }
  MmuReady = RkgVopMmuReady();
  RtlZeroMemory(&Ap, sizeof(Ap));
  RtlZeroMemory(&ApPlan, sizeof(ApPlan));
  CommitSeq = InterlockedCompareExchange(&Src->CommitSeq, 0, 0);
  Mode = Src->Mode;
  // 目标 2 先就绪：VP0 在点亮（DpAppliedValid）之前没有时序，写 CLUSTER0 只是给一个不出图的窗口换地址。
  if (Disp->DpAppliedValid == 0) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);
    NTSTATUS                St;

    B.PortReady = 0u;
    St = RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr, "target 2 is not lit yet", B, Call);
    // 地址已记成本源的扫描记录：目标 2 的复位关窗标记按"只记地址"处置，随后提交时点亮按这个地址开窗。
    RkgDispFlipDpTdrDesk(Disp, Source, FALSE, 0u);
    return St;
  }
  if (Segment != RkgDispCalcFlipSeg(MmuReady)) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

    B.SegmentIsScanout = 0u;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr,
                                   (MmuReady != 0u) ? "primary segment is not the aperture segment (1)"
                                                    : "primary segment is not the scanout segment (2)",
                                   B, Call);
  }
  if (MmuReady == 0u) {
    // 退役连续块之后光圈是唯一可扫描段；vop_mmu 未就绪时光圈不可用，这次翻页拒绝并写原因（对象、字段、取值）。
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

    B.SegPresent = 0u;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr,
                                   "vop_mmu not ready: aperture segment unavailable, this surface cannot be scanned",
                                   B, Call);
  }
  Span = RkgDispCalcFlipSpan(Mode.Width, Mode.Height, Mode.Pitch);
  if (Span == 0) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

    B.Span = 0u;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr, RkgDispFlipWhy(RKG_DISP_FLIP_REJ_MODE), B, Call);
  }
  Desc.Width = Mode.Width;
  Desc.Height = Mode.Height;
  Desc.Pitch = Mode.Pitch;
  Desc.Format = Mode.Format;
  if (RkgDispCalcDirectFlipMode(&Desc) == 0) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);
    NTSTATUS                St;

    B.ModeOk = 0u;
    St = RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr, RkgDispFlipWhy(RKG_DISP_FLIP_REJ_FORMAT), B, Call);
    if (RkgDispFlipRejectSeq <= RKG_DISP_FLIP_LOG_FIRST) {
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu mode %lux%lu pitch %lu fmt %lu cannot be scanned directly", Source,
             Mode.Width, Mode.Height, Mode.Pitch, Mode.Format);
    }
    return St;
  }
  // 就绪之后与两个 HDMI 口同一套：段地址是光圈的 IOVA，按光圈核对；未就绪时按第 2 段的旧口径换算。
  if (MmuReady != 0u) {
    if (RkgVopMmuTablePlan(&ApPlan) == 0 || ApPlan.ApertureBase == 0u) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

      RkgDispFlipApNote(Source, 4u, Addr, Span, 0, 0);
      B.ConvertOk = 0u;
      return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr,
                                     "vop_mmu is ready but its page table is not built", B, Call);
    }
    Ap.Segment = Segment;
    Ap.Base = ApPlan.ApertureBase;
    Ap.Size = ApPlan.ApertureSize;
    Ap.Addr = Addr;
    Ap.Len = Span;
    Rej = RkgDispCalcApCheck(&Ap, &Form);
    if (Rej != RKG_DISP_AP_OK) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

      RkgDispFlipApNote(Source, Rej, Addr, Span, ApPlan.ApertureBase, ApPlan.ApertureSize);
      B.ConvertOk = 0u;
      return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr,
                                     (Rej == RKG_DISP_AP_FORM)
                                         ? "segment address is the segment-offset form (2): below the aperture base"
                                         : "surface is outside the aperture segment",
                                     B, Call);
    }
    // 首页与末页的表项：撤下之后它们指向 VidMm 的哑页，这时写扫描地址会扫到哑页内容。
    Rej = RkgVopMmuScanCheck(Addr, Span);
    if (Rej != RKG_VOPMMU_SCAN_OK) {
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, 0, PresentId);

      B.ConvertOk = 0u;
      return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr,
                                     RkgDispFlipScanWhy(Source, Rej, Addr, Span, ApPlan.ApertureBase,
                                                        ApPlan.ApertureSize),
                                     B, Call);
    }
    Pa = Addr;
  }
  // 分配记录：取真实布局、行距、格式与分配宽高。读不到时按提交模式、线性（与两个口同一规则）。布局只收线性与
  // AFBC：CLUSTER0 的窗口与两个 HDMI 口的桌面窗口共用 dispout_mpo_calc.c 的两张表，AFBC 缓冲在这里按 AFBC 表写。
  Format = (uint32_t)Mode.Format;
  Pitch = (uint32_t)Mode.Pitch;
  BufW = (uint32_t)Mode.Width;
  BufH = (uint32_t)Mode.Height;
  QueryStatus = RkgAllocQueryFlip(Set->hAllocation, Dev, &Alloc);
  if (!NT_SUCCESS(QueryStatus) || Alloc.Width == 0 || Alloc.Height == 0 || Alloc.Pitch == 0 || Alloc.Format == 0) {
    LONG Prev;

    NoRecord = TRUE;
    InterlockedIncrement(&Disp->FlipNoRecord);
    NoRecordCause = (QueryStatus == STATUS_DELETE_PENDING) ? RKG_DISP_FLIP_NOREC_GONE
                    : (Set->hAllocation == NULL) ? RKG_DISP_FLIP_NOREC_EMPTY
                    : NT_SUCCESS(QueryStatus) ? RKG_DISP_FLIP_NOREC_UNFILLED
                                              : RKG_DISP_FLIP_NOREC_FOREIGN;
    Prev = InterlockedOr(&Disp->FlipNoRecordSeen, (LONG)(1u << NoRecordCause));
    if ((Prev & (LONG)(1u << NoRecordCause)) == 0) {
      GpuLog('W', RKG_DISP_LOG_FLIP " source %lu allocation record not usable (%s): handle %p; not checked, the flip "
             "continues on the normal path", Source, RkgDispFlipNoRecordWhy(NoRecordCause), Set->hAllocation);
    }
  } else {
    Class = RkgDispCalcFlipClass(Alloc.StdType, Alloc.PrivFlags, Alloc.Surf);
    switch (Class) {
      case RKG_DISP_FLIP_CLASS_MAIN:
        InterlockedIncrement(&Disp->FlipMain);
        break;
      case RKG_DISP_FLIP_CLASS_DISPLAYABLE:
        InterlockedIncrement(&Disp->FlipDisplayable);
        break;
      default:
        InterlockedIncrement(&Disp->FlipOther);
        break;
    }
    DfMode.Width = Mode.Width;
    DfMode.Height = Mode.Height;
    DfMode.Pitch = Mode.Pitch;
    DfMode.Format = Mode.Format;
    DfMode.Rotation = Mode.Rotation;
    DfReason = RkgDispCalcDirectFlipAlloc(&DfMode, &Alloc, Class, RKG_DISP_WIN_CLUSTER0);
    if (DfReason != RKG_DISP_DFLIP_R_OK || (Alloc.Layout != RKG_DISP_LAYOUT_LINEAR &&
                                           Alloc.Layout != RKG_DISP_LAYOUT_AFBC)) {
      // 记录与提交模式不兼容，或布局既不是线性也不是 AFBC：不写硬件、把这笔地址记成已扫，系统按它推进翻页项
      // （与两个口的降级同一处置），日志写出原因、布局、格式、宽高与行距。
      RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, Pa, PresentId);

      (VOID)RtlStringCbPrintfA(Why, sizeof(Why),
                               "target 2 scans a linear or afbc 32-bit window: layout %lu format %lu %lux%lu pitch "
                               "%lu (%s)", (ULONG)Alloc.Layout, (ULONG)Alloc.Format, (ULONG)Alloc.Width,
                               (ULONG)Alloc.Height, (ULONG)Alloc.Pitch,
                               (DfReason != RKG_DISP_DFLIP_R_OK) ? RkgDispCalcFlipDownReasonName(DfReason)
                                                                 : "the layout is neither linear nor afbc");
      B.WriteOk = 0u;
      B.Wrote = RKG_DISP_FLIP_WROTE_NONE;
      (VOID)RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr, Why, B, Call);
      return STATUS_SUCCESS;
    }
    Layout = (uint32_t)Alloc.Layout;
    Format = (uint32_t)Alloc.Format;
    Pitch = (uint32_t)Alloc.Pitch;
    BufW = (uint32_t)Alloc.Width;
    BufH = (uint32_t)Alloc.Height;
  }
  // 与两个 HDMI 口同一口径：读到分配记录之后按真实 BufW/BufH/Pitch/Layout 重核光圈尾页。这里的不兼容分配在上面
  // 已经拒绝，但 AFBC 即使几何与模式相同，头表加数据区的总长也不是入口按线性模式尺寸估计的 Span。
  ScanLen = RkgDispCalcFlipSpanLayout(BufW, BufH, Pitch, Layout);
  if (MmuReady != 0u) {
    BOOLEAN ScanOk = FALSE;

    QueryStatus = RkgDispFlipAllocScanCheck(Disp, Source, Segment, Addr, PresentId, &ApPlan, Span, ScanLen, &Form,
                                            Call, &ScanOk);
    if (!ScanOk) {
      return QueryStatus;
    }
  }
  // 这块缓冲的描述记下来：点亮 VP0 时按扫描地址取回，按同一份布局与几何写 CLUSTER0 的窗口（没有记录时按线性）。
  RkgDispDpSurfNote(Pa, Layout, Format, BufW, BufH, Pitch);
  // 窗口几何按提交模式 1:1：源矩形等于有效区、目标矩形相同。AFBC 表的行距与超块列数由分配宽（BufW）定，
  // 线性表按这里的行距写 VIR。
  RkgDispCalcGeomIdentity((uint32_t)Mode.Width, (uint32_t)Mode.Height, Pitch, &Geom);
  N = RkgDispFlipDpTable(Disp, &Geom, Layout, Format, BufW, BufH, Pa, W, RKG_DISP_DP_CL_WRITES, Why, sizeof(Why));
  if (N == 0u) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, Pa, PresentId);

    B.WriteOk = 0u;
    B.Wrote = RKG_DISP_FLIP_WROTE_NONE;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr, Why, B, Call);
  }
  // 影子寄存器整组写完再写 VP0 的 CFG_DONE（0x00018001）。这一支与两个口的每帧写点同样在 DIRQL/中断同步里，
  // 中间不会被 ISR 的锁存读到构建了一半的写组。真正的写寄存器段进目标 2 翻页门，并再核一次点亮状态与复位：
  // 拆除段关门并排干之后才动窗口/待机/接口位，门内的写段不会跨过那次拆除。
  GateIn = RkgDispDpFlipGateEnter(Disp);
  if (!GateIn || Disp->DpAppliedValid == 0 || InterlockedCompareExchange(&Disp->ResetHold, 0, 0) != 0) {
    RKG_DISP_FLIP_BRANCH_IN B = RkgDispFlipBranchBase(Disp, Source, Addr, Pa, PresentId);

    if (GateIn != FALSE) {
      RkgDispDpFlipGateLeave(Disp);
    }
    B.PortReady = 0u;
    return RkgDispFlipRefuseBranch(Disp, Source, Segment, Addr, "target 2 flip gate is closed or the mode is gone",
                                   B, Call);
  }
  KeMemoryBarrier();
  RkgDispVop2WriteTable(Disp, W, N);
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_CFG_DONE_VP0);
  RkgDispDpFlipGateLeave(Disp);
  RkgDispFlipPend(Disp, Source, CommitSeq, PresentId, Pa);
  // 整张表已按可见状态写使能位：目标 2 的复位关窗标记清掉（复位之后第一次时写一行）。
  RkgDispFlipDpTdrDesk(Disp, Source, TRUE, Pa);
  InterlockedIncrement((volatile LONG *)&Disp->FlipCount);
  // 翻页诊断记一条（开关 Parameters\FlipTrace）：源 2 与两个口同一条记录，层 0、窗口 CLUSTER0，地址写进窗口的 PA。
  // 目标 2 只出帧、没有别的口时，这条是 0xE03 翻页环里唯一能看出源 2 每帧翻到哪一笔的记录。
  RkgDispFlipTraceRecord(Disp, Source, 0u, RKG_DISP_WIN_CLUSTER0, Class, &Alloc, Set->hAllocation, Pa,
                         Set->ContextCount, (Set->Flags.IndependentFlipExclusive != 0) ? 1u : 0u, 0u,
                         (NoRecord != FALSE) ? 1u : 0u, 0u);
  // 目标 2 是唯一在出帧的源时没有别的口的 DPC 会来开 VP0 的 FS_FIELD：这里按目标 2 的状态收尾一次。
  RkgDispIrqVp0OnDemand(Disp);
  Seq = InterlockedIncrement(&RkgDispFlipSeq);
  // 翻页的这一行带 CLUSTER0 写完之后的读回：两个使能位（WIN_CTRL0 与 CLUSTER_CTRL 的 bit0）与 YRGB_MST。
  // 使能位按可见状态随整张表写进，地址即这一笔写下的扫描地址——第一笔带地址的翻页之后两者都应与写入一致
  //（影子值，随下一帧生效）。
  {
    RKG_DISP_LAYER_WIN Flw;
    ULONG              FEn0 = 0u;
    ULONG              FEn1 = 0u;
    ULONG              FMst = 0u;

    if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Flw) != 0u) {
      FEn0 = (ULONG)RkgDispVop2ReadReg(Disp, Flw.Offset + RKG_DISP_MPO_CL_CTRL0_OFF) & RKG_DISP_MPO_CL_ENABLE;
      FEn1 = (ULONG)RkgDispVop2ReadReg(Disp, Flw.Offset + RKG_DISP_MPO_CL_CTRL_OFF) & RKG_DISP_MPO_CL_ENABLE;
      FMst = (ULONG)RkgDispVop2ReadReg(Disp, Flw.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF);
    }
    GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
           RKG_DISP_LOG_FLIP " source %lu flip issued on target 2: segment %lu addr %016llx -> pa %016llx form %lu alloc "
           "%p class %s commit #%ld present id %llu, cluster0 %lux%lu pitch %lu format %lu layout %s, %lu write(s) and the "
           "vp0 cfg_done (waits for the vp0 frame start), cluster0 readback enable 0x%lx/0x%lx yrgb_mst 0x%08lx",
           Source, Segment, Addr, (ULONGLONG)Pa, (ULONG)Form,
           Set->hAllocation, RkgDispCalcFlipClassName(Class), CommitSeq, PresentId, (ULONG)Mode.Width, (ULONG)Mode.Height,
           (ULONG)Pitch, (ULONG)Format, (Layout == RKG_DISP_LAYOUT_AFBC) ? "afbc" : "linear", (ULONG)N, FEn0, FEn1, FMst);
  }
  return STATUS_SUCCESS;
}

// 一笔翻页写完扫描地址与 CFG_DONE 之后，按本源接的每个目标各判一次帧长引擎：复制时两个口各自按其链路与时序判，
// 目标 2 也按目标号进同一套判据。没就绪的口由引擎自己跳过。第 1 版的普通翻页与多平面翻页都没有"不撕裂立即翻页"
// 这一位，因此只可能退出可变模式或按这一笔的呈现时长固定帧长。
static VOID
RkgDispVrrFlipTargets (PRKG_DISP Disp, ULONG Source, BOOLEAN NoTear, ULONG Duration)
{
  ULONG Mask;
  ULONG Target;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Mask = RkgDispCalcFlipTargets((uint32_t)Disp->Src[Source].TargetMask);
  for (Target = 0; Target < RKG_DISP_VRR_TARGETS; Target++) {
    if ((Mask & RKG_DISP_PORT_BIT(Target)) == 0u) {
      continue;
    }
    RkgDispVrrOnFlip(Disp, Target, NoTear, (uint32_t)Duration);
  }
}

// 普通的设扫描地址：没有平面编号，按地址报完成。
NTSTATUS APIENTRY
RkgDispSetVidPnSourceAddress (IN_CONST_HANDLE hAdapter,
                              IN_CONST_PDXGKARG_SETVIDPNSOURCEADDRESS pSetVidPnSourceAddress)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  NTSTATUS    St;

  // 硬件翻转队列：第 1 版的翻页不带目标时刻与编号，系统此时重建这一源的翻页状态。队列在本源清空、每项记已取消
  // （系统保证模式切换与第 1 版翻页之前队列已空，这一条只防系统之外的情形）。
  if (hAdapter != NULL && pSetVidPnSourceAddress != NULL) {
    RkgDispHwfqFlush(Dev->Disp, (ULONG)pSetVidPnSourceAddress->VidPnSourceId, TRUE, RKG_DISP_HWFQ_FLUSH_SCAN_V1);
  }
  St = RkgDispFlipApply(Dev, pSetVidPnSourceAddress, 0, NULL, NULL,
                        RkgDispFlipS3dFlags(pSetVidPnSourceAddress->Flags.FlipStereo,
                                            pSetVidPnSourceAddress->Flags.FlipStereoTemporaryMono,
                                            pSetVidPnSourceAddress->Flags.FlipStereoPreferRight));
  // 这次的寄存器与 CFG_DONE 都写完了（普通翻页会关掉本口开着的叠加窗口，关窗记录要随它发布）。
  if (Dev != NULL && pSetVidPnSourceAddress != NULL) {
    // 地址与总行数提交在同一段里决定：这一笔是"没有不撕裂位"的翻页，可拉长的口据此退出可变模式或按呈现时长
    // 固定帧长（第 1 版的参数结构带 Duration）。
    RkgDispVrrFlipTargets(Dev->Disp, (ULONG)pSetVidPnSourceAddress->VidPnSourceId, FALSE,
                          (ULONG)pSetVidPnSourceAddress->Duration);
    RkgDispMpoPublish(Dev->Disp, (ULONG)pSetVidPnSourceAddress->VidPnSourceId);
  }
  return St;
}

// ---- 多平面翻页的完成上报（DPC 用） -----------------------------------------------------------------------------------
// 带多平面标志的翻页项只认 CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2：dxgmms2 按图层号取通知里的 PresentId，与翻页项里
// 这个图层的编号比，相等才完成（转储里卡住的翻页项要的是图层 0、编号 10，驱动报的 CRTC_VSYNC 被直接判为不匹配）。
// 每次垂直同步都报现在扫的这一帧的编号：编号没变的通知不完成新的翻页，与按地址报时重复报同一地址一样。
// GpuFrequency 与 GpuClockCounter 填 0：本驱动不在垂直同步时刻取 GPU 时钟。系统把 GpuClockCounter 记作这次垂直同步的
// GPU 时钟，只用于统计，不参与完成判定（dxgmms2 的比对只看目标号与各图层的 PresentId）。
#define RKG_DISP_MPO_VSYNC_LOG_EVERY 3600   // 之后每 3600 次通知（60 Hz 约一分钟）写一行合计

// 每填完一张通知调一次（DPC）：记下本源这张通知里各层的编号与时刻（0xE03 末尾那一块，gpudiag disp 的 mpo vsync 行），
// 再看各层有没有第 3 版翻页收下已过 500 ms、还没报出的编号，有就写一行（判据 RkgDispCalcMpoWaitLate）：系统的翻页队列
// 约 2 秒等不到完成就进超时恢复，这一行先写出源、层、编号、等了多久与驱动这一层的记录。适配器没报多平面叠加时
// 什么都不做：那时第 3 版翻页没有要报的编号。Item 为空、Count 为 0 表示这一张按地址报。
static VOID
RkgDispMpoVsyncWatch (PRKG_DISP Disp, ULONG Source, uint32_t Kind, const RKG_DISP_MPO_VSYNC_ITEM *Item, ULONG Count)
{
  RKG_DISP_MPO_WAIT_IN W;
  ULONG64              Rep[RKG_DISP_MPO_MAX_PLANES];
  ULONG64              Now;
  ULONG64              Pend;
  ULONG64              Scan;
  ULONG                Layer;
  ULONG                i;
  uint32_t             Ms;
  BOOLEAN              Changed = FALSE;
  LONG                 Nth;
  CHAR                 PendTxt[24];

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Disp->MpoCapsOn == 0) {
    return;
  }
  // 类型 18 的完成按各层的日志下标比对，不再按编号：这里不更新编号记录，也不计"收下未报"（日志行有它自己的
  // 计数与统计行）。回到类型 10 的配置时记录会重新跟进。
  if (Kind == RKG_DISP_VSYNC_MPO3) {
    return;
  }
  RtlZeroMemory(Rep, sizeof(Rep));
  for (i = 0; Item != NULL && i < Count; i++) {
    if (Item[i].Layer < RKG_DISP_MPO_MAX_PLANES) {
      Rep[Item[i].Layer] = Item[i].PresentId;
    }
  }
  Now = GpuNow100ns();
  for (Layer = 0; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    if ((ULONG64)InterlockedExchange64((volatile LONG64 *)&Disp->MpoRepId[Source][Layer], (LONG64)Rep[Layer]) !=
        Rep[Layer]) {
      Changed = TRUE;
    }
    if (Rep[Layer] != 0u) {
      Disp->MpoDoneId[Source][Layer] = Rep[Layer];
    }
  }
  InterlockedExchange(&Disp->MpoRepKind[Source], (LONG)Kind);
  InterlockedExchange64((volatile LONG64 *)&Disp->MpoRepT[Source], (LONG64)Now);
  if (Changed) {
    InterlockedExchange64((volatile LONG64 *)&Disp->MpoRepChangeT[Source], (LONG64)Now);
  }
  for (Layer = 0; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    // 收下的一侧先写时刻再写编号：先读编号、再读时刻、再读一次编号，两次编号相同才用；读到的时刻只会比编号那一次晚，
    // 最坏晚一帧才写等待行，不会早写。
    W.AccId = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->MpoAccId[Source][Layer], 0, 0);
    W.AccT = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->MpoAccT[Source][Layer], 0, 0);
    if ((ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->MpoAccId[Source][Layer], 0, 0) != W.AccId) {
      continue;                                // 这一刻又收下了一次：下一张通知再看
    }
    W.DoneId = Disp->MpoDoneId[Source][Layer];
    W.WarnedId = Disp->MpoWarnedId[Source][Layer];
    W.Now = Now;
    W.LastLogT = Disp->MpoWaitLogT[Source];
    if (RkgDispCalcMpoWaitLate(&W, &Ms) == 0u) {
      continue;
    }
    Disp->MpoWarnedId[Source][Layer] = W.AccId;
    Disp->MpoWaitLogT[Source] = Now;
    Nth = InterlockedIncrement(&Disp->MpoWaitLines[Source]);
    // 驱动这一层的记录：待生效的一笔里这一层的编号（没提这一层时写 -，关掉的层后面加 closed）、待生效那一笔的写组序号
    // 与本源已发布的序号，以及已生效的一笔里这一层的编号
    Pend = (Layer == 0u)
               ? (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].PendingPresentId, 0, 0)
               : (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->MpoPendId[Source][Layer], 0, 0);
    Scan = (Layer == 0u)
               ? (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].ScanPresentId, 0, 0)
               : (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->MpoScanId[Source][Layer], 0, 0);
    if ((InterlockedCompareExchange(&Disp->MpoPendLayers[Source], 0, 0) & (1L << Layer)) == 0) {
      (VOID)RtlStringCbCopyA(PendTxt, sizeof(PendTxt), "-");
    } else {
      (VOID)RtlStringCbPrintfA(PendTxt, sizeof(PendTxt), "%llu%s", Pend,
                               ((InterlockedCompareExchange(&Disp->MpoPendClosed[Source], 0, 0) & (1L << Layer)) != 0)
                                   ? " closed" : "");
    }
    GpuLog('W', "disp.mpo: source %lu layer %lu present id %llu was handed over %lu ms ago and is not reported yet; "
           "last reported on this layer %llu, last report %s (layer 0 %llu, layer 1 %llu, layer 2 %llu); driver record "
           "pending %s (commit tag %ld, published %ld) scanned %llu (wait line #%ld)", Source, Layer, W.AccId, (ULONG)Ms,
           W.DoneId, (Kind == RKG_DISP_VSYNC_MPO2) ? "CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2" : "CRTC_VSYNC", Rep[0],
           Rep[1], Rep[2], PendTxt, InterlockedCompareExchange(&Disp->MpoFlipTag[Source], 0, 0),
           InterlockedCompareExchange(&Disp->MpoCommitSeq[Source], 0, 0), Scan, Nth);
  }
}

_Use_decl_annotations_
VOID
RkgDispVsyncFill (PRKG_DISP Disp, ULONG Source, ULONG Target, ULONG64 Pa, const RKG_DISP_MPO_SET *Scan, uint32_t Kind,
                  BOOLEAN Notify, DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data, DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 *Info,
                  RKG_DISP_HWFQ_INFO3 *Info3)
{
  RKG_DISP_MPO_VSYNC_IN   In;
  RKG_DISP_MPO_VSYNC_ITEM Item[RKG_DISP_MPO_MAX_PLANES];
  ULONG64                 PresentId = Scan->Id[0];
  ULONG                   Count;
  ULONG                   i;
  LONG                    Nth;

  RtlZeroMemory(Data, sizeof(*Data));
  RtlZeroMemory(Info, sizeof(*Info));
  UNREFERENCED_PARAMETER(Info3);             // 低档不编类型 18 的那一支
  UNREFERENCED_PARAMETER(Notify);            // 低档一律上报，这一项不用
  // 报目标 0 时顺带看一眼待写描述有没有超过 2 秒还没写成（每份描述只写一行 W，不写寄存器）。
  // 每个口顺带补一行"描述的整张表已由翻页写成"或"第二个口的描述迟迟没写成"（RkgDispFlipDeskWatch）。
  if (Target == RKG_DISP_PORT0) {
    RkgDispFlipPort0Watch(Disp, Source);
  }
  RkgDispFlipDeskWatch(Disp, Target);
  RkgDispFlipTdrDeskWatch(Disp, Target);
#if RKG_DDI_LEVEL >= 30
  if (Kind == RKG_DISP_VSYNC_MPO3) {
    ULONG   Idx[RKG_DISP_MPO_MAX_PLANES];
    ULONG64 Tgt[RKG_HWFQ_LAYERS];
    ULONG   Layer;
    LONG    Held;

    // 本源有日志缓冲的每一层一项 {层号, 下一条要写的下标}。下标在中断同步里读（与 ISR 的写入互斥）；没给缓冲的
    // 层不占一项（系统不会为它等日志）。项数不超过 RKG_DISP_MPO_MAX_PLANES。
    RtlZeroMemory(Idx, sizeof(Idx));
    RtlZeroMemory(Info3, sizeof(*Info3) * RKG_DISP_MPO_MAX_PLANES);
    Count = 0u;
    for (Layer = 0; Layer < RKG_DISP_MPO_MAX_PLANES && Layer < RKG_HWFQ_LAYERS; Layer++) {
      if (RkgDispHwfqLogBuf(Disp, Source, Layer) == FALSE) {
        continue;
      }
      Idx[Layer] = RkgDispHwfqLogIndex(Disp, Source, Layer);
      Info3[Count].LayerIndex = Layer;
      Info3[Count].FirstFreeFlipQueueLogEntryIndex = Idx[Layer];
      Count++;
    }
    if (Count == 0u) {
      // 判类型时已经要求至少一层有缓冲：缓冲在这两步之间被释放时退回按地址报，不凭空造一张空表给系统。
      Data->InterruptType = DXGK_INTERRUPT_CRTC_VSYNC;
      Data->CrtcVsync.VidPnTargetId = Target;
      Data->CrtcVsync.PhysicalAddress.QuadPart = (LONGLONG)Pa;
      return;
    }
    Data->InterruptType = DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3;
    Data->CrtcVsyncWithMultiPlaneOverlay3.VidPnTargetId = Target;
    // PhysicalAdapterMask 为 0（没有有效位，不置）；GPU 的两个时钟不取，与第 2 版相同。
    Data->CrtcVsyncWithMultiPlaneOverlay3.PhysicalAdapterMask = 0u;
    Data->CrtcVsyncWithMultiPlaneOverlay3.MultiPlaneOverlayVsyncInfoCount = Count;
    Data->CrtcVsyncWithMultiPlaneOverlay3.pMultiPlaneOverlayVsyncInfo = Info3;
    Data->CrtcVsyncWithMultiPlaneOverlay3.GpuFrequency = 0u;
    Data->CrtcVsyncWithMultiPlaneOverlay3.GpuClockCounter = 0u;
    Nth = InterlockedIncrement(&Disp->MpoVsyncReports);
    if (Notify == FALSE) {
      // 调用方这一次不调 RkgNotifyInterrupt（FS_FIELD 关着，或三层的中断目标都是 UINT64_MAX）：写一次原因（源、
      // 目标、FS_FIELD、各层的中断目标与已生效编号），此后仅计数。
      Held = InterlockedIncrement(&RkgDispMpoVsync3Held);
      if (Held == 1) {
        for (Layer = 0; Layer < RKG_HWFQ_LAYERS; Layer++) {
          Tgt[Layer] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Hwfq.Layer[Source][Layer].Target,
                                                            0, 0);
        }
        GpuLog('I', RKG_DISP_LOG_IRQ " source %lu target %lu: CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3 not reported "
               "(fs field %s; interrupt target layer 0 %llu, layer 1 %llu, layer 2 %llu, where 0x%016llx is no "
               "target; present id layer 0 %llu, layer 1 %llu, layer 2 %llu); %ld not reported so far, this reason "
               "is logged once",
               Source, Target,
               ((InterlockedCompareExchange((volatile LONG *)&Disp->IrqEnable, 0, 0) & RKG_DISP_VOP2_INT_FS_FIELD) != 0u)
                   ? "on" : "off",
               Tgt[0], Tgt[1], Tgt[2], (ULONGLONG)RKG_HWFQ_TARGET_NONE, (ULONGLONG)Scan->Id[0], (ULONGLONG)Scan->Id[1],
               (ULONGLONG)Scan->Id[2], Held);
      }
      return;
    }
    if (InterlockedIncrement(&Disp->MpoVsyncLogged) <= RKG_DISP_FLIP_LOG_FIRST) {
      GpuLog('I', RKG_DISP_LOG_IRQ " source %lu target %lu flip queue log: %lu layer(s) reported as "
             "CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3 (write index layer 0 %lu, layer 1 %lu, layer 2 %lu, "
             "source present id %llu; report #%ld)", Source, Target, Count, Idx[0], Idx[1], Idx[2], PresentId, Nth);
    }
    return;
  }
#endif
  if (Kind != RKG_DISP_VSYNC_MPO2) {
    Data->InterruptType = DXGK_INTERRUPT_CRTC_VSYNC;
    Data->CrtcVsync.VidPnTargetId = Target;
    Data->CrtcVsync.PhysicalAddress.QuadPart = (LONGLONG)Pa;
    RkgDispMpoVsyncWatch(Disp, Source, RKG_DISP_VSYNC_CRTC, NULL, 0);
    return;
  }
  // 已生效的一笔里编号非 0 的每一层各一项（层号与编号）：各层来自同一笔（调用方按 MpoScanGen 读的一份），开着的层
  // 与这一笔关掉、带了编号的层都在里面；没开过、或已被后一笔去掉的层编号是 0，不占一项。
  // In.MaxPlanes 按常量 RKG_DISP_MPO_MAX_PLANES（3）给，不取适配器报的 MaxOverlayPlanes：qai.c 报的 MpoMax 不超过它。
  // Info 至少要能放这么多项（dispout_irq.c 的两处都是数组），改常量要连 dispout_mpo.h 一起改。
  RtlZeroMemory(&In, sizeof(In));
  In.CapsOn = (uint32_t)Disp->MpoCapsOn;
  In.MaxPlanes = RKG_DISP_MPO_MAX_PLANES;
  for (i = 0; i < RKG_DISP_MPO_MAX_PLANES; i++) {
    In.Id[i] = Scan->Id[i];
  }
  Count = RkgDispCalcMpoVsyncPlanes(&In, Item, RKG_DISP_MPO_MAX_PLANES);
  if (Count == 0u) {
    // 一层编号都没有（判类型时已经排除了这一种）：退回按地址报，不凭空造一张空表给系统。
    Data->InterruptType = DXGK_INTERRUPT_CRTC_VSYNC;
    Data->CrtcVsync.VidPnTargetId = Target;
    Data->CrtcVsync.PhysicalAddress.QuadPart = (LONGLONG)Pa;
    RkgDispMpoVsyncWatch(Disp, Source, RKG_DISP_VSYNC_CRTC, NULL, 0);
    return;
  }
  if (Count > 1u) {
    RtlZeroMemory(&Info[1], sizeof(*Info) * (Count - 1u));
  }
  for (i = 0; i < Count; i++) {
    Info[i].LayerIndex = Item[i].Layer;
    Info[i].PresentId = Item[i].PresentId;
  }
  Data->InterruptType = DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2;
  Data->CrtcVsyncWithMultiPlaneOverlay2.VidPnTargetId = Target;
  Data->CrtcVsyncWithMultiPlaneOverlay2.MultiPlaneOverlayVsyncInfoCount = Count;
  Data->CrtcVsyncWithMultiPlaneOverlay2.pMultiPlaneOverlayVsyncInfo = Info;
  RkgDispMpoVsyncWatch(Disp, Source, RKG_DISP_VSYNC_MPO2, Item, Count);
  Nth = InterlockedIncrement(&Disp->MpoVsyncReports);
  // 日志只写编号变了的前 8 次（开发板判据看"多平面翻页与它的完成上报"），之后约每分钟一行合计。
  // 只有 DPC 走这里；DPC 万一并发，最多多写或少写一行，不影响上报。
  if (Source < RKG_DISP_SRC_COUNT && Disp->MpoVsyncLastId[Source] != PresentId) {
    Disp->MpoVsyncLastId[Source] = PresentId;
    if (InterlockedIncrement(&Disp->MpoVsyncLogged) <= RKG_DISP_FLIP_LOG_FIRST) {
      if (Count > 1u) {
        GpuLog('I', RKG_DISP_LOG_IRQ " source %lu target %lu plane flip done: layer 0 present id %llu, pa %016llx; "
               "reported as CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 (%lu plane(s): layer %lu present id %llu, report #%ld)",
               Source, Target, PresentId, Pa, Count, Item[1].Layer, Item[1].PresentId, Nth);
      } else {
        GpuLog('I', RKG_DISP_LOG_IRQ " source %lu target %lu plane flip done: layer 0 present id %llu, pa %016llx; "
               "reported as CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 (report #%ld)", Source, Target, PresentId, Pa, Nth);
      }
    }
  }
  if ((Nth % RKG_DISP_MPO_VSYNC_LOG_EVERY) == 0) {
    GpuLog('I', RKG_DISP_LOG_IRQ " %ld plane vsync reports so far (CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2; source %lu "
           "target %lu present id %llu)", Nth, Source, Target, PresentId);
  }
}

// ---- GetScanLine ---------------------------------------------------------------------------------------------------
// 读出这个目标像素的 VP 的当前扫描行：目标 0、1 是同号的 HDMI 口（VP2、VP1），目标 2（DP）是 VP0。目标号只收已向
// 系统报告的目标（开关 DpPort = 0 时没有目标 2，按参数错拒绝）。按 VP 在扫的是哪种扫描分两条路：
//   隔行：读 VOP2 的行计数 dsp_vcnt（SYS_CTRL_STATUS<VP> 的 [28:16]）。它数的是整帧，即两场合计、
//     范围 0～VTOTAL−1；按整帧总行数取模，落在有效行之后算消隐（纯函数 RkgDispCalcScanLineVcnt，dispout_calc.c）。
//     为什么隔行不按时间估算：一场只有整帧的一半时间，估算会把行号算快一倍。
//   逐行：按时间估算。本口最近一次垂直同步之后过了多少、占一帧的几分之几就是行计数（纯函数 RkgDispCalcScanLine，
//     dispout_calc.c），不是有效区内的行号。
// 一条时序的总行数取本口 VP 正在扫的那组时序的 VTOTAL（只读）；逐行的估算还要一帧的长度，取本口实测的相邻两次
// 垂直同步间隔（ISR 每口一份），与本口实际出的刷新率一致；有效区的起始行与行数取同一组时序的 DSP_VACT_ST_END
// （只读），隔行还要 DSP_VACT_ST_END_F1 的起始行（第二场）。
// 总行数与有效行数都是目标时序的：源经路径缩放铺到目标上时（源 1080 行、目标 2160 行），报的行号按目标的 2160 行。
// 相位（行计数 0 落在哪一行）已由手册与内核驱动定下：0 是帧首，即场同步脉冲的起点，不是消隐起点、也不是第一个
// 有效行；第一个有效行是 dsp_vact_st（DSP_VACT_ST_END 高半字），所以行号 = 计数 − dsp_vact_st，帧首到有效区起点
// 之间的场同步与后肩算消隐。依据与逐条出处写在 RkgDispCalcScanLineVcnt 的注释里（TRM 的垂直时序图与 Linux 的
// vop2 对这几个寄存器的写法一致，FS_FIELD 被 Linux 当成帧首中断）。1080p60 的实测读回 0x00290461 即 dsp_vact_st
// = 41：帧首那一行的估算行号比第一有效行早 41 行，改前一直按第 0 行报。
// 与 SetVidPnSourceAddress 同样的 IRQL 口径：不拿锁、不分配、不写日志（失败时限频），可在 DISPATCH/DIRQL 调。
// 行计数在 SYS_CTRL_STATUS0～3 的 [28:16]（dsp_vcnt0～3）；寄存器头里第 0 格记作 SYS_STATUS0，按 VP 号隔 4 字节。
#define RKG_DISP_SCAN_VCNT_SHIFT 16u
#define RKG_DISP_SCAN_VCNT_MASK  0x1FFFu
NTSTATUS APIENTRY
RkgDispGetScanLine (IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_GETSCANLINE pGetScanLine)
{
  PGPU_DEVICE            Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP              Disp;
  RKG_DISP_SCAN_DESC     Scan;
  RKG_DISP_SCAN_VCNT_VIEW ScanView;
  ULONG                  Target;
  ULONG                  Port;
  ULONG                  Vp;
  ULONG                  VtTotal;
  uint32_t               Interlaced;
  uint32_t               Ready;
  uint32_t               Reported;
  ULONG64                Qpc;
  uint32_t               Vcnt;
  uint32_t               VcntLog;
  uint32_t               VactStEnd;
  uint32_t               VactStEndF1;
  uint32_t               ActiveStart;
  uint32_t               Line = 0;
  uint32_t               InBlank = 0;
  LONG                   Seq;

  if (Dev == NULL || pGetScanLine == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_GETSCANLINE);
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    // 挂表仅在 GpuDisplay = 1 时发生；运行中把开关置为 0 时返回 STATUS_NOT_IMPLEMENTED，不访问记录与计数。
    return STATUS_NOT_IMPLEMENTED;
  }
  Target = (ULONG)pGetScanLine->VidPnTargetId;
  // 已向系统报告的目标位图（与 QueryChildRelations 同源）。只读开关定下的 PortMask，任意 IRQL 可读。
  Reported = 0u;
  for (Port = 0; Port < RKG_DISP_TGT_COUNT; Port++) {
    if (RkgDispTargetValid(Disp, Port)) {
      Reported |= 1u << Port;
    }
  }
  Ready = RkgDispCalcScanTarget((uint32_t)Target, Reported,
                                (Disp->Vop2 != NULL && RkgDispCalcScanAddrUsable(Disp->FwScanPa) != 0) ? 1u : 0u,
                                (Disp->Vop2 != NULL && RkgDispVpLit(Disp, RKG_DISP_PORT1)) ? 1u : 0u,
                                (Disp->Vop2 != NULL && Disp->DpAppliedValid != 0) ? 1u : 0u);
  if (Ready != RKG_DISP_SCAN_TGT_OK) {
    Seq = InterlockedIncrement(&RkgDispScanFailSeq);
    if (Ready == RKG_DISP_SCAN_TGT_BAD) {
      GpuLog(Seq <= RKG_DISP_SCAN_LOG_FIRST ? 'W' : 'D',
             RKG_DISP_LOG_FLIP " scanline rejected (#%ld): target %lu is not a reported target (reported target mask "
             "0x%lx)", Seq, Target, (ULONG)Reported);
      return STATUS_INVALID_PARAMETER;
    }
    GpuLog(Seq <= RKG_DISP_SCAN_LOG_FIRST ? 'W' : 'D',
           RKG_DISP_LOG_FLIP " scanline not available (#%ld): target %lu, %s", Seq, Target,
           (Target == RKG_DISP_PORT0) ? "the first port was not taken over (firmware scan address not usable)"
           : ((Target == RKG_DISP_PORT1) ? "the second port is not lit"
                                         : "the dp target is not lit (vp0 has no applied mode)"));
    return STATUS_DEVICE_NOT_READY;
  }
  // Port 是数组下标：PortVsync100ns、PortPeriod100ns、Vrr 与日志序号都按目标号定长，目标 2 取 VP0。
  Port = Target;

  Vp = (Target == RKG_DISP_TGT_DP) ? RKG_DISP_VP0 : RkgDispPortHw[Port].Vp;
  // 总行数与有效行数都读本口 VP 正在扫的那组时序（只读）：VTOTAL 的低半字是场同步结束行，估算只用高半字的总行数；
  // 有效行数由场有效区的起止行算，起始行同时是行号换算的相位（行计数的 0 是帧首，见上）。两者都不取源的提交模式：
  // 源与目标的行数在路径缩放时不同。
  // 换模式的写组正在提交时可能读到新旧各一个字：纯函数拒有效行为 0 与有效行多于总行数，其余按读到的值估算。
  Interlaced = ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)) & RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE) != 0)
                   ? 1u : 0u;
  VtTotal = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp));
  Scan.TotalLines = RkgDispCalcVtTotal(VtTotal);
  VactStEnd = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_VACT_ST_END(Vp));
  Scan.ActiveLines = RkgDispCalcScanActive(VactStEnd, Interlaced);
  ActiveStart = RkgDispCalcScanActiveStart(VactStEnd);
  Scan.Vsync100ns = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PortVsync100ns[Port], 0, 0);
  Scan.Period100ns = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PortPeriod100ns[Port], 0, 0);
  Scan.Now100ns = KeQueryInterruptTimePrecise(&Qpc);
  if (Interlaced != 0u) {
    // 隔行：本口在输出隔行时序时按行计数报，不用时间估算（一场只有半帧的时间）。
    // 两场各有一个有效区：第一场从 dsp_vact_st 起，第二场从 DSP_VACT_ST_END_F1 的高半字起（VOP2 自己写的，等于
    // 总行数的一半 + dsp_vact_st + 1）。第二场那笔读不到（高低半字相等、或起点不在第一场之后）时纯函数按没有可报
    // 的行处理，这里照旧报 DEVICE_NOT_READY 而不是编一个行号。
    Vcnt = (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0 + (4u * Vp)) >> RKG_DISP_SCAN_VCNT_SHIFT) &
           RKG_DISP_SCAN_VCNT_MASK;
    VactStEndF1 = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_VACT_ST_END_F1(Vp));
    ScanView.TotalLines = Scan.TotalLines;
    ScanView.ActiveStart = ActiveStart;
    ScanView.ActiveLines = Scan.ActiveLines;
    ScanView.Field1Start = RkgDispCalcScanActiveStart(VactStEndF1);
    ScanView.FieldLines = ((VactStEndF1 & RKG_DISP_VOP2_VP_VS_END_MASK) > ScanView.Field1Start)
                              ? ((VactStEndF1 & RKG_DISP_VOP2_VP_VS_END_MASK) - ScanView.Field1Start)
                              : 0u;
    if (RkgDispCalcScanLineVcnt(&ScanView, Vcnt, &Line, &InBlank) == 0) {
      Seq = InterlockedIncrement(&RkgDispScanFailSeq);
      GpuLog(Seq <= RKG_DISP_SCAN_LOG_FIRST ? 'W' : 'D',
             RKG_DISP_LOG_FLIP " scanline not available (#%ld): target %lu vp %lu interlaced vcnt %lu total lines %lu "
             "active lines %lu field1 start %lu field lines %lu", Seq, Target, Vp, Vcnt, Scan.TotalLines,
             Scan.ActiveLines, ScanView.Field1Start, ScanView.FieldLines);
      return STATUS_DEVICE_NOT_READY;          // 寄存器里还没有时序（有效行为 0）或行数自相矛盾
    }
  } else if (Disp->Vrr[Port].Mode != RKG_VRR_MODE_NOMINAL) {
    // 可变模式与固定模式下帧长每帧不同，按时间估算的行号会错：读硬件行计数，再按场有效区起始行换算。
    // 读两次不成立时取最后一次读数（RkgDispVrrReadLine 已按连读规则重读过），只在这一行完全不可用时拒。
    (VOID)RkgDispVrrReadLine(Disp, (uint32_t)Port, &Vcnt);
    if (RkgVrrCalcScanLine(Vcnt, (uint32_t)Disp->Vrr[Port].VactSt, Scan.ActiveLines, &Line, &InBlank) == 0) {
      Seq = InterlockedIncrement(&RkgDispScanFailSeq);
      GpuLog(Seq <= RKG_DISP_SCAN_LOG_FIRST ? 'W' : 'D',
             RKG_DISP_LOG_FLIP " scanline not available (#%ld): target %lu vp %lu variable mode vcnt %lu active lines "
             "%lu", Seq, Target, Vp, Vcnt, Scan.ActiveLines);
      return STATUS_DEVICE_NOT_READY;
    }
  } else if (RkgDispCalcScanLine(&Scan, ActiveStart, &Line, &InBlank) == 0) {
    Seq = InterlockedIncrement(&RkgDispScanFailSeq);
    GpuLog(Seq <= RKG_DISP_SCAN_LOG_FIRST ? 'W' : 'D',
           RKG_DISP_LOG_FLIP " scanline not available (#%ld): target %lu vp %lu vsync %016llx period %llu total lines "
           "%lu active lines %lu", Seq, Target, Vp, Scan.Vsync100ns, Scan.Period100ns, Scan.TotalLines, Scan.ActiveLines);
    return STATUS_DEVICE_NOT_READY;            // 还没有同步、帧长不合理、或寄存器里还没有时序
  }

  pGetScanLine->ScanLine = (UINT)Line;
  pGetScanLine->InVerticalBlank = (InBlank != 0) ? TRUE : FALSE;
  if (RkgDispCalcScanLogDue(InterlockedCompareExchange64((volatile LONG64 *)&RkgDispScanLogAt[Port], 0, 0),
                            Scan.Now100ns) != 0u) {
    // 每口按时间限频（RKG_DISP_SCAN_LOG_GAP_MS）：这条路径随时可被调，逐条记会灌满日志。不按调用进程限频——这个 DDI
    // 不在调用方（探针、播放器）的进程上下文里进来，Pid 换不动，而静态量在重启设备时也不清（驱动映像没卸载，只重新
    // 添加设备），于是按进程记会让判据所在这一步的内核日志窗口里一个字节都没有（DSP-SCAN-SLINE 的判据按这一行核总行
    // 数与有效行数，见 docs\display\scanout\scanline\testing.md 的开发板测试）。探针那一步的取样约 3 秒，比间隔长，
    // 本步窗口里必有一行；数值够在开发板上核估算口径（总行数 1125、1080p60）。
    // 相位与当时的行计数一起记：上板只要一次查询就能核相位（行号 + 相位 = 行计数，差几行是这次读比估算晚了一点）。
    InterlockedExchange64((volatile LONG64 *)&RkgDispScanLogAt[Port], (LONG64)Scan.Now100ns);
    VcntLog = (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0 + (4u * Vp)) >> RKG_DISP_SCAN_VCNT_SHIFT) &
              RKG_DISP_SCAN_VCNT_MASK;
    GpuLog('I', RKG_DISP_LOG_FLIP " scanline: target %lu vp %lu line %lu of %lu active (total %lu, vsync period %llu "
           "qpc, vblank %lu, phase %lu vcnt %lu)", Target, Vp, (ULONG)Line, Scan.ActiveLines, Scan.TotalLines,
           Scan.Period100ns, (ULONG)InBlank, ActiveStart, VcntLog);
  }
  return STATUS_SUCCESS;
}

// ---- 多平面叠加的设扫描地址 -----------------------------------------------------------------------------------------
// 系统有两个版本的这一组接口，各走各的路（系统侧的依据见 docs/external/dxgkrnl/flip-vsync.md 的"关平面翻页"）：
//   * 第 1 版 SetVidPnSourceAddressWithMultiPlaneOverlay：dwm 退出与改拓扑时发一次关平面翻页。没挂时包装不判空，
//     蓝屏 0xD1。
//   * 第 3 版 …Overlay3：销毁一块在平面配置里的分配时发（DxgkDestroyAllocation → DisableMPOPlanes）。同样不判空，
//     没挂时蓝屏 0x3B、执行地址 0。
// 适配器报了多平面叠加以后，第 3 版还接每帧翻页：dwm 换桌面时提层 0，应用换叠加平面时可以只提那一层。
//   * 层 0 开着且给了分配：段与地址填进一个等价的每帧翻页参数，连同层 0 的 PresentId 交给翻页本体
//     RkgDispFlipApply。这样核对、写点、返回码与每帧翻页逐项相同，两个版本都不另开写入点；PresentId 留给
//     DPC 报完成（带多平面标志的翻页只认带 PresentId 的垂直同步，见 RkgDispVsyncFill）。
//   * 第 3 版没提层 0（或层 0 关着）而叠加层开着：只写叠加窗口，桌面地址不动（RkgDispMpoOverlayFlip）。
//   * 平面数为 0 或层 0 关着且没有开着的叠加层：不写地址，继续扫上一帧的地址，叠加窗口关掉。系统此时正要拆掉显示，
//     画面停在旧内容可以接受；桌面层地址保留在光圈段上，扫旧地址不会访问到未映射的内存。
//   * 其余（层号越过本口放行的平面数或同层两次、空指针、开着却没有上下文、叠加平面的核对不过）：拒绝，一笔寄存器
//     都不写，经 RkgDispMpoFlipRejectNote 计数并写原因；平面表读得出来时把各层编号记成已扫、返回 STATUS_SUCCESS，
//     由垂直同步报一次完成。读不出来（空表、空平面指针、超过三个平面、源号越界）与没有显示上下文时保留
//     STATUS_INVALID_PARAMETER：没有可报的编号。
// 上下文与每帧翻页相同（中断同步）：不拿锁、不分配，共享量只用 Interlocked*。参数结构放在栈上（约 2 KiB），
// 只填 RkgDispFlipApply 读的四项加平面句柄。
static volatile LONG RkgDispMpoSeq;           // 关平面（不写寄存器）与走通的日志序号（限频）

// 单平面核对（dispout_calc.c 的 RkgDispCalcMpoCheck 与 RkgDispCalcMpo3Check）的拒绝码换成多平面翻页的原因码，
// 两个版本的拒绝计在同一组格子里、写同一种拒绝行。Why 回补充说明。
static uint32_t
RkgDispMpoCheckReason (uint32_t R, PCSTR *Why)
{
  switch (R) {
    case RKG_DISP_MPO_SOURCE:
      *Why = "source is out of range";
      return RKG_DISP_MPO_FL_SOURCE;
    case RKG_DISP_MPO_PLANES:
      *Why = "more than one plane";
      return RKG_DISP_MPO_FL_COUNT;
    case RKG_DISP_MPO_LAYER:
      *Why = "version 1 writes layer 0 only";
      return RKG_DISP_MPO_FL_LAYER;
    case RKG_DISP_MPO_PLANE:
      *Why = "plane list or a plane is null";
      return RKG_DISP_MPO_FL_PARAM;
    case RKG_DISP_MPO_CONTEXT:
      *Why = "the layer 0 plane has no context data with a segment address";
      return RKG_DISP_MPO_FL_CONTEXT;
    default:
      *Why = "plane parameters are not usable";
      return RKG_DISP_MPO_FL_PARAM;
  }
}

// ---- 关平面与平面数变化 ---------------------------------------------------------------------------------------------
// 平面没开（第 1 版与第 3 版的核对都回"没有开着的平面"）或平面数变少（下一帧只报一个平面）时，叠加窗口要关掉。
// 两条入口归一处：没有平面可写的那一路走 RkgDispMpoOffClose（本文件一处，两个版本都经过它），平面数变少的那一路
// 走每帧写点里的 RkgDispMpoClosePort（两个版本的提交都经过那里）。关窗口的两笔与桌面地址同一笔 CFG_DONE 提交。
// 第 3 版翻页自己让出来的窗口不走这里：那一笔由 RkgDispCalcMpoFlipTable 排进翻页的写清单（按窗口，不按层），
// 这一节的两条入口只认"按层关"的记录（MpoFlipWin 与它的有效位 MpoFlipWinOn）。窗口编号 0 是 CLUSTER0 的合法编号，
// 所以"这一层有窗口没有"看有效位，不看编号：CLUSTER0 当第二个口的叠加窗口时按层关窗照样能关它。
// 只在开关非 0、本口有池给的叠加窗口（MpoOverlayWin）、而且适配器上有过两平面提交（MpoFlipCount）时才读一次
// REGION0_CTRL：没有叠加窗口的口每帧一笔不多读、一笔不多写，Mpo = 0 时也一样。
// 门不看 MpoOverlayOn：两平面写点也不看它，按它关门会在叠加窗口的启用标记没置位时把写出去的窗口留下关不掉。
static volatile LONG RkgDispMpoCloseSeq;                         // 关窗口的日志序号（限频，与翻页同一门槛）
static volatile LONG RkgDispMpoCloseSkip[RKG_DISP_PORT_COUNT];   // 每口跳过没关的原因写了几次（只写第一次）

// 本源提供画面的第一个口（只有一个口时就是它）；没有口为这个源提供画面时返回 RKG_DISP_PORT_COUNT。
// 池与叠加窗口按口记，源号与端口号不再同号，所以取池之前先把口找出来。
// 源 2（DP）没有口：它为目标 2 提供画面，桌面窗口是 CLUSTER0、不是池里的窗口，池、叠加窗口与光标都按"没有口"处理。
static ULONG
RkgDispFlipSrcPort (PRKG_DISP Disp, ULONG Source)
{
  ULONG Mask;
  ULONG Port;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Source == RKG_DISP_TGT_DP) {
    return RKG_DISP_PORT_COUNT;
  }
  // 位图本身（就绪位图取全 1）。
  Mask = RkgDispCalcFlipWriteTargets(Disp->Src[Source].TargetMask,
                                     RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Mask & RKG_DISP_PORT_BIT(Port)) != 0) {
      return Port;
    }
  }
  return RKG_DISP_PORT_COUNT;
}

// 本层（层 1 或层 2）的叠加窗口还开着没有：开着时返回 TRUE 并把窗口编号写进 *WinNo、使能位寄存器的现值写进 *Ctrl，
// 否则返回 FALSE（一个寄存器都不写）。窗口从 MpoFlipWin（翻页或关窗写下的"这一层用哪个窗口"）取，有没有窗口看
// MpoFlipWinOn 的位：窗口编号 0 是 CLUSTER0，不能按编号判（按编号判会把"这一层在 CLUSTER0 上开着"读成"这一层没有
// 窗口"，按层关窗就查不到它）。窗口的身份由翻页写表带上，启用那一步只是提前写一遍，不是门。使能位的块内偏移按窗口
// 类别（Esmart 的 REGION0_CTRL 在 +0x10，Cluster 的 WIN_CTRL0 在 +0x00）。跳过时按口写一次原因，之后只计数。
static BOOLEAN
RkgDispMpoCloseWin (PRKG_DISP Disp, ULONG Port, ULONG Layer, uint32_t *WinNo, uint32_t *Ctrl)
{
  RKG_DISP_LAYER_WIN Win;
  ULONG              Source;
  uint32_t           Rec;
  uint32_t           On;
  uint32_t           MstOff;
  uint32_t           CtrlOff;
  uint32_t           Cur;
  LONG               Count;
  PCSTR              Why;

  if (Disp == NULL || WinNo == NULL || Ctrl == NULL || Disp->Mpo == 0 || Port >= RKG_DISP_PORT_COUNT ||
      Layer < 1 || Layer > RKG_DISP_MPO_FLIP_OVERLAYS) {
    return FALSE;
  }
  *WinNo = 0u;
  *Ctrl = 0u;
  // Cluster 域关着（PwrPdOff）时窗口块不读：关的域已核 WIN_EN 为 0；留着的域在开域之前同样不读。按"窗口未开"回报
  // （原因行由 RkgDispPwrWindowBlocked 写一次）。
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return FALSE;
  }
  Source = Disp->Tgt[Port].Feed;
  if (Source >= RKG_DISP_SRC_COUNT) {
    return FALSE;
  }
  On = (uint32_t)InterlockedCompareExchange(&Disp->MpoFlipWinOn[Source], 0, 0);
  Rec = (uint32_t)InterlockedCompareExchange((volatile LONG *)&Disp->MpoFlipWin[Source][Layer], 0, 0);
  if ((On & (1u << Layer)) == 0 || InterlockedCompareExchange((volatile LONG *)&Disp->MpoFlipCount, 0, 0) == 0) {
    // 本口这一层没有翻页写过的窗口（有效位为 0），或还没有任何两平面提交打开过它：一个寄存器都不读，原因按口写第一次。
    Why = ((On & (1u << Layer)) == 0) ? "this layer has no overlay window" : "no two-plane commit on this adapter yet";
    Count = InterlockedIncrement(&RkgDispMpoCloseSkip[Port]);
    if (Count == 1) {
      GpuLog('I', RKG_DISP_LOG_FLIP " mpo port %lu: overlay close skipped (%s), no register read or write (Mpo %lu, "
             "layer %lu, two-plane commits %ld)", Port, Why, Disp->Mpo, Layer,
             InterlockedCompareExchange((volatile LONG *)&Disp->MpoFlipCount, 0, 0));
    }
    return 0;
  }
  if (RkgDispCalcLayerWindow(Rec, &Win) == 0) {
    return FALSE;
  }
  (VOID)RkgDispCalcMpoWinRegs(Rec, &MstOff, &CtrlOff);
  Cur = (uint32_t)RkgDispVop2ReadReg(Disp, Win.Offset + CtrlOff);
  if ((Cur & RKG_DISP_LAYER_WIN_EN) == 0) {
    return FALSE;                              // 已经关着：不必再提交一次
  }
  *WinNo = Rec;                                // 编号可以是 CLUSTER0
  *Ctrl = Cur;
  return TRUE;
}

// 关本口一层的叠加窗口。Commit 非 0 时紧接着发本口 CFG_DONE（没有开着的平面可写，这一路没有桌面地址搭伴）；
// Commit 为 0 时只写窗口，提交由翻页本体紧接的桌面写点（RkgDispIssueDeskTable 或 RkgDispIssueBaseLayout）发，两者同一个帧起点生效。
// 返回 1 = 真的写了。任意 IRQL：不等待、不轮询、不分配。
static ULONG
RkgDispMpoClosePort (PRKG_DISP Disp, ULONG Port, ULONG Source, ULONG Layer, uint32_t WinNo, uint32_t Ctrl,
                     BOOLEAN Commit)
{
  RKG_DISP_MPO_CLOSE_IN In;
  RKG_DISP_MPO_FLIP     Table;
  LONG                  Seq;

  RtlZeroMemory(&In, sizeof(In));
  In.OverWin = WinNo;
  In.OverOn = 1u;                                  // 编号可以是 CLUSTER0：有没有窗口不看编号
  In.Port = (uint32_t)Port;                        // 写点按清单的 Port 判本口：第二口（1）的清单不写就一笔不落地
  In.Ctrl = Ctrl;
  if (RkgDispCalcMpoCloseTable(&In, &Table) == 0u) {
    return 0;                                  // 窗口类别不认识或已经关着：一笔不写
  }
  // 写点与多平面提交同一个：同一张类型、同一个 RkgDispMpoFlipEmit（第 0 笔留位，不记待确认编号）。
  // 先写后记：这一层随后记进待生效的一笔，记成关掉、编号 0，关窗与同一笔的其余写入一起生效，生效后这一层不再报。
  // 第 3 版给关掉的这一层带了编号时，DDI 入口随后把编号补进同一笔（RkgDispMpoCallRecord）。调用方都在中断同步里
  // （DIRQL 的翻页，或 RkgDispMpoCloseRun），写、本口 CFG_DONE 与记账之间不会插进中断的锁存。
  RkgDispMpoFlipEmit(Disp, Port, Source, &Table);
  if (Commit != FALSE) {
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RkgDispPortHw[Port].CfgDone);
  }
  if (Source < RKG_DISP_SRC_COUNT) {
    // 这一层关掉了：记录的有效位清 0（编号 0 是 CLUSTER0，所以"没有窗口"只能靠这一位说）
    InterlockedExchange(&Disp->MpoFlipWin[Source][Layer], (LONG)WinNo);
    (VOID)InterlockedAnd(&Disp->MpoFlipWinOn[Source], (LONG)~(1L << Layer));
    RkgDispMpoPend(Disp, Source, Layer, 0, 0, TRUE);
  }
  Seq = InterlockedIncrement(&RkgDispMpoCloseSeq);
  GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
         RKG_DISP_LOG_FLIP " mpo source %lu port %lu layer %lu: overlay %s closed, ctrl @0x%04lX 0x%08lX -> enable 0 "
         "(%u write(s) at 0x%04lX and 0x%04lX; commit %s)", Source, Port, Layer, RkgDispCalcMpoWinLabel(WinNo),
         (ULONG)Table.W[1].Off, (ULONG)Ctrl, (ULONG)Table.Count, (ULONG)Table.W[1].Off, (ULONG)Table.W[2].Off,
         (Commit != FALSE) ? "sent here (no plane to write)" : "together with the desktop address");
  return 1u;
}

// 第一个口的待写描述记下 2 秒之后仍没有翻页把它写成时写一行 W：窗口停在关着（换模式之后）或旧几何（只换窗口之后）
// 上，日志里要看得出来，并写出最近一笔翻页不写它的原因。垂直同步一直在来，换模式与翻页都可能很久不来，所以挂在
// 垂直同步上报里。每份描述只写一次（Port0WantWarn）。Source 是这一拍上报的源（为第一个口提供画面的那个）：它不可见、又还没有
// 翻页来过时不计时，把 Port0WantQpc 推到这一拍（RkgDispCalcPort0WaitPlan；提交失败报 0xD 之后系统把源置为不可见，
// 模拟拔插、重新提交之前不送翻页），这是本函数唯一改的量。DISPATCH（DPC）：不拿锁、不分配，只读写 Interlocked 量。
_Use_decl_annotations_
static VOID
RkgDispFlipPort0Watch (_Inout_ PRKG_DISP Disp, _In_ ULONG Source)
{
  ULONG64  Now;
  ULONG64  Ms;
  ULONG64  Win;
  uint32_t W = 0u;
  uint32_t H = 0u;
  uint32_t P = 0u;
  uint32_t Hidden;
  uint32_t Plan;
  LONG     Why;
  LONG     Nth;

  if (InterlockedCompareExchange(&Disp->Port0WantDone, 0, 0) != 0 ||
      InterlockedCompareExchange(&Disp->Port0WantWarn, 0, 0) != 0) {
    return;
  }
  Now = GpuNow100ns();
  Ms = RkgDispCalcQpcAgeMs((uint64_t)InterlockedCompareExchange64(&Disp->Port0WantQpc, 0, 0), Now);
  Why = InterlockedCompareExchange(&Disp->Port0WantWhy, 0, 0);
  Hidden = (Source >= RKG_DISP_SRC_COUNT || InterlockedCompareExchange(&Disp->SrcHidden[Source], 0, 0) != 0) ? 1u : 0u;
  Plan = RkgDispCalcPort0WaitPlan(Hidden, (uint32_t)Why, Ms, RKG_DISP_P0WAIT_WARN_MS);
  if (Plan == RKG_DISP_P0WAIT_PAUSE) {
    // 与 RkgDispPort0DeskWant 同时写时两边都是"现在"，谁后写都一样；描述已写成（Done）之后这个量不再有人看。
    InterlockedExchange64(&Disp->Port0WantQpc, (LONG64)Now);
    return;
  }
  if (Plan != RKG_DISP_P0WAIT_WARN) {
    return;                                    // 还没到 2 秒
  }
  if (InterlockedCompareExchange(&Disp->Port0WantWarn, 1, 0) != 0) {
    return;                                    // 另一个 CPU 抢先写了
  }
  Win = (ULONG64)InterlockedCompareExchange64(&Disp->Port0Win, 0, 0);
  (VOID)RkgDispCalcPort0WinUnpack((uint64_t)Win, &W, &H, &P);
  Nth = InterlockedIncrement(&RkgDispFlipWaitWarnSeq);
  GpuLog((Nth <= (LONG)RKG_DISP_FLIP_LOG_FIRST) ? 'W' : 'D',
         RKG_DISP_LOG_FLIP " port 0 window description %lux%lu pitch %lu of commit #%ld not written after %llu ms; the "
         "last flip that skipped it: %s (watch line #%ld)", (ULONG)W, (ULONG)H, (ULONG)P,
         InterlockedCompareExchange(&Disp->Port0WantSeq, 0, 0), Ms,
         (Why == (LONG)RKG_DISP_DESKFLIP_R_OK) ? "no flip arrived" : RkgDispCalcDeskFlipWhyName((uint32_t)Why), Nth);
}

// 每口窗口描述的整张表有没有由翻页写成，在垂直同步 DPC 里补一行（翻页在 DIRQL 写表时 GpuLog 丢弃）：
//   - 写成：每份描述写一行 I，写出描述的提交号、这块缓冲的宽高、行距与布局和桌面窗口；
//   - 第二个口的描述在 DPC 第一次看到它之后 RKG_DISP_P0WAIT_WARN_MS 毫秒仍没写成：写一行 W 与最近一次不写的原因
//     （第一个口的这一行由 RkgDispFlipPort0Watch 写）。
// 判定见 RkgDispCalcDeskTableNote。第二个口没绑桌面时不看（绑定自己写窗口与日志）。DISPATCH（DPC）：不拿锁、不分配，
// 只读写 Interlocked 量；两个 CPU 同时进来时由 InterlockedCompareExchange 保证同一份描述只写一次。
_Use_decl_annotations_
static VOID
RkgDispFlipDeskWatch (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  LONG     Want;
  LONG     Written;
  LONG     Seen;
  LONG64   Now;
  ULONG64  Ms;
  uint32_t Note;
  uint32_t W = 0u;
  uint32_t H = 0u;
  uint32_t P = 0u;

  if (Port >= RKG_DISP_PORT_COUNT || (Port == RKG_DISP_PORT1 && Disp->Port1LayerBound == 0)) {
    return;
  }
  Want = InterlockedCompareExchange((Port == RKG_DISP_PORT0) ? &Disp->Port0WantSeq : &Disp->Port1WantSeq, 0, 0);
  if (Want == 0) {
    return;
  }
  Now = (LONG64)GpuNow100ns();
  Seen = InterlockedCompareExchange(&RkgDispFlipTableSeen[Port], 0, 0);
  if (Seen != Want && InterlockedCompareExchange(&RkgDispFlipTableSeen[Port], Want, Seen) == Seen) {
    InterlockedExchange64(&RkgDispFlipTableSeenQpc[Port], Now);
    InterlockedExchange(&RkgDispFlipTableWarned[Port], 0);
  }
  Written = InterlockedCompareExchange(&RkgDispFlipTableSeq[Port], 0, 0);
  Ms = RkgDispCalcQpcAgeMs((uint64_t)InterlockedCompareExchange64(&RkgDispFlipTableSeenQpc[Port], 0, 0),
                           (uint64_t)Now);
  Note = RkgDispCalcDeskTableNote((int32_t)Want, (int32_t)Written,
                                  (int32_t)InterlockedCompareExchange(&RkgDispFlipTableNoted[Port], 0, 0),
                                  (Port == RKG_DISP_PORT0)
                                      ? 1u
                                      : (uint32_t)InterlockedCompareExchange(&RkgDispFlipTableWarned[Port], 0, 0),
                                  Ms, RKG_DISP_P0WAIT_WARN_MS);
  if (Note == RKG_DISP_DESK_NOTE_WRITTEN) {
    LONG Noted = InterlockedCompareExchange(&RkgDispFlipTableNoted[Port], 0, 0);

    if (InterlockedCompareExchange(&RkgDispFlipTableNoted[Port], Want, Noted) != Noted) {
      return;                                  // 另一个 CPU 抢先写了
    }
    (VOID)RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(&RkgDispFlipTableBuf[Port], 0, 0), &W, &H,
                                    &P);
    GpuLog('I', RKG_DISP_LOG_FLIP " port %lu window description of commit #%ld: the whole window table is written by "
           "a flip (buffer %lux%lu pitch %lu layout %s, desktop window %lu)", Port, Want, (ULONG)W, (ULONG)H, (ULONG)P,
           (InterlockedCompareExchange(&RkgDispFlipTableLayout[Port], 0, 0) == (LONG)RKG_DISP_LAYOUT_AFBC) ? "afbc"
                                                                                                         : "linear",
           Disp->DeskWin[Port]);
  } else if (Note == RKG_DISP_DESK_NOTE_LATE) {
    LONG Why;

    if (InterlockedCompareExchange(&RkgDispFlipTableWarned[Port], 1, 0) != 0) {
      return;
    }
    (VOID)RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(&Disp->Port1Win, 0, 0), &W, &H, &P);
    Why = InterlockedCompareExchange(&RkgDispFlipTableWhy[Port], 0, 0);
    GpuLog('W', RKG_DISP_LOG_FLIP " port %lu window description %lux%lu pitch %lu of commit #%ld not written after "
           "%llu ms (last whole table written for commit #%ld); the last flip that skipped it: %s", Port, (ULONG)W,
           (ULONG)H, (ULONG)P, Want, Ms, Written,
           (Why == (LONG)RKG_DISP_DESKFLIP_R_OK) ? "no flip arrived" : RkgDispCalcDeskFlipWhyName((uint32_t)Why));
  }
}

// 把本源那些口（Only < RKG_DISP_PORT_COUNT 时只关这一个口）上还开着的叠加窗口关掉，每口发一笔 CFG_DONE。调用方在中断
// 同步里（RkgDispMpoCloseRun）。没有开着的平面（平面数 0 或平面没开，第 1 版与第 3 版的核对各回一个）、PASSIVE 的
// 模式切换与源不可见都从这里走。
static VOID
RkgDispMpoOffClose (PRKG_DISP Disp, ULONG Source, ULONG Only)
{
  ULONG    Mask;
  ULONG    Port;
  ULONG    Layer;
  uint32_t WinNo;
  uint32_t Ctrl;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  // 位图本身（就绪位图取全 1）。
  Mask = RkgDispCalcFlipWriteTargets(Disp->Src[Source].TargetMask,
                                     RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Mask & RKG_DISP_PORT_BIT(Port)) == 0 || (Only < RKG_DISP_PORT_COUNT && Port != Only)) {
      continue;
    }
    // 两个叠加层各关一遍（层 1、层 2 各有各的窗口）
    for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
      Ctrl = 0;
      WinNo = 0u;
      if (RkgDispMpoCloseWin(Disp, Port, Layer, &WinNo, &Ctrl) == FALSE) {
        continue;
      }
      (VOID)RkgDispMpoClosePort(Disp, Port, Source, Layer, WinNo, Ctrl, TRUE);
    }
  }
}

typedef struct _RKG_DISP_MPO_SRC_CLOSE {
  PRKG_DISP Disp;
  ULONG     Source;
  ULONG     Port;
} RKG_DISP_MPO_SRC_CLOSE;

static BOOLEAN
RkgDispMpoSourceCloseSync (_In_ PVOID Ctx)
{
  RKG_DISP_MPO_SRC_CLOSE *C = (RKG_DISP_MPO_SRC_CLOSE *)Ctx;

  RkgDispMpoOffClose(C->Disp, C->Source, C->Port);
  return TRUE;
}

// 关本源（Port < RKG_DISP_PORT_COUNT 时只关这一个口）的叠加窗口：写、本口 CFG_DONE 与记账在同一次中断同步里做，
// 与 DIRQL 的翻页和 ISR 的锁存串行（翻页的 CFG_DONE 不能提交写到一半的关窗，ISR 不能把还没写的关窗提前锁存）。
// PASSIVE 时经 RkgDxgkSynchronize 进去；调用方已在中断同步里（DIRQL 的翻页 DDI）或中断没连上（没有并发）时直接做。
static VOID
RkgDispMpoCloseRun (PRKG_DISP Disp, ULONG Source, ULONG Port)
{
  RKG_DISP_MPO_SRC_CLOSE C;
  PGPU_DEVICE            Dev;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  C.Disp = Disp;
  C.Source = Source;
  C.Port = Port;
  Dev = Disp->Owner;
  if (KeGetCurrentIrql() == PASSIVE_LEVEL && Dev != NULL && Dev->IrqConnected &&
      RkgDxgkSynchronize(Dev, RkgDispMpoSourceCloseSync, &C)) {
    return;
  }
  (VOID)RkgDispMpoSourceCloseSync(&C);
}

VOID
RkgDispMpoSourceClose (_Inout_ PRKG_DISP Disp, _In_ ULONG Source)
{
  RkgDispMpoCloseRun(Disp, Source, RKG_DISP_PORT_COUNT);
}

VOID
RkgDispMpoPortClose (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgDispMpoCloseRun(Disp, Disp->Tgt[Port].Feed, Port);
}

typedef struct _RKG_DISP_MPO_ALLOFF_CTX {
  PRKG_DISP               Disp;
  ULONG                   Source;
  uint32_t                Version;
  uint32_t                PlaneCount;
  uint32_t                Layer0Listed;
  uint32_t                RawKind;
  uint32_t                Passive;
  uint32_t                MmuReady;       // 进中断同步之前取一次：RkgVopMmuReady
  uint64_t                ApertureBase;   // 同上：页表规划里的光圈基址与长度（没有规划时两者为 0）
  uint64_t                ApertureSize;
  ULONG64                 PresentId;
  RKG_DISP_MPO_ALLOFF_SUM Sum;            // 各目标的处置与要等自清的目标（WaitMask）
} RKG_DISP_MPO_ALLOFF_CTX;

// 读一个窗口此刻的使能位（任一笔使能位为 1 即算开着）与扫描地址（YRGB_MST；AFBC 时与 HDR_PTR 同值）。只读。
static VOID
RkgDispMpoAllOffDeskRead (_In_ PRKG_DISP Disp, _In_ ULONG Win, _Out_ uint32_t *On, _Out_ uint64_t *Mst)
{
  RKG_DISP_WIN_WRITE En[2];
  RKG_DISP_LAYER_WIN Lw;
  uint32_t           MstOff = 0u;
  uint32_t           CtrlOff = 0u;
  uint32_t           N;
  uint32_t           I;

  *On = 0u;
  *Mst = 0u;
  // Cluster 域关着（PwrPdOff）时窗口块不读：关的域已核 WIN_EN 为 0；留着的域在开域之前同样不读。回报"窗口未开"
  // （原因行由 RkgDispPwrWindowBlocked 写一次）。
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return;
  }
  N = RkgDispCalcPort0LayerEnWrite((uint32_t)Win, 0u, En, 2u);
  for (I = 0u; I < N && I < 2u; I++) {
    if ((RkgDispVop2ReadReg(Disp, En[I].Off) & En[I].Mask) != 0u) {
      *On = 1u;
    }
  }
  if (RkgDispCalcLayerWindow((uint32_t)Win, &Lw) != 0u &&
      RkgDispCalcMpoWinRegs((uint32_t)Win, &MstOff, &CtrlOff) != 0u) {
    *Mst = (uint64_t)RkgDispVop2ReadReg(Disp, Lw.Offset + MstOff);
  }
}

// 把一个目标的处置记进汇总。Bit 是 RKG_DISP_PORT_BIT 或 RKG_DISP_TGT_BIT_DP。
static VOID
RkgDispMpoAllOffSumPut (_Inout_ RKG_DISP_MPO_ALLOFF_SUM *Sum, _In_ uint32_t Bit, _In_ uint32_t Desk, _In_ uint64_t Mst)
{
  if (Desk == RKG_DISP_ALLOFF_DESK_CLOSE) {
    if (Sum->CloseMask == 0u) {
      Sum->CloseMst = Mst;
    }
    Sum->CloseMask |= Bit;
  } else if (Desk == RKG_DISP_ALLOFF_DESK_KEEP) {
    if (Sum->KeepMask == 0u) {
      Sum->KeepMst = Mst;
    }
    Sum->KeepMask |= Bit;
  } else if (Desk == RKG_DISP_ALLOFF_DESK_IDLE) {
    Sum->IdleMask |= Bit;
  }
}

// 平面全关的写寄存器部分，在中断同步里跑。每个接着本源的口：关开着的叠加窗口；桌面窗口按 RkgDispCalcMpoAllOffPlan
// 的判定（扫描地址在光圈之内才关，其余保持开启）。目标 2 的 CLUSTER0 按同一条判定（RkgDispCalcMpoAllOffDesk）。
static BOOLEAN
RkgDispMpoAllOffSync (_In_ PVOID Ctx)
{
  RKG_DISP_MPO_ALLOFF_CTX *C = (RKG_DISP_MPO_ALLOFF_CTX *)Ctx;
  PRKG_DISP                Disp = C->Disp;
  RKG_DISP_MPO_ALLOFF_IN   In;
  RKG_DISP_MPO_ALLOFF_PLAN Plan;
  ULONG                    Mask;
  ULONG                    Port;
  ULONG                    Layer;
  uint32_t                 WinNo;
  uint32_t                 Ctrl;
  uint32_t                 PortReady;
  uint32_t                 VpStandby;
  uint32_t                 DeskOn;
  uint64_t                 DeskMst;
  ULONG                    OvClosed;

  if (Disp == NULL || Disp->Vop2 == NULL || C->Source >= RKG_DISP_SRC_COUNT) {
    return TRUE;
  }
  Mask = RkgDispCalcFlipWriteTargets(Disp->Src[C->Source].TargetMask,
                                     RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Mask & RKG_DISP_PORT_BIT(Port)) == 0) {
      continue;
    }
    if (Port == RKG_DISP_PORT0) {
      // 第一个口走与停扫描、页错误注入同一个纯函数 RkgDispCalcVp2Scanning。就绪那一项只问"已接管且未关停"（待机两项
      // 按 0 传）：待机或无像素时钟时同样要写关窗（写进影子寄存器，口恢复出帧的第一帧就是关着的，处置与改动前逐项
      // 相同）。待机那一项取同一判据的反值：VP2 不在出帧时本口 CFG_DONE 不会自清，等它只会等满轮询预算。
      PortReady = RkgDispCalcVp2Scanning(RkgDispCalcScanAddrUsable(Disp->FwScanPa),
                                         (uint32_t)Disp->PortPowerOff[RKG_DISP_PORT0],
                                         (uint32_t)InterlockedCompareExchange(&Disp->Port0LeftOff, 0, 0), 0u, 0u);
      VpStandby = RkgDispCalcMpoAllOffVpStandby((uint32_t)Port, RkgDispVpScanning(Disp, RkgDispPortHw[Port].Vp), 0u);
    } else {
      PortReady = (RkgDispVpLit(Disp, RKG_DISP_PORT1) && Disp->PortPowerOff[RKG_DISP_PORT1] == 0) ? 1u : 0u;
      VpStandby = RkgDispCalcMpoAllOffVpStandby(
          (uint32_t)Port, 0u, RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[Port].Vp)));
    }
    RkgDispMpoAllOffDeskRead(Disp, Disp->DeskWin[Port], &DeskOn, &DeskMst);
    RtlZeroMemory(&In, sizeof(In));
    In.Version = C->Version;
    In.PlaneCount = C->PlaneCount;
    In.Layer0Listed = C->Layer0Listed;
    In.Layer0On = 0u;
    In.OverlayOnMask = 0u;
    In.UnlistedOpenMask = 0u;
    In.RawKind = C->RawKind;
    In.Port = (uint32_t)Port;
    In.DeskWin = Disp->DeskWin[Port];
    In.PortReady = PortReady;
    In.VpStandby = VpStandby;
    In.Passive = C->Passive;
    In.Layer0PresentId = C->PresentId;
    In.DeskWinOn = DeskOn;
    In.MmuReady = C->MmuReady;
    In.DeskScanAddr = DeskMst;
    In.ApertureBase = C->ApertureBase;
    In.ApertureSize = C->ApertureSize;
    (VOID)RkgDispCalcMpoAllOffPlan(&In, &Plan);
    RkgDispMpoAllOffSumPut(&C->Sum, RKG_DISP_PORT_BIT(Port), Plan.Desk, DeskMst);
    OvClosed = 0u;
    for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
      Ctrl = 0;
      WinNo = 0u;
      if (RkgDispMpoCloseWin(Disp, Port, Layer, &WinNo, &Ctrl) == FALSE) {
        continue;
      }
      OvClosed += RkgDispMpoClosePort(Disp, Port, C->Source, Layer, WinNo, Ctrl, FALSE);
    }
    if (Plan.CloseDesktop != 0u) {
      RkgDispVop2WriteTable(Disp, Plan.DeskWrites, Plan.DeskWriteCount);
      InterlockedIncrement(&Disp->DeskL0Seq[Port]);
      Disp->DeskL0[Port].Valid = 0u;
      InterlockedIncrement(&Disp->DeskL0Seq[Port]);
      InterlockedExchange(&RkgDispDeskPlaneOffClosed[Port], 1);
      RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, Plan.CfgDone);
      if (Plan.WaitCfgDone != 0u) {
        C->Sum.WaitMask |= RKG_DISP_PORT_BIT(Port);
      }
    } else if (OvClosed != 0u) {
      RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RkgDispPortHw[Port].CfgDone);
    }
  }
  if ((Disp->Src[C->Source].TargetMask & RKG_DISP_TGT_BIT_DP) != 0u &&
      Disp->Tgt[RKG_DISP_TGT_DP].Feed == C->Source && Disp->DpAppliedValid != 0) {
    RKG_DISP_WIN_WRITE DpW[2];
    uint32_t           DpN = 0u;
    uint32_t           DpDesk;

    RkgDispMpoAllOffDeskRead(Disp, RKG_DISP_WIN_CLUSTER0, &DeskOn, &DeskMst);
    DpDesk = RkgDispCalcMpoAllOffDesk(DeskOn, 1u, C->MmuReady, DeskMst, C->ApertureBase, C->ApertureSize);
    if (DpDesk == RKG_DISP_ALLOFF_DESK_CLOSE) {
      DpN = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, DpW, 2u);
      if (DpN == 0u) {
        DpDesk = RKG_DISP_ALLOFF_DESK_KEEP;   // 写不出关窗：如实记成保持开启
      }
    }
    RkgDispMpoAllOffSumPut(&C->Sum, RKG_DISP_TGT_BIT_DP, DpDesk, DeskMst);
    if (DpN != 0u) {
      RkgDispVop2WriteTable(Disp, DpW, DpN);
      RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_CFG_DONE_VP0);
      if (C->Passive != 0u &&
          (RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)) & RKG_DISP_VOP2_VP_STANDBY) == 0u) {
        C->Sum.WaitMask |= RKG_DISP_TGT_BIT_DP;
      }
    }
  }
  return TRUE;
}

// 平面全关：取 IOMMU 就绪与光圈规划，再在中断同步里写寄存器（RkgDispMpoAllOffSync）。Sum 回各目标的处置与要等
// 自清的目标；等待本身由 DDI 入口在发布写组之后做（RkgDispMpoAllOffWait），这里不等。
static VOID
RkgDispMpoAllOffRun (_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_MPO_CALL *Call, _In_ uint32_t Layer0Listed,
                     _In_ uint32_t RawKind, _In_ ULONG64 PresentId, _Out_ RKG_DISP_MPO_ALLOFF_SUM *Sum)
{
  RKG_DISP_MPO_ALLOFF_CTX C;
  RKG_VOPMMU_PLAN         ApPlan;
  PGPU_DEVICE             Dev;

  RtlZeroMemory(Sum, sizeof(*Sum));
  if (Disp == NULL || Call == NULL || Call->Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  RtlZeroMemory(&C, sizeof(C));
  C.Disp = Disp;
  C.Source = Call->Source;
  C.Version = Call->Version;
  C.PlaneCount = Call->PlaneCount;
  C.Layer0Listed = Layer0Listed;
  C.RawKind = RawKind;
  C.Passive = (KeGetCurrentIrql() == PASSIVE_LEVEL) ? 1u : 0u;
  C.PresentId = PresentId;
  C.MmuReady = RkgVopMmuReady();
  if (C.MmuReady != 0u && RkgVopMmuTablePlan(&ApPlan) != 0u && ApPlan.ApertureBase != 0u) {
    C.ApertureBase = ApPlan.ApertureBase;
    C.ApertureSize = (uint64_t)ApPlan.ApertureSize;
  }
  Dev = Disp->Owner;
  if (C.Passive == 0u || Dev == NULL || !Dev->IrqConnected || !RkgDxgkSynchronize(Dev, RkgDispMpoAllOffSync, &C)) {
    (VOID)RkgDispMpoAllOffSync(&C);
  }
  *Sum = C.Sum;
}

// PASSIVE 路径下发布写组之后轮询等待各口的关窗 CFG_DONE 自清，保证返回系统前硬件已不再读即将被撤下的主表面缓冲。
static VOID
RkgDispMpoAllOffWait (_Inout_opt_ PRKG_DISP Disp, _In_ ULONG WaitMask)
{
  ULONG Port;
  ULONG Polls = 0;
  ULONG Ms = 0;

  if (Disp == NULL || Disp->Vop2 == NULL || WaitMask == 0u || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((WaitMask & RKG_DISP_PORT_BIT(Port)) != 0u) {
      (VOID)RkgDispVpPollCfgDone(Disp, Port, &Polls, &Ms);
    }
  }
  if ((WaitMask & RKG_DISP_TGT_BIT_DP) != 0u) {
    LARGE_INTEGER Interval;
    ULONG64       Start;
    ULONG64       Now;
    ULONG64       Qpc;

    Interval.QuadPart = -(LONGLONG)(5u * 10000u);
    Start = KeQueryInterruptTimePrecise(&Qpc);
    while ((RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE) & RKG_DISP_VOP2_CFG_DONE_VP0_BIT) != 0u) {
      Now = KeQueryInterruptTimePrecise(&Qpc);
      if (Now - Start >= 100ull * 10000ull) {
        break;
      }
      KeDelayExecutionThread(KernelMode, FALSE, &Interval);
    }
  }
}

// 平面数超过本口放行的平面数：拒绝并写原因（源、平面数与放行数）。探测档（Mpo = 2）的原因是 "probe mode"。
// 计数与拒绝行都经 RkgDispMpoFlipRejectNote，与别的拒绝同一个口径。
static NTSTATUS
RkgDispMpoRejectAllow (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, uint32_t Allow, uint32_t Allowed)
{
  CHAR Why[96];

  (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "%s: this port allows %lu plane(s) with Mpo %lu",
                           RkgDispCalcMpoAllowName(Allow), (ULONG)Allowed, Disp->Mpo);
  return RkgDispMpoFlipRejectNote(Disp, Call, RkgDispFlipSrcPort(Disp, Call->Source), 0, 0,
                                  (Allow == RKG_DISP_MPO_ALLOW_PROBE) ? RKG_DISP_MPO_FL_PROBE : RKG_DISP_MPO_FL_COUNT,
                                  RKG_DISP_MPO_WF_NONE, (int32_t)Call->PlaneCount, Why);
}

// 本口放行的平面数，也是层号的上限：Mpo = 1 放行本口池的平面数，探测档（Mpo = 2）与开关 0 只放行单平面。
// 只在用得上时才读池（读四笔寄存器）：平面数不到 2、开着的平面又都在层 0 的每帧翻页不读（NeedLimit 为 FALSE）。
// 返回 RKG_DISP_MPO_ALLOW_OK 表示平面数放行；Allowed 回本口放行的平面数（不读池时返回 1）。
static uint32_t
RkgDispMpoAllowCheck (PRKG_DISP Disp, ULONG Source, ULONG PlaneCount, BOOLEAN NeedLimit, uint32_t *Allowed)
{
  RKG_DISP_MPO_ALLOW_IN In;
  ULONG                 Port;

  *Allowed = 1u;
  if (PlaneCount <= 1u && !NeedLimit) {
    return RKG_DISP_MPO_ALLOW_OK;
  }
  RtlZeroMemory(&In, sizeof(In));
  In.Planes = PlaneCount;
  In.Mode = Disp->Mpo;
  if (RkgDispCalcMpoMode(Disp->Mpo) == RKG_DISP_MPO_MODE_POOL) {
    Port = RkgDispFlipSrcPort(Disp, Source);
    In.PoolPlanes = (Port < RKG_DISP_PORT_COUNT) ? RkgDispMpoPoolPlanes(Disp, Port) : 0u;
  }
  return RkgDispCalcMpoPlaneAllow(&In, Allowed);
}

// 平面全关的处置行（实现在 dispout_mpo.c）：经日志环由 DPC 写出，按（源，调用分类，处置类别）只写第一次，此后计数。
VOID RkgDispMpoAllOffNote(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_MPO_CALL *Call, _In_ ULONG64 PresentId,
                          _In_ const RKG_DISP_MPO_ALLOFF_SUM *Sum);

// 两个版本共同的处理：按核对结果计数、记日志、把层 0 的段与地址交给每帧翻页的本体。计数按 Call->Version 分开。
// 调用者已经取出层 0 的平面与上下文字段并算好 R；这里不再读系统给的任何指针。Plane 是层 0 在平面表里的序号。
// PresentId 是第 3 版层 0 的编号（第 1 版没有，传 0），随地址一起交给本体：带多平面标志的翻页要按它报完成。
// Flip 是第 3 版的写清单（要写、要关的叠加层；只换桌面时是一张空清单，没提的叠加层不动）；第 1 版传 NULL，
// 本体把本口开着的叠加窗口关掉。
static NTSTATUS
RkgDispMpoApply (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, ULONG Plane, ULONG Layer, ULONG Segment, ULONG64 Addr,
                 HANDLE hAlloc, ULONG ContextCount, ULONG64 PresentId, uint32_t R, const RKG_DISP_MPO_FLIP *Flip,
                 ULONG *AllOffWaitMask, uint32_t S3dFlags)
{
  DXGKARG_SETVIDPNSOURCEADDRESS Arg;
  PCSTR                         Ver = (Call->Version == 1u) ? "" : "3";
  PCSTR                         Why = NULL;
  uint32_t                      Reason;
  int32_t                       Value;
  LONG                          Seq;
  NTSTATUS                      St;

  if (AllOffWaitMask != NULL) {
    *AllOffWaitMask = 0u;
  }
  if (R == RKG_DISP_MPO_OFF) {
    // 全部平面关闭：每个口关掉开着的叠加窗口；桌面窗口的扫描地址在光圈之内时同一笔关掉它并发本口 CFG_DONE，
    // PASSIVE 路径由 DDI 入口在发布写组后等自清再返回；其余情况桌面层保持开启、继续扫描上一帧（判定见
    // RkgDispCalcMpoAllOffDesk）。处置行经日志环由 DPC 写出（RkgDispMpoAllOffNote）。
    RKG_DISP_MPO_ALLOFF_SUM Sum;
    uint32_t                RawKind = (Call->Version == 3u) ? RkgDispMpoRawKindOf(Call) : RKG_DISP_MPO_RAW_KIND_OFF_SYS;
    uint32_t                Listed0 = (Call->PlaneCount != 0u) ? 1u : 0u;
    CHAR                    Kind[160];

    InterlockedIncrement((Call->Version == 1u) ? &Disp->MpoOff : &Disp->Mpo3Off);
    Seq = InterlockedIncrement(&RkgDispMpoSeq);
    if (Call->Version == 1u) {
      (VOID)RtlStringCbCopyA(Kind, sizeof(Kind), "version 1 call (no present id)");
    } else {
      (VOID)RtlStringCbPrintfA(Kind, sizeof(Kind), "%s, plane 0 present id %llu",
                               RkgDispCalcMpoRawKindName(RawKind), PresentId);
    }
    RkgDispMpoAllOffRun(Disp, Call, Listed0, RawKind, PresentId, &Sum);
    if (AllOffWaitMask != NULL) {
      *AllOffWaitMask = Sum.WaitMask;
    }
    GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
           RKG_DISP_LOG_FLIP " mpo%s source %lu planes %lu: all planes off, open overlay windows closed; desktop "
           "closed on 0x%lx (aperture address, wait mask 0x%lx), kept on 0x%lx, not open on 0x%lx; call: %s", Ver,
           Call->Source, Call->PlaneCount, (ULONG)Sum.CloseMask, (ULONG)Sum.WaitMask, (ULONG)Sum.KeepMask,
           (ULONG)Sum.IdleMask, Kind);
    RkgDispMpoAllOffNote(Disp, Call, PresentId, &Sum);
    return STATUS_SUCCESS;
  }
  if (R != RKG_DISP_MPO_OK) {
    Reason = RkgDispMpoCheckReason(R, &Why);
    Value = (Reason == RKG_DISP_MPO_FL_LAYER)     ? (int32_t)Layer
            : (Reason == RKG_DISP_MPO_FL_COUNT)   ? (int32_t)Call->PlaneCount
            : (Reason == RKG_DISP_MPO_FL_CONTEXT) ? (int32_t)ContextCount
            : (Reason == RKG_DISP_MPO_FL_SOURCE)  ? (int32_t)Call->Source
                                                  : 0;
    return RkgDispMpoFlipRejectNote(Disp, Call, RkgDispFlipSrcPort(Disp, Call->Source), Plane, Layer, Reason,
                                    RKG_DISP_MPO_WF_NONE, Value, Why);
  }

  // 走通的这一次：先记一行（平面数、上下文数与段地址），再交给每帧翻页的本体。Arg 的其余字段它不读。
  // 这一行在 DIRQL 被 GpuLog 丢弃；第 3 版带叠加层的翻页另有经日志环写出的通过行（RkgDispMpoFlipPassNote）。
  Seq = InterlockedIncrement(&RkgDispMpoSeq);
  GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
         RKG_DISP_LOG_FLIP " mpo%s source %lu planes %lu layer %lu ctx %lu: commit segment %lu addr %016llx alloc %p",
         Ver, Call->Source, Call->PlaneCount, Layer, ContextCount, Segment, Addr, hAlloc);

  RtlZeroMemory(&Arg, sizeof Arg);
  Arg.VidPnSourceId = Call->Source;
  Arg.PrimarySegment = Segment;
  Arg.PrimaryAddress.QuadPart = (LONGLONG)Addr;
  Arg.hAllocation = hAlloc;
  Arg.ContextCount = ContextCount;
  RkgDispFlipLastWhy = NULL;
  St = RkgDispFlipApply(Call->Dev, &Arg, PresentId, Flip, (RKG_DISP_MPO_CALL *)Call, S3dFlags);
  if (!NT_SUCCESS(St)) {
    // 本体拒了层 0 的地址（口没接管、段号不对、地址不在块内等）：本体计它的 FlipReject，这里另计本版本的拒绝并
    // 写拒绝行，原因用本体留下的那一句。
    Why = RkgDispFlipLastWhy;
    return RkgDispMpoFlipRejectNote(Disp, Call, RkgDispFlipSrcPort(Disp, Call->Source), Plane, Layer,
                                    RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_WF_NONE, (int32_t)St,
                                    (Why != NULL) ? Why : "the flip body refused the layer 0 address");
  }
  if (Call->Refused != 0) {
    // 本体拒了（完成已记好）：写这一条拒绝行——本体的 GpuLog 在 DIRQL 被丢弃，这里经日志环由 DPC 写出，
    // 原因用本体留下的那一句，已写入的笔与由谁报完成由本体回填；本版本的拒绝计数照旧加。不算放行。
    Why = RkgDispFlipLastWhy;
    (VOID)RkgDispMpoFlipRefuseNote(Disp, Call, RkgDispFlipSrcPort(Disp, Call->Source), Plane, Layer,
                                   (Why != NULL) ? Why : "the flip body refused the layer 0 address", Call->RefuseWrote,
                                   Call->RefuseReport);
    return STATUS_SUCCESS;
  }
  InterlockedIncrement((Call->Version == 1u) ? &Disp->MpoCount : &Disp->Mpo3Count);
  return St;
}

// 叠加层这一笔不写寄存器、直接记成已生效：口关着（没有垂直同步可确认，完成由还在出帧的口代报）或为本口提供画面的源
// 不可见（全部平面关着，叠加窗口不开 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
// multiplane-overlay-vidpn-presentation.md:20]）。开着的层记编号与写表算出的 MST，关掉的层记成关掉（编号由 DDI 入口
// 随后补进，见 RkgDispMpoCallRecord）。中断同步里跑。
static VOID
RkgDispMpoRecordScanned (PRKG_DISP Disp, ULONG Source, const RKG_DISP_MPO_FLIP *Flip)
{
  RKG_DISP_MPO_SET Set;
  ULONG            Slot;

  if (Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  RtlZeroMemory(&Set, sizeof(Set));
  for (Slot = 0; Slot < RKG_DISP_MPO_FLIP_OVERLAYS; Slot++) {
    if (Flip->OvPresent[Slot] != 0u) {
      RkgDispCalcMpoSetPut(&Set, Slot + 1u, Flip->OvPresentId[Slot], Flip->OvMst[Slot], 0u);
    } else if (Flip->OvClose[Slot] != 0u) {
      RkgDispCalcMpoSetPut(&Set, Slot + 1u, 0u, 0u, 1u);
    }
  }
  RkgDispMpoScanPut(Disp, Source, &Set);
}

// 提前成功返回（一个口都没写、桌面描述配不上、降级）时的叠加层记账：这一笔一个寄存器都没写，但平面表里的叠加层
// 必须记成已扫，否则系统给这次翻页建的翻页项等不到完成（约 2 秒后超时恢复）。带调用记录（第 3 版）时经
// RkgDispMpoFlipRefusePages 记：各叠加层进已扫的一笔并置 Call->Refused，入口据此跳过"收下"的记录——不写通过行、
// 也不把编号记进 500 ms 守护（RkgDispMpoVsyncWatch）的 MpoAccId，否则那一层会永远等不到垂直同步上报。
// 没有调用记录（普通翻页与第 1 版）时按写点同一口径直接记各叠加层（与 RkgDispMpoOverlayFlip 的直记分支一致）。
// Flip 为空时不做事（单平面路径没有叠加层）；本函数不写寄存器，任意 IRQL。
static VOID
RkgDispFlipEarlyNote (PRKG_DISP Disp, ULONG Source, RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_FLIP *Flip)
{
  if (Flip == NULL) {
    return;
  }
  if (Call != NULL) {
    (VOID)RkgDispMpoFlipRefusePages(Disp, Call, FALSE);
    // 入口按这两项写拒绝行（RkgDispMpoFlipRefuseNote）：这一笔确实一笔寄存器都没写。
    Call->RefuseWrote = RkgDispCalcFlipWroteName(RKG_DISP_FLIP_WROTE_NONE);
  } else {
    RkgDispMpoRecordScanned(Disp, Source, Flip);
  }
}

// 为本口提供画面的源这一笔的叠加层是不是直接记成已生效（判据在 RkgDispCalcMpoRecordDirect）。任意 IRQL。
static BOOLEAN
RkgDispMpoDirect (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  return (RkgDispCalcMpoRecordDirect((uint32_t)Port, (uint32_t)Disp->PortPowerOff[RKG_DISP_PORT0],
                                     (uint32_t)Disp->PortPowerOff[RKG_DISP_PORT1],
                                     (Port < RKG_DISP_PORT_COUNT && RkgDispPortHidden(Disp, Port)) ? 1u : 0u) != 0u)
             ? TRUE
             : FALSE;
}

// 第 3 版这次没提层 0（或层 0 关着）而有叠加层要写或要关：WDK 规定没提的平面照旧显示，所以桌面地址不动，只写
// 叠加窗口的写表与关窗的笔，再发本口一笔 CFG_DONE。口的判据与翻页本体相同：关着的口一笔不写，叠加平面的编号
// 直接记成已扫（关着的口没有垂直同步可读回，完成由还在出帧的口代报）；第一个口没接管、第二个口没点亮时拒绝。
// 中断同步里跑：不拿锁、不分配、不等待。
static NTSTATUS
RkgDispMpoOverlayFlip (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_FLIP *Flip)
{
  ULONG    Port = Flip->Port;
  ULONG    Source = Call->Source;

  if (Port >= RKG_DISP_PORT_COUNT || Source >= RKG_DISP_SRC_COUNT) {
    return RkgDispMpoFlipRejectNote(Disp, Call, Port, 0, 0, RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_WF_NONE, (int32_t)Port,
                                    "the source feeds no port");
  }
  if (RkgDispMpoDirect(Disp, Port)) {
    RkgDispMpoRecordScanned(Disp, Source, Flip);
    RkgDispFlipTraceOverlays(Disp, Call, Flip);   // 翻页诊断：叠加层各记一条（开关关时不动）
    InterlockedIncrement(&Disp->Mpo3Count);
    return STATUS_SUCCESS;
  }
  // 口没就绪与本体第 5 条同一个条件，处置也相同——零写入、返回成功、各叠加层的编号记成已扫，
  // 由下一次垂直同步报完成（RkgDispMpoFlipRejectNote 里的拒绝路径）。
  if (Port == RKG_DISP_PORT0) {
    if (RkgDispCalcScanAddrUsable(Disp->FwScanPa) == 0) {
      return RkgDispMpoFlipRejectNote(Disp, Call, Port, 0, 0, RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_WF_NONE, 0,
                                      "port 0 was not taken over");
    }
    if (InterlockedCompareExchange(&Disp->Port0LeftOff, 0, 0) != 0) {
      return RkgDispMpoFlipRejectNote(Disp, Call, Port, 0, 0, RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_WF_NONE, 0,
                                      "port 0 output is off (Port0LeftOff 1)");
    }
    if (InterlockedCompareExchange(&Disp->Port0VpStandby, 0, 0) != 0) {
      return RkgDispMpoFlipRejectNote(Disp, Call, Port, 0, 0, RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_WF_NONE, 0,
                                      "port 0 vp2 is in standby");
    }
  } else if (!RkgDispVpLit(Disp, Port)) {
    return RkgDispMpoFlipRejectNote(Disp, Call, Port, 0, 0, RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_WF_NONE, 0,
                                    "port 1 is not lit yet");
  }
  // 写清单从第 1 笔写起（第 0 笔留空），开着的层与关窗口的笔都在这张清单里，记账由 RkgDispMpoFlipEmit 一起做；
  // 两批都进影子寄存器，由下面同一笔 CFG_DONE 在下一个帧起点生效。
  RkgDispMpoFlipEmit(Disp, Port, Source, Flip);
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RkgDispPortHw[Port].CfgDone);
  RkgDispFlipTraceOverlays(Disp, Call, Flip);   // 翻页诊断：叠加层各记一条（开关关时不动）
  InterlockedIncrement(&Disp->Mpo3Count);
  return STATUS_SUCCESS;
}

static NTSTATUS
RkgDispMpo1Flip (
    IN_CONST_HANDLE                                              hAdapter,
    IN_CONST_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY pSetVidPnSourceAddressWithMultiPlaneOverlay,
    _Out_ ULONG                                                 *AllOffWaitMask);

// 第 1 版的 DDI 入口：本体之后发布这次的写组（RkgDispMpoPublish），PASSIVE 下的全部平面关闭等本口 CFG_DONE 自清再返回。
NTSTATUS APIENTRY
RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay (
    IN_CONST_HANDLE                                              hAdapter,
    IN_CONST_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY pSetVidPnSourceAddressWithMultiPlaneOverlay)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  ULONG       WaitMask = 0u;
  NTSTATUS    St;

  // 硬件翻转队列：第 1 版的多平面入口不带目标时刻与编号，本源的队列清空、每项记已取消（同第 1 版设扫描地址）。
  if (Dev != NULL && pSetVidPnSourceAddressWithMultiPlaneOverlay != NULL) {
    RkgDispHwfqFlush(Dev->Disp, (ULONG)pSetVidPnSourceAddressWithMultiPlaneOverlay->VidPnSourceId, TRUE,
                     RKG_DISP_HWFQ_FLUSH_MPO_V1);
  }
  St = RkgDispMpo1Flip(hAdapter, pSetVidPnSourceAddressWithMultiPlaneOverlay, &WaitMask);
  if (Dev != NULL && pSetVidPnSourceAddressWithMultiPlaneOverlay != NULL) {
    // 地址与总行数在同一个调用里定：这一版没有"不撕裂立即翻页"这一位，可拉长的口据此退出可变模式或按呈现时长
    // 固定帧长。
    RkgDispVrrFlipTargets(Dev->Disp, (ULONG)pSetVidPnSourceAddressWithMultiPlaneOverlay->VidPnSourceId, FALSE,
                          (ULONG)pSetVidPnSourceAddressWithMultiPlaneOverlay->Duration);
    RkgDispMpoPublish(Dev->Disp, (ULONG)pSetVidPnSourceAddressWithMultiPlaneOverlay->VidPnSourceId);
    RkgDispMpoAllOffWait(Dev->Disp, WaitMask);
  }
  return St;
}

static NTSTATUS
RkgDispMpo1Flip (
    IN_CONST_HANDLE                                              hAdapter,
    IN_CONST_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY pSetVidPnSourceAddressWithMultiPlaneOverlay,
    _Out_ ULONG                                                 *AllOffWaitMask)
{
  PGPU_DEVICE       Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP         Disp;
  RKG_DISP_MPO_CALL Call;
  ULONG             Source;
  ULONG             PlaneCount;
  ULONG             Layer = 0;
  ULONG             Enabled = 0;
  ULONG             Segment = 0;
  ULONG64           Addr = 0;
  HANDLE            hAlloc = NULL;
  uint32_t          Allow;
  uint32_t          Allowed;

  *AllOffWaitMask = 0u;
  if (Dev == NULL || pSetVidPnSourceAddressWithMultiPlaneOverlay == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    // 挂表仅在 GpuDisplay = 1 时发生；运行中把开关置为 0 时返回同一个状态码，与另一个入口相同。
    return STATUS_NOT_IMPLEMENTED;
  }
  Source = pSetVidPnSourceAddressWithMultiPlaneOverlay->VidPnSourceId;
  PlaneCount = pSetVidPnSourceAddressWithMultiPlaneOverlay->PlaneCount;
  RtlZeroMemory(&Call, sizeof(Call));
  Call.Dev = Dev;
  Call.Version = 1u;
  Call.Source = Source;
  Call.PlaneCount = PlaneCount;
  // 平面数为 0 时系统不给 pPlanes：先核平面数再读第 0 项。
  if (PlaneCount >= 1 && pSetVidPnSourceAddressWithMultiPlaneOverlay->pPlanes != NULL) {
    const DXGK_MULTIPLANE_OVERLAY_PLANE *Plane = &pSetVidPnSourceAddressWithMultiPlaneOverlay->pPlanes[0];

    Layer = Plane->LayerIndex;
    Enabled = (Plane->Enabled != FALSE) ? 1u : 0u;
    Segment = Plane->AllocationSegment;
    Addr = (ULONG64)Plane->AllocationAddress.QuadPart;
    hAlloc = Plane->hAllocation;
    // 拒绝时按这两个值把这次翻页记成已扫（第 1 版没有平面表也没有 PresentId）。
    Call.DeskSegment = Segment;
    Call.DeskAddr = Addr;
  }
  // 平面数多于 1 时按开关与池判放行数（Mpo = 1 按池放行，探测档只放行单平面并写 probe mode）。平面数的判据不再
  // 交给 RkgDispCalcMpoCheck（它按"最多一个平面"写死），所以下面传进去的是 0 或 1。
  // 这一版没有叠加平面的写入点：放行的多平面提交只写平面 0，叠加窗口由每帧写点关掉，并记一行说明。
  Allow = RkgDispMpoAllowCheck(Disp, Source, PlaneCount, FALSE, &Allowed);
  if (Allow != RKG_DISP_MPO_ALLOW_OK) {
    return RkgDispMpoRejectAllow(Disp, &Call, Allow, Allowed);
  }
  if (PlaneCount > 1u) {
    LONG Seq = InterlockedIncrement(&RkgDispMpoSeq);

    GpuLog(Seq <= RKG_DISP_FLIP_LOG_FIRST ? 'I' : 'D',
           RKG_DISP_LOG_FLIP " mpo source %lu planes %lu: this version writes plane 0 only (the port allows %lu); an "
           "overlay window that is open is closed with the same commit", Source, PlaneCount, Allowed);
  }

  return RkgDispMpoApply(Disp, &Call, 0, Layer, Segment, Addr, hAlloc,
                         pSetVidPnSourceAddressWithMultiPlaneOverlay->ContextCount, 0,
                         (Source >= RkgDispSourceCount(Disp))
                             ? RKG_DISP_MPO_SOURCE
                             : RkgDispCalcMpoCheck(Source, (PlaneCount > 1u) ? 1u : PlaneCount, Layer, Enabled),
                         NULL, AllOffWaitMask,
                         RkgDispFlipS3dFlags(pSetVidPnSourceAddressWithMultiPlaneOverlay->Flags.FlipStereo,
                                             pSetVidPnSourceAddressWithMultiPlaneOverlay->Flags.FlipStereoTemporaryMono,
                                             pSetVidPnSourceAddressWithMultiPlaneOverlay->Flags.FlipStereoPreferRight));
}

// 第 3 版。与第 1 版的差别在入参：平面表是 DXGK_MULTIPLANE_OVERLAY_PLANE3 的指针数组，平面是否开着在
// InputFlags.Enabled 里，段与地址不在平面上，在平面的上下文数据（DXGK_PRIMARYCONTEXTDATA）里。
// 判序（都在写寄存器之前，任一条不合就整次拒绝、一笔不写，拒绝经 RkgDispMpoFlipRejectNote 计数并写原因）：
//   1. 平面数 0：关平面；平面表或某个平面为空、平面数超过每口上限、源号越界：拒；
//   2. 平面数按开关与池放行（探测档拒两个以上平面）；
//   3. 平面按层号归位（RkgDispCalcMpoLayerSet，与核对同一条规则）：平面不必按层号排，也不必有层 0；
//   4. 层 0 开着时按单平面判它的源与上下文（RkgDispCalcMpo3Check）；
//   5. 有叠加层要写或要关时排写清单（RkgDispMpoFlipPrepare）；只提层 0 而层 0 开着时由 RkgDispMpoDeskOnlyPrepare
//      记层 0 的状态，本口有开着的叠加层时写桌面混合器四笔；其余给一张空清单，没提的叠加层照旧显示。
// 层 0 开着时交给翻页本体（桌面地址与叠加窗口同一笔 CFG_DONE），否则只写叠加窗口（RkgDispMpoOverlayFlip）。
// 层 0 列在表里而关着时桌面窗口不写；它与关掉的叠加层的 PresentId 由 DDI 入口记进同一笔（RkgDispMpoCallRecord），
// 与这一笔的其余写入一起生效、一起报出：系统按图层位图逐层比编号，关掉的层也在位图里。
// 上下文数据的另一支是 MMU（MmuId + 虚拟地址）：那一支的"段号"不是第 2 段，交给翻页本体按段号拒绝，本函数不改写、不猜。
// 本体是 RkgDispMpo3Flip；DDI 入口在它后面，收下之后另记诊断（RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3）。
// Refused 回这次调用是否走了拒绝路径（已记好完成、零写入）：DDI 入口据它跳过"收下"的几笔诊断记录。
static NTSTATUS
RkgDispMpo3Flip (
    IN_CONST_HANDLE                                               hAdapter,
    IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3   pSetVidPnSourceAddressWithMultiPlaneOverlay3,
    _Out_opt_ ULONG                                              *Refused,
    _Out_opt_ ULONG                                              *AllOffWaitMask)
{
  PGPU_DEVICE                           Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP                             Disp;
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *Plane;
  const DXGK_PRIMARYCONTEXTDATA        *Ctx;
  RKG_DISP_MPO_CALL                     Call;
  RKG_DISP_MPO_LS_PLANE                 Ls[RKG_DISP_MPO_MAX_PLANES];
  RKG_DISP_MPO_LAYER_SET                Set;
  RKG_DISP_MPO_FLIP                     Flip;
  ULONG                                 Source;
  ULONG                                 PlaneCount;
  ULONG                                 Desk;
  ULONG                                 Segment = 0;
  ULONG                                 CtxCount = 0;
  ULONG                                 CtxNull = 1;
  ULONG                                 i;
  uint32_t                              Allow;
  uint32_t                              Allowed;
  uint32_t                              R;
  ULONG64                               Addr = 0;
  ULONG64                               PresentId = 0;
  HANDLE                                hAlloc = NULL;
  BOOLEAN                               NeedLimit = FALSE;
  NTSTATUS                              St = STATUS_SUCCESS;
  CHAR                                  Why[80];

  if (Refused != NULL) {
    *Refused = 0;
  }
  if (AllOffWaitMask != NULL) {
    *AllOffWaitMask = 0u;
  }
  if (Dev == NULL || pSetVidPnSourceAddressWithMultiPlaneOverlay3 == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return STATUS_NOT_IMPLEMENTED;
  }
  Source = pSetVidPnSourceAddressWithMultiPlaneOverlay3->VidPnSourceId;
  PlaneCount = pSetVidPnSourceAddressWithMultiPlaneOverlay3->PlaneCount;
  RtlZeroMemory(&Call, sizeof(Call));
  Call.Dev = Dev;
  Call.Version = 3u;
  Call.Source = Source;
  Call.PlaneCount = PlaneCount;
  Call.ppPlanes = (const DXGK_MULTIPLANE_OVERLAY_PLANE3 *const *)pSetVidPnSourceAddressWithMultiPlaneOverlay3->ppPlanes;
  uint32_t S3dFlags = RkgDispFlipS3dFlags(pSetVidPnSourceAddressWithMultiPlaneOverlay3->InputFlags.FlipStereo,
                                          pSetVidPnSourceAddressWithMultiPlaneOverlay3->InputFlags.FlipStereoTemporaryMono,
                                          pSetVidPnSourceAddressWithMultiPlaneOverlay3->InputFlags.FlipStereoPreferRight);

  // ---- 1. 平面数、空指针与源号 ----
  if (PlaneCount == 0u) {
    // 关平面（系统拆显示或销毁平面上的分配时发）：源号越界时回拒绝
    St = RkgDispMpoApply(Disp, &Call, 0, 0, 0, 0, NULL, 0, 0,
                         (Source >= RkgDispSourceCount(Disp)) ? RKG_DISP_MPO_SOURCE
                                                              : RkgDispCalcMpo3Check(Source, 0, 1, 0, 0, 0, 1),
                         NULL, AllOffWaitMask, S3dFlags);
    goto Done;
  }
  if (Call.ppPlanes == NULL) {
    St = RkgDispMpoFlipRejectNote(Disp, &Call, RKG_DISP_PORT_COUNT, 0, 0, RKG_DISP_MPO_FL_PARAM, RKG_DISP_MPO_WF_NONE,
                                    (int32_t)PlaneCount, "the plane table is null");
    goto Done;
  }
  if (PlaneCount > RKG_DISP_MPO_MAX_PLANES) {
    St = RkgDispMpoFlipRejectNote(Disp, &Call, RKG_DISP_PORT_COUNT, 0, 0, RKG_DISP_MPO_FL_COUNT, RKG_DISP_MPO_WF_NONE,
                                    (int32_t)PlaneCount, "more planes than a port has (3)");
    goto Done;
  }
  for (i = 0; i < PlaneCount; i++) {
    Plane = Call.ppPlanes[i];
    if (Plane == NULL) {
      St = RkgDispMpoFlipRejectNote(Disp, &Call, RKG_DISP_PORT_COUNT, i, 0, RKG_DISP_MPO_FL_PARAM,
                                      RKG_DISP_MPO_WF_NONE, (int32_t)i, "a plane pointer is null");
      goto Done;
    }
    Ls[i].LayerIndex = (uint32_t)Plane->LayerIndex;
    Ls[i].Enabled = (Plane->InputFlags.Enabled != 0) ? 1u : 0u;
    if (Ls[i].Enabled != 0u && Ls[i].LayerIndex != 0u) {
      NeedLimit = TRUE;                        // 开着的叠加层：层号上限要按池算
    }
  }
  if (Source >= RkgDispSourceCount(Disp)) {
    St = RkgDispMpoFlipRejectNote(Disp, &Call, RKG_DISP_PORT_COUNT, 0, Ls[0].LayerIndex, RKG_DISP_MPO_FL_SOURCE,
                                    RKG_DISP_MPO_WF_NONE, (int32_t)Source, NULL);
    goto Done;
  }
  // ---- 2. 平面数按开关与池放行 ----
  Allow = RkgDispMpoAllowCheck(Disp, Source, PlaneCount, NeedLimit, &Allowed);
  if (Allow != RKG_DISP_MPO_ALLOW_OK) {
    St = RkgDispMpoRejectAllow(Disp, &Call, Allow, Allowed);
    goto Done;
  }
  // ---- 3. 按层号归位：与核对同一条规则，核对放行的组合这里不会再按层号拒 ----
  if (RkgDispCalcMpoLayerSet(Ls, PlaneCount, Allowed, &Set) == RKG_DISP_MPO_CHK_REJECT) {
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "%s; this port allows layers 0..%lu with Mpo %lu",
                             (Set.Field == RKG_DISP_MPO_F_LAYER_TWICE) ? "two planes on one layer" : "layer out of range",
                             (ULONG)((Allowed != 0u) ? Allowed - 1u : 0u), Disp->Mpo);
    St = RkgDispMpoFlipRejectNote(Disp, &Call, RkgDispFlipSrcPort(Disp, Source), Set.Plane, Set.Value,
                                    RKG_DISP_MPO_FL_LAYER, RKG_DISP_MPO_WF_NONE, (int32_t)Set.Value, Why);
    goto Done;
  }
  // 层 0 的平面（不一定是平面表的第 0 项）：段、地址与编号交给翻页本体
  Desk = Set.Index[0];
  if (Desk != RKG_DISP_MPO_LS_NONE) {
    Plane = Call.ppPlanes[Desk];
    PresentId = Plane->PresentId;
    CtxCount = Plane->ContextCount;
    if (CtxCount >= 1 && Plane->ppContextData != NULL && Plane->ppContextData[0] != NULL) {
      Ctx = Plane->ppContextData[0];
      CtxNull = 0;
      // 段号只有 16 位：第 2 段以外的值（含 MMU 那一支的 MmuId）照原样交给翻页本体，由它按段号拒绝。
      Segment = (ULONG)Ctx->SegmentId;
      Addr = (ULONG64)Ctx->SegmentAddress.QuadPart;
      hAlloc = Ctx->hAllocation;
      // 拒绝时按这两个值把这次翻页记成已扫（RkgDispMpoFlipRefuseMark）。
      Call.DeskSegment = Segment;
      Call.DeskAddr = Addr;
    }
    if ((Set.On & 1u) != 0u) {
      // 层 0 开着：源与目标矩形与拉伸质量交给翻页本体——虚拟模式下系统让平面 0 自己放大，桌面窗口按层 0 的
      // 几何写（与上一次写进桌面窗口的几何相同就只换地址，不同就按复合几何写整张表）。
      Call.DeskHasRect = 1u;
      Call.DeskSrcLeft = (int32_t)Plane->PlaneAttributes.SrcRect.left;
      Call.DeskSrcTop = (int32_t)Plane->PlaneAttributes.SrcRect.top;
      Call.DeskSrcRight = (int32_t)Plane->PlaneAttributes.SrcRect.right;
      Call.DeskSrcBottom = (int32_t)Plane->PlaneAttributes.SrcRect.bottom;
      Call.DeskDstLeft = (int32_t)Plane->PlaneAttributes.DstRect.left;
      Call.DeskDstTop = (int32_t)Plane->PlaneAttributes.DstRect.top;
      Call.DeskDstRight = (int32_t)Plane->PlaneAttributes.DstRect.right;
      Call.DeskDstBottom = (int32_t)Plane->PlaneAttributes.DstRect.bottom;
      // 拉伸质量按翻页的规则换算（RkgDispCalcMpoFlipQuality）：系统翻页给 0（枚举没有定义），核对时给 2。
      Call.DeskStretchQuality = (ULONG)RkgDispCalcMpoFlipQuality((uint32_t)Plane->PlaneAttributes.StretchQuality);
    }
  }
  // 层 0 提了却关着、且本源不再剩任何开着的叠加层（含这次未列出的层）：全部平面关闭，关叠加窗口与桌面窗口并发 CFG_DONE。
  if ((Set.Listed & 1u) != 0u && Set.On == 0u &&
      (RkgDispMpoOpenBits(Disp, Source) & ~((Set.Listed >> 1) & 3u)) == 0u) {
    St = RkgDispMpoApply(Disp, &Call, Desk, 0, Segment, Addr, hAlloc, CtxCount, PresentId, RKG_DISP_MPO_OFF, NULL,
                         AllOffWaitMask, S3dFlags);
    goto Done;
  }
  // ---- 4. 层 0 开着：按单平面判它的源与上下文（平面数传 1：平面数的判据上面已经做过） ----
  if ((Set.On & 1u) != 0u) {
    R = RkgDispCalcMpo3Check(Source, 1, 0, 0, 1, CtxCount, CtxNull);
    if (R != RKG_DISP_MPO_OK) {
      St = RkgDispMpoApply(Disp, &Call, Desk, 0, Segment, Addr, hAlloc, CtxCount, PresentId, R, NULL, NULL, S3dFlags);
      goto Done;
    }
  }
  // ---- 5. 叠加层：要写或要关的排写清单；没有时给一张空清单，翻页本体据此不动没提的叠加窗口 ----
  if ((Set.Listed & ~1u) != 0u) {
    if (!RkgDispMpoFlipPrepare(Disp, &Call, &Set, ((Set.On & 1u) != 0u) ? Addr : 0u, &Flip)) {
      // 排不出来就是一次拒绝：读得出平面表时已经记好完成（Call.Refused），返回成功；读不出来时保留原返回码。
      if (Call.Refused == 0) {
        return STATUS_INVALID_PARAMETER;
      }
      if (Refused != NULL) {
        *Refused = 1;
      }
      return STATUS_SUCCESS;
    }
  } else {
    RtlZeroMemory(&Flip, sizeof(Flip));
    Flip.Port = RKG_DISP_PORT_COUNT;
    // 只提层 0：层 0 的状态由与列出叠加层的翻页同一个函数记下（这一支里层 0 列着、开着），本口有开着的叠加层时
    // 排桌面混合器四笔，交给翻页本体与桌面地址同一笔 CFG_DONE 写出去；没有时仍是一张空清单，一笔不写。
    if ((Set.Listed & 1u) != 0u) {
      RkgDispMpoDeskOnlyPrepare(Disp, &Call, &Set, &Flip);
    }
  }
  if ((Set.On & 1u) != 0u) {
    St = RkgDispMpoApply(Disp, &Call, Desk, 0, Segment, Addr, hAlloc, CtxCount, PresentId, RKG_DISP_MPO_OK, &Flip,
                         NULL, S3dFlags);
  } else {
    St = RkgDispMpoOverlayFlip(Disp, &Call, &Flip);
  }
  // 走了拒绝路径的这一次不写通过行：一笔寄存器都没写，通过行会让人以为平面已经上屏。
  if (NT_SUCCESS(St) && Call.Refused == 0 && (Set.Listed & ~1u) != 0u) {
    RkgDispMpoFlipPassNote(Disp, &Call, &Flip);
  }
Done:
  // 每一条拒绝路径（早期的参数、层号、放行数拒绝与写点拒绝）都按同一个记录回 *Refused：走了拒绝路径时这次翻页已经
  // 记成已扫，DDI 入口据它跳过"收下"的记录，不能把刚记好的已扫状态改回待确认。
  if (NT_SUCCESS(St) && Refused != NULL && Call.Refused != 0) {
    *Refused = 1;
  }
  return St;
}

// 第 3 版翻页收下之后记下这一次调用给的编号：
//   1. 关掉的层（叠加层 Enabled = 0、层 0 列着而 Enabled = 0）的 PresentId 记进本源待生效的一笔，与这次调用的其余写入
//      同一个写组、一起生效、一起报出。开着的层已由写点记好（层 0 在翻页本体，叠加层在 RkgDispMpoFlipEmit）。源不可见，
//      或本源要写的目标里没有一个在出帧（RkgDispConfirmTargets 为 0，与中断确认同一个判据）时，这一次没有帧起点可等，
//      直接记成已生效；只是第一个口关着而另一个口或目标 2 仍在出帧时仍然等帧起点。
//   2. Track 为 TRUE（适配器报了多平面叠加）时，各层（开着的与关掉的）的编号与时刻记成"收下"，DPC 的 500 ms 守护
//      盯它们（RkgDispMpoVsyncWatch）；先写时刻再写编号（读侧的口径见那里）。
// 调用前本体已经回了成功、没走拒绝路径：平面表与各平面的指针都核过非空。中断同步里跑。
static VOID
RkgDispMpoCallRecord (PRKG_DISP Disp, ULONG Source, const DXGK_MULTIPLANE_OVERLAY_PLANE3 *const *ppPlanes,
                      ULONG PlaneCount, BOOLEAN Track)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  RKG_DISP_MPO_SET                      Set;
  ULONG64                               Now = GpuNow100ns();
  ULONG                                 Port = RkgDispFlipSrcPort(Disp, Source);
  ULONG                                 i;
  BOOLEAN                               Direct;

  Direct = RkgDispMpoDirect(Disp, Port);
  // 上一句只看本源的第一个口。关掉的层的关窗不只写在第一个口：平面全关时 RkgDispMpoAllOffSync 给本源接着的每个口与
  // 目标 2 的 CLUSTER0 都写关窗与 CFG_DONE。第一个口关着而另一个口（复制）或 VP0（源 2、复制到目标 2）仍在出帧时，
  // 那一笔关窗还在影子寄存器里等帧起点，直接记成已生效会让完成在锁存之前报出，系统随即撤下仍在扫描的缓冲。
  // 所以源可见时再按中断确认同一个判据（RkgDispConfirmTargets）核一次：还有要等确认的目标就记进待生效的一笔。
  // 源不可见时照旧直接记。
  if (Direct && !(Port < RKG_DISP_PORT_COUNT && RkgDispPortHidden(Disp, Port)) &&
      RkgDispConfirmTargets(Disp, Source) != 0u) {
    Direct = FALSE;
  }
  RtlZeroMemory(&Set, sizeof(Set));
  for (i = 0; ppPlanes != NULL && i < PlaneCount; i++) {
    P = ppPlanes[i];
    if (P == NULL || P->LayerIndex >= RKG_DISP_MPO_MAX_PLANES) {
      continue;
    }
    if (Track && P->PresentId != 0u) {
      InterlockedExchange64((volatile LONG64 *)&Disp->MpoAccT[Source][P->LayerIndex], (LONG64)Now);
      InterlockedExchange64((volatile LONG64 *)&Disp->MpoAccId[Source][P->LayerIndex], (LONG64)P->PresentId);
    }
    if (P->InputFlags.Enabled != 0) {
      continue;
    }
    if (Direct) {
      RkgDispCalcMpoSetPut(&Set, (uint32_t)P->LayerIndex, P->PresentId, 0u, 1u);
    } else {
      RkgDispMpoPend(Disp, Source, P->LayerIndex, P->PresentId, 0, TRUE);
    }
  }
  RkgDispMpoScanPut(Disp, Source, &Set);
}

// 第 3 版设扫描地址带来的 HDR10 元数据。翻页路径可能在 DIRQL，这里只做纯函数收取、28 字节拷贝与
// Interlocked：不拿锁、不访问控制器。收下（Type = 1 且 28 字节，或 Type = 0 清回缺省）就按序号锁写进本源的待写槽：
// 拷之前序号加 1（奇数 = 正在写）、拷完再加 1（偶数 = 完整），读侧见 RkgDispHdmiQpHdrMetaRead。不收时每源每原因只写
// 第一行原因，之后只计数。热插拔线程按序号重写信息帧。
static VOID
RkgDispHdrMetaNote (PRKG_DISP Disp, ULONG Source, const DXGK_HDR_METADATA *Meta)
{
  RKG_DISP_HDR10_METADATA Parsed;
  UCHAR                   Slot[sizeof(RKG_DISP_HDR10_METADATA)];
  PRKG_DISP_SOURCE        Src;
  uint32_t                Reason;
  LONG                    Bit;
  LONG                    Old;
  LONG                    Count;

  if (Disp == NULL || Meta == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Src = &Disp->Src[Source];
  RtlZeroMemory(&Parsed, sizeof(Parsed));
  Reason = RkgDispHdmiQpHdrMetaTake((uint32_t)Meta->Type, (uint32_t)Meta->Size, Meta->pMetaData, &Parsed);
  if (RkgDispHdmiQpHdrMetaKeep(Reason) != 0u) {
    if (RkgDispHdmiQpHdrMetaSlot(&Parsed, Reason, Slot) != 0u) {
      InterlockedIncrement(&Src->HdrMetaSeq);      // 奇数：正在写（Interlocked 是完整内存屏障）
      RtlCopyMemory(Src->HdrMeta, Slot, sizeof(Slot));
      InterlockedIncrement(&Src->HdrMetaSeq);      // 偶数：28 字节完整
    }
    return;
  }
  Bit = 1L << (LONG)Reason;
  Old = InterlockedOr(&Src->HdrMetaRejectSeen, Bit);
  Count = InterlockedIncrement(&Src->HdrMetaRejectCount[Reason]);
  if ((Old & Bit) == 0) {
    GpuLog('W', "disp.flip: source %lu hdr metadata refused: type %lu size %lu (%s), %ld so far", Source,
           (ULONG)Meta->Type, (ULONG)Meta->Size, RkgDispHdmiQpHdrMetaName(Reason), Count);
  }
}

// 这一笔第 3 版翻页有没有开着的平面带"不撕裂立即翻页"：位值见 dispout_vrr.h，纯函数判。
static BOOLEAN
RkgDispMpo3NoTear (const DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 *Set)
{
  uint32_t Flags[RKG_DISP_MPO_MAX_PLANES];
  ULONG    Count = 0;
  ULONG    i;

  if (Set == NULL || Set->ppPlanes == NULL) {
    return FALSE;
  }
  for (i = 0; i < Set->PlaneCount && i < RKG_DISP_MPO_MAX_PLANES; i++) {
    if (Set->ppPlanes[i] != NULL) {
      Flags[Count++] = (uint32_t)Set->ppPlanes[i]->InputFlags.Value;
    }
  }
  return (RkgVrrCalcPlaneNoTear(Flags, (uint32_t)Count) != 0u) ? TRUE : FALSE;
}

// 第 3 版设扫描地址的每一次调用（DDI 入口与回放共用）。本体 RkgDispMpo3Flip 返回成功、没走拒绝路径时另做两件事：
//   1. 关掉的层的编号记进待生效的一笔（RkgDispMpoCallRecord）——这一条不是诊断，没有它系统给这次翻页建的翻页项等不到
//      完成；适配器报了多平面叠加时另记收下的各层编号，DPC 等它们报出，500 ms 还没报出就写一行；
//   2. 适配器报了多平面叠加、本源开着的叠加层变了（开或关）时写一条平面集合变化行，每次都写、不限频，关掉的层带上
//      这一笔给它的编号。
// 进本体之前先按限次记一条原始参数行（RkgDispMpoRawNote，诊断）：只读系统给的结构，不影响处理与返回值；
// 用来核对系统实际发来的字段（平面是否开着、PresentId、上下文与地址、合成后参数），不依赖本体的判读。
// 本源的合成后参数与上一次不同时不受限次，另记一条。回放（Replay 非 0）的参数由队列里的快照重建，原始参数行不写：
// 那一笔在入口已经按系统交来的原值记过，回放是同一笔调用在目标时刻的执行。
// 中断同步里跑：不拿锁、不分配；日志行经日志环由 DPC 写出。Publish 为 FALSE 时这一次不发布写组：帧开始时的回放
// 把同一源的几项写进同一笔写组，全部执行完由调用方发布一次。
NTSTATUS
RkgDispMpo3Run (
    _In_ PGPU_DEVICE                                              Dev,
    _Inout_ IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 pSetVidPnSourceAddressWithMultiPlaneOverlay3,
    _In_ BOOLEAN                                                  Replay,
    _In_ BOOLEAN                                                  Publish,
    _Out_opt_ ULONG                                              *RefusedOut)
{
  PRKG_DISP         Disp = (Dev != NULL) ? Dev->Disp : NULL;
  RKG_DISP_MPO_CALL Call;
  ULONG             Source;
  ULONG             Before = 0;
  ULONG             After;
  ULONG             Refused = 0;
  ULONG             WaitMask = 0;
  BOOLEAN           Track;
  NTSTATUS          St;

  if (RefusedOut != NULL) {
    *RefusedOut = 0;
  }
  Source = (pSetVidPnSourceAddressWithMultiPlaneOverlay3 != NULL)
               ? pSetVidPnSourceAddressWithMultiPlaneOverlay3->VidPnSourceId
               : RKG_DISP_SRC_COUNT;
  Track = (BOOLEAN)(Disp != NULL && Disp->GpuDisplay != 0 && Disp->MpoCapsOn != 0 && Source < RKG_DISP_SRC_COUNT);
  // 元数据与这次翻页是否被收下无关，先收进本源的待写槽；源号越界时没有槽可放，跳过。
  if (Disp != NULL && Disp->GpuDisplay != 0 && pSetVidPnSourceAddressWithMultiPlaneOverlay3 != NULL &&
      pSetVidPnSourceAddressWithMultiPlaneOverlay3->pHDRMetaData != NULL && Source < RKG_DISP_SRC_COUNT) {
    RkgDispHdrMetaNote(Disp, Source, pSetVidPnSourceAddressWithMultiPlaneOverlay3->pHDRMetaData);
  }
  if (Track) {
    Before = RkgDispMpoOpenBits(Disp, Source);
  }
  if (Replay == FALSE && Disp != NULL && Disp->GpuDisplay != 0 &&
      pSetVidPnSourceAddressWithMultiPlaneOverlay3 != NULL) {
    RkgDispMpoRawNote(Disp, Dev, pSetVidPnSourceAddressWithMultiPlaneOverlay3);
  }
  St = RkgDispMpo3Flip(Dev, pSetVidPnSourceAddressWithMultiPlaneOverlay3, &Refused, &WaitMask);
  if (RefusedOut != NULL && Refused != 0) {
    *RefusedOut = 1;
  }
  if (Disp == NULL || Disp->GpuDisplay == 0 || Source >= RKG_DISP_SRC_COUNT || !NT_SUCCESS(St) || Refused != 0) {
    // 走了拒绝路径的那一次不记收下的编号（RkgDispMpoCallRecord 假定这一次的写入真的进了硬件），也不写集合变化行：
    // 平面表里各层的编号已经在拒绝路径里直接记成已生效。
    if (Publish != FALSE) {
      RkgDispMpoPublish(Disp, Source);
    }
    return St;
  }
  // 地址与总行数在同一个调用里定：写完扫描地址与 CFG_DONE 之后按本笔的平面标志与呈现时长处理帧长引擎，立即执行与
  // 回放都经过这里。
  RkgDispVrrFlipTargets(Disp, Source, RkgDispMpo3NoTear(pSetVidPnSourceAddressWithMultiPlaneOverlay3),
                        (pSetVidPnSourceAddressWithMultiPlaneOverlay3 != NULL)
                            ? (ULONG)pSetVidPnSourceAddressWithMultiPlaneOverlay3->Duration
                            : 0ul);
  RkgDispMpoCallRecord(Disp, Source,
                       (const DXGK_MULTIPLANE_OVERLAY_PLANE3 *const *)pSetVidPnSourceAddressWithMultiPlaneOverlay3->ppPlanes,
                       pSetVidPnSourceAddressWithMultiPlaneOverlay3->PlaneCount, Track);
  if (!Track) {
    if (Publish != FALSE) {
      RkgDispMpoPublish(Disp, Source);
    }
    RkgDispMpoAllOffWait(Disp, WaitMask);
    return St;
  }
  After = RkgDispMpoOpenBits(Disp, Source);
  if (After != Before) {
    RtlZeroMemory(&Call, sizeof(Call));
    Call.Dev = Dev;
    Call.Version = 3u;
    Call.Source = Source;
    Call.PlaneCount = pSetVidPnSourceAddressWithMultiPlaneOverlay3->PlaneCount;
    Call.ppPlanes =
        (const DXGK_MULTIPLANE_OVERLAY_PLANE3 *const *)pSetVidPnSourceAddressWithMultiPlaneOverlay3->ppPlanes;
    RkgDispMpoSetNote(Disp, &Call, RkgDispFlipSrcPort(Disp, Source), Before, After, St);
  }
  // 这次的寄存器、CFG_DONE 与各层的编号都记完了：发布写组，之后本口 CFG_DONE 自清的那一次帧起点确认它。
  if (Publish != FALSE) {
    RkgDispMpoPublish(Disp, Source);
  }
  RkgDispMpoAllOffWait(Disp, WaitMask);
  return St;
}

// 第 3 版设扫描地址的 DDI 入口：已声明时先按本源的队列判这一次是立即执行、入队还是重试，未声明时逐字等于拆分
// 之前（直接执行一次调用）。判定见 dispout_hwfq.c 的 RkgDispHwfqSubmit 与 design.md 的 SUB 一节。
NTSTATUS APIENTRY
RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3 (
    IN_CONST_HANDLE                                               hAdapter,
    IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3   pSetVidPnSourceAddressWithMultiPlaneOverlay3)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

#if RKG_DDI_LEVEL >= 30
  PRKG_DISP     Disp = (Dev != NULL) ? Dev->Disp : NULL;
  RKG_HWFQ_SNAP Snap;
  ULONG         Refused = 0;
  uint32_t      Action;
  NTSTATUS      St;

  // 未声明（开关关、协商不成、本模块未就绪、没有显示上下文）：判定、快照与队列都不访问。
  if (Disp != NULL && Dev->Hwfq.Declared != 0u) {
    Action = RkgDispHwfqSubmit(Disp, Dev, pSetVidPnSourceAddressWithMultiPlaneOverlay3, &Snap);
    if (Action == RKG_HWFQ_ACT_ENQUEUE) {
      return STATUS_SUCCESS;
    }
    if (Action == RKG_HWFQ_ACT_RETRY_BUSY || Action == RKG_HWFQ_ACT_RETRY_FULL) {
      // 输出标志、计数与原因行都在判定里写好；队列里有待处理的翻页，系统随后再交一次。
      return STATUS_RETRY;
    }
    St = RkgDispMpo3Run(Dev, pSetVidPnSourceAddressWithMultiPlaneOverlay3, FALSE, TRUE, &Refused);
    if (Action == RKG_HWFQ_ACT_IMMEDIATE && NT_SUCCESS(St) && Refused == 0u) {
      // 立即执行的这一笔是这一层"最近一次执行的配置"：队列空时下一次简单翻页的判定比它。
      RkgDispHwfqNoteExecuted(Disp, (ULONG)pSetVidPnSourceAddressWithMultiPlaneOverlay3->VidPnSourceId, &Snap);
    }
    return St;
  }
#endif
  return RkgDispMpo3Run(Dev, pSetVidPnSourceAddressWithMultiPlaneOverlay3, FALSE, TRUE, NULL);
}
