// ddi_disp.c：Display 变体专有的三个桩（原 ddi.c 第 9 节，只在 !RKG_MCDM 编入）与周期帧通知的开关 PeriodicFrame
//   （MCDM 变体下是恒 0 的一套，所以 MCDM 下本文件也不空）。挂表在 ddi.c 的 DriverEntry。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：DSP-PRES-BLT、DSP-SCAN-PFN
//
// 主要函数：
//   RkgDxgkSubmitCommandStub / RkgDxgkPresentStub / RkgDxgkControlInterruptStub  Display 变体的三个桩；Present 按
//                                    DXGK_PRESENTFLAGS 分四类计数
//   RkgPfnReadSwitch / RkgDispPfnSwitchValue / RkgPfnSwitchOn  周期帧通知开关的读取、缓存值与挂不挂两个 DDI 的判定
#include "ddi_priv.h"         // 本组几份共用的内部声明（句柄 → 上下文、观察日志限频、互调的原型）
#include "dispout.h"          // RkgDispIrqInit / RkgDispControlInterrupt（显示中断与 ControlInterrupt）
#include "dispout_vrr.h"      // RkgVrrCalcSwitch：周期帧通知开关 PeriodicFrame 借用的归一（Vrr 开关在 feature.c）

// =====================================================================================================================
// 9. Display 变体专有的桩。只在 !RKG_MCDM 编入、只在 DriverEntry 挂。
//    dxgkrnl!ADAPTER_RENDER::CreateRenderCore 对非 ComputeOnly 适配器要求 SubmitCommand / ControlInterrupt / Present 非 NULL
//    （缺则 triage 0x21A "Not all the render relevant DDIs are NULL." → STATUS_REVISION_MISMATCH，设备报 Code 43）。
//    MCDM 变体由 dxgkrnl CheckMcdmDdiOverall 自填 DefaultDdiSubmitCommand / DefaultDdiPresent（返回 STATUS_NOT_SUPPORTED）并豁免
//    ControlInterrupt，所以 MCDM 不挂。行为照 dxgkrnl 的默认桩：记日志、返回 NOT_SUPPORTED；ControlInterrupt 返回 NOT_IMPLEMENTED
//    （桩没有 VSync 的实现；有显示上下文时 CRTC_VSYNC 转给显示一侧）。不计数（RKG_DDI_* 不含这三项）、不加锁、不分配；SubmitCommand 在 DISPATCH 级来，GpuLog 可记。
//    Present 对 Flip 类呈现返回 STATUS_SUCCESS、不写 DMA；Blt / ColorFill 见 RkgDxgkPresentStub。MCDM 变体的
//    DefaultDdiPresent 一律 NOT_SUPPORTED，Flip 类呈现在 MCDM 上到不了这里。
// =====================================================================================================================
#if !(defined(RKG_MCDM) && RKG_MCDM)

NTSTATUS APIENTRY
RkgDxgkSubmitCommandStub (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SUBMITCOMMAND pSubmitCommand)
{
  static const DXGKARG_SUBMITCOMMAND Zero = { 0 };
  const DXGKARG_SUBMITCOMMAND       *S = (pSubmitCommand != NULL) ? pSubmitCommand : &Zero;
  LONG                               Nth;

  UNREFERENCED_PARAMETER(hAdapter);
  if (RkgObs(RKG_OBS_SUBMIT, &Nth)) {
    GpuLog('E', "ddi: SubmitCommand #%ld context %p fence %u flags 0x%x dma [%u, %u) -> STATUS_NOT_SUPPORTED (only "
           "SubmitCommandVirtual)", Nth, S->hContext, S->SubmissionFenceId, S->Flags.Value, S->DmaBufferSubmissionStartOffset,
           S->DmaBufferSubmissionEndOffset);
  }
  return STATUS_NOT_SUPPORTED;
}

/* 普通（应用）上下文上的 Blt / ColorFill 被拒时另记一行，回答改由 GPU
   拷贝之前要确认的事：用户态的私有数据能否到这里（大小与头 16 字节）、系统给的 DMA 缓冲在哪、源与目的是哪两个分配、
   三者在应用进程的 GPU 页表里有没有映射。只读、不改回码。前 RKG_DISP_BLT_APP_LOG_FIRST 条逐条记，之后只计数。 */
static VOID
RkgLogBltOnAppContext (_In_ PRKG_CONTEXT C, _In_ const DXGKARG_PRESENT *P, _In_ BOOLEAN Known,
                       _In_ const RKG_DISP_BLT_PROBE *Probe, _In_ NTSTATUS St)
{
  static const CHAR  Hex[] = "0123456789abcdef";
  static const PCSTR MapName[3] = { "n/a", "yes", "no" };    // 下标 = RKG_DISP_BLT_MAP_*
  UCHAR              Head[16];
  CHAR               HeadText[48];
  ULONG              HeadLen = 0;
  NTSTATUS           ReadSt = STATUS_SUCCESS;
  PCSTR              Where = "null";
  HANDLE             SrcHandle = NULL;
  HANDLE             DstHandle = NULL;
  ULONG64            Va[3] = { 0, 0, 0 };                   // 源、目的、DMA 缓冲
  ULONG              Map[3];
  ULONG64            Pa[3];
  PCSTR              WalkWhy = "ok";
  NTSTATUS           WalkSt;
  LONG               Nth;
  ULONG              i;
  size_t             n = 0;

  Nth = InterlockedIncrement(&C->Dev->Disp->Present.BltAppReject);
  if (Nth > (LONG)RKG_DISP_BLT_APP_LOG_FIRST) {
    return;
  }

  // 运行时转来的指针可能在用户空间，按 CreateContext 读私有数据的口径在 __try 里拷
  RtlZeroMemory(Head, sizeof(Head));
  if (P->pPrivateDriverData != NULL) {
    Where = ((ULONG_PTR)P->pPrivateDriverData >= (ULONG_PTR)MM_SYSTEM_RANGE_START) ? "kernel" : "user";
    HeadLen = (P->PrivateDriverDataSize < (UINT)sizeof(Head)) ? P->PrivateDriverDataSize : (ULONG)sizeof(Head);
    __try {
      RtlCopyMemory(Head, P->pPrivateDriverData, HeadLen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      ReadSt = GetExceptionCode();
      HeadLen = 0;
    }
  }
  if (!NT_SUCCESS(ReadSt)) {
    (VOID)RtlStringCbPrintfA(HeadText, sizeof(HeadText), "unreadable 0x%08x", (ULONG)ReadSt);
  } else {
    for (i = 0; i < HeadLen; i++) {                          // 按内存顺序逐字节，4 字节一组
      if (i != 0 && (i % 4u) == 0) {
        HeadText[n++] = ' ';
      }
      HeadText[n++] = Hex[Head[i] >> 4];
      HeadText[n++] = Hex[Head[i] & 0xFu];
    }
    HeadText[n] = '\0';
  }

  // 句柄与 VA 只取布局探测的结果（RkgDispBltProbe 是 pAllocationInfo 唯一的读者）：认不出时探测仍按项数填了句柄的原值，
  // VA 只在认出时才有
  SrcHandle = Probe->SrcHandle;
  DstHandle = Probe->DstHandle;
  if (Known) {
    Va[0] = Probe->SrcVa;
    Va[1] = Probe->DstVa;
  }
  Va[2] = P->DmaBufferGpuVirtualAddress;
  WalkSt = RkgDispBltQueryMapped(C->Device->hKmdProcess, 3u, Va, Map, Pa, &WalkWhy);
  for (i = 0; i < 3u; i++) {
    if (Map[i] > RKG_DISP_BLT_MAP_NO) {
      Map[i] = RKG_DISP_BLT_MAP_NA;
    }
  }

  GpuLog('W', "ddi: app-context blt #%ld/%u context %p flags 0x%x src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u "
         "dma %u va %llx priv %u @%s [%s] allocs src %u dst %u layout %u src [%p seg %u va %llx] dst [%p seg %u va %llx] "
         "mapped src %s dst %s dma %s%s%s%s -> 0x%08x", Nth, RKG_DISP_BLT_APP_LOG_FIRST, C, P->Flags.Value,
         P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top,
         P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, P->DmaSize, P->DmaBufferGpuVirtualAddress,
         P->PrivateDriverDataSize, Where, HeadText, P->NumSrcAllocations, P->NumDstAllocations,
         Known ? Probe->Layout : RKG_DISP_BLT_LAYOUT_NONE, SrcHandle, Known ? Probe->SrcSeg : 0, Va[0], DstHandle,
         Known ? Probe->DstSeg : 0, Va[1], MapName[Map[0]], MapName[Map[1]], MapName[Map[2]],
         NT_SUCCESS(WalkSt) ? "" : " (", NT_SUCCESS(WalkSt) ? "" : WalkWhy, NT_SUCCESS(WalkSt) ? "" : ")", (ULONG)St);
}

/* 把上下文里的呈现 GPU 拷贝登记（RKG_PRESENT_BLT_REG，48 B）拷到调用方的栈上。锁只护这次复制，
   临界区里不输出日志（Escape 与 Present 都在 PASSIVE，冲突只有另一条线程在登记或清除）。返回 TRUE = 这个上下文
   登记过（此后每帧走 GPU 拷贝），FALSE = 没登记（照旧按"普通上下文上的 Blt"拒绝）。 */
static BOOLEAN
RkgPbltRegCopy (_In_ PRKG_CONTEXT C, _Out_ RKG_PRESENT_BLT_REG *Reg)
{
  KIRQL   Irql;
  BOOLEAN Has;

  KeAcquireSpinLock(&C->PBltLock, &Irql);
  Has = C->PBltValid;
  if (Has) {
    *Reg = C->PBltReg;
  }
  KeReleaseSpinLock(&C->PBltLock, Irql);
  return Has;
}

/* 呈现入参的首见表：按"上下文种类 + DXGK_PRESENTFLAGS 原值"分组，每组第一次写一整行，之后只计数，每满
   RKG_PRESENT_COMBO_EVERY 次写一行累计数。用途：截屏、独立翻转与输出复制时系统交来哪几种 Present 要从日志里
   读出来，而 RkgObs 的限频是所有种类共用一个计数，前 16 次之后只剩每 256 次一条，少见的组合（例如独立翻转时
   dxgkrnl 不带上下文调来的 RedirectedFlip，或输出复制的位块拷贝）会被淹没。表满时多出来的组合只计一个总数，
   第一次写一行。只加日志，不改回码与分路。
   表项的键：高 32 位 = 种类 + 1（0 表示空槽），低 32 位 = Flags.Value。种类：0 不带上下文（hContext 为空，
   SupportContextlessPresent 的调用），1 空上下文，2 普通上下文，3 句柄认不出。 */
#define RKG_PRESENT_COMBO_SLOTS 16u
#define RKG_PRESENT_COMBO_EVERY 4096
static volatile LONG64 RkgPresentComboKey[RKG_PRESENT_COMBO_SLOTS];
static volatile LONG   RkgPresentComboCount[RKG_PRESENT_COMBO_SLOTS];
static volatile LONG   RkgPresentComboOverflow;

static VOID
RkgPresentComboNote (_In_opt_ HANDLE hContext, _In_opt_ PRKG_CONTEXT C, _In_ const DXGKARG_PRESENT *P)
{
  static const PCSTR KindName[4] = { "no context", "null context", "app context", "unknown handle" };
  const ULONG        Kind = (hContext == NULL) ? 0u : (C == NULL) ? 3u : C->Null ? 1u : 2u;
  const LONG64       Key = ((LONG64)(Kind + 1u) << 32) | (LONG64)P->Flags.Value;
  ULONG              i;
  LONG               Nth = 0;

  for (i = 0; i < RKG_PRESENT_COMBO_SLOTS; i++) {
    LONG64 Cur = RkgPresentComboKey[i];

    if (Cur == 0) {
      Cur = InterlockedCompareExchange64(&RkgPresentComboKey[i], Key, 0);
      if (Cur == 0) {
        Cur = Key;                                   // 本次占下这一槽
      }
    }
    if (Cur == Key) {
      Nth = InterlockedIncrement(&RkgPresentComboCount[i]);
      break;
    }
  }
  if (i == RKG_PRESENT_COMBO_SLOTS) {
    if (InterlockedIncrement(&RkgPresentComboOverflow) == 1) {
      GpuLog('W', "ddi: Present combo table full (%u slots): %s flags 0x%x and later new combinations are only counted",
             RKG_PRESENT_COMBO_SLOTS, KindName[Kind], P->Flags.Value);
    }
    return;
  }
  if (Nth == 1) {
    /* 不带上下文、带 RedirectedFlip、不带 FlipWithMultiPlaneOverlay 时（独立翻转令牌的通知，另可带立体声
       三位 0x100、0x200、0x400），pAllocationInfo 是 DXGK_PRESENTALLOCATIONINFO 数组，写出第一项。令牌通知
       也可能另带 FlipWithMultiPlaneOverlay（0x1000）：按头文件这个联合此时可能是
       DXGK_PRESENTMULTIPLANEOVERLAYINFO，不读，只写标志与计数。其它组合的这个联合按别的类型解释（位块由
       dispout_blt.c 按布局探测），这里同样不读。 */
    if (Kind == 0u && P->Flags.RedirectedFlip && !P->Flags.FlipWithMultiPlaneOverlay && P->NumSrcAllocations != 0 &&
        P->pAllocationInfo != NULL) {
      const DXGK_PRESENTALLOCATIONINFO *A = P->pAllocationInfo;

      GpuLog('I', "ddi: Present combo #%lu first seen: %s flags 0x%x interval %d dma %u priv %u allocs src %u dst %u "
             "src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u; src[0] alloc %p va %llx seg %u", i, KindName[Kind],
             P->Flags.Value, (int)P->FlipInterval, P->DmaSize, P->PrivateDriverDataSize, P->NumSrcAllocations,
             P->NumDstAllocations, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left,
             P->DstRect.top, P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, A[0].hDeviceSpecificAllocation,
             A[0].AllocationVirtualAddress, (ULONG)A[0].SegmentId);
    } else {
      GpuLog('I', "ddi: Present combo #%lu first seen: %s %p flags 0x%x interval %d dma %u priv %u allocs src %u dst %u "
             "src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u color 0x%x", i, KindName[Kind], hContext, P->Flags.Value,
             (int)P->FlipInterval, P->DmaSize, P->PrivateDriverDataSize, P->NumSrcAllocations, P->NumDstAllocations,
             P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top,
             P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, P->Color);
    }
  } else if ((Nth % RKG_PRESENT_COMBO_EVERY) == 0) {
    GpuLog('I', "ddi: Present combo #%lu: %s flags 0x%x seen %ld times", i, KindName[Kind], P->Flags.Value, Nth);
  }
}

NTSTATUS APIENTRY
RkgDxgkPresentStub (IN_CONST_HANDLE hContext, INOUT_PDXGKARG_PRESENT pPresent)
{
  static const DXGKARG_PRESENT Zero = { 0 };
  const DXGKARG_PRESENT       *P = (pPresent != NULL) ? pPresent : &Zero;
  PRKG_CONTEXT                 C = RkgContextFromHandle(hContext);
  PRKG_DISP                    Disp = (C != NULL && C->Dev != NULL) ? C->Dev->Disp : NULL;
  uint32_t                     Kind = RkgDispCalcPresentClass(P->Flags.Value);
  LONG                         Nth;

  /* 有显示上下文时按四类计数；返回 NOT_SUPPORTED 的另计一个总数。开关不设（Disp == NULL）时
     不访问任何状态，日志与返回码与没有显示上下文时相同。 */
  if (Disp != NULL) {
    InterlockedIncrement(&Disp->Present.PresentCalls);
    InterlockedIncrement(&Disp->Present.PresentKinds[Kind]);
  }
  RkgPresentComboNote(hContext, C, P);              // 只记日志：每种上下文 + 标志组合第一次写全，之后计数

  /* Present 带 DXGK_PRESENTFLAGS.Rotate（0x80）时，系统要求驱动在拷贝里把内容转到屏幕的方向
     [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_presentflags]。
     本驱动的旋转由系统合成时完成（路径支持只报 Offset0，见 dispout_vidpn.c 的 EnumVidPnCofuncModality），
     不写扫描地址、不做逐帧旋转，所以按"不支持的标志位"返回 STATUS_NOT_SUPPORTED 并单独计数。
     dxgkrnl 对非 0 返回只记一条"非法 NTSTATUS" triage，然后按成功继续，不会让适配器失败
     [参考: docs/external/dxgkrnl/flip-vsync.md]。
     只在 GpuDisplay = 1 的显示路径上判：Vop2Irq 单独打开或两个开关都不设时不判。 */
  if (Disp != NULL && Disp->GpuDisplay != 0 && P->Flags.Rotate) {
    InterlockedIncrement(&Disp->Present.RotateReject);
    if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
      GpuLog('W', "ddi: Present #%ld rotate flags 0x%x context %p -> STATUS_NOT_SUPPORTED (no driver-side rotation, "
             "composed by the system)", Nth, P->Flags.Value, hContext);
    }
    return STATUS_NOT_SUPPORTED;
  }

  /* Flip 类 Present（dwm 的 Flip 帧经 pfnPresentCb 进来）返回成功、不写 DMA——一字节不写、输出字段原样
     （pDmaBuffer / DmaSize / pDmaBufferPrivateData 不动），之后 dxgkrnl 的提交是空包，RkgSubmitUser 按空包按序完成。没有可翻的显示：
     帧由 IDD 经 D3D 用户态驱动读回取走，这里只是让 dxgkrnl 放行。Blt / ColorFill 仍下面的 NOT_SUPPORTED（不做 CPU blt） */
  if (!P->Flags.Blt && !P->Flags.ColorFill &&
      (P->Flags.Flip || P->Flags.FlipWithNoWait || P->Flags.RedirectedFlip || P->Flags.FlipWithMultiPlaneOverlay)) {
    if (RkgObs(RKG_OBS_FLIP, &Nth)) {
      GpuLog('I', "ddi: Present #%ld (flip) context %p%s flags 0x%x interval %d dma %p size %u allocs src %u dst %u src %ld,%ld-%ld,%ld -> "
             "STATUS_SUCCESS (no DMA written; no display to flip)", Nth, hContext,
             (C == NULL) ? " (unknown)" : C->Null ? " (null)" : "", P->Flags.Value, (int)P->FlipInterval, P->pDmaBuffer, P->DmaSize,
             P->NumSrcAllocations, P->NumDstAllocations, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom);
    }
    return STATUS_SUCCESS;
  }

  /* 真显示路径（GpuDisplay / Vop2Irq 任一为 1，Disp 非空）上的 Blt / ColorFill 交给 dispout_blt.c：
     校验标志、分配布局、格式、段与矩形，把拷贝/填充记进 pDmaBufferPrivateData，像素由这个 Present 之后的空上下文提交
     （RkgSubmitNull）按序用 CPU 完成。失败时返回 NOT_SUPPORTED（能力不支持）或 INVALID_PARAMETER（参数不合格），
     并把实际布局与原因记进日志 [SDK: shared/d3dkmddi.h 的 DXGK_PRESENTFLAGS、DXGK_PRESENTALLOCATIONINFO 与 DXGKARG_PRESENT]。 */
  if (Disp != NULL && (P->Flags.Blt || P->Flags.ColorFill)) {
    RKG_DISP_BLT_PROBE   Probe;
    RKG_DISP_PBLT_DONE   Done;
    NTSTATUS             St;
    PCSTR                Why = "?";
    BOOLEAN              Known = RkgDispBltProbe((C != NULL) ? C->Dev : NULL, P, &Probe);
    BOOLEAN              Gpu = FALSE;

    RtlZeroMemory(&Done, sizeof(Done));
    if (C != NULL && C->Dev != NULL && C->Device != NULL) {
      RKG_PRESENT_BLT_REG Reg;

      if (C->Null == FALSE && C->Group != NULL && RkgPbltRegCopy(C, &Reg)) {
        /* 登记过拷贝模板的普通上下文走 GPU 拷贝——模板流跑在应用自己的队列上，参数块（在前）与每块四条
           指令写进这次 Present 的 DMA 缓冲。没有登记、或上下文没有组时拒绝（诊断行照旧打）。 */
        St = RkgDispPBltPresent(C->Dev, &Reg, &Probe, Known, pPresent, &Done, &Why);
        Gpu = NT_SUCCESS(St) ? TRUE : FALSE;
      } else if (C->Null == FALSE) {
        St = STATUS_NOT_SUPPORTED;                 // 只有空上下文的提交会执行记录（RkgSubmitNull）；普通上下文不能假装成功
        Why = (C->Group != NULL) ? "blt/fill on a non-null context without a present blt registration"
                                 : "blt/fill on a non-null context";
      } else {
        /* 成功时 'DBLT' 记录已写进私有数据开头并当场登记：GDI 执行端只执行与登记逐字节相同的记录（RkgHwqExecGdiRecord）。 */
        St = RkgDispBltPresent(C->Dev, C->Device->hKmdProcess, C, pPresent, &Why);
      }
    } else {
      St = STATUS_INVALID_PARAMETER;
      Why = "no context / device";
    }
    if (NT_SUCCESS(St)) {
      if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
        if (Gpu) {
          GpuLog('I', "ddi: Present #%ld (blt/fill gpu copy) context %p flags 0x%x src %ld,%ld-%ld,%ld "
                 "dst %ld,%ld-%ld,%ld subrects %u kind %u layout %u ops %u bytes %u stream %llx template %u%s -> "
                 "STATUS_SUCCESS (copy runs on the app queue)", Nth, hContext, P->Flags.Value, P->SrcRect.left,
                 P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top,
                 P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, (ULONG)Kind,
                 Known ? Probe.Layout : RKG_DISP_BLT_LAYOUT_NONE, Done.Ops, Done.Bytes, Done.StreamVa,
                 Done.TemplateSize, Done.Rb ? " (red-blue swap)" : "");
        } else {
          GpuLog('I', "ddi: Present #%ld (blt/fill) context %p%s flags 0x%x src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u "
                 "kind %u layout %u src [%p seg %u va %llx] dst [%p seg %u va %llx pa %llx] -> STATUS_SUCCESS (copy in the null submission)",
                 Nth, hContext, C->Null ? " (null)" : "", P->Flags.Value, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right,
                 P->SrcRect.bottom, P->DstRect.left, P->DstRect.top, P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, (ULONG)Kind,
                 Known ? Probe.Layout : RKG_DISP_BLT_LAYOUT_NONE, Probe.SrcHandle, Known ? Probe.SrcSeg : 0,
                 Known ? Probe.SrcVa : 0, Probe.DstHandle, Known ? Probe.DstSeg : 0, Known ? Probe.DstVa : 0,
                 Known ? Probe.DstPa : 0);
        }
      }
      return St;
    }
    if (St != STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER) {
      InterlockedIncrement(&Disp->Present.PresentReject);    // DMA 空间不足是 DDI 约定的重试，不算拒绝
    }
    if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
      GpuLog('W', "ddi: Present #%ld (blt/fill) context %p%s flags 0x%x src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u "
             "kind %u layout %u src [%p seg %u va %llx] dst [%p seg %u va %llx pa %llx] -> 0x%08x (%s)",
             Nth, hContext, C->Null ? " (null)" : "", P->Flags.Value, P->SrcRect.left, P->SrcRect.top, P->SrcRect.right,
             P->SrcRect.bottom, P->DstRect.left, P->DstRect.top, P->DstRect.right, P->DstRect.bottom, P->SubRectCnt, (ULONG)Kind,
             Known ? Probe.Layout : RKG_DISP_BLT_LAYOUT_NONE, Probe.SrcHandle, Known ? Probe.SrcSeg : 0,
             Known ? Probe.SrcVa : 0, Probe.DstHandle, Known ? Probe.DstSeg : 0, Known ? Probe.DstVa : 0,
             Known ? Probe.DstPa : 0, (ULONG)St, Why);
    }
    if (C != NULL && C->Dev != NULL && C->Device != NULL && C->Null == FALSE) {
      RkgLogBltOnAppContext(C, P, Known, &Probe, St);   // 只加日志，返回码不变
    }
    return St;
  }

  if (Disp != NULL) {
    InterlockedIncrement(&Disp->Present.PresentReject);
  }
  /* 既不是 flip 也不是 blt / fill 的 Present（以及开关没开时的 blt / fill）只记诊断；
     这里不读 pAllocationList，只记入参的计数。 */
  if (RkgObs(RKG_OBS_PRESENT, &Nth)) {
    GpuLog('W', "ddi: Present #%ld context %p%s flags 0x%x dma %u src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld subrects %u allocs src %u dst %u "
           "color 0x%x kind %u -> STATUS_NOT_SUPPORTED (not blt/fill on the display path)",
           Nth, hContext, (C == NULL) ? " (unknown)" : C->Null ? " (null)" : "", P->Flags.Value, P->DmaSize, P->SrcRect.left,
           P->SrcRect.top, P->SrcRect.right, P->SrcRect.bottom, P->DstRect.left, P->DstRect.top, P->DstRect.right, P->DstRect.bottom,
           P->SubRectCnt, P->NumSrcAllocations, P->NumDstAllocations, P->Color, (ULONG)Kind);
  }
  return STATUS_NOT_SUPPORTED;
}

NTSTATUS APIENTRY
RkgDxgkControlInterruptStub (IN_CONST_HANDLE hAdapter, IN_CONST_DXGK_INTERRUPT_TYPE InterruptType, IN_BOOLEAN EnableInterrupt)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
  LONG        Nth;

  // 有显示上下文时 CRTC_VSYNC 走实做（只动 VOP2 的 FS_FIELD 使能位）；其余类型和 Disp == NULL
  // 走下面的桩（记日志、返回 NOT_IMPLEMENTED）。
  if (InterruptType == DXGK_INTERRUPT_CRTC_VSYNC && Dev != NULL && Dev->Disp != NULL) {
    return RkgDispControlInterrupt(hAdapter, InterruptType, EnableInterrupt);
  }
  if (RkgObs(RKG_OBS_CTLINT, &Nth)) {
    GpuLog('W', "ddi: ControlInterrupt #%ld type %d enable %u -> STATUS_NOT_IMPLEMENTED (render-only has no VSync)", Nth,
           (int)InterruptType, (ULONG)EnableInterrupt);
  }
  return STATUS_NOT_IMPLEMENTED;
}

#endif /* !RKG_MCDM */

#if !(defined(RKG_MCDM) && RKG_MCDM)
/* ================= 周期帧通知的开关（DriverEntry 读） =================
   与 Vrr 同一个做法：两个 DDI 的挂表在 DriverEntry 定，改开关要重载驱动。缺省不设或写 1：显示变体挂
   DxgkDdiCreatePeriodicFrameNotification 与 DxgkDdiDestroyPeriodicFrameNotification。写 0：两个槽位保持 NULL，
   中断镜像、LINE_FLAG 的写组、ISR 与 DPC 的读写与没有这个功能时逐字相同。其它数值按 0 处理并写一行 W。
   只计算变体不挂（mcdm-implementation-guidelines 的 Prohibited functions 列出这两个），这一段不编。 */
#define RKG_PFN_REG_NAME   L"PeriodicFrame"

static ULONG RkgPfnSwitchValue = 1;  /* Parameters\PeriodicFrame 归一到 0 或 1 之后的取值（缺省 1） */

_Use_decl_annotations_
VOID
RkgPfnReadSwitch (PCUNICODE_STRING RegistryPath)
{
    HANDLE   Key = NULL;
    ULONG    Value = 0;
    NTSTATUS St;
    uint32_t Invalid = 0u;

    UNREFERENCED_PARAMETER(RegistryPath);   /* GpuLogInit 已记下驱动对象；这里的开关只读参数键（GpuRegOpenParameters 按驱动对象打开），不用 RegistryPath */
    RkgPfnSwitchValue = 1;
    St = GpuRegOpenParameters(KEY_READ, &Key);
    if (!NT_SUCCESS(St) || Key == NULL) {
        return;
    }
    St = GpuRegQueryULong(Key, RKG_PFN_REG_NAME, &Value);
    ZwClose(Key);
    if (!NT_SUCCESS(St)) {
        if (St != STATUS_OBJECT_NAME_NOT_FOUND) {
            GpuLog('W', "ddi: Parameters\\PeriodicFrame read failed (0x%08x) -> treated as 1 (the periodic frame "
                   "notification DDIs stay hooked; reload the driver after changing it)", St);
        }
        return;
    }
    RkgPfnSwitchValue = (ULONG)RkgVrrCalcSwitch(1u, (uint32_t)Value, &Invalid);
    if (Invalid != 0u) {
        GpuLog('W', "ddi: switch %lu from Parameters\\PeriodicFrame is not 0 or 1 -> treated as 0 (the periodic frame "
               "notification DDIs are not hooked; reload the driver after changing it)", Value);
    } else if (RkgPfnSwitchValue == 0u) {
        GpuLog('I', "ddi: switch 0 from Parameters\\PeriodicFrame: the periodic frame notification DDIs are not "
               "hooked (reload the driver after changing it)");
    }
}

// Parameters\PeriodicFrame 的缓存值（0 或 1）。
ULONG
RkgDispPfnSwitchValue (VOID)
{
    return RkgPfnSwitchValue;
}

// 挂不挂两个周期帧通知的 DDI：只计算变体恒 FALSE。
BOOLEAN
RkgPfnSwitchOn (VOID)
{
    return (RkgPfnSwitchValue == 1u) ? TRUE : FALSE;
}
#else  /* 只计算变体：没有显示目标，两个周期帧通知的 DDI 不挂，开关恒 0（不读注册表，不记日志） */
VOID
RkgPfnReadSwitch (PCUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);
}

ULONG
RkgDispPfnSwitchValue (VOID)
{
    return 0u;
}

BOOLEAN
RkgPfnSwitchOn (VOID)
{
    return FALSE;
}
#endif /* !RKG_MCDM */
