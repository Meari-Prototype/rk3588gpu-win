// dispout_vop2.c：VOP2 序列——寄存器访问层、换基址、VP 时序、图层。
// 文档：DSP-HDMI-VP、DSP-MPO-POOL、DSP-SCAN-CURS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 寄存器访问：VOP2 主窗的读写经本文件开头的访问层（RkgDispVop2WriteReg、RkgDispVop2ReadReg、RkgDispVop2ReadCached、
// RkgDispVop2WriteMasked、RkgDispVop2WriteTable）；PASSIVE 一侧要与翻页串行的写组连同本口 CFG_DONE 经
// RkgDispVop2CommitSync 在中断同步里写。窗口块与视频端口块的寄存器在本口 CFG_DONE 生效之前读回旧值，
// 窗口与视频端口的读改写以软件缓存为底（ReadCached），读回核对读硬件（ReadReg）。
// 不经访问层的只有诊断 Escape（escape.c）的只读。
// 经访问层的写入方（按功能）：换基址与桌面窗口写表、视频端口的点亮与撤回、图层绑定与撤回、层序、两个口的光标、
// 第一个口的换窗（本文件）；每帧翻页与多平面写组（dispout_flip.c）；光标位置与形状（dispout_cursor.c）；多平面叠加窗口
// 与图层池（dispout_mpo.c）；中断使能与系统中断屏蔽（dispout_irq.c）；停机交回的光标确认与可见性、蓝屏画面的钉住
// （dispout_post.c）；恢复（dispout_resume.c）；第一个口的换模式与整组写回、第二个口启动预检清 hdmi1 使能位
// （dispout_mode.c）；Gamma 表与 3D 表的开关、选口与地址（dispout_color.c、dispout_ctm.c）。
//
// 并发：每帧的翻页路径在 DIRQL 调本文件的写表与换基址函数，这些函数不分配、不拿锁、不睡眠，只自旋读。
// 慢路径（Start/Stop 交还、换模式、绑定）在 PASSIVE。
// 日志：GpuLog 在 IRQL 高于 DISPATCH 时自己返回（driver/log.c），所以这里不按 IRQL 分支。
#include "wddmif.h"         // RkgDxgkSynchronize：PASSIVE 写组与 DIRQL 翻页串行（RkgDispVop2CommitSync）
#include "dispout.h"
#include "dispout_edid.h"   // 点亮的输入是 EDID 解析出的 DRM 六元组 RKG_DISP_EDID_MODE
#include "dispout_mpo.h"    // Cluster 桌面的写表（RKG_DISP_MPO_CL_*）与读通道号表

// PASSIVE 轮询参数（RkgDispVop2Wait）：总预算 100 ms、每步 5 ms。每步用高分辨率定时器等（RkgDispVop2Sleep）：系统时钟
// 中断的 15.6 ms 节拍会把一次 5 ms 的睡眠取整成 9～16 ms（开发板实测），慢路径（启停、换模式、绑定、恢复）里一个口一次
// 提交因此多等一段；每帧的翻页不等待，生效由帧起点中断按本口 CFG_DONE 自清判定。
#define RKG_DISP_VOP2_POLL_TIMEOUT_MS   100u
#define RKG_DISP_VOP2_POLL_INTERVAL_MS  5u
// 等定时器的上限：定时器万一没有到期，这一次等待也照样结束（外层按截止时刻判超时，醒来后先查一次判据）。取 32 ms，
// 与 group.c 的 RkgCsgAckSleep 同一上限。
#define RKG_DISP_VOP2_TIMER_WAIT_MS     32u


// 拒绝日志：前 8 次逐条 'W'，之后每 256 次一条（行里的 #N = 累计次数，同 ddi.c 的 RkgObs）。
#define RKG_DISP_VOP2_REJECT_LOG_FIRST  8

static volatile LONG RkgDispVop2RejectSeq;      // 换基址被拒的累计次数（含端口与 PA 不合格）
static volatile LONG RkgDispBindHoldSeq[RKG_DISP_PORT_COUNT];   // 绑定因 AFBC 几何不等而等下一帧的次数（每口）
static volatile LONG RkgDispDeskGeomBusySeq[RKG_DISP_PORT_COUNT];   // 翻页读窗口几何记录时正赶上改写的次数（每口）

// ---- 寄存器访问层 -------------------------------------------------------------------------------------------------
// 偏移来自 dispout_regs.h 的端口表与寄存器名，值来自 dispout_calc.c 的写表。越界、非 4 字节对齐的读写一律丢弃
// （写不发、读回 0）：偏移由寄存器名推出来，算错一位就会写到相邻寄存器上。界限取映射长度（RkgDispCreate 核过它
// 不小于 RKG_DISP_VOP2_LEN 才映射）。
static BOOLEAN
RkgDispVop2OffValid (_In_ PRKG_DISP Disp, _In_ uint32_t Off)
{
  return (Disp != NULL && Disp->Vop2 != NULL && (Off & 3u) == 0u && Off < Disp->Vop2Len &&
          Disp->Vop2Len - Off >= sizeof(ULONG)) ? TRUE : FALSE;
}

VOID
RkgDispVop2WriteReg (_In_ void *Ctx, _In_ uint32_t Off, _In_ uint32_t Val)
{
  PRKG_DISP Disp = (PRKG_DISP)Ctx;
  uint32_t  Slot;

  if (!RkgDispVop2OffValid(Disp, Off)) {
    return;
  }
  WRITE_REGISTER_ULONG(&Disp->Vop2[Off / sizeof(ULONG)], (ULONG)Val);
  Slot = RkgDispCalcVop2CacheSlot(Off);
  if (Slot != RKG_DISP_VOP2_CACHE_NONE) {
    (VOID)InterlockedExchange64(&Disp->Vop2Io.Vop2Cache[Slot], (LONG64)RkgDispCalcVop2CacheEntry(Val));
  }
  // 两个层序寄存器记下最后写入的值（RkgDispVop2OvlRead）：生效之前读回旧值，层序计划以写入值为底。
  if (Off == RKG_DISP_VOP2_OVL_LAYER_SEL) {
    Disp->Vop2Io.OvlLayerSel = Val;
    Disp->Vop2Io.OvlValid |= 1u;
  } else if (Off == RKG_DISP_VOP2_OVL_PORT_SEL) {
    Disp->Vop2Io.OvlPortSel = Val;
    Disp->Vop2Io.OvlValid |= 2u;
  }
}

uint32_t
RkgDispVop2ReadReg (_In_ void *Ctx, _In_ uint32_t Off)
{
  PRKG_DISP Disp = (PRKG_DISP)Ctx;

  if (!RkgDispVop2OffValid(Disp, Off)) {
    return 0;
  }
  return (uint32_t)READ_REGISTER_ULONG(&Disp->Vop2[Off / sizeof(ULONG)]);
}

// 没有记下的格从硬件填入时用比较交换：只在这一格仍为空时填。读硬件与填入之间若有写入方记下了新值，填入不发生，
// 回写入方记下的值，不会把刚写的值盖回硬件的旧值。
uint32_t
RkgDispVop2ReadCached (_In_ void *Ctx, _In_ uint32_t Off)
{
  PRKG_DISP Disp = (PRKG_DISP)Ctx;
  uint32_t  Slot;
  uint32_t  Val = 0;
  uint32_t  Hw;
  LONG64    Prev;

  if (!RkgDispVop2OffValid(Disp, Off)) {
    return 0;
  }
  Slot = RkgDispCalcVop2CacheSlot(Off);
  if (Slot == RKG_DISP_VOP2_CACHE_NONE) {
    return (uint32_t)READ_REGISTER_ULONG(&Disp->Vop2[Off / sizeof(ULONG)]);
  }
  if (RkgDispCalcVop2CacheHit((uint64_t)ReadAcquire64(&Disp->Vop2Io.Vop2Cache[Slot]), &Val) != 0u) {
    return Val;
  }
  Hw = (uint32_t)READ_REGISTER_ULONG(&Disp->Vop2[Off / sizeof(ULONG)]);
  Prev = InterlockedCompareExchange64(&Disp->Vop2Io.Vop2Cache[Slot], (LONG64)RkgDispCalcVop2CacheEntry(Hw), 0);
  return (RkgDispCalcVop2CacheHit((uint64_t)Prev, &Val) != 0u) ? Val : Hw;
}

uint32_t
RkgDispVop2WriteMasked (_Inout_ PRKG_DISP Disp, _In_ uint32_t Off, _In_ uint32_t Mask, _In_ uint32_t Val)
{
  uint32_t New = (Mask == RKG_DISP_LAYER_ANY) ? Val : RkgDispCalcVop2Masked(RkgDispVop2ReadCached(Disp, Off), Mask, Val);

  RkgDispVop2WriteReg(Disp, Off, New);
  return New;
}

VOID
RkgDispVop2WriteTable (_Inout_ PRKG_DISP Disp, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N)
{
  ULONG I;

  if (W == NULL) {
    return;
  }
  for (I = 0; I < N; I++) {
    (VOID)RkgDispVop2WriteMasked(Disp, W[I].Off, W[I].Mask, W[I].Val);
  }
}

// 参考在停用与转储寄存器之前整段丢弃缓存 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:943、2217]；
// 本驱动在恢复接管之前丢弃（固件在电源循环里可能改过寄存器），此后第一次读改写从硬件重新取值。两个层序寄存器的记录
// 一并丢弃（参考在 vop2_enable 里从硬件重取 old_layer_sel / old_port_sel，同文件 :914-915）。
VOID
RkgDispVop2CacheDrop (_Inout_ PRKG_DISP Disp)
{
  ULONG I;

  if (Disp == NULL) {
    return;
  }
  for (I = 0; I < RKG_DISP_VOP2_CACHE_SLOTS; I++) {
    (VOID)InterlockedExchange64(&Disp->Vop2Io.Vop2Cache[I], 0);
  }
  Disp->Vop2Io.OvlValid = 0u;
}

// ---- PASSIVE 写组与翻页串行 ----
// 每帧翻页在 DIRQL、中断同步里写本口窗口并写本口的 CFG_DONE；PASSIVE 一侧（光标、图层池、桌面绑定）的写组若与它
// 交错，任一方的 CFG_DONE 都会把另一方写到一半的组提交出去。所以 PASSIVE 一侧把"写组 + 本口 CFG_DONE"放进
// DxgkCbSynchronizeExecution 里做：与 ISR 及在中断同步里执行的翻页互斥，写组整笔进影子寄存器之后才提交。
// 等提交位自清仍在调用方的 PASSIVE 上做（中断同步里不能等）。
typedef struct _RKG_DISP_VOP2_COMMIT {
  PRKG_DISP                 Disp;
  uint32_t                  CfgDone;         // 要写的提交值：按口取的 CFG_DONE，或目标 2 的 VP0
  const RKG_DISP_WIN_WRITE *W;
  ULONG                     N;
} RKG_DISP_VOP2_COMMIT;

// 同步例程（DIRQL，持中断锁）：整组写进影子寄存器，再写提交值。只写寄存器，不拿锁、不分配、不写日志。
static BOOLEAN
RkgDispVop2CommitRun (_In_ PVOID Ctx)
{
  RKG_DISP_VOP2_COMMIT *C = (RKG_DISP_VOP2_COMMIT *)Ctx;

  if (C->N != 0u) {
    RkgDispVop2WriteTable(C->Disp, C->W, C->N);
  }
  RkgDispVop2WriteReg(C->Disp, RKG_DISP_VOP2_CFG_DONE, C->CfgDone);
  return TRUE;
}

// 写组与一个提交值经中断同步发出（DIRQL 里写，与翻页和 ISR 串行）。中断没连上时直接写。
static BOOLEAN
RkgDispVop2CommitSyncDone (_Inout_ PRKG_DISP Disp, _In_ uint32_t CfgDone,
                           _In_reads_opt_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N)
{
  RKG_DISP_VOP2_COMMIT C;
  PGPU_DEVICE          Dev;

  if (Disp == NULL || Disp->Vop2 == NULL || (N != 0u && W == NULL)) {
    return FALSE;
  }
  C.Disp = Disp;
  C.CfgDone = CfgDone;
  C.W = W;
  C.N = N;
  Dev = Disp->Owner;
  // 中断没连上（启动前、停止后）时没有并发的翻页与 ISR：直接写。
  if (Dev != NULL && Dev->IrqConnected && RkgDxgkSynchronize(Dev, RkgDispVop2CommitRun, &C)) {
    return TRUE;
  }
  return RkgDispVop2CommitRun(&C);
}

BOOLEAN
RkgDispVop2CommitSync (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_opt_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  return RkgDispVop2CommitSyncDone(Disp, RkgDispPortHw[Port].CfgDone, W, N);
}

static const RKG_DISP_MMIO RkgDispVop2Mmio = { RkgDispVop2WriteReg, RkgDispVop2ReadReg };

// 拒绝一次换基址：计一次、按 #N 限频记 'W'，行里写出不满足的那一项（字段名、取值与要求，Why 由调用方按同一组
// 判据算）。Why 为空或没有填字段时写"原因未知"并列出地址的四项要求。DIRQL 上 GpuLog 自己丢弃日志，计数照常。
static VOID
RkgDispVop2Reject (_In_ ULONG Port, _In_ ULONG64 Pa, _In_opt_ const RKG_DISP_WRITE_WHY *Why)
{
  LONG Nth = InterlockedIncrement(&RkgDispVop2RejectSeq);

  if (Nth > RKG_DISP_VOP2_REJECT_LOG_FIRST && (Nth % 256) != 0) {
    return;
  }
  if (Why == NULL || Why->Field == NULL) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " base write rejected (#%ld): port %lu pa 0x%016llx, reason not known (the address "
           "needs port < %u, pa != 0, pa < 4 GiB, page aligned)", Nth, Port, (ULONGLONG)Pa, (ULONG)RKG_DISP_PORT_COUNT);
  } else if (Why->HasLimit != 0u) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " base write rejected (#%ld): port %lu pa 0x%016llx: %s = %llu (0x%llx), needs %s "
           "%llu (0x%llx); no writes", Nth, Port, (ULONGLONG)Pa, Why->Field, (ULONGLONG)Why->Value,
           (ULONGLONG)Why->Value, Why->Need, (ULONGLONG)Why->Limit, (ULONGLONG)Why->Limit);
  } else {
    GpuLog('W', RKG_DISP_LOG_VOP2 " base write rejected (#%ld): port %lu pa 0x%016llx: %s = %llu (0x%llx), needs %s; "
           "no writes", Nth, Port, (ULONGLONG)Pa, Why->Field, (ULONGLONG)Why->Value, (ULONGLONG)Why->Value, Why->Need);
  }
}

// 本口"当前桌面窗口"的记录值。翻页的写点与中断读回按它取 MST 偏移；端口越界时返回 0，
// 落在写清单的参数核对里一笔不写。
static ULONG
RkgDispVop2DeskWin (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  return (Disp != NULL && Port < RKG_DISP_PORT_COUNT) ? Disp->Desk.DeskWin[Port] : 0u;
}

// ---- 只写扫描地址的写清单 -----------------------------------------------------------------------------------------
// 桌面窗口沿用现有的窗口寄存器、只换扫描地址时的写清单：线性一笔 MST，AFBC 两笔（MST 与本窗口的 AFBCD_HDR_PTR，
// 解码器与窗口指向同一块缓冲）。MST 偏移按每口"当前桌面窗口"的记录取。本口 CFG_DONE 不在清单里，由发出的一方补在最后
// （每帧路径 RkgDispVop2IssueLayerWrites，慢路径 RkgDispVop2Settle）。参数不合格（端口、地址、布局与窗口，判据见
// RkgDispCalcBaseWriteTableLayout）时返回 0，*Why 写出不满足的那一项。只算不写，任意 IRQL。
static uint32_t
RkgDispVop2AddrWrites (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Layout, _In_ ULONG64 Pa,
                       _Out_writes_(RKG_DISP_BASE_WRITE_COUNT_AFBC) RKG_DISP_WIN_WRITE *Out,
                       _Out_ RKG_DISP_WRITE_WHY *Why)
{
  RKG_DISP_BASE_WRITE B[RKG_DISP_BASE_WRITE_COUNT_AFBC];
  ULONG               Win = RkgDispVop2DeskWin(Disp, Port);
  uint32_t            N;
  uint32_t            I;

  RtlZeroMemory(Why, sizeof(*Why));
  N = RkgDispCalcBaseWriteTableLayout(Port, Win, Layout, (uint64_t)Pa, B, RKG_DISP_BASE_WRITE_COUNT_AFBC);
  if (N < 2u || N > RKG_DISP_BASE_WRITE_COUNT_AFBC || B[N - 1u].Off != RKG_DISP_VOP2_CFG_DONE) {
    (VOID)RkgDispCalcDeskWriteWhy(Port, Win, Layout, (uint64_t)Pa, Why);
    return 0u;
  }
  for (I = 0; I + 1u < N; I++) {
    Out[I].Off = B[I].Off;
    Out[I].Mask = RKG_DISP_LAYER_ANY;
    Out[I].Val = B[I].Val;
  }
  return N - 1u;
}

// 每帧路径写一张窗口表并发本口 CFG_DONE（不拿锁、不等，可在 DIRQL）。读改写以软件缓存为底（RkgDispVop2WriteTable）：
// 同一张表对同一寄存器的后一笔（Cluster 的 WIN_CTRL0 使能笔）取到前一笔（格式码）写进去的值。KeMemoryBarrier 放在
// 写之前：每帧换基址前刚把帧拷进 WC 块，显式屏障保证那段拷贝对 VOP2 的 DMA 读可见后才发寄存器写（ARM64 的
// WRITE_REGISTER_ULONG 自带 DSB，这里保留作双保险）。
static VOID
RkgDispVop2IssueLayerWrites (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_(N) const RKG_DISP_WIN_WRITE *W,
                             _In_ ULONG N)
{
  KeMemoryBarrier();
  RkgDispVop2WriteTable(Disp, W, N);
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RkgDispPortHw[Port].CfgDone);
}

// 每帧的轻量路径：只写扫描地址（线性一笔、AFBC 两笔）与本口 CFG_DONE，不读、不等，可在 DIRQL 调用。
// 用于窗口不归本驱动描述的情形（第一个口沿用固件窗口、第二个口还没绑桌面）与蓝屏画面的钉住。
// TRUE = 写了；FALSE = 参数不合格、一笔都没写（写一行原因）。
BOOLEAN
RkgDispIssueBaseLayout (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ ULONG Layout)
{
  RKG_DISP_WIN_WRITE W[RKG_DISP_BASE_WRITE_COUNT_AFBC];
  RKG_DISP_WRITE_WHY Why;
  uint32_t           N;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return FALSE;                             // 没有映射：一笔都不写（GpuDisplay 与 Vop2Irq 都为 0 时没有上下文）
  }
  N = RkgDispVop2AddrWrites(Disp, Port, (uint32_t)Layout, Pa, W, &Why);
  if (N == 0u) {
    RkgDispVop2Reject(Port, Pa, &Why);
    return FALSE;
  }
  RkgDispVop2IssueLayerWrites(Disp, Port, W, (ULONG)N);
  return TRUE;
}

// 读本口已生效的扫描地址（MST 的读回值，端口不合格返回 0）。只读，可在 DIRQL 调用。
// 偏移按每口"当前桌面窗口"的记录取，与写点同源。
ULONG64
RkgDispReadBase (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Disp->Vop2 == NULL) {
    return 0;
  }
  return (ULONG64)RkgDispCalcBaseRead(&RkgDispVop2Mmio, Disp, Port, RkgDispVop2DeskWin(Disp, Port), NULL);
}

// 接管第一个口的只读快照——ESMART2 的 MST（固件正在扫描的地址）与 VP2 的 DSP_CTRL（standby 位）。
// 只读，不写任何寄存器；偏移按端口表推导（偏移核对在读写钩子里）。PASSIVE，StartDevice 里跑。
VOID
RkgDispVop2ReadPort0 (_In_ PRKG_DISP Disp, _Out_ ULONG64 *Mst, _Out_ ULONG *DspCtrl)
{
  if (Mst != NULL) {
    *Mst = 0;
  }
  if (DspCtrl != NULL) {
    *DspCtrl = 0;
  }
  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  if (Mst != NULL) {
    *Mst = RkgDispReadBase(Disp, RKG_DISP_PORT0);     // ESMART2 REGION0_YRGB_MST，0x1C14
  }
  if (DspCtrl != NULL) {
    *DspCtrl = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[RKG_DISP_PORT0].Vp));
  }
}

// ---- 慢路径的等待与写组（PASSIVE） --------------------------------------------------------------------------------
// 慢路径写 VOP2 只有一种做法：写组与本口 CFG_DONE 经中断同步一起发出（RkgDispVop2CommitSync，与 DIRQL 的翻页和 ISR
// 串行），在 PASSIVE 上等生效，生效之后按写组读回比对。参考的提交同样是先写齐一帧的寄存器、再置本口的 cfg_done，
// 以 cfg_done 位自清为生效 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2014-2039 vop2_crtc_atomic_flush、
// 2403-2414]。等待只有一个轮询循环（RkgDispVop2Wait），三种判据：
//   * CFG：本口提交位自清（影子寄存器已取走）。本口须在出帧：待机之后本口不再取影子寄存器，这一位不会自清。
//   * MST：本口桌面窗口的 MST 读回等于要写的地址（换扫描地址的确认，读回经 RkgDispCalcBaseRead）。
//   * HOLD：本口 INT_RAW 的 DSP_HOLD_VALID 置位（进待机已生效，调用方先清这一位）。
// 预算 100 ms、每步 5 ms；睡眠按时钟中断取整，只用于慢路径。
#define RKG_DISP_VOP2_WAIT_CFG   0u
#define RKG_DISP_VOP2_WAIT_MST   1u
#define RKG_DISP_VOP2_WAIT_HOLD  2u

// 定时器到期：叫醒正在等 VOP2 生效的线程。DISPATCH。
_Use_decl_annotations_
VOID
RkgDispVop2TimerFire (PEX_TIMER Timer, PVOID Context)
{
  UNREFERENCED_PARAMETER(Timer);
  if (Context == NULL) {
    return;
  }
  (VOID)KeSetEvent(&((PRKG_DISP)Context)->Vop2Io.Vop2Tick, IO_NO_INCREMENT, FALSE);
}

// 等两步之间 5 ms。KeDelayExecutionThread 的到期时刻按系统时钟节拍取整（缺省 15.6 ms），开发板实测一次 5 ms 的等待
// 落在 9～16 ms；高分辨率定时器不受节拍限制。定时器没有分配到时退回 KeDelayExecutionThread。
// 上一次睡眠留下的到期通知最多让本次提前醒一次，外层循环多查一次判据，没有别的影响。
static VOID
RkgDispVop2Sleep (_In_ PRKG_DISP Disp)
{
  LARGE_INTEGER T;

  if (Disp->Vop2Io.Vop2Timer == NULL) {
    T.QuadPart = -(LONGLONG)(RKG_DISP_VOP2_POLL_INTERVAL_MS * 10000u);
    (VOID)KeDelayExecutionThread(KernelMode, FALSE, &T);
    return;
  }
  KeClearEvent(&Disp->Vop2Io.Vop2Tick);
  (VOID)ExSetTimer(Disp->Vop2Io.Vop2Timer, -(LONGLONG)(RKG_DISP_VOP2_POLL_INTERVAL_MS * 10000u), 0, NULL);
  T.QuadPart = -(LONGLONG)(RKG_DISP_VOP2_TIMER_WAIT_MS * 10000u);
  (VOID)KeWaitForSingleObject(&Disp->Vop2Io.Vop2Tick, Executive, KernelMode, FALSE, &T);
}

// *Last 回最后一次读到的值（CFG：CFG_DONE；MST：MST；HOLD：INT_RAW）。判据成立返回 TRUE，超时返回 FALSE。
static BOOLEAN
RkgDispVop2Wait (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Kind, _In_ ULONG64 Pa, _Out_ ULONG *Last,
                 _Out_ ULONG *Polls, _Out_ ULONG *ElapsedMs)
{
  ULONG64       Qpc;
  ULONG64       Start;
  ULONG64       Now;
  ULONG         Poll = 0;
  ULONG         Val = 0;
  BOOLEAN       Ok = FALSE;

  Start = KeQueryInterruptTimePrecise(&Qpc);
  for (;;) {
    Poll++;
    if (Kind == RKG_DISP_VOP2_WAIT_MST) {
      Val = (ULONG)RkgDispCalcBaseRead(&RkgDispVop2Mmio, Disp, Port, RkgDispVop2DeskWin(Disp, Port), NULL);
      Ok = (BOOLEAN)((ULONG64)Val == Pa);
    } else if (Kind == RKG_DISP_VOP2_WAIT_HOLD) {
      Val = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_INT_RAW(RkgDispPortHw[Port].Vp));
      Ok = (BOOLEAN)((Val & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0u);
    } else {
      Val = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
      Ok = (BOOLEAN)((Val & RKG_DISP_VOP2_CFG_DONE_BIT(Port)) == 0u);
    }
    if (Ok) {
      break;
    }
    Now = KeQueryInterruptTimePrecise(&Qpc);
    if (Now - Start >= (ULONG64)RKG_DISP_VOP2_POLL_TIMEOUT_MS * 10000ull) {
      break;                                  // 超时 = 失败（影子寄存器下可能尚未生效）
    }
    RkgDispVop2Sleep(Disp);
  }
  Now = KeQueryInterruptTimePrecise(&Qpc);
  *Last = Val;
  *Polls = Poll;
  *ElapsedMs = (ULONG)((Now - Start) / 10000ull);
  return Ok;
}

// 写组的写入值预算、逐笔日志与读回比对（定义在"PASSIVE 写组的预算、日志与读回"一节）。
static VOID RkgDispVop2GroupPredict(_In_ PRKG_DISP Disp, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N,
                                    _Out_writes_(N) uint32_t *Out);
static VOID RkgDispVop2GroupLog(_In_ PRKG_DISP Disp, _In_ PCSTR Tag, _In_reads_(N) const RKG_DISP_WIN_WRITE *W,
                                _In_ ULONG N, _In_reads_(N) const uint32_t *Pred, _In_reads_opt_(N) const PCSTR *Names);
static ULONG RkgDispVop2GroupCheck(_In_ PRKG_DISP Disp, _In_ PCSTR Tag, _In_reads_(N) const RKG_DISP_WIN_WRITE *W,
                                   _In_ ULONG N, _In_reads_(N) const uint32_t *Pred,
                                   _In_reads_opt_(N) const PCSTR *Names, _In_ BOOLEAN Ok);

// 慢路径的一笔写组：写、提交、等、读回（PASSIVE）。Flags：
//   RKG_DISP_SETTLE_LOG    写之前逐笔记一行（Tag、名字、写前的软件缓存值、写入值与掩码）；
//   RKG_DISP_SETTLE_CHECK  生效之后按写组读回比对（同一偏移只比最后一笔，共享的层序寄存器不比）；
//   RKG_DISP_SETTLE_MST    等本口桌面窗口的 MST 读回等于 Pa；不置时等本口提交位自清；
//   RKG_DISP_SETTLE_NOWAIT 只发出、不等（调用方另有等法，或本口不在出帧）。
// W 可为空、N 为 0：只发本口 CFG_DONE。LOG 与 CHECK 要求 N 不超过 RKG_DISP_VOP2_GROUP_MAX，超过时一笔不写、返回 FALSE。
// Out 回轮询次数、用时、最后一次读回、读回不一致的笔数与是否生效；返回 TRUE = 生效且读回一致。
BOOLEAN
RkgDispVop2Settle (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_opt_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N,
                   _In_ uint32_t Flags, _In_ ULONG64 Pa, _In_opt_ PCSTR Tag, _In_reads_opt_(N) const PCSTR *Names,
                   _Out_ RKG_DISP_VOP2_SETTLE *Out)
{
  uint32_t Pred[RKG_DISP_VOP2_GROUP_MAX];
  BOOLEAN  Group = (BOOLEAN)((Flags & (RKG_DISP_SETTLE_LOG | RKG_DISP_SETTLE_CHECK)) != 0u);

  RtlZeroMemory(Out, sizeof(*Out));
  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT || (N != 0u && W == NULL) ||
      (Group && N > RKG_DISP_VOP2_GROUP_MAX)) {
    Out->Bad = N;
    return FALSE;
  }
  if (Tag == NULL) {
    Tag = "write group";
  }
  if (Group && N != 0u) {
    RkgDispVop2GroupPredict(Disp, W, N, Pred);
    if ((Flags & RKG_DISP_SETTLE_LOG) != 0u) {
      RkgDispVop2GroupLog(Disp, Tag, W, N, Pred, Names);
    }
  }
  KeMemoryBarrier();
  if (!RkgDispVop2CommitSync(Disp, Port, W, N)) {
    Out->Bad = N;
    return FALSE;
  }
  if ((Flags & RKG_DISP_SETTLE_NOWAIT) != 0u) {
    Out->Ok = TRUE;
    return TRUE;
  }
  Out->Ok = RkgDispVop2Wait(Disp, Port, ((Flags & RKG_DISP_SETTLE_MST) != 0u) ? RKG_DISP_VOP2_WAIT_MST
                                                                             : RKG_DISP_VOP2_WAIT_CFG,
                            Pa, &Out->Last, &Out->Polls, &Out->ElapsedMs);
  Out->CfgDone = ((Flags & RKG_DISP_SETTLE_MST) != 0u) ? RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE) : Out->Last;
  if ((Flags & RKG_DISP_SETTLE_CHECK) != 0u && N != 0u) {
    Out->Bad = RkgDispVop2GroupCheck(Disp, Tag, W, N, Pred, Names, Out->Ok);
  }
  return (BOOLEAN)(Out->Ok && Out->Bad == 0u);
}

// ---- 桌面窗口的关窗口入口 -----------------------------------------------------------------------------------------
// 只写本口当前桌面窗口的使能位（WIN_EN = 0；Cluster 是 WIN_CTRL0 与 CLUSTER_CTRL 两处，RkgDispCalcPort0LayerEnWrite），
// 与本口 CFG_DONE 经中断同步一起发出（RkgDispVop2CommitSync：与翻页和 ISR 串行，写组整笔进影子寄存器之后才提交）。
// 窗口关着时 VOP2 只出背景色，不读任何缓冲；窗口的其余寄存器不动，下一次翻页按待写描述写整张表重开。
// 参考停用平面只清使能位、由 CRTC 提交 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1179-1195
// vop2_plane_atomic_disable]。调用方在 CFG_DONE 前写进影子寄存器的其它笔（背景色、转换位）随这一笔提交。
// Wait 为 TRUE 时在 PASSIVE 上轮询提交位自清（本口须在出帧）；Polls、ElapsedMs 可为 NULL。
BOOLEAN
RkgDispDeskClose (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Wait, _Out_opt_ ULONG *Polls,
                  _Out_opt_ ULONG *ElapsedMs, _Out_ PCSTR *Why)
{
  RKG_DISP_WIN_WRITE   W[2];
  RKG_DISP_VOP2_SETTLE S;
  uint32_t             N;

  *Why = NULL;
  if (Polls != NULL) {
    *Polls = 0;
  }
  if (ElapsedMs != NULL) {
    *ElapsedMs = 0;
  }
  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    *Why = "vop2 is not mapped or the port is out of range";
    return FALSE;
  }
  N = RkgDispCalcPort0LayerEnWrite(RkgDispVop2DeskWin(Disp, Port), 0u, W, 2u);
  if (N == 0u || N > 2u) {
    *Why = "the desktop window record has no enable bit to clear";
    GpuLog('W', RKG_DISP_LOG_VOP2 " port %lu desktop window %lu not closed: %s", Port, RkgDispVop2DeskWin(Disp, Port),
           *Why);
    return FALSE;
  }
  (VOID)RkgDispVop2Settle(Disp, Port, W, (ULONG)N, Wait ? 0u : RKG_DISP_SETTLE_NOWAIT, 0u, NULL, NULL, &S);
  if (Polls != NULL) {
    *Polls = S.Polls;
  }
  if (ElapsedMs != NULL) {
    *ElapsedMs = S.ElapsedMs;
  }
  if (S.Bad != 0u) {
    *Why = "the close writes could not be issued";
    return FALSE;
  }
  if (!S.Ok) {
    *Why = "cfg_done after closing the desktop window did not self clear";
    GpuLog('W', RKG_DISP_LOG_VOP2 " port %lu desktop window %lu close: %s", Port, RkgDispVop2DeskWin(Disp, Port), *Why);
    return FALSE;
  }
  // 桌面窗口关掉了：清"上一次写进桌面窗口的层 0 几何"（只由翻页一侧读写的记录，这是它唯一的翻页之外的一笔）。
  // 下一笔翻页因此重写整张表，把关掉的窗口按当前几何重新打开（整张表每帧都写使能位时是同一保证）。
  InterlockedIncrement(&Disp->Desk.DeskL0Seq[Port]);
  Disp->Desk.DeskL0[Port].Valid = 0u;
  InterlockedIncrement(&Disp->Desk.DeskL0Seq[Port]);
  return TRUE;
}

// 与关窗口同一组使能笔写 1。源不可见期间翻页照写窗口表与地址（使能位写 0），所以这里只差使能位。
BOOLEAN
RkgDispDeskOpen (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PCSTR *Why)
{
  RKG_DISP_WIN_WRITE W[2];
  uint32_t           N;

  *Why = NULL;
  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    *Why = "vop2 is not mapped or the port is out of range";
    return FALSE;
  }
  N = RkgDispCalcPort0LayerEnWrite(RkgDispVop2DeskWin(Disp, Port), 1u, W, 2u);
  if (N == 0u || N > 2u) {
    *Why = "the desktop window record has no enable bit to set";
    return FALSE;
  }
  if (!RkgDispVop2CommitSync(Disp, Port, W, (ULONG)N)) {
    *Why = "the open writes could not be issued";
    return FALSE;
  }
  return TRUE;
}

BOOLEAN
RkgDispPortHidden (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  ULONG Feed;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  Feed = Disp->Tgt[Port].Feed;
  return (Feed < RKG_DISP_SRC_COUNT && InterlockedCompareExchange(&Disp->SrcHidden[Feed], 0, 0) != 0) ? TRUE : FALSE;
}

// ---- 桌面窗口的整张表（翻页、慢路径与恢复） ------------------------------------------------------------------------
// 一块缓冲写进本口桌面窗口时按"只写地址 / 整张 AFBC 表 / 整张线性表"三支选写法（翻页按 RkgDispCalcDeskFlipPlan 选，
// 两个口相同）。只写地址走 RkgDispIssueBaseLayout（每帧）或 RkgDispSwitchDesk 的 ADDR 支（慢路径）；整张表由下面的
// RkgDispVop2DeskTableWrites 排清单，每帧路径 RkgDispIssueDeskTable、慢路径 RkgDispSwitchDesk 写清单并发本口 CFG_DONE。
// 整张表（线性与 AFBC 都一样）的源矩形、目标矩形与缩放取本口记下的窗口几何（与绑定、换模式第 6 步写窗口用的
// 同一份，见下面的记录），记录对不上窗口时按源宽高 1:1。Cluster 的读通道号取池的同一张表，电源核对读
// SYS_STATUS0 实值。只读状态与写寄存器，不拿锁、不分配，任意 IRQL（慢路径在 PASSIVE）。

uint32_t
RkgDispReadSysStatus0 (_In_ PRKG_DISP Disp)
{
  if (Disp == NULL || Disp->Vop2 == NULL) {
    return 0u;
  }
  return RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
}

// 桌面窗口的窗口几何记录（字段与并发口径见 dispout.h 里 RKG_DISP 的 DeskGeom 一节）。写入方持 Disp->Lock，
// 同一口不会两个写入方交错；InterlockedIncrement 是全屏障，序号的两次加 1 把几何的写夹在中间。
VOID
RkgDispDeskGeomPublish (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const RKG_DISP_WIN_GEOM *Geom)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  (VOID)InterlockedIncrement(&Disp->Desk.DeskGeomSeq[Port]);    // 奇数：正在改写
  if (Geom != NULL) {
    Disp->Desk.DeskGeom[Port] = *Geom;
    Disp->Desk.DeskGeomValid[Port] = 1u;
  } else {
    Disp->Desk.DeskGeomValid[Port] = 0u;
  }
  (VOID)InterlockedIncrement(&Disp->Desk.DeskGeomSeq[Port]);    // 偶数：写完
}

// 读记录的三个结论 RKG_DISP_DESK_GEOM_* 在 dispout_calc.h（怎样用由纯函数 RkgDispCalcDeskGeomUse 定）。

// 读记录：前后各读一次序号（InterlockedCompareExchange 是全屏障，拷贝不会被挪到两次读之外）。翻页在 DIRQL 打断了
// 同一个处理器上正在改写的线程时，前一次读到的序号是奇数，按 BUSY 回，不会把半份几何当成完整的。
static uint32_t
RkgDispDeskGeomRead (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ RKG_DISP_WIN_GEOM *Out, _Out_ LONG *Seq)
{
  LONG  Before;
  LONG  After;
  ULONG Valid;

  Before = InterlockedCompareExchange(&Disp->Desk.DeskGeomSeq[Port], 0, 0);
  *Out = Disp->Desk.DeskGeom[Port];
  Valid = Disp->Desk.DeskGeomValid[Port];
  After = InterlockedCompareExchange(&Disp->Desk.DeskGeomSeq[Port], 0, 0);
  *Seq = After;
  if ((Before & 1) != 0 || Before != After) {
    return RKG_DISP_DESK_GEOM_BUSY;
  }
  return (Valid != 0u) ? RKG_DISP_DESK_GEOM_OK : RKG_DISP_DESK_GEOM_NONE;
}

// 读本口的窗口几何记录，只回答"有没有一份完整的"（核对与翻页的层 0 复合用）：没有记录或正赶上改写都返回 0，
// 调用方按 1:1 复合。任意 IRQL，不拿锁。
uint32_t
RkgDispDeskGeomReadOk (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ RKG_DISP_WIN_GEOM *Out)
{
  LONG Seq;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Out == NULL) {
    return 0u;
  }
  return (RkgDispDeskGeomRead(Disp, Port, Out, &Seq) == RKG_DISP_DESK_GEOM_OK) ? 1u : 0u;
}

// 每个 Cluster 窗口第一次 AFBC 表与厂商取值不符时写的行数（之后只计数）。
static volatile LONG RkgDispVop2RefMismatchSeq[3];

// AFBC 表是整幅 1:1 扫到屏的 (0,0) 时，与厂商内核在同一宽高、同一格式（Format 是缓冲的格式，10 位桌面的 AFBCD_CTRL
// 格式码与 8 位不同）、本驱动的修饰符下写的各字段逐项比（RkgDispCalcClAfbcRef、RkgDispCalcClAfbcRefCheck）；不符时每个
// 窗口第一次写一行 W（字段、格式、表的值、厂商的值），表照常写。DIRQL 上 GpuLog 丢弃，绑定与换窗在 PASSIVE，行写得出来。
// 带缩放或居中的表不比（厂商取值按 1:1 代入）；RkgDispCalcClAfbcRef 不收的格式没有厂商取值，不比（AFBC 写表本身只收同样
// 五种格式，别的格式走不到这里）。任意 IRQL，不拿锁。
static VOID
RkgDispVop2WinTableRefCheck (_In_ ULONG Window, _In_ const RKG_DISP_WIN_GEOM *Geom, _In_ uint32_t Format,
                             _In_ uint32_t BufW, _In_ uint32_t BufH, _In_reads_(N) const RKG_DISP_WIN_WRITE *W,
                             _In_ uint32_t N)
{
  RKG_DISP_WIN_WRITE Ref[RKG_DISP_CL_AFBC_REF_COUNT];
  uint32_t           RefN;
  uint32_t           Bad = 0u;
  uint32_t           Have = 0u;
  ULONG              Slot;
  LONG               Nth;

  if (Geom->Plan.DstX != 0u || Geom->Plan.DstY != 0u || Geom->Plan.DstW != Geom->SrcW ||
      Geom->Plan.DstH != Geom->SrcH || BufW != Geom->SrcW || BufH != Geom->SrcH) {
    return;
  }
  RefN = RkgDispCalcClAfbcRef(Window, Geom->SrcW, Geom->SrcH, Format, RKG_DISP_AFBC_MOD_DESK, 0u, Ref,
                              RKG_DISP_CL_AFBC_REF_COUNT);
  if (RefN == 0u || RkgDispCalcClAfbcRefCheck(Ref, RefN, W, N, &Bad, &Have) != 0u) {
    return;
  }
  Slot = (Window == RKG_DISP_WIN_CLUSTER1) ? 0u : ((Window == RKG_DISP_WIN_CLUSTER2) ? 1u : 2u);
  Nth = InterlockedIncrement(&RkgDispVop2RefMismatchSeq[Slot]);
  if (Nth == 1) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " window %lu afbc table %lux%lu format %lu: %s @0x%04lx is 0x%08lx in bits 0x%08lx, "
           "the vendor driver writes 0x%08lx; the table is written as built (later mismatches on this window are counted "
           "only)",
           Window, (ULONG)Geom->SrcW, (ULONG)Geom->SrcH, (ULONG)Format, RkgDispCalcClAfbcRefName(Bad),
           (ULONG)Ref[Bad].Off, (ULONG)Have, (ULONG)Ref[Bad].Mask, (ULONG)Ref[Bad].Val);
  }
}

// 一个窗口按窗口几何与布局的整张打开表，三处共用：每帧翻页的桌面整张表（RkgDispVop2DeskTableBuild）、第二个口的桌面
// 绑定（RkgDispLayerBindCommon）与第一个口换窗到 CLUSTER2（RkgDispPort0DeskSwitchTo）。Esmart 只有 11 笔线性表
// （RkgDispCalcLayerWindowWrites；带缩放的层 0 换成带横向滤波的 RkgDispCalcLayerWindowWritesFilter），Cluster 线性
// 13 笔（RkgDispCalcMpoClusterOpenWrites）、AFBC 20 笔
// （RkgDispCalcMpoClusterAfbcWrites），读通道号取读通道号表（RkgDispCalcMpoWinIds），电源核对按 SYS_STATUS0 现值，几何几格
// 按同一组填法（RkgDispCalcDeskLinearGeom / RkgDispCalcDeskAfbcGeom）。Format 是缓冲的格式，BufW/BufH 是分配宽高（AFBC 用）。
// Cluster 的两张表排好之后再核一次 WIN_CTRL1 那一笔的掩码含两个隔行取位（RkgDispCalcDeskClCtrl1；写表本身已总盖这两位）：
// 不隔行取时写 0，不把上一次缩小时置的 GT2/GT4 留在寄存器里；AFBC 表再与厂商取值比一次（RkgDispVop2WinTableRefCheck，只写日志）。
// 转换位不在这里并入（调用方按本口在出的编码并）。回笔数；0 = 不可用，*Why 写出不满足的那一项。任意 IRQL，不拿锁。
// L0 非 NULL 是层 0 带缩放的那一支（每帧翻页的桌面写表，几何按 RkgDispCalcMpoLayer0Geom 的复合结果，与核对同一张表、
// 同一个滤波函数）：源矩形整块照抄（线性表的扫描地址与宽高、AFBC 的 AFBCD_PIC_OFFSET 由写表按它们算，填法与核对的
// RkgDispCalcMpoLayer0WinIn 同式），不与厂商取值比（表不是整幅 1:1）。
static uint32_t
RkgDispVop2WinTable (_In_ PRKG_DISP Disp, _In_ ULONG Window, _In_ const RKG_DISP_WIN_GEOM *Geom, _In_ uint32_t Layout,
                     _In_ uint32_t Format, _In_ uint32_t BufW, _In_ uint32_t BufH, _In_ ULONG64 Pa,
                     _In_opt_ const RKG_DISP_MPO_LAYER0_GEOM *L0,
                     _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max, _Out_ RKG_DISP_WRITE_WHY *Why)
{
  RKG_DISP_MPO_CL_IN        ClIn;
  RKG_DISP_MPO_CL_PLAN      ClPlan;
  RKG_DISP_MPO_CL_AFBC_IN   AfIn;
  RKG_DISP_MPO_CL_AFBC_PLAN AfPlan;
  RKG_DISP_WIN_GEOM         L0Geom;
  uint32_t                  IsCluster = RkgDispCalcMpoWinIsCluster(Window);
  uint32_t                  Bus = 0u;
  uint32_t                  YrgbId = 0u;
  uint32_t                  UvId = 0u;
  uint32_t                  R;
  uint32_t                  N;
  uint32_t                  I;

  RtlZeroMemory(Why, sizeof(*Why));
  if (L0 != NULL) {
    // 层 0 带缩放：几何按复合结果重建（行距仍取这块缓冲的）。Esmart 的源矩形必须从分配首地址起（核对已判）。
    RkgDispCalcMpoLayer0WinIn(L0, Format, Geom->Pitch, &L0Geom, NULL, NULL);
    Geom = &L0Geom;
  }
  // Esmart 窗口没有 AFBC 解码器，只有 11 笔线性表；布局值既不是线性也不是 AFBC 时两类窗口都不排表。
  if (Layout != RKG_DISP_LAYOUT_LINEAR && (Layout != RKG_DISP_LAYOUT_AFBC || IsCluster == 0u)) {
    Why->Field = "window layout";
    Why->Value = Layout;
    Why->Need = "linear, or afbc on a cluster window";
    return 0u;
  }
  if (IsCluster == 0u) {
    // 横向放大的滤波按层 0 的拉伸质量选（竖向与缩小双线性，见 RkgDispCalcMpoSclFilter）：带缩放的层 0（L0 非空）
    // 与核对试算用同一个函数、同一个来源（复合几何里的 StretchQuality），其余调用方按缺省的双线性写。
    if (L0 != NULL) {
      N = RkgDispCalcLayerWindowWritesFilter(Window, Pa, Geom,
                                             RkgDispCalcMpoSclFilter(L0->ModeX, 1u, L0->StretchQuality), Out, Max);
    } else {
      N = RkgDispCalcLayerWindowWrites(Window, Pa, Geom, Out, Max);
    }
    if (N == 0u) {
      Why->Field = "esmart window table: buffer pitch";
      Why->Value = Geom->Pitch;
      Why->Need = "a window geometry the esmart table takes (source, pitch and destination inside the screen, a page "
                  "aligned address below 4 GiB); source width x 4 =";
      Why->HasLimit = 1u;
      Why->Limit = (uint64_t)Geom->SrcW * 4u;
    }
    return N;
  }
  // 读通道号按同一张表取（CLUSTER0 2/3、CLUSTER1 6/7、CLUSTER2 2/3）；三个出参都要真实指针。
  if (RkgDispCalcMpoWinIds(Window, &Bus, &YrgbId, &UvId) == 0u) {
    Why->Field = "cluster window in the axi read id table";
    Why->Value = Window;
    Why->Need = "a cluster window (0, 1, 6 or 7) with a bus and a read id pair";
    return 0u;
  }
  if (Layout == RKG_DISP_LAYOUT_AFBC) {
    RtlZeroMemory(&AfIn, sizeof(AfIn));
    AfIn.Window = Window;
    AfIn.Format = Format;
    AfIn.YrgbId = YrgbId;
    AfIn.UvId = UvId;
    (VOID)RkgDispCalcDeskAfbcGeom(Geom, BufW, BufH, &AfIn);
    if (L0 != NULL) {
      AfIn.SrcLeft = L0->SrcLeft;                // 源矩形左上写进 AFBCD_PIC_OFFSET（现行写法）
      AfIn.SrcTop = L0->SrcTop;
    }
    AfIn.Pa = Pa;
    AfIn.SysStatus0 = RkgDispReadSysStatus0(Disp);
    R = RkgDispCalcMpoClusterAfbcWrites(&AfIn, &AfPlan);
    if (R != RKG_DISP_MPO_CL_OK) {
      RkgDispCalcMpoClWhy(R, NULL, &AfIn, Why);
      return 0u;
    }
    N = AfPlan.Writes;
    if (N == 0u || N > Max) {
      Why->Field = "afbc window table length";
      Why->Value = N;
      Why->Need = "1 up to";
      Why->HasLimit = 1u;
      Why->Limit = Max;
      return 0u;
    }
    for (I = 0; I < N; I++) {
      Out[I] = AfPlan.W[I];
    }
    (VOID)RkgDispCalcDeskClCtrl1(Out, N, Window);
    if (L0 == NULL) {
      RkgDispVop2WinTableRefCheck(Window, Geom, Format, BufW, BufH, Out, N);
    }
    return N;
  }
  RtlZeroMemory(&ClIn, sizeof(ClIn));
  ClIn.Window = Window;
  ClIn.Format = Format;
  ClIn.YrgbId = YrgbId;
  ClIn.UvId = UvId;
  (VOID)RkgDispCalcDeskLinearGeom(Geom, &ClIn);
  if (L0 != NULL) {
    ClIn.SrcLeft = L0->SrcLeft;                  // 扫描地址 = Pa + 源上 × 行距 + 源左 × 4
    ClIn.SrcTop = L0->SrcTop;
    ClIn.SrcRight = L0->SrcLeft + (int32_t)L0->SrcW;   // 右下随左上一起照抄：写表按 右下 − 左上 取宽高，
    ClIn.SrcBottom = L0->SrcTop + (int32_t)L0->SrcH;   // 与核对的填法（RkgDispCalcMpoLayer0WinIn 的 Cl 支）同式
    ClIn.BufW = BufW;                            // 源矩形要在分配之内
    ClIn.BufH = BufH;
  }
  ClIn.Pa = Pa;
  ClIn.SysStatus0 = RkgDispReadSysStatus0(Disp);
  R = RkgDispCalcMpoClusterOpenWrites(&ClIn, &ClPlan);
  if (R != RKG_DISP_MPO_CL_OK) {
    RkgDispCalcMpoClWhy(R, &ClIn, NULL, Why);
    return 0u;
  }
  N = ClPlan.Writes;
  if (N == 0u || N > Max) {
    Why->Field = "linear cluster window table length";
    Why->Value = N;
    Why->Need = "1 up to";
    Why->HasLimit = 1u;
    Why->Limit = Max;
    return 0u;
  }
  for (I = 0; I < N; I++) {
    Out[I] = ClPlan.W[I];
  }
  (VOID)RkgDispCalcDeskClCtrl1(Out, N, Window);
  return N;
}

// 一行写表拒绝的原因（RKG_DISP_WRITE_WHY）：Tag 是哪一处、Window 是窗口。写组之前调。
static VOID
RkgDispVop2WinTableWhyLog (_In_ PCSTR Tag, _In_ ULONG Window, _In_ const RKG_DISP_WRITE_WHY *Why)
{
  if (Why->Field == NULL) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " %s (window %lu): the open write table is rejected, reason not known; no writes", Tag,
           Window);
  } else if (Why->HasLimit != 0u) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " %s (window %lu): the open write table is rejected: %s = %llu (0x%llx), needs %s %llu "
           "(0x%llx); no writes", Tag, Window, Why->Field, (ULONGLONG)Why->Value, (ULONGLONG)Why->Value, Why->Need,
           (ULONGLONG)Why->Limit, (ULONGLONG)Why->Limit);
  } else {
    GpuLog('W', RKG_DISP_LOG_VOP2 " %s (window %lu): the open write table is rejected: %s = %llu (0x%llx), needs %s; "
           "no writes", Tag, Window, Why->Field, (ULONGLONG)Why->Value, (ULONGLONG)Why->Value, Why->Need);
  }
}

// 排本口桌面窗口的整张写清单：几何取本口的窗口几何记录，表按 RkgDispVop2WinTable。
// L0 非 NULL 是层 0 带缩放的那一支（每帧翻页）：几何按 L0 的复合结果，与核对同一张表；其余按窗口几何记录。
// BusyAsNone 只有蓝屏一支传 TRUE：记录正赶上改写时按窗口记录 1:1 排表、不写日志（RkgDispCalcDeskGeomUse）。
// 回笔数；0 = 窗口或参数不可用（调用方按写点拒绝处理，一笔都不写），Why 非空时写出不满足的那一项。
// 线路格式的转换位由下面的 RkgDispVop2DeskTableWritesWhy 并进这张表。
static uint32_t
RkgDispVop2DeskTableBuild (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                           _In_ ULONG64 Pa, _In_opt_ const RKG_DISP_MPO_LAYER0_GEOM *L0,
                           _Out_ RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max,
                           _Out_opt_ RKG_DISP_WRITE_WHY *Why, _In_ BOOLEAN BusyAsNone)
{
  RKG_DISP_WIN_GEOM         Rec;
  RKG_DISP_WIN_GEOM         Geom;
  RKG_DISP_WRITE_WHY        Dummy;
  ULONG                     Window;
  LONG                      Seq = 0;
  uint32_t                  Got;
  uint32_t                  Use;
  uint32_t                  N;

  if (Why == NULL) {
    Why = &Dummy;
  }
  RtlZeroMemory(Why, sizeof(*Why));
  if (Disp == NULL || Buf == NULL || Out == NULL || Port >= RKG_DISP_PORT_COUNT) {
    Why->Field = "desktop table input";
    Why->Need = "a display context, a buffer, an output table and port < 2";
    Why->Value = Port;
    return 0u;
  }
  Window = RkgDispVop2DeskWin(Disp, Port);
  if (Buf->Layout != RKG_DISP_LAYOUT_LINEAR &&
      (Buf->Layout != RKG_DISP_LAYOUT_AFBC || RkgDispCalcMpoWinIsCluster(Window) == 0u)) {
    (VOID)RkgDispCalcDeskWriteWhy(Port, Window, Buf->Layout, Pa, Why);
    return 0u;
  }
  // 源矩形、目标矩形与缩放取本口记下的窗口几何（绑定与换模式第 6 步写窗口的同一份），线性表与 AFBC 表取同一份；
  // 记录的源宽高与窗口记录（Buf->Width/Height）对不上或没有记录时按源宽高 1:1。正赶上改写时这一帧不排表，按写点
  // 拒绝（下一帧再排），不拿半份几何去写窗口；蓝屏一支（BusyAsNone）没有下一帧，改按窗口记录 1:1。L0 非 NULL
  // （层 0 带缩放）时不读记录：几何由调用方按复合结果给，与核对同一份；这里只按窗口记录造一份合法的行距格，
  // WinTable 重建几何时取它。
  if (L0 == NULL) {
    Got = RkgDispDeskGeomRead(Disp, Port, &Rec, &Seq);
    Use = RkgDispCalcDeskGeomUse(Got, BusyAsNone ? 1u : 0u);
    if (Use == RKG_DISP_DESK_USE_REJECT) {
      LONG Nth = InterlockedIncrement(&RkgDispDeskGeomBusySeq[Port]);

      if (Nth <= RKG_DISP_VOP2_REJECT_LOG_FIRST || (Nth % 256) == 0) {
        GpuLog('W', RKG_DISP_LOG_VOP2 " port %lu %s desktop table not built (#%ld): the window geometry record "
               "(seq %ld) was being rewritten while this flip read it; no writes, a later flip builds the table",
               Port, (Buf->Layout == RKG_DISP_LAYOUT_AFBC) ? "afbc" : "linear", Nth, Seq);
      }
      Why->Field = "window geometry record sequence";
      Why->Value = (uint64_t)(ULONG)Seq;
      Why->Need = "even and unchanged while the flip reads the record";
      return 0u;
    }
    (VOID)RkgDispCalcDeskGeomPick((Use == RKG_DISP_DESK_USE_REC) ? &Rec : NULL, Buf->Width, Buf->Height, Buf->Pitch,
                                  &Geom);
  } else {
    (VOID)RkgDispCalcDeskGeomPick(NULL, Buf->Width, Buf->Height, Buf->Pitch, &Geom);
  }
  N = RkgDispVop2WinTable(Disp, Window, &Geom, Buf->Layout, Buf->Format, Buf->BufW, Buf->BufH, Pa, L0, Out, Max, Why);
  return N;
}

// 整张表连线路格式的转换位（R2Y、CSC）一起写：并在桌面窗口 CTRL0（Cluster 是 WIN_CTRL0）的最后一笔里，编码取本口实际
// 在出的线路编码（Wire.Port[]，DIRQL 上只读标量），RGB 时清 R2Y（Cluster 也清 CSC）。每帧写整张表时转换位与窗口一起定下。
// 喂本口的源不可见时使能位写 0（RkgDispCalcWinTableHide），其余笔照写。
static uint32_t
RkgDispVop2DeskTableWritesWhy (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                               _In_ ULONG64 Pa, _Out_ RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max,
                               _Out_opt_ RKG_DISP_WRITE_WHY *Why)
{
  uint32_t N = RkgDispVop2DeskTableBuild(Disp, Port, Buf, Pa, NULL, Out, Max, Why, FALSE);

  if (N != 0u) {
    (VOID)RkgDispCalcWinTableYuv(Out, N, (uint32_t)RkgDispVop2DeskWin(Disp, Port), RkgDispWireEncodingNow(Disp, Port),
                                 RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace));
    if (RkgDispPortHidden(Disp, Port)) {
      (VOID)RkgDispCalcWinTableHide(Out, N, (uint32_t)RkgDispVop2DeskWin(Disp, Port));
    }
  }
  return N;
}

uint32_t
RkgDispVop2DeskTableWrites (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                            _In_ ULONG64 Pa, _Out_ RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max)
{
  return RkgDispVop2DeskTableWritesWhy(Disp, Port, Buf, Pa, Out, Max, NULL);
}

// 层 0 带缩放的那一支：整张表按 L0 的复合几何排（RkgDispMpoLayer0Table，与核对同一张表），转换位与可见性照并入。
// L0 为空时与 RkgDispVop2DeskTableWrites 相同。回笔数，0 = 排不出来（*Why 写出不满足的那一项，可为空）。
_Use_decl_annotations_
uint32_t
RkgDispVop2DeskTableWritesL0 (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                              _In_ ULONG64 Pa, _In_opt_ const RKG_DISP_MPO_LAYER0_GEOM *L0,
                              _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max, _Out_opt_ RKG_DISP_WRITE_WHY *Why)
{
  RKG_DISP_WRITE_WHY Dummy;
  uint32_t           N;

  if (Why == NULL) {
    Why = &Dummy;
  }
  N = RkgDispVop2DeskTableBuild(Disp, Port, Buf, Pa, L0, Out, Max, Why, FALSE);
  if (N != 0u) {
    (VOID)RkgDispCalcWinTableYuv(Out, N, (uint32_t)RkgDispVop2DeskWin(Disp, Port), RkgDispWireEncodingNow(Disp, Port),
                                 RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace));
    if (RkgDispPortHidden(Disp, Port)) {
      (VOID)RkgDispCalcWinTableHide(Out, N, (uint32_t)RkgDispVop2DeskWin(Disp, Port));
    }
  }
  return N;
}

// 蓝屏画面把一个 HDMI 口的桌面窗口指到调用方给的地址 Pa（蓝屏缓冲的 IOVA，见 dispout_post.c 的 RkgDispPostBsPinIova）
// 与线性布局 Buf：写一张线性整表（格式、行距、几何与地址，几何取本口的窗口几何记录，与每帧翻页同一个构造
// RkgDispVop2DeskTableBuild，转换位按本口在出的编码），再写本口 CFG_DONE。几何记录正赶上改写（别的处理器停在改写中间）
// 时按窗口记录 1:1，不按改写中拒绝。不读 MST。影子寄存器里若有一笔已写未生效的
// 翻页（格式、行距或几何与生效的不同），这一笔把它们一起改写为蓝屏缓冲的线性值，不会按影子里别的缓冲的行距扫它。
// 不按源可见性清使能位：停机画面要显示；整卡复位关窗标记由调用方按蓝屏一支判定。表排不出来时一笔不写、返回 FALSE。
// 不分配、不拿锁、不写日志，任意 IRQL。
BOOLEAN
RkgDispVop2BsDeskTable (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf, _In_ ULONG64 Pa)
{
  RKG_DISP_WIN_WRITE W[RKG_DISP_MPO_CL_AFBC_WRITES];
  uint32_t           N;

  if (Disp == NULL || Disp->Vop2 == NULL || Buf == NULL || Buf->Layout != RKG_DISP_LAYOUT_LINEAR ||
      Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  N = RkgDispVop2DeskTableBuild(Disp, Port, Buf, Pa, NULL, W, RKG_DISP_MPO_CL_AFBC_WRITES, NULL, TRUE);
  if (N == 0u || N > RKG_DISP_MPO_CL_AFBC_WRITES) {
    return FALSE;
  }
  (VOID)RkgDispCalcWinTableYuv(W, N, (uint32_t)RkgDispVop2DeskWin(Disp, Port), RkgDispWireEncodingNow(Disp, Port),
                               RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace));
  KeMemoryBarrier();
  RkgDispVop2WriteTable(Disp, W, N);
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RkgDispPortHw[Port].CfgDone);
  return TRUE;
}

// 每帧路径的整张表：排清单、写清单、发本口 CFG_DONE。TRUE = 全部笔与提交都发了；FALSE = 清单排不出来，
// 一笔都不写（调用方按写点拒绝处理）。只写、不读、不等，可在 DIRQL 调用。
BOOLEAN
RkgDispIssueDeskTable (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf, _In_ ULONG64 Pa)
{
  RKG_DISP_WIN_WRITE W[RKG_DISP_MPO_CL_AFBC_WRITES];
  RKG_DISP_WRITE_WHY Why;
  uint32_t           N;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  N = RkgDispVop2DeskTableWritesWhy(Disp, Port, Buf, Pa, W, RKG_DISP_MPO_CL_AFBC_WRITES, &Why);
  if (N == 0u || N > RKG_DISP_MPO_CL_AFBC_WRITES) {
    RkgDispVop2Reject(Port, Pa, &Why);
    return FALSE;
  }
  RkgDispVop2IssueLayerWrites(Disp, Port, W, (ULONG)N);
  return TRUE;
}

// 每帧的轻量路径，层 0 带缩放的那一支：整张表按 L0 的复合几何排（与核对同一张表）与本帧地址同一笔 CFG_DONE。
// TRUE = 全部笔与提交都发了；FALSE = 清单排不出来，一笔都不写（调用方按写点拒绝处理）。只写、不等，可在 DIRQL 调用。
BOOLEAN
RkgDispIssueDeskTableL0 (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                         _In_ ULONG64 Pa, _In_ const RKG_DISP_MPO_LAYER0_GEOM *L0)
{
  RKG_DISP_WIN_WRITE W[RKG_DISP_MPO_CL_AFBC_WRITES];
  RKG_DISP_WRITE_WHY Why;
  uint32_t           N;

  if (Disp == NULL || Disp->Vop2 == NULL || L0 == NULL) {
    return FALSE;
  }
  N = RkgDispVop2DeskTableWritesL0(Disp, Port, Buf, Pa, L0, W, RKG_DISP_MPO_CL_AFBC_WRITES, &Why);
  if (N == 0u || N > RKG_DISP_MPO_CL_AFBC_WRITES) {
    RkgDispVop2Reject(Port, Pa, &Why);
    return FALSE;
  }
  RkgDispVop2IssueLayerWrites(Disp, Port, W, (ULONG)N);
  return TRUE;
}

// ---- 桌面窗口的慢路径（PASSIVE） ----------------------------------------------------------------------------------
// 一块缓冲写进本口桌面窗口并等 MST 读回确认，两种写法：
//   * How 为 RKG_DISP_DESK_SW_ADDR：只写扫描地址（按 Buf->Layout 的地址清单，窗口其余寄存器不动）。用于窗口不归本驱动
//     描述的情形（写回固件帧缓冲、交回固件、第一个口沿用固件窗口）。超时把写之前的地址按同一布局写回并确认：
//     窗口寄存器没有换过，旧地址配旧窗口。
//   * 其余（RKG_DISP_DESK_SW_LINEAR / AFBC）：写整张窗口表（RkgDispVop2DeskTableWritesWhy：几何取本口的窗口几何记录，
//     布局、格式、行距与宽高取 Buf，连同转换位与可见性），表与地址同一笔 CFG_DONE。超时把窗口关掉（RkgDispDeskClose），
//     不回写旧地址：新表的格式、行距与几何已进影子寄存器，只回写地址会让窗口按新表读旧缓冲（AFBC 表读线性缓冲、或新几何
//     比旧缓冲长时越界读）。关窗口之后 VOP2 只出背景色，下一笔翻页写整张表把窗口重新打开。
// 两种写法都经 RkgDispVop2Settle：写组与本口 CFG_DONE 在中断同步里发出，与翻页串行。
// 返回 STATUS_SUCCESS = 读回确认；STATUS_INVALID_PARAMETER = 清单排不出来，一笔没写（写一行原因）；STATUS_UNSUCCESSFUL =
// 超时，*Undone 回补救是否成立（只写地址：旧地址已写回并确认；整张表：关窗口那一笔已生效）。InjectTimeout 为 TRUE 时
// 写入并读回成功之后仍按超时处理（上板开关 FlipRejectOnce 的值 3），补救是真实动作。Undone 可为 NULL。
NTSTATUS
RkgDispSwitchDesk (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf,
                   _In_ ULONG How, _In_ BOOLEAN InjectTimeout, _Out_opt_ BOOLEAN *Undone)
{
  RKG_DISP_WIN_WRITE   W[RKG_DISP_MPO_CL_AFBC_WRITES];
  RKG_DISP_WRITE_WHY   Why;
  RKG_DISP_VOP2_SETTLE S;
  RKG_DISP_VOP2_SETTLE Rb;
  PCSTR                CloseWhy = NULL;
  ULONG64              OldPa;
  BOOLEAN              Table = (BOOLEAN)(How != RKG_DISP_DESK_SW_ADDR);
  BOOLEAN              Ok;
  uint32_t             N;

  if (Undone != NULL) {
    *Undone = FALSE;
  }
  if (Disp == NULL || Disp->Vop2 == NULL || Buf == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return STATUS_INVALID_PARAMETER;
  }
  N = Table ? RkgDispVop2DeskTableWritesWhy(Disp, Port, Buf, Pa, W, RKG_DISP_MPO_CL_AFBC_WRITES, &Why)
            : RkgDispVop2AddrWrites(Disp, Port, Buf->Layout, Pa, W, &Why);
  if (N == 0u || N > RKG_DISP_MPO_CL_AFBC_WRITES) {
    RkgDispVop2Reject(Port, Pa, &Why);
    return STATUS_INVALID_PARAMETER;
  }
  OldPa = RkgDispReadBase(Disp, Port);        // 写前读回：日志与只写地址的回写都用它
  Ok = RkgDispVop2Settle(Disp, Port, W, (ULONG)N, RKG_DISP_SETTLE_MST, Pa, NULL, NULL, &S);
  GpuLog((Ok && !InjectTimeout) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " switch port %lu 0x%08x -> 0x%08x %s: %s %lu write(s), "
         "polls %lu %lu ms, readback 0x%08x cfg_done 0x%08x", Port, (ULONG)OldPa, (ULONG)Pa,
         Ok ? (InjectTimeout ? "TIMEOUT (injected by FlipRejectOnce 3)" : "confirmed") : "TIMEOUT",
         Table ? ((Buf->Layout == RKG_DISP_LAYOUT_AFBC) ? "whole afbc table" : "whole linear table")
               : ((Buf->Layout == RKG_DISP_LAYOUT_AFBC) ? "address only (afbc)" : "address only"),
         (ULONG)N, S.Polls, S.ElapsedMs, S.Last, S.CfgDone);
  if (Ok && !InjectTimeout) {
    return STATUS_SUCCESS;
  }
  if (Table) {
    BOOLEAN Shut = RkgDispDeskClose(Disp, Port, TRUE, NULL, NULL, &CloseWhy);

    if (Undone != NULL) {
      *Undone = Shut;
    }
    GpuLog(Shut ? 'W' : 'E', RKG_DISP_LOG_VOP2 " port %lu desktop window %s after the table timeout%s%s", Port,
           Shut ? "closed" : "NOT closed", (CloseWhy != NULL) ? ": " : "", (CloseWhy != NULL) ? CloseWhy : "");
    return STATUS_UNSUCCESSFUL;
  }
  // 旧值本身不合格（0、≥ 4 GiB、非页对齐）时不回写：把 VOP2 写到坏地址比停在当前地址更糟。
  N = RkgDispVop2AddrWrites(Disp, Port, Buf->Layout, OldPa, W, &Why);
  if (N == 0u) {
    GpuLog('E', RKG_DISP_LOG_VOP2 " port %lu rollback skipped: old value 0x%016llx is not a usable scan address",
           Port, (ULONGLONG)OldPa);
    return STATUS_UNSUCCESSFUL;
  }
  Ok = RkgDispVop2Settle(Disp, Port, W, (ULONG)N, RKG_DISP_SETTLE_MST, OldPa, NULL, NULL, &Rb);
  if (Undone != NULL) {
    *Undone = Ok;
  }
  GpuLog(Ok ? 'W' : 'E', RKG_DISP_LOG_VOP2 " port %lu rollback -> 0x%08x %s: polls %lu %lu ms, readback 0x%08x "
         "cfg_done 0x%08x", Port, (ULONG)OldPa, Ok ? "confirmed" : "TIMEOUT", Rb.Polls, Rb.ElapsedMs, Rb.Last,
         Rb.CfgDone);
  return STATUS_UNSUCCESSFUL;
}

// 只写地址（线性）的慢路径入口：写回固件帧缓冲、交回固件与恢复时用。RollbackOk 同 RkgDispSwitchDesk 的 *Undone。
NTSTATUS
RkgDispSwitchScanBase (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _Out_ BOOLEAN *RollbackOk)
{
  RKG_DISP_DESK_BUF Buf;

  RtlZeroMemory(&Buf, sizeof(Buf));
  Buf.Layout = RKG_DISP_LAYOUT_LINEAR;
  return RkgDispSwitchDesk(Disp, Port, Pa, &Buf, RKG_DISP_DESK_SW_ADDR, FALSE, RollbackOk);
}

// ---- 视频端口辅助 ---------------------------------------------------------------------------------------------------
// 出处 display/vop2.c（VP 块内的时序寄存器偏移、CFG_DONE 轮询与进待机）。
// 时序的取值不写死 1080p60：四个时序寄存器与 PRE_SCAN_HTIMING 由 dispout_calc.c 的
// RkgDispCalcVpTiming 按模式算出一张写表（偏移 + 整字），本文件只负责等提交与进待机。
// 本文件不做的：视频端口自带彩条（COLOR_BAR_CTRL、BCSH）、VP2 同功能寄存器的对照诊断、
// 固定的 1080p60 常量（改由模式算）、静态状态与缓冲分配（铺设与撤回在本文件的点亮与撤回序列）。

// 视频端口时序寄存器在 VP 块内的偏移只在 dispout_regs.h 一处（五个：PRE_SCAN_HTIMING 0x30、HTOTAL 0x48、
// HACT 0x4C、VTOTAL 0x50、VACT 0x54；display/vop2.c:388-407）。后处理 0x34～0x40、LINE_FLAG 与 BG_MIX_CTRL
// 的偏移也在那里，点亮序列与按模式算后处理写表的纯函数共用。时序值本身来自 RkgDispCalcVpTiming 的写表
// （dispout_calc.c），本文件只负责等提交与进待机。
// DSP_BG（0x2C）与 DSP_CLK_CTRL（0x0C）在 dispout_regs.h：线路格式切换要按 YUV 写背景色与 4:2:0 的分频，
// 纯函数一侧也用它。


// 轮询本口的提交位直到它自清（RkgDispVop2Wait 的 CFG 判据，100 ms 预算、5 ms 一步）。只在本口还在跑时才有意义——
// 待机之后本口不再取影子寄存器，这一位不会自清（见 RkgDispVpStandby）。写组由别处发出、只要等的调用方用它
// （颜色与 3D 表、点亮序列）；自己发写组的用 RkgDispVop2Settle。Polls、ElapsedMs 可为 NULL。
BOOLEAN
RkgDispVpPollCfgDone (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ ULONG *Polls,
                      _Out_opt_ ULONG *ElapsedMs)
{
  ULONG   Last = 0;
  ULONG   P = 0;
  ULONG   Ms = 0;
  BOOLEAN Ok = FALSE;

  if (Disp != NULL && Disp->Vop2 != NULL && Port < RKG_DISP_PORT_COUNT) {
    Ok = RkgDispVop2Wait(Disp, Port, RKG_DISP_VOP2_WAIT_CFG, 0u, &Last, &P, &Ms);
  }
  if (Polls != NULL) {
    *Polls = P;
  }
  if (ElapsedMs != NULL) {
    *ElapsedMs = Ms;
  }
  return Ok;
}
// ---- 点亮与撤回序列 ------------------------------------------------------------------------------------------------
// 顺序照 EDK2 的 Vop2Init / Vop2Disable 与 Linux 的 vop2_crtc_atomic_enable / atomic_disable：
//   点亮：CRU 像素时钟源 → 接口位 → VP 时序、后处理与 VP 级四项（DSP_CTRL 整字、DSP_BG、DSP_CLK_CTRL、OVL_CTRL 的
//         本 VP 位）→ 本口 CFG_DONE，等提交位自清。
//   撤回：窗口转换位写回 → 进待机 → 接口位恢复 → CRU 恢复。按步做，可重复调。
// 端口差异（pre_scan_max_dly、VO1_GRF 极性字段、接口位、CRU 的 dclk 源）按 RkgDispCalcVpPortParam 取，两个口走同一条
// 序列：第一个口的 dclk 源由固件指向 PHY0，CRU 一步为空；接口位按参考的取值写（与固件留下的值相同）。共享寄存器
// （CRU、两个 GRF 页、DSP_IF_EN/CTRL、OVL_CTRL）只动本口的字段；OVL_PORT_SEL 只读
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1707-1787 的 rk3588_set_intf_mux]。
// 第一个口开机时由固件点亮，本层没有记录（Stage 为 0）：换模式先经 RkgDispVpStandby 进待机，再由 RkgDispVpLightUp
// 点亮；按快照写回固件时序之后由 RkgDispVpForget 清掉本层记录（写回已把接口位与 VP 寄存器带回固件的值）。
// VP 级四项不记进入前值、撤回不写回：参考在每次启用时按状态从 0 拼 DSP_CTRL 与背景色，停用只写 standby
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1033-1044、1643-1680、1846-1856、1945-1947]。
//
// 状态在 Disp->Desk.VpEntry[口]（RKG_DISP_VP_ENTRY 与 RKG_DISP_VP_ST_* 在 dispout.h；按它判"在出时序"的 RkgDispVpLit 是
// dispout.h 里的内联）。

// VP 级四项（DSP_CTRL 整字，OVL_CTRL 本 VP 位、DSP_BG、DSP_CLK_CTRL 的 core 分频）按编码、位深、Standby 与隔行排进
// 写表 Out，回排了几笔（RKG_DISP_VP_LEVEL_WRITES；Max 不够时返回 0、一笔不排）。DSP_CTRL 只有本层的位按状态算
// （RkgDispCalcVpDspCtrl），OWN 以外的位（开表、表更新）属颜色模块，取访问层的读改写底值（软件缓存，含颜色模块刚写、
// 还没随 CFG_DONE 生效的笔），不取硬件读回的生效旧值。Interlaced 是本口当前模式的隔行位：点亮时取模式的，补写时取
// 软件缓存里 DSP_CTRL 的隔行位。写表与本口 CFG_DONE 由调用方经 RkgDispVop2Settle 一笔发出。
#define RKG_DISP_VP_LEVEL_WRITES (1u + RKG_DISP_YUV_VP_WRITES)
static ULONG
RkgDispVpLevelWrites (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Encoding, _In_ uint32_t Bits,
                      _In_ uint32_t Standby, _In_ uint32_t Interlaced, _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out,
                      _In_ ULONG Max)
{
  ULONG Vp = RkgDispPortHw[Port].Vp;

  if (Max < RKG_DISP_VP_LEVEL_WRITES ||
      RkgDispCalcYuvVpWrites(Vp, Encoding, &Out[1], RKG_DISP_YUV_VP_WRITES) != RKG_DISP_YUV_VP_WRITES) {
    return 0;
  }
  Out[0].Off = RKG_DISP_VOP2_VP_DSP_CTRL(Vp);
  Out[0].Mask = RKG_DISP_LAYER_ANY;
  Out[0].Val = RkgDispCalcVpDspCtrl(Encoding, Bits, Standby,
                                    RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)), Interlaced);
  return RKG_DISP_VP_LEVEL_WRITES;
}

// 一笔写表项按掩码合到软件缓存上之后的值（与 RkgDispVop2WriteMasked 同一条规则）。
static uint32_t
RkgDispVpWriteResult (_In_ PRKG_DISP Disp, _In_ const RKG_DISP_WIN_WRITE *W)
{
  return (W->Mask == RKG_DISP_LAYER_ANY) ? W->Val
                                         : RkgDispCalcVop2Masked(RkgDispVop2ReadCached(Disp, W->Off), W->Mask, W->Val);
}

// 让本口的视频端口进待机：DSP_CTRL 以软件缓存里最后写入的整字为底置 standby → 写本口的 CFG_DONE → 读回一次记日志，**不轮询
// 提交位**。理由（开发板实测）：standby 生效后本口不再取影子寄存器，提交位停在置位状态不会自清，轮询只会白等
// 到超时；EDK2 的 Vop2Disable 同样只提交、不等。Linux 停用同样只写 standby [参考: ext-src/linux-mainline-vop2/
// rockchip_drm_vop2.c:1033-1044]。
// WaitHold = TRUE 时另清并等 DSP_HOLD_VALID（INT_RAW bit6）：那是"standby 在当前帧结束时生效"的回执，
// 关了图层、要释放扫描缓冲或要改像素时钟之前用它（Linux 停用 CRTC 同样等 dsp_hold [参考: ext-src/linux-mainline-vop2/
// rockchip_drm_vop2.c:1033-1050]）。
// 两个口都可调。第一个口的垂直同步中断不在这里关：它的翻页与 VSYNC 由中断模块按显示器电源单独屏蔽，换模式的待机
// 只持续到同一序列的点亮。PASSIVE，TRUE = standby 已确认（只有 WaitHold 时才可能）。
BOOLEAN
RkgDispVpStandby (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN WaitHold)
{
  ULONG         Vp;
  ULONG         Ctrl;
  ULONG         Cur;
  ULONG         New;
  ULONG                Rb;
  RKG_DISP_WIN_WRITE   StandbyW;
  RKG_DISP_VOP2_SETTLE S;
  BOOLEAN              Held = FALSE;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  Vp = RkgDispPortHw[Port].Vp;
  // 待机后本口不再产生 FS_FIELD，先把它的中断源关掉（源 1 的翻页与目标 1 的 VSYNC 都停了）。
  // 退出待机重新点亮时由 RkgDispVpLightUp 再打开；关之前不清 pending，下次打开时它会先清。
  if (Port == RKG_DISP_PORT1) {
    RkgDispIrqPort1(Disp, FALSE);
  } else if (Port == RKG_DISP_PORT0) {
    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 1);
    (VOID)InterlockedAnd((volatile LONG *)&Disp->Irq.IsrPending, (LONG)~(ULONG)RKG_DISP_PEND_TARGET0);
  }
  if (WaitHold) {
    // 先清本口的"待机已生效"原始状态，免得读到上一轮的置位
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_VP_INT_CLR(Vp),
                        RKG_DISP_VOP2_INT_CLEAR(RKG_DISP_VOP2_INT_DSP_HOLD_VALID));
  }
  // 底值取软件缓存（RkgDispVop2ReadCached），不以读回的生效值为底：同一提交周期里还没生效的写不会被盖掉。
  // 已在待机要两边都成立：读回（生效值）与缓存（最后写入值）都带 standby 位。
  Ctrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  Cur = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  if ((Ctrl & RKG_DISP_VOP2_VP_STANDBY) != 0 && (Cur & RKG_DISP_VOP2_VP_STANDBY) != 0) {
    // 已在待机（读回是生效值）：不再写、不等回执。待机生效之后不再出帧结束，等 DSP_HOLD_VALID 只会等满超时。
    GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu standby: already in standby (dsp_ctrl 0x%08x), nothing written", Port, Ctrl);
    return WaitHold;
  }
  New = Cur | RKG_DISP_VOP2_VP_STANDBY;
  // 待机位与本口 CFG_DONE 经中断同步一起发出（与翻页串行），不等提交位：进了待机的口不再取影子寄存器。
  StandbyW.Off = RKG_DISP_VOP2_VP_DSP_CTRL(Vp);
  StandbyW.Mask = RKG_DISP_LAYER_ANY;
  StandbyW.Val = New;
  (VOID)RkgDispVop2Settle(Disp, Port, &StandbyW, 1u, RKG_DISP_SETTLE_NOWAIT, 0u, NULL, NULL, &S);
  Rb = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
  GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu standby committed: dsp_ctrl 0x%08x (readback 0x%08x) -> 0x%08x, cfg_done "
         "0x%08x (no commit wait: a port in standby stops taking the shadow, its bit stays set)",
         Port, Cur, Ctrl, New, Rb);
  if (WaitHold) {
    ULONG RawBefore = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp));
    ULONG Raw = 0;
    ULONG Poll = 0;
    ULONG Ms = 0;

    Held = RkgDispVop2Wait(Disp, Port, RKG_DISP_VOP2_WAIT_HOLD, 0u, &Raw, &Poll, &Ms);
    GpuLog(Held ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port %lu standby %s: int_raw 0x%08x after the clear -> 0x%08x "
           "(dsp_hold_valid), polls %lu %lu ms, dsp_ctrl now 0x%08x", Port, Held ? "confirmed" : "NOT confirmed",
           RawBefore, Raw, Poll, Ms, RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)));
  }
  return Held;
}

// CRU 与两个 GRF 页都按单页映射、用完即解：它们不属于 VOP2 主窗，常驻映射只在真正常用时才有意义。
static PUCHAR
RkgDispVpMapPage (_In_ uint64_t Pa)
{
  PHYSICAL_ADDRESS Addr;

  if (Pa == 0) {
    return NULL;
  }
  Addr.QuadPart = (LONGLONG)Pa;
  return (PUCHAR)MmMapIoSpaceEx(Addr, RKG_DISP_GRF_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
}

static VOID
RkgDispVpUnmapPage (_In_opt_ PUCHAR Page)
{
  if (Page != NULL) {
    MmUnmapIoSpace((PVOID)Page, RKG_DISP_GRF_WIN_LEN);
  }
}

// GRF 与 CRU 是 hiword 写：(mask << 16) | (val & mask)。高半字的写使能保证只改 mask 里的位，其余位硬件不动。
// 偏移先核一遍：页只有一页长，算错一位就踩到相邻寄存器。
static VOID
RkgDispVpHiWordWrite (_In_opt_ PUCHAR Page, _In_ uint32_t Off, _In_ uint32_t Mask, _In_ uint32_t Val)
{
  if (Page == NULL || Off >= RKG_DISP_GRF_WIN_LEN || (Off & 3u) != 0) {
    return;
  }
  WRITE_REGISTER_ULONG((PULONG)(Page + Off), (ULONG)((Mask << 16) | (Val & Mask)));
}

// 本 VP 的 port mux：OVL_PORT_SEL 里每个 VP 占 4 位，只读。越界值不返回 0 在这里判，交给 RkgDispCalcBgOvlDly
// 收到 0（Linux 在这种情况下会下溢）。
static uint32_t
RkgDispVpReadPortMux (_In_ PRKG_DISP Disp, _In_ ULONG Vp)
{
  uint32_t Sel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);   // 最后写入的值：生效之前读回旧值

  return (Sel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(Vp)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
}

// 点亮本口的视频端口。PASSIVE，调用者持 Disp->Lock。调用前 PHY 与 HDMI 控制器要已按同一个模式配好：CRU 一切到
// PHY 的像素时钟，端口就开始按 PHY 的时钟出图。Encoding 与 Bits 是这一次的线路编码与位深：VP 级四项按它们整字写，
// 与时序同一笔 CFG_DONE 提交，DSP_CTRL 在这条序列里只写一次。失败自动按相反顺序撤回，*Why 给静态原因串。
// 写组的容量：接口位 2 笔、CLK_CTRL 1 笔、时序（按最大 7 笔）、VP 级四项、后处理（逐行 4 笔、隔行 5 笔）、BG_MIX 与
// LINE_FLAG 各 1 笔。后处理与 BG_MIX 的笔数取 RKG_DISP_VP_POST_WRITES（5），再加 LINE_FLAG 与隔行的第二场共 2 笔。
#define RKG_DISP_VP_LIGHT_WRITES \
  (3u + RKG_DISP_VP_TIMING_WRITES + RKG_DISP_VP_LEVEL_WRITES + RKG_DISP_VP_POST_WRITES + 2u)
BOOLEAN
RkgDispVpLightUp (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_EDID_MODE *Mode,
                  _In_ uint32_t Encoding, _In_ uint32_t Bits, _Out_ PCSTR *Why)
{
  RKG_DISP_BASE_WRITE    W[RKG_DISP_VP_TIMING_WRITES];
  RKG_DISP_WIN_WRITE     G[RKG_DISP_VP_LIGHT_WRITES];   // 接口位与 VP 一层的写组，与本口 CFG_DONE 一笔发出
  RKG_DISP_VOP2_SETTLE   S;
  RKG_DISP_VP_PORT_PARAM Prm;
  RKG_DISP_VP_ENTRY     *E;
  PUCHAR                 Cru;
  PUCHAR                 VopGrf;
  PUCHAR                 Vo1Grf;
  ULONG                  Vp;
  ULONG                  I;
  ULONG                  Count;
  ULONG                  Old;
  ULONG                  Mix, BgMixOld, LineFlagOld, LineFlagNew;
  ULONG                  Ctrl;
  ULONG                  IfCtrl;
  ULONG                  IfEn;
  ULONG                  N = 0;
  ULONG                  PreScan = 0;
  uint32_t               PostHact = 0;
  uint32_t               PostVact = 0;
  uint32_t               PostVactF1 = 0;
  uint32_t               BgOvlDly;
  uint32_t               BgDly = 0;
  uint32_t               Pol = 0;
  BOOLEAN                Ok;

  *Why = NULL;
  if (Disp == NULL || Disp->Vop2 == NULL) {
    *Why = "vop2 window not mapped";
    return FALSE;
  }
  if (RkgDispCalcVpPortParam(Port, &Prm) == 0u) {
    *Why = "not a display port";
    return FALSE;
  }
  if (Mode == NULL) {
    *Why = "no mode";
    return FALSE;
  }
  E = &Disp->Desk.VpEntry[Port];
  if (E->Stage != 0) {
    // 没撤回就再点亮会覆盖进入前值，之后撤回恢复不回去；先撤回再点亮。
    *Why = "the port is already lit or not fully restored";
    return FALSE;
  }
  Vp = RkgDispPortHw[Port].Vp;

  // 时序先算：模式不可用时一笔寄存器都不写。半组时序比什么都不写更糟——端口会出一屏乱画面。
  // port mux 从共享的 OVL_PORT_SEL 现读，bg_dly 与 pre_scan 由它算，所以这里现读一次。
  BgOvlDly = RkgDispCalcBgOvlDly(RkgDispVpReadPortMux(Disp, Vp), RKG_DISP_VOP2_NR_MIXERS);
  Count = RkgDispCalcVpTiming(Port, Mode, BgOvlDly, W, RKG_DISP_VP_TIMING_WRITES, &BgDly, &Pol);
  if (Count == 0 || Count > RKG_DISP_VP_TIMING_WRITES) {
    *Why = "mode cannot be programmed as vp timing";
    GpuLog('W', RKG_DISP_LOG_VOP2 " port %lu light up rejected: %ux%u timing cannot be programmed",
           Port, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay);
    return FALSE;
  }

  Cru = (Prm.CruMask != 0u) ? RkgDispVpMapPage(RKG_DISP_CRU_PHYS) : NULL;
  VopGrf = RkgDispVpMapPage(RKG_DISP_VOP_GRF_PHYS);
  Vo1Grf = RkgDispVpMapPage(RkgDispPortHw[Port].GrfPa);
  if ((Prm.CruMask != 0u && Cru == NULL) || VopGrf == NULL || Vo1Grf == NULL) {
    *Why = "MmMapIoSpaceEx failed (cru / vop_grf / vo1_grf)";
    goto Fail;
  }

  // 接口位与 CRU 的进入前值：撤回只把本口字段写回它们。共用寄存器读活值（不存常量）；VOP2 的两项取访问层的读改写
  // 底值（RkgDispVop2ReadCached）。
  E->ClkSel112 = (Cru != NULL) ? READ_REGISTER_ULONG((PULONG)(Cru + Prm.CruOff)) : 0u;
  E->VopCon2   = READ_REGISTER_ULONG((PULONG)(VopGrf + RKG_DISP_VOP_GRF_VOP_CON2_OFF));
  E->Vo1Con0   = READ_REGISTER_ULONG((PULONG)(Vo1Grf + RKG_DISP_VO_GRF_CON0_OFF));
  E->DspIfEn   = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_DSP_IF_EN);
  E->DspIfCtrl = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_DSP_IF_CTRL);
  GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu light up %ux%u %s %lu bit: entry clksel 0x%08x vop_con2 0x%08x "
         "vo1_con0 0x%08x dsp_if_en 0x%08x dsp_if_ctrl 0x%08x dsp_ctrl 0x%08x; port mux %lu -> bg_ovl_dly %lu, "
         "bg_dly %lu (pre_scan_max_dly %lu), polarity 0x%03x", Port, (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
         RkgDispCalcYuvName(Encoding), (ULONG)Bits, E->ClkSel112, E->VopCon2, E->Vo1Con0, E->DspIfEn, E->DspIfCtrl,
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)), (ULONG)RkgDispVpReadPortMux(Disp, Vp),
         (ULONG)BgOvlDly, (ULONG)BgDly, (ULONG)Prm.PreScanMaxDly, (ULONG)Pol);

  // 1. CRU：本口的 dclk 切到 PHY 的像素时钟源。已经是目标值就不写，免得白写一笔共享寄存器。
  if (Cru != NULL) {
    Old = E->ClkSel112;
    if ((Old & Prm.CruMask) != Prm.CruVal) {
      RkgDispVpHiWordWrite(Cru, Prm.CruOff, Prm.CruMask, Prm.CruVal);
      GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu cru 0x%03x 0x%08x -> [%lu] = %lu (phy pixel clock)", Port,
             (ULONG)Prm.CruOff, Old, (ULONG)Prm.CruShift, (ULONG)(Prm.CruVal >> Prm.CruShift));
    } else {
      GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu cru 0x%03x 0x%08x: dclk source already the phy, skip", Port,
             (ULONG)Prm.CruOff, Old);
    }
    E->Stage |= RKG_DISP_VP_ST_CRU;
  }

  // 2. 接口位：只动本口的字段。两个 GRF 字段（hiword 写，立即生效）在这里写；DSP_IF_EN/CTRL 是 VOP2 的影子寄存器，
  //    排进下面的写组。它们的读改写以进入前值为底——点亮期间没有别人改这两个寄存器，用进入前值当底可以保证其它口的
  //    字段与点亮前逐位相同。极性字段带写掩码，只动本口的两位。
  RkgDispVpHiWordWrite(VopGrf, RKG_DISP_VOP_GRF_VOP_CON2_OFF, Prm.VopCon2En, Prm.VopCon2En);
  RkgDispVpHiWordWrite(Vo1Grf, RKG_DISP_VO_GRF_CON0_OFF, Prm.PolMask, Pol);
  IfCtrl = (E->DspIfCtrl & ~Prm.IfCtrlMask) | Prm.IfCtrlVal;
  IfEn = (E->DspIfEn & ~Prm.IfEnMask) | Prm.IfEnVal;
  G[N].Off = RKG_DISP_VOP2_DSP_IF_CTRL;
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N++].Val = IfCtrl;
  G[N].Off = RKG_DISP_VOP2_DSP_IF_EN;
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N++].Val = IfEn;
  GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu interface: vop_con2 0x%02x = 1, vo1_con0 mask 0x%03x = 0x%03x "
         "(polarity), dsp_if_ctrl -> 0x%08x, dsp_if_en -> 0x%08x (this port's fields only; the two vop2 registers go "
         "with the vp write group)", Port, (ULONG)Prm.VopCon2En, (ULONG)Prm.PolMask, (ULONG)Pol, IfCtrl, IfEn);
  E->Stage |= RKG_DISP_VP_ST_IF;

  // 3. VP：分频、DSP_CTRL 整字、五个时序寄存器、背景、后处理、bg_dly、LINE_FLAG 与 OVL_CTRL 的本 VP 位。全部是影子
  //    寄存器，排成一张写表，连同接口位与本口 CFG_DONE 经中断同步一笔发出（RkgDispVop2Settle）：DIRQL 的翻页与 ISR 不会
  //    在写到一半时发 CFG_DONE，把半组时序提前锁存。组内顺序不影响结果。DSP_CTRL 只写这一笔：编码、位深与抖动位按
  //    状态整字算，standby 清 0，上一会话留下的 R2Y、两位交换与 OUT_MODE 一并被盖掉。
  G[N].Off = RKG_DISP_VOP2_VP_CLK_CTRL(Vp);
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N++].Val = (Encoding == RKG_DISP_WIRE_YUV420) ? RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420 : RKG_DISP_VOP2_VP_CLK_CTRL_DIV;
  for (I = 0; I < Count; I++) {
    G[N].Off = W[I].Off;
    G[N].Mask = RKG_DISP_LAYER_ANY;
    G[N++].Val = W[I].Val;
    if (W[I].Off == RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Vp)) {
      PreScan = W[I].Val;
    }
  }
  // VP 级四项：DSP_CTRL 整字；背景按编码整字写（RGB 黑 0，YCbCr 黑 0x20010200），OVL_CTRL 只动本 VP 位，CLK_CTRL 的
  // core 分频与上面整字写的值相同。桌面由图层整屏覆盖，没覆盖到的地方露黑。
  if (RkgDispVpLevelWrites(Disp, Port, Encoding, Bits, 0u, Mode->Interlaced, &G[N],
                           RKG_DISP_VP_LIGHT_WRITES - N) == 0u) {
    *Why = "vp level writes do not fit the write group";
    goto Fail;
  }
  Ctrl = G[N].Val;
  N += RKG_DISP_VP_LEVEL_WRITES;
  // 后处理区与 LINE_FLAG 按模式算：与时序表里的 HACT_ST_END / VACT_ST_END 同一个纯函数，
  // 1080p60 是 0x00C00840 / 0x00290461 / LINE_FLAG NUM0 1121。隔行时后处理另写第一场的 VACT（+0x38）之后的第二场
  // （+0x44，1080i60 是 0x02470463），LINE_FLAG 取第二场的有效结束行（1123）。后处理 1:1：行场有效区与时序寄存器
  // 同值，缩放因子固定 1:1、无缩放模式。
  (VOID)RkgDispCalcPostRegion(Mode, &PostHact, &PostVact, &PostVactF1);
  G[N].Off = RKG_DISP_VOP2_VP_POST_HACT(Vp);
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N++].Val = PostHact;
  G[N].Off = RKG_DISP_VOP2_VP_POST_VACT(Vp);
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N++].Val = PostVact;
  if (Mode->Interlaced != 0u) {
    G[N].Off = RKG_DISP_VOP2_VP_POST_VACT_F1(Vp);
    G[N].Mask = RKG_DISP_LAYER_ANY;
    G[N++].Val = PostVactF1;
  }
  G[N].Off = RKG_DISP_VOP2_VP_POST_SCL_FAC(Vp);
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N++].Val = RKG_DISP_VOP2_VP_POST_SCL_FAC_1TO1;
  G[N].Off = RKG_DISP_VOP2_VP_POST_SCL_CTRL(Vp);
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N++].Val = 0u;
  // bg_dly 在 BG_MIX_CTRL 的 [31:24]，同寄存器的其它位属别的功能，按掩码读改写（底值取软件缓存）。
  G[N].Off = RKG_DISP_VOP2_VP_BG_MIX(Vp);
  G[N].Mask = 0xFF000000u;
  G[N].Val = (BgDly & 0xFFu) << 24;
  BgMixOld = RkgDispVop2ReadCached(Disp, G[N].Off);
  Mix = RkgDispVpWriteResult(Disp, &G[N]);
  N++;
  // LINE_FLAG 的比较值 = 场有效结束行（时序字低 16 位），高位保留。底值取软件缓存：它是影子寄存器，写后读回仍是旧值。
  // 本口有周期帧通知时同一笔再带上 NUM1（行标志 1 的比较行）：换模式之后比较行要按这一组新时序与帧开始行重算，
  // 不能留着旧时序算出来的值。
  G[N].Off = RKG_DISP_VOP2_VP_LINE_FLAG(Vp);
  G[N].Mask = RKG_DISP_VOP2_VP_LINE_FLAG_NUM0;
  G[N].Val = RkgDispCalcLineFlag(PostVact, PostVactF1);
  {
    uint32_t PfnLine = 0u;
    uint32_t Vnom = 0u;

    for (I = 0; I < Count; I++) {
      if (W[I].Off == RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp)) {
        Vnom = W[I].Val >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT;
      }
    }
    if (RkgDispPfnLineForTarget(Disp, Port, (uint32_t)Mode->ClockKhz, (uint32_t)Mode->HTotal, Vnom, &PfnLine) !=
        FALSE) {
      G[N].Mask |= RKG_PFN_LINE_FLAG_NUM1;
      G[N].Val |= (PfnLine << RKG_PFN_LINE_FLAG_SHIFT) & RKG_PFN_LINE_FLAG_NUM1;
    }
  }
  LineFlagOld = RkgDispVop2ReadCached(Disp, G[N].Off);
  LineFlagNew = RkgDispVpWriteResult(Disp, &G[N]);
  N++;
  E->Stage |= RKG_DISP_VP_ST_VP;
  GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu vp timing write group (%lu timing regs, %lu writes with the interface): "
         "dsp_ctrl 0x%08x (one write), bg_mix_ctrl 0x%08x -> 0x%08x, line_flag 0x%08x -> 0x%08x, post 1:1 0x%08x / "
         "0x%08x, field 2 0x%08x", Port, Count, N, Ctrl, BgMixOld, Mix, LineFlagOld, LineFlagNew, PostHact, PostVact,
         PostVactF1);

  // 4. 写组与本口 CFG_DONE 经中断同步一笔发出，等本口提交位自清：端口在跑，位自清就是"配置已生效"的证据。
  //    写组会改写本口的时序，可变刷新率的引擎从现在起到调用方记下新的名义时序之间不写 VTOTAL_VS_END：组进影子
  //    寄存器到生效之间引擎若按旧时序写一笔，新时序会带着旧的 dsp_vtotal 生效。
  RkgDispVrrStale(Disp, Port);
  (VOID)RkgDispVop2Settle(Disp, Port, G, N, 0u, 0u, NULL, NULL, &S);
  Ok = (BOOLEAN)(S.Ok && S.Bad == 0u);
  GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port %lu cfg_done %s (polls %lu %lu ms%s): standby cleared, vp timing on",
         Port, Ok ? "confirmed" : "TIMEOUT", S.Polls, S.ElapsedMs, (S.Bad != 0u) ? ", write group NOT issued" : "");
  // 影子寄存器的读回放在提交确认之后：确认之前读到的是当前生效的旧值，比对会误报。
  GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port %lu readback bg_mix_ctrl = 0x%08x (wrote 0x%08x), "
         "pre_scan_htiming = 0x%08x (wrote 0x%08x), dsp_ctrl = 0x%08x (wrote 0x%08x)%s", Port,
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_BG_MIX(Vp)), Mix,
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Vp)), PreScan,
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)), Ctrl,
         Ok ? "" : " (cfg_done not confirmed: the value is still the old one)");
  if (!Ok) {
    *Why = "cfg_done poll timeout after the vp timing";
    goto Fail;
  }

  // VP1 已确认在跑，开它的 FS_FIELD——目标 1 的翻页靠这次中断确认 PendingPa，DPC 靠它给目标 1 报 CRTC_VSYNC。
  // 第一个口的中断源在待机时没有关（见 RkgDispVpStandby），这里不动。
  if (Port == RKG_DISP_PORT1) {
    RkgDispIrqPort1(Disp, TRUE);
  } else if (Port == RKG_DISP_PORT0) {
    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 0);
  }
  // 本口有周期帧通知时开行标志 1：比较行已经在上面的写组里按这一组新时序写好，这里只置镜像的位并按镜像写 INT_EN
  // （放在帧开始（场）的开关之后：口已开着，Apply 只改行标志 1 那一位）。没有通知时一笔不碰。
  RkgDispPfnArm(Disp, Port);

  RkgDispVpUnmapPage(Vo1Grf);
  RkgDispVpUnmapPage(VopGrf);
  RkgDispVpUnmapPage(Cru);
  return TRUE;

Fail:
  RkgDispVpUnmapPage(Vo1Grf);
  RkgDispVpUnmapPage(VopGrf);
  RkgDispVpUnmapPage(Cru);
  RkgDispVpRestore(Disp, Port, FALSE);        // 反序撤回：VP → 接口 → CRU
  return FALSE;
}

// ---- 线路格式输出：YCbCr 的 VP 与窗口位 -------------------------------------------------------------
// VP 级的三笔（R2Y / OVL_CTRL / 背景色）写在这里。窗口的转换位（R2Y、CSC）不单独写：桌面、光标与叠加窗口的整张写表
// 都把它并在 CTRL0（Cluster 是 WIN_CTRL0）那一笔里（RkgDispCalcWinTableYuv），编码取本口实际在出的线路编码；窗口每次
// 按整张表重开时转换位一起定下，不记进入前的值。
static BOOLEAN RkgDispVop2WinIsCluster(_In_ ULONG Window);

// 线路编码或位深在口已点亮之后变了（换编码、EDID 补读改了位深）：VP 级四项按新状态补写并提交。DSP_CTRL 按
// RkgDispCalcVpDspCtrl 整字算，standby 位与颜色模块的位取软件缓存（RkgDispVop2ReadCached）；与现值相同的笔不排，四项
// 都没变时连 CFG_DONE 一起不发。要写的笔与本口 CFG_DONE 经中断同步一笔发出（RkgDispVop2Settle），与翻页串行。
// 端口 1 没点亮时、第一个口在 FirstPortModeset = 0（归固件）时一笔不写，返回 TRUE。
// 提交没自清时不回滚，返回 FALSE 由调用方记一行。PASSIVE，调用方持 Disp->Lock。
BOOLEAN
RkgDispVpYuvVpSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Encoding, _In_ uint32_t Bits)
{
  RKG_DISP_WIN_WRITE   L[RKG_DISP_VP_LEVEL_WRITES];
  RKG_DISP_WIN_WRITE   G[RKG_DISP_VP_LEVEL_WRITES];
  RKG_DISP_VOP2_SETTLE S;
  ULONG                Vp;
  ULONG                Old;
  ULONG                New;
  ULONG                I;
  ULONG                N = 0;
  BOOLEAN              Ok = TRUE;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  if (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    return TRUE;                               // 第一个口归固件：不在它上面写 YUV 位
  }
  if (Port == RKG_DISP_PORT1 && !RkgDispVpLit(Disp, RKG_DISP_PORT1)) {
    return TRUE;                               // 没点亮：下一次点亮按记录的线路格式整字写
  }
  Vp = RkgDispPortHw[Port].Vp;
  Old = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  // 隔行位取本口 DSP_CTRL 软件缓存里现有的一位：点亮时由 RkgDispVpLightUp 按模式写过，这里补写编码与位深时保持它。
  if (RkgDispVpLevelWrites(Disp, Port, Encoding, Bits, ((Old & RKG_DISP_VOP2_VP_STANDBY) != 0) ? 1u : 0u,
                           ((Old & RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE) != 0u) ? 1u : 0u, L,
                           RKG_DISP_VP_LEVEL_WRITES) == 0u) {
    return FALSE;
  }
  New = L[0].Val;
  for (I = 0; I < RKG_DISP_VP_LEVEL_WRITES; I++) {
    if (RkgDispVpWriteResult(Disp, &L[I]) != RkgDispVop2ReadCached(Disp, L[I].Off)) {
      G[N++] = L[I];
    }
  }
  RtlZeroMemory(&S, sizeof(S));
  if (N != 0) {
    (VOID)RkgDispVop2Settle(Disp, Port, G, N, 0u, 0u, NULL, NULL, &S);
    Ok = (BOOLEAN)(S.Ok && S.Bad == 0u);
  }
  GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port %lu vp output %s %lu bit: dsp_ctrl 0x%08lx -> 0x%08lx (readback "
         "0x%08lx), ovl_ctrl 0x%08lx, dsp_bg 0x%08lx, dsp_clk_ctrl 0x%08lx; %lu write(s), cfg_done %s (polls %lu %lu ms)",
         Port, RkgDispCalcYuvName(Encoding), (ULONG)Bits, Old, New,
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)),
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_CTRL),
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_BG(Vp)),
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_CLK_CTRL(Vp)), N,
         (N == 0) ? "not needed" : (Ok ? "confirmed" : "TIMEOUT"), S.Polls, S.ElapsedMs);
  return Ok;
}

uint32_t
RkgDispWireEncodingNow (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->Output.Wire.Port[Port].Valid == 0) {
    return RKG_DISP_WIRE_RGB;
  }
  return (uint32_t)Disp->Output.Wire.Port[Port].Encoding;
}

// 撤回本口的视频端口。PASSIVE，调用者持 Disp->Lock。顺序是点亮的逆序，印在日志里便于对照。
// WaitHold = TRUE 时等"待机在当前帧结束时生效"的回执：只在关了图层、要释放扫描缓冲之前需要。
// 可重复调：每一步做完才清对应的 Stage 位；某一步失败（映射不到页）就保留该位，下次还能补做。第 1 步一做完就清
// ST_VP，此后 RkgDispVpLit 返回 FALSE。VP 级四项（DSP_CTRL、DSP_BG、DSP_CLK_CTRL、OVL_CTRL 的本 VP 位）不写回：下一次
// 点亮按当时的线路格式整字写。
VOID
RkgDispVpRestore (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN WaitHold)
{
  RKG_DISP_VP_PORT_PARAM Prm;
  RKG_DISP_VP_ENTRY     *E;
  PUCHAR                 Cru;
  PUCHAR                 VopGrf;
  PUCHAR                 Vo1Grf;
  ULONG                  Rb;
  BOOLEAN                Held;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->Desk.VpEntry[Port].Stage == 0 ||
      RkgDispCalcVpPortParam(Port, &Prm) == 0u) {
    return;                                   // 没点亮 / 已撤回：空操作
  }
  E = &Disp->Desk.VpEntry[Port];
  GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu restore (stage 0x%lx, wait hold %lu): vp -> interface -> cru", Port,
         (ULONG)E->Stage, (ULONG)WaitHold);

  // 1. VP：进待机。窗口的转换位不还原：窗口下一次按整张写表重开时连转换位一起写。
  if ((E->Stage & RKG_DISP_VP_ST_VP) != 0) {
    Held = RkgDispVpStandby(Disp, Port, WaitHold);
    GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu restore: standby committed (hold %s); the vp output registers are left "
           "for the next light up to rewrite", Port, WaitHold ? (Held ? "confirmed" : "NOT confirmed") : "not waited");
    E->Stage &= ~RKG_DISP_VP_ST_VP;
  }

  // 2. 接口位：读活值，只把本口的字段写回进入前值，其余位保持现状。
  if ((E->Stage & RKG_DISP_VP_ST_IF) != 0) {
    VopGrf = RkgDispVpMapPage(RKG_DISP_VOP_GRF_PHYS);
    Vo1Grf = RkgDispVpMapPage(RkgDispPortHw[Port].GrfPa);
    if (VopGrf == NULL || Vo1Grf == NULL) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " port %lu restore: grf mapping failed, interface bits left as they are "
             "(stage 0x%lx; the vp is in standby, RkgDispVpLit reports it unlit)", Port, (ULONG)E->Stage);
      RkgDispVpUnmapPage(Vo1Grf);
      RkgDispVpUnmapPage(VopGrf);
      return;
    }
    RkgDispVpHiWordWrite(VopGrf, RKG_DISP_VOP_GRF_VOP_CON2_OFF, Prm.VopCon2En, E->VopCon2 & Prm.VopCon2En);
    RkgDispVpHiWordWrite(Vo1Grf, RKG_DISP_VO_GRF_CON0_OFF, Prm.PolMask, E->Vo1Con0);
    Rb = (RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_DSP_IF_CTRL) & ~Prm.IfCtrlMask) | (E->DspIfCtrl & Prm.IfCtrlMask);
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_DSP_IF_CTRL, Rb);
    Rb = (RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_DSP_IF_EN) & ~Prm.IfEnMask) | (E->DspIfEn & Prm.IfEnMask);
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_DSP_IF_EN, Rb);
    GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu interface restored: vop_con2 0x%02x <- %lu, vo1_con0 polarity <- 0x%03x, "
           "dsp_if_ctrl <- 0x%08x, dsp_if_en <- 0x%08x", Port, (ULONG)Prm.VopCon2En,
           (ULONG)((E->VopCon2 & Prm.VopCon2En) != 0), (ULONG)(E->Vo1Con0 & Prm.PolMask),
           RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_CTRL),
           RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN));
    RkgDispVpUnmapPage(Vo1Grf);
    RkgDispVpUnmapPage(VopGrf);
    E->Stage &= ~RKG_DISP_VP_ST_IF;
  }

  // 3. CRU：只把本口的 dclk 源字段写回进入前值。
  if ((E->Stage & RKG_DISP_VP_ST_CRU) != 0) {
    Cru = RkgDispVpMapPage(RKG_DISP_CRU_PHYS);
    if (Cru == NULL) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " port %lu restore: cru mapping failed, dclk source left on the phy "
             "(stage 0x%lx)", Port, (ULONG)E->Stage);
      return;
    }
    RkgDispVpHiWordWrite(Cru, Prm.CruOff, Prm.CruMask, E->ClkSel112);
    GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu cru 0x%03x dclk source restored to %lu (readback 0x%08x)", Port,
           (ULONG)Prm.CruOff, (ULONG)((E->ClkSel112 & Prm.CruMask) >> Prm.CruShift),
           READ_REGISTER_ULONG((PULONG)(Cru + Prm.CruOff)));
    RkgDispVpUnmapPage(Cru);
    E->Stage &= ~RKG_DISP_VP_ST_CRU;
  }

  GpuLog(E->Stage == 0 ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port %lu restore done (stage 0x%lx)", Port,
         (ULONG)E->Stage);
}

// 第一个口按快照写回固件时序之后调：快照项表已把接口位、极性与 VP2 的寄存器（含 DSP_CTRL）写回固件的值，本层记下的
// 进入前值不再对应硬件（DSP_CTRL 等经访问层写回，软件缓存里已是写回的值）。清掉记录，下一次换模式按"固件点亮、本层没有记录"重新开始。只改记录、不写寄存器。
// 调用方持 Disp->Lock。
VOID
RkgDispVpForget (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp != NULL && Port < RKG_DISP_PORT_COUNT) {
    RtlZeroMemory(&Disp->Desk.VpEntry[Port], sizeof(Disp->Desk.VpEntry[Port]));
  }
}

// 本口最后写入的 DSP_CTRL（软件缓存）带 standby 时，把它清掉（其余位不变），不发 CFG_DONE：调用方随后的那一笔提交把它
// 与同组的写一起带上。不在待机时一笔不写。第一个口换模式在待机之后失败、写回又保持当前模式（不写快照项表）时用：
// 不清待机，口会一直不出帧。回是否写了。PASSIVE，调用方持 Disp->Lock。
BOOLEAN
RkgDispVpWake (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  ULONG Vp;
  ULONG Cur;
  ULONG New;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  Vp = RkgDispPortHw[Port].Vp;
  Cur = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  if ((Cur & RKG_DISP_VOP2_VP_STANDBY) == 0) {
    return FALSE;
  }
  New = Cur & ~RKG_DISP_VOP2_VP_STANDBY;
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp), New);
  if (Port == RKG_DISP_PORT0) {
    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 0);
  }
  GpuLog('I', RKG_DISP_LOG_VOP2 " port %lu standby cleared: dsp_ctrl 0x%08x -> 0x%08x (committed with the next cfg_done)",
         Port, Cur, New);
  return TRUE;
}

// ---- 图层绑定 ------------------------------------------------------------------------------------------------------
// 出处 display/vop2.c（把 ESMART0 绑到 VP1，以及 port mux、背景延迟与预扫描），按（窗口, 端口）取参数：
// 窗口的参数取自 dispout_regs.h 的 RkgDispLayerWin；槽区间、port mux、归属字段、
// 两笔共享寄存器的读改写值与 bg_dly 由 dispout_calc.c 的纯函数算，主机单测逐项核对。本文件只做只读核对、
// 排写组、提交与读回。
//
// 桌面绑定只收端口 1。光标是两个口各自最上层的普通平面，走本节末尾的光标图层一段，层序与写组的写法与桌面相同。
//
// 写组：层序（RkgDispVop2OvlApply）→ 窗口写表（线路格式的转换位并在 CTRL0 那一笔里）→ 混合器 → BG_MIX_CTRL（[31:24]）
// → PRE_SCAN_HTIMING，连同本口 CFG_DONE 经中断同步一笔写完（RkgDispVop2CommitSync），与 DIRQL 的翻页串行。除最后两笔外
// 都是影子寄存器，由那一笔 CFG_DONE 一起提交，组内顺序不影响结果。
//
// 写入前的状态记在 Disp->Desk.LayerEntry（RKG_DISP_LAYER_ENTRY）：撤回要把窗口的 REGION0_CTRL 写回。

// 窗口 11 笔写的名字，顺序与 dispout_calc.c 的 RkgDispCalcLayerWindowWrites 相同（只用于日志）。
static const PCSTR RkgDispLayerWriteName[RKG_DISP_LAYER_WRITES] = {
  "scl_factor", "scl_ctrl", "ctrl1 ymirror", "region0_ctrl fmt", "vir", "yrgb_mst",
  "act_info", "dsp_info", "dsp_st", "region0_ctrl win_en", "ctrl0 csc",
};

// Cluster 桌面 13 笔写的名字，顺序与 dispout_mpo_calc.c 的 RkgDispCalcMpoClusterOpenWrites 相同（只用于日志）。
static const PCSTR RkgDispClWriteName[RKG_DISP_MPO_CL_WRITES] = {
  "ctrl0 fmt", "ctrl1 scale", "ctrl2 ids", "yrgb_mst", "vir", "act_info",
  "dsp_info", "dsp_st", "scl_factor", "transform", "afbcd_ctrl half block", "cluster_ctrl", "ctrl0 win_en",
};

// Cluster 桌面 AFBC 20 笔写的名字，顺序与 dispout_mpo_calc.c 的 RkgDispCalcMpoClusterAfbcWrites 相同（只用于日志）。
static const PCSTR RkgDispClAfbcWriteName[RKG_DISP_MPO_CL_AFBC_WRITES] = {
  "ctrl0 fmt", "ctrl1 scale", "ctrl2 ids", "yrgb_mst", "vir", "act_info",
  "dsp_info", "dsp_st", "scl_factor", "transform", "afbcd_output_ctrl", "afbcd_rotate_mode",
  "afbcd_hdr_ptr", "afbcd_vir_width", "afbcd_pic_size", "afbcd_pic_offset", "afbcd_dsp_offset",
  "afbcd_ctrl", "cluster_ctrl", "ctrl0 win_en",
};

// 这个窗口是不是 Cluster 块（写表、使能位偏移与撤回的两笔都按它分支）。本驱动的桌面窗口只用 CLUSTER1～3。
static BOOLEAN
RkgDispVop2WinIsCluster (_In_ ULONG Window)
{
  return (Window == RKG_DISP_WIN_CLUSTER1 || Window == RKG_DISP_WIN_CLUSTER2 || Window == RKG_DISP_WIN_CLUSTER3)
             ? TRUE
             : FALSE;
}

// ---- PASSIVE 写组的预算、日志与读回 ----
// 一个写组逐笔写下去之后每一笔的整字，与 RkgDispVop2WriteTable 的合入相同：掩码 0xFFFFFFFF 整字写，否则以软件缓存为底
// 合入，同一偏移的后一笔以前一笔为底。只读缓存，不写。写组在中断同步里写，日志与提交之后的读回比对按这里的值。
static VOID
RkgDispVop2GroupPredict (_In_ PRKG_DISP Disp, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N,
                         _Out_writes_(N) uint32_t *Out)
{
  ULONG I;
  ULONG J;

  for (I = 0; I < N; I++) {
    uint32_t Base = 0u;
    BOOLEAN  Found = FALSE;

    for (J = I; J > 0u && !Found; J--) {
      if (W[J - 1u].Off == W[I].Off) {
        Base = Out[J - 1u];
        Found = TRUE;
      }
    }
    if (!Found && W[I].Mask != RKG_DISP_LAYER_ANY) {
      Base = RkgDispVop2ReadCached(Disp, W[I].Off);
    }
    Out[I] = (W[I].Mask == RKG_DISP_LAYER_ANY) ? W[I].Val : RkgDispCalcVop2Masked(Base, W[I].Mask, W[I].Val);
  }
}

// 写组每一笔一行：名字（Names 为空或那一项为空时只写偏移）、写前的软件缓存值、写入的整字与掩码。写组之前调。
static VOID
RkgDispVop2GroupLog (_In_ PRKG_DISP Disp, _In_ PCSTR Tag, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N,
                     _In_reads_(N) const uint32_t *Pred, _In_reads_opt_(N) const PCSTR *Names)
{
  ULONG I;

  for (I = 0; I < N; I++) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " %s: %s @0x%04lx: 0x%08lx -> write 0x%08lx (mask 0x%08lx)", Tag,
           (Names != NULL && Names[I] != NULL) ? Names[I] : "reg", (ULONG)W[I].Off,
           (ULONG)RkgDispVop2ReadCached(Disp, W[I].Off), (ULONG)Pred[I], (ULONG)W[I].Mask);
  }
}

// 提交确认之后的读回：同一偏移只比最后一笔（RkgDispCalcReadbackMismatch）；两个层序寄存器与 OVL_CTRL 不比（共享寄存器，
// 生效时刻随 OVL_CTRL [31:30] 选定的 VP）。不一致的每一笔写一行 W（名字、偏移、写入值、读回值），回不一致的笔数。
// N 不超过 RKG_DISP_VOP2_GROUP_MAX。Ok 为 FALSE（提交没确认）时影子寄存器读到的还是旧值，不逐项比，回 N。
static ULONG
RkgDispVop2GroupCheck (_In_ PRKG_DISP Disp, _In_ PCSTR Tag, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N,
                       _In_reads_(N) const uint32_t *Pred, _In_reads_opt_(N) const PCSTR *Names, _In_ BOOLEAN Ok)
{
  uint32_t Off[RKG_DISP_VOP2_GROUP_MAX];
  uint32_t Want[RKG_DISP_VOP2_GROUP_MAX];
  uint32_t Rb[RKG_DISP_VOP2_GROUP_MAX];
  uint32_t Bits;
  ULONG    I;
  ULONG    Bad = 0;

  if (!Ok || N == 0u || N > RKG_DISP_VOP2_GROUP_MAX) {
    return N;
  }
  for (I = 0; I < N; I++) {
    BOOLEAN Shared = (W[I].Off == RKG_DISP_VOP2_OVL_CTRL || W[I].Off == RKG_DISP_VOP2_OVL_LAYER_SEL ||
                      W[I].Off == RKG_DISP_VOP2_OVL_PORT_SEL) ? TRUE : FALSE;

    Off[I] = W[I].Off;
    Want[I] = Pred[I];
    Rb[I] = Shared ? Pred[I] : RkgDispVop2ReadReg(Disp, W[I].Off);
  }
  Bits = RkgDispCalcReadbackMismatch(Off, Want, Rb, (uint32_t)N);
  for (I = 0; I < N; I++) {
    if (((Bits >> I) & 1u) == 0u) {
      continue;
    }
    Bad++;
    GpuLog('W', RKG_DISP_LOG_VOP2 " %s: readback mismatch %s @0x%04lx: wrote 0x%08lx, read 0x%08lx", Tag,
           (Names != NULL && Names[I] != NULL) ? Names[I] : "reg", (ULONG)Off[I], (ULONG)Want[I], (ULONG)Rb[I]);
  }
  return Bad;
}

// ---- 层序与 port mux ----
// 两个共享寄存器的记录：WriteReg 写这两个偏移时记下（本文件开头），没有记录时从硬件取一次。
uint32_t
RkgDispVop2OvlRead (_Inout_ PRKG_DISP Disp, _In_ uint32_t Off)
{
  ULONG Bit;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return 0u;
  }
  if (Off == RKG_DISP_VOP2_OVL_LAYER_SEL) {
    Bit = 1u;
  } else if (Off == RKG_DISP_VOP2_OVL_PORT_SEL) {
    Bit = 2u;
  } else {
    return RkgDispVop2ReadReg(Disp, Off);
  }
  if ((Disp->Vop2Io.OvlValid & Bit) == 0u) {
    uint32_t Hw = RkgDispVop2ReadReg(Disp, Off);

    if (Bit == 1u) {
      Disp->Vop2Io.OvlLayerSel = Hw;
    } else {
      Disp->Vop2Io.OvlPortSel = Hw;
    }
    Disp->Vop2Io.OvlValid |= Bit;
  }
  return (Bit == 1u) ? Disp->Vop2Io.OvlLayerSel : Disp->Vop2Io.OvlPortSel;
}

// 层序与 port mux 的写法，按 Linux rk3568_vop2_setup_layer_mixer 的次序 [参考:
// ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2135-2312]。两个共享寄存器随 OVL_CTRL [31:30] 选定的那个 VP 的帧同步
// 生效，以最后写入的值为底（RkgDispVop2OvlRead，同参考的 old_layer_sel / old_port_sel）。有变化时：
//   1. 层序要改，而别的 VP 上一次改的层序还没生效（读回不等于最后写入的值、且别的 VP 的 CFG_DONE 位还没清）时，先自旋等
//      它生效：否则新值会盖掉它，或让它随本 VP 的帧同步一起生效 [参考: 同文件 :2271-2295]。已知不出帧的 VP 不等
//      （RkgDispCalcOvlWaitVps；现只有第一个口的 VP2 有可靠的不出帧记录 RkgDispPort0NotScanning）：它不取影子寄存器，
//      提交位不会自清，等只会等满 50 ms；新值以最后写入的值为底、已含它那一笔，随本 VP 的帧同步一起生效，与等超时后
//      照写同一结果，日志写 I 不写 W。
//   2. OVL_CTRL [31:30] 写成本 VP、清 bit28。
//   3. port mux 要改时，OVL_CTRL 与 OVL_PORT_SEL 连同本口 CFG_DONE 经中断同步写一笔，再自旋等 OVL_PORT_SEL 读回等于新值。
//   4. OVL_LAYER_SEL（与没随第 3 步写的 OVL_CTRL）排进调用方的写组 W（*N 往后加），随调用方那一笔 CFG_DONE 与窗口一起提交
//      （参考在平面更新之前设层序，在 atomic_flush 里统一提交）。
// 两种自旋都是 10 us 一步、至多 50 ms（同参考）。返回 FALSE = 有一种等超时（已写一行 W），层序仍排进写组。
// W 至少要有 2 个空位。PASSIVE，调用方持 Disp->Lock 或在设备启停的单线程里。
#define RKG_DISP_VOP2_OVL_POLL_STEP_US   10u
#define RKG_DISP_VOP2_OVL_POLL_MAX_US    50000u
static BOOLEAN
RkgDispVop2OvlApply (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t NewPortSel, _In_ uint32_t NewLayerSel,
                     _Inout_ RKG_DISP_WIN_WRITE *W, _Inout_ ULONG *N)
{
  RKG_DISP_WIN_WRITE Mux[2];
  uint32_t Vp = RkgDispPortHw[Port].Vp;
  uint32_t OldPortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  uint32_t OldLayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  uint32_t Atv;
  uint32_t Others = 0u;
  uint32_t Pending = 0u;
  uint32_t Idle;
  uint32_t Skipped = 0u;
  uint32_t OvlOld;
  uint32_t OvlNew;
  uint32_t Rb = 0u;
  ULONG    WaitUs = 0;
  ULONG    MuxUs = 0;
  BOOLEAN  LayerOk = TRUE;
  BOOLEAN  MuxOk = TRUE;

  if (NewPortSel == OldPortSel && NewLayerSel == OldLayerSel) {
    return TRUE;                               // 层序与归属都没变：两笔共享寄存器不动，也不改 OVL_CTRL
  }
  // 1. 别的 VP 的层序还没生效时先等。已知不出帧的 VP2（第一个口 RkgDispPort0NotScanning：冷启动 PHY0 不出时钟、接管时
  //    等不到提交位、关输出或显示器电源关）不等：它的提交位不会自清，层序以最后写入的值为底，已含它那一笔。
  Atv = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  if (NewLayerSel != OldLayerSel && Atv != OldLayerSel) {
    Pending = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
    Idle = RkgDispPort0NotScanning(Disp) ? (1u << RkgDispPortHw[RKG_DISP_PORT0].Vp) : 0u;
    Others = RkgDispCalcOvlWaitVps(Pending, Vp, Idle);
    Skipped = RkgDispCalcOvlWaitVps(Pending, Vp, 0u) & ~Others;
    while (Others != 0u && Atv != OldLayerSel && WaitUs < RKG_DISP_VOP2_OVL_POLL_MAX_US) {
      KeStallExecutionProcessor(RKG_DISP_VOP2_OVL_POLL_STEP_US);
      WaitUs += RKG_DISP_VOP2_OVL_POLL_STEP_US;
      Atv = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
    }
    LayerOk = (Others == 0u || Atv == OldLayerSel) ? TRUE : FALSE;
  }
  // 2. 生效端口写成本 VP。
  OvlOld = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_CTRL);
  OvlNew = RkgDispCalcOvlCtrlLayerSel(OvlOld, Vp);
  if (NewPortSel != OldPortSel) {
    // 3. port mux 先生效。
    Mux[0].Off = RKG_DISP_VOP2_OVL_CTRL;
    Mux[0].Mask = RKG_DISP_LAYER_ANY;
    Mux[0].Val = OvlNew;
    Mux[1].Off = RKG_DISP_VOP2_OVL_PORT_SEL;
    Mux[1].Mask = RKG_DISP_LAYER_ANY;
    Mux[1].Val = NewPortSel;
    (VOID)RkgDispVop2CommitSync(Disp, Port, Mux, 2u);
    for (;;) {
      Rb = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
      if (Rb == NewPortSel || MuxUs >= RKG_DISP_VOP2_OVL_POLL_MAX_US) {
        break;
      }
      KeStallExecutionProcessor(RKG_DISP_VOP2_OVL_POLL_STEP_US);
      MuxUs += RKG_DISP_VOP2_OVL_POLL_STEP_US;
    }
    MuxOk = (Rb == NewPortSel) ? TRUE : FALSE;
  } else {
    W[*N].Off = RKG_DISP_VOP2_OVL_CTRL;
    W[*N].Mask = RKG_DISP_LAYER_ANY;
    W[*N].Val = OvlNew;
    (*N)++;
  }
  // 4. 层序随调用方的写组提交。
  W[*N].Off = RKG_DISP_VOP2_OVL_LAYER_SEL;
  W[*N].Mask = RKG_DISP_LAYER_ANY;
  W[*N].Val = NewLayerSel;
  (*N)++;
  GpuLog((LayerOk && MuxOk) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " layer order on port %lu (vp %lu): ovl_ctrl 0x%08lx -> 0x%08lx "
         "(layersel_regdone_sel %lu, imd 0); earlier layer order of another vp %s (pending cfg_done 0x%lx, not waited "
         "for 0x%lx: vp not scanning out, its cfg_done never clears and the new value already holds its layer order; "
         "readback 0x%08lx, last written 0x%08lx, waited %lu us); ovl_port_sel 0x%08lx -> 0x%08lx %s (readback 0x%08lx "
         "after %lu us); ovl_layer_sel 0x%08lx -> 0x%08lx (in this write group, takes effect with this port's cfg_done)",
         Port, (ULONG)Vp, (ULONG)OvlOld, (ULONG)OvlNew, (ULONG)Vp,
         (Others == 0u) ? ((Skipped == 0u) ? "not pending" : "written over")
                        : (LayerOk ? "took effect" : "TIMEOUT waiting for it"),
         (ULONG)Others, (ULONG)Skipped, (ULONG)Atv, (ULONG)OldLayerSel, WaitUs, (ULONG)OldPortSel, (ULONG)NewPortSel,
         (NewPortSel == OldPortSel) ? "unchanged" : (MuxOk ? "took effect" : "TIMEOUT waiting for the port mux"),
         (ULONG)Rb, MuxUs, (ULONG)OldLayerSel, (ULONG)NewLayerSel);
  return (LayerOk && MuxOk) ? TRUE : FALSE;
}

// 混合槽划分：启动时按"目标 2 不在已提交拓扑"写两笔（VP0 没有槽、VP1 槽 0～3、VP2 槽 4～7，CLUSTER0 归第二个口，
// 层序是第二个口当前桌面的四格布局）。算式是纯函数 RkgDispCalcMpoSlotSplit（NoTopology = 1，DpPort 为 0 也按"不在"算）。
// 在显示上下文建立、接管快照之后、任何点亮之前调一次；之后目标 2 进出拓扑的两笔由搬口函数 RkgDispCluster0Move 写。
// 这一笔不改固件画面：第二个口正由固件扫描，层序只在 VP1 的槽 0～3 之内对调、VP1 的 port mux 两种方向都是 3，
// 第二个口的背景延迟因此不变；第一个口的 VP2 与 VP3 的格、CLUSTER0 之外各窗口的归属逐位保持原值。第二个口在出的
// 那个窗口（固件的桌面）在四格层序里落在 zpos 0，也就是本口最底层、不经混合器，内容与缓冲都不变。
// CLUSTER0 的使能位读出为 1 时先按搬口的次序关掉它再改归属：窗口在两个 VP 之间被两个混合链同时选中是厂商内核明确
// 避免的情形。关不掉时两笔都不写。
// 两个共享寄存器随 OVL_CTRL [31:30] 选定的那个 VP 的帧同步生效。上下文建立时第一个口可能没有被固件点亮（接管的跳过
// 路径），它的 CFG_DONE 不自清，按帧同步写进去的值不生效。写入时先置 OVL_CTRL 的 bit28（立即生效）、把两笔一笔写完，
// 再把 bit28 恢复成写前的值：恢复是本驱动的选择，后续的帧同步写组依赖这一位为 0；参考只置位、不恢复 [参考:
// edk2-rk3588-pr/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:857-880]。变了哪个寄存器就
// 读回哪个，任一读回不是新值时两笔的记录一并丢掉（OvlValid），池与混合器按硬件值算，不会按写了却没生效的值算。
// 层序排不出来（RKG_DISP_MPO_ORD_* 不是 OK：桌面记录不可用、槽不够、布局里的窗口不在本口槽区间里）时两笔都不写并写
// 一行 W：目标 2 不在拓扑的这个方向排不出四格层序时 OrderMissing 是 0，判据只能取 OrderResult。PASSIVE，调用方在
// 设备启停的单线程里，此时没有翻页线程。
VOID
RkgDispVpSlotsSplitApply (_Inout_ PRKG_DISP Disp)
{
  RKG_DISP_MPO_SPLIT_IN   In;
  RKG_DISP_MPO_SLOT_SPLIT Split;
  RKG_DISP_WIN_WRITE      W[3];
  RKG_DISP_LAYER_WIN      Cl0;
  uint32_t                LayerSel;
  uint32_t                PortSel;
  uint32_t                Cl0Ctrl;
  uint32_t                OvlOld;
  uint32_t                OvlImd;
  uint32_t                RbPort;
  uint32_t                RbLayer;
  ULONG                   N = 0;
  ULONG                   WaitUs = 0;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  // CLUSTER0 还开着时先关它：这一笔要改它的归属，开着改会让这个窗口在两个 VP 之间被两个混合链同时选中。
  // RkgDispDpDeskClose 清它的两个使能位、本口提交、等自清（VP0 在待机时只写影子寄存器）；关不掉时不改归属。
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Cl0) != 0u) {
    Cl0Ctrl = RkgDispVop2ReadReg(Disp, Cl0.Offset + RKG_DISP_MPO_CL_CTRL0_OFF);
    if ((Cl0Ctrl & RKG_DISP_LAYER_WIN_EN) != 0u && !RkgDispDpDeskClose(Disp, "slot partition")) {
      GpuLog('W', "disp.vop2: slot partition rejected: the cluster0 window is still on (win_ctrl0 0x%04lx 0x%08lx, "
             "win_en %lu) and its close was not confirmed; ovl_layer_sel 0x%08lx and ovl_port_sel 0x%08lx keep the "
             "firmware values, cluster0 keeps its owner",
             (ULONG)Cl0.Offset + RKG_DISP_MPO_CL_CTRL0_OFF, (ULONG)Cl0Ctrl, (ULONG)(Cl0Ctrl & RKG_DISP_LAYER_WIN_EN),
             (ULONG)LayerSel, (ULONG)PortSel);
      return;
    }
  }
  In.LayerSel = LayerSel;
  In.PortSel = PortSel;
  In.NoTopology = 1u;                          // 启动时还没有提交过拓扑：目标 2 一定不在
  In.DpPort = Disp->DpPort;
  In.DeskWin = Disp->Desk.DeskWin[RKG_DISP_PORT1];
  In.DeskCluster = Disp->Desk.DeskCluster;
  if (RkgDispCalcMpoSlotSplit(&In, &Split) == 0u) {
    GpuLog('I', "disp.vop2: slot partition kept as the firmware left it: cluster0 is not in the window table; "
           "ovl_layer_sel 0x%08lx, ovl_port_sel 0x%08lx", (ULONG)LayerSel, (ULONG)PortSel);
    return;
  }
  if (Split.OrderResult != RKG_DISP_MPO_ORD_OK) {
    GpuLog('W', "disp.vop2: slot partition rejected (DpPort %lu): target 2 is not in the committed topology and the layer "
           "order of the second port cannot be arranged (%s) with the desktop record %lu (DeskCluster %lu); "
           "ovl_layer_sel 0x%08lx (target 0x%08lx) and ovl_port_sel 0x%08lx (target 0x%08lx) keep the firmware values, "
           "so cluster0 keeps its owner and the second port keeps the firmware layout", Disp->DpPort,
           RkgDispCalcMpoLayerOrderName(Split.OrderResult), Disp->Desk.DeskWin[RKG_DISP_PORT1], Disp->Desk.DeskCluster,
           (ULONG)LayerSel, (ULONG)Split.NewLayerSel, (ULONG)PortSel, (ULONG)Split.NewPortSel);
    return;
  }
  if (Split.Changed == 0u) {
    Disp->Desk.Cl0Vp = RkgDispCalcLayerWinOwner(PortSel, RKG_DISP_WIN_CLUSTER0);
    GpuLog('I', "disp.vop2: slot partition is already the one for target 2 not in the committed topology: vp0 has no "
           "slot, vp1 slots 0..3, vp2 slots 4..7, cluster0 belongs to the second port; ovl_layer_sel 0x%08lx, "
           "ovl_port_sel 0x%08lx", (ULONG)LayerSel, (ULONG)PortSel);
    return;
  }
  // VP0 的 mux 不是 8：固件已把层放在 VP0 上，划分把 VP0 写成没有槽，那些层就没有口在扫了。不改设计，写出取值与结论。
  if (Split.Vp0Mux != RKG_DISP_LAYER_MUX_NONE) {
    GpuLog('W', "disp.vop2: slot partition (DpPort %lu): the vp0 port mux of ovl_port_sel 0x%08lx is %lu, not 8, so the "
           "firmware already puts layers on vp0; the split writes vp0 with no slot and those layers are not scanned by "
           "any video port", Disp->DpPort, (ULONG)PortSel, (ULONG)Split.Vp0Mux);
  }
  // bit28 与两笔同一组写：写 port mux 之前 bit28 已经置起，两笔都立即生效、不依赖任何 VP 的帧同步。
  OvlOld = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_CTRL);
  OvlImd = OvlOld | RKG_DISP_VOP2_OVL_CTRL_REGDONE_IMD;
  W[N].Off = RKG_DISP_VOP2_OVL_CTRL;
  W[N].Mask = RKG_DISP_LAYER_ANY;
  W[N].Val = OvlImd;
  N++;
  W[N].Off = RKG_DISP_VOP2_OVL_PORT_SEL;
  W[N].Mask = RKG_DISP_LAYER_ANY;
  W[N].Val = Split.NewPortSel;
  N++;
  if (Split.NewLayerSel != LayerSel) {
    W[N].Off = RKG_DISP_VOP2_OVL_LAYER_SEL;
    W[N].Mask = RKG_DISP_LAYER_ANY;
    W[N].Val = Split.NewLayerSel;
    N++;
  }
  KeMemoryBarrier();
  RkgDispVop2WriteTable(Disp, W, N);
  // 变了哪个寄存器就轮询哪个：没变的那个读回本来就等于"新值"，拿它当判据看不出这一笔有没有生效。
  RbPort = PortSel;
  if (Split.NewPortSel != PortSel) {
    for (;;) {
      RbPort = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
      if (RbPort == Split.NewPortSel || WaitUs >= RKG_DISP_VOP2_OVL_POLL_MAX_US) {
        break;
      }
      KeStallExecutionProcessor(RKG_DISP_VOP2_OVL_POLL_STEP_US);
      WaitUs += RKG_DISP_VOP2_OVL_POLL_STEP_US;
    }
  }
  RbLayer = LayerSel;
  if (Split.NewLayerSel != LayerSel) {
    for (;;) {
      RbLayer = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
      if (RbLayer == Split.NewLayerSel || WaitUs >= RKG_DISP_VOP2_OVL_POLL_MAX_US) {
        break;
      }
      KeStallExecutionProcessor(RKG_DISP_VOP2_OVL_POLL_STEP_US);
      WaitUs += RKG_DISP_VOP2_OVL_POLL_STEP_US;
    }
  }
  (VOID)RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_OVL_CTRL, OvlOld);     // bit28 恢复写前的值
  if (RbPort != Split.NewPortSel || RbLayer != Split.NewLayerSel) {
    // 两笔是同一组影子寄存器的两格：任一没生效就丢掉两格的记录，下一次从硬件取。
    Disp->Vop2Io.OvlValid &= ~3u;
    GpuLog('W', "disp.vop2: slot partition (DpPort %lu) TIMEOUT: ovl_port_sel 0x%08lx -> 0x%08lx read back 0x%08lx, "
           "ovl_layer_sel 0x%08lx -> 0x%08lx read back 0x%08lx after %lu us; ovl_ctrl [31:30] %lu (the vp whose frame "
           "sync is selected), bit28 %lu -> 1, written 0x%08lx, restored 0x%08lx; no vp is taking the shadow registers, "
           "the written values are dropped from the record and later reads take the hardware values", Disp->DpPort,
           (ULONG)PortSel, (ULONG)Split.NewPortSel, (ULONG)RbPort, (ULONG)LayerSel, (ULONG)Split.NewLayerSel,
           (ULONG)RbLayer, WaitUs, (ULONG)(OvlOld >> 30), (ULONG)((OvlOld >> 28) & 1u), (ULONG)OvlImd, (ULONG)OvlOld);
    return;
  }
  Disp->Desk.Cl0Vp = RkgDispCalcLayerWinOwner(RbPort, RKG_DISP_WIN_CLUSTER0);
  GpuLog('I', "disp.vop2: slot partition (DpPort %lu) for target 2 not in the committed topology: vp0 has no slot, vp1 "
         "slots 0..3, vp2 slots 4..7, cluster0 belongs to vp %lu (the second port); ovl_layer_sel 0x%08lx -> 0x%08lx "
         "(readback 0x%08lx), ovl_port_sel 0x%08lx -> 0x%08lx (readback 0x%08lx); both took effect immediately with "
         "ovl_ctrl bit28, ovl_ctrl 0x%08lx -> 0x%08lx -> 0x%08lx",
         Disp->DpPort, (ULONG)Disp->Desk.Cl0Vp, (ULONG)LayerSel, (ULONG)Split.NewLayerSel, (ULONG)RbLayer,
         (ULONG)PortSel, (ULONG)Split.NewPortSel, (ULONG)RbPort, (ULONG)OvlOld, (ULONG)OvlImd, (ULONG)OvlOld);
}

// CLUSTER0 的搬口：按纯函数 RkgDispCalcCluster0MovePlan 的步骤表把目标 2 的桌面窗口在 VP0 与第二个口之间搬。
// ToVp0 = TRUE 是给 VP0（目标 2 进入已提交拓扑），FALSE 是还给第二个口。步骤次序照厂商内核的注释
// "a win move from one VP to another need wait one vsync until port_mut take effect before this win can be enabled"：
//   1. 给 VP0 且第二个口把 CLUSTER0 当叠加窗口开着时先关它（RkgDispMpoPoolCloseWindow：两个使能位清 0、本口提交、
//      等提交位自清、读回使能位），关不掉就停在这里，两笔都不写。
//   2. 经 RkgDispVop2OvlApply（端口取第二个口）写 OVL_PORT_SEL 的 port mux 与 cluster0_sel_port：中断同步写、自旋等
//      OVL_PORT_SEL 读回，层序排进下面的写组。
//   3. 层序与第二个口层 1 的混合器随第二个口的写组一笔 CFG_DONE 提交，写完读回两个共享寄存器：都等于目标值才算搬成。
//   4. 还给第二个口时最后按池核对 CLUSTER0（RkgDispMpoPoolEnable：窗口关着、父域电源开着、读通道号不撞），窗口由下一次
//      翻页打开。
// 两笔读回不符时丢掉两个寄存器的记录（OvlValid），池与混合器按硬件值算。失败时写一行 W（对象 CLUSTER0、字段与两笔的
// 取值），同一原因只写第一次，失败不写 CLUSTER0 的窗口。PASSIVE，调用方持 Disp->Lock（两个共享寄存器的写不在 DIRQL
// 路径上，与 RkgDispVop2OvlApply 同一条件）。
// 搬口失败之后按硬件读回值记"CLUSTER0 现归谁"：port mux 那一步可能已经写进硬件（读回超时，或层序提交失败），层的
// 记录要跟着硬件走。不记的话 Cl0Vp 还停在旧值，目标 2 的桌面窗口按 Cl0Vp == RKG_DISP_VP0 判恢复时会把 CLUSTER0 让给
// 第二个口、拿不回来（dispout_vidpn.c 的提交结束那一步）。只读一个寄存器，不写任何窗口、不改两个共享寄存器。
static VOID
RkgDispCluster0MoveRecordOwner (_Inout_ PRKG_DISP Disp)
{
  uint32_t PortSel = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);

  Disp->Desk.Cl0Vp = RkgDispCalcLayerWinOwner(PortSel, RKG_DISP_WIN_CLUSTER0);
}

BOOLEAN
RkgDispCluster0Move (_Inout_ PRKG_DISP Disp, _In_ BOOLEAN ToVp0, _In_ PCSTR Where)
{
  RKG_DISP_CL0_IN       In;
  RKG_DISP_CL0_PLAN     Plan;
  RKG_DISP_MPO_SPLIT_IN Split;
  RKG_DISP_MPO_SLOT_SPLIT Slot2;
  RKG_DISP_LAYER_WIN   Cl0;
  RKG_DISP_WIN_WRITE   G[2u + RKG_DISP_MIX_ALPHA_REGS];
  PCSTR                GName[2u + RKG_DISP_MIX_ALPHA_REGS];
  RKG_DISP_VOP2_SETTLE Settle;
  uint32_t             Ctrl;
  uint32_t             First = 0u;
  uint32_t             Last = 0u;
  uint32_t             Slot;
  uint32_t             Id;
  uint32_t             MixCount;
  uint32_t             RbPort;
  uint32_t             RbLayer;
  ULONG                N = 0;
  ULONG                I;
  ULONG                K;
  LONG                 Count;
  BOOLEAN              Closed = FALSE;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  if (Where == NULL) {
    Where = "?";
  }
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Cl0) == 0u) {
    Disp->Desk.Cl0LastResult = RKG_DISP_CL0_PARAM;
    GpuLog('W', "disp.vop2: cluster0 move (%s) rejected: the window table has no cluster0; no writes", Where);
    return FALSE;
  }
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    Disp->Desk.Cl0LastResult = RKG_DISP_CL0_PARAM;
    Count = InterlockedIncrement(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_CLOSE]);
    if (Count == 1) {
      GpuLog('W', "disp.vop2: cluster0 move (%s, to %s) rejected: the cluster power domains are off or switching, so the "
             "window block is not accessible (win_ctrl0 @0x%04lx); ovl_port_sel and ovl_layer_sel keep their values",
             Where, (ToVp0 != FALSE) ? "vp0" : "the second port", (ULONG)(Cl0.Offset + RKG_DISP_MPO_CL_CTRL0_OFF));
    }
    return FALSE;
  }
  Ctrl = RkgDispVop2ReadReg(Disp, Cl0.Offset + RKG_DISP_MPO_CL_CTRL0_OFF);
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Plan, sizeof(Plan));
  In.ToVp0 = (ToVp0 != FALSE) ? 1u : 0u;
  In.LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  In.PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  In.Cl0On = ((Ctrl & RKG_DISP_LAYER_WIN_EN) != 0u) ? 1u : 0u;
  // 第二个口的层 1 现在是哪个窗口：本口末槽是光标、往下是桌面，再往下一格是层 1。
  if (RkgDispCalcLayerSlotRange(In.PortSel, RKG_DISP_PORT1, &First, &Last) == 1u && Last >= First + 2u) {
    Slot = Last - 2u;
    Id = (In.LayerSel >> RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(Slot)) & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK;
    In.Layer1IsCl0 = (Id == Cl0.LayerSelId) ? 1u : 0u;
  }
  // 两笔目标值与层序那一步的结果出自混合槽划分的同一个纯函数：给 VP0 按"目标 2 在拓扑"，还给第二个口按"不在"。
  Split.LayerSel = In.LayerSel;
  Split.PortSel = In.PortSel;
  Split.NoTopology = (ToVp0 != FALSE) ? 0u : 1u;
  Split.DpPort = Disp->DpPort;
  Split.DeskWin = Disp->Desk.DeskWin[RKG_DISP_PORT1];
  Split.DeskCluster = Disp->Desk.DeskCluster;
  if (RkgDispCalcMpoSlotSplit(&Split, &Slot2) == 0u) {
    Disp->Desk.Cl0LastResult = RKG_DISP_CL0_PARAM;
    GpuLog('W', "disp.vop2: cluster0 move (%s, to %s) rejected: cluster0 is not in the window table; nothing is written "
           "(ovl_layer_sel 0x%08lx, ovl_port_sel 0x%08lx)", Where, (ToVp0 != FALSE) ? "vp0" : "the second port",
           (ULONG)In.LayerSel, (ULONG)In.PortSel);
    return FALSE;
  }
  In.TargetLayerSel = Slot2.NewLayerSel;
  In.TargetPortSel = Slot2.NewPortSel;
  In.OrderResult = Slot2.OrderResult;
  if (RkgDispCalcCluster0MovePlan(&In, &Plan) != RKG_DISP_CL0_OK) {
    Disp->Desk.Cl0LastResult = Plan.Result;
    GpuLog('W', "disp.vop2: cluster0 move (%s, to %s) rejected: %s (ovl_layer_sel 0x%08lx -> 0x%08lx, ovl_port_sel "
           "0x%08lx -> 0x%08lx, cluster0 win_en %lu, second port layer 1 is cluster0 %lu, desktop record %lu, DeskCluster "
           "%lu, DpPort %lu, layer order result %s); nothing is written and no cluster0 window is touched", Where,
           (ToVp0 != FALSE) ? "vp0" : "the second port", RkgDispCalcCluster0MoveName(Plan.Result), (ULONG)In.LayerSel,
           (ULONG)In.TargetLayerSel, (ULONG)In.PortSel, (ULONG)In.TargetPortSel, (ULONG)In.Cl0On, (ULONG)In.Layer1IsCl0,
           (ULONG)Disp->Desk.DeskWin[RKG_DISP_PORT1], (ULONG)Disp->Desk.DeskCluster, (ULONG)Disp->DpPort,
           RkgDispCalcMpoLayerOrderName(Plan.OrderResult));
    return FALSE;
  }
  Disp->Desk.Cl0LastResult = Plan.Result;
  if (Plan.Changed == 0u) {
    Disp->Desk.Cl0Vp = RkgDispCalcLayerWinOwner(In.PortSel, RKG_DISP_WIN_CLUSTER0);
    GpuLog('I', "disp.vop2: cluster0 move (%s, to %s): already the target values, nothing written; ovl_layer_sel 0x%08lx, "
           "ovl_port_sel 0x%08lx, cluster0 belongs to vp %lu, win_ctrl0 0x%08lx (win_en %lu)", Where,
           (ToVp0 != FALSE) ? "vp0" : "the second port", (ULONG)In.LayerSel, (ULONG)In.PortSel, (ULONG)Disp->Desk.Cl0Vp,
           (ULONG)Ctrl, (ULONG)In.Cl0On);
    return TRUE;
  }
  RbPort = In.PortSel;                         // 没走到层序那一步时按现值记"CLUSTER0 现归谁"（计划里它总在）
  RbLayer = In.LayerSel;
  for (I = 0; I < (ULONG)Plan.NSteps; I++) {
    switch (Plan.Step[I]) {
      case RKG_DISP_CL0_STEP_CLOSE:
        if (!RkgDispMpoPoolCloseWindow(Disp, RKG_DISP_PORT1, RKG_DISP_WIN_CLUSTER0)) {
          Count = InterlockedIncrement(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_CLOSE]);
          if (Count == 1) {
            GpuLog('W', "disp.vop2: cluster0 move (%s, to %s) failed at the close step: win_ctrl0 @0x%04lx 0x%08lx (win_en "
                   "%lu) could not be cleared or the commit did not self clear; ovl_port_sel 0x%08lx and ovl_layer_sel "
                   "0x%08lx keep their values; the owner is re-read from the hardware", Where,
                   (ToVp0 != FALSE) ? "vp0" : "the second port", (ULONG)(Cl0.Offset + RKG_DISP_MPO_CL_CTRL0_OFF),
                   (ULONG)Ctrl, (ULONG)In.Cl0On, (ULONG)In.PortSel, (ULONG)In.LayerSel);
          }
          RkgDispCluster0MoveRecordOwner(Disp);
          return FALSE;
        }
        Closed = TRUE;
        break;
      case RKG_DISP_CL0_STEP_WRITE:
        N = 0;
        if (!RkgDispVop2OvlApply(Disp, RKG_DISP_PORT1, Plan.NewPortSel, Plan.NewLayerSel, G, &N)) {
          Count = InterlockedIncrement(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_WRITE]);
          if (Count == 1) {
            GpuLog('W', "disp.vop2: cluster0 move (%s, to %s) failed at the port mux step: ovl_port_sel 0x%08lx -> 0x%08lx "
                   "did not read back 0x%08lx; the layer order follows the written values (0x%08lx) and no cluster0 window "
                   "is written", Where, (ToVp0 != FALSE) ? "vp0" : "the second port", (ULONG)In.PortSel,
                   (ULONG)Plan.NewPortSel, (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL),
                   (ULONG)Plan.NewLayerSel);
          }
          // port mux 已经写进硬件（读回不符或超时）：记录跟着读回值走，别让 CLUSTER0 的归属停在旧值
          RkgDispCluster0MoveRecordOwner(Disp);
          return FALSE;
        }
        for (K = 0; K < N && K < (ULONG)(2u + RKG_DISP_MIX_ALPHA_REGS); K++) {
          GName[K] = (G[K].Off == RKG_DISP_VOP2_OVL_CTRL) ? "ovl_ctrl" : "ovl_layer_sel";
        }
        break;
      case RKG_DISP_CL0_STEP_ORDER:
        MixCount = 0;
        if (Plan.MixWrites != 0u && N < (ULONG)(2u + RKG_DISP_MIX_ALPHA_REGS)) {
          MixCount = RkgDispCalcMpoMixerWrites(Plan.MixAlphaOff, 0u, &G[N], RKG_DISP_MIX_ALPHA_REGS);
          for (K = 0; K < MixCount; K++) {
            GName[N + K] = "layer 1 mixer alpha";
          }
          N += MixCount;
        }
        (VOID)RkgDispVop2Settle(Disp, RKG_DISP_PORT1, G, N, RKG_DISP_SETTLE_LOG, 0u, "cluster0 move", GName, &Settle);
        // 写完再按硬件读回两个共享寄存器：两笔都等于目标值才算搬成。
        RbPort = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
        RbLayer = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
        if (!Settle.Ok || RbPort != Plan.NewPortSel || RbLayer != Plan.NewLayerSel) {
          Disp->Vop2Io.OvlValid &= ~3u;
          Count = InterlockedIncrement(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_ORDER]);
          if (Count == 1) {
            GpuLog('W', "disp.vop2: cluster0 move (%s, to %s) failed at the layer order step: ovl_layer_sel 0x%08lx -> "
                   "0x%08lx read back 0x%08lx, ovl_port_sel 0x%08lx -> 0x%08lx read back 0x%08lx, cfg_done %s (polls %lu "
                   "%lu ms); the record of both registers is dropped and no cluster0 window is written", Where,
                   (ToVp0 != FALSE) ? "vp0" : "the second port", (ULONG)In.LayerSel, (ULONG)Plan.NewLayerSel,
                   (ULONG)RbLayer, (ULONG)In.PortSel, (ULONG)Plan.NewPortSel, (ULONG)RbPort,
                   Settle.Ok ? "confirmed" : "TIMEOUT", Settle.Polls, Settle.ElapsedMs);
          }
          // 两个共享寄存器可能已经写进去（层序没提交或读回不符）：记录按读回值写
          RkgDispCluster0MoveRecordOwner(Disp);
          return FALSE;
        }
        break;
      case RKG_DISP_CL0_STEP_ENABLE:
        RkgDispMpoPoolEnable(Disp, RKG_DISP_PORT1);
        // 池把 CLUSTER0 认成第二个口的叠加窗口时才记了启用记录；没记上说明池这条布局报不出它（原因行由池自己写）。
        if (Disp->Plane.MpoOverlayOn[RKG_DISP_PORT1][0] == 0 ||
            (uint32_t)Disp->Plane.MpoOverlayWin[RKG_DISP_PORT1][0] != RKG_DISP_WIN_CLUSTER0) {
          Count = InterlockedIncrement(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_ENABLE]);
          if (Count == 1) {
            GpuLog('W', "disp.vop2: cluster0 move (%s, to %s): the pool did not take cluster0 as an overlay window of the "
                   "second port (port 1 slot 0 record on %lu window %lu, cluster0 %lu); the owner and the layer order are "
                   "written, the window stays closed until a flip opens it", Where,
                   (ToVp0 != FALSE) ? "vp0" : "the second port",
                   (ULONG)Disp->Plane.MpoOverlayOn[RKG_DISP_PORT1][0], (ULONG)Disp->Plane.MpoOverlayWin[RKG_DISP_PORT1][0],
                   (ULONG)RKG_DISP_WIN_CLUSTER0);
          }
        }
        break;
      default:
        break;
    }
  }
  Disp->Desk.Cl0Vp = RkgDispCalcLayerWinOwner(RbPort, RKG_DISP_WIN_CLUSTER0);
  GpuLog('I', "disp.vop2: cluster0 moved (%s, to %s): ovl_layer_sel 0x%08lx -> 0x%08lx (readback 0x%08lx), ovl_port_sel "
         "0x%08lx -> 0x%08lx (readback 0x%08lx), cluster0 belongs to vp %lu, second port layer 1 closed %lu, layer 1 mixer "
         "written %lu (%lu write(s) in the group)", Where, (ToVp0 != FALSE) ? "vp0" : "the second port",
         (ULONG)In.LayerSel, (ULONG)Plan.NewLayerSel, (ULONG)RbLayer, (ULONG)In.PortSel, (ULONG)Plan.NewPortSel,
         (ULONG)RbPort, (ULONG)Disp->Desk.Cl0Vp, (ULONG)((Closed && Plan.Layer1Closed != 0u) ? 1u : 0u),
         (ULONG)Plan.MixWrites, (ULONG)N);
  // 池与层的数目跟着两个共享寄存器的现值变：按新的两笔再写一行每个口的结论（格式同启动那一行），切片按它判。
  RkgDispMpoPoolLogPorts(Disp);
  return TRUE;
}

// 绑一个窗口到本口的扫描缓冲。PASSIVE，调用者持 Disp->Lock。参数与前置不合格时零写入、
// 状态不变（FALSE）。写过窗口之后失败（提交未确认或读回不一致）时不回滚：窗口留给 Unbind 收口，
// 与 display/vop2.c 的做法相同——VOP2 可能还在读这块缓冲。
// 几何与 pre-scan 的行同步宽度按 Mode（EDID 模式）取；端口要先点亮（时序与接口位已写），
// 否则写窗口只是往一个没有时序的口塞图层。
// 窗口的行距取 Pitch（要扫的那块缓冲的行距），不按宽 × 4 推：系统给主表面的行距按 256 字节
// 取整，宽不是 64 的倍数时两者不等，按宽 × 4 写 VIR 整屏斜。
// GeomIn 非空时按调用方给的窗口几何（源宽高、源行距、本口有效区与缩放计划）写窗口；
// 为空时按 Mode 造 1:1 的几何（旧入口的行为）。两个入口都走这里。
// BufW/BufH 是这块缓冲的宽高（第二个口取窗口几何的源宽高，即源提交的模式）。
// 本口当前布局是 AFBC 时，缓冲宽高等于新几何才按 AFBC 表打开；不等时零写入、等下一帧并写原因。
#define RKG_DISP_LAYER_GROUP_MAX  (2u + RKG_DISP_MPO_CL_AFBC_WRITES + RKG_DISP_MIX_ALPHA_REGS + RKG_DISP_MPO_MIX_COUNT + 2u)
static BOOLEAN
RkgDispLayerBindCommon (_Inout_ PRKG_DISP Disp, _In_ ULONG Window, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ ULONG Len,
                        _In_ ULONG BufPitch, _In_opt_ const RKG_DISP_EDID_MODE *Mode,
                        _In_opt_ const RKG_DISP_WIN_GEOM *GeomIn, _In_ uint32_t BufW, _In_ uint32_t BufH)
{
  RKG_DISP_LAYER_BIND  Bind;
  RKG_DISP_LAYER_PLAN  Plan;
  RKG_DISP_LAYER_WIN   Win;
  RKG_DISP_WRITE_WHY   TWhy;
  RKG_DISP_WIN_GEOM    Geom;                               // 窗口几何：1:1，见下
  RKG_DISP_WIN_WRITE   W[RKG_DISP_MPO_CL_AFBC_WRITES];    // Esmart 11 笔、Cluster 13 笔、AFBC 20 笔，按大的留
  RKG_DISP_WIN_WRITE   Mx[RKG_DISP_MIX_ALPHA_REGS + RKG_DISP_MPO_MIX_COUNT];   // 桌面混合器四笔（不透明）与 Cluster 混合级四笔
  RKG_DISP_WIN_WRITE   G[RKG_DISP_LAYER_GROUP_MAX];      // 写组：层序、窗口写表、混合器、bg_dly 与 pre-scan
  PCSTR                GName[RKG_DISP_LAYER_GROUP_MAX];
  RKG_DISP_VOP2_SETTLE Settle;
  const PCSTR         *Names;
  uint32_t             Width = 0;
  uint32_t             Height = 0;
  uint32_t             Pitch = 0;
  uint32_t             HsyncLen = 0;
  uint32_t             Span = 0;
  uint32_t             Count;
  uint32_t             MxCount = 0;
  uint32_t             I;
  uint32_t             DeskMixRet = RKG_DISP_MIXER_REJ_PARAM;
  uint32_t             PdCtrl;
  uint32_t             Status0;
  uint32_t             Ctrl;
  uint32_t             EnOff;
  uint32_t             Power;
  uint32_t             Format;
  uint32_t             PortSel;
  uint32_t             LayerSel;
  uint32_t             OwnerBefore;
  uint32_t             PlanRet;
  uint32_t             YuvEnc;
  uint32_t             YuvCsc;
  uint32_t             CurState;
  uint32_t             CurLayout;
  uint32_t             CurFormat;
  uint32_t             OpenHow;
  uint32_t             WidthEqual;
  uint32_t             HeightEqual;
  BOOLEAN              UseAfbc = FALSE;
  RKG_DISP_MIXER       DeskMix = { 0 };
  ULONG                N = 0;
  ULONG                Bad;
  BOOLEAN              IsCluster;
  BOOLEAN              Ok;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected (vop2 window not mapped); no writes");
    return FALSE;
  }
  if (Port != RKG_DISP_PORT1) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected: port %lu window %lu (the desktop bind takes port 1 only; the "
           "cursor layers bind through the cursor path); no writes", Port, Window);
    return FALSE;
  }
  // 桌面窗口按记录选。调用方（RkgDispPort1Bind 与各解绑点）仍传本口固定的桌面窗口 ESMART0；
  // DeskCluster bit1 = 1 时记录是 CLUSTER1，绑定换到它。只改写"请求 = 本口缺省桌面"这一种，其余原样返回。
  Window = RkgDispCalcBindWindow(Port, Window, RkgDispVop2DeskWin(Disp, Port));
  if (!RkgDispVpLit(Disp, Port)) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected: port %lu window %lu (port 1 is not lit yet, light it up "
           "first); no writes", Port, Window);
    return FALSE;
  }
  // 窗口的转换位按本口实际在出的线路编码写（Wire.Port[] 是唯一的记录，与 VP 输出、叠加窗口同一份），并在写表的 CTRL0 里。
  YuvEnc = RkgDispWireEncodingNow(Disp, Port);
  YuvCsc = RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace);
  if (RkgDispCalcLayerWindow(Window, &Win) == 0) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected: window %lu does not exist (rk3588 has 0..3 and 6..9); "
           "no writes", Window);
    return FALSE;
  }
  // 几何与 pre-scan 的行同步宽度按模式取、行距按缓冲取：模式或行距不可用时一笔都不写（半组窗口比不写更糟）。
  // GeomIn 为空时按 1:1 的几何（源宽高与本口有效区相同）；GeomIn 非空时按它（源与目标尺寸可以不同），Mode 只用来取
  // pre-scan 的行同步宽度。
  if (Mode == NULL || Mode->HDisplay == 0u || Mode->VDisplay == 0u || Mode->HSyncEnd <= Mode->HSyncStart) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected: window %lu mode is not usable (need hdisplay, vdisplay and "
           "hsync width); no writes", Window);
    return FALSE;
  }
  if (GeomIn != NULL) {
    Geom = *GeomIn;
    Width = (uint32_t)Mode->HDisplay;
    Height = (uint32_t)Mode->VDisplay;
    Pitch = Geom.Pitch;
    HsyncLen = (uint32_t)Mode->HSyncEnd - (uint32_t)Mode->HSyncStart;
    if (Geom.Plan.Result != RKG_DISP_SCALE_OK || Geom.SrcW == 0u || Geom.SrcH == 0u ||
        Geom.DstW != Width || Geom.DstH != Height || RkgDispCalcLayerGeom(&Geom, &Span) == 0u) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected: window %lu geometry src %lux%lu dst %lux%lu does not fit "
             "the mode %lux%lu or the scale plan is rejected; no writes", Window, (ULONG)Geom.SrcW, (ULONG)Geom.SrcH,
             (ULONG)Geom.DstW, (ULONG)Geom.DstH, Width, Height);
      return FALSE;
    }
  } else if (RkgDispCalcLayerGeomPitch(Mode, (uint32_t)BufPitch, &Width, &Height, &Pitch, &HsyncLen, &Span) == 0) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected: window %lu mode or buffer pitch %lu is not usable (need "
           "hdisplay, vdisplay and hsync width; pitch >= width x 4, a multiple of 4, within the 16-bit vir in words; "
           "span < 4 GiB); no writes", Window, BufPitch);
    return FALSE;
  } else {
    RkgDispCalcGeomIdentity(Width, Height, Pitch, &Geom);
  }
  if (Pa == 0 || Pa >= RKG_DISP_PA_MAX || (Pa & RKG_DISP_PA_PAGE_MASK) != 0 || (ULONG64)Len < (ULONG64)Span ||
      Pa + (ULONG64)Len > RKG_DISP_PA_MAX) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind rejected: window %lu pa 0x%016llx len %lu (need pa != 0, "
           "pa + len <= 4 GiB, page aligned, len >= %lu for this mode); no writes", Window, (ULONGLONG)Pa, Len,
           (ULONG)Span);
    return FALSE;
  }
  IsCluster = RkgDispVop2WinIsCluster(Window);

  // 本口当前布局是 AFBC 时，只有缓冲宽高等于新几何的源宽高才按 AFBC 表打开；不等时零写入、等下一帧。
  // 绑定与换窗的 AFBC 打开计划仍按整幅处理，要比的是缓冲与窗口取数的源（Geom.SrcW/SrcH），不是本口有效区：
  // 带缩放时两者不同，缓冲仍是整幅的源。当前布局是线性（含未记录 0）时按线性表打开。第二个口的缓冲宽高由
  // RkgDispPort1Bind 传源提交的模式；别的调用方传 0 时按"不知道"处理，AFBC 下一律等下一帧。
  CurState = (uint32_t)InterlockedCompareExchange(&Disp->Desk.DeskState[Port], 0, 0);
  CurLayout = RKG_DISP_DESK_LAYFMT_LAYOUT(CurState);
  CurFormat = RKG_DISP_DESK_LAYFMT_FORMAT(CurState);
  WidthEqual = (BufW != 0u && BufW == Geom.SrcW) ? 1u : 0u;
  HeightEqual = (BufH != 0u && BufH == Geom.SrcH) ? 1u : 0u;
  OpenHow = RkgDispCalcDeskOpenPlan(CurLayout, WidthEqual, HeightEqual, (uint32_t)Port);
  if (OpenHow == RKG_DISP_DESK_OPEN_HOLD || (OpenHow == RKG_DISP_DESK_OPEN_AFBC && !IsCluster)) {
    LONG Nth = InterlockedIncrement(&RkgDispBindHoldSeq[Port]);

    GpuLog((Nth <= RKG_DISP_VOP2_REJECT_LOG_FIRST || (Nth % 256) == 0) ? 'W' : 'D',
           RKG_DISP_LOG_VOP2 " layer bind held (window %lu port %lu #%ld): the desktop layout is afbc but the buffer "
           "%lux%lu does not match the source %lux%lu of the new geometry or the window is not a cluster window; the "
           "layer is not opened, waiting for the next frame; no writes", Window, Port, Nth, BufW, BufH,
           (ULONG)Geom.SrcW, (ULONG)Geom.SrcH);
    return FALSE;
  }

  // 只读核对（零写入，display/vop2.c:1399-1442 的同一组）：电源域已开、这个窗口还没被打开。
  // Esmart 判 PD_ESMART（SYS_PD_CTRL bit7 与 SYS_STATUS0 bit15）；Cluster 判 SYS_STATUS0 的 CLUSTER0～3 四位
  // （RkgDispCalcMpoClusterPower，有一位不是 0 就不开并写是父域还是本域），驱动不写 SYS_PD_CTRL。
  // Cluster 的使能位在 WIN_CTRL0（块内 +0x00），不在 REGION0_CTRL（+0x10，那是 MST）。
  PdCtrl  = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL);
  Status0 = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
  EnOff   = Win.Offset + (IsCluster ? RKG_DISP_MPO_CL_CTRL0_OFF : RKG_DISP_WIN_REGION0_CTRL_OFF);
  Ctrl    = RkgDispVop2ReadReg(Disp, EnOff);
  Power   = RKG_DISP_MPO_CL_PD_OK;
  if (IsCluster) {
    Power = RkgDispCalcMpoClusterPower(Window, Status0);
    GpuLog('I', RKG_DISP_LOG_VOP2 " layer: window %lu (offset 0x%04lx) before: win_ctrl0 0x%08lx (win_en %lu), "
           "sys_status0 0x%08lx (cluster power %s)",
           Window, (ULONG)Win.Offset, (ULONG)Ctrl, (ULONG)(Ctrl & RKG_DISP_LAYER_WIN_EN),
           (ULONG)Status0, RkgDispCalcMpoClPowerName(Power));
    if (Power != RKG_DISP_MPO_CL_PD_OK) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind SKIP (window %lu): cluster power domain off (%s), not powering it "
             "on; no writes", Window, RkgDispCalcMpoClPowerName(Power));
      return FALSE;
    }
  } else {
    GpuLog('I', RKG_DISP_LOG_VOP2 " layer: window %lu (offset 0x%04lx) before: region0_ctrl 0x%08lx (win_en %lu), "
           "sys_pd_ctrl 0x%08lx (esmart pd_en bit7 = %lu, 0 = on), sys_status0 0x%08lx (pd bit15 = %lu, 0 = on)",
           Window, (ULONG)Win.Offset, (ULONG)Ctrl, (ULONG)(Ctrl & RKG_DISP_LAYER_WIN_EN),
           (ULONG)PdCtrl, (ULONG)((PdCtrl >> RKG_DISP_VOP2_SYS_PD_EN_BIT) & 1u),
           (ULONG)Status0, (ULONG)((Status0 >> RKG_DISP_VOP2_ESMART_PD_STATUS_BIT) & 1u));
    if (((PdCtrl >> RKG_DISP_VOP2_SYS_PD_EN_BIT) & 1u) != 0 ||
        ((Status0 >> RKG_DISP_VOP2_ESMART_PD_STATUS_BIT) & 1u) != 0) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind SKIP (window %lu): esmart power domain off, not powering it on; "
             "no writes", Window);
      return FALSE;
    }
  }
  if ((Ctrl & RKG_DISP_LAYER_WIN_EN) != 0) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind SKIP (window %lu): already enabled by someone else; no writes",
           Window);
    return FALSE;
  }

  // 写表（RkgDispVop2WinTable，与每帧翻页的桌面整张表、第一个口换窗同一个函数）：Esmart 11 笔；Cluster 桌面按本口当前
  // 布局选表——线性 13 笔、AFBC 20 笔（只在缓冲宽高等于几何的源宽高时用，格式按记录，未记录时 ARGB8888）。线性表的
  // 格式固定 ARGB8888。几何取上面核过的窗口几何。
  UseAfbc = (OpenHow == RKG_DISP_DESK_OPEN_AFBC) ? TRUE : FALSE;
  Format = (UseAfbc && CurFormat != 0u) ? CurFormat : RKG_DISP_FMT_A8R8G8B8;
  Count = RkgDispVop2WinTable(Disp, Window, &Geom, UseAfbc ? RKG_DISP_LAYOUT_AFBC : RKG_DISP_LAYOUT_LINEAR, Format, BufW,
                              BufH, Pa, NULL, W, RKG_DISP_MPO_CL_AFBC_WRITES, &TWhy);
  if (Count == 0u) {
    RkgDispVop2WinTableWhyLog("layer bind SKIP", Window, &TWhy);
    return FALSE;
  }
  Names = (Count == RKG_DISP_MPO_CL_AFBC_WRITES) ? RkgDispClAfbcWriteName
          : ((Count == RKG_DISP_MPO_CL_WRITES) ? RkgDispClWriteName : RkgDispLayerWriteName);
  // 线路格式的转换位并进写表的 CTRL0 一笔：整张表连 R2Y 与 CSC 一起写，RGB 时清 R2Y（Cluster 也清 CSC）。
  (VOID)RkgDispCalcWinTableYuv(W, Count, (uint32_t)Window, YuvEnc, YuvCsc);
  // 喂本口的源不可见时桌面窗口照绑、使能位写 0（系统置回可见时由可见性入口打开）。
  if ((uint32_t)Window == RkgDispVop2DeskWin(Disp, Port) && RkgDispPortHidden(Disp, Port) &&
      RkgDispCalcWinTableHide(W, Count, (uint32_t)Window) != 0u) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " layer: window %lu port %lu is bound closed: source %lu is not visible", Window, Port,
           Disp->Tgt[Port].Feed);
  }

  // 槽与共享寄存器：以两个寄存器最后写入的值为底算，只改本口的那几位。
  PortSel  = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  Bind.PortSel = PortSel;
  Bind.LayerSel = LayerSel;
  Bind.Port = (uint32_t)Port;
  Bind.Window = (uint32_t)Window;
  Bind.HDisplay = Width;                          // pre-scan 用模式的有效宽与行同步宽度
  Bind.HSyncLen = HsyncLen;
  PlanRet = RkgDispCalcLayerPlan(&Bind, &Plan);
  if (PlanRet != RKG_DISP_LAYER_OK) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind SKIP (window %lu port %lu): layer plan rejected (%lu); "
           "shared registers not changed, no writes", Window, Port, (ULONG)PlanRet);
    return FALSE;
  }
  OwnerBefore = RkgDispCalcLayerOwner(PortSel, Win.PortOffset);
  GpuLog('I', RKG_DISP_LOG_VOP2 " layer: window %lu port %lu plan: ovl_port_sel 0x%08lx (port mux %lu -> %lu), "
         "vp %lu mixer slots %lu..%lu, slot %lu, ovl_layer_sel 0x%08lx -> 0x%08lx, owner [%lu:%lu] %lu -> %lu; "
         "bg_ovl_dly %lu, bg_dly %lu, pre_scan 0x%08lx; mode %lux%lu pitch %lu hsync %lu span %lu",
         Window, Port, (ULONG)PortSel, (ULONG)Plan.PortMux, (ULONG)Plan.NewMux, (ULONG)Plan.Vp,
         (ULONG)Plan.FirstSlot, (ULONG)Plan.LastSlot, (ULONG)Plan.Slot, (ULONG)LayerSel, (ULONG)Plan.NewLayerSel,
         (ULONG)(Plan.OwnerShift + 1u), (ULONG)Plan.OwnerShift, (ULONG)OwnerBefore, (ULONG)Plan.OwnerValue,
         (ULONG)Plan.BgOvlDly, (ULONG)Plan.BgDly, (ULONG)Plan.PreScan, (ULONG)Width, (ULONG)Height, (ULONG)Pitch,
         (ULONG)HsyncLen, (ULONG)Span);

  // 层序：本口的桌面窗口按多平面叠加的上下次序写定（自上而下光标 ESMART1、桌面、层 1 的叠加窗口），与窗口同一笔提交。
  // CLUSTER1 桌面时它与 ESMART0 对调槽 1 与槽 2；ESMART0 桌面时状态 A 的层序原样可用。层序在绑桌面时写定，不随叠加层
  // 开关或每帧翻页改写（OVL_LAYER_SEL 两个口共用）。算不出来时沿用上面的计划，写一行 W：池按层序现值判，判不过时少报
  // 叠加平面。
  if ((uint32_t)Window == RkgDispVop2DeskWin(Disp, Port)) {
    RKG_DISP_MPO_ORDER_IN Oi;
    RKG_DISP_MPO_ORDER    Ord;

    RtlZeroMemory(&Oi, sizeof(Oi));
    Oi.LayerSel = Plan.NewLayerSel;
    Oi.PortSel = Plan.NewPortSel;
    Oi.Port = (uint32_t)Port;
    Oi.DeskWin = (uint32_t)Window;
    if (RkgDispCalcMpoLayerOrder(&Oi, &Ord) == RKG_DISP_MPO_ORD_OK) {
      GpuLog('I', RKG_DISP_LOG_VOP2 " layer: port %lu layer order top to bottom %s slot %lu, %s slot %lu, %s slot %lu "
             "(cursor, desktop, layer 1); ovl_layer_sel 0x%08lx -> 0x%08lx", Port, RkgDispCalcMpoWinLabel(Ord.Win[0]),
             (ULONG)Ord.Slot[0], RkgDispCalcMpoWinLabel(Ord.Win[1]), (ULONG)Ord.Slot[1],
             RkgDispCalcMpoWinLabel(Ord.Win[2]), (ULONG)Ord.Slot[2], (ULONG)Plan.NewLayerSel, (ULONG)Ord.NewLayerSel);
      Plan.NewLayerSel = Ord.NewLayerSel;
    } else {
      GpuLog('W', RKG_DISP_LOG_VOP2 " layer: port %lu layer order not written: %s (window %lu, ovl_layer_sel 0x%08lx, "
             "ovl_port_sel 0x%08lx); the pool reports fewer planes if the overlay window is not below the desktop", Port,
             RkgDispCalcMpoLayerOrderName(Ord.Result), (ULONG)Ord.BadWin, (ULONG)Plan.NewLayerSel,
             (ULONG)Plan.NewPortSel);
    }
  }

  // 桌面窗口所在混合器的四个 Alpha 写成不透明：桌面之上的叠加窗口改到了桌面之下，桌面的混合器决定它盖不盖住下层；
  // 多平面翻页按层 0 的混合再改写它。桌面在本口首槽（zpos 0）时不经混合器，一笔不写；槽表推不出混合器时层序不是可用的
  // 样子，一笔都不写。Cluster 桌面另写它自己的混合级（照 Linux vop2_setup_cluster_alpha）。
  {
    DeskMixRet = RkgDispCalcMixer(Plan.NewPortSel, Plan.NewLayerSel, Plan.Vp, Win.LayerSelId, &DeskMix);
    if (DeskMixRet == RKG_DISP_MIXER_OK) {
      MxCount = RkgDispCalcMpoMixerWrites(DeskMix.AlphaOff, 0u, Mx, RKG_DISP_MIX_ALPHA_REGS);
      if (MxCount != RKG_DISP_MIX_ALPHA_REGS) {
        GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind SKIP (window %lu): the desktop mixer write table failed "
               "(mixer %lu at 0x%03lx); no writes", Window, (ULONG)DeskMix.Mixer, (ULONG)DeskMix.AlphaOff);
        return FALSE;
      }
    } else if (DeskMixRet != RKG_DISP_MIXER_REJ_BOTTOM) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " layer bind SKIP (window %lu): the slot table gives no mixer for the desktop "
             "(%s); no writes", Window, RkgDispCalcMixerName(DeskMixRet));
      return FALSE;
    }
    if (IsCluster) {
      MxCount += RkgDispCalcMpoClusterMixWrites((uint32_t)Window, &Mx[MxCount], RKG_DISP_MPO_MIX_COUNT);
    }
  }

  // 写组 0：层序与归属（OVL_CTRL 的生效端口、port mux 先生效），OVL_LAYER_SEL 排在组首。
  (VOID)RkgDispVop2OvlApply(Disp, Port, Plan.NewPortSel, Plan.NewLayerSel, G, &N);
  for (I = 0; I < N; I++) {
    GName[I] = (G[I].Off == RKG_DISP_VOP2_OVL_CTRL) ? "ovl_ctrl" : "ovl_layer_sel";
  }
  // 写组 1：窗口自己的寄存器（顺序见 RkgDispCalcLayerWindowWrites，Cluster 见 RkgDispCalcMpoClusterOpenWrites）。
  for (I = 0; I < Count; I++) {
    G[N] = W[I];
    GName[N] = Names[I];
    N++;
  }
  // 写组 2：桌面混合器的四个 Alpha（不透明）与 Cluster 桌面自己的混合级。
  for (I = 0; I < MxCount; I++) {
    G[N] = Mx[I];
    GName[N] = (Mx[I].Off < RKG_DISP_MIX_ALPHA_BASE) ? "cluster mix alpha" : "mixer alpha";
    N++;
  }
  // 写组 3：bg_dly 与 pre-scan 按新的 port mux 重算。BG_MIX_CTRL 只动 [31:24]，PRE_SCAN_HTIMING 整字写。
  G[N].Off = RKG_DISP_VOP2_VP_BG_MIX(Plan.Vp);
  G[N].Mask = RKG_DISP_VOP2_BG_MIX_DLY_MASK;
  G[N].Val = (Plan.BgDly & 0xFFu) << RKG_DISP_VOP2_BG_MIX_DLY_SHIFT;
  GName[N] = "bg_mix_ctrl bg_dly";
  N++;
  G[N].Off = RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Plan.Vp);
  G[N].Mask = RKG_DISP_LAYER_ANY;
  G[N].Val = Plan.PreScan;
  GName[N] = "pre_scan_htiming";
  N++;

  // 从写组起，撤回就要先把窗口关掉；写入前的 REGION0_CTRL 留给 Unbind 写回。
  Disp->Desk.LayerEntry.Window = (uint32_t)Window;
  Disp->Desk.LayerEntry.Port = (uint32_t)Port;
  Disp->Desk.LayerEntry.EntryCtrl = Ctrl;
  Disp->Desk.LayerEntry.On = TRUE;

  GpuLog('I', RKG_DISP_LOG_VOP2 " layer: writing window %lu (%lu regs in one write group with cfg_done, %s conversion)",
         Window, N, RkgDispCalcYuvName(YuvEnc));
  // 写、提交、等、读回：影子寄存器的读回要在提交确认之后才有意义，没确认时只记日志。
  (VOID)RkgDispVop2Settle(Disp, Port, G, N, RKG_DISP_SETTLE_LOG | RKG_DISP_SETTLE_CHECK, 0u, "layer", GName, &Settle);
  Ok = Settle.Ok;
  Bad = Settle.Bad;
  GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_VOP2 " layer: window %lu cfg_done %s (polls %lu %lu ms), cfg_done 0x%08lx",
         Window, Ok ? "confirmed" : "TIMEOUT", Settle.Polls, Settle.ElapsedMs, Settle.CfgDone);
  GpuLog((Ok && Bad == 0u) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " layer: window %lu bound to port %lu pa 0x%08x len %lu "
         "(%s)", Window, Port, (ULONG)(uint32_t)Pa, Len,
         !Ok ? "commit timeout" : ((Bad == 0u) ? "writes and readback match" : "readback mismatch"));
  // 桌面绑上之后启用本口的叠加窗口（写两个读通道号、总线号与窗口延迟，一笔提交）。池报不出两个平面、
  // 开关 Mpo 为 0 时是空操作，不写寄存器、不记日志。
  RkgDispMpoPoolEnable(Disp, RKG_DISP_PORT1);
  // 绑的是本口桌面窗口时，窗口按这次写的表重开。按 AFBC 表打开时记录"AFBC、记录的格式"；
  // 线性打开（Esmart 11 笔、Cluster 13 笔都写 ARGB8888）记录"线性、ARGB8888"（21），不记 0（未记录）。
  // 同时记下这次写窗口用的窗口几何：翻页之后写整张表时按它填源矩形、目标矩形与缩放。
  if (Ok && (uint32_t)Window == RkgDispVop2DeskWin(Disp, Port)) {
    InterlockedExchange(&Disp->Desk.DeskState[Port],
                        UseAfbc ? RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_AFBC, Format)
                                : RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888));
    RkgDispDeskGeomPublish(Disp, Port, &Geom);
  }
  // 桌面窗口提交确认之后绑本口的光标图层（本口最上层），再按喂这个口的源当前的形状与位置把光标窗口写一遍。
  // 放在几何记录之后：光标的位置按刚记下的桌面几何换算。开关 HwCursor 为 0 或没有光标缓冲时是空操作；核对不过时
  // 一笔不写，接着这个口的源改由系统画软件光标。
  if (Ok && Bad == 0u && RkgDispCursorLayerBind(Disp, Port)) {
    RkgDispCursorPortRefresh(Disp, Port);
  }
  return (BOOLEAN)(Ok && Bad == 0u);
}

// 按窗口几何绑定。行距取几何的 Pitch；Mode 只用来取 pre-scan 的行同步宽度。
// 缓冲宽高取几何的源宽高（第二个口是源提交的模式），AFBC 布局下据此判能否按 AFBC 表打开。
BOOLEAN
RkgDispLayerBindGeom (_Inout_ PRKG_DISP Disp, _In_ ULONG Window, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ ULONG Len,
                      _In_opt_ const RKG_DISP_EDID_MODE *Mode, _In_ const RKG_DISP_WIN_GEOM *Geom)
{
  if (Geom == NULL) {
    uint32_t BufW = (Mode != NULL) ? (uint32_t)Mode->HDisplay : 0u;
    uint32_t BufH = (Mode != NULL) ? (uint32_t)Mode->VDisplay : 0u;

    return RkgDispLayerBindCommon(Disp, Window, Port, Pa, Len, 0u, Mode, NULL, BufW, BufH);
  }
  return RkgDispLayerBindCommon(Disp, Window, Port, Pa, Len, Geom->Pitch, Mode, Geom, Geom->SrcW, Geom->SrcH);
}

// 关掉一个绑过的窗口：只把写入前的 REGION0_CTRL 的 WIN_EN 与格式位写回，再提交。槽与 port mux 不动——
// 回收一个槽要连带挪后面口的槽区间，重复绑定同一个窗口时那两笔本来就是同值。
// 可重复调：没绑过或是别的（窗口, 端口）时是空操作。PASSIVE，调用者持 Disp->Lock。
VOID
RkgDispLayerUnbind (_Inout_ PRKG_DISP Disp, _In_ ULONG Window, _In_ ULONG Port)
{
  RKG_DISP_LAYER_WIN Win;
  RKG_DISP_WIN_WRITE ClW[2];
  RKG_DISP_WIN_WRITE EsW;
  uint32_t           ClOld[2];
  uint32_t           ClNew[2];
  uint32_t           CloseN;
  uint32_t           Off;
  uint32_t           Ctrl;
  uint32_t           Mask;
  uint32_t           Wrote;
  uint32_t           Rb;
  uint32_t           Rb0;
  uint32_t           Rb1;
  uint32_t           I;
  ULONG              Polls = 0;
  ULONG              ElapsedMs = 0;
  RKG_DISP_VOP2_SETTLE S;
  BOOLEAN            Ok;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;                                   // 没有映射：一笔都不写
  }
  if (Port != RKG_DISP_PORT1) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " layer unbind rejected: port %lu window %lu (the desktop bind takes port 1 only); no "
           "writes", Port, Window);
    return;
  }
  // 先撤回本口的光标图层（最上面一层），再撤叠加窗口与桌面窗口。没绑时是空操作。
  RkgDispCursorLayerUnbind(Disp, RKG_DISP_PORT1);
  // 桌面解绑、关输出与停设备都走这里。先关本口的叠加窗口并写回两个读通道号，
  // 再关桌面窗口：窗口关着时改它的读通道号不会错乱，而与桌面同一条总线上的两个窗口不能同号。
  RkgDispMpoPoolDisable(Disp, RKG_DISP_PORT1);
  // 与绑定同一个选择（RkgDispCalcBindWindow）——调用方仍传 ESMART0，记录是 CLUSTER1 时关的是它，
  // 否则绑定过的窗口在这里对不上号，谁也关不掉。
  Window = RkgDispCalcBindWindow(Port, Window, RkgDispVop2DeskWin(Disp, Port));
  if (RkgDispCalcLayerWindow(Window, &Win) == 0 ||
      !Disp->Desk.LayerEntry.On || Disp->Desk.LayerEntry.Window != (uint32_t)Window ||
      Disp->Desk.LayerEntry.Port != (uint32_t)Port) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " layer unbind (window %lu port %lu): not bound, nothing to do", Window, Port);
    return;
  }

  if (RkgDispVop2WinIsCluster(Window)) {
    // Cluster 桌面：关窗的两笔（WIN_CTRL0 与 CLUSTER_CTRL 的 bit0 清 0，格式、行缓冲与总线号是共享位不动）。
    // 混合器与槽、port mux 不写：下一次绑定重写混合器，槽与 mux 是共享的层序，撤回按"只关窗口"的口径。
    CloseN = RkgDispCalcMpoClusterCloseWrites(Window, ClW, 2u);
    if (CloseN != 2u) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " layer unbind (window %lu port %lu): no close table for this window, "
             "it stays as it is", Window, Port);
      return;
    }
    for (I = 0; I < CloseN; I++) {
      ClOld[I] = RkgDispVop2ReadCached(Disp, ClW[I].Off);
      ClNew[I] = (ClOld[I] & ~ClW[I].Mask) | (ClW[I].Val & ClW[I].Mask);
      GpuLog('I', RKG_DISP_LOG_VOP2 " layer: %s @0x%04lx: 0x%08lx -> write 0x%08lx (mask 0x%08lx)",
             (I == 0) ? "ctrl0 win_en" : "cluster_ctrl en", (ULONG)ClW[I].Off, (ULONG)ClOld[I], (ULONG)ClNew[I],
             (ULONG)ClW[I].Mask);
    }
    // 关窗两笔与本口 CFG_DONE 在中断同步里整笔做，与 DIRQL 的翻页串行
    (VOID)RkgDispVop2Settle(Disp, Port, ClW, CloseN, 0u, 0u, NULL, NULL, &S);
    Ok = S.Ok;
    Polls = S.Polls;
    ElapsedMs = S.ElapsedMs;
    Rb0 =RkgDispVop2ReadReg(Disp, ClW[0].Off);
    Rb1 = RkgDispVop2ReadReg(Disp, ClW[1].Off);
    GpuLog((Ok && (Rb0 & RKG_DISP_LAYER_WIN_EN) == 0) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " layer unbind (window %lu "
           "port %lu): win_ctrl0 0x%08lx -> 0x%08lx, cluster_ctrl 0x%08lx -> 0x%08lx, commit %s (polls %lu %lu ms), "
           "readback win_ctrl0 0x%08lx (win_en %lu), cluster_ctrl 0x%08lx; slots, port mux and the mixer are kept",
           Window, Port, (ULONG)ClOld[0], (ULONG)ClNew[0], (ULONG)ClOld[1], (ULONG)ClNew[1],
           Ok ? "confirmed" : "TIMEOUT", Polls, ElapsedMs, (ULONG)Rb0, (ULONG)(Rb0 & RKG_DISP_LAYER_WIN_EN),
           (ULONG)Rb1);
    Disp->Desk.LayerEntry.On = FALSE;             // 窗口已关：再调一次就是空操作
    return;
  }

  // 只改 WIN_EN 与格式位：同一个寄存器里还有 CSC、GT2/GT4 一类别的配置，读改写。
  Off = Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Mask = RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_FMT_MASK;
  Ctrl = RkgDispVop2ReadCached(Disp, Off);
  Wrote = (Ctrl & ~Mask) | (Disp->Desk.LayerEntry.EntryCtrl & Mask);
  EsW.Off = Off;
  EsW.Mask = Mask;
  EsW.Val = Disp->Desk.LayerEntry.EntryCtrl;
  // 关窗一笔与本口 CFG_DONE 在中断同步里整笔做，与 DIRQL 的翻页串行
  (VOID)RkgDispVop2Settle(Disp, Port, &EsW, 1u, 0u, 0u, NULL, NULL, &S);
  Ok = S.Ok;
  Polls = S.Polls;
  ElapsedMs = S.ElapsedMs;
  Rb = RkgDispVop2ReadReg(Disp, Off);
  GpuLog(Ok ? 'I' : 'W', RKG_DISP_LOG_VOP2 " layer unbind (window %lu port %lu): region0_ctrl 0x%08lx -> "
         "0x%08lx, commit %s (polls %lu %lu ms), readback 0x%08lx (win_en %lu); slots and port mux kept",
         Window, Port, (ULONG)Ctrl, (ULONG)Wrote, Ok ? "confirmed" : "TIMEOUT", Polls, ElapsedMs, (ULONG)Rb,
         (ULONG)(Rb & RKG_DISP_LAYER_WIN_EN));
  Disp->Desk.LayerEntry.On = FALSE;               // 窗口已关：再调一次就是空操作
}

// ---- 光标图层 -------------------------------------------------------------------------------------------------------
// 两个口各有一个光标窗口（RkgDispCalcCursorWindowOf：第一个口 ESMART3、第二个口 ESMART1），作本口最上层的普通平面，
// 与 Linux 的光标平面同一口径：层序与混合器走图层的同一套计算，窗口按写表写 [参考:
// ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2135-2312；ext-src/linux-mainline-vop2/rockchip_drm_vop2.c 的
// vop2_plane_atomic_update]。两个口一条路径：
//   绑定：计划（RkgDispCalcCursorPlan）→ 只读核对（窗口关着、ESMART 电源域开着、两个读通道号与同一总线上开着的窗口不重号，
//         号取 RkgDispMpoChan 那一张表，与图层池、桌面绑定同一份）→ 层序要改时先经 RkgDispVop2OvlApply → 记撤回值 →
//         写组（层序、窗口身份三笔、混合器四个 Alpha、关着的窗口 11 笔并入读通道号与转换位，层序改了时另有 BG_MIX_CTRL 与
//         PRE_SCAN_HTIMING）连同本口 CFG_DONE 经中断同步一笔写完 → 等自清、读回。窗口先关着，形状与位置由
//         RkgDispCursorPortRefresh 按当前状态写。
//   撤回：关窗口（一个写组）→ 混合器的四个 Alpha 与两个读通道号写回绑定前的值（一个写组）。层序与 port mux 不写回（同桌面
//         撤回的口径：回收槽要连带挪后面口的槽）；第一个口停止设备时随后的整组写回按快照恢复层序。
// 第一个口在设备启停的单线程里调（RkgDispCursorStart、RkgDispCursorStop，不拿锁），整组写回之后的重绑与第二个口在
// Disp->Lock 里调。

// 绑定写组的上限：层序 2 + 身份 2（总线号、窗口延迟；读通道号并在窗口写表里）+ 混合器 4 + 窗口 11 + bg_dly 与 pre-scan 2。
#define RKG_DISP_CURSOR_GROUP_MAX (2u + 2u + RKG_DISP_MIX_ALPHA_REGS + RKG_DISP_LAYER_WRITES + 2u)

// 读回比对里四个 Alpha 的名字（只用于日志）。
static const PCSTR RkgDispCursorAlphaName[RKG_DISP_MIX_ALPHA_REGS] = {
  "alpha src_color_ctrl", "alpha dst_color_ctrl", "alpha src_alpha_ctrl", "alpha dst_alpha_ctrl",
};

// 绑定被拒：记为不可用（接着本口的源不再收形状，系统改画软件光标）。First 回这是不是这个口这一原因的第一次：同一原因
// 连续出现时取值行与结论行只写第一次，之后只计数。
static BOOLEAN
RkgDispCursorLayerFirst (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR Text)
{
  PRKG_DISP_CURSOR_LAYER L = &Disp->Pointer.CursorLayer[Port];

  return (L->Failed == 0u || L->LastWhy != Text) ? TRUE : FALSE;
}

static BOOLEAN
RkgDispCursorLayerReject (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR Text)
{
  PRKG_DISP_CURSOR_LAYER L = &Disp->Pointer.CursorLayer[Port];

  L->Rejects++;
  if (RkgDispCursorLayerFirst(Disp, Port, Text)) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " cursor bind (port %lu) rejected: %s; pointer shapes of the source on port %lu are "
           "declined and the system draws that pointer in software (reason logged once, %lu rejection(s) so far)", Port,
           Text, Port, L->Rejects);
  }
  L->LastWhy = Text;
  L->Failed = 1u;
  return FALSE;
}

BOOLEAN
RkgDispCursorLayerBind (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  PRKG_DISP_CURSOR_LAYER  L;
  RKG_DISP_CURSOR_PLAN    Plan;
  RKG_DISP_LAYER_WIN      Win;
  RKG_DISP_MPO_OPEN_IN    Open;
  RKG_DISP_MPO_ENABLE_IN  IdIn;
  RKG_DISP_MPO_ENABLE_OUT IdOut;
  RKG_DISP_WIN_WRITE      Wn[RKG_DISP_LAYER_WRITES];
  RKG_DISP_WIN_WRITE      G[RKG_DISP_CURSOR_GROUP_MAX];
  RKG_DISP_VOP2_SETTLE    Settle;
  PCSTR                   GName[RKG_DISP_CURSOR_GROUP_MAX];
  PCSTR                   Why = NULL;
  uint32_t                PortSel;
  uint32_t                LayerSel;
  uint32_t                DeskWin;
  uint32_t                PlanRet;
  uint32_t                Gate;
  uint32_t                Bus = 0u;
  uint32_t                YrgbId = 0u;
  uint32_t                UvId = 0u;
  uint32_t                Ctrl1Off;
  uint32_t                Enc;
  uint32_t                I;
  ULONG                   N = 0;
  ULONG                   Bad;
  ULONG                   Polls = 0;
  ULONG                   ElapsedMs = 0;
  BOOLEAN                 OvlOk = TRUE;
  BOOLEAN                 Ok;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->HwCursor == 0 ||
      Disp->Pointer.CursorPa == 0) {
    return FALSE;                               // 开关关着或没有光标缓冲：不叠光标图层
  }
  L = &Disp->Pointer.CursorLayer[Port];
  if (L->Bound != 0u) {
    return TRUE;
  }
  // 端口未在扫描出帧时（第二个口尚未由本驱动点亮；第一个口处于电源关停、关输出或 VP2 待机/无像素时钟状态）暂不写硬件，
  // 不计为绑定拒绝（Failed 保持 0），留待端口点亮或恢复出帧后再绑定。
  if ((Port == RKG_DISP_PORT1 && !RkgDispVpLit(Disp, RKG_DISP_PORT1)) ||
      (Port == RKG_DISP_PORT0 && RkgDispPort0NotScanning(Disp))) {
    return FALSE;
  }

  // 1. 计划：层序与混合器按两个共享寄存器最后写入的值算。
  PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  DeskWin = RkgDispVop2DeskWin(Disp, Port);
  PlanRet = RkgDispCalcCursorPlan(PortSel, LayerSel, (uint32_t)Port, DeskWin, &Plan);
  if (PlanRet != RKG_DISP_CURSOR_OK) {
    if (RkgDispCursorLayerFirst(Disp, Port, RkgDispCalcCursorPlanName(PlanRet))) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " cursor bind (port %lu): ovl_layer_sel 0x%08lx, ovl_port_sel 0x%08lx, cursor window "
             "%lu, desktop window %lu (slot %lu); plan %s: slot %lu, port mux %lu -> %lu", Port, (ULONG)LayerSel,
             (ULONG)PortSel, (ULONG)Plan.Window, (ULONG)DeskWin, (ULONG)Plan.DeskSlot,
             RkgDispCalcCursorPlanName(PlanRet), (ULONG)Plan.Layer.Slot, (ULONG)Plan.Layer.PortMux,
             (ULONG)Plan.Layer.NewMux);
    }
    return RkgDispCursorLayerReject(Disp, Port, RkgDispCalcCursorPlanName(PlanRet));
  }
  (VOID)RkgDispCalcLayerWindow(Plan.Window, &Win);
  GpuLog('I', RKG_DISP_LOG_VOP2 " cursor bind (port %lu): window %lu at slot %lu on top of the desktop window %lu (slot "
         "%lu), mixer %lu at 0x%03lx; layer order %s (ovl_layer_sel 0x%08lx -> 0x%08lx, ovl_port_sel 0x%08lx -> 0x%08lx)",
         Port, (ULONG)Plan.Window, (ULONG)Plan.Layer.Slot, (ULONG)DeskWin, (ULONG)Plan.DeskSlot, (ULONG)Plan.Mixer,
         (ULONG)Plan.AlphaOff, (Plan.OrderChange != 0u) ? "changes" : "unchanged", (ULONG)LayerSel,
         (ULONG)Plan.Layer.NewLayerSel, (ULONG)PortSel, (ULONG)Plan.Layer.NewPortSel);

  // 2. 只读核对（与图层池启用叠加窗口同一个判定 RkgDispCalcMpoPoolOpen）：窗口关着、ESMART 电源域开着、窗口在读通道号表里的
  //    两个号与同一条总线上开着的每个窗口现在用着的号都不同。开着的窗口正在取数，本驱动不改它的号。
  if (RkgDispCalcMpoWinIds(Plan.Window, &Bus, &YrgbId, &UvId) == 0u) {
    return RkgDispCursorLayerReject(Disp, Port, "the cursor window is not in the axi read id table");
  }
  RtlZeroMemory(&Open, sizeof(Open));
  Open.WinEn = RkgDispVop2ReadReg(Disp, Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF) & RKG_DISP_LAYER_WIN_EN;
  Open.SysPdCtrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL);
  Open.SysStatus0 = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0);
  Open.OverBus = Bus;
  Open.OverYrgbId = YrgbId;
  Open.OverUvId = UvId;
  Open.DeskBus = Bus ^ 1u;                      // 先不比读通道号：只判窗口关着与电源域
  Gate = RkgDispCalcMpoPoolOpen(&Open);
  for (I = 0; Gate == RKG_DISP_MPO_OPEN_OK && I < RKG_DISP_LAYER_WIN_COUNT; I++) {
    uint32_t Other = RkgDispLayerWin[I].Id;
    uint32_t OtherBus;
    uint32_t OtherY;
    uint32_t OtherU;
    uint32_t IdOff;
    uint32_t En;
    uint32_t IdReg;

    if (Other == Plan.Window || RkgDispCalcMpoWinIds(Other, &OtherBus, &OtherY, &OtherU) == 0u || OtherBus != Bus ||
        RkgDispCalcMpoWinIdOff(Other, &IdOff) == 0u) {
      continue;
    }
    En = RkgDispVop2ReadReg(Disp, RkgDispLayerWin[I].Offset + (RkgDispVop2WinIsCluster(Other) ? RKG_DISP_MPO_CL_CTRL0_OFF
                                                                                               : RKG_DISP_WIN_REGION0_CTRL_OFF));
    if ((En & RKG_DISP_LAYER_WIN_EN) == 0u) {
      continue;                                 // 关着的窗口不取数
    }
    IdReg = RkgDispVop2ReadReg(Disp, RkgDispLayerWin[I].Offset + IdOff);
    (VOID)RkgDispCalcMpoWinLiveIds(Other, IdReg, &OtherY, &OtherU);
    Open.DeskBus = OtherBus;
    Open.DeskYrgbId = OtherY;
    Open.DeskUvId = OtherU;
    Gate = RkgDispCalcMpoPoolOpen(&Open);
    if (Gate == RKG_DISP_MPO_OPEN_IDS && RkgDispCursorLayerFirst(Disp, Port, "the read ids overlap a window that is reading")) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " cursor bind (port %lu): window %lu read ids yrgb 0x%02lx uv 0x%02lx (bus %lu) overlap "
             "window %lu, which is on and reads with id register @0x%04lx 0x%08lx: yrgb 0x%02lx uv 0x%02lx", Port,
             (ULONG)Plan.Window, (ULONG)YrgbId, (ULONG)UvId, (ULONG)Bus, (ULONG)Other,
             (ULONG)(RkgDispLayerWin[I].Offset + IdOff), (ULONG)IdReg, (ULONG)OtherY, (ULONG)OtherU);
    }
  }
  if (Gate != RKG_DISP_MPO_OPEN_OK) {
    Why = (Gate == RKG_DISP_MPO_OPEN_WIN_EN) ? "the cursor window is already on"
          : ((Gate == RKG_DISP_MPO_OPEN_PD) ? "the esmart power domain is off"
                                            : "the read ids overlap a window that is reading");
    if (RkgDispCursorLayerFirst(Disp, Port, Why)) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " cursor bind (port %lu): window %lu region0_ctrl win_en %lu (need 0), sys_pd_ctrl "
             "0x%08lx (bit7 = %lu, 0 = on), sys_status0 0x%08lx (bit15 = %lu, 0 = on)", Port, (ULONG)Plan.Window,
             (ULONG)Open.WinEn, (ULONG)Open.SysPdCtrl, (ULONG)((Open.SysPdCtrl >> RKG_DISP_VOP2_SYS_PD_EN_BIT) & 1u),
             (ULONG)Open.SysStatus0, (ULONG)((Open.SysStatus0 >> RKG_DISP_VOP2_ESMART_PD_STATUS_BIT) & 1u));
    }
    return RkgDispCursorLayerReject(Disp, Port, Why);
  }

  // 3. 写表：窗口身份三笔（RkgDispCalcMpoEnableIds；读通道号并进窗口写表的 CTRL1 一笔）与关着的窗口
  //    11 笔，线路格式的转换位并在 CTRL0 那一笔里。
  Ctrl1Off = Win.Offset + RKG_DISP_WIN_CTRL1_OFF;
  RtlZeroMemory(&IdIn, sizeof(IdIn));
  IdIn.Win = Plan.Window;
  IdIn.Ctrl1 = RkgDispVop2ReadCached(Disp, Ctrl1Off);
  IdIn.Axi = RkgDispVop2ReadCached(Disp, Win.Offset + RKG_DISP_WIN_AXI_CTRL_OFF);
  IdIn.Dly = RkgDispVop2ReadCached(Disp, RKG_DISP_MPO_SMART_DLY_OFF);
  IdIn.YrgbId = YrgbId;
  IdIn.UvId = UvId;
  IdIn.Bus = Bus;
  if (RkgDispCalcMpoEnableIds(&IdIn, &IdOut) != RKG_DISP_MPO_R_OK ||
      RkgDispCalcCursorWindowWritesWin(Plan.Window, Disp->Pointer.CursorPa, NULL, RKG_DISP_CURSOR_WR_BIND, Wn,
                                       RKG_DISP_LAYER_WRITES) != RKG_DISP_LAYER_WRITES) {
    return RkgDispCursorLayerReject(Disp, Port, "the cursor window has no usable write table");
  }
  (VOID)RkgDispCalcWinTableIds(Wn, RKG_DISP_LAYER_WRITES, Plan.Window, IdOut.New1);
  Enc = RkgDispWireEncodingNow(Disp, Port);
  (VOID)RkgDispCalcWinTableYuv(Wn, RKG_DISP_LAYER_WRITES, Plan.Window, Enc,
                               RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace));

  // 4. 撤回值：混合器的四个 Alpha 每次重读；CTRL1 只在第一次绑定前记一次（整组写回不含 CTRL1，重绑不覆盖它）。
  if (L->Ctrl1Saved == 0u) {
    L->Ctrl1Old = IdIn.Ctrl1;
    L->Ctrl1Saved = 1u;
  }
  L->AlphaOff = Plan.AlphaOff;
  for (I = 0; I < RKG_DISP_MIX_ALPHA_REGS; I++) {
    L->AlphaOld[I] = RkgDispVop2ReadCached(Disp, Plan.AlphaOff + 4u * I);
  }

  // 5. 写组。层序要改时 port mux 先生效（RkgDispVop2OvlApply），层序随这一组提交。
  if (Plan.OrderChange != 0u) {
    OvlOk = RkgDispVop2OvlApply(Disp, Port, Plan.Layer.NewPortSel, Plan.Layer.NewLayerSel, G, &N);
    for (I = 0; I < N; I++) {
      GName[I] = (G[I].Off == RKG_DISP_VOP2_OVL_CTRL) ? "ovl_ctrl" : "ovl_layer_sel";
    }
  }
  if (IdOut.AxiWrite != 0u) {
    G[N].Off = Win.Offset + RKG_DISP_WIN_AXI_CTRL_OFF;
    G[N].Mask = RKG_DISP_LAYER_ANY;
    G[N].Val = IdOut.NewAxi;
    GName[N] = "axi_ctrl bus";
    N++;
  }
  if (IdOut.DlyWrite != 0u) {
    G[N].Off = RKG_DISP_MPO_SMART_DLY_OFF;
    G[N].Mask = RKG_DISP_LAYER_ANY;
    G[N].Val = IdOut.NewDly;
    GName[N] = "smart_dly_num";
    N++;
  }
  for (I = 0; I < RKG_DISP_MIX_ALPHA_REGS; I++) {
    G[N].Off = Plan.AlphaOff + 4u * I;
    G[N].Mask = RKG_DISP_LAYER_ANY;
    G[N].Val = RkgDispCursorAlphaVal[I];
    GName[N] = RkgDispCursorAlphaName[I];
    N++;
  }
  for (I = 0; I < RKG_DISP_LAYER_WRITES; I++) {
    G[N] = Wn[I];
    GName[N] = RkgDispLayerWriteName[I];
    N++;
  }
  if (Plan.OrderChange != 0u && Plan.Layer.NewMux != Plan.Layer.PortMux) {
    // port mux 改了：bg_dly 按新的 mux 重算，pre-scan 的 [31:16] 跟着差值改（RkgDispCalcPreScanRebase）。
    uint32_t BgOff = RKG_DISP_VOP2_VP_BG_MIX(Plan.Layer.Vp);
    uint32_t PsOff = RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Plan.Layer.Vp);
    uint32_t OldBgDly = (RkgDispVop2ReadCached(Disp, BgOff) & RKG_DISP_VOP2_BG_MIX_DLY_MASK) >>
                        RKG_DISP_VOP2_BG_MIX_DLY_SHIFT;

    G[N].Off = BgOff;
    G[N].Mask = RKG_DISP_VOP2_BG_MIX_DLY_MASK;
    G[N].Val = (Plan.Layer.BgDly & 0xFFu) << RKG_DISP_VOP2_BG_MIX_DLY_SHIFT;
    GName[N] = "bg_mix_ctrl bg_dly";
    N++;
    G[N].Off = PsOff;
    G[N].Mask = RKG_DISP_LAYER_ANY;
    G[N].Val = RkgDispCalcPreScanRebase(RkgDispVop2ReadCached(Disp, PsOff), OldBgDly, Plan.Layer.BgDly);
    GName[N] = "pre_scan_htiming";
    N++;
  }

  // 从写组起，失败与撤回都要按撤回值写回。
  L->Bound = 1u;
  (VOID)RkgDispVop2Settle(Disp, Port, G, N, RKG_DISP_SETTLE_LOG | RKG_DISP_SETTLE_CHECK, 0u, "cursor bind", GName,
                          &Settle);
  Ok = Settle.Ok;
  Bad = Settle.Bad;
  Polls = Settle.Polls;
  ElapsedMs = Settle.ElapsedMs;
  GpuLog((Ok && Bad == 0u && OvlOk) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " cursor bind (port %lu): window %lu ctrl1 @0x%04lx "
         "0x%08lx -> 0x%08lx (axi read ids yrgb 0x%02lx uv 0x%02lx, bus %lu), axi_ctrl 0x%08lx -> 0x%08lx%s, smart_dly "
         "0x%08lx -> 0x%08lx%s, alpha @0x%03lx %08lx %08lx %08lx %08lx -> %08lx %08lx %08lx %08lx, %s conversion; "
         "cfg_done %s (polls %lu %lu ms), %lu mismatch(es)%s", Port, (ULONG)Plan.Window, (ULONG)Ctrl1Off,
         (ULONG)IdIn.Ctrl1, (ULONG)IdOut.New1, (ULONG)YrgbId, (ULONG)UvId, (ULONG)Bus, (ULONG)IdIn.Axi,
         (ULONG)IdOut.NewAxi, (IdOut.AxiWrite != 0u) ? "" : " (not written)", (ULONG)IdIn.Dly, (ULONG)IdOut.NewDly,
         (IdOut.DlyWrite != 0u) ? "" : " (not written)", (ULONG)Plan.AlphaOff, L->AlphaOld[0], L->AlphaOld[1],
         L->AlphaOld[2], L->AlphaOld[3], (ULONG)RkgDispCursorAlphaVal[0], (ULONG)RkgDispCursorAlphaVal[1],
         (ULONG)RkgDispCursorAlphaVal[2], (ULONG)RkgDispCursorAlphaVal[3], RkgDispCalcYuvName(Enc),
         Ok ? "confirmed" : "TIMEOUT", Polls, ElapsedMs, Bad, OvlOk ? "" : ", the layer order wait timed out");
  if (!Ok || Bad != 0u) {
    RkgDispCursorLayerUnbind(Disp, Port);
    return RkgDispCursorLayerReject(Disp, Port, !Ok ? "commit timeout, written values taken back"
                                                    : "readback mismatch, written values taken back");
  }
  L->Failed = 0u;
  L->LastWhy = NULL;
  GpuLog('I', RKG_DISP_LOG_VOP2 " cursor layer bound: window %lu on port %lu slot %lu above the desktop window %lu (slot "
         "%lu), buffer pa 0x%08lx, mixer %lu at 0x%03lx (writes and readback match); the window stays closed until a "
         "pointer shape and position open it", (ULONG)Plan.Window, Port, (ULONG)Plan.Layer.Slot, (ULONG)DeskWin,
         (ULONG)Plan.DeskSlot, (ULONG)(uint32_t)Disp->Pointer.CursorPa, (ULONG)Plan.Mixer, (ULONG)Plan.AlphaOff);
  return TRUE;
}

VOID
RkgDispCursorLayerUnbind (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  PRKG_DISP_CURSOR_LAYER L;
  RKG_DISP_LAYER_WIN     Win;
  RKG_DISP_WIN_WRITE     G[1u + RKG_DISP_MIX_ALPHA_REGS];
  uint32_t               Pred[1u + RKG_DISP_MIX_ALPHA_REGS];
  uint32_t               Window;
  uint32_t               Rb;
  uint32_t               I;
  ULONG                  N = 0;
  ULONG                  Polls1 = 0;
  ULONG                  Ms1 = 0;
  ULONG                  Polls2 = 0;
  ULONG                  Ms2 = 0;
  RKG_DISP_VOP2_SETTLE   S;
  BOOLEAN                Ok1 = TRUE;
  BOOLEAN                Ok2;
  BOOLEAN                WasBound;
  BOOLEAN                NoScan;
  uint32_t               SettleFlags;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  L = &Disp->Pointer.CursorLayer[Port];
  Window = RkgDispCalcCursorWindowOf(Port);
  if ((L->Bound == 0u && L->Ctrl1Saved == 0u) || RkgDispCalcLayerWindow(Window, &Win) == 0u) {
    return;                                     // 没绑、也没有要写回的读通道号：空操作
  }
  WasBound = (L->Bound != 0u) ? TRUE : FALSE;
  NoScan = (Port == RKG_DISP_PORT0) ? RkgDispPort0NotScanning(Disp) : FALSE;
  SettleFlags = NoScan ? RKG_DISP_SETTLE_NOWAIT : 0u;
  // 1. 关窗口并提交；端口 0 处于不出帧态时仅写影子寄存器与软件缓存、不等待不会自清的 CFG_DONE，随后续唤醒或写回生效。
  if (WasBound) {
    G[0].Off = Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
    G[0].Mask = RKG_DISP_LAYER_WIN_EN;
    G[0].Val = 0u;
    (VOID)RkgDispVop2Settle(Disp, Port, G, 1u, SettleFlags, 0u, NULL, NULL, &S);
    Ok1 = S.Ok;
    Polls1 = S.Polls;
    Ms1 = S.ElapsedMs;
    // 2. 混合器的四个 Alpha 写回绑定前的值。
    for (I = 0; I < RKG_DISP_MIX_ALPHA_REGS; I++) {
      G[N].Off = L->AlphaOff + 4u * I;
      G[N].Mask = RKG_DISP_LAYER_ANY;
      G[N].Val = L->AlphaOld[I];
      N++;
    }
  }
  // 3. 两个读通道号写回第一次绑定前的值（CTRL1 的其它位不动）；窗口已关，改号不会错乱。
  if (L->Ctrl1Saved != 0u) {
    G[N].Off = Win.Offset + RKG_DISP_WIN_CTRL1_OFF;
    G[N].Mask = RKG_DISP_WIN_CTRL1_ID_MASK;
    G[N].Val = L->Ctrl1Old;
    N++;
  }
  RkgDispVop2GroupPredict(Disp, G, N, Pred);
  (VOID)RkgDispVop2Settle(Disp, Port, G, N, SettleFlags, 0u, NULL, NULL, &S);
  Ok2 = S.Ok;
  Polls2 = S.Polls;
  Ms2 = S.ElapsedMs;
  Rb = RkgDispVop2ReadReg(Disp, Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF);
  if (NoScan) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " cursor unbind (port %lu): port 0 is not scanning (PortPowerOff %lu, Port0LeftOff %ld, "
           "Port0VpStandby %ld): window %lu %s, %s alpha @0x%03lx written back %08lx %08lx %08lx %08lx, ctrl1 read ids %s "
           "(-> 0x%08lx) written to shadow without waiting for cfg_done (readback region0_ctrl 0x%08lx, takes effect when "
           "vp2 wakes); the layer order is kept",
           Port, Disp->Mon.PortPowerOff[RKG_DISP_PORT0], InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
           InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0), Window,
           WasBound ? "close written" : "was already closed by the write back",
           WasBound ? "mixer" : "no mixer,", L->AlphaOff,
           WasBound ? L->AlphaOld[0] : 0u, WasBound ? L->AlphaOld[1] : 0u,
           WasBound ? L->AlphaOld[2] : 0u, WasBound ? L->AlphaOld[3] : 0u,
           (L->Ctrl1Saved != 0u) ? "written back to the values before the first bind" : "not saved",
           (ULONG)((N != 0u) ? Pred[N - 1u] : 0u), (ULONG)Rb);
  } else {
    GpuLog((Ok1 && Ok2 && (Rb & RKG_DISP_LAYER_WIN_EN) == 0u) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " cursor unbind (port %lu): "
           "window %lu %s, commit %s (polls %lu %lu ms); %s alpha @0x%03lx written back %08lx %08lx %08lx %08lx, ctrl1 read "
           "ids %s (-> 0x%08lx); commit %s (polls %lu %lu ms); readback region0_ctrl 0x%08lx (win_en %lu); the layer order "
           "is kept", Port, Window, WasBound ? "closed" : "was already closed by the write back",
           WasBound ? (Ok1 ? "confirmed" : "TIMEOUT") : "not needed", Polls1, Ms1, WasBound ? "mixer" : "no mixer,",
           L->AlphaOff, WasBound ? L->AlphaOld[0] : 0u, WasBound ? L->AlphaOld[1] : 0u, WasBound ? L->AlphaOld[2] : 0u,
           WasBound ? L->AlphaOld[3] : 0u, (L->Ctrl1Saved != 0u) ? "written back to the values before the first bind"
                                                                 : "not saved",
           (ULONG)((N != 0u) ? Pred[N - 1u] : 0u), Ok2 ? "confirmed" : "TIMEOUT", Polls2, Ms2, (ULONG)Rb,
           (ULONG)(Rb & RKG_DISP_LAYER_WIN_EN));
  }
  L->Bound = 0u;                                // 窗口已关：再调一次就是空操作
  L->Ctrl1Saved = 0u;
  RkgDispCursorPortClosed(Disp, Port);
}

VOID
RkgDispCursorLayerForget (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Disp->Pointer.CursorLayer[Port].Bound = 0u;
  RkgDispCursorPortClosed(Disp, Port);
}

// ---- 第一个口的桌面窗口换 CLUSTER2 / 换回 ESMART2 -------------------------------------------------------------------
// 做法：写组连同本口 CFG_DONE 经中断同步一笔写完（RkgDispVop2CommitSync），与 DIRQL 的翻页串行。正向（接管之后，目标
// CLUSTER2）：CLUSTER2 的 13 笔打开写表（地址取 ESMART2 当前读回的 MST，宽高与行距取 ESMART2 当前的 ACT_INFO
// 与 VIR，读通道号按池的表是 2/3）加 ESMART2 的 WIN_EN 清 0，共 14 笔；提交位自清后读回比对，不符当场按快照
// 写回（ESMART2 开、CLUSTER2 关）并留在 ESMART2，成功才把 DeskWin[0] 记为 CLUSTER2——翻页的写点与中断读回
// 从下一帧起按 0x1410。反向（停止设备与交回固件之前、整组写回之前，目标 ESMART2）：RkgDispCalcPort0DeskBackWrites
// 的四笔。两个调用点都在 PASSIVE：RkgDispStart（系统还没调显示 DDI）、RkgDispStop（两条线程已收）。
// 计数与最近一次结果进 0xE03 尾块（RkgDispDeskStateFill）。

// 计一次换窗：Dir 是方向（0 = →CLUSTER2、1 = →ESMART2），Result 是结果码。只在 PASSIVE 的两个调用点写，
// 计数用 Interlocked；原因名没有并发写（同一时刻只有一个换窗在跑）。
static VOID
RkgDispPort0DeskRecord (_Inout_ PRKG_DISP Disp, _In_ ULONG Dir, _In_ uint32_t Result)
{
  InterlockedIncrement(&Disp->Desk.DeskSwTries[Dir]);
  if (Result == RKG_DISP_DESK_R_OK) {
    InterlockedIncrement(&Disp->Desk.DeskSwOk[Dir]);
  }
  InterlockedExchange(&Disp->Desk.DeskSwLastDir, (LONG)Dir);
  InterlockedExchange(&Disp->Desk.DeskSwLastResult, (LONG)Result);
  (VOID)RtlStringCbCopyNA(Disp->Desk.DeskSwLastWhy, sizeof(Disp->Desk.DeskSwLastWhy), RkgDispCalcDeskSwName(Result),
                          sizeof(Disp->Desk.DeskSwLastWhy) - 1);
}

// 快照里 ESMART2 的 REGION0_CTRL（窗口块槽 3，按块号与块内序号查表：项表在表尾追加 GRF 两项之后，
// "运行期表长 - 窗口块项数 + 3"的算式取到的是窗口块槽 5，只有块号与块内序号不随表的增删偏移）。取到返回 TRUE；
// 快照没取到这一项（偏移 0）或快照无效返回 FALSE。
static BOOLEAN
RkgDispPort0DeskSnapCtrl (_In_ PRKG_DISP Disp, _Out_ uint32_t *Val, _Out_ uint32_t *Mask)
{
  RKG_DISP_SNAP_ITEM It;

  *Val = 0;
  *Mask = 0;
  if (Disp->Post.Port0Snap.Valid == 0) {
    return FALSE;
  }
  if (RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_WIN, 3u, &It) == 0u) {
    return FALSE;
  }
  if (Disp->Post.Port0Snap.Win[3].Off == 0u || Disp->Post.Port0Snap.Win[3].Off != It.Off) {
    return FALSE;
  }
  *Val = Disp->Post.Port0Snap.Win[3].Val;
  *Mask = It.Mask;
  return TRUE;
}

// 换窗写组末尾追加的笔数上限：OVL_CTRL 与 OVL_LAYER_SEL 两笔、桌面混合器四笔、Cluster 桌面自己的混合级四笔。
#define RKG_DISP_P0SW_EXTRA  (2u + RKG_DISP_MIX_ALPHA_REGS + RKG_DISP_MPO_MIX_COUNT)

// 换窗时按新桌面写定第一个口的层序，并把桌面窗口所在的混合器写成不透明（Cluster 桌面另写它自己的混合级）。上下次序
// 自上而下是光标 ESMART3、桌面、层 1、层 2（RkgDispCalcMpoLayerOrder）：桌面 CLUSTER2 时与 ESMART2 对调槽 4 与槽 6，
// 换回 ESMART2 时再对调回来。层序在这里写定、不随叠加层开关或每帧翻页改写：OVL_LAYER_SEL 两个口共用，改写要等别的口
// 上一次的层序生效（RkgDispVop2OvlApply 里等），不适合在 DIRQL 的翻页里做。追加的笔排在 W[*N] 起，随换窗那一笔
// CFG_DONE 一起生效。层序算不出来时只写一行 W、不追加层序（桌面照换，池按层序现值判，判不过时少报叠加平面）。
// 回追加的笔数；*N 往后推。PASSIVE。
static uint32_t
RkgDispPort0OrderAppend (_Inout_ PRKG_DISP Disp, _In_ uint32_t DeskWin, _In_ PCSTR Tag,
                         _Inout_updates_(Max) RKG_DISP_WIN_WRITE *W, _Inout_ uint32_t *N, _In_ uint32_t Max)
{
  RKG_DISP_MPO_ORDER_IN Oi;
  RKG_DISP_MPO_ORDER    Ord;
  RKG_DISP_LAYER_WIN    Win;
  RKG_DISP_MIXER        Mix;
  uint32_t              Start = *N;
  uint32_t              Mx;
  ULONG                 Nn;

  if (*N + RKG_DISP_P0SW_EXTRA > Max || RkgDispCalcLayerWindow(DeskWin, &Win) == 0u) {
    return 0u;
  }
  RtlZeroMemory(&Oi, sizeof(Oi));
  Oi.LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  Oi.PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  Oi.Port = RKG_DISP_PORT0;
  Oi.DeskWin = DeskWin;
  if (RkgDispCalcMpoLayerOrder(&Oi, &Ord) != RKG_DISP_MPO_ORD_OK) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 layer order (%s): not written: %s (window %lu, ovl_layer_sel 0x%08lx, "
           "ovl_port_sel 0x%08lx, slots %lu..%lu); the pool reports fewer planes if the overlay windows are not below "
           "the desktop", Tag, RkgDispCalcMpoLayerOrderName(Ord.Result), (ULONG)Ord.BadWin, (ULONG)Oi.LayerSel,
           (ULONG)Oi.PortSel, (ULONG)Ord.FirstSlot, (ULONG)Ord.LastSlot);
  } else {
    GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 layer order (%s): top to bottom %s slot %lu, %s slot %lu, %s slot %lu, %s "
           "slot %lu (cursor, desktop, layer 1, layer 2); ovl_layer_sel 0x%08lx -> 0x%08lx (%s)", Tag,
           RkgDispCalcMpoWinLabel(Ord.Win[0]), (ULONG)Ord.Slot[0], RkgDispCalcMpoWinLabel(Ord.Win[1]),
           (ULONG)Ord.Slot[1], RkgDispCalcMpoWinLabel(Ord.Win[2]), (ULONG)Ord.Slot[2],
           RkgDispCalcMpoWinLabel(Ord.Win[3]), (ULONG)Ord.Slot[3], (ULONG)Oi.LayerSel, (ULONG)Ord.NewLayerSel,
           (Ord.Changed != 0u) ? "written with this cfg_done" : "unchanged");
    if (Ord.Changed != 0u) {
      Nn = (ULONG)*N;
      (VOID)RkgDispVop2OvlApply(Disp, RKG_DISP_PORT0, Oi.PortSel, Ord.NewLayerSel, W, &Nn);
      *N = (uint32_t)Nn;
    }
  }
  // 桌面窗口的混合器按写定之后的层序取；桌面在本口首槽时不经混合器，一笔不写。
  if (RkgDispCalcMixer(Oi.PortSel, Ord.NewLayerSel, RkgDispPortHw[RKG_DISP_PORT0].Vp, Win.LayerSelId, &Mix) ==
      RKG_DISP_MIXER_OK) {
    Mx = RkgDispCalcMpoMixerWrites(Mix.AlphaOff, 0u, &W[*N], RKG_DISP_MIX_ALPHA_REGS);
    *N += Mx;
  }
  *N += RkgDispCalcMpoClusterMixWrites(DeskWin, &W[*N], RKG_DISP_MPO_MIX_COUNT);
  return *N - Start;
}

// 换窗写组里追加那几笔的名字（日志用）。
static PCSTR
RkgDispPort0ExtraName (_In_ uint32_t Off)
{
  if (Off == RKG_DISP_VOP2_OVL_CTRL) {
    return "ovl_ctrl";
  }
  if (Off == RKG_DISP_VOP2_OVL_LAYER_SEL) {
    return "ovl_layer_sel";
  }
  if (Off >= RKG_DISP_MPO_CLMIX_BASE && Off < RKG_DISP_MIX_ALPHA_BASE) {
    return "cluster mix alpha";
  }
  return "desktop mixer alpha";
}

// 追加那几笔里混合器的读回（共享的层序寄存器不读：生效要等帧同步）。只写一行：全部相符时 I，有不符时 W 并写出第一笔
// 不符的偏移、写入值与读回值。不计入换窗的成败。提交确认之后调。
static VOID
RkgDispPort0ExtraReadback (_In_ PRKG_DISP Disp, _In_ PCSTR Tag, _In_reads_(N) const RKG_DISP_WIN_WRITE *W,
                           _In_ uint32_t From, _In_ uint32_t N, _In_reads_(N) const uint32_t *Wrote)
{
  uint32_t I;
  uint32_t Rb;
  uint32_t Checked = 0u;
  uint32_t Bad = 0u;
  uint32_t BadOff = 0u;
  uint32_t BadWant = 0u;
  uint32_t BadRb = 0u;

  for (I = From; I < N; I++) {
    if (W[I].Off == RKG_DISP_VOP2_OVL_CTRL || W[I].Off == RKG_DISP_VOP2_OVL_LAYER_SEL) {
      continue;
    }
    Rb = RkgDispVop2ReadReg(Disp, W[I].Off);
    Checked++;
    if (Rb != Wrote[I]) {
      if (Bad == 0u) {
        BadOff = W[I].Off;
        BadWant = Wrote[I];
        BadRb = Rb;
      }
      Bad++;
    }
  }
  if (Checked == 0u) {
    return;
  }
  GpuLog((Bad == 0u) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port 0 desktop mixers (%s): %lu write(s) read back, %lu "
         "mismatch(es)%s; first mismatch @0x%03lx wrote 0x%08lx read 0x%08lx", Tag, (ULONG)Checked, (ULONG)Bad,
         (Bad == 0u) ? "" : " (not counted against the desktop switch)", (ULONG)BadOff, (ULONG)BadWant, (ULONG)BadRb);
}

BOOLEAN
RkgDispPort0DeskSwitchTo (_Inout_ PRKG_DISP Disp, _In_ ULONG ToWin, _In_ PCSTR Where)
{
  RKG_DISP_WRITE_WHY   TWhy;
  RKG_DISP_LAYER_WIN   ClWin;
  RKG_DISP_LAYER_WIN   E2Win;
  RKG_DISP_WIN_WRITE   W[RKG_DISP_MPO_CL_AFBC_WRITES + 1u + RKG_DISP_P0SW_EXTRA];
  uint32_t             Wrote[RKG_DISP_MPO_CL_AFBC_WRITES + 1u + RKG_DISP_P0SW_EXTRA];
  uint32_t             NTab = 0;                // 窗口写表那几笔（不含追加的层序与混合器）：读回比对只比这几笔
  uint32_t             E2SnapVal = 0;
  uint32_t             E2SnapMask = 0;
  uint32_t             SnapOk;
  uint32_t             LivePa = 0;
  uint32_t             ActInfo = 0;
  uint32_t             Vir = 0;
  uint32_t             Ww = 0;
  uint32_t             Wh = 0;
  uint32_t             Wp = 0;
  uint32_t             CurState;
  uint32_t             CurLayout;
  uint32_t             CurFormat;
  uint32_t             CurW = 0;
  uint32_t             CurH = 0;
  uint32_t             CurP = 0;
  uint32_t             WidthEqual;
  uint32_t             HeightEqual;
  uint32_t             OpenHow;
  uint32_t             N;
  uint32_t             I;
  uint32_t             Bad;
  uint32_t             Format = RKG_DISP_FMT_A8R8G8B8;
  uint32_t             Power;
  uint32_t             Standby;
  uint32_t             Plan;
  uint32_t             Dir;
  const char          *Why = NULL;
  PCSTR                Tag = (Where != NULL) ? Where : "unknown";
  ULONG                Polls = 0;
  ULONG                ElapsedMs = 0;
  RKG_DISP_VOP2_SETTLE Settle;
  BOOLEAN              Ok;
  BOOLEAN              Fwd;
  BOOLEAN              NoScan = FALSE;
  BOOLEAN              UseAfbc = FALSE;
  BOOLEAN              ClDown = FALSE;      // 反向：CLUSTER2 的电源域关着，它的块不读不写（RkgDispPwrClusterDown）

  if (Disp == NULL || Disp->Vop2 == NULL || Where == NULL) {
    return FALSE;                             // 没有映射：一笔都不写
  }
  if (ToWin != RKG_DISP_WIN_CLUSTER2 && ToWin != RKG_DISP_WIN_ESMART2) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch rejected (%s): window %lu is neither cluster2 (%u) nor "
           "esmart2 (%u); no writes", Tag, ToWin, (ULONG)RKG_DISP_WIN_CLUSTER2, (ULONG)RKG_DISP_WIN_ESMART2);
    return FALSE;
  }
  Fwd = (ToWin == RKG_DISP_WIN_CLUSTER2) ? TRUE : FALSE;
  Dir = Fwd ? 0u : 1u;
  if (RkgDispVop2DeskWin(Disp, RKG_DISP_PORT0) == ToWin) {
    return TRUE;                              // 已在目标窗口：空操作，不计数也不记日志（停止路径会调两次）
  }
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER2, &ClWin) == 0u ||
      RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &E2Win) == 0u) {
    return FALSE;                             // 窗口表缺块基址：常量表错了，防御
  }
  SnapOk = RkgDispPort0DeskSnapCtrl(Disp, &E2SnapVal, &E2SnapMask);
  NoScan = (!Fwd) ? RkgDispPort0NotScanning(Disp) : FALSE;

  if (Fwd) {
    // 正向的四条前置（接管、VP2 出图、快照完整、开关 bit0）在这里判：StartDevice 是唯一调用点，Standby 同时检查
    // 接管读回的 DSP_CTRL bit31 与端口 0 不出帧态（含 Port0VpStandby，覆盖 PHY0 未输出像素时钟的情形）。
    Standby = (((Disp->Post.Timing.DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0) ||
               RkgDispPort0NotScanning(Disp))
                  ? 1u
                  : 0u;
    Plan = RkgDispCalcPort0DeskFwdPlan(1u, Standby, Disp->Post.Port0Snap.Valid, Disp->Post.Port0Snap.ClusterValid,
                                       Disp->Desk.DeskCluster, RkgDispVop2DeskWin(Disp, RKG_DISP_PORT0), &Why);
    if (Plan != RKG_DISP_DESK_R_OK) {
      RkgDispPort0DeskRecord(Disp, Dir, Plan);
      if (Plan != RKG_DISP_DESK_R_OFF) {
        GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch skipped (%s): %s; the desktop stays on esmart2",
               Tag, (Why != NULL) ? Why : RkgDispCalcDeskSwName(Plan));
      }
      return FALSE;
    }
    if (SnapOk == 0u) {
      RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_NOSNAP);
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch skipped (%s): the snapshot has no value for esmart2 "
             "region0_ctrl 0x%04lx (snapshot valid %lu); no rollback basis, no writes", Tag,
             (ULONG)(E2Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF), Disp->Post.Port0Snap.Valid);
      return FALSE;
    }
    // 几何与地址取 ESMART2 当前的读回：MST 是正在扫描的缓冲，ACT_INFO/VIR 是正在扫的窗口。
    LivePa = RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF);
    ActInfo = RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_ACT_INFO_OFF);
    Vir = RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_VIR_OFF);
    (VOID)RkgDispCalcPort0WinUnpack(RkgDispCalcPort0WinFromRegs(ActInfo, Vir), &Ww, &Wh, &Wp);
    if (RkgDispCalcScanAddrUsable(LivePa) == 0u || Ww == 0u || Wh == 0u || Wp == 0u) {
      RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_BADMST);
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch skipped (%s): esmart2 mst 0x%08lx, act_info 0x%08lx, "
             "vir 0x%08lx (window %lux%lu pitch %lu) is not a usable scan address or geometry (need 0 < pa < 4 GiB, "
             "page aligned, positive width, height and pitch); no writes", Tag, (ULONG)LivePa, (ULONG)ActInfo,
             (ULONG)Vir, (ULONG)Ww, (ULONG)Wh, (ULONG)Wp);
      return FALSE;
    }
    // 本口当前布局是 AFBC 时，只有缓冲宽高等于新几何才按 AFBC 表打开；不等时不开图层、等下一帧并写原因。
    // 这里"缓冲"是 ESMART2 正在扫的那一块（ACT_INFO/VIR 读回），"新几何"是端口 0 当前桌面窗口的记录 Port0Win。
    CurState = (uint32_t)InterlockedCompareExchange(&Disp->Desk.DeskState[RKG_DISP_PORT0], 0, 0);
    CurLayout = RKG_DISP_DESK_LAYFMT_LAYOUT(CurState);
    CurFormat = RKG_DISP_DESK_LAYFMT_FORMAT(CurState);
    (VOID)RkgDispCalcPort0WinUnpack((uint64_t)InterlockedCompareExchange64(&Disp->Port0.Port0Win, 0, 0), &CurW, &CurH, &CurP);
    WidthEqual = (CurW != 0u && CurW == Ww) ? 1u : 0u;
    HeightEqual = (CurH != 0u && CurH == Wh) ? 1u : 0u;
    OpenHow = RkgDispCalcDeskOpenPlan(CurLayout, WidthEqual, HeightEqual, RKG_DISP_PORT0);
    if (OpenHow == RKG_DISP_DESK_OPEN_AFBC &&
        RkgDispVop2DeskWin(Disp, RKG_DISP_PORT0) != RKG_DISP_WIN_CLUSTER1 &&
        RkgDispVop2DeskWin(Disp, RKG_DISP_PORT0) != RKG_DISP_WIN_CLUSTER2) {
      // 正向换窗只在接管时调用：ESMART2 扫的是固件帧缓冲（线性），DeskState 此时也应为 0（未记录）。
      // 不按残留的 AFBC 记录选 AFBC 表——那会把这块线性缓冲当 AFBC 打开；Esmart 窗口也没有 AFBC 解码器，
      // 一律按线性表打开。
      OpenHow = RKG_DISP_DESK_OPEN_LINEAR;
    }
    if (OpenHow == RKG_DISP_DESK_OPEN_HOLD) {
      RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_TABLE);
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch held (%s): the desktop layout is afbc but the esmart2 "
             "buffer %lux%lu does not match the window %lux%lu (pitch %lu); the layer is not opened, waiting for the "
             "next frame; no writes", Tag, (ULONG)Ww, (ULONG)Wh, (ULONG)CurW, (ULONG)CurH, (ULONG)CurP);
      return FALSE;
    }
    // 打开表与翻页的桌面整张表、第二个口的桌面绑定同一个函数（RkgDispVop2WinTable：读通道号取表，CLUSTER2 是总线 1、
    // 2/3；几何几格同一组填法）：ESMART2 正在扫的窗口，整幅 1:1（接管时还没有缩放计划）。电源域先单独判，日志分开写。
    {
      RKG_DISP_WIN_GEOM LiveGeom;

      Power = RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER2, RkgDispReadSysStatus0(Disp));
      if (Power != RKG_DISP_MPO_CL_PD_OK) {
        RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_POWER);
        GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch skipped (%s): cluster2 power domain off (%s); no writes",
               Tag, RkgDispCalcMpoClPowerName(Power));
        return FALSE;
      }
      UseAfbc = (OpenHow == RKG_DISP_DESK_OPEN_AFBC) ? TRUE : FALSE;
      Format = (UseAfbc && CurFormat != 0u) ? CurFormat : RKG_DISP_FMT_A8R8G8B8;
      RkgDispCalcGeomIdentity(Ww, Wh, Wp, &LiveGeom);
      N = RkgDispVop2WinTable(Disp, RKG_DISP_WIN_CLUSTER2, &LiveGeom,
                              UseAfbc ? RKG_DISP_LAYOUT_AFBC : RKG_DISP_LAYOUT_LINEAR, Format, Ww, Wh, LivePa, NULL,
                              W, RKG_DISP_MPO_CL_AFBC_WRITES, &TWhy);
      if (N == 0u) {
        RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_TABLE);
        RkgDispVop2WinTableWhyLog("port 0 desktop switch skipped", RKG_DISP_WIN_CLUSTER2, &TWhy);
        return FALSE;
      }
      // 转换位与翻页的整张表、第二个口的绑定同一口径：按本口在出的线路编码并进 CTRL0 那一笔。
      (VOID)RkgDispCalcWinTableYuv(W, N, RKG_DISP_WIN_CLUSTER2, RkgDispWireEncodingNow(Disp, RKG_DISP_PORT0),
                                   RkgDispCalcYuvCsc(Disp->Tgt[RKG_DISP_PORT0].SetTimingColorSpace));
    }
    // 最后一笔：ESMART2 的 WIN_EN 清 0（读改写，只动 bit0；格式位是共享位，关窗口不动它们——与关窗两笔同一口径）。
    W[N].Off = E2Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
    W[N].Mask = RKG_DISP_LAYER_WIN_EN;
    W[N].Val = 0u;
    N++;
    // 层序与混合器：CLUSTER2 换到槽 6（桌面在叠加窗口之上），ESMART2 降到槽 4（层 2），与窗口同一笔提交。
    NTab = N;
    (VOID)RkgDispPort0OrderAppend(Disp, RKG_DISP_WIN_CLUSTER2, Tag, W, &N, RTL_NUMBER_OF(W));
    GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 desktop switch -> cluster2 (%s): esmart2 mst 0x%08lx act_info 0x%08lx "
           "vir 0x%08lx (window %lux%lu pitch %lu), %lu writes: cluster2 @0x%04lx opens with the same geometry and "
           "address%s, esmart2 @0x%04lx win_en -> 0, one cfg_done", Tag, (ULONG)LivePa, (ULONG)ActInfo, (ULONG)Vir,
           (ULONG)Ww, (ULONG)Wh, (ULONG)Wp, (ULONG)N, (ULONG)ClWin.Offset, UseAfbc ? " (afbc table)" : "",
           (ULONG)E2Win.Offset);
  } else {
    // 反向的四笔。当端口 0 正在扫描出帧时，地址取 CLUSTER2 的 MST 读回值（正在扫描的缓冲），不可用时回退至固件帧缓冲；
    // 当端口 0 处于不出帧态（反向换窗仅用于停机交还且 VP2 无像素时钟）时，直接取可用的固件帧缓冲 FwScanPa，不将第 2 段的
    // CLUSTER2 地址写入 0x1c14 影子寄存器，避免拔线停机在影子寄存器残留即将释放的第 2 段地址，也避免插线停机唤醒第 1 笔
    // CFG_DONE 按 4K60 几何越界扫描 1080p 缓冲。两个候选均不可用时将 MST 一笔改为同值写。
    uint32_t E2Ctrl;

    // 停设备开域超时（PwrPdOff 仍为 1）时 CLUSTER2 的域可能关着：那时它不出画面，读它的块会使整机停止响应。这一次不读
    // 它的 MST、不写它的两个使能位、不读回，地址取固件帧缓冲（与不出帧时同一取法），只开 ESMART2、换层序。PwrPdOff 为 0
    // （缺省配置）时不读任何寄存器，写组逐笔不变。
    ClDown = RkgDispPwrClusterDown(Disp, RKG_DISP_WIN_CLUSTER2, Tag);
    if (NoScan || ClDown) {
      LivePa = RkgDispCalcPort0DeskBackMst(1u, 0u, Disp->Post.FwScanPa);
    } else {
      uint32_t ClMst = RkgDispVop2ReadReg(Disp, ClWin.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF);

      if (RkgDispCalcScanAddrUsable(ClMst) == 0u) {
        GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch back (%s): cluster2 mst 0x%08lx is not a usable scan "
               "address; the mst write falls back to the firmware framebuffer 0x%08llx", Tag, (ULONG)ClMst,
               (ULONGLONG)Disp->Post.FwScanPa);
      }
      LivePa = RkgDispCalcPort0DeskBackMst(0u, ClMst, Disp->Post.FwScanPa);
    }
    E2Ctrl = RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF);
    if (SnapOk != 0u) {
      N = RkgDispCalcPort0DeskBackWrites(LivePa, E2SnapVal, E2SnapMask, W, RKG_DISP_MPO_CL_WRITES + 1u);
    } else {
      // 快照里没有 ESMART2 的 REGION0_CTRL：按现值只置 WIN_EN（返回 1），格式位保持现值。
      N = RkgDispCalcPort0DeskBackWrites(LivePa, E2Ctrl | RKG_DISP_LAYER_WIN_EN, RKG_DISP_LAYER_WIN_EN, W,
                                         RKG_DISP_MPO_CL_WRITES + 1u);
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch back (%s): the snapshot has no value for esmart2 "
             "region0_ctrl 0x%04lx; win_en is set on the current value 0x%08lx, format bits stay as they are", Tag,
             (ULONG)(E2Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF), (ULONG)E2Ctrl);
    }
    if (N == 0u) {
      return FALSE;                           // 常量表错了：防御
    }
    if (ClDown && N > 2u) {
      N = 2u;                                 // 只留 ESMART2 的两笔：关 CLUSTER2 的两笔落在关着的域上
    }
    if (LivePa == 0u) {
      // 两个地址都不可用：MST 那一笔换成"掩码 0"的同值写（写回现值，一个位都不改）。
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch back (%s): neither the cluster2 mst nor the firmware "
             "framebuffer is a usable scan address; esmart2's mst stays at 0x%08lx", Tag,
             (ULONG)RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF));
      W[0].Off = E2Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF;
      W[0].Mask = 0u;                         // 掩码 0 = 写回现值，不改任何位
      W[0].Val = 0u;
    }
    // 层序换回 ESMART2 桌面的布局（ESMART2 回槽 6），桌面混合器写成不透明，与窗口同一笔提交。
    NTab = N;
    (VOID)RkgDispPort0OrderAppend(Disp, RKG_DISP_WIN_ESMART2, Tag, W, &N, RTL_NUMBER_OF(W));
    GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 desktop switch back -> esmart2 (%s): %s 0x%08lx, %lu writes: "
           "esmart2 @0x%04lx opens with the %s address, cluster2 @0x%04lx %s, one cfg_done", Tag,
           (NoScan || ClDown) ? "firmware fb" : "cluster2 mst", (ULONG)LivePa, (ULONG)N, (ULONG)E2Win.Offset,
           (NoScan || ClDown) ? "firmware" : "live", (ULONG)ClWin.Offset,
           ClDown ? "is left as it is (its power domain is off, it does not scan)" : "closes");
  }

  // 写组连同本口 CFG_DONE 经中断同步一笔写完（与翻页串行），逐笔的写入值按软件缓存预算（RkgDispVop2GroupPredict）。
  // 掩码 0xFFFFFFFF 的整字写，掩码 0 的写回现值。
  RkgDispVop2GroupPredict(Disp, W, N, Wrote);
  for (I = 0; I < N; I++) {
    uint32_t Old = RkgDispVop2ReadCached(Disp, W[I].Off);
    PCSTR    Name;

    if (I >= NTab) {
      Name = RkgDispPort0ExtraName(W[I].Off);
    } else if (Fwd) {
      if (I + 1u >= NTab) {
        Name = "esmart2 win_en";
      } else if (UseAfbc) {
        Name = RkgDispClAfbcWriteName[I];
      } else {
        Name = RkgDispClWriteName[I];
      }
    } else {
      Name = (I == 0u) ? "esmart2 yrgb_mst" : ((I == 1u) ? "esmart2 region0_ctrl" :
             ((I == 2u) ? "cluster2 ctrl0 win_en" : "cluster2 cluster_ctrl en"));
    }
    GpuLog('I', RKG_DISP_LOG_VOP2 " desktop: %s @0x%04lx: 0x%08lx -> write 0x%08lx (mask 0x%08lx)",
           Name, (ULONG)W[I].Off, (ULONG)Old, (ULONG)Wrote[I], (ULONG)W[I].Mask);
  }

  // 一笔提交并等自清（VP2 在跑时位自清就是"配置已生效"；正向的前置已排除待机；反向在端口 0 不出帧时仅写影子寄存器与
  // 软件缓存，随随后整组写回或唤醒的 CFG_DONE 一并生效，不等不会自清的提交位）。
  (VOID)RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, N, NoScan ? RKG_DISP_SETTLE_NOWAIT : 0u, 0u, NULL, NULL, &Settle);
  Ok = Settle.Ok;
  Polls = Settle.Polls;
  ElapsedMs = Settle.ElapsedMs;

  if (Fwd) {
    // 读回比对：按写组逐笔（同一寄存器写了两笔的只比最后一笔，含 ESMART2 的 WIN_EN 那一笔）。提交没确认时影子寄存器
    // 读到的还是旧值，按失败走。只比窗口那几笔：追加的层序是共享寄存器（读回要等帧同步，不比），混合器的读回只记一行，
    // 不让它的不符把已经换好的桌面回滚。
    Bad = Ok ? RkgDispVop2GroupCheck(Disp, "port 0 desktop switch", W, NTab, Wrote, NULL, TRUE) : 0u;
    RkgDispPort0ExtraReadback(Disp, Tag, W, NTab, N, Wrote);
    if (Ok && Bad == 0u) {
      // 成功：提交确认之后才改记录。翻页的写点与中断读回从下一帧起按 CLUSTER2 的 MST（0x1410）。
      InterlockedExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], (LONG)RKG_DISP_WIN_CLUSTER2);
      // CLUSTER2 按线性表打开时记录"线性、ARGB8888"（21）；按 AFBC 表打开时记录 AFBC 与格式。
      InterlockedExchange(&Disp->Desk.DeskState[RKG_DISP_PORT0],
                          UseAfbc ? RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_AFBC, Format)
                                  : RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888));
      RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_OK);
      GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 desktop moved to cluster2 (%s): cfg_done confirmed (polls %lu %lu ms), "
             "readback matches (%lu %s write(s), esmart2 win_en 0); flips and the irq readback use mst 0x%04lx "
             "from the next frame", Tag, Polls, ElapsedMs, (ULONG)N, UseAfbc ? "afbc" : "cluster",
             (ULONG)RkgDispCalcDeskMstOff(RKG_DISP_PORT0, RKG_DISP_WIN_CLUSTER2));
      return TRUE;
    }
    RkgDispPort0DeskRecord(Disp, Dir, Ok ? RKG_DISP_DESK_R_MISMATCH : RKG_DISP_DESK_R_TIMEOUT);
    // 不一致的每一笔已由读回写过一行 W（名字、偏移、写入值、读回值）。
    if (Bad != 0u) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch to cluster2 FAILED (%s): cfg_done %s (polls %lu %lu ms), "
             "%lu mismatch(es) (see the readback lines above); writing back the snapshot (esmart2 on, cluster2 off), the "
             "desktop stays on esmart2", Tag, Ok ? "confirmed" : "TIMEOUT", Polls, ElapsedMs, (ULONG)Bad);
    } else {
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch to cluster2 TIMEOUT (%s): cfg_done not confirmed (polls "
             "%lu %lu ms), the shadow values may not have been taken; writing back the snapshot (esmart2 on, "
             "cluster2 off), the desktop stays on esmart2", Tag, Polls, ElapsedMs);
    }
    // 当场写回：快照里 ESMART2 的 REGION0_CTRL（WIN_EN 返回 1）加关 CLUSTER2 的两笔，层序换回 ESMART2 桌面的布局，
    // 再提交一次。
    N = RkgDispCalcPort0DeskRollbackWrites(E2SnapVal, E2SnapMask, W, RKG_DISP_MPO_CL_WRITES + 1u);
    if (N == 3u) {
      ULONG   Polls2 = 0;
      ULONG   Ms2 = 0;
      BOOLEAN Ok2;

      (VOID)RkgDispPort0OrderAppend(Disp, RKG_DISP_WIN_ESMART2, Tag, W, &N, RTL_NUMBER_OF(W));
      RkgDispVop2GroupPredict(Disp, W, N, Wrote);
      for (I = 0; I < N; I++) {
        GpuLog('I', RKG_DISP_LOG_VOP2 " desktop rollback: %s @0x%04lx: 0x%08lx -> write 0x%08lx (mask 0x%08lx)",
               (I == 0u) ? "esmart2 region0_ctrl" : ((I == 1u) ? "cluster2 ctrl0 win_en" :
               ((I == 2u) ? "cluster2 cluster_ctrl en" : RkgDispPort0ExtraName(W[I].Off))),
               (ULONG)W[I].Off, (ULONG)RkgDispVop2ReadCached(Disp, W[I].Off), (ULONG)Wrote[I], (ULONG)W[I].Mask);
      }
      (VOID)RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, N, 0u, 0u, NULL, NULL, &Settle);
      Ok2 = Settle.Ok;
      Polls2 = Settle.Polls;
      Ms2 = Settle.ElapsedMs;
      GpuLog(Ok2 ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port 0 desktop rollback (%s): cfg_done %s (polls %lu %lu ms), "
             "readback esmart2 win_en %lu, cluster2 ctrl0 0x%08lx, cluster_ctrl 0x%08lx; the record stays esmart2",
             Tag, Ok2 ? "confirmed" : "TIMEOUT", Polls2, Ms2,
             (ULONG)(RkgDispVop2ReadReg(Disp, W[0].Off) & RKG_DISP_LAYER_WIN_EN),
             (ULONG)RkgDispVop2ReadReg(Disp, W[1].Off), (ULONG)RkgDispVop2ReadReg(Disp, W[2].Off));
    } else {
      GpuLog('E', RKG_DISP_LOG_VOP2 " port 0 desktop rollback (%s): the snapshot has no value for esmart2 "
             "region0_ctrl (see the skip line above) and the cluster2 enables are left as the switch wrote them; "
             "the stop path's write back or a reboot recovers", Tag);
    }
    return FALSE;
  }

  // 反向：端口 0 处于不出帧态时影子寄存器与软件缓存已写入，不读回未生效的活动寄存器，直接迁移桌面记录并记 I 说明。
  // 端口 0 在出帧时按写入值逐笔读回比对；失败也把记录搬回 ESMART2（W 行带读回值），使整组写回与交回都按 ESMART2 寻址。
  if (NoScan) {
    InterlockedExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], (LONG)RKG_DISP_WIN_ESMART2);
    InterlockedExchange(&Disp->Desk.DeskState[RKG_DISP_PORT0],
                        RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888));
    RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_OK);
    GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 desktop switch back to esmart2 (%s): port 0 is not scanning "
           "(PortPowerOff %lu, Port0LeftOff %ld, Port0VpStandby %ld), %lu write(s) written to shadow without waiting "
           "for cfg_done (readback esmart2 mst 0x%08lx, takes effect when vp2 wakes); the write back and the handover "
           "address esmart2 again",
           Tag, Disp->Mon.PortPowerOff[RKG_DISP_PORT0], InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
           InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0), (ULONG)N,
           (ULONG)RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF));
    return TRUE;
  }
  Bad = RkgDispVop2GroupCheck(Disp, "port 0 desktop switch back", W, NTab, Wrote, NULL, Ok);
  if (Ok) {
    RkgDispPort0ExtraReadback(Disp, Tag, W, NTab, N, Wrote);
  }
  if (Ok && Bad == 0u) {
    InterlockedExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], (LONG)RKG_DISP_WIN_ESMART2);
    // ESMART2 按线性表打开，布局记录回到"线性、ARGB8888"（21），不记 0（未记录）。
    InterlockedExchange(&Disp->Desk.DeskState[RKG_DISP_PORT0],
                        RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888));
    RkgDispPort0DeskRecord(Disp, Dir, RKG_DISP_DESK_R_OK);
    GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 desktop moved back to esmart2 (%s): cfg_done confirmed (polls %lu %lu ms), "
           "readback matches (mst 0x%08lx, win_en 1, %s); the write back and the handover address esmart2 again", Tag,
           Polls, ElapsedMs, (ULONG)RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF),
           ClDown ? "cluster2 not touched: its power domain is off" : "cluster2 en 0");
    return TRUE;
  }
  RkgDispPort0DeskRecord(Disp, Dir, Ok ? RKG_DISP_DESK_R_MISMATCH : RKG_DISP_DESK_R_TIMEOUT);
  InterlockedExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], (LONG)RKG_DISP_WIN_ESMART2);
  // 记录搬回 ESMART2，布局记录也回到"线性、ARGB8888"（21），不记 0（未记录）。
  InterlockedExchange(&Disp->Desk.DeskState[RKG_DISP_PORT0],
                      RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888));
  // CLUSTER2 的域关着时不读它的两个寄存器，行里写 0 并注明。
  GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop switch back to esmart2 NOT confirmed (%s): cfg_done %s (polls %lu "
         "%lu ms), %lu mismatch(es), readback esmart2 mst 0x%08lx (win_en %lu), cluster2 ctrl0 0x%08lx, cluster_ctrl "
         "0x%08lx%s; the record moves back anyway so the write back and the handover keep addressing esmart2", Tag,
         Ok ? "confirmed" : "TIMEOUT", Polls, ElapsedMs, (ULONG)Bad,
         (ULONG)RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF),
         (ULONG)(RkgDispVop2ReadReg(Disp, E2Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF) & RKG_DISP_LAYER_WIN_EN),
         ClDown ? 0ul : (ULONG)RkgDispVop2ReadReg(Disp, ClWin.Offset + RKG_DISP_MPO_CL_CTRL0_OFF),
         ClDown ? 0ul : (ULONG)RkgDispVop2ReadReg(Disp, ClWin.Offset + RKG_DISP_MPO_CL_CTRL_OFF),
         ClDown ? " (cluster2 not read: its power domain is off)" : "");
  return FALSE;
}

// 两个桌面窗口都不出画面时，把第一个口的桌面记录从 ESMART2 搬到 CLUSTER2（判定见 RkgDispCalcPort0DeskClosedPlan）。
// 两个调用点：
//   - 接管（RkgDispCalcPort0DeskTakeoverHow 回 CLOSED，Geom 为 NULL）：VP2 不出帧（固件没让 PHY0 出像素时钟等），或接管
//     为分页已关掉桌面窗口。屏幕上没有桌面窗口的画面，在启动 GPU 设备时就定下 CLUSTER2，硬件标志与源模式从一开始按
//     Cluster 窗口报；端口 0 由系统第一次提交按六步点亮，翻页按新主表面把 CLUSTER2 的整张表写进一笔 CFG_DONE。
//   - 换模式第 6 步（桌面窗口已关、提交位已自清，Geom 是要记的新几何，按 Cluster 类核对缩放）：整组写回（换模式失败、
//     10 秒重写回、唤醒）把记录搬回 ESMART2 之后，在这里搬回。
//   - 整组写回之后不经第 6 步的提交（dispout_vidpn.c 的 RkgDispCommitPort0DeskReclaim：提交失败后只记回生效模式、
//     时序不变的提交）：这时 ESMART2 被写回打开、扫着固件帧缓冲，由本函数的写组关掉；Geom 是随后翻页要写的几何。
//   - 10 秒重写回线程按快照写回成功之后（RkgDispPort0DeskToClusterLive，Geom 为 NULL）：与上一条同样关掉 ESMART2；线程与
//     每帧翻页并发，写组与改记录放在同一个中断同步例程里（RkgDispPort0DeskLiveRun）。
// 写组：CLUSTER2 的两个使能位与 ESMART2 的 WIN_EN 清 0、层序把 CLUSTER2 放到桌面槽并写桌面混合器
// （RkgDispPort0OrderAppend，与接管换窗同一份），一笔 CFG_DONE。ESMART2 那一笔在第 6 步是同值写（第 6 步已关它）；接管时
// ESMART2 可能还是固件打开的样子，而此后关窗口与开窗口都只按记录动 CLUSTER2，层序又把 ESMART2 降成叠加平面的一层，
// 所以必须在这一笔里关掉。之后唯一打开 CLUSTER2 的是翻页的整张表。
// 端口 0 在出帧时等提交位自清，确认才改 DeskWin[0]；没确认时把层序按 ESMART2 写回，记录留在 ESMART2（两个窗口本来都关着，
// 窗口位不动）。端口 0 不出帧时（RkgDispPort0NotScanning）提交位不会自清：写组只进影子寄存器、不等，直接改记录，影子值随
// 六步点亮里的第一笔 CFG_DONE 生效（与停止设备时不出帧的反向换窗同一做法）。层序寄存器两个口共用、随 VP2 的帧同步生效：
// VP2 出帧之前第二个口若要改层序，不等这一笔（RkgDispVop2OvlApply 按 RkgDispPort0NotScanning 跳过 VP2），以最后写入的
// 层序为底改写，生效端口改为 VP1，这一笔随第二个口的帧同步生效。
// DeskState[0]（窗口上一次按哪种布局与格式打开）这里不改：这一笔没有按任何布局打开窗口；记录在 ESMART2 时它只会是线性
// ARGB8888 或 0（未记录），两者都如实表示"没有按 AFBC 打开过"，打开 CLUSTER2 的翻页整张表按送来的缓冲写它。接管时的正向
// 换窗要改 DeskState，是因为它当场按线性或 AFBC 表打开了 CLUSTER2。
// PASSIVE；接管时在 StartDevice 的单线程里，第 6 步与提交里的搬回调用方持 Disp->Lock（只在 CommitVidPn、
// SetTimingsFromVidPn 与 SetPowerState 里走，WDDM 在这几个调用期间不调别的 DDI），三处都与每帧翻页互斥；重写回线程的
// 那一处不与翻页互斥，走并发版本。
// 返回 TRUE = 记录已是 CLUSTER2。
//
// 第 6 步每次换模式都走到这里：没搬成的原因（结果码）同一个只在第一次写 W 行（位图 DeskClosedSeen），之后只计数
// （DeskSwTries[0] 与 DeskSwOk[0] 之差、DeskSwLastResult，进 0xE03 尾块）。
static BOOLEAN
RkgDispPort0DeskClosedFirst (_Inout_ PRKG_DISP Disp, _In_ uint32_t Result)
{
  LONG Bit = (LONG)(1u << (Result & 31u));

  return ((InterlockedOr(&Disp->Desk.DeskClosedSeen, Bit) & Bit) == 0) ? TRUE : FALSE;
}

// 与翻页并发时的版本（RkgDispPort0DeskToClusterLive）用的同步例程（DIRQL，持中断锁）：写组与本口 CFG_DONE 写进去之后，
// 在同一个同步例程里作废层 0 几何记录（同 RkgDispDeskClose）并把桌面记录设为 CLUSTER2。翻页在中断同步里执行，所以它要么
// 整笔在这之前（按 ESMART2 写，随后被这一组关掉），要么整笔在这之后（按 CLUSTER2 写整张表打开它），看不到"窗口已关、
// 记录还是 ESMART2"的中间态，不会按 ESMART2 的整张表把它重新打开。只写寄存器与原子量，不拿锁、不写日志。
static BOOLEAN
RkgDispPort0DeskLiveRun (_In_ PVOID Ctx)
{
  RKG_DISP_VOP2_COMMIT *C = (RKG_DISP_VOP2_COMMIT *)Ctx;

  (VOID)RkgDispVop2CommitRun(C);
  InterlockedIncrement(&C->Disp->Desk.DeskL0Seq[RKG_DISP_PORT0]);
  C->Disp->Desk.DeskL0[RKG_DISP_PORT0].Valid = 0u;
  InterlockedIncrement(&C->Disp->Desk.DeskL0Seq[RKG_DISP_PORT0]);
  InterlockedExchange((volatile LONG *)&C->Disp->Desk.DeskWin[RKG_DISP_PORT0], (LONG)RKG_DISP_WIN_CLUSTER2);
  return TRUE;
}

static BOOLEAN RkgDispPort0DeskToCluster(_Inout_ PRKG_DISP Disp, _In_opt_ const RKG_DISP_WIN_GEOM *Geom, _In_ PCSTR Where,
                                         _In_ BOOLEAN Live);

BOOLEAN
RkgDispPort0DeskToClusterClosed (_Inout_ PRKG_DISP Disp, _In_opt_ const RKG_DISP_WIN_GEOM *Geom, _In_ PCSTR Where)
{
  return RkgDispPort0DeskToCluster(Disp, Geom, Where, FALSE);
}

BOOLEAN
RkgDispPort0DeskToClusterLive (_Inout_ PRKG_DISP Disp, _In_ PCSTR Where)
{
  return RkgDispPort0DeskToCluster(Disp, NULL, Where, TRUE);
}

// 两个入口的本体。Live 为 FALSE 时调用方保证此刻没有翻页（见上面的注释）；为 TRUE 时与翻页并发（10 秒重写回线程）：
// 写组、提交与改记录在同一个同步例程里做（RkgDispPort0DeskLiveRun），之后才在 PASSIVE 上等提交位自清，没确认也不回滚
// （记录已是 CLUSTER2，影子寄存器里的这一组随下一笔翻页的 CFG_DONE 生效，与翻页写的 CLUSTER2 整张表同一帧）。
static BOOLEAN
RkgDispPort0DeskToCluster (_Inout_ PRKG_DISP Disp, _In_opt_ const RKG_DISP_WIN_GEOM *Geom, _In_ PCSTR Where,
                           _In_ BOOLEAN Live)
{
  RKG_DISP_WIN_WRITE   W[3u + RKG_DISP_P0SW_EXTRA];
  uint32_t             Wrote[3u + RKG_DISP_P0SW_EXTRA];
  RKG_DISP_VOP2_SETTLE Settle;
  uint32_t             SnapVal = 0;
  uint32_t             SnapMask = 0;
  uint32_t             Power;
  uint32_t             Scale;
  uint32_t             Plan;
  uint32_t             N;
  uint32_t             NTab;
  uint32_t             I;
  const char          *Why = NULL;
  PCSTR                Tag = (Where != NULL) ? Where : "unknown";
  BOOLEAN              NoScan;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  if (RkgDispVop2DeskWin(Disp, RKG_DISP_PORT0) != RKG_DISP_WIN_ESMART2) {
    return (RkgDispVop2DeskWin(Disp, RKG_DISP_PORT0) == RKG_DISP_WIN_CLUSTER2) ? TRUE : FALSE;
  }
  Power = RkgDispCalcMpoClusterPower(RKG_DISP_WIN_CLUSTER2, RkgDispReadSysStatus0(Disp));
  // 接管时还没有提交过的几何：此后枚举、核对与提交都按记录取窗口类别，系统提交的缩放本来就在 Cluster 能做的范围里。
  Scale = (Geom != NULL) ? RkgDispCalcScaleGeomFits(RKG_DISP_SCALE_WIN_CLUSTER, Geom) : RKG_DISP_SCALE_OK;
  Plan = RkgDispCalcPort0DeskClosedPlan(Disp->Desk.DeskCluster, RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa),
                                        (Disp->Post.Port0Snap.Valid != 0 && RkgDispPort0DeskSnapCtrl(Disp, &SnapVal, &SnapMask))
                                            ? 1u
                                            : 0u,
                                        Disp->Post.Port0Snap.ClusterValid, RKG_DISP_WIN_ESMART2,
                                        (Power == RKG_DISP_MPO_CL_PD_OK) ? 1u : 0u, Scale, &Why);
  if (Plan != RKG_DISP_DESK_R_OK) {
    if (Plan != RKG_DISP_DESK_R_OFF) {
      RkgDispPort0DeskRecord(Disp, 0u, Plan);
      if (RkgDispPort0DeskClosedFirst(Disp, Plan)) {
        GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop stays on esmart2 (%s): %s (DeskCluster 0x%lx, firmware scan "
               "address 0x%016llx, snapshot valid %lu cluster items %lu, cluster2 power %s, window %lux%lu -> rect "
               "%lux%lu on cluster: %s); the dwm primary surface stays linear and the source modes have no 10-bit "
               "format; later calls with the same reason only count", Tag,
               (Why != NULL) ? Why : RkgDispCalcDeskSwName(Plan), Disp->Desk.DeskCluster, (ULONGLONG)Disp->Post.FwScanPa,
               Disp->Post.Port0Snap.Valid, Disp->Post.Port0Snap.ClusterValid, RkgDispCalcMpoClPowerName(Power),
               (Geom != NULL) ? (ULONG)Geom->SrcW : 0ul, (Geom != NULL) ? (ULONG)Geom->SrcH : 0ul,
               (Geom != NULL) ? (ULONG)Geom->Plan.DstW : 0ul, (Geom != NULL) ? (ULONG)Geom->Plan.DstH : 0ul,
               (Geom != NULL) ? RkgDispCalcScaleName(Scale) : "no geometry yet");
      }
    }
    return FALSE;
  }
  NoScan = RkgDispPort0NotScanning(Disp);
  N = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER2, 0u, W, 2u);
  N += RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_ESMART2, 0u, &W[N], 1u);
  NTab = N;
  (VOID)RkgDispPort0OrderAppend(Disp, RKG_DISP_WIN_CLUSTER2, Tag, W, &N, RTL_NUMBER_OF(W));
  RkgDispVop2GroupPredict(Disp, W, N, Wrote);
  for (I = 0; I < N; I++) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " desktop to cluster2 (%s): %s @0x%04lx: 0x%08lx -> write 0x%08lx (mask 0x%08lx)", Tag,
           (I + 1u < NTab) ? "cluster2 enable" : ((I + 1u == NTab) ? "esmart2 win_en" : RkgDispPort0ExtraName(W[I].Off)),
           (ULONG)W[I].Off, (ULONG)RkgDispVop2ReadCached(Disp, W[I].Off), (ULONG)Wrote[I], (ULONG)W[I].Mask);
  }
  if (Live) {
    RKG_DISP_VOP2_COMMIT C;
    PGPU_DEVICE          Dev = Disp->Owner;
    ULONG                Polls = 0;
    ULONG                Ms = 0;
    BOOLEAN              Done = FALSE;

    C.Disp = Disp;
    C.CfgDone = RkgDispPortHw[RKG_DISP_PORT0].CfgDone;
    C.W = W;
    C.N = N;
    KeMemoryBarrier();
    // 中断没连上（启动前、停止后）时没有并发的翻页与 ISR：直接做。
    if (Dev == NULL || !Dev->IrqConnected || !RkgDxgkSynchronize(Dev, RkgDispPort0DeskLiveRun, &C)) {
      (VOID)RkgDispPort0DeskLiveRun(&C);
    }
    RkgDispPort0DeskRecord(Disp, 0u, RKG_DISP_DESK_R_OK);
    if (!NoScan) {
      Done = RkgDispVpPollCfgDone(Disp, RKG_DISP_PORT0, &Polls, &Ms);
    }
    GpuLog((Done || NoScan) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " port 0 desktop record moved to cluster2 (%s): esmart2 and "
           "cluster2 closed and the cluster2 layer order (%lu write(s)) went out in the same interrupt-synchronized "
           "call that switched the record, so a concurrent flip sees either esmart2 before or cluster2 after; cfg_done "
           "%s (polls %lu %lu ms); the next flip writes the whole cluster2 table with the main surface", Tag, (ULONG)N,
           NoScan ? "not waited (port 0 is not scanning)" : (Done ? "confirmed" : "NOT confirmed, the writes take effect "
           "with the next flip's cfg_done"), Polls, Ms);
    return TRUE;
  }
  (VOID)RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, N, NoScan ? RKG_DISP_SETTLE_NOWAIT : 0u, 0u, NULL, NULL, &Settle);
  if (Settle.Ok) {
    if (!NoScan) {
      RkgDispPort0ExtraReadback(Disp, Tag, W, NTab, N, Wrote);
    }
    // 两个窗口都关了：清"上一次写进桌面窗口的层 0 几何"，下一笔翻页因此写整张表打开 CLUSTER2（同 RkgDispDeskClose）。
    InterlockedIncrement(&Disp->Desk.DeskL0Seq[RKG_DISP_PORT0]);
    Disp->Desk.DeskL0[RKG_DISP_PORT0].Valid = 0u;
    InterlockedIncrement(&Disp->Desk.DeskL0Seq[RKG_DISP_PORT0]);
    InterlockedExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT0], (LONG)RKG_DISP_WIN_CLUSTER2);
    RkgDispPort0DeskRecord(Disp, 0u, RKG_DISP_DESK_R_OK);
    if (NoScan) {
      GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 desktop record moved to cluster2 (%s): port 0 is not scanning "
             "(PortPowerOff %lu, Port0LeftOff %ld, Port0VpStandby %ld), %lu write(s) (esmart2 and cluster2 closed, "
             "cluster2 layer order) written to shadow without waiting for cfg_done, they take effect with the first "
             "cfg_done once vp2 scans out; the flip after the mode set writes the whole cluster2 table, afbc scanout "
             "and the 10-bit source modes are reported from now on", Tag, Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
             InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
             InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0), (ULONG)N);
    } else {
      GpuLog('I', RKG_DISP_LOG_VOP2 " port 0 desktop record moved to cluster2 (%s): esmart2 and cluster2 are both "
             "closed, cfg_done confirmed (polls %lu %lu ms, %lu write(s)); the next flip writes the whole cluster2 table "
             "with the new main surface, afbc and 10-bit scanout follow the cluster window", Tag, Settle.Polls,
             Settle.ElapsedMs, (ULONG)N);
    }
    return TRUE;
  }
  // 没确认（或写组没能发出）：影子寄存器可能还没取新值。层序按 ESMART2 写回（窗口位不动，两个窗口本来就关着），记录留在
  // ESMART2。
  RkgDispPort0DeskRecord(Disp, 0u, RKG_DISP_DESK_R_TIMEOUT);
  N = 0u;
  (VOID)RkgDispPort0OrderAppend(Disp, RKG_DISP_WIN_ESMART2, Tag, W, &N, RTL_NUMBER_OF(W));
  {
    RKG_DISP_VOP2_SETTLE Back;

    (VOID)RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, N, NoScan ? RKG_DISP_SETTLE_NOWAIT : 0u, 0u, NULL, NULL, &Back);
    if (RkgDispPort0DeskClosedFirst(Disp, RKG_DISP_DESK_R_TIMEOUT)) {
      GpuLog('W', RKG_DISP_LOG_VOP2 " port 0 desktop record stays on esmart2 (%s): cfg_done not confirmed (polls %lu "
             "%lu ms, settle bad %lu) for the cluster2 layer order; the esmart2 layer order is written back "
             "(%lu write(s), cfg_done %s); the dwm primary surface stays linear and the source modes have no 10-bit "
             "format; later timeouts only count", Tag, Settle.Polls, Settle.ElapsedMs, (ULONG)Settle.Bad, (ULONG)N,
             Back.Ok ? "confirmed" : "TIMEOUT");
    }
  }
  return FALSE;
}

// 0xE03 尾块的填充：搬计数与记录，不读寄存器。Disp 为空时整块清 0 并写好 Size/Version。
VOID
RkgDispDeskStateFill (_In_ PRKG_DISP Disp, _Out_ RKG_DISP_DESK_STATE *Out)
{
  LONG Dir;
  LONG Result;

  if (Out == NULL) {
    return;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Size = sizeof(*Out);
  Out->Version = RKG_DISP_DESK_STATE_VERSION;
  if (Disp == NULL) {
    return;                                   // 没有显示上下文：整块留 0
  }
  Out->DeskCluster = Disp->Desk.DeskCluster;
  Out->Port0Win = RkgDispVop2DeskWin(Disp, RKG_DISP_PORT0);
  Out->Port1Win = RkgDispVop2DeskWin(Disp, RKG_DISP_PORT1);
  Out->FwdTries = (ULONG)InterlockedCompareExchange(&Disp->Desk.DeskSwTries[0], 0, 0);
  Out->FwdOk = (ULONG)InterlockedCompareExchange(&Disp->Desk.DeskSwOk[0], 0, 0);
  Out->BackTries = (ULONG)InterlockedCompareExchange(&Disp->Desk.DeskSwTries[1], 0, 0);
  Out->BackOk = (ULONG)InterlockedCompareExchange(&Disp->Desk.DeskSwOk[1], 0, 0);
  Dir = InterlockedCompareExchange(&Disp->Desk.DeskSwLastDir, 0, 0);
  Out->LastDir = (Dir < 0) ? 0xFFu : (ULONG)Dir;
  Result = InterlockedCompareExchange(&Disp->Desk.DeskSwLastResult, 0, 0);
  Out->LastResult = (ULONG)Result;
  (VOID)RtlStringCbCopyNA(Out->LastWhy, sizeof(Out->LastWhy), Disp->Desk.DeskSwLastWhy, sizeof(Out->LastWhy) - 1);
}

// =====================================================================================================================
// DPA-OUT-TGT-SET：目标 2（DP）的视频端口 VP0
// =====================================================================================================================
// VP0 不属任何 HDMI 口（RKG_DISP_PORT_COUNT 的两项是 VP2 与 VP1），所以这一节按视频端口号写，不经过按口定长的表
// （RkgDispPortHw、VpEntry）。写入仍走本文件的访问层与写点：RkgDispVop2WriteTable 把整组写进影子寄存器，
// RkgDispVop2CommitSyncDone 在中断同步里发出写组并写 VP0 的 CFG_DONE。
//
// 点亮顺序照 docs/usbc-dp/output/target/design.md 的"换模式与点亮"第 3～5 步：DSP_CLK_CTRL 的 core 与 out 分频（RGB
// 四像素模式）→ VP0 的五个时序寄存器、DSP_CTRL 整字、背景与 OVL_CTRL 的本 VP 位 → CLUSTER0 的桌面窗口 → DSP_IF_EN 的
// DP0 字段与 DSP_IF_POL 的同步极性（读改写，保留 bit28）→ 一笔 CFG_DONE，等提交位自清。接口位排在写组最后：它们不是
// 影子寄存器，写下去立即生效，放在最后使读改写的窗口最短。
//
// 第 4 步的窗口只在有扫描地址时写：系统先提交模式、再送扫描地址，第一次提交时地址可能还不属于这次提交（翻页路径在
// 送地址时按整张表补绑），这时 VP0 只出背景色。
//
// 窗口的写表按 CLUSTER0 排：Cluster 的两张表（线性 13 笔、AFBC 20 笔，RkgDispCalcMpoClusterOpenWrites /
// RkgDispCalcMpoClusterAfbcWrites）接 CLUSTER0～3，CLUSTER0 的总线 0、读通道 2/3 与父域电源位都在窗口表与
// 电源核对里（dispout_mpo_calc.c），本文件只填几何入参。

// CLUSTER0 的读通道号、总线与电源位取自 dispout_mpo_calc.c 的窗口表与电源核对（总线 0、YRGB 2、UV 3，父域 bit8）。
// 归属与槽在建立显示上下文时按"目标 2 不在已提交拓扑"写过（VP0 没有槽、CLUSTER0 归第二个口）；目标 2 点亮之前由
// RkgDispCluster0Move 把它搬回 VP0（VP0 槽 0、CLUSTER0 归 VP0），这里点亮之前只读核对。
#define RKG_DISP_VP0_DESK_WIN    RKG_DISP_WIN_CLUSTER0

// 点亮 VP0 的写组容量：DSP_CLK_CTRL 1 笔、时序 5 笔（目标 2 只走逐行，隔行模式在 RkgDispCalcDpVpTiming 返回 0）、
// DSP_CTRL 1 笔、OVL_CTRL 与背景 2 笔、后处理 5 笔、窗口 13 笔、Cluster 的混合级 4 笔，共 31 笔，一笔 CFG_DONE
// 提交，不超过 RKG_DISP_VOP2_GROUP_MAX。接口位不在本组，另起一笔提交。
// AFBC 的窗口表是 20 笔，与这 14 笔（时钟、时序、后处理）加上混合级共 38 笔，超过组上限：那一支把窗口与混合级
// 单独排一组提交（RKG_DISP_VP0_CLUSTER_WRITES），线性仍是一组 31 笔（与改动前逐笔相同）。
#define RKG_DISP_VP0_LIGHT_WRITES \
  (1u + RKG_DISP_VP_WRITE_COUNT + 1u + 2u + RKG_DISP_VP_POST_WRITES + RKG_DISP_MPO_CL_WRITES + \
   RKG_DISP_MPO_MIX_COUNT)
// AFBC 窗口与它的混合级一组提交的容量：20 + 4 = 24 笔，不超过 RKG_DISP_VOP2_GROUP_MAX。
#define RKG_DISP_VP0_CLUSTER_WRITES  (RKG_DISP_MPO_CL_AFBC_WRITES + RKG_DISP_MPO_MIX_COUNT)

// CLUSTER0 的桌面窗口写表（线性 13 笔或 AFBC 20 笔，XRGB8888）。窗口表由 RkgDispVop2WinTable 排：线性的几何按
// RkgDispCalcDeskLinearGeom、AFBC 按 RkgDispCalcDeskAfbcGeom 填，读通道号取池的同一张表（CLUSTER0 在总线 0、2/3），
// 电源核对读 SYS_STATUS0 实值。几何按 1:1 走：源宽高等于本口有效区、线性行距取主表面的分配行距，AFBC 的缓冲宽高
// 取分配。回笔数，0 = 参数不合格，*Why 写出不满足的那一项。任意 IRQL，不拿锁。
static uint32_t
RkgDispVp0DeskTable (_In_ PRKG_DISP Disp, _In_ const RKG_DISP_WIN_GEOM *Geom, _In_ uint32_t Layout,
                     _In_ uint32_t Format, _In_ uint32_t BufW, _In_ uint32_t BufH, _In_ ULONG64 Pa,
                     _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max, _Out_ RKG_DISP_WRITE_WHY *Why)
{
  uint32_t Span;

  RtlZeroMemory(Why, sizeof(*Why));
  if (Out == NULL || Max < RKG_DISP_MPO_CL_AFBC_WRITES) {
    Why->Field = "window write buffer";
    Why->Value = Max;
    Why->Need = "at least";
    Why->HasLimit = 1u;
    Why->Limit = RKG_DISP_MPO_CL_AFBC_WRITES;
    return 0;
  }
  if (Geom == NULL || Geom->Plan.Result != RKG_DISP_SCALE_OK || Geom->SrcW == 0u || Geom->SrcH == 0u ||
      Geom->SrcW != Geom->DstW || Geom->SrcH != Geom->DstH || RkgDispCalcLayerGeom(Geom, &Span) == 0u) {
    Why->Field = "window geometry";
    Why->Value = (Geom != NULL) ? ((uint64_t)Geom->SrcW << 32) | Geom->SrcH : 0u;
    Why->Need = "a 1:1 identity geometry with a usable source size, pitch and span";
    return 0;
  }
  if (Layout == RKG_DISP_LAYOUT_AFBC && (Format == 0u || BufW == 0u || BufH == 0u)) {
    Why->Field = "afbc buffer description";
    Why->Value = ((uint64_t)BufW << 32) | BufH;
    Why->Need = "a nonzero format, allocation width and height for an afbc flip";
    return 0;
  }
  // 层 0 几何传 NULL：CLUSTER0 只按上面核过的 1:1 几何排整张表（NULL 是 RkgDispVop2WinTable 的不缩放一支，AFBC 表
  // 照常与厂商取值比）。VP0 没有按复合几何写层 0 的路径：目标 2 的路径只接受同尺寸的 Identity。
  {
    uint32_t N = RkgDispVop2WinTable(Disp, RKG_DISP_VP0_DESK_WIN, Geom, Layout, Format, BufW, BufH, Pa, NULL, Out, Max,
                                     Why);

    // 重点亮写整张表也必须带着源的可见状态：否则隐藏期间的一次 D0/reset 恢复会把 CLUSTER0 以使能位 1 写回，
    // 系统仍认为源不可见。与每帧翻页的 RkgDispFlipDpTable 同一个判据；隐藏时地址与几何仍写进表，下一次置
    // 可见只需要打开使能位。
    if (N != 0u && Disp->Tgt[RKG_DISP_TGT_DP].Feed < RKG_DISP_SRC_COUNT &&
        InterlockedCompareExchange(&Disp->SrcHidden[Disp->Tgt[RKG_DISP_TGT_DP].Feed], 0, 0) != 0) {
      (VOID)RkgDispCalcWinTableHide(Out, N, RKG_DISP_WIN_CLUSTER0);
    }
    return N;
  }
}

// CLUSTER0 自己的混合级（CLUSTER0_MIX_*，0x610 起四个寄存器）：单窗口模式下 win0 是目标、win1 是全 0 的源，目标的
// 像素 Alpha 原样往主混合器传。取值与 CLUSTER1～3 的 RkgDispCalcMpoClusterMixWrites 同一个纯函数，偏移换 CLUSTER0。
// 回笔数（4）；参数不够时返回 0。
static uint32_t
RkgDispVp0MixWrites (_Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max)
{
  RKG_DISP_MPO_ALPHA_CFG Cfg;
  uint32_t               V[RKG_DISP_MPO_MIX_COUNT];
  uint32_t               I;

  if (Out == NULL || Max < RKG_DISP_MPO_MIX_COUNT) {
    return 0u;
  }
  Cfg.SrcPremul = 0u;
  Cfg.DstPremul = 0u;
  Cfg.SrcPixelAlpha = 0u;
  Cfg.DstPixelAlpha = 1u;
  Cfg.SrcGlobal = 0u;
  Cfg.DstGlobal = 0xFFFFu;
  if (RkgDispCalcMpoAlpha(&Cfg, V) == 0u) {
    return 0u;
  }
  for (I = 0u; I < RKG_DISP_MPO_MIX_COUNT; I++) {
    Out[I].Off = RKG_DISP_MPO_CLMIX_BASE + I * 4u;
    Out[I].Mask = RKG_DISP_LAYER_ANY;
    Out[I].Val = V[I];
  }
  return RKG_DISP_MPO_MIX_COUNT;
}

// 等 VP0 的 CFG_DONE 提交位自清：轮询 5 ms 一步、预算 100 ms（与两个口的 RkgDispVop2Wait 同一个预算）。PASSIVE。
static BOOLEAN
RkgDispVp0WaitCfgDone (_In_ PRKG_DISP Disp, _Out_ ULONG *Last, _Out_ ULONG *Polls, _Out_ ULONG *ElapsedMs)
{
  LARGE_INTEGER Interval;
  ULONG64       Start;
  ULONG64       Now;
  ULONG         Val = 0;
  ULONG         Poll = 0;
  BOOLEAN       Ok = FALSE;

  Interval.QuadPart = -(LONGLONG)(RKG_DISP_VOP2_POLL_INTERVAL_MS * 10000u);
  Start = KeQueryInterruptTimePrecise(&Now);
  for (;;) {
    Poll++;
    Val = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
    if ((Val & RKG_DISP_VOP2_CFG_DONE_VP0_BIT) == 0u) {
      Ok = TRUE;
      break;
    }
    Now = KeQueryInterruptTimePrecise(&Now);
    if (Now - Start >= (ULONG64)RKG_DISP_VOP2_POLL_TIMEOUT_MS * 10000ull) {
      break;
    }
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
  *Last = Val;
  *Polls = Poll;
  *ElapsedMs = (ULONG)((KeQueryInterruptTimePrecise(&Now) - Start) / 10000ull);
  return Ok;
}

// 一笔 VP0 的写组：写进影子寄存器、发 VP0 的 CFG_DONE（0x00018001）、等提交位自清、按写组读回。Tag 是日志里的
// 组名（"target 2 vp" / "target 2 cluster0"）。返回 TRUE = 已发出、提交位自清且读回一致；FALSE 时 *Step 置提交步、
// *Why 写原因。PASSIVE，不持 Disp->Lock（写组经中断同步发出）。
static BOOLEAN
RkgDispVp0CommitGroup (_Inout_ PRKG_DISP Disp, _In_ PCSTR Tag, _In_reads_(N) const RKG_DISP_WIN_WRITE *W,
                       _In_ ULONG N, _Out_ uint32_t *Step, _Out_ PCSTR *Why)
{
  uint32_t Pred[RKG_DISP_VOP2_GROUP_MAX];
  ULONG    Polls = 0;
  ULONG    ElapsedMs = 0;
  ULONG    Last = 0;
  ULONG    Bad;
  BOOLEAN  Ok;

  if (N == 0u || N > RKG_DISP_VOP2_GROUP_MAX) {
    if (Step != NULL) {
      *Step = RKG_DISP_DPSET_STEP_COMMIT;
    }
    if (Why != NULL) {
      *Why = "the write group is larger than the readback buffer";
    }
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: %s write group has %lu write(s), the readback buffer holds %u", Tag,
           (ULONG)N, (UINT)RKG_DISP_VOP2_GROUP_MAX);
    return FALSE;
  }
  RkgDispVop2GroupPredict(Disp, W, N, Pred);
  if (!RkgDispVop2CommitSyncDone(Disp, RKG_DISP_CFG_DONE_VP0, W, N)) {
    if (Step != NULL) {
      *Step = RKG_DISP_DPSET_STEP_COMMIT;
    }
    if (Why != NULL) {
      *Why = "the vp0 write group was not issued";
    }
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: %s write group was not issued (%lu write(s)), cfg_done 0x%08lx", Tag,
           (ULONG)N, (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE));
    return FALSE;
  }
  Ok = RkgDispVp0WaitCfgDone(Disp, &Last, &Polls, &ElapsedMs);
  if (!Ok) {
    if (Step != NULL) {
      *Step = RKG_DISP_DPSET_STEP_COMMIT;
    }
    if (Why != NULL) {
      *Why = "cfg_done poll timeout after the vp0 write group";
    }
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: %s cfg_done TIMEOUT (polls %lu %lu ms, cfg_done 0x%08lx): the registers "
           "may not have taken effect", Tag, Polls, ElapsedMs, Last);
    return FALSE;
  }
  Bad = RkgDispVop2GroupCheck(Disp, Tag, W, N, Pred, NULL, Ok);
  GpuLog((Bad == 0u) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " target 2: %s cfg_done confirmed (polls %lu %lu ms, cfg_done "
         "0x%08lx), %lu readback mismatch(es)", Tag, Polls, ElapsedMs, Last, (ULONG)Bad);
  if (Bad != 0u) {
    if (Step != NULL) {
      *Step = RKG_DISP_DPSET_STEP_COMMIT;
    }
    if (Why != NULL) {
      *Why = "the vp0 write group read back different values";
    }
    return FALSE;
  }
  return TRUE;
}

// 只改本目标视频端口 LINE_FLAG 的 NUM1（行标志 1 的比较行）并写本口的 CFG_DONE。NUM0（场有效结束行，由模式设置的
// 时序写组写）与 LINE_FLAG 的其余位不动：掩码只取 NUM1，底值取软件缓存。两个 HDMI 口经 RkgDispVop2Settle 发出写组并
// 等本口提交位自清，不比读回（LINE_FLAG 是影子寄存器，提交之前读到的仍是旧值）；目标 2 经 VP0 的写组，那一支另按
// 写组读回比对。返回 TRUE = 写组已发出且提交位已自清（目标 2 还要读回一致）。PASSIVE，调用方持 Disp->Lock，且只在口
// 在出帧时调（不在出帧时提交位不会自清，只会等满轮询预算）。
// NUM1 的掩码就是 NUM0 的掩码左移 16 位：两个字段同宽，改一处另一处编不过。
C_ASSERT(RKG_PFN_LINE_FLAG_NUM1 == (RKG_DISP_VOP2_VP_LINE_FLAG_NUM0 << RKG_PFN_LINE_FLAG_SHIFT));
BOOLEAN
RkgDispPfnWriteLine (_Inout_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t Line)
{
  RKG_DISP_WIN_WRITE   W;
  RKG_DISP_VOP2_SETTLE S;
  uint32_t             Step = 0u;
  PCSTR                Why = NULL;

  if (Disp == NULL || Disp->Vop2 == NULL || Target >= RKG_DISP_TGT_COUNT) {
    return FALSE;
  }
  W.Off = RKG_DISP_VOP2_VP_LINE_FLAG(RKG_DISP_VRR_TARGET_VP(Target));
  W.Mask = RKG_PFN_LINE_FLAG_NUM1;
  W.Val = (Line << RKG_PFN_LINE_FLAG_SHIFT) & RKG_PFN_LINE_FLAG_NUM1;
  if (Target == RKG_DISP_TGT_DP) {
    if (!RkgDispVp0CommitGroup(Disp, "periodic frame line flag", &W, 1u, &Step, &Why)) {
      GpuLog('W', RKG_DISP_LOG_PFN " target 2: line flag 1 line %lu not written: %s", (ULONG)Line,
             (Why != NULL) ? Why : "unknown");
      return FALSE;
    }
    return TRUE;
  }
  if (!RkgDispVop2Settle(Disp, Target, &W, 1u, 0u, 0u, NULL, NULL, &S)) {
    GpuLog('W', RKG_DISP_LOG_PFN " port %lu: line flag 1 line %lu not written (cfg_done did not self clear, "
           "polls %lu %lu ms, cfg_done 0x%08lx)", Target, (ULONG)Line, (ULONG)S.Polls, (ULONG)S.ElapsedMs,
           (ULONG)S.Last);
    return FALSE;
  }
  return TRUE;
}

// 目标 2（DP）点亮 VP0：换模式的第 3～5 步。ScanPa 为 0 时不写窗口（桌面未绑定，出背景色）。时序、后处理与
// CLUSTER0 的窗口共一笔 CFG_DONE（AFBC 表 20 笔装不进这一组时窗口与混合级另起一组），接口位的两笔单独一笔
// CFG_DONE；返回 TRUE = 各组都已生效且读回一致。FALSE 时 *Step 是失败的那一步（3 时序、4 窗口、5 提交）、*Why 是
// 静态原因串。PASSIVE，调用方不持 Disp->Lock（与两个口的点亮一样，写组经中断同步发出）。
BOOLEAN
RkgDispDpLightUp (_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode, _In_ ULONG64 ScanPa,
                  _In_ uint32_t Encoding, _In_ uint32_t Bits, _In_ uint32_t Csc, _In_ uint32_t CoreLog,
                  _In_ uint32_t OutLog, _Out_ uint32_t *Step, _Out_ PCSTR *Why)
{
  RKG_DISP_BASE_WRITE T[RKG_DISP_VP_TIMING_WRITES];
  RKG_DISP_WIN_WRITE  G[RKG_DISP_VP0_LIGHT_WRITES];
  RKG_DISP_WIN_WRITE  Y[RKG_DISP_YUV_VP_WRITES];
  RKG_DISP_WIN_WRITE  Wt[RKG_DISP_MPO_CL_AFBC_WRITES];
  RKG_DISP_WIN_WRITE  Mx[RKG_DISP_MPO_MIX_COUNT];
  RKG_DISP_WIN_WRITE  Wg[RKG_DISP_VP0_CLUSTER_WRITES];
  RKG_DISP_WIN_WRITE  IfW[2];
  RKG_DISP_WRITE_WHY  TWhy;
  RKG_DISP_WIN_GEOM   Geom;
  ULONG               Vp = RKG_DISP_VP0;
  ULONG               I;
  ULONG               N = 0;
  ULONG               WtN = 0;
  ULONG               MxN = 0;
  ULONG               WgN = 0;
  ULONG               Count;
  ULONG               Bad;
  ULONG               Polls = 0;
  ULONG               ElapsedMs = 0;
  ULONG               Last = 0;
  ULONG               LayerSel;
  ULONG               PortSel;
  ULONG               RbEn;
  ULONG               RbPol;
  uint32_t            BgOvlDly;
  uint32_t            BgDly = 0;
  uint32_t            Pol = 0;
  uint32_t            DspCtrl;
  uint32_t            ClkCtrl;
  uint32_t            Vnom = 0u;                              // 本次时序的总行数（周期帧通知的比较行要用）
  uint32_t            Layout = RKG_DISP_LAYOUT_LINEAR;
  uint32_t            Format = RKG_DISP_FMT_X8R8G8B8;
  uint32_t            BufW = 0u;
  uint32_t            BufH = 0u;
  uint32_t            Pitch;
  BOOLEAN             Ok;

  if (Step != NULL) {
    *Step = RKG_DISP_DPSET_STEP_VP;
  }
  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL || Disp->Vop2 == NULL) {
    if (Why != NULL) {
      *Why = "vop2 window not mapped";
    }
    return FALSE;
  }
  if (Mode == NULL) {
    if (Why != NULL) {
      *Why = "no mode";
    }
    return FALSE;
  }

  // 时序先算：模式不可用时一笔寄存器都不写。
  BgOvlDly = RkgDispCalcBgOvlDly(RkgDispVpReadPortMux(Disp, Vp), RKG_DISP_VOP2_NR_MIXERS);
  Count = RkgDispCalcDpVpTiming(Mode, BgOvlDly, T, RKG_DISP_VP_TIMING_WRITES, &BgDly, &Pol);
  if (Count != RKG_DISP_VP_WRITE_COUNT) {
    if (Why != NULL) {
      *Why = "mode cannot be programmed as vp0 timing";
    }
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: %ux%u timing cannot be programmed on vp0, no register written",
           (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay);
    return FALSE;
  }

  // 第 4 步：CLUSTER0 的窗口。地址为 0 时跳过，桌面等扫描地址的那一笔翻页再绑。地址来自喂目标 2 的那个源
  // （Tgt[2].Feed：源 2，或复制到目标 2 的源 0/1）的翻页，那块缓冲的布局、格式、分配宽高与行距由翻页记下
  // （RkgDispFlipDpSurface）：AFBC 的主表面按 AFBC 表写，线性按线性表写。
  // 没有记录（地址不属于这一笔翻页，或记录正在改写）时按线性、提交模式的宽高与主表面行距写。
  if (ScanPa != 0u) {
    Pitch = RkgDispCalcPrimaryPitch((uint32_t)Mode->HDisplay);
    if (RkgDispFlipDpSurface(ScanPa, &Layout, &Format, &BufW, &BufH, &Pitch) == 0u) {
      Layout = RKG_DISP_LAYOUT_LINEAR;
      Format = RKG_DISP_FMT_X8R8G8B8;
      BufW = (uint32_t)Mode->HDisplay;
      BufH = (uint32_t)Mode->VDisplay;
      Pitch = RkgDispCalcPrimaryPitch((uint32_t)Mode->HDisplay);
    }
    RkgDispCalcGeomIdentity((uint32_t)Mode->HDisplay, (uint32_t)Mode->VDisplay, Pitch, &Geom);
    WtN = RkgDispVp0DeskTable(Disp, &Geom, Layout, Format, BufW, BufH, ScanPa, Wt, RKG_DISP_MPO_CL_AFBC_WRITES,
                              &TWhy);
    if (WtN == 0u) {
      if (Step != NULL) {
        *Step = RKG_DISP_DPSET_STEP_WINDOW;
      }
      if (Why != NULL) {
        *Why = "the cluster0 window table was rejected";
      }
      GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: cluster0 %s window for %lux%lu at 0x%016llx rejected: %s = 0x%llx, "
             "needs %s", (Layout == RKG_DISP_LAYOUT_AFBC) ? "afbc" : "linear", (ULONG)Mode->HDisplay,
             (ULONG)Mode->VDisplay, (ULONGLONG)ScanPa, (TWhy.Field != NULL) ? TWhy.Field : "unknown",
             (ULONGLONG)TWhy.Value, (TWhy.Need != NULL) ? TWhy.Need : "");
      if (TWhy.HasLimit != 0u) {
        GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: cluster0 window limit 0x%llx", (ULONGLONG)TWhy.Limit);
      }
      return FALSE;
    }
    MxN = RkgDispVp0MixWrites(Mx, RKG_DISP_MPO_MIX_COUNT);
    if (MxN != RKG_DISP_MPO_MIX_COUNT) {
      if (Step != NULL) {
        *Step = RKG_DISP_DPSET_STEP_WINDOW;
      }
      if (Why != NULL) {
        *Why = "the cluster0 mixer table was rejected";
      }
      GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: cluster0 mixer write table failed (%lu of %u)", (ULONG)MxN,
             (UINT)RKG_DISP_MPO_MIX_COUNT);
      return FALSE;
    }
  }

  // 第 4 步（续）：CLUSTER0 的窗口按本次的线路格式并入 R2Y 与 CSC（只有 YCbCr 才置，RGB 时两位清 0）。并入写在整张表
  // 上；翻页每帧写同一张表时也这样并一次（dispout_flip.c 的 RkgDispFlipDpTable，编码与 CSC 取目标 2 的记录），两处
  // 取值相同。本函数只在送过扫描地址时写窗口（上面第 4 步），没有地址时窗口与转换位都由首帧翻页那张表写成。
  if (WtN != 0u) {
    (VOID)RkgDispCalcWinTableYuv(Wt, WtN, RKG_DISP_VP0_DESK_WIN, Encoding, Csc);
  }

  // 3～4：整组写入值。DSP_CLK_CTRL 的两个分频取 RkgDispCalcDpDclk 的 log2，DSP_CTRL 按本次编码与位深整字算，
  // OVL_CTRL 按编码写本 VP 的 YUV 位，背景 YCbCr 时写 YCbCr 黑（0x20010200）、RGB 时写 0。
  if (RkgDispCalcDpVpWrites(Vp, Encoding, CoreLog, OutLog, Y, RKG_DISP_YUV_VP_WRITES) != RKG_DISP_YUV_VP_WRITES) {
    if (Why != NULL) {
      *Why = "vp level writes do not fit";
    }
    return FALSE;
  }
  G[N] = Y[2];                                               // DSP_CLK_CTRL：core 与 out 分频的两个 log2
  ClkCtrl = Y[2].Val;
  N++;
  for (I = 0; I < Count; I++) {
    G[N].Off = T[I].Off;
    G[N].Mask = RKG_DISP_LAYER_ANY;
    G[N++].Val = T[I].Val;
    if (T[I].Off == RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp)) {
      Vnom = T[I].Val >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT;
    }
  }
  G[N].Off = RKG_DISP_VOP2_VP_DSP_CTRL(Vp);
  G[N].Mask = RKG_DISP_LAYER_ANY;
  DspCtrl = RkgDispCalcDpVpDspCtrl(Encoding, Bits, 0u, RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp)));
  G[N].Val = DspCtrl;
  N++;
  G[N++] = Y[0];                                             // OVL_CTRL：本 VP 的 YUV 位
  G[N++] = Y[1];                                             // DSP_BG：YCbCr 黑或 RGB 黑
  // 第 3 步的后处理：行场有效区与时序寄存器同值，缩放固定 1:1、无缩放模式，背景延迟只动 BG_MIX_CTRL 的 [31:24]。
  if (RkgDispCalcDpPostWrites(Mode, BgDly, &G[N], RKG_DISP_VP0_LIGHT_WRITES - N) != RKG_DISP_VP_POST_WRITES) {
    if (Why != NULL) {
      *Why = "the post-processing writes do not fit the write group";
    }
    return FALSE;
  }
  N += RKG_DISP_VP_POST_WRITES;
  // 没有扫描地址（WtN == 0）时对 CLUSTER0 一笔不写：窗口能不开靠的是各条收尾路径已经把它关净
  // （RkgDispDpDeskClose）。生效使能位仍读回 1 是这个不变量被破坏（收尾关窗没能生效，或收尾与翻页交错）的
  // 证据：VP0 一出帧硬件就按旧表扫已撤下的地址。这里把关窗写表并进同一组提交——有地址的点亮不写窗口的情形
  // 才会有，写表容量占的是窗口表留下的空位。
  if (WtN == 0u) {
    RKG_DISP_WIN_WRITE EnW[2];
    RKG_DISP_WIN_WRITE CwW[RKG_DISP_DPCLOSE_WRITES];
    uint32_t           WinOn = 0u;
    uint32_t           EnN;
    uint32_t           CwN;
    uint32_t           K;

    EnN = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, EnW, 2u);
    for (K = 0u; K < EnN && K < 2u; K++) {
      if (((uint32_t)RkgDispVop2ReadReg(Disp, EnW[K].Off) & EnW[K].Mask) != 0u) {
        WinOn = 1u;
      }
    }
    if (RkgDispCalcDpLitCloseNeed(ScanPa, WinOn) != 0u) {
      CwN = RkgDispCalcDpDeskCloseWrites(CwW, RKG_DISP_DPCLOSE_WRITES);
      if (CwN == RKG_DISP_DPCLOSE_WRITES && N + CwN <= RKG_DISP_VP0_LIGHT_WRITES) {
        // CTRL0 的块内偏移是 0x00，EnW[0].Off 即窗口块基址；MST 在 +0x10。
        ULONG MstRb = (ULONG)RkgDispVop2ReadReg(Disp, EnW[0].Off + RKG_DISP_MPO_CL_YRGB_MST_OFF);

        for (K = 0u; K < CwN; K++) {
          G[N++] = CwW[K];
        }
        GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: cluster0 enable bits are still set at the no-address light up "
               "(yrgb_mst 0x%08x): the teardown close did not take effect; the close writes join this commit group",
               MstRb);
      } else {
        GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: cluster0 enable bits are still set at the no-address light up "
               "but the close write table was rejected (%lu of %lu): the window may scan a taken-down buffer",
               (ULONG)CwN, (ULONG)RKG_DISP_DPCLOSE_WRITES);
      }
    }
  }

  // 线性窗口（13 笔）与混合级（4 笔）并进这一组（31 笔）。AFBC 的窗口表 20 笔加混合级 4 笔超过组上限，另起一组：
  // 先提交时序与后处理，再提交窗口与混合级，两组都在接口使能之前生效。
  if (WtN != 0u && Layout == RKG_DISP_LAYOUT_AFBC) {
    for (I = 0; I < WtN; I++) {
      Wg[I] = Wt[I];
    }
    WgN = WtN;
    for (I = 0; I < MxN; I++) {
      Wg[WgN] = Mx[I];
      WgN++;
    }
  } else {
    for (I = 0; I < WtN; I++) {
      G[N++] = Wt[I];
    }
    for (I = 0; I < MxN; I++) {
      G[N++] = Mx[I];
    }
  }

  // 第 3 步的接口位：按掩码写，只动 DP0 的字段。不读整字底值：两个 HDMI 口的写组可能夹在中间，整字写会清掉
  // 它们的 hdmi0/hdmi1 字段。这两笔单独一笔提交：VP 的时序、后处理与窗口先生效，接口使能放在最后。
  IfW[0].Off = RKG_DISP_VOP2_DSP_IF_EN;
  IfW[0].Mask = RKG_DISP_VOP2_DSP_IF_EN_DP0_MASK;
  IfW[0].Val = RkgDispCalcDpIfEn(0u, 1u);                    // 以 0 为底取字段：bit0 = 1、bit13:12 = 0
  IfW[1].Off = RKG_DISP_VOP2_DSP_IF_POL;
  IfW[1].Mask = RKG_DISP_VOP2_DSP_IF_POL_DP0_MASK;
  IfW[1].Val = RkgDispCalcDpIfPol(0u, Mode->HSyncPositive, Mode->VSyncPositive);   // 以 0 为底取极性字段

  // 层序与归属由建立显示上下文时的槽划分写过（VP0 槽 0、CLUSTER0 归 VP0）。这里不改，只核对；不符时 CLUSTER0 的窗口
  // 不会被 VP0 取到，写一行说明取值。
  LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  if ((LayerSel & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK) != 0u ||
      ((PortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(Vp)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK) != 0u ||
      ((PortSel >> RKG_DISP_VOP2_OVL_PORT_OWNER_SHIFT(0u)) & RKG_DISP_VOP2_OVL_PORT_OWNER_MASK) != 0u) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: the layer order is not the vp0 slot 0 split (ovl_layer_sel 0x%08lx, "
           "ovl_port_sel 0x%08lx): cluster0 may not be scanned on vp0", LayerSel, PortSel);
  }
  GpuLog('I', RKG_DISP_LOG_VOP2 " target 2 light up %ux%u clk %lu khz on vp0: port mux %lu -> bg_ovl_dly %lu, bg_dly %lu, "
         "polarity 0x%03x, wire %s %u bit (dsp_ctrl 0x%08lx, dsp_clk_ctrl 0x%08lx), cluster0 %s window %lu write(s), "
         "%lu write(s) in the vp group, %lu in the cluster0 group, "
         "dsp_if_en -> 0x%08lx (mask 0x%08lx), dsp_if_pol -> 0x%08lx (mask 0x%08lx)", (ULONG)Mode->HDisplay,
         (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz, (ULONG)RkgDispVpReadPortMux(Disp, Vp), (ULONG)BgOvlDly,
         (ULONG)BgDly, (ULONG)Pol, RkgDispCalcYuvName(Encoding), (UINT)Bits, (ULONG)DspCtrl, (ULONG)ClkCtrl,
         (Layout == RKG_DISP_LAYOUT_AFBC) ? "afbc" : "linear", (ULONG)WtN, (ULONG)N,
         (ULONG)WgN, (ULONG)IfW[0].Val, (ULONG)IfW[0].Mask, (ULONG)IfW[1].Val, (ULONG)IfW[1].Mask);

  // 第 5 步（前半）：时序、后处理（线性时还有窗口）同 VP0 的 CFG_DONE 一笔发出，等提交位自清，再按写组读回；
  // AFBC 的窗口与混合级另起一笔，同样等提交位自清并读回。
  // 写组会改写 VP0 的时序，可变刷新率的引擎从现在起到调用方记下新的名义时序之间不写 VTOTAL_VS_END（DP 目标下标 2）。
  RkgDispVrrStale(Disp, RKG_DISP_VRR_INDEX_DP);
  if (!RkgDispVp0CommitGroup(Disp, "target 2 vp", G, N, Step, Why)) {
    return FALSE;
  }
  // 目标 2 有周期帧通知时按这一组新时序重写行标志 1 的比较行并打开中断（LINE_FLAG 不在上面的写组里）。
  // 这一段自己持 Disp->Lock（VP0 的写组已在上面提交，锁内只剩这一笔 PASSIVE 的写组 + 等提交位）；目标 2 还没被记成
  // 已生效（DpAppliedValid 由调用方在链路训练之后才置）时只登记，不写比较行也不开中断——之后的第一帧 DPC 看到口已
  // 就绪而镜像还没开，会排工作项在 PASSIVE 补上（RkgDispPfnRecomputeLocked）。没有通知时一笔不碰。
  {
    uint32_t PfnLine = 0u;

    RkgLockAcquire(&Disp->Lock);
    if (Disp->Pfn.Used[RKG_DISP_TGT_DP] != 0u && Disp->DpTgt.DpAppliedValid != 0 &&
        RkgDispPfnLineForTarget(Disp, RKG_DISP_TGT_DP, (uint32_t)Mode->ClockKhz, (uint32_t)Mode->HTotal, Vnom,
                                &PfnLine) != FALSE) {
      if (RkgDispPfnWriteLine(Disp, RKG_DISP_TGT_DP, PfnLine) != FALSE) {
        RkgDispPfnArm(Disp, RKG_DISP_TGT_DP);
      }
    }
    RkgLockRelease(&Disp->Lock);
  }
  if (WgN != 0u && !RkgDispVp0CommitGroup(Disp, "target 2 cluster0", Wg, WgN, Step, Why)) {
    return FALSE;
  }

  // 第 5 步（后半）：接口位的两笔单独提交。读回只比 DP0 字段：同一寄存器的两个 HDMI 口字段由掩码保留，
  // 读回时可能已被它们的写组改过，整字比对会误报。
  if (!RkgDispVop2CommitSyncDone(Disp, RKG_DISP_CFG_DONE_VP0, IfW, 2u)) {
    if (Step != NULL) {
      *Step = RKG_DISP_DPSET_STEP_COMMIT;
    }
    if (Why != NULL) {
      *Why = "the vp0 interface write group was not issued";
    }
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: the vp0 interface write group was not issued, cfg_done 0x%08lx",
           (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE));
    return FALSE;
  }
  Ok = RkgDispVp0WaitCfgDone(Disp, &Last, &Polls, &ElapsedMs);
  if (!Ok) {
    if (Step != NULL) {
      *Step = RKG_DISP_DPSET_STEP_COMMIT;
    }
    if (Why != NULL) {
      *Why = "cfg_done poll timeout after the vp0 interface write group";
    }
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: vp0 interface cfg_done TIMEOUT (polls %lu %lu ms, cfg_done 0x%08lx): "
           "the dp0 interface bits may not have taken effect", Polls, ElapsedMs, Last);
    return FALSE;
  }
  RbEn = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
  RbPol = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_POL);
  Bad = 0u;
  if ((RbEn & IfW[0].Mask) != (IfW[0].Val & IfW[0].Mask)) {
    Bad++;
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: interface readback mismatch dsp_if_en 0x%04lx: wrote 0x%08lx, read "
           "0x%08lx", (ULONG)IfW[0].Mask, (ULONG)IfW[0].Val, RbEn);
  }
  if ((RbPol & IfW[1].Mask) != (IfW[1].Val & IfW[1].Mask)) {
    Bad++;
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: interface readback mismatch dsp_if_pol 0x%04lx: wrote 0x%08lx, read "
           "0x%08lx", (ULONG)IfW[1].Mask, (ULONG)IfW[1].Val, RbPol);
  }
  // 点亮的这一行按任务要求带 CLUSTER0 的读回：两个使能位（WIN_CTRL0 与 CLUSTER_CTRL 的 bit0）与 YRGB_MST。
  // 没有扫描地址的点亮三者都应是 0（收尾关净；残留时上面把关窗并进了写组），带地址时是刚写进的整张表。
  {
    RKG_DISP_LAYER_WIN Clw;
    ULONG              EnRb0 = 0u;
    ULONG              EnRb1 = 0u;
    ULONG              MstRb = 0u;

    if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Clw) != 0u) {
      EnRb0 = (ULONG)RkgDispVop2ReadReg(Disp, Clw.Offset + RKG_DISP_MPO_CL_CTRL0_OFF) & RKG_DISP_MPO_CL_ENABLE;
      EnRb1 = (ULONG)RkgDispVop2ReadReg(Disp, Clw.Offset + RKG_DISP_MPO_CL_CTRL_OFF) & RKG_DISP_MPO_CL_ENABLE;
      MstRb = (ULONG)(uint32_t)RkgDispVop2ReadReg(Disp, Clw.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF);
    }
    GpuLog((Bad == 0u) ? 'I' : 'W', RKG_DISP_LOG_VOP2 " target 2: dp0 interface committed (polls %lu %lu ms, cfg_done "
           "0x%08lx): dsp_if_en 0x%08lx, dsp_if_pol 0x%08lx (dp0 fields only), %lu mismatch(es), cluster0 readback "
           "enable 0x%lx/0x%lx yrgb_mst 0x%08lx", Polls, ElapsedMs, Last,
           RbEn, RbPol, (ULONG)Bad, EnRb0, EnRb1, MstRb);
  }
  if (Bad != 0u) {
    if (Step != NULL) {
      *Step = RKG_DISP_DPSET_STEP_COMMIT;
    }
    if (Why != NULL) {
      *Why = "the dp0 interface bits read back different values";
    }
    return FALSE;
  }
  return TRUE;
}

// 目标 2 的待机：DSP_CTRL 以软件缓存里最后写入的整字为底置 standby，写 VP0 的 CFG_DONE，不轮询提交位（进了待机的口
// 不再取影子寄存器，提交位停在置位状态不会自清）。WaitHold = TRUE 时另清并等 DSP_HOLD_VALID（INT_RAW bit6），表示
// standby 在当前帧结束时生效，改像素时钟之前用它。已在待机时一笔不写。PASSIVE。
VOID
RkgDispDpStandby (_Inout_ PRKG_DISP Disp, _In_ BOOLEAN WaitHold)
{
  RKG_DISP_WIN_WRITE W;
  LARGE_INTEGER      Interval;
  ULONG              Ctrl;
  ULONG              Cur;
  ULONG              New;
  ULONG              Rb;
  ULONG              Raw;
  ULONG              Polls = 0;
  BOOLEAN            Held = FALSE;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  if (WaitHold) {
    RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_VP_INT_CLR(RKG_DISP_VP0),
                        RKG_DISP_VOP2_INT_CLEAR(RKG_DISP_VOP2_INT_DSP_HOLD_VALID));
  }
  Ctrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0));
  Cur = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0));
  if ((Ctrl & RKG_DISP_VOP2_VP_STANDBY) != 0u && (Cur & RKG_DISP_VOP2_VP_STANDBY) != 0u) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " target 2: vp0 standby: already in standby (dsp_ctrl 0x%08x), nothing written", Ctrl);
    return;
  }
  New = Cur | RKG_DISP_VOP2_VP_STANDBY;
  W.Off = RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0);
  W.Mask = RKG_DISP_LAYER_ANY;
  W.Val = New;
  (VOID)RkgDispVop2CommitSyncDone(Disp, RKG_DISP_CFG_DONE_VP0, &W, 1u);
  Rb = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
  GpuLog('I', RKG_DISP_LOG_VOP2 " target 2: vp0 standby committed: dsp_ctrl 0x%08x (readback 0x%08x) -> 0x%08x, cfg_done "
         "0x%08x (no commit wait: a port in standby stops taking the shadow)", Cur, Ctrl, New, Rb);
  if (!WaitHold) {
    return;
  }
  for (;;) {
    Polls++;
    Raw = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_INT_RAW(RKG_DISP_VP0));
    if ((Raw & RKG_DISP_VOP2_INT_DSP_HOLD_VALID) != 0u) {
      Held = TRUE;
      break;
    }
    if (Polls >= RKG_DISP_VOP2_POLL_TIMEOUT_MS / RKG_DISP_VOP2_POLL_INTERVAL_MS) {
      break;
    }
    Interval.QuadPart = -(LONGLONG)(RKG_DISP_VOP2_POLL_INTERVAL_MS * 10000u);
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
  GpuLog(Held ? 'I' : 'W', RKG_DISP_LOG_VOP2 " target 2: vp0 standby %s: int_raw 0x%08x after the clear (dsp_hold_valid), "
         "%lu poll(s), dsp_ctrl now 0x%08x", Held ? "confirmed" : "NOT confirmed", Raw, Polls,
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)));
}

// 目标 2 的接口位收尾（换模式失败与关输出）：清 DSP_IF_EN 的 DP0 使能位，视频端口字段与别的接口的字段一位不动。
// DSP_IF_EN 与两个 HDMI 口共用，按掩码写（只动 bit0），不取整字底值：两个口的写组可能夹在中间，整字写会清掉它们的
// hdmi0/hdmi1 字段。调用时 VP0 已进待机（RkgDispDpStandby），待机的口不再取影子寄存器：只随 CFG_DONE 提交的接口位
// 不会生效。同一笔里把 DSP_IF_POL 的 CFG_DONE_IMD（bit28）置 1，接口位随写入立即生效（开发板实测固件把它留成 1，
// 读回 DSP_IF_POL = 0x10000000）。写完读回 DSP_IF_EN 核对 bit0 已清。PASSIVE。
VOID
RkgDispDpIfOff (_Inout_ PRKG_DISP Disp)
{
  RKG_DISP_WIN_WRITE W[2];
  uint32_t           Cur;
  uint32_t           Rb;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  Cur = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
  if ((Cur & RKG_DISP_VOP2_DSP_IF_EN_DP0_EN) == 0u) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " target 2: dsp_if_en 0x%08x already has dp0 off, nothing written", Cur);
    return;
  }
  W[0].Off = RKG_DISP_VOP2_DSP_IF_EN;
  W[0].Mask = RKG_DISP_VOP2_DSP_IF_EN_DP0_EN;
  W[0].Val = 0u;
  W[1].Off = RKG_DISP_VOP2_DSP_IF_POL;
  W[1].Mask = RKG_DISP_VOP2_DSP_IF_POL_CFG_DONE_IMD;
  W[1].Val = RKG_DISP_VOP2_DSP_IF_POL_CFG_DONE_IMD;
  (VOID)RkgDispVop2CommitSyncDone(Disp, RKG_DISP_CFG_DONE_VP0, W, 2u);
  Rb = (uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
  GpuLog(((Rb & RKG_DISP_VOP2_DSP_IF_EN_DP0_EN) == 0u) ? 'I' : 'W',
         RKG_DISP_LOG_VOP2 " target 2: dsp_if_en 0x%08x -> 0x%08x (dp0 enable cleared with mask 0x%08x, "
         "cfg_done_imd 0x%08x written in the same group; the video port fields and the other interfaces keep their "
         "values), cfg_done 0x%08x", Cur, Rb, W[0].Mask, W[1].Mask,
         (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE));
  if ((Rb & RKG_DISP_VOP2_DSP_IF_EN_DP0_EN) != 0u) {
    GpuLog('E', RKG_DISP_LOG_VOP2 " target 2: dsp_if_en 0x%08x still has the dp0 enable set after the immediate write "
           "(mask 0x%08x with cfg_done_imd, dsp_if_pol 0x%08x): the interface keeps its enable bit",
           Rb, W[0].Mask, (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_POL));
  }
}

// 目标 2 各条收尾路径关 CLUSTER0 的桌面窗口（断开、换模式第 1 步与失败收尾、子设备 D3、停止设备、提交把目标 2 摘出
// 拓扑）。与两个 HDMI 口关输出同一顺序：先关窗口、再进待机（参考实现关一个 CRTC 时先关它的全部平面再写待机，
// ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1022-1041）。写表由纯函数 RkgDispCalcDpDeskCloseWrites 排：
// 两个使能位清 0（与两个 HDMI 口关桌面窗口同一个纯函数同一组寄存器与位）加 YRGB_MST 清 0——收尾之后不再有翻页
// 重写这张表，地址留着时点亮后的可见性打开（只看 MST 非 0）会把使能位写回旧表，扫已撤下的缓冲。
// 处置由纯函数 RkgDispCalcDpDeskCloseAction 按生效读回定：窗口已关净（使能位与扫描地址都为 0、无待取走的提交）
// 一笔不写；VP0 在出帧时等提交位自清再返回，确认之后硬件不再读这块缓冲，收尾接着进待机才安全；VP0 在待机时写进
// 影子寄存器不等（待机的口不取影子寄存器，但影子里的关窗随下一次点亮的提交落进生效值）。
// 窗口电源域关着（PwrPdOff）时窗口块不能读写，那里的寄存器已随域断电，窗口不可能再取数：按已关净记一行，不写。
// 返回 TRUE = 窗口已关净（含本来就关着与确认关净）；FALSE = 写不出或等不到自清。PASSIVE，调用方不持 Disp->Lock。
BOOLEAN
RkgDispDpDeskClose (_Inout_ PRKG_DISP Disp, _In_ PCSTR Who)
{
  RKG_DISP_WIN_WRITE W[RKG_DISP_DPCLOSE_WRITES];
  RKG_DISP_LAYER_WIN Lw;
  ULONG              Polls = 0;
  ULONG              Last = 0;
  ULONG              ElapsedMs = 0;
  uint32_t           EnN;
  uint32_t           I;
  uint32_t           WinOn = 0u;
  uint32_t           MstNonzero;
  uint32_t           CfgPending;
  uint32_t           VpStandby;
  uint32_t           Act;
  uint32_t           N;
  uint32_t           MstOff;
  uint32_t           CtrlOff;
  uint32_t           Live0 = 0u;
  uint32_t           Live1 = 0u;
  uint64_t           Mst = 0u;
  BOOLEAN            WaitOk = TRUE;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Lw) == 0u ||
      RkgDispCalcMpoWinRegs(RKG_DISP_WIN_CLUSTER0, &MstOff, &CtrlOff) == 0u) {
    return FALSE;
  }
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " target 2: cluster0 close for %s: the cluster power domains are off or switching, "
           "the window block is inaccessible and the window cannot fetch; treated as closed", (Who != NULL) ? Who : "?");
    return TRUE;
  }
  {
    RKG_DISP_WIN_WRITE EnW[2];

    EnN = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, EnW, 2u);
    for (I = 0u; I < EnN && I < 2u; I++) {
      uint32_t Rb = (uint32_t)RkgDispVop2ReadReg(Disp, EnW[I].Off) & EnW[I].Mask;

      if (I == 0u) {
        Live0 = Rb;
      } else {
        Live1 = Rb;
      }
      if (Rb != 0u) {
        WinOn = 1u;
      }
    }
  }
  Mst = (uint64_t)(uint32_t)RkgDispVop2ReadReg(Disp, Lw.Offset + MstOff);
  MstNonzero = (Mst != 0u) ? 1u : 0u;
  CfgPending = (((uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE) & RKG_DISP_VOP2_CFG_DONE_VP0_BIT) != 0u)
                   ? 1u
                   : 0u;
  VpStandby = RkgDispCalcVpStandby((uint32_t)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)),
                                   (uint32_t)RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)));
  Act = RkgDispCalcDpDeskCloseAction(WinOn, MstNonzero, CfgPending, VpStandby);
  if (Act == RKG_DISP_DPCLOSE_SKIP) {
    GpuLog('I', RKG_DISP_LOG_VOP2 " target 2: cluster0 close for %s: already closed (enable bits 0x%x/0x%x, yrgb_mst "
           "0x%08x), nothing written", (Who != NULL) ? Who : "?", (ULONG)Live0, (ULONG)Live1, (ULONG)Mst);
    return TRUE;
  }
  N = RkgDispCalcDpDeskCloseWrites(W, RKG_DISP_DPCLOSE_WRITES);
  if (N != RKG_DISP_DPCLOSE_WRITES) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: cluster0 close for %s: the close write table was rejected (%lu of %lu)",
           (Who != NULL) ? Who : "?", (ULONG)N, (ULONG)RKG_DISP_DPCLOSE_WRITES);
    return FALSE;
  }
  if (!RkgDispVop2CommitSyncDone(Disp, RKG_DISP_CFG_DONE_VP0, W, N)) {
    GpuLog('W', RKG_DISP_LOG_VOP2 " target 2: cluster0 close for %s: the close write group was not issued, cfg_done "
           "0x%08x", (Who != NULL) ? Who : "?", (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE));
    return FALSE;
  }
  if (Act == RKG_DISP_DPCLOSE_WAIT) {
    WaitOk = (RkgDispVp0WaitCfgDone(Disp, &Last, &Polls, &ElapsedMs) != FALSE) ? TRUE : FALSE;
  } else {
    // 待机不取影子寄存器：提交位不会自清，不轮询；影子里的关窗随下一次点亮的提交落进生效值。
    Last = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_CFG_DONE);
  }
  {
    uint32_t RbEn0 = (uint32_t)RkgDispVop2ReadReg(Disp, Lw.Offset + CtrlOff) & RKG_DISP_MPO_CL_ENABLE;
    uint32_t RbMst = (uint32_t)RkgDispVop2ReadReg(Disp, Lw.Offset + MstOff);

    GpuLog((WaitOk) ? 'I' : 'W',
           RKG_DISP_LOG_VOP2 " target 2: cluster0 close for %s: %s (enable 0x%x/0x%x -> 0x%x, yrgb_mst 0x%08x -> "
           "0x%08x, vp0 standby %lu, polls %lu %lu ms, cfg_done 0x%08x)", (Who != NULL) ? Who : "?",
           RkgDispCalcDpCloseActionName(Act), (ULONG)Live0, (ULONG)Live1, (ULONG)RbEn0, (ULONG)Mst, (ULONG)RbMst,
           (ULONG)VpStandby, Polls, ElapsedMs, Last);
  }
  return WaitOk;
}
