// dispout_pblt.c：呈现 GPU 拷贝的每帧路线——普通（应用）上下文上的 Blt 由内核往这次 Present 的 DMA 缓冲里
// 写参数块与每块四条指令（参数块在前），模板流（用户态编好的拷贝程序）在应用自己的队列上执行，像素不再读回 CPU。
// 文档：DSP-PRES-BLT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 当前行为与契约：
//   * 普通（应用）上下文上没登记的 Blt 返回 STATUS_NOT_SUPPORTED，原因串 "blt/fill on a non-null context"；
//     上下文没有组（C->Group == NULL）时同样拒绝。前 8 次另记一行诊断（私有数据、DMA 缓冲、三处映射）。
//     登记过的上下文走 GPU 拷贝（driver/ddi.c 的 Blt 入口）。
//   * 交帧回调带的 32 字节私有数据到不了内核（开发板实测 priv 0、指针为 null），所以每帧的参数只能取自上下文里的
//     登记与分配记录。
//   * 布局是 pAllocationInfo：源在索引 1、目的在索引 2；段 1、源 VA 2d000、目的 VA 1a3000、DMA 缓冲 65536 字节、
//     DMA 的 GPU 地址 800000010000，三者在应用进程的页表里都已映射（开发板实测）。
//   * 参数块与指令的编码、矩形与子矩形的核对、红蓝交换模板的选择都在纯函数里（dispout_calc.c，主机单测）。
//   * 提交路径的校验要求 StreamAddr 64 字节对齐、StreamSize 是 8 的倍数、私有数据头是 RKG_SUB_PRIV
//     （ddi.c 的 RkgSubmitUser、hwq_calc.c 的 RkgHwqSubmitCheck）。参数块在 DMA 开头（每块 64 字节），指令区紧跟其后，
//     StreamAddr = DMA 地址 + Ops × 64 仍 64 字节对齐，StreamSize = 8 + Ops × 32 是 8 的倍数。
//   * 指令区开头一条 REQ_RESOURCE：模板流的 RUN_COMPUTE 要命令流已申请计算资源，登记的队列不一定申请过
//     （PanVK 的 0 号队列只申请 IDVS 与分块），没有申请时 RUN_COMPUTE 一直不执行，记录不完成。申请的掩码与理由见
//     dispout_calc.h 的 RKG_DISP_PBLT_REQ_RES_MASK。
//   * 写入点：pDmaBuffer 前移参数块加指令区的总字节数，落在指令区末尾。硬件调度下系统随后对同一条有组队列调
//     SignalMonitoredFence（PRESENTBLT），它在写入点接着写 GPU 写值指令并加长记录的 StreamSize（hwq.c）；
//     参数块不在写入点之后，不会被盖掉。私有数据写入点不前移：SignalMonitoredFence 在写入点上找到这份 RKG_SUB_PRIV。
//   * pPatchLocationListOut 在 WDDM 的 GPU 虚拟地址模式下标为 Not used [SDK: d3dkmddi.h]，所以这条路线
//     一条补丁都不写：参数块与指令用的是 DMA 缓冲的 GPU 地址，模板流与源、目的同在那个进程的地址空间里。
//
// 安全规则（本文件的不变式）：
//   1. 源与目的起点的 GPU 地址只用 dxgkrnl 在联合体里给的值；分配记录只提供宽高、行距、格式。记录里没有进程内的
//      GPU 地址（只有段号与段内地址 ResAddr），所以地址没法从记录取（driver/alloc.c 的分配记录）。
//      用户态给的任何地址（交帧的 pPrivateDriverData、登记里的两个模板流地址）都不参与算源与目的的地址。
//   2. 每个矩形都同时按分配记录的宽高裁：越界、为空、尺寸不等、子矩形越出目的矩形都整帧拒绝，不做裁剪、不做拉伸。
//      表面布局只认线性：AFBC 与认不出的布局整帧拒绝（与空上下文路线同一个判定），AFBC 的行距不是线性行距。
//   3. 所有核对在写字节之前做完；写字节时先算进栈上的缓冲，最后一次拷进 DMA。任一项不符，DMA 缓冲与 DMA 私有数据
//      一个字节都不写，pDmaBuffer 不前移。
//   4. DmaSize 不改：只前移 pDmaBuffer。系统按前移量算这次的 DMA 长度（开发板实测硬件队列提交的 DmaBufferSize
//      等于前移量）。
#include "wddmif.h"          // render.h（RKG_ENGINE 的 Csif）、rk3588gpu_wddm.h（RKG_SUB_PRIV）
#include "jobseq.h"          // JsParamsFromCsif：队列的 CS 参数寄存器号（与环序言同源）
#include "dispout.h"

// 一次要写的字节按 8 字节对齐：RXGK 的指令流按 8 字节编码，CALL 的前一条 MOV48 也要按 8 字节写。
// 用联合体而不是裸 UCHAR 数组，保证所有指令槽在栈上真的按 8 字节对齐。
typedef union _RKG_DISP_PBLT_STREAM {
  UINT64 Q[RKG_DISP_PBLT_ALL_BYTES / sizeof(UINT64)];
  UCHAR  Raw[RKG_DISP_PBLT_ALL_BYTES];
} RKG_DISP_PBLT_STREAM;

static volatile LONG RkgDispPBltSeq;    // 帧级日志的序号：只用于限频与行里的 #N

// 本路线自己判出的拒绝原因串（下标 = dispout.h 的 RKG_DISP_PBLT_I_*）。日志打串，不打印数字。
_Use_decl_annotations_
const char *
RkgDispPBltWhyName (ULONG Index)
{
  switch (Index) {
  case RKG_DISP_PBLT_I_SHAPE:  return "surface or rectangle check";
  case RKG_DISP_PBLT_I_LAYOUT: return "present allocation layout";
  case RKG_DISP_PBLT_I_RECORD: return "allocation record";
  case RKG_DISP_PBLT_I_FILL:   return "color fill on the gpu copy route";
  case RKG_DISP_PBLT_I_DMA:    return "dma buffer";
  case RKG_DISP_PBLT_I_PRIV:   return "dma private data";
  case RKG_DISP_PBLT_I_REGS:   return "queue cs registers";
  case RKG_DISP_PBLT_I_FLAGS:  return "present flags other than blt";
  case RKG_DISP_PBLT_I_MULTIPASS: return "multipass present offset";
  default:                     return "unknown";
  }
}

// 记一次拒绝：先加这一格的计数，回"是不是这一格的第一条"（日志每种原因只写第一次，之后只计数）。
static BOOLEAN
RkgDispPBltFirstSeen (PRKG_DISP Disp, ULONG Index)
{
  if (Disp == NULL || Index >= RKG_DISP_PBLT_I_COUNT) {
    return FALSE;
  }
  return (InterlockedIncrement(&Disp->PBltReasons[Index]) == 1) ? TRUE : FALSE;
}

// 记一次纯函数判出的拒绝：格子照旧加一，回"这个原因码是不是第一次"（shape 那一格底下有十几种原因，
// 按原因码分别写第一条详情行）。原因码越界（例如 RKG_DISP_PBLT_SWAP_*）时只按格子判。
static BOOLEAN
RkgDispPBltShapeSeen (PRKG_DISP Disp, ULONG Index, uint32_t Reason)
{
  BOOLEAN First = RkgDispPBltFirstSeen(Disp, Index);
  LONG    Bit   = (Reason > RKG_DISP_PBLT_OK && Reason < RKG_DISP_PBLT_E_COUNT) ? (1L << Reason) : 0;

  if (Disp == NULL || Bit == 0) {
    return First;
  }
  if ((InterlockedOr(&Disp->PBltShapeSeen, Bit) & Bit) == 0) {
    First = TRUE;
  }
  return First;
}

// 普通上下文的 Blt 走 GPU 拷贝。参数与不变式见本文件开头与 dispout.h 的声明。
NTSTATUS
RkgDispPBltPresent (_In_ PGPU_DEVICE Dev, _In_ const RKG_PRESENT_BLT_REG *Reg,
                    _In_ const RKG_DISP_BLT_PROBE *Probe, _In_ BOOLEAN Known,
                    _Inout_ DXGKARG_PRESENT *P, _Out_ RKG_DISP_PBLT_DONE *Done, _Out_ PCSTR *Why)
{
  PRKG_DISP                Disp = (Dev != NULL) ? Dev->Disp : NULL;
  RKG_DISP_BLT_ALLOC       Src;
  RKG_DISP_BLT_ALLOC       Dst;
  RKG_DISP_PBLT_FRAME      Frame;
  RKG_PRESENT_BLT_PARAMS   Params[RKG_DISP_PBLT_OPS_MAX];
  RKG_DISP_PBLT_STREAM     Stream;
  RKG_SUB_PRIV            *Priv;
  JS_PARAMS                Jp;
  NTSTATUS                 St = STATUS_INVALID_PARAMETER;
  NTSTATUS                 Qs;
  uint32_t                 Ops = 0;
  uint32_t                 Swap;
  uint32_t                 Reason = RKG_DISP_PBLT_OK;
  uint32_t                 TemplateSize;
  uint64_t                 TemplateVa;
  uint64_t                 StreamVa;
  uint32_t                 Need;
  uint32_t                 Advance;
  uint32_t                 StreamSize = 0;
  uint32_t                 AddrReg = 0;
  uint32_t                 ValReg = 0;
  ULONG                    Idx = RKG_DISP_PBLT_I_SHAPE;
  ULONG                    BL;                          // 布局核对的轮次：0 = 源、1 = 目的
  LONG                     Nth;

  if (Why != NULL) {
    *Why = "?";
  }
  if (Done != NULL) {
    RtlZeroMemory(Done, sizeof(*Done));
  }
  if (Done == NULL || Why == NULL || Reg == NULL || Probe == NULL || P == NULL) {
    return STATUS_INVALID_PARAMETER;                       // 调用方给错，没有可写的对象，也没有可记的计数
  }

  // ---- 1. 前提：布局认得出、是 Blt、DMA 与私有数据可用 ------------------------------------------------------------
  if (!Known) {
    Idx = RKG_DISP_PBLT_I_LAYOUT;
    St  = STATUS_INVALID_PARAMETER;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      // 认不出的那一项与句柄值：目的句柄经 RkgAllocQueryOpen 认不出时是目的项（pAllocationInfo 没给、句柄为 0
      // 也落在这里），否则源项（只有 Blt 读源）；两项都认得出而探测仍失败的是参数缺失。项数不是拒绝依据，
      // 只作附注（它是上下文分配的个数，应用的位块呈现上是 0）。
      RKG_DISP_BLT_ALLOC Tmp;
      BOOLEAN DstOk = NT_SUCCESS(RkgAllocQueryOpen(Probe->DstHandle, Dev, &Tmp));
      BOOLEAN SrcOk = (P->Flags.Blt == 0) ||
                      ((Probe->SrcHandle != NULL) && NT_SUCCESS(RkgAllocQueryOpen(Probe->SrcHandle, Dev, &Tmp)));
      GpuLog('W', "disp.pblt: reject %s: pAllocationInfo is not usable: %s item unrecognized (dst handle %p src handle %p) "
             "(counts src %u dst %u, flags 0x%x src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u)", RkgDispPBltWhyName(Idx),
             (!DstOk) ? "destination" : ((!SrcOk) ? "source" : "argument"),
             Probe->DstHandle, Probe->SrcHandle, P->NumSrcAllocations, P->NumDstAllocations, P->Flags.Value,
             P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom,
             P->DstRect.left, P->DstRect.top, P->DstRect.right, P->DstRect.bottom, P->SubRectCnt);
    }
    goto Reject;
  }
  if (P->Flags.ColorFill) {
    Idx = RKG_DISP_PBLT_I_FILL;
    St  = STATUS_NOT_SUPPORTED;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: flags 0x%x has ColorFill set (this route copies a blt only; "
             "the null-context path keeps doing fills)", RkgDispPBltWhyName(Idx), P->Flags.Value);
    }
    goto Reject;
  }
  // 除 Blt（0x1）以外的位都不做：色键、LinearToSrgb、立体、旋转、MPO、保留位。按原样复制像素会把效果丢掉，
  // 空上下文的路线也是这么拒的（driver/dispout_blt.c）。
  if ((P->Flags.Value & ~0x1u) != 0) {
    Idx = RKG_DISP_PBLT_I_FLAGS;
    St  = STATUS_NOT_SUPPORTED;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: flags 0x%x has bits other than Blt (0x1); src %ld,%ld-%ld,%ld "
             "dst %ld,%ld-%ld,%ld", RkgDispPBltWhyName(Idx), P->Flags.Value, P->SrcRect.left, P->SrcRect.top,
             P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top, P->DstRect.right,
             P->DstRect.bottom);
    }
    goto Reject;
  }
  // 多趟呈现（MultipassOffset 非 0）不做，与空上下文的路线同口径（driver/dispout_blt.c）。
  if (P->MultipassOffset != 0) {
    Idx = RKG_DISP_PBLT_I_MULTIPASS;
    St  = STATUS_NOT_SUPPORTED;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: MultipassOffset %u (this route copies one pass)",
             RkgDispPBltWhyName(Idx), P->MultipassOffset);
    }
    goto Reject;
  }
  if (P->pDmaBuffer == NULL || P->DmaBufferGpuVirtualAddress == 0ull ||
      (P->DmaBufferGpuVirtualAddress & (RKG_DISP_PBLT_DMA_ALIGN - 1u)) != 0ull) {
    Idx = RKG_DISP_PBLT_I_DMA;
    St  = STATUS_INVALID_PARAMETER;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: pDmaBuffer %p, gpu address %llx, size %u, alignment %u",
             RkgDispPBltWhyName(Idx), P->pDmaBuffer, P->DmaBufferGpuVirtualAddress, P->DmaSize, RKG_DISP_PBLT_DMA_ALIGN);
    }
    goto Reject;
  }
  if (P->pDmaBufferPrivateData == NULL ||
      (P->DmaBufferPrivateDataSize < (UINT)sizeof(RKG_SUB_PRIV))) {
    Idx = RKG_DISP_PBLT_I_PRIV;
    St  = STATUS_INVALID_PARAMETER;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: pDmaBufferPrivateData %p, size %u, need %u (RKG_SUB_PRIV)",
             RkgDispPBltWhyName(Idx), P->pDmaBufferPrivateData, P->DmaBufferPrivateDataSize,
             (UINT)sizeof(RKG_SUB_PRIV));
    }
    goto Reject;
  }

  // ---- 2. 两个打开句柄 → 分配记录（宽高、行距、格式） --------------------------------------------------------------
  Qs = RkgAllocQueryOpen(Probe->SrcHandle, Dev, &Src);
  if (!NT_SUCCESS(Qs)) {
    Idx = RKG_DISP_PBLT_I_RECORD;
    St  = STATUS_INVALID_PARAMETER;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: source open handle %p (layout %u), status 0x%08x",
             RkgDispPBltWhyName(Idx), Probe->SrcHandle, Probe->Layout, (ULONG)Qs);
    }
    goto Reject;
  }
  Qs = RkgAllocQueryOpen(Probe->DstHandle, Dev, &Dst);
  if (!NT_SUCCESS(Qs)) {
    Idx = RKG_DISP_PBLT_I_RECORD;
    St  = STATUS_INVALID_PARAMETER;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: destination open handle %p (layout %u), status 0x%08x",
             RkgDispPBltWhyName(Idx), Probe->DstHandle, Probe->Layout, (ULONG)Qs);
    }
    goto Reject;
  }

  // ---- 3. 表面布局：只按线性写像素，AFBC 与认不出的布局都整帧拒绝 ------------------------------------------------
  // 两条路线共用 RkgDispCalcBltLayoutOk；放在几何、行距与格式之前：AFBC 表面的 Pitch 不是线性行距，先核几何会把
  // 它误报成参数不合格。先源后目的，任一不过就停在这一步；同一原因码只写第一次详情行，之后只计数。
  for (BL = 0; BL < 2u; BL++) {
    const RKG_DISP_BLT_ALLOC *LA = (BL == 0u) ? &Src : &Dst;
    PCSTR                     Which = (BL == 0u) ? "source" : "destination";
    HANDLE                    Handle = (BL == 0u) ? Probe->SrcHandle : Probe->DstHandle;

    if (RkgDispCalcBltLayoutOk(LA->Layout) == RKG_DISP_PBLT_OK) {
      continue;
    }
    Idx = RKG_DISP_PBLT_I_SHAPE;
    St  = STATUS_NOT_SUPPORTED;
    if (RkgDispPBltShapeSeen(Disp, Idx, RKG_DISP_PBLT_E_TILED)) {
      GpuLog('W', "disp.pblt: reject %s: surface layout not linear: %s open handle %p layout %u "
             "(0 = linear, 1 = afbc), %ux%u pitch %u format %u", RkgDispPBltWhyName(Idx), Which, Handle,
             LA->Layout, LA->Width, LA->Height, LA->Pitch, LA->Format);
    }
    goto Reject;
  }

  // ---- 4. 队列的 CS 参数寄存器号（与环序言同源；取不到就不写流） --------------------------------------------------
  if (Dev->Eng == NULL ||
      JsParamsFromCsif(&Jp, Dev->Eng->Csif.cs_reg_count, Dev->Eng->Csif.unpreserved_cs_reg_count,
                       Dev->Eng->Csif.scoreboard_slot_count) != JS_OK) {
    Idx = RKG_DISP_PBLT_I_REGS;
    St  = STATUS_INVALID_PARAMETER;
    if (RkgDispPBltFirstSeen(Disp, Idx)) {
      GpuLog('W', "disp.pblt: reject %s: cs regs %u, unpreserved %u, scoreboards %u (queue %u)",
             RkgDispPBltWhyName(Idx), (Dev->Eng != NULL) ? Dev->Eng->Csif.cs_reg_count : 0u,
             (Dev->Eng != NULL) ? Dev->Eng->Csif.unpreserved_cs_reg_count : 0u,
             (Dev->Eng != NULL) ? Dev->Eng->Csif.scoreboard_slot_count : 0u, Reg->QueueIndex);
    }
    goto Reject;
  }
  AddrReg = (uint32_t)Jp.AddrReg;                       // 本板 92：MOV48 / CALL 的地址寄存器
  ValReg  = (uint32_t)Jp.ValReg;                        // 本板 94：MOV32 / CALL 的值寄存器

  // ---- 5. 算参数块：两块表面取自分配记录，两个矩形与子矩形在这里核 ------------------------------------------------
  RtlZeroMemory(&Frame, sizeof(Frame));
  Frame.Src.Va     = Probe->SrcVa;                          // dxgkrnl 给的起点 GPU 地址（见文件头第 1 条）
  Frame.Src.Width  = Src.Width;
  Frame.Src.Height = Src.Height;
  Frame.Src.Pitch  = Src.Pitch;
  Frame.Src.Format = Src.Format;
  Frame.Dst.Va     = Probe->DstVa;
  Frame.Dst.Width  = Dst.Width;
  Frame.Dst.Height = Dst.Height;
  Frame.Dst.Pitch  = Dst.Pitch;
  Frame.Dst.Format = Dst.Format;
  Frame.SrcRect    = *RkgDispBltRectOf(&P->SrcRect);
  Frame.DstRect    = *RkgDispBltRectOf(&P->DstRect);
  Frame.GroupSize  = Reg->GroupSize;

  Ops = RkgDispCalcPBltParams(&Frame, RkgDispBltRectOf(P->pDstSubRects), P->SubRectCnt, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
  if (Ops == 0u) {
    Idx = RKG_DISP_PBLT_I_SHAPE;
    // 参数越界是调用参数的问题，格式与拉伸是能力问题：与空上下文路线的口径一致（driver/dispout_blt.c）。
    St  = (Reason == RKG_DISP_PBLT_E_STRETCH || Reason == RKG_DISP_PBLT_E_FORMAT) ? STATUS_NOT_SUPPORTED
                                                                                 : STATUS_INVALID_PARAMETER;
    if (RkgDispPBltShapeSeen(Disp, Idx, Reason)) {
      GpuLog('W', "disp.pblt: reject %s: %s; src [%llx %ux%u pitch %u fmt %u] dst [%llx %ux%u pitch %u fmt %u] "
             "src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u group %u", RkgDispPBltWhyName(Idx),
             RkgDispCalcPBltReasonName(Reason), Frame.Src.Va, Frame.Src.Width, Frame.Src.Height, Frame.Src.Pitch,
             Frame.Src.Format, Frame.Dst.Va, Frame.Dst.Width, Frame.Dst.Height, Frame.Dst.Pitch, Frame.Dst.Format,
             P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top,
             P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, Reg->GroupSize);
    }
    goto Reject;
  }

  // ---- 6. 选模板：按（源，目的）两个格式。8 位两族内存序不同时用红蓝交换模板；10 位源配 10 位目的用普通
  //         模板，配 8 位目的用转换模板——它只在第 2 版登记里有：地址按交换流之后 64 字节对齐派生
  //         （RkgDispCalcPBltConvVa），长度在登记的 Reserved 字段里。
  Swap = RkgDispCalcPBltSwap(Frame.Src.Format, Frame.Dst.Format);
  if (Swap == RKG_DISP_PBLT_SWAP_BAD) {
    Idx = RKG_DISP_PBLT_I_SHAPE;
    St  = STATUS_NOT_SUPPORTED;
    // 交换码从 0x100 起，不进原因码位图；两个格式有一边不认识（含 8 位源配 10 位目的），与 E_FORMAT 同一类原因。
    if (RkgDispPBltShapeSeen(Disp, Idx, RKG_DISP_PBLT_E_FORMAT)) {
      GpuLog('W', "disp.pblt: reject %s: %s; src format %u, dst format %u (registered source format %u)",
             RkgDispPBltWhyName(Idx), RkgDispCalcPBltReasonName(Swap), Frame.Src.Format, Frame.Dst.Format,
             (ULONG)Reg->SrcFormat);
    }
    goto Reject;
  }
  if (RkgDispCalcPBltConvReady(Frame.Src.Format, Reg->Version) == 0u) {
    Idx = RKG_DISP_PBLT_I_SHAPE;
    St  = STATUS_NOT_SUPPORTED;
    // 10 位源的帧进了只有第 1 版登记的上下文：没有转换模板流，普通与交换模板都不能顶替（搬出来颜色全错），
    // 按格式不支持拒。原因码 E_CONV 进位图，同一个原因只写第一次详情。
    if (RkgDispPBltShapeSeen(Disp, Idx, RKG_DISP_PBLT_E_CONV)) {
      GpuLog('W', "disp.pblt: reject %s: %s; src format %u, dst format %u, registration version %u reserved %u "
             "(only version 2 carries the 10-bit conversion template; this frame keeps the cpu readback route)",
             RkgDispPBltWhyName(Idx), RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_CONV), Frame.Src.Format,
             Frame.Dst.Format, (ULONG)Reg->Version, Reg->Reserved);
    }
    goto Reject;
  }
  if (Swap == RKG_DISP_PBLT_SWAP_RB) {
    TemplateVa   = Reg->SwapVa;
    TemplateSize = Reg->SwapSize;
  } else if (Swap == RKG_DISP_PBLT_SWAP_CONV) {
    TemplateVa   = RkgDispCalcPBltConvVa(Reg);
    TemplateSize = Reg->Reserved;
  } else {
    TemplateVa   = Reg->TemplateVa;
    TemplateSize = Reg->TemplateSize;
  }

  // ---- 7. DMA 空间：参数块在前、指令在后；总占用与执行长度分别算，装不下就换更大的缓冲重试 -----------------------
  Need = RkgDispCalcPBltLayout(Ops, &StreamSize);       // Ops 已由参数块函数核成 1～6
  if (Need > P->DmaSize) {
    // 这是 DDI 约定的重试，不算拒绝：只记 dma 那一格与原因，PBltRejects 不加（与空上下文路线同口径）。
    if (RkgDispPBltFirstSeen(Disp, RKG_DISP_PBLT_I_DMA)) {
      GpuLog('W', "disp.pblt: reject %s: DmaSize %u, need %u (%u subrect(s) x %u bytes + %u bytes REQ_RESOURCE)",
             RkgDispPBltWhyName(RKG_DISP_PBLT_I_DMA), P->DmaSize, Need, Ops, RKG_DISP_PBLT_OP_BYTES,
             RKG_DISP_PBLT_REQ_RES_BYTES);
    }
    *Why = RkgDispPBltWhyName(RKG_DISP_PBLT_I_DMA);
    return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
  }

  // ---- 8. 编码：生产纯函数把参数块放在 DMA 开头、指令区紧跟其后，先全算进栈上的缓冲 ------------------------------
  // 返回值是 pDmaBuffer 的前移量（参数块加指令区），第 9 步按它前移；与第 7 步的布局不一致时整帧拒绝。
  RtlZeroMemory(&Stream, sizeof(Stream));
  Advance = RkgDispCalcPBltStream(P->DmaBufferGpuVirtualAddress, TemplateVa, TemplateSize,
                                  AddrReg, RKG_PRESENT_BLT_CALL_ADDR_REG, ValReg, Params, Ops,
                                  Stream.Q, Need, &StreamSize, &Reason);
  if (Advance != Need) {
    Idx = RKG_DISP_PBLT_I_SHAPE;
    St  = STATUS_INVALID_PARAMETER;
    if (RkgDispPBltShapeSeen(Disp, Idx, Reason)) {
      GpuLog('W', "disp.pblt: reject %s: %s; dma gpu address %llx, template %llx+%u, regs %u/%u/%u, ops %u",
             RkgDispPBltWhyName(Idx), RkgDispCalcPBltReasonName(Reason), P->DmaBufferGpuVirtualAddress,
             TemplateVa, TemplateSize, AddrReg, RKG_PRESENT_BLT_CALL_ADDR_REG, ValReg, Ops);
    }
    goto Reject;
  }

  // ---- 9. 落字节：执行范围只含指令区；pDmaBuffer 前移整个占用，写入点在指令区末尾 ----------------------------------
  StreamVa = P->DmaBufferGpuVirtualAddress + (Need - StreamSize);
  RtlCopyMemory(P->pDmaBuffer, &Stream, Need);
  Priv = (RKG_SUB_PRIV *)P->pDmaBufferPrivateData;
  RtlZeroMemory(Priv, sizeof(*Priv));
  Priv->Magic      = RKG_SUB_PRIV_MAGIC;
  Priv->Version    = RKG_SUB_PRIV_VERSION;
  Priv->Flags      = RKG_SUB_F_PRESENT_BLT;               // 提交路径按这一位认内核写的呈现记录
  Priv->QueueCount = 1u;
  Priv->Queues[0].QueueIndex = (UINT8)Reg->QueueIndex;
  Priv->Queues[0].StreamAddr = StreamVa;
  Priv->Queues[0].StreamSize = StreamSize;
  P->pDmaBuffer = (PUCHAR)P->pDmaBuffer + Advance;      // 参数块与指令区都在这次提交的 DMA 长度之内

  if (Disp != NULL) {
    InterlockedIncrement(&Disp->PBltFrames);
    InterlockedExchangeAdd(&Disp->PBltOps, (LONG)Ops);
    InterlockedExchangeAdd(&Disp->PBltBytes, (LONG)StreamSize);
  }
  Done->Ops          = Ops;
  Done->Bytes        = StreamSize;
  Done->StreamVa     = StreamVa;
  Done->TemplateSize = TemplateSize;
  Done->Rb           = (Swap == RKG_DISP_PBLT_SWAP_RB) ? 1u : 0u;
  Done->Conv         = (Swap == RKG_DISP_PBLT_SWAP_CONV) ? 1u : 0u;

  Nth = InterlockedIncrement(&RkgDispPBltSeq);
  if (Nth <= (LONG)RKG_DISP_PBLT_LOG_FIRST || (Nth % (LONG)RKG_DISP_PBLT_LOG_EVERY) == 0) {
    GpuLog('I', "disp.pblt: copy #%ld ok ops %u bytes %u dma %llx+%u stream %llx template %llx+%u (%s) queue %u group %u",
           Nth, Ops, StreamSize, P->DmaBufferGpuVirtualAddress, Need, StreamVa, TemplateVa, TemplateSize,
           (Swap == RKG_DISP_PBLT_SWAP_RB) ? "red-blue swap"
           : (Swap == RKG_DISP_PBLT_SWAP_CONV) ? "10-bit conversion" : "plain", Reg->QueueIndex, Reg->GroupSize);
  }
  if (Why != NULL) {
    *Why = "ok";
  }
  return STATUS_SUCCESS;

Reject:
  // 计数与原因串：每种原因只在第一次写详情行，之后只计这一格；纯函数判出的原因按原因码分别记第一次
  // （PBltShapeSeen 位图），总数另计一格。
  if (Disp != NULL) {
    InterlockedIncrement(&Disp->PBltRejects);
  }
  *Why = RkgDispPBltWhyName(Idx);
  return St;
}
