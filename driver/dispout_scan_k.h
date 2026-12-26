// dispout_scan_k.h：内核侧扫描与平面的原型（只由 dispout.h 包含）
// 文档：DSP-TOP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头在 dispout.h 末尾展开（RKG_DISP 与成员类型之后），各节原样取自 dispout.h 结构体之后的同名节，节内次序不变。
#pragma once

#ifndef RKG_DISPOUT_INSIDE
#error "dispout_scan_k.h 只由 dispout.h 包含"
#endif

// ---- 内核态 Blt / ColorFill Present ----------------------------------------------------------------------
// DxgkDdiPresent 把要做的事记在 pDmaBufferPrivateData 里，并往 pDmaBuffer 写一条标记命令再前移指针
// （系统核 DMABufferLength > 0；空上下文没有 GPU 队列，这条命令只用于满足 DDI 约定）。RkgSubmitNull 在这个 DMA
// 按序执行的位置用 CPU 完成拷贝/填充。记录占 336 B，正好是空上下文私有数据的全部
// （RKG_USRCTX_PRIVATE_DATA_SIZE = sizeof(RKG_SUB_PRIV)，见 ddi.c 的空上下文私有数据定义）。
#define RKG_DISP_BLT_MAGIC        0x544C4244u  // 'DBLT'
#define RKG_DISP_BLT_DMA_MAGIC    0x414D4442u  // 'BDMA'：pDmaBuffer 里的标记命令
#define RKG_DISP_BLT_KIND_BLT     1u
#define RKG_DISP_BLT_KIND_FILL    2u
#define RKG_DISP_BLT_OPS_MAX      6u           // 记录里能放下的子矩形数（GDI 路径只发 1 个）
#define RKG_DISP_BLT_BPP          32u          // 只支持 32 位 RGB
#define RKG_DISP_BLT_LAYOUT_NONE  0u
#define RKG_DISP_BLT_LAYOUT_INFO  1u           // pAllocationInfo（DXGK_PRESENTALLOCATIONINFO[]），唯一的读法

// RKG_DISP_BLT_RECT 在 dispout_calc.h（四个 int32_t）。它与 SDK 的 RECT 逐字段同偏移，DDI 入参里的 RECT 只经
// RkgDispBltRectOf 按指针读成它，不逐字段拷贝。
C_ASSERT(sizeof(RKG_DISP_BLT_RECT) == sizeof(RECT));
C_ASSERT(FIELD_OFFSET(RKG_DISP_BLT_RECT, left) == FIELD_OFFSET(RECT, left) &&
         FIELD_OFFSET(RKG_DISP_BLT_RECT, top) == FIELD_OFFSET(RECT, top) &&
         FIELD_OFFSET(RKG_DISP_BLT_RECT, right) == FIELD_OFFSET(RECT, right) &&
         FIELD_OFFSET(RKG_DISP_BLT_RECT, bottom) == FIELD_OFFSET(RECT, bottom));
C_ASSERT(sizeof(((RECT *)0)->left) == sizeof(int32_t));

FORCEINLINE const RKG_DISP_BLT_RECT *
RkgDispBltRectOf (_In_opt_ const RECT *R)
{
  return (const RKG_DISP_BLT_RECT *)R;
}

typedef struct _RKG_DISP_BLT_OP {
  RKG_DISP_BLT_RECT Src;                       // 源矩形（fill 时不用）
  RKG_DISP_BLT_RECT Dst;                       // 目的矩形
  ULONG             Color;                     // ColorFill 的 32 位颜色
  ULONG             Reserved;
} RKG_DISP_BLT_OP;

typedef struct _RKG_DISP_BLT_REC {
  ULONG             Magic;                     // RKG_DISP_BLT_MAGIC（RkgSubmitNull 先核它）
  ULONG             Size;                      // sizeof(RKG_DISP_BLT_REC)
  ULONG             Kind;                      // RKG_DISP_BLT_KIND_*
  ULONG             Bpp;                       // 32
  ULONG             Layout;                    // RKG_DISP_BLT_LAYOUT_*（日志）
  ULONG             SrcSeg;                    // 源段号，取自分配记录（1 = 系统内存，2 = 可扫描块）
  ULONG             DstSeg;                    // 目的段号，取自分配记录
  ULONG             SrcSysSeg;                 // 系统在 pAllocationInfo 里给的源段号（只用于对照日志）
  ULONG             DstSysSeg;                 // 系统给的目的段号（只用于对照日志；开发板是 0）
  ULONG             OpCount;
  ULONG             SrcWidth;                  // 源分配宽高（像素）
  ULONG             SrcHeight;
  ULONG             DstWidth;
  ULONG             DstHeight;
  ULONG             SrcPitch;                  // 字节
  ULONG             DstPitch;
  ULONG64           SrcVa;                     // 源 GPU VA（分配起点）
  ULONG64           DstVa;
  ULONG64           DstPa;                     // 目的 PA（pAllocationInfo 里给的；0 = 没有）
  ULONG64           hKmdProcess;               // 源 GPU VA 所属进程（RkgProcessQueryPt 用）
  RKG_DISP_BLT_OP   Ops[RKG_DISP_BLT_OPS_MAX];
} RKG_DISP_BLT_REC, *PRKG_DISP_BLT_REC;

C_ASSERT(sizeof(RKG_DISP_BLT_RECT) == 16u);
C_ASSERT(sizeof(RKG_DISP_BLT_OP) == 40u);
C_ASSERT(sizeof(RKG_DISP_BLT_REC) == 336u);

// Present 往 pDmaBuffer 写的标记命令。空上下文不执行它，只让系统看到 DMA 长度非 0；
// 记录仍在私有数据里，执行由 RkgSubmitNull 按记录做。16 B 保证常见的 DMA 对齐要求。
typedef struct _RKG_DISP_BLT_DMA_CMD {
  ULONG             Magic;                     // RKG_DISP_BLT_DMA_MAGIC
  ULONG             Size;                      // sizeof(RKG_DISP_BLT_DMA_CMD)
  ULONG             Kind;                      // RKG_DISP_BLT_KIND_*
  ULONG             Reserved;
} RKG_DISP_BLT_DMA_CMD, *PRKG_DISP_BLT_DMA_CMD;

C_ASSERT(sizeof(RKG_DISP_BLT_DMA_CMD) == 16u);

// 联合体的两种布局探测结果（ddi.c 的拒绝日志与 dispout_blt.c 共用一份解码）。
typedef struct _RKG_DISP_BLT_PROBE {
  ULONG   Layout;                              // RKG_DISP_BLT_LAYOUT_*
  ULONG   SrcSeg;                              // 分配记录里的段号（Present 校验与日志）
  ULONG   DstSeg;
  ULONG   SrcSysSeg;                           // 系统给的 SegmentId（只用于对照日志）
  ULONG   DstSysSeg;
  HANDLE  SrcHandle;                           // 打开句柄（RKG_ALLOC_OPEN*）
  HANDLE  DstHandle;
  ULONG64 SrcVa;
  ULONG64 DstVa;
  ULONG64 DstPa;
} RKG_DISP_BLT_PROBE;

// ---- 系统内存一侧的走表缓存与按物理地址读（RkgDispBltReadVa） --------------------------------------------------
// 源与目的都在 VidMm 的光圈段分配里：只有 GPU VA 与走表得来的物理地址，没有 CPU 地址。源按物理地址读
// （MmCopyMemory，MM_COPY_MEMORY_PHYSICAL），不建 MDL、不建系统映射；目的要写，仍要一份 MDL 系统映射
// （MmCopyMemory 的 TargetAddress 是虚拟地址，没有按物理地址写的入口）。放在本头是为了让主机单测直接调
// RkgDispBltReadVa：走表缓存是 4 KiB 的叶表副本，测试自己清零一份就够。
typedef struct _RKG_DISP_BLT_WALK {
  ULONG64                      Root;                       // 分页进程根表 PA
  ULONG64                      Leaf;                       // 最近读过的叶表 PA（0 = 空）
  ULONG64                      Pte[512];                   // 叶表整页（512 项 × 8 B）
  const PHYSICAL_MEMORY_RANGE *Ram;                        // MmGetPhysicalMemoryRanges 的表（调用方持有）
} RKG_DISP_BLT_WALK, *PRKG_DISP_BLT_WALK;

// ---- 打开句柄 → 分配表面描述（只读；Present 校验用） ------------------------------------------------------
// alloc.c 的 RkgAllocQueryOpen 只认本驱动的 RKG_ALLOC_OPEN；Out 清零后填 RKG_ALLOC 的只读字段。
// 与 wddmif.h §9.2 的 RKG_ALLOC_INFO（分页路径的分配快照）不是同一个结构，名字必须分开。
typedef struct _RKG_DISP_BLT_ALLOC {
  ULONG   Width;
  ULONG   Height;
  ULONG   Format;                              // D3DDDIFORMAT
  ULONG   Pitch;                               // 字节
  ULONG   StdType;                             // D3DKMDT_STANDARDALLOCATION_TYPE（0 = 普通 UMD 分配）
  ULONG   Surf;                                // 非 0 = UMD 建的共享表面
  ULONG   PreferredSeg;
  ULONG   SegSet;                              // 读/写段集合位图（0x1 = 光圈段；退役连续块之后只有第 1 段）
  ULONG   ResSeg;
  ULONG64 Size;
  ULONG64 ResAddr;
  LONG    Resident;
  LONG    Destroyed;
  ULONG   Stereo;                               // 1 = 立体两层表面（RKG_SURF_PRIV 的立体位且分配核对合格）
  ULONG64 RightOffset;                          // 右视图在分配内的起点（字节）；非立体为 0
  ULONG   Layout;                               // 表面布局（RKG_DISP_LAYOUT_*）：0 = 线性、1 = AFBC
} RKG_DISP_BLT_ALLOC, *PRKG_DISP_BLT_ALLOC;

// ---- dispout_vop2.c ------------------------------------------------------------
// VOP2 寄存器访问层：本驱动对 VOP2 主窗的读写都经这几个函数。Ctx 是 PRKG_DISP。偏移超出映射长度或不是 4 字节
// 对齐时，写丢弃、读回 0。任意 IRQL，不拿锁、不分配。
//   WriteReg：写硬件，偏移在缓存区间内时同时记下写入值。
//   ReadReg：读硬件（读回核对、读生效值用）。
//   ReadCached：读改写的底值。缓存区间内回记下的值（写后、CFG_DONE 生效之前也是新值），没有记下时读硬件并填入；
//     区间外读硬件。
//   WriteMasked：一笔读改写（Mask 为 0xFFFFFFFF 时整字写），底值取 ReadCached，回写入的整字。
//   WriteTable：按写表逐笔 WriteMasked（不发 CFG_DONE）。
//   CacheDrop：清空缓存与两个层序寄存器的记录（PASSIVE，恢复接管之前调；这时没有并发的写入方）。
//   OvlRead：OVL_LAYER_SEL 或 OVL_PORT_SEL 最后写入的值（没有记录时读硬件并记下）；别的偏移读硬件。层序计划以它为底。
VOID RkgDispVop2WriteReg(_In_ void *Ctx, _In_ uint32_t Off, _In_ uint32_t Val);
uint32_t RkgDispVop2ReadReg(_In_ void *Ctx, _In_ uint32_t Off);
uint32_t RkgDispVop2ReadCached(_In_ void *Ctx, _In_ uint32_t Off);
uint32_t RkgDispVop2WriteMasked(_Inout_ PRKG_DISP Disp, _In_ uint32_t Off, _In_ uint32_t Mask, _In_ uint32_t Val);
VOID RkgDispVop2WriteTable(_Inout_ PRKG_DISP Disp, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N);
VOID RkgDispVop2CacheDrop(_Inout_ PRKG_DISP Disp);
uint32_t RkgDispVop2OvlRead(_Inout_ PRKG_DISP Disp, _In_ uint32_t Off);
// PASSIVE 一侧的写组与本口 CFG_DONE：经 RkgDxgkSynchronize 在中断同步里整组写进影子寄存器再提交，与 DIRQL 的翻页
// 串行；中断没连上时直接写。不等提交位自清。N 可以为 0（只提交）。返回 FALSE = 参数不合格、一笔都没写。
// 调用方不高于 DISPATCH。慢路径通常经下面的 RkgDispVop2Settle 用它。
BOOLEAN RkgDispVop2CommitSync(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_opt_(N) const RKG_DISP_WIN_WRITE *W,
                              _In_ ULONG N);
// 慢路径的一笔写组：写、提交、等、读回（PASSIVE；带 RKG_DISP_SETTLE_NOWAIT 时不高于 DISPATCH）。写组与本口 CFG_DONE
// 经 RkgDispVop2CommitSync 发出，再等生效（缺省等本口提交位自清；RKG_DISP_SETTLE_MST 时等本口桌面窗口的 MST 读回
// 等于 Pa），RKG_DISP_SETTLE_CHECK 时按写组读回比对，RKG_DISP_SETTLE_LOG 时写之前逐笔记一行。返回 TRUE = 生效且读回一致。
#define RKG_DISP_SETTLE_LOG     0x1u   // 写之前逐笔记一行（Tag、名字、写前缓存值、写入值与掩码）
#define RKG_DISP_SETTLE_CHECK   0x2u   // 生效之后按写组读回比对（同一偏移只比最后一笔）
#define RKG_DISP_SETTLE_MST     0x4u   // 等 MST 读回等于 Pa；不置时等本口提交位自清
#define RKG_DISP_SETTLE_NOWAIT  0x8u   // 只发出、不等
#define RKG_DISP_VOP2_GROUP_MAX 32u    // 带 LOG 或 CHECK 的写组最多的笔数
typedef struct _RKG_DISP_VOP2_SETTLE {
  ULONG   Polls;       // 轮询次数
  ULONG   ElapsedMs;   // 等了多久
  ULONG   Last;        // 最后一次读回（等 MST 时是 MST，否则是 CFG_DONE）
  ULONG   CfgDone;     // 等完时的 CFG_DONE
  ULONG   Bad;         // 读回不一致的笔数（没生效时为写组笔数；没发出时同样为写组笔数）
  BOOLEAN Ok;          // 写组已发出并生效（NOWAIT 时为已发出）
} RKG_DISP_VOP2_SETTLE;
BOOLEAN RkgDispVop2Settle(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_opt_(N) const RKG_DISP_WIN_WRITE *W,
                          _In_ ULONG N, _In_ uint32_t Flags, _In_ ULONG64 Pa, _In_opt_ PCSTR Tag,
                          _In_reads_opt_(N) const PCSTR *Names, _Out_ RKG_DISP_VOP2_SETTLE *Out);
// RkgDispVop2Wait 每两步之间等 5 ms（RKG_DISP_VOP2_POLL_INTERVAL_MS）用的高分辨率定时器到期回调：上下文是 PRKG_DISP，
// 只置 Vop2Tick（dispout_vop2.c）。定时器在 RkgDispCreate 分配、RkgDispDestroy 删除。
EXT_CALLBACK RkgDispVop2TimerFire;
// 接管时的只读快照——第一个口 ESMART2 的 MST 与 VP2 的 DSP_CTRL（standby 位）。不写任何寄存器。
VOID RkgDispVop2ReadPort0(_In_ PRKG_DISP Disp, _Out_ ULONG64 *Mst, _Out_ ULONG *DspCtrl);
ULONG64 RkgDispReadBase(_In_ PRKG_DISP Disp, _In_ ULONG Port);
// 关一个口的当前桌面窗口：只清使能位，与本口 CFG_DONE 经中断同步一起发出；Wait 时在 PASSIVE 轮询提交位自清。
// 返回 FALSE 时 *Why 是原因。换模式第 6 步、显示器关停与慢路径超时用它。PASSIVE（Wait 为 FALSE 时不高于 DISPATCH）。
BOOLEAN RkgDispDeskClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Wait, _Out_opt_ ULONG *Polls,
                         _Out_opt_ ULONG *ElapsedMs, _Out_ PCSTR *Why);
// 开一个口的当前桌面窗口：只把使能位写 1（与 RkgDispDeskClose 同一组笔），与本口 CFG_DONE 经中断同步一起发出，不等。
// 源可见性由 FALSE 变 TRUE 时用：关着期间翻页仍然写了窗口表与地址，只差使能位。返回 FALSE 时 *Why 是原因。不高于 DISPATCH。
BOOLEAN RkgDispDeskOpen(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PCSTR *Why);
// 口 Port 现在为它提供画面的源被系统置为不可见（SrcHidden）：翻页与绑定写窗口表时把使能位写 0，光标与叠加平面不开。任意 IRQL。
BOOLEAN RkgDispPortHidden(_In_ PRKG_DISP Disp, _In_ ULONG Port);
// 桌面窗口的写法（两个口相同）。窗口由本驱动描述时，每一笔翻页写整张窗口表（RkgDispIssueDeskTable：整张线性表或
// AFBC 表、转换位与可见性），与本帧地址同一笔 CFG_DONE；窗口不归本驱动描述时（第一个口沿用固件窗口、第二个口还没绑
// 桌面）只写扫描地址（RkgDispIssueBaseLayout：线性一笔、AFBC 两笔 MST 与 HDR_PTR）。两者只写不等，可在 DIRQL 调用。
// 慢路径（PASSIVE）是 RkgDispSwitchDesk：同样两种写法，经 RkgDispVop2Settle 发出并等 MST 读回；超时时只写地址的一支
// 写回旧地址，整张表的一支关窗口（下一笔翻页写整张表重开）。RkgDispSwitchScanBase 是它"只写地址、线性"的入口。
// 一块要写进桌面窗口的缓冲：布局与格式决定写哪张表；几何给整张表用：Width/Height 是窗口的源宽高（也是目标矩形），
// BufW/BufH 是分配宽高（AFBC 要求两者相等），Pitch 是这块缓冲的行距（线性表写进 VIR；AFBC 表自己按 Wb × 64 算）。
typedef struct _RKG_DISP_DESK_BUF {
  uint32_t Layout;     // RKG_DISP_LAYOUT_*
  uint32_t Format;     // D3DDDIFMT_*
  uint32_t Width;      // 窗口源宽高
  uint32_t Height;
  uint32_t BufW;       // 分配宽高
  uint32_t BufH;
  uint32_t Pitch;      // 这块缓冲的行距（字节）
} RKG_DISP_DESK_BUF, *PRKG_DISP_DESK_BUF;
// 每帧的轻量路径：TRUE = 写了，FALSE = 参数不合格、一笔都没写（写一行原因，翻页据此计拒绝）。
BOOLEAN RkgDispIssueBaseLayout(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ ULONG Layout);
// 蓝屏画面钉住线性口：按读回地址写一张线性整表（几何取本口的窗口几何记录）与本口 CFG_DONE，不按可见性清使能位。
// 表排不出来时一笔不写、返回 FALSE。任意 IRQL，不分配、不拿锁、不写日志。dispout_vop2.c 实现。
BOOLEAN RkgDispVop2BsDeskTable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                               _In_ ULONG64 Pa);
BOOLEAN RkgDispIssueDeskTable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                              _In_ ULONG64 Pa);
// 排本口桌面窗口的整张写清单（Cluster 13 笔线性或 20 笔 AFBC，Esmart 11 笔线性）。回笔数，0 = 参数不可用。
// 慢路径的写点预核与 RkgDispIssueDeskTable 用同一个函数，两处的判据不会漂移。
uint32_t RkgDispVop2DeskTableWrites(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                                    _In_ ULONG64 Pa, _Out_ RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max);
// How：RKG_DISP_DESK_SW_ADDR = 只写地址（按 Buf->Layout），其余 = 整张表。STATUS_SUCCESS = MST 读回确认；
// STATUS_INVALID_PARAMETER = 清单排不出来，一笔没写；STATUS_UNSUCCESSFUL = 超时，*Undone 回补救（写回旧地址或关窗口）
// 是否生效。InjectTimeout 为 TRUE 时写入并确认之后仍按超时处理（上板开关 FlipRejectOnce 的值 3）。Undone 可为 NULL。
NTSTATUS RkgDispSwitchDesk(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf,
                           _In_ ULONG How, _In_ BOOLEAN InjectTimeout, _Out_opt_ BOOLEAN *Undone);
// 只写地址（线性）的慢路径：STATUS_SUCCESS = 新地址已确认；RollbackOk 只在失败时有意义——TRUE = 旧地址已回写并确认，
// FALSE = 回写跳过或也没确认。RollbackOk 可为 NULL。
NTSTATUS RkgDispSwitchScanBase(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa,
                               _Out_ BOOLEAN *RollbackOk);
// 读 SYS_STATUS0（只读，任意 IRQL）。整张 Cluster 表的电源核对用它；VOP2 没映射时返回 0（写表会拒绝）。
uint32_t RkgDispReadSysStatus0(_In_ PRKG_DISP Disp);

// ---- dispout_dpsurf.c ----------------------------------------------------------
// 源 2（目标 2，DP）桌面缓冲的记录：翻页写成之后记下这块缓冲的布局、格式、分配宽高与行距（dispout_flip.c 的
// RkgDispFlipDp 一支与复制到目标 2 的源 0/1），点亮 VP0 在写 CLUSTER0 的窗口之前按扫描地址取回（dispout_vop2.c 的
// RkgDispDpLightUp；dispout_dptgt.c 的电源请求也读）。写入在中断同步里的翻页路径，读取在 PASSIVE；记录按扫描地址
// 匹配，写与读之间的并发用序号挡（写到一半的记录不回）。三个函数只用 Interlocked 原语：任意 IRQL，不取锁、不写日志。
//   * RkgDispDpSurfNote：整份记下一块缓冲；Pa 为 0 时把记录作废。
//   * RkgDispDpSurfRefresh：记录里的地址被这一笔翻页的缓冲用上时按这一笔的描述重写；布局既不是线性也不是 AFBC 时作废。
//   * RkgDispFlipDpSurface：返回 1 = 记下的地址与 Pa 相同，五个出参已填；返回 0 = 没有同一地址的记录（调用方按线性、
//     提交模式的宽高与行距写）。
VOID RkgDispDpSurfNote(_In_ ULONG64 Pa, _In_ uint32_t Layout, _In_ uint32_t Format, _In_ uint32_t BufW,
                       _In_ uint32_t BufH, _In_ uint32_t Pitch);
VOID RkgDispDpSurfRefresh(_In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf);
uint32_t RkgDispFlipDpSurface(uint64_t Pa, uint32_t *Layout, uint32_t *Format, uint32_t *BufW, uint32_t *BufH,
                              uint32_t *Pitch);

// 第二个口桌面窗口的绑定按（窗口, 端口）取参数（窗口参数表与纯函数见上面的 dispout_calc.c 一节）。
// Bind：层序（RkgDispVop2OvlApply：OVL_CTRL 的生效端口、port mux 先生效、再写层序）与窗口的写表、混合器、BG_MIX_CTRL 的
// bg_dly 与 PRE_SCAN_HTIMING 排成一个写组，连同本口 CFG_DONE 经中断同步一笔写完，再等提交位自清并读回；
// 返回 TRUE = 写入与读回都一致。桌面窗口提交确认之后按同一条路径绑本口的光标图层（RkgDispCursorLayerBind）。
// 几何（宽、高）与 pre-scan 的行同步宽度按 Mode（EDID 模式）取；行距取 Pitch（要扫的那块缓冲的行距，
// 端口 1 的调用方给源提交的行距，它等于系统给主表面分配的行距），长度下限按这两样算；
// 端口要先点亮（RkgDispVpLit），否则拒绝。只收端口 1：第一个口的桌面窗口由接管与翻页写，光标图层走 RkgDispCursorLayerBind。
// Unbind：先撤回本口的光标图层与叠加窗口，再只关本窗口（经中断同步），不动槽与 port mux（回收要连带挪后面口的槽）。
// PASSIVE，调用者持 Disp->Lock。
// 按窗口几何绑定（RKG_DISP_WIN_GEOM，含源宽高、源行距、本口有效区与缩放计划）：
// Mode 只用来取 pre-scan 的行同步宽度；行距与几何取 Geom，缓冲长度下限按源的整面算。第二个口的桌面绑定走它。
// PASSIVE，调用者持 Disp->Lock。缓冲宽高取 Geom 的源宽高（第二个口是源提交的模式）；当前布局是 AFBC 时按它判
// 宽高是否等于新几何。
BOOLEAN RkgDispLayerBindGeom(_Inout_ PRKG_DISP Disp, _In_ ULONG Window, _In_ ULONG Port, _In_ ULONG64 Pa,
                             _In_ ULONG Len, _In_opt_ const RKG_DISP_EDID_MODE *Mode,
                             _In_ const RKG_DISP_WIN_GEOM *Geom);
VOID RkgDispLayerUnbind(_Inout_ PRKG_DISP Disp, _In_ ULONG Window, _In_ ULONG Port);

// ---- dispout_cursor.c：硬件光标图层 ----------------------------------------------------------------------------------
// Start：HwCursor = 1 时由 RkgDispStart 在接管第一个口之后调。取 64 KiB 非分页页映射到自管区 IOVA 0x0040_0000，
// 清成全透明，再绑第一个口的光标图层（RkgDispCursorLayerBind）。缓冲取不到或绑定被拒时只记日志，系统照旧用软件光标。
// Stop：RkgDispStop 的光标一步调，光标没绑时是空操作。两者都在 PASSIVE、设备启停的单线程里，不拿 Disp->Lock。
VOID RkgDispCursorStart(_Inout_ PGPU_DEVICE Dev);
VOID RkgDispCursorStop(_Inout_ PRKG_DISP Disp);
// 整组写回之后的光标一步。Kind 是 RKG_DISP_RESTORE_KIND_*：写回已把光标窗口关掉，先只改记录
// （RkgDispCursorLayerForget）；换模式失败与 10 秒重写回之后，写回那一笔 CFG_DONE 已自清（Committed）时按同一条绑定路径
// 重绑（RkgDispCursorLayerBind），再按当前形状与位置写窗口；没自清时不重绑、记为不可用并写一行 W；停止设备不重绑。
// 前两种调用方持 Disp->Lock，停止设备在启停的单线程里。PASSIVE。
VOID RkgDispCursorAfterRestore(_Inout_ PRKG_DISP Disp, _In_ uint32_t Kind, _In_ BOOLEAN Committed);
// 光标图层（dispout_vop2.c），两个口同一条路径：光标窗口（RkgDispCalcCursorWindowOf）作本口最上层的普通平面。
// Bind：按 RkgDispCalcCursorPlan 算层序与混合器；只读核对窗口关着、ESMART 电源域开着、窗口在读通道号表里的两个号与同一
// 总线上开着的窗口不重号；层序要改时先经 RkgDispVop2OvlApply；再把窗口身份三笔（读通道号、总线号、窗口延迟，
// RkgDispCalcMpoEnableIds）、混合器的四个 Alpha、关着的窗口 11 笔（与 BG_MIX_CTRL、PRE_SCAN_HTIMING，层序改了时）排成一个
// 写组，连同本口 CFG_DONE 经中断同步一笔写完，等自清并读回。任一条核对不过时一笔不写、记为不可用（Failed）；写后失败
// 当场撤回。第一个口在 RkgDispCursorStart（设备启停的单线程，不拿锁）与整组写回之后调，第二个口在桌面窗口绑上之后调
// （持 Disp->Lock）。Unbind：关窗口（一个写组）、再把混合器的 Alpha 与两个读通道号写回绑定前的值（一个写组）；没绑时
// 只写回还没写回的读通道号；可重复调。Forget：整组写回已把光标窗口关掉之后只改记录（不写寄存器），读通道号的撤回值
// 留给之后的撤回。三者 PASSIVE。
BOOLEAN RkgDispCursorLayerBind(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispCursorLayerUnbind(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispCursorLayerForget(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 一个口的光标图层刚绑上（第二个口随桌面窗口重绑）之后，按为本口提供画面的源当前的形状与位置把窗口写一遍。
// PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorPortRefresh(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 一个口的光标图层撤回之后清本口窗口的记录（窗口已由撤回关掉）。调用方持 Disp->Lock。
VOID RkgDispCursorPortClosed(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 第一个口换模式与关停在进待机之前只关本口的光标窗口（WIN_EN 写 0、CursorPort[].WinOn 清 0），不撤回图层，Bound 不变；
// 换模式成功之后由 PortOn 按当前形状与位置重开（不重绑，记录里的缩放标志留着）。光标没开或图层没绑时两者都是空操作。
// What 是日志里的场合。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorPortOff(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What);
VOID RkgDispCursorPortOn(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What);
// 当启动接管时第一个口处于不出帧态而延后了光标图层绑定，待第一个口点亮或唤醒恢复出帧后补做一次绑定。
// PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorPort0BindIfNeeded(_Inout_ PRKG_DISP Disp);
// 源可见性变了之后，把这个源接着的每个口的光标窗口按当前状态写一遍（不可见时关）。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorSourceRefresh(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
// 源进入立体输出时作废旧形状并关掉它接着的 HDMI 口光标窗口；不恢复旧形状，等系统下一次形状调用。PASSIVE，
// 调用方持 Disp->Lock。
VOID RkgDispCursorStereoYield(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
// 把一个源接着的口上开着的叠加窗口全部关掉（每口一笔 CFG_DONE），写、CFG_DONE 与记账在同一次中断同步里做，与翻页和
// ISR 的锁存串行；PASSIVE 时经 RkgDxgkSynchronize，已在中断同步里或中断没连上时直接写。源置为不可见、关平面时用。
// dispout_flip.c 实现。
VOID RkgDispMpoSourceClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
// 只关一个口上开着的叠加窗口（为本口提供画面的源、只这一个口），同一条中断同步路径，本口一笔 CFG_DONE、不等。第一个口换模式
// 与关停在进待机之前、关桌面窗口的同一处调：参考停用 CRTC 时先停用其上的全部平面。PASSIVE。dispout_flip.c 实现。
VOID RkgDispMpoPortClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 设备启动与回到 D0 时把全部源置为不可见（WDK 的要求，系统渲染出第一帧之后置回可见）。Record：调用方持 Disp->Lock，
// 改记录并重写光标窗口；Apply：不持锁，关每个源接着的口的叠加窗口与桌面窗口、写一行日志。dispout_vidpn.c 实现。PASSIVE。
VOID RkgDispSourcesHideRecord(_Inout_ PRKG_DISP Disp);
VOID RkgDispSourcesHideApply(_Inout_ PRKG_DISP Disp, _In_ PCSTR Where);
// 轮询本口的提交位直到自清（100 ms 预算、5 ms 一步）；TRUE = 已自清。只在 PASSIVE 调（会睡）。dispout_vop2.c 实现。
BOOLEAN RkgDispVpPollCfgDone(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ ULONG *Polls, _Out_opt_ ULONG *ElapsedMs);
// 本口的提交位：bit(VP 号)。写 CFG_DONE 时置上，硬件取走影子寄存器后自清，读回只剩使能位 bit15
// （提交轮询与帧起点中断的生效确认共用）。
#define RKG_DISP_VOP2_CFG_DONE_BIT(Port)    (1u << (RkgDispPortHw[(Port)].Vp))

// ---- dispout_blt.c：Blt / ColorFill Present --------------------------------------------------------------
// Probe：按 pAllocationInfo 取源与目的（读哪几项按项数与标志）；1 = 认出（Probe 填好），0 = 项数不够或句柄不是本驱动的分配。
// 本函数是 pAllocationInfo 唯一的读者：返回 0 而项数够时，要读的那几项的句柄原值仍填进 SrcHandle / DstHandle（只供日志），
// 其余字段为 0、Layout 为 RKG_DISP_BLT_LAYOUT_NONE。
BOOLEAN RkgDispBltProbe(_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_PRESENT *P, _Out_ RKG_DISP_BLT_PROBE *Probe);
// RkgAllocQueryOpen：分配打开句柄（DXGK_PRESENTALLOCATIONINFO.hDeviceSpecificAllocation）→ 只读表面描述；不是本驱动的
// 打开句柄、分配已销毁或不属于 Dev 时返回 STATUS_INVALID_HANDLE。alloc.c 实现。
NTSTATUS RkgAllocQueryOpen(_In_opt_ HANDLE hOpen, _In_opt_ PGPU_DEVICE Dev, _Out_ PRKG_DISP_BLT_ALLOC Info);
// Present：校验标志、布局、格式、段与矩形，把要做的拷贝/填充记进 P->pDmaBufferPrivateData，并往 P->pDmaBuffer
// 写一条 RKG_DISP_BLT_DMA_CMD 后前移指针。成功返回 STATUS_SUCCESS（像素在提交路径里才写）；DMA 空间不足回
// STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER（系统会换更大的缓冲重试）；其余失败时 *Why 给静态原因串，返回
// NOT_SUPPORTED（能力不支持）或 INVALID_PARAMETER（参数不合格）。
// 段号取自打开句柄对应的分配记录，不用系统在联合体里给的 SegmentId（开发板是 0）。
// hKmdProcess 是 hContext 所属设备记的进程句柄（C->Device->hKmdProcess），记录里存一份供执行时走页表。
// 成功时记录写好就当场登记（host_gdi.h 的 RkgGpuGdiRecRegister，转调 hwq.c 的 RkgHwqGdiRecRegister；登记的是栈上
// 那一份）；Owner 是交帧的上下文，只进登记的日志。
NTSTATUS RkgDispBltPresent(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hKmdProcess, _In_ const VOID *Owner, _Inout_ DXGKARG_PRESENT *P,
                           _Out_ PCSTR *Why);
// 系统内存一侧按物理地址读 [Va, Va+Bytes)：逐页走表取物理地址、页内一次 MmCopyMemory(MM_COPY_MEMORY_PHYSICAL)，
// 不建 MDL、不建系统映射、不借 MDL_PAGES_LOCKED。页在真正读之前才走表，走表与读之间只有一次 MmCopyMemory 的距离。
// W 由调用方清零一次、按 op 复用（RKG_DISP_BLT_WALK）。返回 FALSE 时 *WhyOut 给原因：走表读不出
// （system memory page not mapped）、页内偏移对不上（system memory page is not page aligned）、超出 GPU 可寻址
// 范围（system memory page is above the GPU address limit）、不在物理内存表里（system memory page is not in the
// managed physical memory）、或按物理地址只拷到一部分（the physical copy came back short）。PASSIVE
// （MmCopyMemory 不高于 APC_LEVEL）。非 static：主机单测（test_kmd_disp）直接调。
_Success_(return != FALSE) BOOLEAN RkgDispBltReadVa(_Inout_ PRKG_DISP_BLT_WALK W, _In_ ULONG64 Va, _In_ ULONG64 Bytes,
                         _Out_writes_bytes_(Bytes) PVOID Buf, _Out_ PCSTR *WhyOut);
// Execute：只执行已认领的拷贝。调用方（hwq_exec.c 的 RkgHwqExecGdiRecord 经 RKG_CORE_HOOKS.DispBltExec 调到这里，
// 空上下文与 GDI 队列都经它）把私有数据里的记录拷到栈上，与 RkgDispBltPresent 的登记逐字节相同才认领并交来这份
// 拷贝；本函数在 PagingLock 下按序完成其中的拷贝/填充，
// 先复核 magic/size/矩形，PASSIVE 才做。Fence 只用于限频日志里的 #fence，不参与地址计算。
NTSTATUS RkgDispBltExecute(_In_ PGPU_DEVICE Dev, _In_ ULONG Fence, _In_ const RKG_DISP_BLT_REC *Rec);
// 普通上下文的 Blt 被拒时的诊断。按 hKmdProcess 的 GPU 页表逐个查 Va[i] 是否映射，走表与 Execute 同一套；
// 只读页表，不改页表、不建映射，PASSIVE 才查。State[i] 取 RKG_DISP_BLT_MAP_*，Pa[i] 是映射到的物理地址。
// 取不到根表或内存时全部记 NA，返回失败码，*Why 给静态原因串。
#define RKG_DISP_BLT_APP_LOG_FIRST 8u          // 普通上下文 Blt 被拒的详情行只记前 8 条
#define RKG_DISP_BLT_MAP_NA        0u          // 没查：VA 为 0，或取不到根表
#define RKG_DISP_BLT_MAP_YES       1u          // 4 级都走通，叶表项有效
#define RKG_DISP_BLT_MAP_NO        2u          // 某一级表项无效，或表页读不到
NTSTATUS RkgDispBltQueryMapped(_In_opt_ HANDLE hKmdProcess, _In_ ULONG Count, _In_reads_(Count) const ULONG64 *Va,
                               _Out_writes_(Count) ULONG *State, _Out_writes_(Count) ULONG64 *Pa, _Out_ PCSTR *Why);

// ---- 混合器编号 ----------------------------------------------------------------------------------------

// dispout_cursor.c：端口 0 恢复之后的补写。关闭期间跳过光标的寄存器写入（CFG_DONE 不自清，会等满轮询预算），
// 这里按当前形状与位置把窗口重写一遍（不等提交：位置更新本来不等，下一笔 CFG_DONE 会一起带上）。
// HwCursor = 0 或图层没绑时是空操作。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorAfterPowerOn(_Inout_ PRKG_DISP Disp);

// ---- DxgkDdiPresent 普通上下文的 GPU 拷贝路线（driver/dispout_pblt.c） -------------------------------------------
// 一帧的走法：布局探测认出两个打开句柄（调用方已调过 RkgDispBltProbe）→ 按句柄查分配记录取宽高、行距、格式 →
// RkgDispCalcPBltParams 核两块表面与两个矩形、计算每个子矩形的参数块 → RkgDispCalcPBltStream 编整帧参数与指令 →
// 参数块与指令区一次写进这次 Present 的 DMA 缓冲，DMA 私有数据写成带 RKG_SUB_F_PRESENT_BLT 的 RKG_SUB_PRIV。
// 参数块在 DMA 开头，指令区紧跟其后；记录的 StreamAddr 指向指令区，StreamSize 是指令区的字节数。pDmaBuffer 前移
// 参数块加指令区的总字节数，写入点落在指令区末尾：硬件调度下 SignalMonitoredFence 在这里追加 GPU 写值指令、把
// StreamSize 加长（hwq.c），软件调度下没有追加。DmaSize 与私有数据写入点不改。所有核对在写字节之前做完，任一项不符整帧拒绝。
//
// 地址从哪来：源与目的起点的 GPU 地址只能用 dxgkrnl 在联合体里给的值（pAllocationInfo 的 AllocationVirtualAddress）。
// 本驱动的分配记录里没有进程内的 GPU 地址，只有段号与段内地址（RKG_ALLOC.ResAddr）
// 所以宽高、行距、格式取自分配记录，地址没法从记录取。用户态给的任何地址
// （交帧的 pPrivateDriverData、登记里的两个模板流地址）都不参与算源与目的的地址；模板流地址只经 MOV48 装入 CALL 的目标寄存器对。
// 矩形同时按分配记录的宽高裁（纯函数里核），不做裁剪、不做拉伸。
//
// 补丁位置：WDDM 的 GPU 虚拟地址模式下 DXGKARG_PRESENT.pPatchLocationListOut 标为 Not used
// [SDK: d3dkmddi.h 的 DXGKARG_PRESENT]，所以这条路线一条补丁都不写，也不看 PatchLocationListOutSize。
#define RKG_DISP_PBLT_INSTRS      4u          // 每个子矩形四条指令：MOV48 参数、MOV48 模板、MOV32 长度、CALL
#define RKG_DISP_PBLT_INSTRS_BYTES 32u        // 四条指令按 8 字节编码
#define RKG_DISP_PBLT_OP_BYTES    96u         // 一个子矩形的 DMA 占用（参数块 64 + 四条指令 32）
#define RKG_DISP_PBLT_ALL_BYTES   584u        // 六个子矩形的总占用上限（6 × 96，加指令区开头的 REQ_RESOURCE 8）
#define RKG_DISP_PBLT_DMA_ALIGN   64u         // 提交路径要求 StreamAddr 64 字节对齐：DMA 地址按 64 对齐，指令区在
                                             // Ops × 64 字节的参数块之后，仍 64 字节对齐；StreamSize 是 8 的倍数
#define RKG_DISP_PBLT_LOG_FIRST   8u          // 帧级日志：前 8 条逐条，之后每 256 条一条
#define RKG_DISP_PBLT_LOG_EVERY   256u

// 本路线自己判出的拒绝原因串（静态表的返回值；日志用，不打印数字）
const char *RkgDispPBltWhyName(_In_ ULONG Index);

// 写好一帧之后的数（调用方记日志用）
typedef struct _RKG_DISP_PBLT_DONE {
  ULONG   Ops;           // 写出的子矩形数（1～RKG_DISP_PBLT_OPS_MAX）
  ULONG   Bytes;         // 命令流字节数（8 + Ops × 32），等于记录的 StreamSize；pDmaBuffer 前移量是 8 + Ops × 96
  ULONG64 StreamVa;      // 命令流的 GPU 地址（= 这次 DMA 缓冲的 GPU 地址 + Ops × 64）
  ULONG   TemplateSize;  // 用到的模板流长度
  ULONG   Rb;            // 1 = 用了红蓝交换模板
  ULONG   Conv;          // 1 = 用了 10 位转换模板（参数块 Reserved[0] 带目的字节序）
} RKG_DISP_PBLT_DONE;

// Pblt：普通上下文的 Blt 走 GPU 拷贝。Reg 是调用方在上下文锁下拷出来的登记副本，Probe / Known 是布局探测结果。
// 返回 STATUS_SUCCESS 时 DMA 与私有数据都已写好、pDmaBuffer 已前移，Done 给日志用的数；DmaSize 装不下这次要写的
// 数量时返回 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER 且一个字节都没写（系统换更大的缓冲重试）；其余情形 *Why 给静态
// 原因串，返回 STATUS_NOT_SUPPORTED（这条路线不做）或 STATUS_INVALID_PARAMETER（参数不合格）。PASSIVE。
NTSTATUS RkgDispPBltPresent(_In_ PGPU_DEVICE Dev, _In_ const RKG_PRESENT_BLT_REG *Reg,
                            _In_ const RKG_DISP_BLT_PROBE *Probe, _In_ BOOLEAN Known,
                            _Inout_ DXGKARG_PRESENT *P, _Out_ RKG_DISP_PBLT_DONE *Done, _Out_ PCSTR *Why);

RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_OP_BYTES == sizeof(RKG_PRESENT_BLT_PARAMS) + RKG_DISP_PBLT_INSTRS_BYTES,
                      "one subrect costs a 64-byte params block plus four 8-byte instructions");
RKGPU_W_STATIC_ASSERT((sizeof(RKG_PRESENT_BLT_PARAMS) % RKG_DISP_PBLT_DMA_ALIGN) == 0u,
                      "the instruction range after Ops params blocks stays 64-byte aligned");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_ALL_BYTES == RKG_DISP_PBLT_OPS_MAX * RKG_DISP_PBLT_OP_BYTES + RKG_DISP_PBLT_REQ_RES_BYTES,
                      "six subrects plus the leading REQ_RESOURCE fit in 584 bytes");
RKGPU_W_STATIC_ASSERT((RKG_DISP_PBLT_INSTRS_BYTES & 7u) == 0u, "stream size stays a multiple of 8");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_I_COUNT == 9u, "nine reject counters");

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SUB_PACKET) == 32, "submit packet 8 x 4 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SUB_NULL == 0u && RKG_DISP_SUB_USER == 1u && RKG_DISP_SUB_PBLT == 2u &&
                      RKG_DISP_SUB_REJECT == 3u, "four submit classes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SUB_R_OK == 0u && RKG_DISP_SUB_R_COUNT == 5u, "five submit reject reasons");

// 系统缺省的直接翻转内存门槛：注册表 MemoryManager\DirectFlipMemoryRequirement 的单位是 MB，缺省 200。
// 判据按报给系统的段长算（硬件光标占尾部 64 KiB 之后的值）。
#define RKG_DISP_DFLIP_REQ_MB 200u

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SEG_IN) == 44, "segment input 11 x 4 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SEG_PLAN) == 44, "segment plan 11 x 4 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DFLIP_CAPS) == 8, "direct flip caps 2 x 4 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SEGDESC_PLAN) == 32, "aperture segment plan 8 + 8 + 8 + 4 + 4 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SEG_APERTURE == 1u && RKG_DISP_SEG_APERTURE_SET == 0x1u,
                      "aperture segment id and set bit");
RKGPU_W_STATIC_ASSERT(RKG_DISP_DFLIP_REQ_MB == 200u, "direct flip requirement defaults to 200 MB");

// RkgAllocQueryFlip：hAllocation（本驱动 CreateAllocation 回的句柄）→ 分配记录快照。DIRQL 安全：不拿锁、不分配、
// 不写日志。只读 Magic/PrivFlags/StdType/Surf/宽高/格式/行距/布局/色度起点/段/大小与归属进程的 PID。返回 STATUS_SUCCESS =
// 快照已填（字段可能仍是 0，调用点另判）；STATUS_INVALID_HANDLE = 句柄为空/不是本驱动记录；STATUS_DELETE_PENDING = 已销毁。
NTSTATUS RkgAllocQueryFlip(_In_opt_ HANDLE hAllocation, _In_opt_ PGPU_DEVICE Dev,
                           _Out_ RKG_DISP_FLIP_ALLOC *Out);

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_FLIP_ALLOC) == 88, "flip allocation snapshot 88 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Size) == 0 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, OwnerPid) == 8 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Magic) == 16 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Width) == 32 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Format) == 40 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, PreferredSeg) == 48 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Layout) == 60 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, ChromaOffset) == 64 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Stereo) == 72 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, RightOffset) == 80,
                      "flip allocation snapshot field offsets, same as dispout_calc.h and hosttest_core.c");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DFLIP_MODE) == 20, "flip mode input 5 x 4 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_STD_SHAREDPRIMARY == 1u && RKG_DISP_FLIP_CLASS_MAIN == 0u &&
                      RKG_DISP_FLIP_CLASS_DISPLAYABLE == 1u && RKG_DISP_FLIP_CLASS_OTHER == 2u &&
                      RKG_DISP_DFLIP_R_RECORD == 1u && RKG_DISP_DFLIP_R_10BIT_LINEAR == 7u &&
                      RKG_DISP_DFLIP_R_10BIT_WINDOW == 8u && RKG_DISP_DFLIP_R_COUNT == 9u,
                      "flip class and downgrade reason codes, same as H23");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_NOREC_COUNT == 4u, "four no-record causes");

// 每口"当前布局与格式"的记录（RKG_DISP.Desk.DeskState[Port]）的打包与解包。两个字段合成一个 LONG，
// 写入用 InterlockedExchange，读侧一次拿到一致的组合（翻页在 DIRQL 读，蓝屏路径在任意 IRQL 读）。
// 线性重开窗口（图层绑定、第一个口换窗、按快照写回）写的是 ARGB8888；记录里填它的
// D3DDDIFORMAT 值，不能填 0（0 表示"未记录"，下一帧换另一种 32 位格式时计划会当成同一种而不重写窗口）。
#define RKG_DISP_DESK_FMT_ARGB8888 RKG_DISP_FMT_A8R8G8B8
#define RKG_DISP_DESK_LAYFMT(LAYOUT, FORMAT) \
  ((LONG)((((LONG)(FORMAT)) << 16) | ((LONG)(LAYOUT) & 0xFFFF)))
#define RKG_DISP_DESK_LAYFMT_LAYOUT(STATE)   ((uint32_t)((uint32_t)(STATE) & 0xFFFFu))
#define RKG_DISP_DESK_LAYFMT_FORMAT(STATE)   ((uint32_t)(((uint32_t)(STATE) >> 16) & 0xFFFFu))

RKGPU_W_STATIC_ASSERT(RKG_DISP_DESK_SW_COUNT == 3u, "desktop write kinds");
RKGPU_W_STATIC_ASSERT(RKG_DISP_DESK_OPEN_COUNT == 3u, "desktop open outputs");

// ---- 多平面叠加的开关、两个 DDI 与启动日志（dispout_mpo.c） ------------------------------------------
// Mpo 的取值：0 = 不报叠加平面，每源一个平面（接口 3.2 起仍报桌面一个平面，见 RkgDispCalcMpoDriverCaps）；
// 1（缺省）= 按每口的池报能力与核对；2 = 探测档，能力按池报、核对只放行单平面。定义之外的数值按 1 处理，日志写原始值。
// 显示上下文建立时读一次。缺省 1 时 DeskCluster 没写在注册表里也跟着取两位都开（RkgDispCalcDeskClusterDefault），
// 两个口各有三个平面，系统才会给窗口程序做叠加；写 Mpo = 0 同时回到 Esmart 桌面，是整套叠加的回退开关。
#define RKG_DISP_REG_MPO          L"Mpo"
#define RKG_DISP_DEF_MPO          1u

// 本口池的平面数（0、1、2），按 Disp->Plane.Mpo 现读层序与归属之后调用纯函数。qai.c 用它决定两个能力位。
// 开关为 0、端口号越界或 Disp 为空时返回 0。任意 IRQL（只读寄存器与开关值）。
ULONG RkgDispMpoPoolPlanes(_In_ PRKG_DISP Disp, _In_ ULONG Port);

// 本口有没有叠加池与池的第一层叠加窗口（RKG_DISP_WIN_*）。qai.c 据此回答"每个有叠加池的口，第一层叠加窗口都是
// Cluster 窗口"（RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT）。池按窗口布局算、不看当前拓扑（复制时第二个口只报桌面
// 这一条不算）：这个答案在打开适配器时读一次，要在设备的整个生命期里不随拓扑变。有池返回 1 并写 *OverlayWin；
// 开关为 0、口不在 PortMask 里或池只有桌面时返回 0、*OverlayWin 写 0。任意 IRQL（只读寄存器与开关值）。
ULONG RkgDispMpoPoolOverlay(_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ ULONG *OverlayWin);

// 启动日志：写 Mpo 的取值与来源、每个在 PortMask 里的口的池（窗口、槽、混合器与不可用原因）。
// Mpo 为 0 时按 1 算一遍布局，仍把窗口与槽写出来，并在行尾注明叠加平面没启用。PASSIVE，只在 RkgDispCreate 里调一次。
VOID RkgDispMpoStartup(_In_ PRKG_DISP Disp, _In_ ULONG FromRegistry);

// 两个显示 DDI。能力查询按本源的平面数填 DXGKARG_GETMULTIPLANEOVERLAYCAPS；核对把第 3 版的平面表
// 转成纯结构的输入，交给 RkgDispCalcMpoCheck3。两者都在 PASSIVE，不写硬件、不分配。
DXGKDDI_GETMULTIPLANEOVERLAYCAPS RkgDispGetMultiPlaneOverlayCaps;
DXGKDDI_CHECKMULTIPLANEOVERLAYSUPPORT3 RkgDispCheckMultiPlaneOverlaySupport3;

// 合成后能力查询。只在开关 PostComp 的有效值为 1 时安装（ddi.c 的显示 DDI 段）；没安装时系统替驱动返回
// 放大与缩小倍率 1.0/1.0。按 RkgDispPostCompAtLoad 的结果填两个倍率，每次调用写一行日志。PASSIVE，不写硬件。
DXGKDDI_GETPOSTCOMPOSITIONCAPS RkgDispGetPostCompositionCaps;

// ---- 探查档的自退出 ---------------------------------------------------------------------------------------------------
// 执行入口（dispout_mpo.c）：只在 PASSIVE 做，别的 IRQL 直接返回、留给下一个 PASSIVE 调用点。调用点是超时恢复之后
// 一定会来的几处：能力查询、核对与模式切换的设扫描地址（dwm 重建设备时依次调）。Where 写进日志。
VOID RkgDispMpoProbeExitCheck(_In_ PGPU_DEVICE Dev, _In_ PCSTR Where);

// ---- 多平面翻页的完成上报（dispout_flip.c） ---------------------------------------------------------------------------
// 填一张垂直同步通知。Kind 是 RkgDispCalcVsyncKind 的回值：RKG_DISP_VSYNC_CRTC 按地址填 CrtcVsync，
// RKG_DISP_VSYNC_MPO2 填 CrtcVsyncWithMultiPlaneOverlay2，已生效的一笔（Scan，调用方按 MpoScanGen 读的一份；层 0 的
// 编号是 Scan->Id[0]）里编号非 0 的每一层一项。RKG_DISP_VSYNC_MPO3 填 CrtcVsyncWithMultiPlaneOverlay3：本源有日志
// 缓冲的每一层一项 {层号, 日志的写下标}，下标在中断同步里读。Info 与 Info3 是调用方栈上的数组
// （RKG_DISP_MPO_MAX_PLANES 项），DxgkCbNotifyInterrupt 是同步调用，这里当场用，返回后不用。DISPATCH（DPC）调用；
// MPO2 时层 0 编号变化的前 8 次与之后每 3600 次写一行日志，MPO3 不计"收下未报"。Notify 是调用方是否调
// RkgNotifyInterrupt（RkgDispHwfqNotifyWanted 的结论）：MPO3 且为 FALSE 时这一张不上报，只写一次原因（源、目标、
// 各层的中断目标与已生效编号）。
struct _RKG_DISP_MPO_SET;   // dispout_mpo.h 的 RKG_DISP_MPO_SET（本头在后面才包含它）
VOID RkgDispVsyncFill(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Target, _In_ ULONG64 Pa,
                      _In_ const struct _RKG_DISP_MPO_SET *Scan, _In_ uint32_t Kind, _In_ BOOLEAN Notify,
                      _Out_ DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data,
                      _Out_writes_(RKG_DISP_MPO_LOG_PLANES) DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 *Info,
                      _Out_ RKG_DISP_HWFQ_INFO3 *Info3);

// ---- 图层池的启用与撤回（dispout_mpo.c） ------------------------------------------------------------------
// 启用：端口绑上桌面之后，对池里那个关着的叠加窗口写两个 AXI 读通道号（CTRL1 的 [8:4]、[16:12]）、总线号
// （AXI_CTRL bit1）与窗口延迟（SMART_DLY_NUM 的 23 那一字节），三笔一起提交；首次启用前记下整字 CTRL1。
// 池报不出两个平面、窗口已经开着、ESMART 电源域关着、读通道号与同总线的桌面窗口撞号时不写寄存器，按（口，原因）
// 只写第一次原因日志。调用点：第二个口在 RkgDispLayerBindGeom 末尾；第一个口在 RkgDispCursorStart（HwCursor = 0 时）。
VOID RkgDispMpoPoolEnable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 撤回：关本口的叠加窗口（清 WIN_EN，格式位不动）并提交、读回，清掉翻页记录里用这些窗口的层（按 MpoFlipWin 反查源）。
// 读通道号与总线号不写回。没启用时是空操作、可重复调。调用点：桌面解绑（RkgDispLayerUnbind）、关输出与复制模式进出（都经桌面解绑或停设备）、
// 停设备（RkgDispStop 的关表那一步之前）、第一个口的 RkgDispCursorStop 与整组写回之后的 RkgDispCursorAfterRestore。
VOID RkgDispMpoPoolDisable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispMpoPoolDisableAll(_Inout_ PRKG_DISP Disp);

// 关本口池里的一个叠加窗口：清它的使能位（Cluster 是 WIN_CTRL0 与 CLUSTER_CTRL 的 bit0），与本口 CFG_DONE 一起提交、
// 等提交位自清、读回使能位，并清掉用这个窗口的层记录与这一格的启用记录。窗口按编号给（CLUSTER0 的编号是 0，所以不按
// "0 = 没有窗口"判）。返回 TRUE = 窗口已关净（含本来就没开）；撤回与 CLUSTER0 的搬口共用它。
BOOLEAN RkgDispMpoPoolCloseWindow(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t WinNo);

// 按池再写一遍每个口的结论行（格式与启动那一行相同）：混合槽划分或 CLUSTER0 的归属改过之后，池与层的数目跟着两个
// 共享寄存器的现值变，切片按这些行判。Mpo 取当前开关的值；没报出来的口照写"no pool"。
VOID RkgDispMpoPoolLogPorts(_In_ PRKG_DISP Disp);

// 立体源的右视图窗口：借本口池里的第一个叠加窗口，还的时候关窗并清借用记录。Borrow 返回 TRUE 并把窗口号写进 *WinNo：
// 第一个叠加窗口可以是 CLUSTER0（编号就是 0），所以"借到没有"看返回值、不看窗口号；已经借给同一个源时幂等（返回 TRUE
// 与同一个窗口号），借给别的源或池报不出两个平面时返回 FALSE。两个入口都只在 PASSIVE 的 VidPN 提交事务里调。
// RightWrites 只排右视图窗口的写表，不提交，供翻页与桌面窗口同一笔 CFG_DONE；回笔数，0 = 参数或窗口不合格。
BOOLEAN RkgDispMpoStereoBorrow(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _Out_ uint32_t *WinNo);
VOID RkgDispMpoStereoReturn(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port);
BOOLEAN RkgDispMpoStereoRightClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Window);
uint32_t RkgDispMpoStereoRightWrites(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Window,
                                     _In_ uint32_t Format, _In_ uint32_t Pitch, _In_ uint32_t Width,
                                     _In_ uint32_t Height, _In_ uint32_t RightLine, _In_ ULONG64 Pa,
                                     _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max);

// 蓝屏：关两个口上还开着的叠加窗口（清使能位，再发本口的 CFG_DONE），让蓝屏画面不被叠加平面盖住。清单与复位同一份
// （dispout_mpo.h 的 RkgDispCalcMpoResetWrites）。任意 IRQL：不等待、不拿锁、不分配、不写日志、不动记录。
// 调用点 RkgDispPostSystemDisplayEnable。
VOID RkgDispMpoBsClose(_Inout_ PRKG_DISP Disp);

// 复位：关两个口上还开着的全部叠加窗口（池启用记录与翻页记录里的都算），清掉层 1、层 2 的多平面记录（待确认与已扫的
// 编号和地址、收下记录、这一层用哪个窗口）；桌面窗口一笔不写、照旧扫描，层 0 的记录不动，之后系统发
// 单平面翻页时只换桌面地址。清单是 dispout_mpo.h 的 RkgDispCalcMpoResetWrites；在中断同步里读记录与使能位并写寄存器，
// 中断没连上或同步没执行时直接做；不等待提交自清。回来后写一行日志：关了哪些窗口、写了几笔、哪些口发了 CFG_DONE。
// 调用点：超时恢复两个阶段（dispout_core.c 的 RkgDispTdrReset / RkgDispTdrRestart）与停止设备关表那一步（RkgDispStop；交回固件与重启设备都经它）。PASSIVE。
VOID RkgDispMpoPlanesReset(_In_ PGPU_DEVICE Dev, _In_opt_z_ PCSTR Where);
// 整卡复位返回之前停止 VOP2 对光圈段缓冲的扫描（实现在 dispout_core.c）：先在出帧的口上等还没锁存的提交自清（同一预算；
// 有在等的提交时写一行，等不到时为 W），再读回 8 个图层窗口的使能位、归属的视频端口与
// 扫描地址，按 RkgDispCalcTdrScanClose 关掉扫描地址在光圈之内的窗口，与各口 CFG_DONE 经中断同步一笔写出，再在出帧的
// 口上等提交位自清（预算 100 ms、5 ms 一步）。关了桌面窗口的口清掉层 0 的几何记录，下一笔写整张窗口表的翻页把窗口重开。
// 每次写一行 I（每个关掉的窗口、地址、等了多久、读回的使能位）；等不到时另写一行 W，仍然返回。没有显示上下文、VOP2 没
// 映射、IOMMU 没就绪或 Cluster 电源域关着时一笔不写。调用点：DxgkDdiResetFromTimeout 的显示一段（dispout_core.c 的
// RkgDispTdrReset），在清空硬件翻转队列之后：队列不空时中断的回放会在读完窗口状态之后重开窗口或换地址。PASSIVE，调用方持
// Disp->Lock（RkgDispTdrLockEnter）：ResetFromTimeout 与其它 DDI 互斥，驱动自己的线程与工作项（热插拔线程的链路重建会关第二个口、可能关 Cluster 域）不受这一保证，
// 持锁才使"先核电源域、再读写窗口块"与它们串行。ISR 与 DPC 仍会进入，写组经中断同步与它们串行。
VOID RkgDispTdrScanStop(_In_ PGPU_DEVICE Dev, _In_opt_z_ PCSTR Where);
// 整卡复位显示一段的取锁与放锁（实现在 dispout_core.c，RkgDispTdrScanStop 旁）。Phase 是下面两个值之一。
//   * Enter：取 Disp->Lock（无限等待：持锁方在持锁期间不等系统回调、GPU 或另一个 DDI，清单见
//     docs/kmd/recovery/tdr/design.md）；Phase 为 RESET 时随后置 TdrDisplayHold、清 TdrRelinkDefers，写一行 I。
//   * Leave：Phase 为 RESTART 时先清 TdrDisplayHold，写一行 I（带这段复位里延后的链路重建拍数），再放锁。
// 没有显示上下文时两者都什么都不做。PASSIVE；调用方是 dispout_core.c 的两个门面（RkgDispTdrReset / RkgDispTdrRestart），
// 同一门面里成对调用。
#define RKG_DISP_TDR_PHASE_RESET    0u   // DxgkDdiResetFromTimeout 的显示一段
#define RKG_DISP_TDR_PHASE_RESTART  1u   // DxgkDdiRestartFromTimeout 的显示一段
VOID RkgDispTdrLockEnter(_In_ PGPU_DEVICE Dev, _In_ ULONG Phase);
VOID RkgDispTdrLockLeave(_In_ PGPU_DEVICE Dev, _In_ ULONG Phase);
// 整卡复位两阶段的显示一段，次序与持锁写在定义处（dispout_core.c）；ddi.c 的 ResetFromTimeout / RestartFromTimeout 各调一次。
// Reset 在取 HwGate 独占之前调：清硬件翻转队列、关叠加窗口、关扫描光圈的窗口、清帧长引擎、放显示组件的引用；Restart 清队列、
// 关叠加窗口、清帧长引擎并清"复位期间"标记。PASSIVE；没有显示上下文时各被调函数自己跳过。
VOID RkgDispTdrReset(_In_ PGPU_DEVICE Dev);
VOID RkgDispTdrRestart(_In_ PGPU_DEVICE Dev);
// 只复位一个口：本口的整组写回或恢复重写了窗口寄存器之后调。与 RkgDispMpoPlanesReset 同一份清单与记录口径，只取这个口的
// 候选、只清这个口的池窗口与这个口上的源的层 1、层 2 记录，并清掉本口的池启用记录（MpoOverlayOn/Win），调用方随后按池
// 重新启用（RkgDispMpoPoolEnable）。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispMpoPortReset(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_z_ PCSTR Where);
// 只关一个口的全部叠加窗口与这个口的记录，活动 stereo 右窗也关（与 RkgDispMpoPlanesReset 同一份清单与撤销口径，
// 只取这个口）。停止设备的两段用：第一个口在按快照写回之前关，第二个口在自己的关输出（link off、图层解绑、VP1 与
// PHY1）之后关，排在与旧路径相同的时刻。PASSIVE；停止路径在设备停止的单线程里调（此刻没有别的写入方），持锁的调用方
// 与 RkgDispMpoPortReset 相同。
VOID RkgDispMpoPlanesResetPort(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_z_ PCSTR Where);

// ---- 两个平面一笔提交（dispout_mpo.c） -------------------------------------------------------------------
// 下面两个原型按值用 RKG_DISP_MPO_FLIP，它在紧接着包含的纯头里（dispout_mpo.h：不依赖内核头，
// 主机单测也包含它）。放在这里的理由：dispout.h 的包含顺序是 rk3588gpu.h → dispout_regs.h → dispout.h，纯头在哪一行
// 包含都一样，随本节放在这里。
#include "dispout_mpo.h"

// 一笔提交的完成记账（dispout_mpo.c；规则见 dispout_mpo.h 的 RKG_DISP_MPO_SET，记录见 RKG_DISP_PLANE_ST"一笔提交的完成
// 记账"一组）。除 RkgDispMpoPublish 与 RkgDispMpoScanRead 以外都只在中断同步里调：设扫描地址的 DDI 与 ISR 已在里面，
// PASSIVE 的调用方经 RkgDispMpoRecSync 进去。
//   RkgDispMpoPend：把（源，层）记进待生效的一笔（编号、窗口 MST、关掉没有），这一笔没有写组序号时打上 MpoCommitSeq + 1。
//   RkgDispMpoPendDrop：把 Layers（位 L = 层 L）从待生效的一笔里去掉（这几层已直接记成已生效）。
//   RkgDispMpoScanPut：把 Set 里的层不等帧起点直接合进已生效的一笔（口关着、源不可见、被拒），并从待生效的一笔里去掉。
//   RkgDispMpoLatch：ISR 判待生效的一笔整笔生效之后调：层 0 的地址搬进 ScanPa，各层编号合进已生效的一笔，待生效清空，
//     各层编号按 Confirmed 写成翻页日志（Confirmed 为 FALSE 表示需要确认的口为 0：记已取消）。
//   RkgDispMpoRecordsClear：清（源，层）在两笔里的记录与"这一层用哪个窗口"（撤回与复位）。回清掉的非 0 项数。
//   RkgDispMpoOpenBits：两笔合起来看本源开着的叠加层（位 0 = 层 1、位 1 = 层 2；平面集合变化行用，判据
//     RkgDispCalcMpoSetOpen）。
//   RkgDispMpoPublish：设扫描地址的 DDI 把这次的寄存器与 CFG_DONE 都写完之后调，发布写组。任意 IRQL。
//   RkgDispMpoScanRead：DPC 读已生效的一笔（各层编号、地址与关掉的层），按 MpoScanGen 读到一致的一份返回 TRUE；
//     ISR 一直在改时最多读四遍，读不到时返回 FALSE，Scan 是最后一遍读到的值（可能新旧两笔各半：这一张通知比不上，
//     下一个垂直同步再报，最坏晚一帧）。
//   RkgDispMpoRecSync：在中断同步里执行 Proc（DIRQL 的调用方直接执行；中断没连上时没有并发的 ISR，直接执行）。
VOID RkgDispMpoPend(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _In_ ULONG64 Id, _In_ ULONG64 Mst,
                    _In_ BOOLEAN Closed);
VOID RkgDispMpoPendDrop(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layers);
VOID RkgDispMpoScanPut(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_DISP_MPO_SET *Set);
VOID RkgDispMpoLatch(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Confirmed);
ULONG RkgDispMpoRecordsClear(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer);
ULONG RkgDispMpoOpenBits(_In_ PRKG_DISP Disp, _In_ ULONG Source);
VOID RkgDispMpoPublish(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
BOOLEAN RkgDispMpoScanRead(_In_ PRKG_DISP Disp, _In_ ULONG Source, _Out_ RKG_DISP_MPO_SET *Scan);
VOID RkgDispMpoRecSync(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN (*Proc)(_In_ PVOID Ctx), _In_ PVOID Ctx);

// DriverEntry 读 Parameters\PostComp（合成后缩放开关），按 RkgDispCalcMpoPostCompSwitch 定有效值并写启动日志，
// 回判定结果。须在 RkgDispWantedAtLoad 之后调；显示 DDI 没挂时不读注册表、不写日志，结果是有效值 0。
// 结果记在 dispout_core.c，本次加载内都经 RkgDispPostCompAtLoad 取它，不再读注册表：DDI 表在 DriverEntry 定下，
// DDI 的安装、类型 16 的应答与能力查询因此用同一个值。
const RKG_DISP_MPO_POSTCOMP_SWITCH *RkgDispPostCompWantedAtLoad(_In_ PCUNICODE_STRING RegistryPath);
// DriverEntry 记下的 PostComp 判定结果。DriverEntry 之后只读，任意 IRQL。
const RKG_DISP_MPO_POSTCOMP_SWITCH *RkgDispPostCompAtLoad(VOID);

// ---- 桌面窗口的层 0 写表（层 0 带缩放的那一支；翻页一侧用） ------------------------------------------
// 排本口桌面窗口的整张写清单，几何按 L0 的复合几何（RkgDispMpoLayer0Table，与核对同一张表）；其余与
// RkgDispVop2DeskTableWrites 相同。回笔数，0 = 参数不可用。
uint32_t RkgDispVop2DeskTableWritesL0(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                                      _In_ ULONG64 Pa, _In_opt_ const RKG_DISP_MPO_LAYER0_GEOM *L0,
                                      _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max,
                                      _Out_opt_ RKG_DISP_WRITE_WHY *Why);
// 每帧的轻量路径，层 0 带缩放的那一支：整张表按 L0 的复合几何排，转换位与可见性照并入，与本帧地址同一笔
// CFG_DONE。TRUE = 写了，FALSE = 排不出来、一笔都没写。可在 DIRQL 调用。
BOOLEAN RkgDispIssueDeskTableL0(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                                _In_ ULONG64 Pa, _In_ const RKG_DISP_MPO_LAYER0_GEOM *L0);
// 读本口的窗口几何记录（序号保护，与翻页同一读法）：返回 1 = 读到一份完整的记录；0 = 没有记录或正赶上改写
// （层 0 的核对与翻页都按 1:1 复合）。任意 IRQL，不拿锁。
uint32_t RkgDispDeskGeomReadOk(_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ RKG_DISP_WIN_GEOM *Out);
// 层 0 几何变化的那一行经日志环由 DPC 写出（DIRQL 上 GpuLog 丢弃）：Text 是几何行本身（"layer 0 geometry …"）。
// 每口前 32 次写出，之后只计数。任意 IRQL。
VOID RkgDispMpoDeskGeomNote(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _In_ PCSTR Text);

// 一次多平面设扫描地址的调用（拒绝行与通过行要写它的平面）。第 1 版没有第 3 版的平面表，ppPlanes 为空。
typedef struct _RKG_DISP_MPO_CALL {
  PGPU_DEVICE                                  Dev;
  ULONG                                        Version;      // 1 或 3
  ULONG                                        Source;
  ULONG                                        PlaneCount;
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *const *ppPlanes;     // 第 3 版的平面表（可能为空，记录时逐项判空）
  // 层 0 的段号与段地址。第 1 版从平面 0 取，第 3 版在层号归位之后填；拒绝时按它们把这次翻页
  // 记成已扫，仍能报完成。读不出层 0 的调用留 0。
  ULONG64                                      DeskAddr;
  ULONG                                        DeskSegment;
  // 层 0 平面的源与目标矩形（第 3 版层 0 开着时从平面属性原样搬入，DeskHasRect 置 1；其余路径全 0——桌面窗口
  // 按整幅 1:1 扫）。每帧写点据此判"这一笔的层 0 几何与上一次写进桌面窗口的相同还是不同"（DeskL0）。
  int32_t                                      DeskSrcLeft;
  int32_t                                      DeskSrcTop;
  int32_t                                      DeskSrcRight;
  int32_t                                      DeskSrcBottom;
  int32_t                                      DeskDstLeft;
  int32_t                                      DeskDstTop;
  int32_t                                      DeskDstRight;
  int32_t                                      DeskDstBottom;
  // 层 0 平面的拉伸质量（PlaneAttributes.StretchQuality 经 RkgDispCalcMpoFlipQuality 换算，0 按 2）：带缩放的层 0
  // 按它选桌面窗口横向放大的滤波（RkgDispCalcMpoSclFilter），其余路径全 0。
  ULONG                                        DeskStretchQuality;
  ULONG                                        DeskHasRect;
  // 这次调用已经走了拒绝路径并记好了完成（RkgDispMpoFlipRejectNote / RkgDispFlipRefuse 置 1）。
  // 两个入口据此不把这一次算成放行（MpoCount / Mpo3Count 不加、不写通过行），第 3 版入口还据此跳过"收下"的
  // 两笔诊断记录与集合变化行；排写清单失败那一支也据它返回成功。
  ULONG                                        Refused;
  // 本体拒绝之后回填的两项（RkgDispFlipRefuse）：这次由谁报完成（RKG_DISP_FLIP_REFUSE_*）与"已经写进硬件的
  // 笔"的说明（字符串常量，"no register written" 或慢路径/写点那几支已写的笔）。入口写拒绝行用。
  uint32_t                                     RefuseReport;
  PCSTR                                        RefuseWrote;
} RKG_DISP_MPO_CALL;

// 排一次多平面提交的写清单。Set 是这次调用按层号归位的结果（RkgDispCalcMpoLayerSet）：开着的叠加层排写表，
// 提了而关着的叠加层记进清单的 OvClose，没提的层不动。DeskPa 是层 0 的段内地址，这次不换桌面时传 0。
// 先读分配记录、换算段地址，再交给纯函数 RkgDispCalcMpoFlipTable 排表（分配与源矩形的判据在写表里，与核对同一份）；任何一条不合就
// 整次拒绝、一笔不写，经 RkgDispMpoFlipRejectNote 计数并写原因。不写寄存器、不发 CFG_DONE：写清单由
// RkgDispMpoFlipEmit 写，提交由翻页本体（或只换叠加平面的那一路）发。中断同步里调（不拿锁、不分配）。
BOOLEAN RkgDispMpoFlipPrepare(_In_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call,
                              _In_ const RKG_DISP_MPO_LAYER_SET *Set, _In_ ULONG64 DeskPa,
                              _Out_ RKG_DISP_MPO_FLIP *Out);

// 只提层 0（不提叠加层、层 0 开着）的第 3 版翻页：把层 0 的状态记进本口（与 RkgDispMpoFlipPrepare 同一规则、
// 同一个纯函数 RkgDispCalcMpoLayer0Plan），本口有开着的叠加层时排一张写桌面混合器四笔的清单
// （RkgDispCalcMpoDeskOnlyTable，第 0 笔留位给桌面地址），由翻页本体与桌面地址同一笔 CFG_DONE 写出去；没有开着的
// 叠加层、求不到口或桌面窗口在本口首槽不经混合器时给空清单（Flip->Port = RKG_DISP_PORT_COUNT，一笔不写）。
// 层 0 的状态改变时按口限频记一行（前 RKG_DISP_MPO_FLIP_LOG_FIRST 次，之后只计数）。中断同步里调：不拿锁、不分配。
VOID RkgDispMpoDeskOnlyPrepare(_In_ PRKG_DISP Disp, _In_ RKG_DISP_MPO_CALL *Call,
                               _In_ const RKG_DISP_MPO_LAYER_SET *Set, _Out_ RKG_DISP_MPO_FLIP *Flip);

// 两个设扫描地址 DDI 的入口自己的每一次拒绝都经这里：计本版本的拒绝数（MpoReject 或 Mpo3Reject）、按（源，原因）
// 的 MpoFlipRejects 格、0xE03 的"最近一次拒绝"，再按源限频记一条拒绝行（源、平面数、各平面、原因、字段、取值与
// 返回码）。Plane/Layer 是造成拒绝的平面，Why 是字段码说不清的补充（可为空，会被拷贝）。
// 平面表读得出来时先按 RkgDispMpoFlipRefuseMark 记好完成（零写入、各层编号记成已扫），行尾补一句这笔怎样报完成，
// 返回 STATUS_SUCCESS；读不出来（空表、空平面指针、超过三个平面、源号越界、没有显示上下文）时保留
// STATUS_INVALID_PARAMETER，行里的返回码也是它。任意 IRQL：不拿锁、不分配；DIRQL 时这一行进日志环，由 DPC 写出。
NTSTATUS RkgDispMpoFlipRejectNote(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call, _In_ ULONG Port,
                                  _In_ ULONG Plane, _In_ ULONG Layer, _In_ uint32_t Reason, _In_ uint32_t Field,
                                  _In_ int32_t Value, _In_opt_ PCSTR Why);

// 翻页本体拒绝之后的那一条拒绝行（入口在 RkgDispMpoApply 里写）：完成已经由本体记好，这里只计数与写行——
// 本版本的拒绝数、按（源，原因）的格子、0xE03 的"最近一次拒绝"，行经日志环由 DPC 写出。原因沿用 FL_PORT
// （"口接不下这次翻转"），value 沿用本体原先回给系统的 0xc000000d，便于与旧日志对比；status 是这次的返回码
// （STATUS_SUCCESS）。Wrote 是本体的写入情况，Report 是"由谁报完成"。返回 STATUS_SUCCESS。
NTSTATUS RkgDispMpoFlipRefuseNote(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call, _In_ ULONG Port,
                                  _In_ ULONG Plane, _In_ ULONG Layer, _In_opt_ PCSTR Why, _In_opt_ PCSTR Wrote,
                                  _In_ uint32_t Report);

// 第 3 版收下一次写或关叠加窗口的翻页之后调：按源限频记一条通过行，各平面带上选中的窗口（层 0 是本口的桌面窗口，
// 叠加层取写清单的 OvWin）与这次关掉的层。任意 IRQL，口径同上。
VOID RkgDispMpoFlipPassNote(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_MPO_CALL *Call,
                            _In_ const RKG_DISP_MPO_FLIP *Flip);

// 全部平面关闭一笔（第 1 版或第 3 版的 RKG_DISP_MPO_OFF）的桌面层处置行（dispout_mpo.c 实现，dispout_flip.c 调）：Sum 是
// 各目标的处置（dispout_calc.h 的 RKG_DISP_MPO_ALLOFF_SUM）。经日志环由 DPC 写出，按（源，调用分类，处置类别）只写第一次，
// 此后计数。任意 IRQL，口径同上。
VOID RkgDispMpoAllOffNote(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_MPO_CALL *Call, _In_ ULONG64 PresentId,
                          _In_ const RKG_DISP_MPO_ALLOFF_SUM *Sum);

// 第 3 版调用的分类（dispout_mpo.h 的 RKG_DISP_MPO_RAW_KIND_*）：按平面表里前 RKG_DISP_MPO_MAX_PLANES 个平面的
// Enabled 与 PresentId 判，空的平面表与空的平面指针按"没有开着的平面、编号 0"算。第 1 版的调用没有平面表
// （ppPlanes 为空），总是回 OFF_SYS，所以只对第 3 版的调用有意义。任意 IRQL，只读平面表。
uint32_t RkgDispMpoRawKindOf(_In_ const RKG_DISP_MPO_CALL *Call);

// 执行一次第 3 版设扫描地址调用（DDI 入口与回放共用）：HDR 元数据、原始参数行、本体、关层记账、集合变化行、
// 发布，次序与拆分之前逐项相同。回放（Replay 非 0）的参数由队列里的快照重建，原始参数行不写（另记 replayed）。
// Publish 为 FALSE 时这一次不发布写组：帧开始时的回放把同一源的几项写进同一笔写组，全部执行完由调用方发布一次。
// Refused（可空）回这一次是否走了拒绝路径（记账已做好、零写入）。IRQL 同 DDI 入口：PASSIVE 与设备中断级都可调；
// 不拿锁、不分配。
NTSTATUS RkgDispMpo3Run(_In_ PGPU_DEVICE Dev,
                        _Inout_ IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3
                            pSetVidPnSourceAddressWithMultiPlaneOverlay3,
                        _In_ BOOLEAN Replay, _In_ BOOLEAN Publish, _Out_opt_ ULONG *Refused);

// 第 3 版入口在已声明时的判定与入队（dispout_hwfq.c）：读本源各层的队列与现在、按 RkgHwfqCalcSubmit 取处置；
// 入队的保存快照，重试的写 OutputFlags 并记原因。返回 RKG_HWFQ_ACT_*（PASS_THROUGH、IMMEDIATE、ENQUEUE、
// RETRY_BUSY、RETRY_FULL），只有重试时已写 OutputFlags。入口在中断同步之外调，队列的读写在本函数里进同步。
// Snap 由入口给出：判定通过时它装着这一次调用的快照，立即执行的那一条路径据它记"最近一次执行的配置"。
uint32_t RkgDispHwfqSubmit(_Inout_ PRKG_DISP Disp, _In_ PGPU_DEVICE Dev,
                           _Inout_ IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3
                               pSetVidPnSourceAddressWithMultiPlaneOverlay3,
                           _Out_ RKG_HWFQ_SNAP *Snap);

// 一次执行成功（没走拒绝路径）之后记下各层"最近一次执行的配置"（中断同步里改）：立即执行之后由入口调，
// 回放由帧开始时的执行调。任意 IRQL，不分配。
VOID RkgDispHwfqNoteExecuted(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_HWFQ_SNAP *Snap);

// 第 3 版设扫描地址的原始参数行（诊断）：执行一次调用时在本体之前调，按 RkgDispCalcMpoRawDue 限次记一条；
// 本源的合成后参数与上一次不同时另记一条（RkgDispCalcMpoFlipPostDue，每源最多 RKG_DISP_MPO_FLIP_POST_LINES 条）。
// 入队的那一次不写（调用还没在目标时刻执行），回放的那一次也不写（同一笔在入口已经记过）。
// 写调用本身的字段与最多三个平面的全部字段（结构布局见 dispout_mpo.c 开头的编译期核对）。只读系统给的结构，
// 不改任何记录与寄存器，不影响这次调用的处理与返回值。任意 IRQL；DIRQL 时经日志环由 DPC 写出。
VOID RkgDispMpoRawNote(_Inout_ PRKG_DISP Disp, _In_ PGPU_DEVICE Dev,
                       _In_ const DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 *Arg);

// 把日志环里还没写出的记录写成日志行（DPC 里调，DISPATCH）。被新记录盖掉的条数另写一行。
VOID RkgDispMpoFlipLogDrain(_Inout_ PRKG_DISP Disp);

// 把硬件翻转队列积累的待写原因行写成日志行（DPC 里调，DISPATCH，紧跟 RkgDispMpoFlipLogDrain）：每源每层第一次
// 没有日志缓冲而丢弃、两个中断级的 DDI 的两种原因（入参为空、源或层越界）各第一次、入队判定的两种重试原因
// （每源每种第一次）、没有显示上下文的第一次。设备中断级只置待写：GpuLogWrite 在 IRQL 高于 DISPATCH 时直接返回。
VOID RkgDispHwfqLogDrain(_Inout_ PRKG_DISP Disp);

// 统计行：DPC 每 10 秒至多检查一次，某一层的十三项计数与上一次写出的不同时写这一层的一行
// （disp.hwfq: source <S> layer <L>: immediate … flushed）。计数取各层与各源的现有字段。DISPATCH。
VOID RkgDispHwfqStatsDrain(_Inout_ PRKG_DISP Disp);

// 停设备时的一行合计：源、层与十二项计数（次序按 RKG_DISP_HWFQ_STAT_*）。在销毁路径上、日志与中断都排空
// 之后调一次；PASSIVE。
VOID RkgDispHwfqCountsLog(_In_opt_ PRKG_DISP Disp);

// 所有源所有层的七项合计（Escape 0xE0E 的 hwfq_* 字段）：与停设备时的合计行同一份计数，随时可读。
// PASSIVE；没声明或从没用过队列时各项与层数都是 0。
VOID RkgDispHwfqTotalsFill(_In_opt_ PRKG_DISP Disp, _Out_ PRKG_HWFQ_TOTALS Out);

// 声明结论（qai.c 每次 DRIVERCAPS 重算，显示一侧只看它）与"本源至少一层有日志缓冲"：类型 18 判定的两个输入。
// 任意 IRQL，只读记录。
BOOLEAN RkgDispHwfqDeclared(_In_opt_ PRKG_DISP Disp);
BOOLEAN RkgDispHwfqLogBuf(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer);
BOOLEAN RkgDispHwfqLogBufAny(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source);

// 一层的日志写下标：中断同步里读，与 ISR 的写入互斥。DISPATCH 或更低。没有缓冲时返回 0。
ULONG RkgDispHwfqLogIndex(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer);

// 任一源的队列还有项：ControlInterrupt 关中断时置保持位、DPC 判何时撤。任意 IRQL，只原子读 Count。
BOOLEAN RkgDispHwfqQueueNonEmpty(_In_opt_ PRKG_DISP Disp);

// 清空与冻结（DSP-SCAN-HWFQ-CAN）。清空的来源：系统在模式切换、电源切换与停机之前完成或取消队列，这些时刻到达的
// 翻页本不应该在队列里；下面几处清空只防系统之外的情形（例如驱动自己的超时恢复留下的项）。
// Flush 的 Where：日志行的位置名与"每处第一次"的位（RKG_DISP.Hwfq.FlushSeen）。每处最多写一行，此后只计数。
#define RKG_DISP_HWFQ_FLUSH_VIDPN       0u   // 提交 VidPn：目标位图要变的源
#define RKG_DISP_HWFQ_FLUSH_SCAN_V1     1u   // 第 1 版设扫描地址
#define RKG_DISP_HWFQ_FLUSH_MPO_V1      2u   // 第 1 版多平面入口
#define RKG_DISP_HWFQ_FLUSH_TDR_RESET   3u   // 超时恢复第一阶段
#define RKG_DISP_HWFQ_FLUSH_TDR_RESTART 4u   // 超时恢复第二阶段
#define RKG_DISP_HWFQ_FLUSH_HANDBACK    5u   // 停机交回
#define RKG_DISP_HWFQ_FLUSH_DESTROY     6u   // 停设备
#define RKG_DISP_HWFQ_FLUSH_COUNT       7u

// 清空一个源或全部源的队列（入口在中断同步里改队列）。Source 为 RKG_HWFQ_FLUSH_ALL 时清全部源。
// Log 非 0：每项按层写一条已取消的翻页日志（编号 0 的层不写），计 flushed；Log 为 0：丢弃、不写日志，并把各层的
// 日志环指针清空（系统在这些时刻重建自己的翻页状态）。队列清空后保留各层"最近一次执行的配置"。
// 未声明时队列本来就是空的。清掉项时该处第一次写一行（记已取消 'W'、丢弃 'I'），此后只计数。
// IRQL：PASSIVE 或设备中断级；不拿锁、不分配。
VOID RkgDispHwfqFlush(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Log, _In_ ULONG Where);

// 冻结（蓝屏的 SystemDisplayEnable 调）：只置一次冻结位。此后 ISR 不选不回放、入口不入队、取消不取项。
// 任意 IRQL；不拿锁、不分配、不写日志、不改队列。
VOID RkgDispHwfqFreeze(_Inout_ PRKG_DISP Disp);

// 2.9 的 CancelQueuedFlips 与 3.0 的 CancelFlips（设备中断级）：同步取消队列里还没写进影子寄存器的项，一律回
// STATUS_SUCCESS，出参给每层被取走的第一项的编号（没有时 0）；同步取消的项由系统自己记成取消，驱动不写翻页
// 日志。实体在 dispout_hwfq.c，只在 3.0 档编入，所以声明也包在 #if 里；2.9 档由 ddi.c 的记录桩作答。
#if RKG_DDI_LEVEL >= 30
NTSTATUS RkgDispHwfqCancelQueuedFlips(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELQUEUEDFLIPS pArgs);
NTSTATUS RkgDispHwfqCancelFlips(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELFLIPS pArgs);
#endif

// 这一次垂直同步要不要上报类型 18：读三层的中断目标与镜像的 FS_FIELD，走纯函数 RkgHwfqCalcNotify。FS_FIELD 开着且
// 有一层的中断目标不是 UINT64_MAX 时每次都报。DISPATCH。
BOOLEAN RkgDispHwfqNotifyWanted(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source);

// 回放队里的一项（帧开始时的执行调，中断同步里）：按快照重建一次第 3 版调用、执行一次（原始参数行不写）、
// 记 replayed 与"最近一次执行的配置"。Slot 是队列里的下标，Source 是源号。回放与立即执行经过同一个本体。
// 这一次不发布写组：同一源的几项由 RkgDispHwfqIsr 全部回放完之后发布一次。IRQL：设备中断级（ISR）可调，
// 不拿锁、不分配。返回本体的返回码。
NTSTATUS RkgDispHwfqReplay(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Slot);

// 按移除位图整理一源的队列（帧开始时的执行与取消调，中断同步里）：Remove[i] 非 0 的项（摘要与快照）丢掉，
// 其余按下标次序前移，项数减掉移除的个数。位图项数不足时没覆盖到的项保留。不写日志、不计数。
VOID RkgDispHwfqQueueCompact(_Inout_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ const uint32_t *Remove, _In_ ULONG Count);

// 生效、覆盖与直接记账三处共用的日志写入（中断同步或 ISR 里调，任意 IRQL，不拿锁、不分配、不写日志行）：
// Mask 的每一层，编号非 0 的写一条翻页日志。Shown 非 0 时记已显示（时间戳取这一次帧开始的计数），否则记已取消
// （时间戳 0）；已显示的一条晚于该层的目标时刻加一帧时计 late。编号 0 的层不写，这些层也不占队列的项。
VOID RkgDispHwfqRetire(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Mask, _In_ const ULONG64 *Ids,
                       _In_ BOOLEAN Shown);

// 帧开始时的执行（ISR 在各源的生效确认之后调）：每个源取节拍口、算下一次帧起点、按 RkgHwfqCalcSelect 选择，
// 已到时的项逐项回放（同一笔写组）、更早的同层项记已取消，最后发布一次。未声明、冻结或队列空时什么也不做。
// DIRQL：只读自己的记录、只写寄存器与内存，不写日志行、不拿锁、不分配。
VOID RkgDispHwfqIsr(_Inout_ PRKG_DISP Disp);

// 把写清单从第 1 笔写起（第 0 笔是桌面地址，归翻页本体的桌面写点），按掩码读改写，不发 CFG_DONE：由调用方紧接着
// 写桌面地址与那一笔 CFG_DONE，两者一起生效。写之前先把叠加平面的编号与地址记进待确认的那一份（编号先于地址）。
// DIRQL 可调：不拿锁、不分配、不写日志。
VOID RkgDispMpoFlipEmit(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Source, _In_ const RKG_DISP_MPO_FLIP *Table);

// ---- 多平面完成上报的诊断（原型追加在文件末尾） ----
// 第 3 版翻页收下之后本源开着的叠加层变了（开或关）时记一条集合变化行：源、口、平面数、调用前后开着的叠加层、
// 每个平面的层号与 PresentId，关掉的层带上这一笔给它的编号。每次都写、不限频（集合变化一次退出只有一两次）。
// Old/New 的位 0 = 层 1、位 1 = 层 2。任意 IRQL：DIRQL 记进日志环由 DPC 写出（同 RkgDispMpoFlipPassNote）。
VOID RkgDispMpoSetNote(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_MPO_CALL *Call, _In_ ULONG Port, _In_ ULONG Old,
                       _In_ ULONG New, _In_ NTSTATUS Status);

// TargetState 的 ConnectionChangeId 在连接变化接口没挂（开关 ConnChange 为 0，或 SetTimings 不挂）时恒为这个常量，
// 同一会话里不随路径变化；接口挂着时状态相同抄记录里的编号、否则用队列的同一个计数器取新编号（链路状态不入队），
// 见 docs/display/monitors/connector-change/design.md 的"设置时序的目标状态"。
#define RKG_DISP_SET_TIMING_CONN_ID     1ull

// RkgDispCalcWireFormat 的结果按开关 DeepColor 截位（为 0 时 RGB、4:4:4 与 4:2:0 只留 8 位，4:2:2 一组原样）、
// 再去掉锁相环表里算不出参数的位深（dispout_vidpn.c）。报给系统的线路格式位（目标模式集与类型 19 的应答）都经它，
// 签名与 RkgDispCalcWireFormat 相同。纯计算，任意 IRQL。
uint32_t RkgDispVidpnWireFormat(uint32_t DeepColor, uint32_t WireFormat, uint32_t Port,
                                const RKG_DISP_EDID_INFO *Info, uint32_t PixelKhz, uint32_t Vic,
                                uint32_t SetTimings);

// ---- 被拒翻转的完成记账（追加在文件末尾） --------------------------------------------------------------

// 一个源待生效的一笔要等哪些目标的帧起点确认（位图同上）：按源的 TargetMask 与就绪位图取要写的目标，去掉 PortPowerOff
// 非 0 的口。为 0 时没有帧起点可等，写组发布即整笔生效。定义在 dispout_irq.c；中断里的确认（RkgDispIsrConfirm）与第 3 版
// 翻页关掉的层的记账（dispout_flip.c 的 RkgDispMpoCallRecord）共用，两处对"要不要等帧起点"的结论相同。任意 IRQL。
ULONG RkgDispConfirmTargets(_In_ PRKG_DISP Disp, _In_ ULONG Source);

// 按镜像写三个 VP 的 INT_EN（定义在 dispout_irq.c）。调用方持 Disp->Lock，并已把镜像从 Prev 更新为 New。
// 位值取 New 里的 RKG_DISP_IRQ_LINE1(目标)：本口有周期帧通知时行标志 1 的使能随帧开始（场）位一起写；
// 口一直开着而只有这一位变化时，只写这一位的写使能与数据，不动帧开始（场）位。
VOID RkgDispIrqApply(_Inout_ PRKG_DISP Disp, _In_ ULONG Prev, _In_ ULONG New,
                     _Out_writes_(RKG_DISP_TGT_COUNT) ULONG *En);

// 当某源下没有任何正在扫描的端口时，在翻页写组发布后立即锁存待生效记录；若整张适配器上没有任何端口在扫描，同时排队一次
// 适配器 DPC 上报完成，防止翻页队列因缺少硬件帧起点中断而超时。定义在 dispout_irq.c。
VOID RkgDispQueueNoScanVsync(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);

// 把一笔被拒的翻转的图层 0 记成已扫（不写寄存器）：按 RkgDispCalcFlipRefuse 的结论写 Src[].ScanPa /
// ScanPresentId / ScanSeq，清 PendingPa / PendingPresentId，置或清 ScanRefused。Src 为空或源号越界时什么
// 都不做，返回 0（那种调用没有可记的源记录，调用方保留原返回码）。Plan 非空时回填纯函数的结论（日志用）。
// 定义在 dispout_mpo.c；调用方是 RkgDispMpoFlipRefuseMark（多平面入口的拒绝路径）。
uint32_t RkgDispFlipRefuseMark(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ uint64_t Addr, _In_ uint64_t Pa,
                               _In_ uint64_t PresentId, _In_ LONG CommitSeq,
                               _Out_opt_ RKG_DISP_FLIP_REFUSE *Plan);

// 把纯函数算好的一笔记账写回源记录（不写寄存器）：先清待确认、再写已扫。返回 1 = 写好了；源号越界或 Plan 为空
// 返回 0。翻页本体的拒绝按 RkgDispCalcFlipBranch 的输出调它，多平面入口经 RkgDispFlipRefuseMark 调它。定义在 dispout_mpo.c。
uint32_t RkgDispFlipRefuseMarkPlan(_Inout_ PRKG_DISP Disp, _In_ ULONG Source,
                                   _In_ const RKG_DISP_FLIP_REFUSE *Plan, _In_ LONG CommitSeq);

// 多平面提交被拒时，把平面表里各叠加层与关着的层 0 的编号直接记成已生效（RkgDispMpoScanPut），并置 Call->Refused。
// 窗口一笔没写：开着的层照旧显示上一张内容，关掉的层下一次翻页再处理。KeepWritten 为 TRUE 时（这一笔的叠加窗口笔
// 已进影子寄存器）已在待生效的一笔里的层不动：它们随之后任一笔本口 CFG_DONE 生效，由中断整笔搬成已生效再报。
// 返回 1 = 记好了。定义在 dispout_mpo.c；调用方是翻页本体（带 Flip 的那一路）与 RkgDispMpoFlipRejectNote。
uint32_t RkgDispMpoFlipRefusePages(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call, _In_ BOOLEAN KeepWritten);

// 多平面入口的一次拒绝：按层 0（Call->DeskSegment / DeskAddr）与各叠加平面记成已扫，再置 Call->Refused。
// 返回 1 = 记好了（这次调用的 DDI 返回 STATUS_SUCCESS），Report 返回 RKG_DISP_FLIP_REFUSE_*（日志用）；0 = 读不出
// 平面表或源号越界（保留 STATUS_INVALID_PARAMETER，见 docs/display/mpo/plane-flip/design.md 的"拒绝之后"
// 一节）。定义在 dispout_mpo.c。
uint32_t RkgDispMpoFlipRefuseMark(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call,
                                  _Out_opt_ uint32_t *Report);

// ---- 桌面窗口 AFBC 写表的窗口几何 ----
// AFBC 布局只换格式、AFBC 解码与地址那几格；源矩形、目标矩形与缩放取与线性表同一份窗口几何（RKG_DISP_WIN_GEOM）。
// 记下本口桌面窗口的窗口几何（dispout_vop2.c）：Geom 为空时把记录置无效。只由绑定与换模式第 6 步在写完窗口、确认
// 提交之后调；PASSIVE，调用者持 Disp->Lock（同一口的写入方因此不并发）。读取方见 RKG_DISP 的 DeskGeom 一节。
VOID RkgDispDeskGeomPublish(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const RKG_DISP_WIN_GEOM *Geom);

// ---- vop_mmu 就绪之后的蓝屏缓冲（dispout_post.c 实现） ---------------------------------------------------------------
// RkgDispPostBsBufferSync：每次提交模式之后按各目标模式的最大 宽 × 4 × 高 备一块缓冲，映射系统空间与 IOVA
// 0x0100_0000；只在变大时重新取一块，不缩小。PASSIVE，不持 Disp->Lock；就绪为 0 时是空操作（蓝屏照旧写正在扫的
// 缓冲）。失败与超过 48 MiB 时写一行 'W'，蓝屏不可用（Enable 返回 STATUS_UNSUCCESSFUL）。
// RkgDispPostBsBufferFree：放蓝屏缓冲（停机交回与设备删除时调）。先改指哑页、清整表，再解除系统映射与还页；
// 没备过时是空操作。PASSIVE。
VOID RkgDispPostBsBufferSync(_In_ PGPU_DEVICE Dev);
VOID RkgDispPostBsBufferFree(VOID);
