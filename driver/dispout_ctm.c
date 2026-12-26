// dispout_ctm.c：色彩变换矩阵的执行层——每口一块 3D 查找表缓冲的分配与释放、装表、关表、重装与第一个口的快照写回。
// 文档：DSP-HDR-CTM
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 3D 表的语义、打包、寄存器与写序见 docs/display/hdr/color-transform/platform.md 与 design.md。
// 缓冲由 VOP2 经 DMA 读：连续物理内存、4 GiB 以下、4 KiB 对齐，长度 = RkgDispCtmWords(Grid) × 4 字节。`3d_lut_mst`
// 写缓冲的扫描地址：vop_mmu 没就绪时写物理地址，就绪后是本口在自管区的 IOVA（第一个口
// 0x00410000、第二个口 0x00420000），缓冲的页在每次装表时映射进 VOP 的页表。
// 装表与关表都是 PASSIVE，调用方持 Disp->Lock；等待提交位用 RkgDispVpPollCfgDone（100 ms 预算、5 ms 一步，会睡）。
// 寄存器笔连同本口 CFG_DONE 经 RkgDispVop2CommitSync 在中断同步里一笔写：调用方有不在 WDK 第二级同步里的入口
// （热插拔线程、显示器上电、恢复、Escape），翻页可能同时在另一个处理器上写本口的整张窗口表。
// 装表按厂商写序，表开着也不先关；口不在出帧（待机或没有像素时钟）时一笔不写，只记待装，返回 RKG_DISP_CTM_STANDBY。
//
// 开关 ColorTransform 不是 1 时本文件的入口全部直接返回：不分配缓冲，也不读写任何 3D 表寄存器，行为与没有本模块时
// 逐项相同。分配失败只让这个口的 CTM 不可用（Available = 0），写原因，能力位由调用方按 RkgDispCtmAvailable 不报。
//
// 第一个口的快照写回项在 dispout_calc.c 的 RkgDispPort0SnapTable 里，只有开关为 1 时才计入项数（RkgDispCalcSnapCtmSet）。
// 取快照之后 RkgDispCtmSnapForceOff 把这一项的保存值清掉两位使能，因此整组写回时 3D 表一定关闭。
//
// 日志前缀 disp.ctm:；同一（端口，结果码）只写第一次，之后只加计数。
#include "dispout.h"
#include "vopmmu.h"   // RkgVopMmuReady、RkgVopMmuSelfMap / RkgVopMmuSelfUnmap：3D 表缓冲映射到本口自管区的 IOVA

// VOP2 的全局 LUT DMA 控制：lut_dma_en 位 0、lut_dma_rid 位 7～4。厂商按 VP 号从平台值里减：
// RK3588 的 VP0/VP1/VP2 平台值是 0xD/0xE/0xE，本驱动第一个口是 VP2（0xC）、第二个口是 VP1（0xD）。
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5099-5103、rockchip_vop2_reg.c:3039、:3055、:3071]
#define RKG_DISP_CTM_AXI_LUT_CTRL      0x024u
#define RKG_DISP_CTM_AXI_LUT_DMA_EN    0x00000001u
#define RKG_DISP_CTM_AXI_LUT_RID_SHIFT 4u
#define RKG_DISP_CTM_AXI_LUT_RID_MASK  0x000000F0u
#define RKG_DISP_CTM_RID_VP1           0x0000000Du
#define RKG_DISP_CTM_RID_VP2           0x0000000Cu
#define RKG_DISP_CTM_PA_LIMIT          0x100000000ull   // 4 GiB

// VOP2 寄存器经 dispout_vop2.c 的访问层读写：写用 RkgDispVop2WriteReg（同时记进软件缓存），读改写的底值用
// RkgDispVop2ReadCached（含本口 CFG_DONE 还没生效的笔），提交之后的读回核对用 RkgDispVop2ReadReg。口能不能写用
// RkgDispColorPortState：Gamma 表与 3D 表按同一个判定，只有口在出帧（LIVE）时才写寄存器。

// 本口 3D 表控制寄存器与地址寄存器在 VOP2 主窗里的偏移。
static ULONG
RkgDispCtmCtrlOff (_In_ ULONG Port)
{
  return RKG_DISP_VOP2_VP_BASE(RkgDispPortHw[Port].Vp) + RKG_DISP_CTM_3D_LUT_CTRL_OFF;
}

static ULONG
RkgDispCtmMstOff (_In_ ULONG Port)
{
  return RKG_DISP_VOP2_VP_BASE(RkgDispPortHw[Port].Vp) + RKG_DISP_CTM_3D_LUT_MST_OFF;
}

// 本口的 LUT DMA 请求号。第一个口是 VP2、第二个口是 VP1。
static ULONG
RkgDispCtmRid (_In_ ULONG Port)
{
  return (RkgDispPortHw[Port].Vp == RKG_DISP_VP2) ? RKG_DISP_CTM_RID_VP2 : RKG_DISP_CTM_RID_VP1;
}

// 同一个口的同一个结果码只写第一次，之后只加计数。端口号越界没有口可归，每次都写（编程错误，正常情况下走不到）。
static BOOLEAN
RkgDispCtmFirstFail (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Reason)
{
  ULONG Bit;

  if (Port >= RKG_DISP_PORT_COUNT || Reason >= RKG_DISP_CTM_REASONS) {
    return TRUE;
  }
  Bit = 1u << Reason;
  Disp->Color.Ctm.Port[Port].FailCount[Reason]++;
  if ((Disp->Color.Ctm.Port[Port].FailSeen & Bit) != 0u) {
    return FALSE;
  }
  Disp->Color.Ctm.Port[Port].FailSeen |= Bit;
  return TRUE;
}

// 记一次结果。结果码 0 是成功；其它值都算这个口的最后一次失败。
static VOID
RkgDispCtmRecord (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Result)
{
  if (Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Disp->Color.Ctm.Port[Port].LastResult = Result;
}

// 分配一个口的 3D 表缓冲。连续、4 GiB 以下、4 KiB 对齐；先试 NOCACHE（DMA 读的缓冲不用写合并，
// 且 KeMemoryBarrier 在 ARM64 上不刷新写合并缓冲），失败再试 WRITECOMBINE。
// 失败时写原因（端口、字节数、返回的地址与契约），返回 0；成功返回 1 并填好 P 的缓冲字段。
static uint32_t
RkgDispCtmAlloc (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  PRKG_DISP_CTM_PORT P = &Disp->Color.Ctm.Port[Port];
  PHYSICAL_ADDRESS   Low;
  PHYSICAL_ADDRESS   High;
  PHYSICAL_ADDRESS   Boundary;
  PVOID              Va = NULL;
  ULONG64            Pa;
  uint32_t           Prot;

  Low.QuadPart = 0;
  High.QuadPart = (LONGLONG)(RKG_DISP_CTM_PA_LIMIT - 1u);
  Boundary.QuadPart = 0;
  for (Prot = 0; Prot < 2u; Prot++) {
    Va = MmAllocateContiguousNodeMemory(P->Size, Low, High, Boundary,
                                        (Prot == 0u) ? (PAGE_READWRITE | PAGE_NOCACHE)
                                                     : (PAGE_READWRITE | PAGE_WRITECOMBINE),
                                        MM_ANY_NODE_OK);
    if (Va != NULL) {
      break;
    }
    GpuLog('W', "disp.ctm: port %lu 3D LUT buffer: MmAllocateContiguousNodeMemory(%u bytes, < 4 GiB, %s) returned NULL",
           Port, P->Size, (Prot == 0u) ? "NOCACHE" : "WRITECOMBINE");
  }
  if (Va == NULL) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_NO_BUFFER)) {
      GpuLog('W', "disp.ctm: port %lu 3D LUT buffer not allocated: %u bytes below 4 GiB, both cache attributes failed; "
             "the port's color transform is unavailable and its capability bit is not reported", Port, P->Size);
    }
    return 0u;
  }
  Pa = (ULONG64)MmGetPhysicalAddress(Va).QuadPart;
  if ((Pa & (PAGE_SIZE - 1u)) != 0u || Pa + P->Size > RKG_DISP_CTM_PA_LIMIT) {
    GpuLog('W', "disp.ctm: port %lu 3D LUT buffer pa=%016llx size=%u violates the 4 KiB / < 4 GiB contract; freed, "
           "the port's color transform is unavailable", Port, Pa, P->Size);
    MmFreeContiguousMemory(Va);
    return 0u;
  }
  // 连续内存可能按 Device 属性映射，清零用 CsfNcZero（对齐的 4 字节 volatile 写），不用 memset。
  CsfNcZero((volatile CSF_U32 *)Va, (CSF_U32)P->Size);
  P->Va = Va;
  P->Pa = Pa;
  P->Allocated = 1u;
  GpuLog('I', "disp.ctm: port %lu 3D LUT buffer cpu=%p pa=%016llx size=%u (%lu words, grid %lu, contiguous, %s, "
         "below 4 GiB)", Port, Va, Pa, P->Size, P->Words, P->Grid,
         (Prot == 0u) ? "NOCACHE" : "WRITECOMBINE");
  return 1u;
}

// 本口 3D 表缓冲第 Page 页的物理地址：连续内存，页按 4 KiB 依次往下排（RkgDispCtmAlloc 已核过页对齐）。
static uint64_t
RkgDispCtmPaOf (_In_ void *Ctx, _In_ uint32_t Page)
{
  const RKG_DISP_CTM_PORT *P = (const RKG_DISP_CTM_PORT *)Ctx;

  return P->Pa + (uint64_t)Page * PAGE_SIZE;
}

// 本口 3D 表缓冲的扫描地址（3d_lut_mst 的值）。未就绪时是缓冲的物理地址（第 2 段退役之前照旧）；就绪后每次装表都把
// 缓冲的页映射到本口在自管区的 IOVA，寄存器写 IOVA。映射失败时返回 0，调用者一笔寄存器都不写。
static uint32_t
RkgDispCtmMstAddr (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ uint64_t *Addr)
{
  PRKG_DISP_CTM_PORT P = &Disp->Color.Ctm.Port[Port];
  uint64_t           Iova = 0;

  if (RkgVopMmuReady() == 0u) {
    return RkgDispCalcCtmMst(0u, P->Pa, 0u, Addr);
  }
  // 每次装表都重写一遍表项（同一组页，幂等）：表在停机交回与下一次接管之间可能重建，不能只按 P->Iova 判"映射过"。
  if (RkgDispCalcCtmLutIova(Port, &Iova) == 0u ||
      RkgVopMmuSelfMap(Iova, P->Size, RkgDispCtmPaOf, P) == 0u) {
    return 0u;
  }
  if (P->Iova != Iova) {
    P->Iova = Iova;
    GpuLog('I', "disp.ctm: port %lu 3D LUT buffer pa %016llx mapped at iova %08llx (%u page(s), %u bytes); 3d_lut_mst "
           "holds the iova from now on", Port, P->Pa, Iova, P->Size / PAGE_SIZE, P->Size);
  }
  return RkgDispCalcCtmMst(1u, P->Pa, Iova, Addr);
}

// 清本口 3D 表控制寄存器的两位使能，保留其它位，连同本口 CFG_DONE 经中断同步写出、等它自清再读回。只在口出帧（RkgDispColorPortState
// 回 LIVE）时调：待机的口不取影子寄存器，没有像素时钟的口 CFG_DONE 不会自清，这两种由调用方只记待装、不调本函数。
// 返回 RKG_DISP_CTM_*；OFF_OK 表示清完了（或本来就没开）。
static uint32_t
RkgDispCtmClearCtrl (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR Why)
{
  RKG_DISP_WIN_WRITE W;
  ULONG              CtrlOff;
  ULONG              Ctrl;
  ULONG              OffCtrl;
  ULONG              Rb;
  ULONG              Polls = 0;
  ULONG              Ms = 0;

  if (Disp->Vop2 == NULL) {
    return RKG_DISP_CTM_NO_WINDOW;
  }
  CtrlOff = RkgDispCtmCtrlOff(Port);
  Ctrl = RkgDispVop2ReadCached(Disp, CtrlOff);
  if ((Ctrl & (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) == 0u) {
    return RKG_DISP_CTM_OFF_OK;
  }
  OffCtrl = RkgDispCtmSnapCtrl(Ctrl);              // 清两位使能，与快照写回同一个值
  W.Off = CtrlOff;
  W.Mask = RKG_DISP_LAYER_ANY;
  W.Val = OffCtrl;
  if (!RkgDispVop2CommitSync(Disp, Port, &W, 1u) || !RkgDispVpPollCfgDone(Disp, Port, &Polls, &Ms)) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_CFG_TIMEOUT)) {
      GpuLog('W', "disp.ctm: port %lu 3D LUT %s: cfg_done 0x%08x did not self clear (polls %lu, %lu ms); ctrl "
             "0x%08x -> 0x%08x", Port, Why, RkgDispPortHw[Port].CfgDone, Polls, Ms, Ctrl, OffCtrl);
    }
    return RKG_DISP_CTM_CFG_TIMEOUT;
  }
  Rb = RkgDispVop2ReadReg(Disp, CtrlOff);
  if ((Rb & (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) != 0u) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_READBACK)) {
      GpuLog('W', "disp.ctm: port %lu 3D LUT %s: ctrl readback 0x%08x still has an enable bit after writing 0x%08x "
             "and cfg_done self cleared", Port, Why, Rb, OffCtrl);
    }
    return RKG_DISP_CTM_READBACK;
  }
  return RKG_DISP_CTM_OFF_OK;
}

// 两个 Q16 矩阵是否相同（12 个元素与 ScalarMultiplier 逐项比）。
static BOOLEAN
RkgDispCtmSameMatrix (_In_ const RKG_DISP_CTM_Q16 *A, _In_ const RKG_DISP_CTM_Q16 *B)
{
  ULONG Row;
  ULONG Col;

  if (A->Scalar != B->Scalar) {
    return FALSE;
  }
  for (Row = 0; Row < 3u; Row++) {
    for (Col = 0; Col < 4u; Col++) {
      if (A->Matrix[Row][Col] != B->Matrix[Row][Col]) {
        return FALSE;
      }
    }
  }
  return TRUE;
}

// 记下这个口要装的矩阵（或关表请求），标为待装。装表没有写成时用：下一次点亮、换模式或电源恢复按它重写。
static VOID
RkgDispCtmKeep (_Inout_ PRKG_DISP_CTM_PORT P, _In_opt_ const RKG_DISP_CTM_Q16 *Matrix)
{
  if (Matrix != NULL) {
    RtlCopyMemory(&P->Matrix, Matrix, sizeof(P->Matrix));
    P->Identity = 0u;
  } else {
    P->Identity = 1u;
  }
  P->Valid = 1u;
  P->Pending = 1u;
}

// 只缓存一次请求，不写硬件：口不在出帧（PortState 是 RkgDispColorPortState 的结果，待机或没有像素时钟）。
// Matrix 为空 = 关表。表开着时不动 On：使能位还留在寄存器里，唤醒后的重装按缓存写表或关表。缓冲在这里不写：
// 表开着时 DMA 在口恢复出帧后会读它，写一半的缓冲会被读到。PASSIVE，调用方持 Disp->Lock。
// 返回 RKG_DISP_CTM_STANDBY（请求留着，按目标入口按成功处理）；表本来就关着的关表请求返回 RKG_DISP_CTM_OFF_OK。
static uint32_t
RkgDispCtmStore (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const RKG_DISP_CTM_Q16 *Matrix,
                 _In_ uint32_t PortState, _In_ PCSTR Tag)
{
  PRKG_DISP_CTM_PORT P = &Disp->Color.Ctm.Port[Port];

  if (Matrix == NULL && P->On == 0u) {
    // 表本来就关着：没有要补做的，连同之前缓存的装表请求一起撤掉。
    P->Valid = 0u;
    P->Identity = 0u;
    P->Pending = 0u;
    RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_OFF_OK);
    return RKG_DISP_CTM_OFF_OK;
  }
  RkgDispCtmKeep(P, Matrix);
  P->StoreCount++;
  if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_STANDBY)) {
    GpuLog('I', "disp.ctm: %s on port %lu (vp%lu) stored, no register written: %s; the %s is applied by the next "
           "light-up, mode set or power-on (table on %lu; later stored requests are only counted)", Tag, Port,
           RkgDispPortHw[Port].Vp, RkgDispColorPortStateName(PortState),
           (Matrix == NULL) ? "table off request" : "matrix", P->On);
  }
  RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_STANDBY);
  return RKG_DISP_CTM_STANDBY;
}

// 写一张表。写序照厂商 vop2_crtc_atomic_cubic_lut_set：表开着也不先关——填缓冲、内存屏障、LUT DMA 的请求号与使能、
// 地址、置 cubic_lut_update_en 与 cubic_lut_en、写本口 CFG_DONE。厂商在之后没有颜色变化的提交里清 cubic_lut_update_en；
// 本驱动在提交位自清、读回核对之后把这一位清掉，不另发 CFG_DONE，它随本口下一次提交生效。
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5044-5103、:16606-16618]
// 表开着时改写缓冲，DMA 会不会读到半张表没有参考写明（cubic_lut_update_en = 0 时 DMA 是否仍读缓冲），由开发板判定；
// 会读到时改两块缓冲交替，仍不先关表。口不在出帧时只记待装、回 STANDBY，一笔不写。
// Force = 1 时内容相同也写（点亮、换模式、电源恢复之后硬件可能已经丢了表）。返回 RKG_DISP_CTM_*。
// PASSIVE，调用方持 Disp->Lock。
static uint32_t
RkgDispCtmWrite (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_CTM_Q16 *Matrix,
                 _In_ uint32_t Force, _In_ PCSTR Tag)
{
  PRKG_DISP_CTM_PORT P = &Disp->Color.Ctm.Port[Port];
  RKG_DISP_WIN_WRITE W[3];
  ULONG    CtrlOff;
  ULONG    MstOff;
  ULONG    Ctrl;
  ULONG    CtrlWritten;
  ULONG    Rb;
  ULONG    Idle;
  ULONG    Axi;
  ULONG    Polls = 0;
  ULONG    Ms = 0;
  uint64_t Mst = 0;
  uint32_t PortState;
  BOOLEAN  SameContent;

  if (Matrix == NULL) {
    return RKG_DISP_CTM_BAD_ARG;
  }
  if (P->Available == 0u || P->Va == NULL) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_NO_BUFFER)) {
      GpuLog('W', "disp.ctm: %s on port %lu rejected: no 3D LUT buffer (available %lu, allocated %lu); nothing written",
             Tag, Port, P->Available, P->Allocated);
    }
    return RKG_DISP_CTM_NO_BUFFER;
  }
  if (Disp->Vop2 == NULL) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_NO_WINDOW)) {
      GpuLog('W', "disp.ctm: %s on port %lu rejected: the vop2 window is not mapped; nothing written", Tag, Port);
    }
    return RKG_DISP_CTM_NO_WINDOW;
  }
  PortState = RkgDispColorPortState(Disp, Port);
  if (RkgDispCtmPortAction((PortState == RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u, 0u, P->On) == RKG_DISP_CTM_ACT_STORE) {
    return RkgDispCtmStore(Disp, Port, Matrix, PortState, Tag);
  }
  SameContent = (P->Valid != 0u && RkgDispCtmSameMatrix(&P->Matrix, Matrix)) ? TRUE : FALSE;
  CtrlOff = RkgDispCtmCtrlOff(Port);
  MstOff = RkgDispCtmMstOff(Port);
  // 1. 填缓冲。纯函数按网格边长生成整张表，失败时不写任何寄存器。
  if (RkgDispCtmBuild3D(Matrix, P->Grid, (uint32_t *)P->Va) == 0u) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_BAD_VALUE)) {
      GpuLog('W', "disp.ctm: %s on port %lu rejected: the 3D table could not be built (grid %lu); nothing written",
             Tag, Port, P->Grid);
    }
    RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_BAD_VALUE);
    return RKG_DISP_CTM_BAD_VALUE;
  }
  // 2. 内存屏障：缓冲写完对 DMA 可见之后才写地址与使能位。
  KeMemoryBarrier();
  // 3. LUT DMA 的请求号与使能（全局寄存器，两个口共用；每次装表按本口重写）。
  Axi = RkgDispVop2ReadCached(Disp, RKG_DISP_CTM_AXI_LUT_CTRL);
  Axi = (Axi & ~(RKG_DISP_CTM_AXI_LUT_RID_MASK | RKG_DISP_CTM_AXI_LUT_DMA_EN)) |
        ((RkgDispCtmRid(Port) << RKG_DISP_CTM_AXI_LUT_RID_SHIFT) & RKG_DISP_CTM_AXI_LUT_RID_MASK) |
        RKG_DISP_CTM_AXI_LUT_DMA_EN;
  // 4. 地址、更新位与使能位，其它位保留。地址在就绪后是本口在自管区的 IOVA（第一次装表时把缓冲的页映射进页表）。
  if (RkgDispCtmMstAddr(Disp, Port, &Mst) == 0u) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_NO_MAPPING)) {
      GpuLog('W', "disp.ctm: %s on port %lu rejected: the 3D LUT buffer pa %016llx (%u bytes) could not be mapped into the "
             "vop page table at the port's iova (see the vopmmu lines); nothing written, the matrix stays pending",
             Tag, Port, P->Pa, P->Size);
    }
    RkgDispCtmKeep(P, Matrix);
    RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_NO_MAPPING);
    return RKG_DISP_CTM_NO_MAPPING;
  }
  Ctrl = RkgDispVop2ReadCached(Disp, CtrlOff);
  CtrlWritten = RkgDispCtmCtrlInstall(Ctrl);
  // 5. 第 3、4 步的三笔连同本口 CFG_DONE 经中断同步一笔写出，等提交位自清。
  W[0].Off = RKG_DISP_CTM_AXI_LUT_CTRL;
  W[0].Mask = RKG_DISP_LAYER_ANY;
  W[0].Val = Axi;
  W[1].Off = MstOff;
  W[1].Mask = RKG_DISP_LAYER_ANY;
  W[1].Val = (ULONG)Mst;
  W[2].Off = CtrlOff;
  W[2].Mask = RKG_DISP_LAYER_ANY;
  W[2].Val = CtrlWritten;
  if (!RkgDispVop2CommitSync(Disp, Port, W, RTL_NUMBER_OF(W)) || !RkgDispVpPollCfgDone(Disp, Port, &Polls, &Ms)) {
    // 影子里的新值还挂着，口恢复出帧后按这一笔生效（使能位开着）。矩阵记为待装，下一次颜色事件按缓存重写。
    RkgDispCtmKeep(P, Matrix);
    P->On = 1u;
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_CFG_TIMEOUT)) {
      GpuLog('W', "disp.ctm: %s on port %lu: cfg_done 0x%08x did not self clear (polls %lu, %lu ms); ctrl 0x%08x is "
             "left in the shadow registers and the matrix stays pending", Tag, Port, RkgDispPortHw[Port].CfgDone,
             Polls, Ms, CtrlWritten);
    }
    RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_CFG_TIMEOUT);
    return RKG_DISP_CTM_CFG_TIMEOUT;
  }
  // 6. 读回：两位使能都必须在，其它位必须与写前一致；位 8 由硬件置起，不参与比较（RkgDispCtmCtrlCheck）。
  // 更新位必须还在：这一位不自清（手册按电平写、厂商只由软件清，见 RkgDispCtmCtrlCheck 的依据），位 2 没读回
  // 说明这一笔没落进影子寄存器。
  Rb = RkgDispVop2ReadReg(Disp, CtrlOff);
  if (RkgDispCtmCtrlCheck(Ctrl, Rb) == 0u) {
    (VOID)RkgDispCtmClearCtrl(Disp, Port, "readback");
    RkgDispCtmKeep(P, Matrix);
    P->On = 0u;
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_READBACK)) {
      GpuLog('W', "disp.ctm: %s on port %lu: ctrl readback 0x%08x after writing 0x%08x: %s (want enable bits 0 and 2, "
             "and the bits other than 0, 2 and 8 equal to 0x%08x); the table is turned off and the matrix stays pending",
             Tag, Port, Rb, CtrlWritten,
             ((Rb & RKG_DISP_CTM_3D_LUT_EN) == 0u) ? "enable bit 0 is not set" :
             (((Rb & RKG_DISP_CTM_3D_LUT_UPDATE_EN) == 0u) ? "update bit 2 is not set (it does not self clear)" :
                                                                     "other bits changed"), Ctrl);
    }
    RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_READBACK);
    return RKG_DISP_CTM_READBACK;
  }
  // 7. 清更新位，不发 CFG_DONE：随本口下一次提交生效。硬件不自清这一位，清的是本驱动；底值取写入值而不是读回值，
  // 与厂商按软件副本读改写一致，硬件置起的位 8 不写回 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1325-1349]。
  // 这一笔落下之后寄存器里是 0x211 之类的值，生效值（影子）到本口下一次提交才换成更新位为 0 的那一份；厂商同样
  // 在之后没有颜色变化的提交里清这一位（vop2_crtc_atomic_update）[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c]。
  Idle = RkgDispCtmCtrlIdle(CtrlWritten);
  // 比的是缓存：缓存里记着写入值（含更新位），要写一笔把缓存与影子寄存器对齐。
  if (Idle != RkgDispVop2ReadCached(Disp, CtrlOff)) {
    RkgDispVop2WriteReg(Disp, CtrlOff, Idle);
  }
  // 8. 成功：缓存矩阵，记状态与计数。事件重装且内容相同时只写第一行，之后只计数。
  if (Force != 0u && SameContent != FALSE) {
    P->ReinstallCount++;
    if (P->ReinstallLogged == 0u) {
      P->ReinstallLogged = 1u;
      GpuLog('I', "disp.ctm: %s on port %lu: the same matrix is written again after a color event (later identical "
             "reinstalls are only counted), grid %lu, matrix row0 %08x %08x %08x %08x row1 %08x %08x %08x %08x (q16), "
             "readback ok", Tag, Port, P->Grid, Matrix->Matrix[0][0], Matrix->Matrix[0][1], Matrix->Matrix[0][2],
             Matrix->Matrix[0][3], Matrix->Matrix[1][0], Matrix->Matrix[1][1], Matrix->Matrix[1][2],
             Matrix->Matrix[1][3]);
    }
  } else {
    P->InstallCount++;
    GpuLog('I', "disp.ctm: %s on port %lu (vp%lu): grid %lu, matrix row0 %08x %08x %08x %08x row1 %08x %08x %08x %08x "
           "(q16), table %s before, ctrl 0x%08x -> 0x%08x, cfg_done self cleared (polls %lu, %lu ms), readback "
           "0x%08x, update bit cleared 0x%08x (takes effect with the next commit)", Tag, Port, RkgDispPortHw[Port].Vp, P->Grid,
           Matrix->Matrix[0][0], Matrix->Matrix[0][1], Matrix->Matrix[0][2], Matrix->Matrix[0][3],
           Matrix->Matrix[1][0], Matrix->Matrix[1][1], Matrix->Matrix[1][2], Matrix->Matrix[1][3],
           (P->On != 0u) ? "on (rewritten without turning it off)" : "off", Ctrl, CtrlWritten, Polls, Ms, Rb, Idle);
  }
  RtlCopyMemory(&P->Matrix, Matrix, sizeof(P->Matrix));
  P->Valid = 1u;
  P->Identity = 0u;
  P->Pending = 0u;
  P->On = 1u;
  RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_OK);
  return RKG_DISP_CTM_OK;
}

// 建显示上下文时调（RkgDispCreate，映射 VOP2 之后、RkgDispStart 取快照之前）。开关为 1 时给两个口各分配一块缓冲，
// 并把两个口的 3D 表控制寄存器清成关闭：第一个口的快照因此读到 0，整组写回一定把表关着交回固件。
// 分配失败只让这个口不可用，写原因，不返回错误。PASSIVE。
NTSTATUS
RkgDispCtmCreate (_Inout_ PRKG_DISP Disp)
{
  ULONG Port;

  if (Disp == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    Disp->Color.Ctm.Port[Port].LastResult = RKG_DISP_CTM_OFF_OK;
  }
  if (Disp->Color.Ctm.Enable == 0u) {
    return STATUS_SUCCESS;
  }
  if (Disp->GpuDisplay == 0u) {
    return STATUS_SUCCESS;
  }
  if (Disp->Vop2 == NULL) {
    GpuLog('W', "disp.ctm: ColorTransform is 1 but the vop2 window is not mapped: no 3D LUT buffer, the color "
           "transform is unavailable");
    return STATUS_SUCCESS;
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    PRKG_DISP_CTM_PORT P = &Disp->Color.Ctm.Port[Port];

    P->Grid = RkgDispCtmGrid(Port);
    P->Words = RkgDispCtmWords(P->Grid);
    P->Size = P->Words * 4u;
    if ((Disp->PortMask & RKG_DISP_PORT_BIT(Port)) == 0u) {
      P->Available = 0u;
      P->LastResult = RKG_DISP_CTM_NO_BUFFER;
      GpuLog('W', "disp.ctm: port %lu is not reported (port mask 0x%lx): no 3D LUT buffer, the port's color "
             "transform is unavailable and its capability bit is not reported", Port, Disp->PortMask);
      continue;
    }
    if (RkgDispCtmAlloc(Disp, Port) == 0u) {
      P->Available = 0u;
      P->LastResult = RKG_DISP_CTM_NO_BUFFER;
      continue;
    }
    P->Available = 1u;
    // 接管之前把固件可能留下的 3D 表关掉；第一个口的快照随后读到 0。不在出帧的口不写：表开着时记一个关表请求，
    // 口点亮之后的颜色事件把它关掉。
    if (RkgDispColorPortState(Disp, Port) == RKG_DISP_COLOR_PORT_LIVE) {
      (VOID)RkgDispCtmClearCtrl(Disp, Port, "start");
    } else if ((RkgDispVop2ReadReg(Disp, RkgDispCtmCtrlOff(Port)) &
                (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) != 0u) {
      P->On = 1u;
      RkgDispCtmKeep(P, NULL);
      GpuLog('I', "disp.ctm: port %lu (vp%lu) is not scanning out at start and its 3D LUT control has an enable bit; "
             "no register written, the table is turned off after the port lights", Port, RkgDispPortHw[Port].Vp);
    }
  }
  return STATUS_SUCCESS;
}

// 放显示上下文时调（RkgDispDestroy，RkgDispStop 之后）。释放两个口的缓冲；没分配时是空操作。PASSIVE。
VOID
RkgDispCtmDestroy (_Inout_ PRKG_DISP Disp)
{
  ULONG Port;

  if (Disp == NULL) {
    return;
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    PRKG_DISP_CTM_PORT P = &Disp->Color.Ctm.Port[Port];

    if (P->Va != NULL) {
      if (P->Iova != 0u) {
        // 就绪时映射过：先改指哑页（VOP2 再扫到这段地址读到清零页），再放连续内存。
        RkgVopMmuSelfUnmap(P->Iova, P->Size);
      }
      GpuLog('I', "disp.ctm: free port %lu 3D LUT buffer cpu=%p pa=%016llx iova=%016llx", Port, P->Va, P->Pa, P->Iova);
      MmFreeContiguousMemory(P->Va);
    }
    RtlZeroMemory(P, sizeof(*P));
  }
}

// 装表：矩阵恒等时关表；同一内容且表开着时只计数、不写寄存器；口不在出帧时只记待装。PASSIVE，调用方持 Disp->Lock。
// 返回 RKG_DISP_CTM_*；按目标入口按 RkgDispCtmResultClass 判成功、不支持或失败。
uint32_t
RkgDispCtmInstall (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_CTM_Q16 *Matrix,
                   _In_ uint32_t Identity)
{
  PRKG_DISP_CTM_PORT P;

  if (Disp == NULL) {
    return RKG_DISP_CTM_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('W', "disp.ctm: install rejected: port %lu is out of range (0..%u); nothing written", Port,
           RKG_DISP_PORT_COUNT - 1u);
    return RKG_DISP_CTM_BAD_PORT;
  }
  if (Disp->Color.Ctm.Enable == 0u) {
    return RKG_DISP_CTM_SWITCH_OFF;
  }
  if (Identity != 0u || Matrix == NULL) {
    return RkgDispCtmDisable(Disp, Port);
  }
  P = &Disp->Color.Ctm.Port[Port];
  if (P->Valid != 0u && P->On != 0u && P->Pending == 0u && RkgDispCtmSameMatrix(&P->Matrix, Matrix)) {
    P->SameCount++;
    if (P->SameLogged == 0u) {
      P->SameLogged = 1u;
      GpuLog('I', "disp.ctm: install on port %lu: the same matrix is already installed, no register written; later "
             "identical installs are only counted", Port);
    }
    RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_SAME);
    return RKG_DISP_CTM_SAME;
  }
  return RkgDispCtmWrite(Disp, Port, Matrix, 0u, "install");
}

// 关表：清使能位与更新位，提交并读回。表本来就没开时一笔不写；口不在出帧时只记关表请求（表开着时），
// 唤醒后的重装把表关掉。PASSIVE，调用方持 Disp->Lock。
uint32_t
RkgDispCtmDisable (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  PRKG_DISP_CTM_PORT P;
  ULONG    CtrlOff;
  ULONG    Ctrl = 0u;
  uint32_t PortState;
  uint32_t Live;
  uint32_t On;
  uint32_t Rc;

  if (Disp == NULL) {
    return RKG_DISP_CTM_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('W', "disp.ctm: disable rejected: port %lu is out of range (0..%u); nothing written", Port,
           RKG_DISP_PORT_COUNT - 1u);
    return RKG_DISP_CTM_BAD_PORT;
  }
  if (Disp->Color.Ctm.Enable == 0u) {
    return RKG_DISP_CTM_SWITCH_OFF;
  }
  if (Disp->Vop2 == NULL) {
    if (RkgDispCtmFirstFail(Disp, Port, RKG_DISP_CTM_NO_WINDOW)) {
      GpuLog('W', "disp.ctm: disable on port %lu: the vop2 window is not mapped; nothing written", Port);
    }
    RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_NO_WINDOW);
    return RKG_DISP_CTM_NO_WINDOW;
  }
  P = &Disp->Color.Ctm.Port[Port];
  CtrlOff = RkgDispCtmCtrlOff(Port);
  PortState = RkgDispColorPortState(Disp, Port);
  Live = (PortState == RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u;
  // 出帧的口按寄存器判表开没开；不出帧的口读回不可信（待机的口不取影子寄存器），按软件记录判。
  if (Live != 0u) {
    Ctrl = RkgDispVop2ReadCached(Disp, CtrlOff);
    On = ((Ctrl & (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) != 0u) ? 1u : 0u;
  } else {
    On = P->On;
  }
  switch (RkgDispCtmPortAction(Live, 1u, On)) {
    case RKG_DISP_CTM_ACT_NOTHING:
      P->On = 0u;
      P->Valid = 0u;
      P->Identity = 0u;
      P->Pending = 0u;
      RkgDispCtmRecord(Disp, Port, RKG_DISP_CTM_OFF_OK);
      return RKG_DISP_CTM_OFF_OK;
    case RKG_DISP_CTM_ACT_STORE:
      return RkgDispCtmStore(Disp, Port, NULL, PortState, "disable");
    default:
      break;
  }
  Rc = RkgDispCtmClearCtrl(Disp, Port, "disable");
  if (Rc == RKG_DISP_CTM_OFF_OK) {
    P->On = 0u;
    P->Valid = 0u;
    P->Identity = 0u;
    P->Pending = 0u;
    GpuLog('I', "disp.ctm: 3D LUT off on port %lu (vp%lu): ctrl 0x%08x -> 0x%08x", Port, RkgDispPortHw[Port].Vp,
           Ctrl, RkgDispCtmSnapCtrl(Ctrl));
  } else {
    RkgDispCtmKeep(P, NULL);                       // 没关成：关表请求留着，下一次颜色事件再关
  }
  RkgDispCtmRecord(Disp, Port, Rc);
  return Rc;
}

// 事件触发的重装：端口点亮、换模式、显示器电源恢复之后按缓存的矩阵重写一遍（硬件可能已经丢了表）。
// 内容与上一次相同也写，日志只写第一次，之后只计数。PASSIVE，调用方持 Disp->Lock。
uint32_t
RkgDispCtmReinstall (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  PRKG_DISP_CTM_PORT P;

  if (Disp == NULL) {
    return RKG_DISP_CTM_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_CTM_BAD_PORT;
  }
  if (Disp->Color.Ctm.Enable == 0u) {
    return RKG_DISP_CTM_SWITCH_OFF;
  }
  P = &Disp->Color.Ctm.Port[Port];
  if (P->Valid == 0u) {
    return RKG_DISP_CTM_OFF_OK;
  }
  if (P->Identity != 0u) {
    return RkgDispCtmDisable(Disp, Port);
  }
  return RkgDispCtmWrite(Disp, Port, &P->Matrix, 1u, "reinstall");
}

// 这个口的 CTM 能力位能不能报：开关为 1、缓冲分配成功、端口报给系统。DRIVERCAPS 的色彩变换能力位与按目标入口都按它判。
uint32_t
RkgDispCtmAvailable (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Disp->Color.Ctm.Enable == 0u) {
    return 0u;
  }
  return (Disp->Color.Ctm.Port[Port].Available != 0u) ? 1u : 0u;
}

// 取快照之后调：把第一个口快照里 3D 表控制寄存器的保存值清掉两位使能，整组写回时表一定关闭。
// 项不在快照里（开关为 0、读失败）时是空操作。PASSIVE，RkgDispStart 的单线程里调。
VOID
RkgDispCtmSnapForceOff (_Inout_ PRKG_DISP Disp)
{
  ULONG Off;
  ULONG I;

  if (Disp == NULL || Disp->Color.Ctm.Enable == 0u) {
    return;
  }
  Off = RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + RKG_DISP_CTM_3D_LUT_CTRL_OFF;
  for (I = 0; I < RKG_DISP_SNAP_VP2_MAX; I++) {
    if (Disp->Post.Port0Snap.Vp2[I].Off == Off) {
      Disp->Post.Port0Snap.Vp2[I].Val = RkgDispCtmSnapCtrl(Disp->Post.Port0Snap.Vp2[I].Val);
      return;
    }
  }
}
