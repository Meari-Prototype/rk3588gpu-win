// dispout_diagout.h：0xE03 出参追加块与显示诊断（只由 dispout.h 包含）
// 文档：DSP-TOP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头在 dispout.h 末尾展开（RKG_DISP 与成员类型之后），各节原样取自 dispout.h 结构体之后的同名节，节内次序不变
// （0xE03 五个填充的原型一节是新加的，dispout.h 里原来没有）。
#pragma once

#ifndef RKG_DISPOUT_INSIDE
#error "dispout_diagout.h 只由 dispout.h 包含"
#endif

// ---- 翻页诊断（Parameters\FlipTrace 打开） ----------------------------------------------------
// 每帧翻页多在 DIRQL 进来，GpuLog 在那里直接丢弃（log.c 只到 DISPATCH），逐条日志到不了环上。这里用两份
// 无锁记录（RKG_DISP 里预分配，任意 IRQL 只写自己的槽），停设备时在 PASSIVE 转储成日志：
//   1. 翻页环形（FlipTrace）：最近 RKG_DISP_FLIP_TRACE_N 条，每条记层号、窗口、分配句柄、私有标志、分类、驻留段、
//      是否每帧/模式切换、IndependentFlipExclusive、降级与否、记录读不到与否。层 0 来自设扫描地址与多平面翻页
//      的层 0；叠加层（层 1、层 2）来自第 3 版多平面翻页写通的叠加层。
//   2. 类别转变表（FlipTrans）：按（源、层）分别记 dwm 主表面 ↔ 可显示分配 ↔ 其它 的每次转变（含第一条）。
//      直接翻转是否发生，从这张表一眼看出：层 0 主表面 → 可显示分配 = 应用缓冲翻上屏了；叠加层出现可显示分配 =
//      应用缓冲由叠加层扫出；一直只有层 0 的主表面 = dwm 合成后翻自己的主表面。
#define RKG_DISP_FLIP_TRACE_N        1024u  // 环形条数（40 KiB，60 fps 合成约 17 s 一圈）
#define RKG_DISP_FLIP_TRANS_N        64u    // 类别转变表条数（转变很少，满了就只计数）
#define RKG_DISP_FLIP_TRACE_DUMP_N   128u   // 停设备转储的环形尾部条数（更早的只报条数）
// 环形记录与类别转变表条目的布局在 dispout_calc.h（纯函数文件与主机单测共用）。
// RKG_DISP_FLIP_TRACE_ENTRY.Flags 的位。
#define RKG_DISP_FLIP_TF_PERFRAME  0x01u  // ContextCount != 0（每帧翻页；0 = 模式切换）
#define RKG_DISP_FLIP_TF_IFEX      0x02u  // Flags.IndependentFlipExclusive
#define RKG_DISP_FLIP_TF_DOWNGRADE 0x04u  // 按分配核对不兼容、没写硬件
#define RKG_DISP_FLIP_TF_NORECORD  0x08u  // 分配记录读不到（没核对）
#define RKG_DISP_FLIP_TF_REJECT    0x10u  // 这条是拒绝路径（Class = REJECT，PrivFlags/StdType/段是 0）

// 翻页诊断开关（DriverEntry 读 Parameters\FlipTrace 一次；0 = 关，非 0 = 开）。翻页路径只读。
extern volatile LONG RkgDispFlipTraceEnable;
// FlipTraceRecord：翻页路径（任意 IRQL，含拒绝路径）记一条环形；分类与该（源、层）上一个分类不同时再记一条转变。
// Layer 是层号（0 = 桌面层，1、2 = 叠加层），Window 是这一层写的窗口（RKG_DISP_WIN_*，没有时 0）。
// 开关关（FlipTrace == NULL）时一笔不写。不拿锁、不分配；转变的现场日志只在 DISPATCH 及以下落环。
void RkgDispFlipTraceRecord(_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _In_ ULONG Window, _In_ uint32_t Class,
                            _In_opt_ const RKG_DISP_FLIP_ALLOC *Alloc, _In_ HANDLE hAllocation, _In_ ULONG64 Addr,
                            _In_ uint32_t ContextCount, _In_ uint32_t Ifex, _In_ uint32_t Downgrade,
                            _In_ uint32_t NoRecord, _In_ uint32_t Reject);
// FlipTraceDump：停设备时把转变表全量与环形尾部转储成日志（PASSIVE；开关关时是空操作）。
void RkgDispFlipTraceDump(_In_ PRKG_DISP Disp);

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_FLIP_TRACE_ENTRY) == 40, "flip trace entry 40 bytes, same as hosttest_core.c");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Handle) == 0 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Seq) == 16 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Source) == 24 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Flags) == 30 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, SegSet) == 31 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Layer) == 32 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Window) == 33,
                      "flip trace entry field offsets, same as hosttest_core.c");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_FLIP_TRANS) == 24, "flip transition entry 24 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_COUNT_CLASSES == RKG_DISP_FLIP_CLASS_COUNT,
                      "flip count classes in dispout_calc.h, same as RKG_DISP_FLIP_CLASS_COUNT");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_CLASS_NONE == 0xFFu && RKG_DISP_FLIP_TF_CLASS_REJECT == 0xFEu,
                      "flip trace class sentinels");

#define RKG_DISP_LOG_RESUME       "disp.resume:"

// AdapterPowerUp：D3 之后回到 D0 的显示恢复入口。PASSIVE；Tag 是日志里的来由（"power D0"）。两个显示开关都为 0 时
// 没有显示上下文（`Dev->Disp` 为 NULL），入口直接返回、一行都不记；GpuDisplay 为 0 而 Vop2Irq 非 0 时有上下文但
// 没有显示源：记一行 `no display takeover`，不做接管与热插拔，只重设垂直同步中断（设备启动时这种配置也开了中断）。
// 任意次调用幂等：已点亮的口按软件状态不再写寄存器。不返回状态，显示失败不影响适配器电源状态。
VOID RkgDispAdapterPowerUp(_In_ PGPU_DEVICE Dev, _In_ PCSTR Tag);
// AdapterPowerUpBody：同一个恢复，Hide 选是否先把全部源置为不可见。真正回到 D0 走上面的入口（TRUE）；系统不知道
// 发生过恢复的测试入口（电源循环测试的温模式、恢复模拟）传 FALSE，因为系统之后不会调 SetVidPnSourceVisibility(TRUE)。
VOID RkgDispAdapterPowerUpBody(_In_ PGPU_DEVICE Dev, _In_ PCSTR Tag, _In_ BOOLEAN Hide);
// AdapterPowerUpLate：报告了显示组件且回 D0 时没有持有活跃引用，RkgDispAdapterPowerUp 在电源 IRP 里只记隐藏，点亮由
// 工作项在 IRP 返回之后调本函数：取引用并等"在 F0"、走同一个恢复、对仍隐藏着的源关平面，最后按"全部输出都关"放引用。
// PASSIVE，调用方不持任何驱动锁。
VOID RkgDispAdapterPowerUpLate(_In_ PGPU_DEVICE Dev);

VOID RkgDispResumeSim(_Inout_ PGPU_DEVICE Dev, _Out_ RK3588GPU_DISP_RESUME_OUT *Out);

#define RKG_DISP_LOG_RESET       "disp.reset:"
// ---- 0xE03 出参末尾追加的多平面叠加状态（追加在文件末尾） ------------------------------------------
// 位置：紧接 rkgpu_disp_state（共享头 §16，200 字节）之后，本文件的每个结构不放进共享头：0xE03 的出参只在末尾追加，
// 共享头的 rkgpu_disp_state 一个字段、一个偏移都没动，所以老的调用方（缓冲只有 200 字节）读到的与改动前逐字节相同。
// 写不写这一块看出参缓冲：容得下 200 + sizeof(RKG_DISP_MPO_STATE) 就写并把出参字节数报成 200 + 240，容不下就只写前
// 200 字节、报 200（见 escape.c 的 RkgEscDispState）。填充函数在 dispout_mpo.c，只在 PASSIVE 读寄存器。
#define RKG_DISP_MPO_STATE_VERSION 1u

// 一口的池与叠加平面的当前状态。地址与编号取两处：WinPa 是这次现读叠加窗口的 REGION0_YRGB_MST（窗口关着时留着上次的
// 地址，硬件就是这样），ScanPa/ScanId 是驱动记下的"已确认扫到的那一份"（层 1 的 MpoScanPa/MpoScanId，撤回时清成 0）。
typedef struct _RKG_DISP_MPO_PORT_STATE {
  ULONG64 WinPa;         //   0 现读叠加窗口 REGION0_YRGB_MST（没有窗口时为 0）
  ULONG64 ScanPa;        //   8 已确认扫出的叠加平面地址（软件记；0 = 没有）
  ULONG64 ScanId;        //  16 上面那个地址的 PresentId（0 = 没有）
  ULONG   Port;          //  24 端口号（0 = 第一个口、1 = 第二个口）
  ULONG   Feed;          //  28 为本口提供画面的源号（Tgt[Port].Feed；0xFF = 没有）
  ULONG   Planes;        //  32 池给的平面数（0、1、2；现算，开关为 0 时按 1 算布局）
  ULONG   OverlayOn;     //  36 本驱动已启用这个叠加窗口（Disp->Plane.MpoOverlayOn）
  ULONG   OverlayWin;    //  40 池里本口的叠加窗口（RKG_DISP_WIN_*；没有时为 0，看 Planes 判）
  ULONG   WinEn;         //  44 现读这个窗口的 WIN_EN（REGION0_CTRL bit0）
  ULONG   DesktopWin;    //  48 池里本口的桌面窗口
  ULONG   Reserved;      //  52
} RKG_DISP_MPO_PORT_STATE;      // 56

typedef struct _RKG_DISP_MPO_STATE {
  ULONG                    Size;          //    0 sizeof(RKG_DISP_MPO_STATE) = 240
  ULONG                    Version;       //    4 RKG_DISP_MPO_STATE_VERSION
  ULONG                    Mpo;           //    8 开关 Mpo 的原值
  ULONG                    MpoCapsOn;     //   12 适配器报了多平面叠加
  ULONG                    FlipCount;     //   16 两平面写清单排出来的次数（Disp->Plane.MpoFlipCount）
  ULONG                    RejTotal;      //   20 两个源加起来被拒的次数
  ULONG                    LastSrc;       //   24 最近一次拒绝的源号（0xFF = 没有拒绝过）
  ULONG                    LastPlane;     //   28 最近一次拒绝的平面序号（平面表里的下标）
  ULONG                    LastLayer;     //   32 最近一次拒绝的层号
  ULONG                    LastPort;      //   36 最近一次拒绝的端口号
  ULONG                    LastWhy;       //   40 最近一次拒绝的原因码（RKG_DISP_MPO_FL_*）
  ULONG                    LastField;     //   44 最近一次拒绝的字段码（RKG_DISP_MPO_WF_*）
  ULONG                    LastValue;     //   48 最近一次拒绝的取值（按 32 位原样，有符号值由工具转）
  ULONG                    Reserved0;     //   52
  CHAR                     LastText[RKG_DISP_MPO_WHY_CHARS];   //   56 原因名（RkgDispCalcMpoFlipName），零结尾
  ULONG                    RejSrc[RKG_DISP_DIAG_SRCS];         //  120 每源被拒的次数（只有源 0、1，见 RKG_DISP_DIAG_SRCS）
  RKG_DISP_MPO_PORT_STATE  Port[RKG_DISP_PORT_COUNT];          //  128 一口一块
} RKG_DISP_MPO_STATE;      // 240

// 这一块的长度就是 0xE03 里旧读者认的字节数：源数与目标数改 3 时它不能变。
C_ASSERT(sizeof(RKG_DISP_MPO_STATE) == 240);

// 填充上面那一块：读层序、归属、池与两个叠加窗口（只读），把计数与最近一次拒绝搬进去。PASSIVE。
// Disp 为空时整块清 0 并把 Size/Version 写好（与 rkgpu_disp_state 在 Disp 为空时的口径一致）。
// Regs 为 FALSE（调用方判定 VOP2 不能读：适配器不在 D0 或窗口没映射）时不读任何寄存器：每口的池（Planes、
// DesktopWin、OverlayWin）与叠加窗口的 WinEn、WinPa 留 0，计数、拒绝记录与软件记下的扫描地址仍然搬。
VOID RkgDispMpoStateFill(_In_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ RKG_DISP_MPO_STATE *Out);

// ---- 0xE03 出参末尾追加的桌面窗口状态（追加在 RKG_DISP_MPO_STATE 之后） ----------------------------
// 位置：紧接 RKG_DISP_MPO_STATE（240 字节）之后。0xE03 的出参只在末尾追加，前面的块一个字节不动，老的调用方
// （缓冲只有 200 或 200+240 字节）读到的与改动前逐字节相同。写不写这一块看出参缓冲：容得下
// 200 + 240 + sizeof(RKG_DISP_DESK_STATE) 就写并把出参字节数报足，容不下就只写前面的块（escape.c 的
// RkgEscDispState）。填充函数在 dispout_vop2.c（换窗执行函数同一文件），只在 PASSIVE 读。
// 换窗的结果码 RKG_DISP_DESK_R_* 在 dispout_regs.h 的桌面窗口一节（主机单测只包含那一个纯头）。
#define RKG_DISP_DESK_STATE_VERSION 1u

typedef struct _RKG_DISP_DESK_STATE {
  ULONG Size;          //    0 sizeof(RKG_DISP_DESK_STATE) = 96
  ULONG Version;       //    4 RKG_DISP_DESK_STATE_VERSION
  ULONG DeskCluster;   //    8 开关 DeskCluster 的原值（RKG_DISP.Desk.DeskCluster）
  ULONG Port0Win;      //   12 第一个口当前桌面窗口记录（RKG_DISP.Desk.DeskWin[0]）
  ULONG Port1Win;      //   16 第二个口当前桌面窗口记录（RKG_DISP.Desk.DeskWin[1]）
  ULONG FwdTries;      //   20 换到 CLUSTER2 的尝试次数（含失败）
  ULONG FwdOk;         //   24 换到 CLUSTER2 的成功次数
  ULONG BackTries;     //   28 换回 ESMART2 的尝试次数（含失败）
  ULONG BackOk;        //   32 换回 ESMART2 的成功次数
  ULONG LastDir;       //   36 最近一次的方向（0 = →CLUSTER2、1 = →ESMART2；0xFF = 没换过）
  ULONG LastResult;    //   40 最近一次的结果码（RKG_DISP_DESK_R_*）
  ULONG Reserved;      //   44
  CHAR  LastWhy[RKG_DISP_DESK_WHY_CHARS];   //   48 最近一次的原因名（RkgDispCalcDeskSwName），零结尾
} RKG_DISP_DESK_STATE;      // 96

// 这一块的长度就是 0xE03 里旧读者认的字节数。
C_ASSERT(sizeof(RKG_DISP_DESK_STATE) == 96);

// 填充上面那一块：搬计数与记录，不读寄存器。Disp 为空时整块清 0 并把 Size/Version 写好（与 rkgpu_disp_state
// 在 Disp 为空时的口径一致）。
VOID RkgDispDeskStateFill(_In_ PRKG_DISP Disp, _Out_ RKG_DISP_DESK_STATE *Out);

// ---- 0xE03 出参末尾追加的两个多平面 DDI 的计数（追加在 RKG_DISP_DESK_STATE 之后） --------------------
// 位置：紧接 RKG_DISP_DESK_STATE（出参偏移 536）之后。前面的块一个字节不动，老的调用方（缓冲只有 200、440 或 536
// 字节）读到的与改动前逐字节相同。缓冲容得下 536 + sizeof(RKG_DISP_MPO_DDI_STATE) 才写这一块（escape.c 的
// RkgEscDispState）。填充函数在 dispout_mpo.c，只搬计数，不读寄存器。计数的归属见 RKG_DISP_PLANEDIAG_ST（dispout_state.h）的结论计数一节。
// 第 2 版在这一块末尾追加每源最近一次完成上报的记录（Now 与 Vsync[]），整块从 104 字节变成 352 字节，前 104 字节一个
// 字段都不动。escape.c 按 sizeof 判缓冲：只给 640 字节的老调用方从此拿不到这一块（出参报 536），新工具给 888 字节。
#define RKG_DISP_MPO_DDI_STATE_VERSION 2u

// 一个源最近一次完成上报（DPC 写的记录，见 RKG_DISP_PLANEDIAG_ST"完成上报的诊断"一节）。时刻是 100 ns 单位，与日志行首同一个钟。
typedef struct _RKG_DISP_MPO_VSYNC_REC {
  ULONG64 RepId[3];        //    0 最近一张通知里层 0～2 的编号（0 = 这一层不在通知里；按地址报时全 0）
  ULONG64 DoneId[3];       //   24 各层报出过的最近一个非 0 编号
  ULONG64 AccId[3];        //   48 各层第 3 版翻页收下的最新编号（不等于 DoneId 就是还没报出）
  ULONG64 AccT[3];         //   72 上面那个编号收下的时刻
  ULONG64 RepT;            //   96 最近一张通知的时刻（0 = 还没报过）
  ULONG64 ChangeT;         //  104 通知里的编号上一次变的时刻
  ULONG   RepKind;         //  112 最近一张通知的类型（RKG_DISP_VSYNC_*；0 = 还没报过）
  ULONG   WaitLines;       //  116 本源写过的 500 ms 等待行数
} RKG_DISP_MPO_VSYNC_REC;  // 120

typedef struct _RKG_DISP_MPO_DDI_STATE {
  ULONG Size;                                  //    0 sizeof(RKG_DISP_MPO_DDI_STATE) = 352
  ULONG Version;                               //    4 RKG_DISP_MPO_DDI_STATE_VERSION
  ULONG CheckCalls[RKG_DISP_DIAG_SRCS];        //    8 每源核对的调用次数（一次调用涉及该源记一次；只有源 0、1）
  ULONG CheckPass[RKG_DISP_DIAG_SRCS];         //   16 其中放行的次数
  ULONG CheckReject[RKG_DISP_DIAG_SRCS];       //   24 其中拒绝的次数（整次拒绝时涉及的源都记）
  ULONG CheckEmpty;                            //   32 平面数为 0 的调用（关平面，放行）
  ULONG CheckNoSource;                         //   36 平面数非 0 却没有合法源的调用（拒）
  ULONG CapsCalls[RKG_DISP_DIAG_SRCS];         //   40 每源能力查询的调用次数
  ULONG CapsBadSource;                         //   48 源号越界的能力查询
  ULONG Reserved;                              //   52
  ULONG CapsLast[RKG_DISP_DIAG_SRCS][6];       //   56 每源最近一次报的六个字段：MaxPlanes、MaxRGBPlanes、MaxYUVPlanes、
                                               //      OverlayCaps、MaxStretchFactor 与 MaxShrinkFactor 的位型
  ULONG64 Now;                                 //  104 填这一块的时刻（100 ns），工具据此算"多久以前"
  RKG_DISP_MPO_VSYNC_REC Vsync[RKG_DISP_DIAG_SRCS];   //  112 每源最近一次完成上报（每源 120 字节；只有源 0、1）
} RKG_DISP_MPO_DDI_STATE;      // 352

// 这一块的长度就是 0xE03 里旧读者认的字节数：源数与目标数改 3 时它不能变。
C_ASSERT(sizeof(RKG_DISP_MPO_DDI_STATE) == 352);

// 填充上面那一块。Disp 为空时整块清 0 并把 Size/Version 写好（与另外两块的口径一致）。PASSIVE。
VOID RkgDispMpoDdiStateFill(_In_ PRKG_DISP Disp, _Out_ RKG_DISP_MPO_DDI_STATE *Out);

// 换第一个口的桌面窗口（执行函数，dispout_vop2.c）。ToWin 是目标窗口（RKG_DISP_WIN_CLUSTER2 或
// RKG_DISP_WIN_ESMART2）：记录已等于目标时是空操作（返回 TRUE，不写寄存器、不记日志）；正向按
// RkgDispCalcPort0DeskFwdPlan 的前置执行，反向按 RkgDispCalcPort0DeskBackWrites 执行。一笔 CFG_DONE 提交，
// 确认并读回一致才改 DeskWin[0]；正向读回不符当场按快照写回（留在 ESMART2），反向失败也把记录搬回 ESMART2
// （写 W 行带读回值：随后的整组写回与交回都按 ESMART2 的偏移写，记录必须先行）。Where 写进日志（"takeover"、
// "stop"）。PASSIVE；调用方保证与每帧翻页互斥（StartDevice 里、停止设备收完两条线程之后）。
BOOLEAN RkgDispPort0DeskSwitchTo(_Inout_ PRKG_DISP Disp, _In_ ULONG ToWin, _In_ PCSTR Where);
// 两个桌面窗口都不出画面时把第一个口的桌面记录从 ESMART2 搬到 CLUSTER2：接管时 VP2 不出帧或桌面窗口已为分页关掉
// （Geom 为 NULL），或换模式第 6 步已关掉桌面窗口（Geom 是要记的新几何，按 Cluster 类核对缩放）。只写两个窗口的关窗位与
// 层序，一笔 CFG_DONE（端口 0 不出帧时只进影子寄存器、不等）；之后由翻页按新主表面打开 CLUSTER2。判定是
// RkgDispCalcPort0DeskClosedPlan。记录已是 CLUSTER2 时是空操作返回 TRUE；不搬时返回 FALSE，同一原因只在第一次写一行（开关
// 没设时不写）。PASSIVE，与每帧翻页互斥（StartDevice 里，或第 6 步持 Disp->Lock）。
BOOLEAN RkgDispPort0DeskToClusterClosed(_Inout_ PRKG_DISP Disp, _In_opt_ const RKG_DISP_WIN_GEOM *Geom,
                                        _In_ PCSTR Where);
// 同上，供与每帧翻页并发的调用方（10 秒重写回线程在快照写回之后）：前置判定、写组与日志相同，Geom 取空（窗口几何不变）；
// 写组、本口 CFG_DONE、作废层 0 几何记录与改 DeskWin[0] 在同一个中断同步例程里做，翻页看不到中间态。之后在 PASSIVE 等提交
// 位自清，没确认也不回滚。返回 TRUE = 记录已是 CLUSTER2。PASSIVE，调用方持 Disp->Lock（与提交、显示器电源 DDI 互斥）。
BOOLEAN RkgDispPort0DeskToClusterLive(_Inout_ PRKG_DISP Disp, _In_ PCSTR Where);

// ---- 0xE03 出参末尾的第 5～7 块：Present、多平面翻页计数与 Gamma 查找表 ----------------------------------------------------
// 位置依次接在 RKG_DISP_WIRE_STATE（出参偏移 888，64 字节）之后：Present 块在 952、多平面计数块在 1000、Gamma 块在
// 1032，整份出参 1096 字节。escape.c 的 RkgEscDispState 按块表逐块判"缓冲容得下"才写，前面的块一个字节不动；
// 每块以 Size、Version 开头，计数一律用完整宽度的字段。三块的填充都在 dispout_diag.c（RkgDispPresentStateFill、
// RkgDispMpoCountStateFill、RkgDispGammaStateFill），escape.c 只转调；它们只搬 RKG_DISP 的计数与装表记录；
// Gamma 块另读 VOP2 的三个寄存器，读之前判适配器在 D0，不在 D0 时 RegsValid 为 0、寄存器字段为 0。
#define RKG_DISP_PRESENT_STATE_VERSION   1u
#define RKG_DISP_MPO_COUNT_STATE_VERSION 1u
#define RKG_DISP_GAMMA_DIAG_VERSION     1u

typedef struct _RKG_DISP_PRESENT_STATE {
  ULONG   Size;                             //   0 sizeof(RKG_DISP_PRESENT_STATE) = 48
  ULONG   Version;                          //   4 RKG_DISP_PRESENT_STATE_VERSION
  ULONG64 Calls;                            //   8 DxgkDdiPresent 的调用总数（Disp->Present.PresentCalls）
  ULONG64 Reject;                           //  16 返回 STATUS_NOT_SUPPORTED 的次数（Disp->Present.PresentReject）
  ULONG   Kinds[RKG_DISP_PRESENT_KINDS];    //  24 按 RKG_DISP_PRESENT_* 分类：flip、blt、fill、other
  ULONG   Reserved[2];                      //  40 0
} RKG_DISP_PRESENT_STATE;                   //  48

// 两版多平面翻页 DDI（SetVidPnSourceAddressWithMultiPlaneOverlay 第 1 版与第 3 版）各自收下、关平面与拒绝的次数
typedef struct _RKG_DISP_MPO_COUNT_STATE {
  ULONG Size;                               //   0 sizeof(RKG_DISP_MPO_COUNT_STATE) = 32
  ULONG Version;                            //   4 RKG_DISP_MPO_COUNT_STATE_VERSION
  ULONG V1Count;                            //   8 第 1 版收下的次数（Disp->PlaneDiag.MpoCount）
  ULONG V1Off;                              //  12 第 1 版关平面（平面数 0 或没写地址）的次数（Disp->PlaneDiag.MpoOff）
  ULONG V1Reject;                           //  16 第 1 版被拒的次数（Disp->PlaneDiag.MpoReject）
  ULONG V3Count;                            //  20 第 3 版收下的次数（Disp->PlaneDiag.Mpo3Count）
  ULONG V3Off;                              //  24 第 3 版关平面的次数（Disp->PlaneDiag.Mpo3Off）
  ULONG V3Reject;                           //  28 第 3 版被拒的次数，即源 1 每帧翻页被拒的次数（Disp->PlaneDiag.Mpo3Reject）
} RKG_DISP_MPO_COUNT_STATE;                 //  32

typedef struct _RKG_DISP_GAMMA_DIAG_PORT {
  ULONG Last;                               //   0 最后一次装表的结果码（RKG_DISP_GAMMA_*，失败的装表也写）
  ULONG On;                                 //   4 1 = 这个口的表装着
  ULONG Count;                              //   8 成功装表的次数
  ULONG LutEn;                              //  12 VP DSP_CTRL bit28（LUT 使能）；RegsValid 为 0 时是 0
  ULONG GammaUpdate;                        //  16 VP DSP_CTRL bit22（Gamma 更新）；RegsValid 为 0 时是 0
} RKG_DISP_GAMMA_DIAG_PORT;                //  20

typedef struct _RKG_DISP_GAMMA_DIAG {
  ULONG Size;                               //   0 sizeof(RKG_DISP_GAMMA_DIAG) = 64
  ULONG Version;                            //   4 RKG_DISP_GAMMA_DIAG_VERSION
  ULONG Valid;                              //   8 1 = 有显示上下文；0 时其余字段都是 0
  ULONG RegsValid;                          //  12 1 = 本次查询读了 VOP2 的寄存器（适配器在 D0、VOP2 窗口已映射）
  ULONG RegsSkipped;                        //  16 驱动加载以来因适配器不在 D0 而没读寄存器的查询次数
  ULONG LutPortSel;                         //  20 LUT_PORT_SEL [13:12]；RegsValid 为 0 时是 0
  RKG_DISP_GAMMA_DIAG_PORT Port[RKG_DISP_PORT_COUNT];   //  24 每口一份，下标 = 端口号
} RKG_DISP_GAMMA_DIAG;                     //  64

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_PRESENT_STATE) == 48, "RKG_DISP_PRESENT_STATE is 48 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_MPO_COUNT_STATE) == 32, "RKG_DISP_MPO_COUNT_STATE is 32 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_GAMMA_DIAG) == 64, "RKG_DISP_GAMMA_DIAG is 64 bytes");

// ---- 0xE03 出参末尾的第 8 块：VOP2 系统中断（追加在 RKG_DISP_GAMMA_DIAG 之后） --------------------------------------------
// 位置接在 Gamma 块（出参偏移 1032，64 字节）之后，起点 1096，整份出参 1120 字节。填充在 dispout_irq.c
// （RkgDispIrqStateFill）：只搬 ISR 记下的计数与状态，不读寄存器。Disp 为空时整块清 0，只写 Size、Version。
#define RKG_DISP_IRQ_STATE_VERSION 1u

typedef struct _RKG_DISP_IRQ_STATE {
  ULONG Size;                                         //   0 sizeof(RKG_DISP_IRQ_STATE) = 24
  ULONG Version;                                      //   4 RKG_DISP_IRQ_STATE_VERSION
  ULONG BusErr[RKG_DISP_VOP2_SYS_INT_COUNT];          //   8 SYS0、SYS1 的 BUS_ERRPR 次数（每次设备启动以来）
  ULONG BusErrStatus[RKG_DISP_VOP2_SYS_INT_COUNT];    //  16 最近一次读到的非 0 INT_STATUS（0 = 没有过）
} RKG_DISP_IRQ_STATE;                                 //  24

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_IRQ_STATE) == 24, "RKG_DISP_IRQ_STATE is 24 bytes");

VOID RkgDispIrqStateFill(_In_opt_ PRKG_DISP Disp, _Out_ RKG_DISP_IRQ_STATE *Out);

// ---- 0xE03 出参末尾的第 9 块：目标 2（DP）的状态（追加在 RKG_DISP_IRQ_STATE 之后） --------------------------------------------
// 位置接在 VOP2 系统中断块（出参偏移 1096，24 字节）之后，起点 1120，整份出参 1276 字节。块以 Size、Version 开头，
// 与其他八块的标识方式相同。填充在 dispout_diag.c 的 RkgDispDpStateFill：只搬 RKG_DP 与 RKG_DPCONN 的记录与
// Tgt[2] 的连接态，不读寄存器、不发 AUX、不等待，因此不看适配器在不在 D0。没有显示上下文时除 Size、Version 与下面
// 几个"未读取"哨兵外都是 0。
// 读不到的字段写 RKG_DISP_DP_UNREAD：连接器驱动的状态快照与目标 2 的接上、断开次数由热插拔处置记录，记录它们的那部分
// 还没有代码时读者看到的是这个哨兵，不是 0。
#define RKG_DISP_DP_STATE_VERSION 1u
#define RKG_DISP_DP_UNREAD        0xFFFFFFFFu

typedef struct _RKG_DISP_DP_STATE {
  ULONG Size;             //   0 sizeof(RKG_DISP_DP_STATE) = 156
  ULONG Version;          //   4 RKG_DISP_DP_STATE_VERSION
  ULONG Valid;            //   8 1 = 有显示上下文；0 时除哨兵字段外都是 0
  ULONG DpPort;           //  12 归一后的 DpPort（RkgDispReadSwitch 返回 0 或 1）
  ULONG Mapped;           //  16 1 = DP0 的寄存器窗口已映射（RkgDpAttach 接受了长度）
  ULONG Bound;            //  20 1 = 连接器驱动的接口已绑定（RKG_DPCONN.Bound）
  ULONG Binds;            //  24 连接器接口绑定的次数（重新绑定也计）
  // 最近一次 RK3588USBC_DP_STATE 快照的关键字段（热插拔处置每拍抄进 RKG_DISP.DpTgt.DpStats）。热插拔线程还没有取过快照、
  // 或没有显示上下文时写 RKG_DISP_DP_UNREAD。取值含义见 usbc/usbc_dpif.h 的同名成员。
  ULONG Available;        //  28
  ULONG DpConfigured;     //  32
  ULONG PinAssignment;    //  36 USBC_PIN_ASSIGNMENT_*
  ULONG DpLanes;          //  40
  ULONG HpdHigh;          //  44
  ULONG HpdSeq;           //  48
  ULONG IrqHpdSeq;        //  52
  ULONG PhyFailed;        //  56
  // DP0 控制器（RKG_DP）的记录
  ULONG Powered;          //  60 PD_VO0、时钟与复位已就绪
  ULONG DpcdRevision;     //  64 DPCD 0x0000 的读数（0x11、0x12、0x14 等）；0 = 没读到
  ULONG MaxRate;          //  68 本次可用的最高链路速率，kHz；0 = 还没算过
  ULONG MaxLanes;         //  72 本次可用的通道数；0 = 还没算过
  ULONG Rate;             //  76 当前链路速率，kHz
  ULONG Lanes;            //  80 当前通道数
  ULONG Trained;          //  84 1 = 链路训练通过
  ULONG StreamOn;         //  88 1 = 视频流已打开
  ULONG EdidLen;          //  92 EDID 缓存的字节数
  // 目标 2 与计数。接上与断开由热插拔处置计数；训练与 AUX 的四个计数抄 RKG_DP 的同名计数。没有显示上下文时接上、
  // 断开写 RKG_DISP_DP_UNREAD。
  ULONG Connected;        //  96 Tgt[2].Connected
  ULONG ModeW;            // 100 DP 当前时序的有效区宽度；0 = 没有时序
  ULONG ModeH;            // 104 有效区高度
  ULONG ModeKhz;          // 108 像素时钟，kHz
  ULONG Connects;         // 112 接上的次数
  ULONG Disconnects;      // 116 断开的次数
  ULONG TrainOk;          // 120 训练通过的次数（RKG_DP.Trainings 减 TrainFailures；视频流打开失败也计入）
  ULONG TrainFail;        // 124 训练失败的次数（RKG_DP.TrainFailures）
  ULONG Retrain;          // 128 链路守护重训的次数（RKG_DP.Retrains）
  ULONG AuxFail;          // 132 AUX 传输失败的次数（RKG_DP.AuxFailures）
  // 最近一次失败：阶段号与读数，以及最近一次 AUX 失败的地址、状态与结果码。阶段号见 dispout_calc.h 的
  // RKG_DISP_DPFAIL_*：0 = 没有记录过失败。
  ULONG FailStage;        // 136 阶段号
  ULONG FailRead;         // 140 该阶段失败时读到的寄存器或状态值；0 = 没有记录
  ULONG AuxLastAddress;   // 144 最近一次 AUX 失败的 DPCD 地址；0 = 没有失败过
  ULONG AuxLastStatus;    // 148 那次失败的 AUX_STATUS 读数
  ULONG AuxLastResult;    // 152 那次失败的结果码（RKG_DP_AUX_*）；0 = 没有失败过
} RKG_DISP_DP_STATE;      // 156

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DP_STATE) == 156, "RKG_DISP_DP_STATE is 156 bytes");

// ---- 0xE03 追加块的五个填充（dispout_diag.c 实现） -----------------------------------------------------------------
// escape.c 的块表逐块转调（RkgEscDispFill*），块的次序与偏移断言留在 escape.c。Disp 为空（两个显示开关都为 0）时整块
// 清 0，只写 Size、Version（另有说明的除外）。PASSIVE。
// 每口的线路编码、位深、色彩空间与内容类型；没有显示上下文时色彩空间写"未定"、内容类型写"没有请求"。只搬记录。
VOID RkgDispWireStateFill(_In_opt_ PRKG_DISP Disp, _Out_ RKG_DISP_WIRE_STATE *Out);
// Present 计数：ddi.c 在 Disp 非空时累加，这里原子读。
VOID RkgDispPresentStateFill(_In_opt_ PRKG_DISP Disp, _Out_ RKG_DISP_PRESENT_STATE *Out);
// 两版多平面翻页 DDI 的计数；第 3 版的 Reject 就是源 1 每帧翻页被拒的次数。
VOID RkgDispMpoCountStateFill(_In_opt_ PRKG_DISP Disp, _Out_ RKG_DISP_MPO_COUNT_STATE *Out);
// Gamma 查找表：装表记录照搬；Regs 为 TRUE（调用方判定 VOP2 能读）时现场读 LUT_PORT_SEL 与每口 DSP_CTRL 的两位，
// 为 FALSE 时寄存器字段留 0，第一次写一行 W 说明原因、之后只计数（计数报在块里）。
VOID RkgDispGammaStateFill(_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DISP Disp, _In_ BOOLEAN Regs,
                           _Out_ RKG_DISP_GAMMA_DIAG *Out);
// 目标 2（DP）的状态块：搬 RKG_DP、RKG_DPCONN、Tgt[2] 与 DpStats 的记录，不读寄存器、不发 AUX；读不到的字段写
// RKG_DISP_DP_UNREAD。
VOID RkgDispDpStateFill(_In_opt_ PRKG_DISP Disp, _Out_ RKG_DISP_DP_STATE *Out);

// ---- 显示诊断的快照（dispout_diag.c 实现） ---------------------------------------------------------------------------
// RkgDispDiagCollect：把一个目标（系统的 VidPnTargetId）的原始量取进 RKG_DISP_DIAG_SNAP（dispdiag.h）。只读：不写
// 寄存器、不写显示状态、不清中断位。软件状态（连接态、模式设置、链路记录、伽马表、颜色矩阵、DP 的缓存）在
// Disp->Lock 里一次拷出，锁里只有内存拷贝；放锁后取 0xE04 的链路记录（RkgDispLinkQuery，Regs = FALSE），侵入读法
// 再读本口 VP 的 INT_RAW、数本口使能的图层。
// NoAux = TRUE 时侵入读法不发 AUX：目标 2 的 SET_POWER 按 DP 视频流是否打开推算（流已开 = D0、未开 = D3）并置
// 有效位，不读 DPCD、不算读失败。0xE04 第 2 版块用这一路；两个 DDI 读法传 FALSE，现读 DPCD 0x600（失败不重试）。
// PASSIVE、零级同步；调用方不持 Disp->Lock。适配器不在 D0 时调用方不调本函数：两个读法整体返回 STATUS_DEVICE_POWERED_OFF，
// 0xE04 第 2 版块的诊断段里寄存器来的项写 UNINITIALIZED（与 0xE03、0xE04 同一套判据，判据在调用方）。
// 回码：Snap 为空 STATUS_INVALID_PARAMETER；Disp 为空 STATUS_DRIVER_INTERNAL_ERROR（由调用者转成各自的回码）；
// 目标号 ≥ RKG_DISP_TGT_COUNT 时成功，快照只写 Target（映射函数按它报 VIDPNTARGETID_NOT_FOUND）。
// 字段的取法与快照的来源见 docs/kmd/diagnostics/display-diag/ 的 design.md 与 reference.md。
NTSTATUS RkgDispDiagCollect(_In_opt_ PRKG_DISP Disp, _In_ ULONG Target, _In_ BOOLEAN Intrusive, _In_ BOOLEAN NoAux,
                            _Out_ PRKG_DISP_DIAG_SNAP Snap);

// ---- 显示诊断接口的交出（dispout_diag.c 实现） -----------------------------------------------------------------------
// RkgDispDiagProvideInterface：QueryInterface 收到 GUID_DXGK_DISPLAY_DIAGNOSTICS_INTERFACE 时填接口并交出（版本 1、
// 48 字节）。判定次序：没有显示上下文（Dev 为空或 Dev->Disp 为空，仅渲染档或 MCDM 档）→ STATUS_NOT_SUPPORTED；版本
// 不是 1 → STATUS_NOT_SUPPORTED；接口缓冲为空或大小小于 48 → STATUS_INVALID_PARAMETER；否则填 Context（适配器）、
// 两个引用函数与两个读法，返回 STATUS_SUCCESS。拒绝时写一行 W 说明对象与取值，同一原因只写第一次。
// 两个读法：DxgkDdiGetDisplayStateNonIntrusive 与 DxgkDdiGetDisplayStateIntrusive，PASSIVE、零级同步，全程只读。
NTSTATUS RkgDispDiagProvideInterface(_In_ PGPU_DEVICE Dev, _In_ PQUERY_INTERFACE QueryInterface);
