// dispout_post.c：开机画面、停机交回与蓝屏画面。
// 文档：DSP-BOOT-TAKE、DSP-BOOT-HAND、DSP-BOOT-BUGC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "dispout.h"
#include "vopmmu.h"                                 // 蓝屏缓冲的固定 IOVA 与就绪标志（纯头）

// ---- 接管开机画面（Acquire 回执与回退） ----------------------------------------------------------------------------
// 回执只在 StartDevice 的 PASSIVE 上下文取一次。取不到、宽度为 0 或回执与读回不一致都不能让 StartDevice 失败：
// 显示子功能失败只降级（同第一个口的接管）。回执只决定源 0 的初始模式；扫描地址仍以接管读回的 ESMART2 为准，
// 停机交回的目标（FwScanPa）不变。

// 调系统回调，把回执原样存进 Disp->Post.AcquireInfo。在 RkgDispStart 读第一个口之前调，保证"先问系统"。
_Use_decl_annotations_
VOID
RkgDispPostAcquire (PGPU_DEVICE Dev)
{
  PRKG_DISP Disp;
  NTSTATUS  St;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  RtlZeroMemory(&Disp->Post.AcquireInfo, sizeof(Disp->Post.AcquireInfo));
  if (Dev->Iface.DxgkCbAcquirePostDisplayOwnership == NULL || Dev->DxgkDeviceHandle == NULL) {
    // 启动失败的撤销路径上回调可能还没填；按"没拿到"处理，回退路径会记下用了哪一份。
    Disp->Post.AcquireStatus = STATUS_NOT_SUPPORTED;
    GpuLog('W', RKG_DISP_LOG_POST " acquire: DxgkCbAcquirePostDisplayOwnership is not available (status 0x%08x)",
           (ULONG)Disp->Post.AcquireStatus);
    return;
  }
  St = Dev->Iface.DxgkCbAcquirePostDisplayOwnership(Dev->DxgkDeviceHandle, &Disp->Post.AcquireInfo);
  Disp->Post.AcquireStatus = St;
  GpuLog('I', RKG_DISP_LOG_POST " acquire: status 0x%08x w %lu h %lu pitch %lu fmt %lu pa 0x%016llx target %lu acpi %lu",
         (ULONG)St, (ULONG)Disp->Post.AcquireInfo.Width, (ULONG)Disp->Post.AcquireInfo.Height,
         (ULONG)Disp->Post.AcquireInfo.Pitch, (ULONG)Disp->Post.AcquireInfo.ColorFormat,
         (ULONGLONG)Disp->Post.AcquireInfo.PhysicAddress.QuadPart, (ULONG)Disp->Post.AcquireInfo.TargetId,
         (ULONG)Disp->Post.AcquireInfo.AcpiId);
}

// 选源 0 的初始模式。回执成功且宽度非 0 时用回执；否则用接管读回：扫描地址取 FwScanPa，宽高取 VP2 时序
// （RkgDispCalcSignalFromTiming 读回不合理时自己回 CEA-861 1920x1080），行距 = 宽 × 4，格式 A8R8G8B8。
// 这里的行距描述的是固件帧缓冲本身（系统还没有分配任何主表面），不是系统给主表面分配的行距：EDK2 的 GOP 把每行像素数
// 设成水平分辨率 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/
// LcdGraphicsOutputDxe.c:743]，所以固件帧缓冲的行距就是宽 × 4，不按 256 字节取整。
// 由 RkgDispStart 在 FwScanPa 与 Timing 都填好、且接管判为可用之后调。PASSIVE，不拿锁。
_Use_decl_annotations_
VOID
RkgDispPostTakeoverMode (PGPU_DEVICE Dev)
{
  PRKG_DISP  Disp;
  uint32_t   HTotal = 0;
  uint32_t   VTotal = 0;
  uint32_t   HActive = 0;
  uint32_t   VActive = 0;
  uint32_t   VSyncHz = 0;
  uint32_t   HSyncHz = 0;
  uint32_t   PixelRateHz = 0;
  uint32_t   Interlaced = 0;
  uint32_t   FromTiming;
  ULONG      RawWidth;
  const char *Where;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  RawWidth = (ULONG)Disp->Post.AcquireInfo.Width;

  if (NT_SUCCESS(Disp->Post.AcquireStatus) && RawWidth != 0) {
    // 回执的物理地址与读回不一致时只说清楚用了哪一份：模式用回执，扫描地址仍是读回的 FwScanPa。
    if ((ULONG64)Disp->Post.AcquireInfo.PhysicAddress.QuadPart != Disp->Post.FwScanPa) {
      GpuLog('W', RKG_DISP_LOG_POST " acquire: receipt pa 0x%016llx differs from the esmart2 readback 0x%016llx; "
             "the mode uses the receipt, the scan address stays the readback", (ULONGLONG)Disp->Post.AcquireInfo.PhysicAddress.QuadPart,
             (ULONGLONG)Disp->Post.FwScanPa);
    }
    Disp->Src[0].Mode.Width = RawWidth;
    Disp->Src[0].Mode.Height = (ULONG)Disp->Post.AcquireInfo.Height;
    Disp->Src[0].Mode.Pitch = (ULONG)Disp->Post.AcquireInfo.Pitch;
    Disp->Src[0].Mode.Format = (ULONG)Disp->Post.AcquireInfo.ColorFormat;
    Disp->Src[0].Mode.Rotation = (ULONG)D3DDDI_ROTATION_IDENTITY;
    GpuLog('I', RKG_DISP_LOG_POST " takeover mode: the acquire receipt is the source 0 initial mode (%lux%lu pitch %lu fmt %lu)",
           Disp->Src[0].Mode.Width, Disp->Src[0].Mode.Height, Disp->Src[0].Mode.Pitch, Disp->Src[0].Mode.Format);
    return;
  }

  // 回退：不写死 1920x1080，先按载入时读回的 VP2 时序算有效区；读回不可用时同一函数给出 CEA-861 的值。
  FromTiming = RkgDispCalcSignalFromTiming(Disp->Post.Timing.HTotalHsEnd, Disp->Post.Timing.HactStEnd, Disp->Post.Timing.VTotalVsEnd,
                                           Disp->Post.Timing.VactStEnd, Disp->Post.Timing.DspCtrl, 0, &HTotal, &VTotal, &HActive,
                                           &VActive, &VSyncHz, &HSyncHz, &PixelRateHz, &Interlaced);
  Where = (FromTiming != 0 && Disp->Post.Timing.Valid != 0) ? "VP2 readback timing" : "CEA-861 1920x1080";
  if (HActive == 0 || VActive == 0) {
    // 理论上不会到这里（两个函数都保证非 0）；作为最后的处理再挡一次，免得把 0 尺寸记成源 0 的模式。
    HActive = 1920;
    VActive = 1080;
    Where = "CEA-861 1920x1080";
  }

  RtlZeroMemory(&Disp->Post.AcquireInfo, sizeof(Disp->Post.AcquireInfo));
  Disp->Post.AcquireInfo.Width = HActive;
  Disp->Post.AcquireInfo.Height = VActive;
  Disp->Post.AcquireInfo.Pitch = HActive * 4u;
  Disp->Post.AcquireInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
  Disp->Post.AcquireInfo.PhysicAddress.QuadPart = (LONGLONG)Disp->Post.FwScanPa;
  Disp->Post.AcquireInfo.TargetId = 0;
  Disp->Post.AcquireInfo.AcpiId = 0;

  Disp->Src[0].Mode.Width = HActive;
  Disp->Src[0].Mode.Height = VActive;
  Disp->Src[0].Mode.Pitch = HActive * 4u;
  Disp->Src[0].Mode.Format = RKG_DISP_FMT_A8R8G8B8;
  Disp->Src[0].Mode.Rotation = (ULONG)D3DDDI_ROTATION_IDENTITY;

  GpuLog('W', RKG_DISP_LOG_POST " acquire fallback: status 0x%08x width %lu -> fb 0x%016llx %lux%lu pitch %lu A8R8G8B8 "
         "(%s), source 0 initial mode", (ULONG)Disp->Post.AcquireStatus, RawWidth, (ULONGLONG)Disp->Post.FwScanPa, HActive, VActive,
         HActive * 4u, Where);
}

// ---- 交回前的清理 ---------------------------------------------------------------------------------------------------
// 系统规定交回之前要清帧缓冲、关硬件光标与叠加层、Gamma 回缺省、把保留口的可见性置为打开
// [网页: learn/dxgkddi_stop_device_and_release_post_display_ownership]。这里落实三件事：
//   * 固件帧缓冲清成黑：它的几何就是回报给系统的宽、高、行距。这块内存不归本驱动的任何常驻映射管，按需要映射一次：
//     PAGE_READWRITE | PAGE_WRITECOMBINE（与映射 GOP 缓冲的属性相同），CPU 写完解映射。
//   * 硬件光标：挂在第一个口的 ESMART3。RkgDispStop 的光标一步已解绑并写回快照；这里读回确认，WIN_EN 仍是 1 时再关一次。
//   * 可见性：保留口当前桌面窗口（DeskWin[口]）的 WIN_EN 置 1，按该口的 CFG_DONE 提交并读回。
// Gamma 没有可复位的状态：RkgDispStop 的第 2b 步已经调 RkgDispColorStop 把两个口的表都关掉（dispout_core.c），
// 这里没有第二件要复位的东西。限制：颜色模块没有按缺省斜坡装表的入口，保留口的表无法按缺省重装。

// 读一个 VOP2 寄存器的硬件值（经访问层；偏移越界时返回 0）。
static ULONG
RkgDispPostVop2Read (PRKG_DISP Disp, ULONG Off)
{
  return (ULONG)RkgDispVop2ReadReg(Disp, Off);
}

// 一个窗口使能位的置位结果，供调用方写日志。
typedef struct _RKG_DISP_POST_WIN_EN {
  ULONG   Ctrl;        // 写之前的硬件读回
  ULONG   Wrote;       // 写下的值（软件缓存为底，只改 WIN_EN）；没写时为 0
  ULONG   Rb;          // 提交后的读回
  ULONG   Polls;
  ULONG   Ms;
  BOOLEAN Written;     // FALSE = 本来就是要的状态，一笔没写
  BOOLEAN Ok;          // 读回的 WIN_EN 等于要的状态（写过时还要求提交已确认）
  BOOLEAN Committed;   // 本口 CFG_DONE 已自清
} RKG_DISP_POST_WIN_EN;

// 把 Port 口一个窗口的 WIN_EN（偏移 Off 处的 bit0）置成 On：硬件读回已是要的状态时不写；否则经 RkgDispVop2Settle
// 写这一位并提交本口（读改写以软件缓存为底，与翻页串行），等 CFG_DONE 自清，再读回核对。PASSIVE。
static VOID
RkgDispPostWinEnable (PRKG_DISP Disp, ULONG Port, ULONG Off, BOOLEAN On, RKG_DISP_POST_WIN_EN *R)
{
  RKG_DISP_WIN_WRITE   W;
  RKG_DISP_VOP2_SETTLE S;
  ULONG                Want = On ? (ULONG)RKG_DISP_LAYER_WIN_EN : 0u;

  RtlZeroMemory(R, sizeof(*R));
  R->Ctrl = RkgDispPostVop2Read(Disp, Off);
  if ((R->Ctrl & RKG_DISP_LAYER_WIN_EN) == Want) {
    R->Rb = R->Ctrl;
    R->Ok = TRUE;
    return;
  }
  W.Off = Off;
  W.Mask = RKG_DISP_LAYER_WIN_EN;
  W.Val = Want;
  R->Written = TRUE;
  R->Wrote = (RkgDispVop2ReadCached(Disp, Off) & ~(ULONG)RKG_DISP_LAYER_WIN_EN) | Want;
  (VOID)RkgDispVop2Settle(Disp, Port, &W, 1u, 0u, 0u, NULL, NULL, &S);
  R->Committed = S.Ok;
  R->Polls = S.Polls;
  R->Ms = S.ElapsedMs;
  R->Rb = RkgDispPostVop2Read(Disp, Off);
  R->Ok = (R->Committed && (R->Rb & RKG_DISP_LAYER_WIN_EN) == Want) ? TRUE : FALSE;
}

// 把固件帧缓冲清成黑：按行距与高度映射一次，逐行写宽 × 4 字节 0，写完解映射。返回 FALSE 时调用方返回失败，
// 让系统按失败处理（屏幕黑一帧好过系统往一块本驱动没清干净的缓冲上接着画）。
// PASSIVE；不拿锁，也不访问任何寄存器。第 0 行起按 Clear->Pitch 步进；行距大于宽 × 4 时，多出来的部分一并映射，
// 每行只写宽 × 4。
_Use_decl_annotations_
BOOLEAN
RkgDispPostClearFw (PRKG_DISP Disp, const RKG_DISP_POST_CLEAN *Clear)
{
  PHYSICAL_ADDRESS Phys;
  PVOID            Va;
  PUCHAR           Base;
  ULONG            Row;
  ULONG            Left;
  uint64_t         HitBase = 0ull;
  uint64_t         HitLen = 0ull;
  uint32_t         Ram;

  if (Disp == NULL || Clear == NULL || Disp->Post.FwScanPa == 0 || Clear->Bytes == 0u) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: nothing to clear (framebuffer 0x%016llx, %llu bytes)",
           (ULONGLONG)((Disp != NULL) ? Disp->Post.FwScanPa : 0u), (Clear != NULL) ? Clear->Bytes : 0ull);
    return FALSE;
  }
  // 映射之前先核 FwScanPa 与 Clear->Bytes 是否落在 Windows 管的物理内存里：重叠或查不到物理内存表时一笔都不写，
  // 绝不调用 MmMapIoSpaceEx（BUGCHECK 0x1A 0x1233/0x40001 就是清黑踩到了未锁定的系统页）。
  Ram = RkgDispPaRamCheck(Disp->Post.FwScanPa, Clear->Bytes, &HitBase, &HitLen);
  if (Ram != RKG_DISP_RAM_NO_OVERLAP) {
    if (Ram == RKG_DISP_RAM_OVERLAPS) {
      GpuLog('E', RKG_DISP_LOG_POST " stop+release: refusing to map or clear firmware framebuffer 0x%016llx (%llu bytes): "
             "the range [0x%016llx, +0x%llx) overlaps Windows physical memory segment [0x%016llx, +0x%llx); nothing written",
             (ULONGLONG)Disp->Post.FwScanPa, Clear->Bytes, (ULONGLONG)Disp->Post.FwScanPa, (ULONGLONG)Clear->Bytes,
             (ULONGLONG)HitBase, (ULONGLONG)HitLen);
    } else {
      GpuLog('E', RKG_DISP_LOG_POST " stop+release: refusing to map or clear firmware framebuffer 0x%016llx (%llu bytes): "
             "the Windows physical memory ranges could not be checked (treated as RAM); nothing written",
             (ULONGLONG)Disp->Post.FwScanPa, Clear->Bytes);
    }
    return FALSE;
  }
  // 长度按行距 × 高度；MmMapIoSpaceEx 自己按页取整，块内没有别的使用者（这块是固件帧缓冲）。
  Phys.QuadPart = (LONGLONG)Disp->Post.FwScanPa;
  Va = MmMapIoSpaceEx(Phys, (SIZE_T)Clear->Bytes, PAGE_READWRITE | PAGE_WRITECOMBINE);
  if (Va == NULL) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: mapping the firmware framebuffer 0x%016llx (%llu bytes, "
           "PAGE_READWRITE | PAGE_WRITECOMBINE) failed; the buffer stays as it is", (ULONGLONG)Disp->Post.FwScanPa,
           Clear->Bytes);
    return FALSE;
  }
  Base = (PUCHAR)Va;
  for (Row = 0; Row < Clear->Rows; Row++) {
    volatile ULONG *Dst = (volatile ULONG *)(Base + (ULONG64)Row * Clear->Pitch);

    Left = Clear->RowBytes / 4u;
    while (Left-- != 0u) {
      *Dst = 0u;                              // 写合并映射：整行连续写，别用 WRITE_REGISTER_* 逐字加屏障
      Dst++;
    }
  }
  KeMemoryBarrier();                          // 写合并缓冲里的写先对 VOP2 的读可见，再解映射
  MmUnmapIoSpace(Va, (SIZE_T)Clear->Bytes);
  GpuLog('I', RKG_DISP_LOG_POST " stop+release: firmware framebuffer 0x%016llx cleared to black (%lux%lu pitch %lu, "
         "%llu bytes through a write-combined mapping, unmapped)", (ULONGLONG)Disp->Post.FwScanPa, Clear->RowBytes / 4u,
         Clear->Rows, Clear->Pitch, Clear->Bytes);
  return TRUE;
}

// 确认两个口的硬件光标图层（第一个口 ESMART3、第二个口 ESMART1）都关着。HwCursor = 0 时本驱动从没绑过这两个窗口，
// 一笔不写。逐个读 REGION0_CTRL：WIN_EN 已是 0 时什么都不写；是 1（快照里就是 1，或解绑没生效）时清掉，按本口提交并
// 读回核对。两个窗口都关着才返回 TRUE。
static BOOLEAN
RkgDispPostCursorOff (PRKG_DISP Disp)
{
  RKG_DISP_LAYER_WIN   Win;
  RKG_DISP_POST_WIN_EN R;
  ULONG                Port;
  uint32_t             Window;
  BOOLEAN              AllOff = TRUE;

  if (Disp == NULL || Disp->Vop2 == NULL || Disp->HwCursor == 0) {
    return TRUE;                              // 没有硬件光标：没有要关的东西
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    PCSTR Name = (Port == RKG_DISP_PORT0) ? "esmart3" : "esmart1";

    Window = RkgDispCalcCursorWindowOf(Port);
    if (RkgDispCalcLayerWindow(Window, &Win) == 0) {
      GpuLog('E', RKG_DISP_LOG_POST " stop+release: the cursor window (%s) has no offset in the window table; the "
             "hardware cursor cannot be confirmed off", Name);
      AllOff = FALSE;
      continue;
    }
    RkgDispPostWinEnable(Disp, Port, Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF, FALSE, &R);
    if (!R.Written) {
      GpuLog('I', RKG_DISP_LOG_POST " stop+release: the hardware cursor layer (%s) is off (region0_ctrl 0x%08lx), "
             "nothing written", Name, R.Ctrl);
    } else if (!R.Ok) {
      GpuLog('E', RKG_DISP_LOG_POST " stop+release: the hardware cursor layer (%s) is still on: region0_ctrl "
             "0x%08lx -> wrote 0x%08lx, commit %s (polls %lu %lu ms), readback 0x%08lx (win_en %lu)", Name, R.Ctrl,
             R.Wrote, R.Committed ? "confirmed" : "TIMEOUT", R.Polls, R.Ms, R.Rb, R.Rb & RKG_DISP_LAYER_WIN_EN);
      AllOff = FALSE;
    } else {
      GpuLog('I', RKG_DISP_LOG_POST " stop+release: the hardware cursor layer (%s) was still on, now closed: "
             "region0_ctrl 0x%08lx -> 0x%08lx, commit confirmed (polls %lu %lu ms), readback win_en 0", Name, R.Ctrl,
             R.Wrote, R.Polls, R.Ms);
    }
  }
  return AllOff;
}

// 把保留口的可见性置为打开：写它当前桌面窗口的 WIN_EN（Esmart 在 REGION0_CTRL、Cluster 在 WIN_CTRL0，偏移由纯函数
// RkgDispCalcPostClean 按 DeskWin[口] 给出），按该口的 CFG_DONE 提交并读回。已经开着时不写，只记一行。
// Port 是真正保留的口（与 Keep.Target 一致）。
static BOOLEAN
RkgDispPostVisible (PRKG_DISP Disp, ULONG Port, const RKG_DISP_POST_CLEAN *Clear)
{
  RKG_DISP_POST_WIN_EN R;

  if (Disp == NULL || Clear == NULL || Port >= RKG_DISP_PORT_COUNT || Clear->EnOff == 0u) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: no layer window for the kept port %lu (window %lu); the visibility "
           "cannot be set", Port, (Clear != NULL) ? Clear->Window : 0uL);
    return FALSE;
  }
  RkgDispPostWinEnable(Disp, Port, Clear->EnOff, TRUE, &R);
  if (!R.Written) {
    GpuLog('I', RKG_DISP_LOG_POST " stop+release: port %lu window %lu is already visible (enable @0x%04lx 0x%08lx), "
           "nothing written", Port, Clear->Window, (ULONG)Clear->EnOff, R.Ctrl);
    return TRUE;
  }
  if (!R.Ok) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: port %lu window %lu visibility not confirmed: enable @0x%04lx "
           "0x%08lx -> wrote 0x%08lx, commit %s (polls %lu %lu ms), readback 0x%08lx (win_en %lu)", Port, Clear->Window,
           (ULONG)Clear->EnOff, R.Ctrl, R.Wrote, R.Committed ? "confirmed" : "TIMEOUT", R.Polls, R.Ms, R.Rb,
           R.Rb & RKG_DISP_LAYER_WIN_EN);
    return FALSE;
  }
  GpuLog('I', RKG_DISP_LOG_POST " stop+release: port %lu window %lu visible: enable @0x%04lx 0x%08lx -> 0x%08lx, "
         "commit confirmed (polls %lu %lu ms), readback win_en 1", Port, Clear->Window, (ULONG)Clear->EnOff, R.Ctrl,
         R.Wrote, R.Polls, R.Ms);
  return TRUE;
}

// 收集两个 HDMI 口的当前连接态、活动态与生效几何，喂给纯函数 RkgDispCalcPostKeep 选保留口。
// 只读软件状态，不访问寄存器：第一个口的连接态与全驱动其余模块同口径，取 RkgDispPort0Connected
// （Port0Hotplug = 0 时缺省恒连接，除非 Port0PwrDisc；Port0Hotplug != 0 时取去抖后的 Tgt[0].Connected），
// 再与 FwScanPa 可用性相与；第二个口仍按 PortMask 与 HPD 去抖后的 Tgt[1].Connected。
static VOID
RkgDispPostCollectPorts (PRKG_DISP Disp, RKG_DISP_POST_PORT Port[RKG_DISP_TGT_COUNT])
{
  Port[RKG_DISP_PORT0].Connected = (RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa) != 0 &&
                                    RkgDispPort0Connected(Disp) != FALSE) ? 1u : 0u;
  Port[RKG_DISP_PORT1].Connected = ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0 &&
                                    Disp->Tgt[RKG_DISP_PORT1].Connected != 0) ? 1u : 0u;
  Port[RKG_DISP_PORT0].Active = (Disp->Tgt[RKG_DISP_PORT0].Feed < RKG_DISP_SRC_COUNT) ? 1u : 0u;
  Port[RKG_DISP_PORT1].Active = (Disp->Tgt[RKG_DISP_PORT1].Feed < RKG_DISP_SRC_COUNT) ? 1u : 0u;
  Port[RKG_DISP_PORT0].Width = (Disp->Port0.Port0AppliedValid != 0) ? (uint32_t)Disp->Port0.Port0Applied.HDisplay
                                                              : (uint32_t)Disp->Post.AcquireInfo.Width;
  Port[RKG_DISP_PORT0].Height = (Disp->Port0.Port0AppliedValid != 0) ? (uint32_t)Disp->Port0.Port0Applied.VDisplay
                                                               : (uint32_t)Disp->Post.AcquireInfo.Height;
  Port[RKG_DISP_PORT1].Width = (Disp->Port1.Port1AppliedValid != 0) ? (uint32_t)Disp->Port1.Port1Applied.HDisplay : 0u;
  Port[RKG_DISP_PORT1].Height = (Disp->Port1.Port1AppliedValid != 0) ? (uint32_t)Disp->Port1.Port1Applied.VDisplay : 0u;
}

// ---- 停机交回（DxgkDdiStopDeviceAndReleasePostDisplayOwnership） -----------------------------------------------------
// 系统只在 POST 设备的 PnP stop 时调这个 DDI。开关 DisableAutoAcpiPostDeivce = 1 时 GPU0 不是 POST 设备，
// 系统不会调用它，但实现按文档写完整：
//   1. 按保留口的选择规则选出保留哪个口（纯函数 RkgDispCalcPostKeep）。目标 2（DP）不能保留：
//      系统要求保留它时按"不能保留"处理、改选第一个口。
//   2. 先按停止设备的顺序关掉目标 2（VP0 待机、清 DSP_IF_EN 的 DP0 使能位、关视频流与链路、控制器下电）。
//   2a. 写回 FwScanPa（经 RkgDispStop 的唯一写点，不在这里另写第一个口）；保留第二个口时再把它的视频端口指过来。
//   2b. 保留第二个口时按显示器电源的关输出步骤关掉第一个口，只留第二个口出画面。
//   2c. 确认硬件光标图层（ESMART3）关着。它挂在第一个口上，所以要在关任何口之前做。
//   3. 交回前的清理——固件帧缓冲清成黑（按回报的行距与高度，经写合并映射，CPU 写完解映射）、保留口的可见性
//      置为打开；Gamma 没有可复位的状态，见本节开头那一段。
//   4. 把固件帧缓冲的信息回给系统，绝不回本驱动的主表面：返回后系统直接拿这个地址画，主表面随后会被释放。
//   5. 停设备不在本函数：本函数成功返回（交回已就绪）之后，由 L4 外壳（device.c）调 RkgDxgkStopDevice；文档规定成功
//      返回后系统不再调 DxgkDdiStopDevice。
// 任何一步不能确认都不回假信息：返回失败，让系统按 Win7 的做法调 StopDevice。
// PASSIVE；只在第 2b 步借一次 Disp->Lock（RkgDispPortPowerOff 的约定，同 dispout_child.c），其余步骤
// 不拿锁（与 RkgDispStop 同口径，此时也没有并发的显示 DDI），只读 Tgt[] 与两个口的状态字段，成功返回之前改
// FirstPortModeset 与第二个口的三个状态位。第 3 步清帧缓冲要映射 8 MiB 左右的固件帧缓冲，也在 PASSIVE 做。
_Use_decl_annotations_
NTSTATUS
RkgDispPostStopAndRelease (PGPU_DEVICE Dev, D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
                           PDXGK_DISPLAY_INFORMATION DisplayInfo)
{
  PRKG_DISP           Disp;
  RKG_DISP_POST_PORT  Port[RKG_DISP_TGT_COUNT];
  RKG_DISP_POST_KEEP  Keep;
  RKG_DISP_POST_CLEAN Clean;
  ULONG               Width;
  ULONG               Height;
  ULONG               Pitch;
  ULONG               Format;
  ULONG64             Cur;
  ULONG64             Cur1;
  NTSTATUS            St;
  uint32_t            Action;
  uint32_t            CleanRet;
  BOOLEAN             RollbackOk = FALSE;
  BOOLEAN             Port0Off;
  BOOLEAN             Port1Lit;
  BOOLEAN             KeptPort1 = FALSE;
  ULONG               Port1State;
  PCSTR               Why = NULL;
  PCSTR               Port0What;
  PCSTR               Port1What;

  if (DisplayInfo == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(DisplayInfo, sizeof(*DisplayInfo));
  RtlZeroMemory(Port, sizeof(Port));
  RtlZeroMemory(&Keep, sizeof(Keep));
  RtlZeroMemory(&Clean, sizeof(Clean));

  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_POST " stop+release: no display context for target %lu, nothing to hand back",
           (ULONG)TargetId);
    return STATUS_UNSUCCESSFUL;
  }

  // 硬件翻转队列：交回之前系统不再要这些翻页，全部源的队列丢弃、不写日志，日志环指针一并清空（系统重建自己的
  // 翻页状态）。此后本驱动不再有排队的项，保持位与工作项交给停止设备的路径收尾。
  RkgDispHwfqFlush(Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_HANDBACK);
  // 可变刷新率的帧长引擎：交回之后时序归固件，模式清成 NOMINAL、时序置为过期（交回会重写整组时序，不在这里写寄存器）。
  RkgDispVrrReset(Disp, RKG_DISP_VRR_TARGETS, FALSE, RKG_DISP_VRR_RESET_HANDBACK);

  // 先选保留哪个口。系统的目标号可能是第二个口（开发板实测是目标 1、两个口都接着、复制拓扑）。
  // 若只认目标 0，会返回 STATUS_NOT_SUPPORTED，系统改调 StopDevice，升级期间黑屏；因此按系统给出的目标号选择保留口。
  // 当前模式取这个口真正在用的那份：第一个口换过模式时取 Port0Applied，没换过时取接管时定下的固件模式；
  // 第二个口取 Port1Applied（VP1 的时序按它写）。读软件状态，不访问寄存器。
  RkgDispPostCollectPorts(Disp, Port);
  // 第二个口真的点亮过没有：销毁那一步按这三个位判要不要关它（dispout_core.c 的状态清理），日志里的去向按同一判据写，
  // 免得把一个从没点亮过的口写成"被停设备关掉"。必须在下面清这三个位之前取。
  Port1Lit = (Disp->Port1.Port1AppliedValid != 0 || Disp->Port1.Port1LayerBound != 0) ? TRUE : FALSE;
  // 固件帧缓冲的宽高取接管时选定的初始模式：它就是 FwScanPa 上那块画面的几何。目标 2（DP）一律不保留，
  // DpLit 只说明它此刻点亮没有（只进规则名）；保留的口因此总是两个 HDMI 口之一。
  Action = RkgDispCalcPostKeep((uint32_t)TargetId, &Port[RKG_DISP_PORT0], &Port[RKG_DISP_PORT1],
                               (Disp->DpTgt.DpAppliedValid != 0) ? 1u : 0u,
                               (uint32_t)Disp->Post.AcquireInfo.Width, (uint32_t)Disp->Post.AcquireInfo.Height, &Keep);
  if (Action == RKG_DISP_POST_KEEP_NOT_SUPPORTED) {
    GpuLog('W', RKG_DISP_LOG_POST " stop+release: target %lu -> keep port none (%s); port 0 connected %lu active %lu "
           "mode %lux%lu, port 1 connected %lu active %lu mode %lux%lu; nothing was touched, returning "
           "NOT_SUPPORTED so the system calls StopDevice", (ULONG)TargetId, Keep.Rule,
           Port[RKG_DISP_PORT0].Connected, Port[RKG_DISP_PORT0].Active, Port[RKG_DISP_PORT0].Width,
           Port[RKG_DISP_PORT0].Height, Port[RKG_DISP_PORT1].Connected, Port[RKG_DISP_PORT1].Active,
           Port[RKG_DISP_PORT1].Width, Port[RKG_DISP_PORT1].Height);
    return STATUS_NOT_SUPPORTED;
  }
  if (Action != RKG_DISP_POST_KEEP_PORT0 && Action != RKG_DISP_POST_KEEP_PORT1) {
    GpuLog('W', RKG_DISP_LOG_POST " stop+release: target %lu -> keep port none (%s); returning failure so the system "
           "calls StopDevice", (ULONG)TargetId, Keep.Rule);
    return STATUS_UNSUCCESSFUL;
  }

  // 没接管过就没有固件帧缓冲可回（0、≥ 4 GiB、非页对齐都不算可用）。不回假信息。
  if (RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa) == 0) {
    GpuLog('W', RKG_DISP_LOG_POST " stop+release: no usable firmware scan address (0x%016llx); the display was not "
           "taken over, returning failure so the system calls StopDevice", (ULONGLONG)Disp->Post.FwScanPa);
    return STATUS_UNSUCCESSFUL;
  }

  // 目标 2（DP）不是要保留的目标：按停止设备的顺序关掉它——VP0 待机、清 DSP_IF_EN 的 DP0 使能位，再关视频流与链路、
  // 控制器下电（RkgDispDpOutputStop，与 RkgDispStop 的第一步同一个入口；不发 AUX、不写 DPCD D3）。放在写回第一个口之前：
  // VP0 先停止扫描，这次交回与随后的停设备都不必再处理它。目标 2 没点亮时这一步一笔不写，也不写日志。
  (VOID)RkgDispDpOutputStop(Disp, "stop+release");

  // 写回并等 2 帧。RkgDispStop 不返回状态，用读回核对它确实生效：没确认时不能把固件地址交给系统。
  // 第一个口一律写回：保留第二个口时它也要交回固件帧缓冲（系统拿这块缓冲画，主表面随后被释放）。
  // 这之后的读回按 ESMART2（RkgDispReadBase 取桌面记录，而记录已被 RkgDispStop 的
  // 换回与写回搬回 ESMART2）；之前换到 CLUSTER2 的桌面在这里一定已经回到 ESMART2。
  RkgDispStop(Dev);
  // PD_ESMART 关着（停设备开域超时之后 PwrPdOff 仍为 1）时 ESMART2 不能扫固件帧缓冲：上面那一步跳过了写回与交还，
  // 这里也不再读它（RkgDispReadBase）或它旁边的光标窗口（ESMART3、ESMART1）。返回失败，系统随后调停设备，那一步再走一遍
  // 并同样跳过。
  if (RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_ESMART2, "stop+release")) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: PD_ESMART is off, ESMART2 cannot scan the firmware framebuffer; "
           "returning failure (the system calls StopDevice)");
    return STATUS_UNSUCCESSFUL;
  }
  Cur = RkgDispReadBase(Disp, RKG_DISP_PORT0);
  if (Cur != Disp->Post.FwScanPa) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: port 0 is still at 0x%016llx, the firmware address 0x%016llx was not "
           "confirmed; returning failure (the system calls StopDevice)", (ULONGLONG)Cur, (ULONGLONG)Disp->Post.FwScanPa);
    return STATUS_UNSUCCESSFUL;
  }

  // 硬件光标挂在第一个口的 ESMART3 与第二个口的 ESMART1 上。RkgDispStop 已解绑第一个口的并写回了快照、撤回了
  // 第二个口的，这里读回确认：保留第二个口时第一个口马上要关掉，关掉之后它的窗口就再没有提交点，所以放在关任何口
  // 之前做。
  if (!RkgDispPostCursorOff(Disp)) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: the hardware cursor layer could not be confirmed off; returning "
           "failure (the system calls StopDevice)");
    return STATUS_UNSUCCESSFUL;
  }

  // 保留第二个口时把它的视频端口（ESMART0 的 MST）指向固件帧缓冲，并读回核对。VP1 的时序不动：
  // 选择时已核对它的模式宽高等于固件帧缓冲。
  if (Keep.Port1ToFw != 0) {
    // 第二个口的桌面布局是 AFBC 时，CLUSTER1 的窗口还是 AFBC 的（格式、行距、使能位都是 AFBC 的），
    // 只写 MST 会扫错。先按线性桌面表（固件帧缓冲的宽、高、行距）把 CLUSTER1 整张写成线性并读回确认，
    // 再走下面现有的"只写地址"。宽高与行距取马上要报给系统的那一组（AcquireInfo）。
    Port1State = (ULONG)InterlockedCompareExchange(&Disp->Desk.DeskState[RKG_DISP_PORT1], 0, 0);
    if (RKG_DISP_DESK_LAYFMT_LAYOUT(Port1State) == RKG_DISP_LAYOUT_AFBC) {
      RKG_DISP_DESK_BUF Buf;

      RtlZeroMemory(&Buf, sizeof(Buf));
      Buf.Layout = RKG_DISP_LAYOUT_LINEAR;
      Buf.Format = RKG_DISP_FMT_A8R8G8B8;
      Buf.Width = (ULONG)Disp->Post.AcquireInfo.Width;
      Buf.Height = (ULONG)Disp->Post.AcquireInfo.Height;
      Buf.BufW = Buf.Width;
      Buf.BufH = Buf.Height;
      Buf.Pitch = (ULONG)Disp->Post.AcquireInfo.Pitch;
      St = RkgDispSwitchDesk(Disp, RKG_DISP_PORT1, Disp->Post.FwScanPa, &Buf, RKG_DISP_DESK_SW_LINEAR, FALSE, &RollbackOk);
      if (!NT_SUCCESS(St)) {
        GpuLog('E', RKG_DISP_LOG_POST " stop+release: port 1 is afbc and the linear desktop table for the firmware "
               "framebuffer (%lux%lu pitch %lu) was not confirmed (status 0x%08x, desktop window %s); returning failure "
               "(the system calls StopDevice)", Buf.Width, Buf.Height, Buf.Pitch, (ULONG)St,
               RollbackOk ? "closed" : "NOT closed");
        return STATUS_UNSUCCESSFUL;
      }
      InterlockedExchange(&Disp->Desk.DeskState[RKG_DISP_PORT1],
                          RKG_DISP_DESK_LAYFMT(RKG_DISP_LAYOUT_LINEAR, RKG_DISP_DESK_FMT_ARGB8888));
    }
    St = RkgDispSwitchScanBase(Disp, RKG_DISP_PORT1, Disp->Post.FwScanPa, &RollbackOk);
    Cur1 = RkgDispReadBase(Disp, RKG_DISP_PORT1);
    if (!NT_SUCCESS(St) || Cur1 != Disp->Post.FwScanPa) {
      GpuLog('E', RKG_DISP_LOG_POST " stop+release: port 1 is still at 0x%016llx (status 0x%08x, rollback %s), the "
             "firmware address 0x%016llx was not confirmed; returning failure (the system calls StopDevice)",
             (ULONGLONG)Cur1, (ULONG)St, RollbackOk ? "confirmed" : "NOT confirmed", (ULONGLONG)Disp->Post.FwScanPa);
      return STATUS_UNSUCCESSFUL;
    }
    // 交回之前还要"关其余口"。RkgDispDestroy 只关第二个口，第一个口写回后继续出画面，
    // 两台显示器就显示同一张固件画面。按显示器电源的关输出步骤关它：只置 PHY0 的三个复位，VP2 与 ESMART2
    // 不动——扫描地址已是固件帧缓冲，关掉后 VP2 没有像素时钟，不出帧。入口要调用方持 Disp->Lock。
    RkgLockAcquire(&Disp->Lock);
    Port0Off = RkgDispPortPowerOff(Disp, RKG_DISP_PORT0, &Why);
    RkgLockRelease(&Disp->Lock);
    if (!Port0Off) {
      GpuLog('E', RKG_DISP_LOG_POST " stop+release: port 0 was not closed (%s), so both ports would show the firmware "
             "buffer; returning failure (the system calls StopDevice)", (Why != NULL) ? Why : "unknown step");
      return STATUS_UNSUCCESSFUL;
    }
    // 第一个口已交回固件、输出已关。三个状态位不在这里清：后面任何一步失败都要让系统随后的停设备按普通停机
    // 交还（按快照重新点亮第一个口、撤回第二个口）。成功返回之前才清，见下面填 DisplayInfo 之前那一段。
    KeptPort1 = TRUE;
  }

  // vop_mmu 的分页在 RkgDispDestroy 里关（RkgDispStop 之后、解映射之前）：那里的前提是"两个口都不再按光圈 IOVA 扫"
  // ——第一个口已在 RkgDispStop 里写回、第二个口在保留它时由上面的写回换了地址、没保留时由 Destroy 的关输出步骤关掉。
  // 这里不清分页：保留第二个口时它的窗口在本函数里才换到固件地址，而清帧缓冲与置可见性两步只写 CPU 与使能位。

  // 几何取接管时选定的初始模式（回执或回退）：它描述的就是 FwScanPa 上的画面。不用 Src[0].Mode：
  // 提交的模式只记账，本阶段没有改第一个口的时序，按它报会和正在扫的缓冲对不上。
  Width = (ULONG)Disp->Post.AcquireInfo.Width;
  Height = (ULONG)Disp->Post.AcquireInfo.Height;
  Pitch = (ULONG)Disp->Post.AcquireInfo.Pitch;
  if (Width == 0 || Height == 0 || (ULONG64)Pitch < (ULONG64)Width * 4u) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: the takeover mode is unusable (%lux%lu pitch %lu), cannot hand back",
           Width, Height, Pitch);
    return STATUS_UNSUCCESSFUL;
  }
  // 文档只允许 32 位的 X8R8G8B8 / A8R8G8B8 [网页: learn/dxgkddi_stop_device_and_release_post_display_ownership]。
  // 其它格式按 A8R8G8B8 报：VOP2 的图层只认 32 位 RGB，字节序相同。
  Format = (ULONG)Disp->Post.AcquireInfo.ColorFormat;
  if (Format != D3DDDIFMT_X8R8G8B8 && Format != D3DDDIFMT_A8R8G8B8) {
    GpuLog('W', RKG_DISP_LOG_POST " stop+release: format %lu is not one of the two 32-bit formats the system allows, "
           "reporting A8R8G8B8", Format);
    Format = D3DDDIFMT_A8R8G8B8;
  }

  // 交回前的清理（第 3 步）。几何就是马上要报给系统的那一组（宽、高、行距），所以先核对几何、再清：
  // 几何不合格时一笔内存都不写，直接返回失败。
  // 可见性写保留口当前的桌面窗口：第二个口按 DeskCluster bit1 可以是 CLUSTER1，第一个口在 RkgDispStop 之后是 ESMART2。
  CleanRet = RkgDispCalcPostClean((uint32_t)Keep.Target, (uint32_t)Disp->Desk.DeskWin[Keep.Target], Width, Height, Pitch,
                                  &Clean);
  if (CleanRet != RKG_DISP_POST_CLEAN_OK) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: cannot clear the firmware framebuffer (%lux%lu pitch %lu, keep port "
           "%lu, desktop window %lu): plan rejected (%s); returning failure (the system calls StopDevice)", Width, Height,
           Pitch, (ULONG)Keep.Target, (ULONG)Disp->Desk.DeskWin[Keep.Target],
           (CleanRet == RKG_DISP_POST_CLEAN_BAD_GEOM) ? "width or height is 0" :
           ((CleanRet == RKG_DISP_POST_CLEAN_BAD_PITCH) ? "pitch is shorter than one row of 32-bit pixels" :
            ((CleanRet == RKG_DISP_POST_CLEAN_TOO_BIG) ? "the block is larger than 256 MiB"
                                                       : "bad argument (keep port or desktop window not in the table)")));
    return STATUS_UNSUCCESSFUL;
  }
  if (!RkgDispPostClearFw(Disp, &Clean)) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: the firmware framebuffer was not cleared; returning failure (the "
           "system calls StopDevice)");
    return STATUS_UNSUCCESSFUL;
  }
  // 清完之后打开保留口的可见性：系统规定交回的口要"亮着"。窗口已经开着时不写。
  if (!RkgDispPostVisible(Disp, (ULONG)Keep.Target, &Clean)) {
    GpuLog('E', RKG_DISP_LOG_POST " stop+release: the kept port %lu is not visible; returning failure (the system calls "
           "StopDevice)", (ULONG)Keep.Target);
    return STATUS_UNSUCCESSFUL;
  }

  // 走到这里前面的每一步都已做成，系统不会再调 StopDevice。保留第二个口时清三个状态位：
  // - FirstPortModeset 清 0：第一个口已交回固件、输出已关，销毁路径不再按快照写回。关停把 Port0PhyTouched
  //   置 1，写回会按快照重走 PHY0 与接口位，把刚关掉的第一个口重新点亮。
  // - Port1AppliedValid 与 Port1LayerBound 清 0：VP1 此后扫描固件帧缓冲，不是本驱动的分配，停设备时不许按
  //   "本口点亮过"撤回它，否则要保留的画面会被关掉。
  // 失败出口之前一律不清：那些路径由系统随后调停设备，按普通停机交还两个口。
  if (KeptPort1) {
    Disp->FirstPortModeset = 0;
    Disp->Port1.Port1AppliedValid = 0;
    Disp->Port1.Port1LayerBound = 0;
  }

  DisplayInfo->Width = Width;
  DisplayInfo->Height = Height;
  DisplayInfo->Pitch = Pitch;
  DisplayInfo->ColorFormat = (D3DDDIFORMAT)Format;
  DisplayInfo->PhysicAddress.QuadPart = (LONGLONG)Disp->Post.FwScanPa;   // 固件帧缓冲，不是主表面
  // 系统要的是还留着的那个目标：编号取选择结果（与真正保留的口一致），未初始化在纯函数里已按目标 0 处理。
  // ACPI 号只在保留第一个口且回执成功时有意义：目标不是独立的 ACPI 设备时文档要求填 0
  // [网页: learn/dxgk_display_information]；结构见 [SDK: d3dkmdt.h: DXGK_DISPLAY_INFORMATION]。
  DisplayInfo->TargetId = Keep.Target;
  DisplayInfo->AcpiId = (Keep.Target == RKG_DISP_PORT0 && NT_SUCCESS(Disp->Post.AcquireStatus)) ? Disp->Post.AcquireInfo.AcpiId
                                                                                          : 0;

  Port0What = (Keep.Port1ToFw != 0) ? "off (phy0 resets asserted after the hand back)" : "on the firmware buffer";
  Port1What = (Keep.Port1ToFw != 0)
                  ? "on the firmware buffer"
                  : ((Keep.Port1Off != 0)
                         ? (Port1Lit ? "off (closed by the device stop)" : "not lit (nothing to close)")
                         : "not lit");
  GpuLog('I', RKG_DISP_LOG_POST " stop+release: target %lu -> keep port %lu (%s): firmware fb 0x%016llx %lux%lu pitch %lu "
         "fmt %lu acpi %lu, port 0 %s, port 1 %s; the buffer is cleared to black, the cursor layer is off and the kept "
         "port is visible; the screen stays on the firmware buffer, stopping the device", (ULONG)TargetId,
         (ULONG)DisplayInfo->TargetId, Keep.Rule, (ULONGLONG)DisplayInfo->PhysicAddress.QuadPart, Width, Height, Pitch,
         Format, DisplayInfo->AcpiId, Port0What, Port1What);

  // 成功返回之后由 L4 外壳（device.c 的 RkgDispStopDeviceAndReleasePostDisplayOwnership）停设备
  return STATUS_SUCCESS;
}

// ---- 蓝屏缓冲 -------------------------------------------------------------------------------------------------------
// 光圈段里的散页在任意 IRQL 没有 CPU 映射可用，蓝屏画面写一块事先映射好的缓冲：每次提交模式之后按各目标
// 模式的最大 宽 × 4 × 高 备好（系统空间写合并映射与自管区的 IOVA 0x0100_0000），Enable 只把各口的窗口指过去。缓冲只在
// 变大时重新取一块，不缩小。vop_mmu 未就绪时不备缓冲，Enable 读到空指针按"缓冲不存在"返回失败。
// 指针的发布：释放时先把指针清 0 再放页；取到新的一段后先写长度、再用
// InterlockedExchangePointer 发布指针。两个 DDI 不加锁、不分配、不写日志，只读这两个字段。
typedef struct _RKG_DISP_POST_BS_BUF {
  PVOID volatile Va;              // 写合并的系统映射；NULL = 没备过或已释放
  volatile ULONG Bytes;           // 已映射的长度（字节，页对齐）
} RKG_DISP_POST_BS_BUF;

static RKG_DISP_POST_BS_BUF RkgDispPostBsBuf;
static volatile LONG RkgDispPostBsBufNoModeRejects;   // "没有目标模式"的拒绝次数：第一行写全，之后只计数
static volatile LONG RkgDispPostBsBufFitRejects;      // "装不下"的拒绝次数：第一行写全，之后只计数
static volatile LONG RkgDispPostBsBufFails;           // 取页或映射失败的次数：第一行写全，之后只计数

VOID
RkgDispPostBsBufferFree (VOID)
{
  PVOID Va;

  Va = InterlockedExchangePointer(&RkgDispPostBsBuf.Va, NULL);
  if (Va == NULL) {
    return;                                     // 没备过：不访问页表
  }
  RkgDispPostBsBuf.Bytes = 0u;
  RkgVopMmuSelfFree((uint64_t)RKG_VOPMMU_BS_BASE);   // 先改指哑页、清整表，再解除系统映射与还页
  GpuLog('I', RKG_DISP_LOG_POST " blue screen buffer at iova 0x%08x released; the blue screen is unavailable until the "
         "next commit prepares one", (ULONG)RKG_VOPMMU_BS_BASE);
}

_Use_decl_annotations_
VOID
RkgDispPostBsBufferSync (PGPU_DEVICE Dev)
{
  RKG_DISP_BS_MODE Modes[RKG_DISP_TGT_COUNT];
  PRKG_DISP       Disp;
  ULONG           Count = 0;
  ULONG           I;
  uint32_t        Bytes = 0;
  uint32_t        Pages = 0;
  PVOID           Va = NULL;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  // vop_mmu 未就绪时页表还没建，取不到页；蓝屏缓冲留空，Enable 按缓冲不存在返回失败。
  if (RkgVopMmuReady() == 0u) {
    return;
  }
  for (I = 0; I < RKG_DISP_TGT_COUNT; I++) {
    ULONG Feed = Disp->Tgt[I].Feed;

    if (Feed >= RKG_DISP_SRC_COUNT) {
      continue;
    }
    Modes[Count].Width = Disp->Src[Feed].Mode.Width;
    Modes[Count].Height = Disp->Src[Feed].Mode.Height;
    Count++;
  }
  if (RkgDispCalcBsBufSize(Modes, Count, &Bytes, &Pages) == 0u) {
    // 两种原因分开计数：一种先出现时，另一种第一次出现仍要写全原因。
    if (Count == 0u || Bytes == 0u) {
      if (InterlockedIncrement(&RkgDispPostBsBufNoModeRejects) == 1) {
        GpuLog('W', RKG_DISP_LOG_POST " blue screen buffer not prepared: no target has a source mode yet (targets %lu, "
               "the largest target frame %u bytes, the blue screen buffer range %u bytes); the blue screen is "
               "unavailable until a target mode appears (later rejects are only counted)", Count, Bytes,
               (uint32_t)RKG_VOPMMU_BS_MAX);
      }
    } else if (InterlockedIncrement(&RkgDispPostBsBufFitRejects) == 1) {
      GpuLog('W', RKG_DISP_LOG_POST " blue screen buffer not prepared: the largest target mode does not fit the blue "
             "screen buffer range at iova 0x%08x + %u bytes (targets %lu, the largest target frame %u bytes); the blue "
             "screen is unavailable until a target mode fits (later rejects are only counted)",
             (ULONG)RKG_VOPMMU_BS_BASE, (uint32_t)RKG_VOPMMU_BS_MAX, Count, Bytes);
    }
    return;
  }
  if (RkgDispPostBsBuf.Va != NULL && Bytes <= RkgDispPostBsBuf.Bytes) {
    return;                                     // 现有的一块够大：不缩小、不重取
  }
  // 变大：同一个 IOVA 只能有一段映射，且提交时刻没有口在扫这块缓冲（只有 SystemDisplayEnable 会切过去），先放旧的再取新的。
  RkgDispPostBsBufferFree();
  if (RkgVopMmuSelfAlloc((uint64_t)RKG_VOPMMU_BS_BASE, Bytes, &Va) == 0u) {
    if (InterlockedIncrement(&RkgDispPostBsBufFails) == 1) {
      GpuLog('W', RKG_DISP_LOG_POST " blue screen buffer not prepared: %u bytes (%u page(s)) could not be taken and "
             "mapped at iova 0x%08x (targets %lu); the blue screen is unavailable until a later commit retries "
             "(later failures are only counted)", Bytes, Pages, (ULONG)RKG_VOPMMU_BS_BASE, Count);
    }
    return;
  }
  RkgDispPostBsBuf.Bytes = Bytes;
  InterlockedExchangePointer(&RkgDispPostBsBuf.Va, Va);
  GpuLog('I', RKG_DISP_LOG_POST " blue screen buffer %u bytes (%u page(s)) taken and mapped at iova 0x%08x, %u target "
         "mode(s), the largest frame %u bytes", Bytes, Pages, (ULONG)RKG_VOPMMU_BS_BASE, Count, Bytes);
}

// ---- 蓝屏画面（DxgkDdiSystemDisplayEnable / DxgkDdiSystemDisplayWrite） ------------------------------------------------
// 本段在任意 IRQL 运行（实际多半 HIGH_LEVEL）：非分页；不拿锁、不分配、不写日志、不等待。
// Enable 先核对备好的蓝屏缓冲存在、主目标的模式装得下，再对清单里每个目标把桌面窗口切到这块缓冲：写一张 MST 为
// 缓冲 IOVA 的线性整表与本口的 CFG_DONE。所有口扫同一块缓冲，Write 按锁存的 CPU 指针逐行写，只写一遍。
// 目标 2（DP）点亮时按同一口径处理：CLUSTER0 的线性整表、VP0 的 CFG_DONE；不发 AUX、不调 PHY——蓝屏路径只写窗口与提交位。
// 几何取为这个目标提供画面的源的提交模式（Src[].Mode，接管与 CommitVidPn 在 PASSIVE 填）。
// 扫描缓冲在光圈段，任意 IRQL 没有 CPU 映射，因此不写正在扫的缓冲：所有口都扫 PASSIVE 路备好的同一块蓝屏缓冲
// （IOVA 0x0100_0000），每口按自己的模式与锁存值的较小者写一张线性整表。


// 把目标 2 的桌面窗口（CLUSTER0）指到 Pa：写一张 CLUSTER0 的整张线性表（格式、行距、1:1 几何与地址；读通道号与电源
// 核对取点亮路径同一组纯函数），再写 VP0 的 CFG_DONE（`0x00018001`）。不写混合级：每帧翻页与点亮都写它，这里只改窗口
// 与地址。表排不出来时一笔不写、返回 FALSE。不分配、不拿锁、不写日志、不读回，任意 IRQL。
static BOOLEAN
RkgDispPostBsPinDp (PRKG_DISP Disp, ULONG Width, ULONG Height, ULONG Pitch, ULONG Format, ULONG64 Pa)
{
  RKG_DISP_WIN_WRITE      W[RKG_DISP_MPO_CL_WRITES];
  RKG_DISP_MPO_CL_IN      In;
  RKG_DISP_MPO_CL_PLAN    Plan;
  RKG_DISP_WIN_GEOM       Geom;
  uint32_t                Bus = 0u;
  uint32_t                YrgbId = 0u;
  uint32_t                UvId = 0u;
  uint32_t                N;
  uint32_t                I;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return FALSE;
  }
  if (RkgDispCalcMpoWinIds(RKG_DISP_WIN_CLUSTER0, &Bus, &YrgbId, &UvId) == 0u) {
    return FALSE;                              // 读通道号表里没有 CLUSTER0：窗口表排不出来
  }
  RkgDispCalcGeomIdentity(Width, Height, Pitch, &Geom);
  RtlZeroMemory(&In, sizeof(In));
  In.Window = RKG_DISP_WIN_CLUSTER0;
  In.Format = Format;
  In.YrgbId = YrgbId;
  In.UvId = UvId;
  (VOID)RkgDispCalcDeskLinearGeom(&Geom, &In);
  In.Pa = Pa;
  In.SysStatus0 = RkgDispReadSysStatus0(Disp);
  if (RkgDispCalcMpoClusterOpenWrites(&In, &Plan) != RKG_DISP_MPO_CL_OK || Plan.Writes == 0u ||
      Plan.Writes > RKG_DISP_MPO_CL_WRITES) {
    return FALSE;
  }
  N = Plan.Writes;
  for (I = 0u; I < N; I++) {
    W[I] = Plan.W[I];
  }
  (VOID)RkgDispCalcDeskClCtrl1(W, N, RKG_DISP_WIN_CLUSTER0);
  KeMemoryBarrier();
  RkgDispVop2WriteTable(Disp, W, N);
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_CFG_DONE, RKG_DISP_CFG_DONE_VP0);
  return TRUE;
}


// 一个目标此刻的状态：能不能当主目的地（系统这次指定的目标要交给它）与能不能当其余的一路。
// 主目的地的判据：目标 0 恒可（接管过就直接试它的读回，读回不在块内时目的地的核对拒绝它），目标 1 要报进
// 拓扑并接上显示器，目标 2 要已点亮。其余的一路要求它在出画面：目标 1 还要已点亮（没点亮时那块分配可能已被释放），
// 目标 2 要已点亮，目标 0 恒可。不读寄存器、不写日志、不写状态。
static VOID
RkgDispPostBsTargetState (PRKG_DISP Disp, ULONG Tgt, RKG_DISP_BS_TGT *St)
{
  uint32_t Port1 = 0u;

  if (Tgt == RKG_DISP_PORT1) {
    Port1 = ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0 &&
             Disp->Tgt[RKG_DISP_PORT1].Connected != 0)
                ? 1u
                : 0u;
  }
  if (Tgt == RKG_DISP_PORT0) {
    St->Main = 1u;
    St->Other = 1u;
  } else if (Tgt == RKG_DISP_PORT1) {
    St->Main = Port1;
    St->Other = (Port1 != 0u && Disp->Port1.Port1AppliedValid != 0) ? 1u : 0u;
  } else if (Tgt == RKG_DISP_TGT_DP && (Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0) {
    St->Main = (Disp->DpTgt.DpAppliedValid != 0) ? 1u : 0u;
    St->Other = St->Main;
  } else {
    St->Main = 0u;
    St->Other = 0u;
  }
  St->Src = RkgDispTargetValid(Disp, Tgt) ? (uint32_t)Disp->Tgt[Tgt].Feed : RKG_DISP_FEED_NONE;
}


// 就绪后一个目标的蓝屏写表：按该口模式与锁存值算窗口，写一张 MST 为缓冲 IOVA 的
// 线性整表。两个 HDMI 口走本口桌面的线性整表，目标 2 走 CLUSTER0 的线性整表；不支持的口返回 FALSE，一笔不写。
// 开窗之前按蓝屏一支（RKG_DISP_DESKEN_BUGCHECK）向整卡复位关窗标记的纯函数取处置：MST 是蓝屏缓冲的 IOVA（自管区，
// 不在光圈之内），标记置着也照样开窗；处置不是 ON 时不写这个目标（防御，按规则不会出现）。只读标记，不调
// RkgDispDeskEnDone：标记不改，蓝屏之后没有翻页。不分配、不拿锁、不写日志、不读回，任意 IRQL。
static BOOLEAN
RkgDispPostBsPinIova (PRKG_DISP Disp, ULONG Tgt, ULONG PortWidth, ULONG PortHeight, ULONG LatchWidth,
                      ULONG LatchHeight)
{
  RKG_DISP_BS_PLAN     Plan;
  RKG_DISP_DESK_BUF    Buf;
  RKG_DISP_DESKEN_PLAN EnPlan;

  if (RkgDispCalcBsPlan((uint32_t)LatchWidth, (uint32_t)LatchHeight, (uint32_t)PortWidth, (uint32_t)PortHeight,
                        &Plan) == 0u) {
    return FALSE;
  }
  (VOID)RkgDispDeskEnTake(Disp, Tgt, RKG_DISP_DESKEN_BUGCHECK, &EnPlan);
  if (EnPlan.En != RKG_DISP_DESKEN_ON) {
    return FALSE;
  }
  if (Tgt == RKG_DISP_TGT_DP) {
    return RkgDispPostBsPinDp(Disp, Plan.Width, Plan.Height, Plan.Pitch, Plan.Format, Plan.Mst);
  }
  if (RkgDispCalcTgtIsHdmiPort(Tgt) == 0u) {
    return FALSE;
  }
  Buf.Layout = RKG_DISP_LAYOUT_LINEAR;
  Buf.Format = Plan.Format;
  Buf.Width = Plan.Width;
  Buf.Height = Plan.Height;
  Buf.BufW = Plan.Width;
  Buf.BufH = Plan.Height;
  Buf.Pitch = Plan.Pitch;
  return RkgDispVop2BsDeskTable(Disp, Tgt, &Buf, Plan.Mst);
}

// 就绪之后的 Enable：蓝屏画面写事先映射好的缓冲，各口只改窗口。先核对缓冲存在、
// 主目标的模式装得下；再对清单里每个目标按自己的模式与锁存值的较小者写线性整表（MST = 0x01000000）。主目的地写不出
// 时返回 STATUS_UNSUCCESSFUL，这时一笔寄存器都没写；其余目标写不出时跳过。所有口扫同一块缓冲，Write 只写一遍，
// 所以不设第二目的地。不拿锁、不分配、不写日志，任意 IRQL。
static NTSTATUS
RkgDispPostBsEnableIova (PRKG_DISP Disp, const RKG_DISP_BS_PICK *Pick, UINT *Width, UINT *Height,
                         D3DDDIFORMAT *ColorFormat)
{
  RKG_DISP_MODE Mode;
  PVOID         Va;
  uint64_t      Need;
  ULONG         LatchWidth;
  ULONG         LatchHeight;
  ULONG         I;

  Va = (PVOID)ReadPointerAcquire(&RkgDispPostBsBuf.Va);
  if (Va == NULL) {
    return STATUS_UNSUCCESSFUL;                 // 没备缓冲（就绪后第一次提交之前，或备缓冲失败）：蓝屏不可用
  }
  Mode = Disp->Src[Pick->Src[0]].Mode;
  if (Mode.Width == 0u || Mode.Height == 0u) {
    return STATUS_UNSUCCESSFUL;                 // 主目标的模式不知道：锁存不了几何
  }
  Need = (uint64_t)Mode.Width * 4u * (uint64_t)Mode.Height;
  if (Need > (uint64_t)RkgDispPostBsBuf.Bytes) {
    return STATUS_UNSUCCESSFUL;                 // 这块缓冲装不下主目标的整面（提交之后还没有同步过）
  }
  LatchWidth = Mode.Width;
  LatchHeight = Mode.Height;
  for (I = 0; I < Pick->Count; I++) {
    RKG_DISP_MODE Port = Disp->Src[Pick->Src[I]].Mode;

    if (!RkgDispPostBsPinIova(Disp, Pick->Tgt[I], Port.Width, Port.Height, LatchWidth, LatchHeight) && I == 0u) {
      return STATUS_UNSUCCESSFUL;               // 主目的地一笔都没写：旧画面留着，让系统按失败处理
    }
  }
  Disp->Bs.BsSource = (LONG)Pick->Src[0];
  Disp->Bs.BsVa = Va;
  Disp->Bs.BsWidth = LatchWidth;
  Disp->Bs.BsHeight = LatchHeight;
  Disp->Bs.BsPitch = LatchWidth * 4u;
  Disp->Bs.BsFormat = RKG_DISP_FMT_A8R8G8B8;
  for (I = 0; I < RKG_DISP_BS_DEST_MAX - 1u; I++) {
    Disp->Bs.BsOtherVa[I] = NULL;                  // 所有口扫同一块缓冲：没有第二目的地
  }
  KeMemoryBarrier();
  InterlockedExchange(&Disp->Bs.BsActive, 1);
  *Width = LatchWidth;
  *Height = LatchHeight;
  *ColorFormat = (D3DDDIFORMAT)RKG_DISP_FMT_A8R8G8B8;
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS
RkgDispPostSystemDisplayEnable (PGPU_DEVICE Dev, D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
                                PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags, UINT *Width, UINT *Height,
                                D3DDDIFORMAT *ColorFormat)
{
  PRKG_DISP        Disp;
  RKG_DISP_BS_TGT  St[RKG_DISP_TGT_COUNT];
  RKG_DISP_BS_PICK Pick;
  ULONG            I;

  UNREFERENCED_PARAMETER(Flags);              // 系统保留位
  if (Width != NULL) {
    *Width = 0;
  }
  if (Height != NULL) {
    *Height = 0;
  }
  if (ColorFormat != NULL) {
    *ColorFormat = D3DDDIFMT_UNKNOWN;
  }
  if (Width == NULL || Height == NULL || ColorFormat == NULL) {
    return STATUS_UNSUCCESSFUL;
  }
  // 没有显示上下文 = 本驱动没在管显示（开关为 0 或建上下文失败）。按文档，目标没接显示器时回 NOT_SUPPORTED。
  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Disp->GpuDisplay == 0) {
    return STATUS_NOT_SUPPORTED;
  }
  // 硬件翻转队列：蓝屏之后置冻结位，ISR 不再回放、入口不再入队、取消不再取项。只做一次原子写：不拿锁、不分配、
  // 不写日志、不改队列。这个 DDI 可以在任意 IRQL，以上做法满足该级要求。
  RkgDispHwfqFreeze(Disp);
  // 目标 t 的画面来自为它提供画面的那个源（Tgt[t].Feed），不再按“目标号 = 源号”取。主目的地是系统这次指定的目标；
  // 其余两个仍在出画面的目标各锁一份（三个目标全亮时共三路）。目标号越界或该目标没在出画面时按文档回 NOT_SUPPORTED，
  // 一个寄存器都不访问。
  for (I = 0; I < RKG_DISP_TGT_COUNT; I++) {
    RkgDispPostBsTargetState(Disp, I, &St[I]);
  }
  if (RkgDispCalcBsPick((uint32_t)TargetId, St, &Pick) == 0u) {
    return STATUS_NOT_SUPPORTED;
  }
  // Cluster 窗口电源域关着或正在关开（PwrPdOff 非 0，只在报告了显示组件、最后一个出帧的口关停时出现）：下面关叠加
  // 窗口与写桌面窗口表都要读写窗口块，读关着的 Cluster 块会使整机停止响应，转储也写不出去。此刻两个口都已关停，
  // 蓝屏路径不能开域、点亮（要等轮询、取锁）。WDK 要求打不开显示时让调用失败，所以一个寄存器都不访问，返回失败
  // [参考: ext-src/windows-driver-docs-ddi-dispmprt/wdk-ddi-src/content/dispmprt/nc-dispmprt-dxgkddi_system_display_enable.md]。
  // 只读一个原子量，不经 RkgDispPwrWindowBlocked（那里在 PASSIVE 会写日志）。
  if (InterlockedCompareExchange(&Disp->Pwr.PwrPdOff, 0, 0) != 0) {
    return STATUS_UNSUCCESSFUL;
  }

  // 蓝屏画面写进正在扫的缓冲时，叠在桌面之上的叠加平面会把它盖住。先清本驱动开着的叠加窗口的 WIN_EN
  // 并写本口的 CFG_DONE（不等待、不拿锁、不分配、不写日志，照蓝屏路径的规矩）。放在撤锁存之前：
  // 下面任一步失败返回时，叠加窗口也已经关了。
  RkgDispMpoBsClose(Disp);

  // 先撤锁存：下面填到一半时 Write 不会读到新旧混合的指针与几何。
  InterlockedExchange(&Disp->Bs.BsActive, 0);
  for (I = 0; I < RKG_DISP_BS_DEST_MAX - 1u; I++) {
    InterlockedExchange(&Disp->Bs.BsOtherActive[I], 0);
  }
  Disp->Bs.BsVa = NULL;

  // 扫描缓冲是光圈段里的散页，任意 IRQL 没有 CPU 映射可用，蓝屏画面写在 PASSIVE 路准备并映射好的蓝屏缓冲上，各口只改窗口。
  return RkgDispPostBsEnableIova(Disp, &Pick, Width, Height, ColorFormat);
}


// Write 只用 Enable 锁存的值；没锁存（Enable 没成功）时直接丢弃。逐行 CPU 拷贝，不走 GPU：蓝屏可能由
// 连续 TDR 引起，GPU 状态未知（文档建议 CPU 拷贝）。源图恒 32bpp，目的行距取锁存值。
_Use_decl_annotations_
VOID
RkgDispPostSystemDisplayWrite (PGPU_DEVICE Dev, PVOID Source, UINT SourceWidth, UINT SourceHeight, UINT SourceStride,
                               UINT PositionX, UINT PositionY)
{
  PRKG_DISP Disp;
  PUCHAR    Dst;
  uint32_t  X;
  uint32_t  Y;
  uint32_t  W;
  uint32_t  H;
  uint32_t  Row;
  ULONG     I;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  if (InterlockedCompareExchange(&Disp->Bs.BsActive, 1, 1) == 0) {
    return;                                   // Enable 没成功：没有可写的目的
  }
  KeMemoryBarrier();
  Dst = (PUCHAR)ReadPointerAcquire((PVOID volatile *)&Disp->Bs.BsVa);
  if (Dst == NULL || Source == NULL) {
    return;
  }
  if (RkgDispCalcBsClip(SourceWidth, SourceHeight, SourceStride, PositionX, PositionY, Disp->Bs.BsWidth,
                        Disp->Bs.BsHeight, Disp->Bs.BsPitch, &X, &Y, &W, &H) == 0) {
    return;                                   // 整体在屏外、零宽高或行距不够
  }
  for (Row = 0; Row < H; Row++) {
    RtlCopyMemory(Dst + (ULONG64)(Y + Row) * Disp->Bs.BsPitch + (ULONG64)X * 4u,
                  (PUCHAR)Source + (ULONG64)Row * SourceStride, (SIZE_T)W * 4u);
  }

  // 其余各路（另外那块扫描缓冲）也写同一份源图，按各自的几何再裁一次。没锁存的那一路跳过。
  for (I = 0; I < RKG_DISP_BS_DEST_MAX - 1u; I++) {
    PUCHAR Dst2;

    if (InterlockedCompareExchange(&Disp->Bs.BsOtherActive[I], 1, 1) == 0) {
      continue;
    }
    Dst2 = (PUCHAR)ReadPointerAcquire((PVOID volatile *)&Disp->Bs.BsOtherVa[I]);
    if (Dst2 != NULL &&
        RkgDispCalcBsClip(SourceWidth, SourceHeight, SourceStride, PositionX, PositionY, Disp->Bs.BsOtherWidth[I],
                          Disp->Bs.BsOtherHeight[I], Disp->Bs.BsOtherPitch[I], &X, &Y, &W, &H) != 0) {
      for (Row = 0; Row < H; Row++) {
        RtlCopyMemory(Dst2 + (ULONG64)(Y + Row) * Disp->Bs.BsOtherPitch[I] + (ULONG64)X * 4u,
                      (PUCHAR)Source + (ULONG64)Row * SourceStride, (SIZE_T)W * 4u);
      }
    }
  }
  KeMemoryBarrier();                          // WC 写全局可见后再返回
}
