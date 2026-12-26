// test_kmd_disp.c：显示翻页的状态机（dispout_flip.c 的普通翻页、第 3 版多平面翻页与拒绝，dispout_irq.c 的帧开始确认
//   与上报，dispout_mpo.c 的叠加窗口开关与停止设备时的收尾，dispout_core.c 的建与拆，与驱动其余源文件整份链接）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 主机上没有 VOP2：测试登记一段虚拟 MMIO 当 VOP2 的寄存器窗口（0xFDD90000 起 0x4200 字节），写入照存（窗口使能、
// 扫描地址读回即写入值），CFG_DONE 当场锁存（写入不存值，等配置生效的轮询一读就过）；层序、归属与电源状态三个寄存器
// 预置开发板读数。帧开始由测试置 VP2 的 INT_STATUS 再调中断服务例程与 DPC。显示上下文经 RkgDispCreate 建（GpuDisplay 0、
// Vop2Irq 1：只建上下文、映射 VOP2，不做接管与启动），之后照 StartDevice 接管第一个口、CommitVidPn 提交 1080p、
// QueryAdapterInfo 报多平面叠加的结果把状态摆好；vop_mmu 的页表经 RkgVopMmuTableBuild 真建，两块缓冲经
// MAP_APERTURE_SEGMENT 映射进光圈。参数取 test/fixtures/ddi/disp_board.h（开发板实测，出处写在那里）。
#include "kmd_test.h"
#include "../../driver/video.h"  // 驱动的 GPU_VIDEO：包含次序里 WDK 的 km\video.h 排在 driver\ 之前（run-kshim.ps1 的 $kshimInc），写 "video.h" 取到 WDK 的头
#include "dispout.h"
#include "dispout_regs.h"
#include "dispout_hdmiqp.h"
#include "vopmmu.h"
#include "core_hooks.h"   // RKG_CORE_HOOKS：core-hooks-table / core-hooks-route 换表核分派
#include "surfdesc.h"     // RKG_DXGI_B8G8R8A8_UNORM：core-hooks-route 建 UMD 共享表面的 RKG_SURF_PRIV
#include "hwq.h"          // RkgHwqGdiRecRegister / RkgHwqExecGdiRecord：core-hooks-route 的 GDI 位块执行端一步；
                          // RkgHwqGdiRecClaim：host-gdi-rec-register 用
#include "host_gdi.h"     // RkgGpuGdiRecRegister：host-gdi-rec-register 经显示侧的窄入口登记
#include "../fixtures/ddi/disp_board.h"
#include <stdio.h>
#include <string.h>

#define VOP2_REG(off)   (RKG_DISP_VOP2_PHYS + (off))
#define CFG_DONE_PORT0  0x00048004u   // 第一个口（VP2）的 CFG_DONE 写值：写使能位 18 + 数据位 2 + 全局位 15
// 三个口的 CFG_DONE 写值（VP2 0x48004、VP1 0x28002、VP0 0x18001）都带同一个全局提交位 0x8000，任意两笔按位与都非 0；
// kshim_mmio_find_write 判的是 "Value & Mask != 0"，拿整值当掩码时 VP2/VP1/VP0 三条断言会被同一笔提交一起满足。
// 本文件的 CFG_DONE 断言一律走 WriteAt（逐笔比整个写值），只认本口那两个 CrtcID 位与写使能位的组合。

// 目标 2 的 VP0 中断寄存器：INT_EN 的写入必须发生在中断同步里，用例按这一笔的 IRQL 核对。
#define VP0_INT_EN_PA  VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RKG_DISP_VP0))
#define VP0_INT_CLR_PA VOP2_REG(RKG_DISP_VOP2_VP_INT_CLR(RKG_DISP_VP0))

static ULONG g_Vp0IntEnIrql;   // 最近一次写 VP0 INT_EN 时的 IRQL（Vop2Write 记下）

static BOOLEAN Vop2Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa == VP0_INT_EN_PA) g_Vp0IntEnIrql = KeGetCurrentIrql();
  return Pa != VOP2_REG(RKG_DISP_VOP2_CFG_DONE);   // CFG_DONE 当场锁存：读回各口的位都是 0
}

typedef struct {
  PGPU_DEVICE Dev;
  PRKG_DISP Disp;
  PMDL Surf[2];              // 光圈里的两块桌面缓冲（各 1080p 一整面），在 BOARD_FLIP_AP_ADDR 与 BOARD_FLIP_AP_ADDR_PREV
} DISP_RIG;

static PMDL MapSurface(PGPU_DEVICE Dev, ULONG64 ApAddr)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 32) - 1);
  skip.QuadPart = 0;
  PMDL m = MmAllocatePagesForMdlEx(lo, hi, skip, (SIZE_T)BOARD_FW_SCAN_LEN, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  DXGKARG_BUILDPAGINGBUFFER a;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_MAP_APERTURE_SEGMENT;
  a.MapApertureSegment.SegmentId = RKG_VOPMMU_SEG_APERTURE;
  a.MapApertureSegment.OffsetInPages = (SIZE_T)((ApAddr - RKG_VOPMMU_APERTURE_BASE_MIN) >> PAGE_SHIFT);
  a.MapApertureSegment.NumberOfPages = (SIZE_T)(BOARD_FW_SCAN_LEN >> PAGE_SHIFT);
  a.MapApertureSegment.pMdl = m;
  (VOID)RkgDxgkBuildPagingBuffer(Dev, &a);
  return m;
}

static VOID DispRigUp(DISP_RIG *R)
{
  RtlZeroMemory(R, sizeof *R);
  PGPU_DEVICE Dev = KmdDevAdd();
  R->Dev = Dev;
  KmdIfaceInstall(Dev);
  (VOID)kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, Vop2Write, NULL);
  // 固件留下的层序与归属、各电源域的状态（开发板实测值）：叠加平面的池按这两个层序寄存器算
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  RkgDispSetParams(0, 1);
  NTSTATUS st = RkgDispCreate(Dev);
  PRKG_DISP Disp = Dev->Disp;
  R->Disp = Disp;
  KCHECK(NT_SUCCESS(st) && Disp != NULL && Disp->Vop2 != NULL, "RkgDispCreate: status 0x%08lx, context %p, vop2 mapped %p", st, Disp,
    Disp ? (PVOID)Disp->Vop2 : NULL);
  if (!Disp) return;

  // 接管第一个口之后（StartDevice）：固件帧缓冲可用、口在出帧，桌面窗口 ESMART2
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  // 多平面叠加按池（Mpo = 1），桌面留在 ESMART2（DeskCluster bit0 = 0：层 1 是 CLUSTER3、层 2 是 CLUSTER2），
  // QueryAdapterInfo 已报多平面叠加（MpoCapsOn）
  Disp->Plane.Mpo = BOARD_MPO;
  Disp->Desk.DeskCluster = 0;
  Disp->HwCursor = RKG_DISP_DEF_HW_CURSOR;
  InterlockedExchange(&Disp->Plane.MpoCapsOn, 1);
  // CommitVidPn：源 0 接目标 0（第一个口），1080p
  RKG_DISP_SOURCE *S = &Disp->Src[0];
  S->TargetMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  S->Mode.Width = BOARD_FLIP_WIDTH;
  S->Mode.Height = BOARD_FLIP_HEIGHT;
  S->Mode.Pitch = BOARD_FLIP_PITCH;
  S->Mode.Format = BOARD_FLIP_FORMAT;
  S->Mode.Rotation = D3DDDI_ROTATION_IDENTITY;
  InterlockedExchange(&S->CommitSeq, 1);
  Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
  InterlockedExchange(&Disp->SrcHidden[0], 0);
  // 系统有翻页在等时打开垂直同步中断（ControlInterrupt），DPC 才上报 CRTC_VSYNC
  st = RkgDispControlInterrupt(Dev, DXGK_INTERRUPT_CRTC_VSYNC, TRUE);
  KCHECK(NT_SUCCESS(st), "ControlInterrupt(CRTC_VSYNC, on): status 0x%08lx", st);

  // vop_mmu：页表与光圈（接管路径建表、置就绪），两块桌面缓冲映射进光圈
  uint32_t b = RkgVopMmuTableBuild(RkgEng(Dev), BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  RkgVopMmuSetReady(1);
  R->Surf[0] = MapSurface(Dev, BOARD_FLIP_AP_ADDR);
  R->Surf[1] = MapSurface(Dev, BOARD_FLIP_AP_ADDR_PREV);
  KCHECK(b == RKG_VOPMMU_BUILD_OK && RkgVopMmuReady() && RkgVopMmuScanCheck(BOARD_FLIP_AP_ADDR, BOARD_FW_SCAN_LEN) == RKG_VOPMMU_SCAN_OK &&
    RkgVopMmuScanCheck(BOARD_FLIP_AP_ADDR_PREV, BOARD_FW_SCAN_LEN) == RKG_VOPMMU_SCAN_OK,
    "vop_mmu table built (%u), ready %u, two 1080p surfaces mapped at aperture 0x%llx and 0x%llx: scan check %u, %u",
    b, RkgVopMmuReady(), BOARD_FLIP_AP_ADDR, BOARD_FLIP_AP_ADDR_PREV, RkgVopMmuScanCheck(BOARD_FLIP_AP_ADDR, BOARD_FW_SCAN_LEN),
    RkgVopMmuScanCheck(BOARD_FLIP_AP_ADDR_PREV, BOARD_FW_SCAN_LEN));
}

// 停止设备的显示一段（RkgDispDestroy：关叠加窗口、交回、关中断、解映射、释放上下文）。交回的步骤表要真的 vop_mmu
// 寄存器，测试没有登记那段窗口：就绪先清 0，页表由测试在之后拆。
static VOID DispStop(DISP_RIG *R)
{
  RkgVopMmuSetReady(0);
  if (R->Dev->Disp) RkgDispDestroy(R->Dev);
  R->Disp = NULL;
}

static VOID DispRigDown(DISP_RIG *R)
{
  DispStop(R);
  RkgVopMmuTableTearDown(RkgEng(R->Dev));
  for (ULONG i = 0; i < 2; i++) {
    if (R->Surf[i]) {
      MmFreePagesFromMdl(R->Surf[i]);
      ExFreePool(R->Surf[i]);
    }
  }
  KmdDevRemove(R->Dev);
}

typedef struct {
  PGPU_DEVICE Dev;
  DXGKARG_SETVIDPNSOURCEADDRESS A;
  NTSTATUS St;
} FLIP_CALL;

static VOID FlipAtDispatch(PVOID P)
{
  FLIP_CALL *c = (FLIP_CALL *)P;
  c->St = RkgDispSetVidPnSourceAddress(c->Dev, &c->A);
}

// 一笔普通翻页（第 1 版）：系统在 DISPATCH_LEVEL 调
static NTSTATUS Flip(PGPU_DEVICE Dev, ULONG Source, ULONG64 Addr)
{
  FLIP_CALL c;
  RtlZeroMemory(&c, sizeof c);
  c.Dev = Dev;
  c.A.VidPnSourceId = Source;
  c.A.PrimarySegment = RKG_VOPMMU_SEG_APERTURE;
  c.A.PrimaryAddress.QuadPart = (LONGLONG)Addr;
  kshim_run_at_irql(DISPATCH_LEVEL, FlipAtDispatch, &c);
  return c.St;
}

typedef struct { PGPU_DEVICE Dev; BOOLEAN Claimed; } ISR_CALL;

static VOID IsrAtDirql(PVOID P)
{
  ISR_CALL *c = (ISR_CALL *)P;
  c->Claimed = RkgDispIsr(c->Dev);
}

static VOID DpcAtDispatch(PVOID P) { RkgDispDpc((PGPU_DEVICE)P); }

// 一次帧开始里系统收到的、目标 0 的上报
typedef struct {
  BOOLEAN Claimed;                       // 中断服务例程认领了这次中断
  ULONG64 Pa;                            // CRTC_VSYNC 报的地址（没有时为 0）
  ULONG Mpo2;                            // CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 的条数
  ULONG64 Id[RKG_DISP_MPO_MAX_PLANES];   // 多平面通知里各层报的编号（按层号放，没报的层为 0）
} VSYNC_SEEN;

// 第一个口的一次帧开始：VP2 的 INT_STATUS 置 FS_FIELD，中断服务例程在 DIRQL 认领并确认，DPC 上报。
static VSYNC_SEEN Vsync(PGPU_DEVICE Dev)
{
  VSYNC_SEEN v;
  RtlZeroMemory(&v, sizeof v);
  ISR_CALL c = { Dev, FALSE };
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_INT_STATUS(RKG_DISP_VP2)), RKG_DISP_VOP2_INT_FS_FIELD);
  kshim_run_at_irql(KSHIM_DIRQL, IsrAtDirql, &c);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_INT_STATUS(RKG_DISP_VP2)), 0);   // INT_CLR 写一次清掉（硬件的写一清）
  ULONG n0 = KmdNotifyCount();
  kshim_run_at_irql(DISPATCH_LEVEL, DpcAtDispatch, Dev);
  v.Claimed = c.Claimed;
  for (ULONG i = n0; i < KmdNotifyCount(); i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d && d->InterruptType == DXGK_INTERRUPT_CRTC_VSYNC && d->CrtcVsync.VidPnTargetId == RKG_DISP_PORT0) {
      v.Pa = (ULONG64)d->CrtcVsync.PhysicalAddress.QuadPart;
    }
    if (d && d->InterruptType == DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 &&
        d->CrtcVsyncWithMultiPlaneOverlay2.VidPnTargetId == RKG_DISP_PORT0) {
      v.Mpo2++;
      for (UINT k = 0; k < d->CrtcVsyncWithMultiPlaneOverlay2.MultiPlaneOverlayVsyncInfoCount; k++) {
        const DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 *in = &d->CrtcVsyncWithMultiPlaneOverlay2.pMultiPlaneOverlayVsyncInfo[k];
        if (in->LayerIndex < RKG_DISP_MPO_MAX_PLANES) v.Id[in->LayerIndex] = in->PresentId;
      }
    }
  }
  return v;
}

static ULONG WritesSince(ULONG From)
{
  ULONG n = 0;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write) n++;
  }
  return n;
}

// 从 From 起最后一次写 Pa 的轨迹项；没写过回 NULL
static const KSHIM_MMIO_EVENT *LastEventOf(ULONG64 Pa, ULONG From)
{
  const KSHIM_MMIO_EVENT *Last = NULL;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write && e->Pa == Pa) Last = e;
  }
  return Last;
}

// 从 From 起写过 Pa 的笔数
static ULONG WritesOf(ULONG64 Pa, ULONG From)
{
  ULONG n = 0;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write && e->Pa == Pa) n++;
  }
  return n;
}

// ---- 1. 翻页被拒之后恢复 ------------------------------------------------------------------------------------------------
// 开发板上的拒绝路径（FlipRejectOnce = 1 注入）：这一笔一个寄存器都不写，拒绝计 1，系统照常得到成功；被拒的地址记成
// 已扫描，由下一次帧开始报出（系统的翻页队列因此不卡住）。之后的翻页照常写扫描地址与 CFG_DONE，下一次帧开始确认并
// 报出新地址。
static VOID TestFlipRefuseRecover(VOID)
{
  KmdCaseBegin("disp-flip-refuse-recover");
  DISP_RIG R;
  DispRigUp(&R);
  PRKG_DISP Disp = R.Disp;
  Disp->Flip.FlipRejectOnce = (LONG)RKG_DISP_FLIP_REJECT_PACK(BOARD_FLIP_REJECT_ONCE);
  ULONG t0 = kshim_mmio_trace_count();
  ULONG mark = KmdLogMark();
  NTSTATUS st = Flip(R.Dev, 0, BOARD_FLIP_AP_ADDR_PREV);
  KCHECK(st == STATUS_SUCCESS && WritesSince(t0) == 0 && Disp->Flip.FlipReject == 1 && KmdLogFind(mark, "no register written") != NULL,
    "injected refusal (FlipRejectOnce 1) of a flip to 0x%llx: status 0x%08lx, %lu register write(s) (want 0), FlipReject %ld (want 1), "
    "'no register written' logged", BOARD_FLIP_AP_ADDR_PREV, st, WritesSince(t0), Disp->Flip.FlipReject);
  VSYNC_SEEN v = Vsync(R.Dev);
  KCHECK(v.Claimed && v.Pa == BOARD_FLIP_AP_ADDR_PREV,
    "next frame start: ISR claimed %u, CRTC_VSYNC for target 0 reports 0x%llx (want the refused 0x%llx, recorded as scanned)",
    (UINT)v.Claimed, v.Pa, BOARD_FLIP_AP_ADDR_PREV);

  t0 = kshim_mmio_trace_count();
  st = Flip(R.Dev, 0, BOARD_FLIP_AP_ADDR);
  LONG mst = kshim_mmio_find_write(VOP2_REG(RKG_DISP_MST_OFF_PORT0), 0, t0);
  LONG cfg = kshim_mmio_find_write(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), 0, t0);
  const KSHIM_MMIO_EVENT *em = mst >= 0 ? kshim_mmio_trace_at((ULONG)mst) : NULL;
  const KSHIM_MMIO_EVENT *ec = cfg >= 0 ? kshim_mmio_trace_at((ULONG)cfg) : NULL;
  KCHECK(st == STATUS_SUCCESS && em && em->Value == BOARD_FLIP_AP_ADDR && ec && ec->Value == CFG_DONE_PORT0 && mst < cfg && Disp->Flip.FlipReject == 1,
    "next flip: status 0x%08lx, ESMART2 MST write 0x%llx (want 0x%llx), then CFG_DONE write 0x%llx (want 0x%x), FlipReject %ld (want still 1)",
    st, em ? em->Value : 0ull, BOARD_FLIP_AP_ADDR, ec ? ec->Value : 0ull, CFG_DONE_PORT0, Disp->Flip.FlipReject);
  v = Vsync(R.Dev);
  KCHECK(v.Claimed && v.Pa == BOARD_FLIP_AP_ADDR && Disp->Src[0].ScanPa == BOARD_FLIP_AP_ADDR && Disp->Src[0].ScanRefused == 0,
    "frame start after the accepted flip: CRTC_VSYNC reports 0x%llx (want 0x%llx), source 0 ScanPa 0x%llx, ScanRefused %ld (want 0)",
    v.Pa, BOARD_FLIP_AP_ADDR, Disp->Src[0].ScanPa, Disp->Src[0].ScanRefused);
  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 2. 停止设备的显示清理 -----------------------------------------------------------------------------------------------
// 翻页之后停止设备：显示一段收掉叠加窗口记录、关中断、解映射并释放上下文（用例结束时 kshim 核对 0 泄漏）；之后到达的
// 翻页（系统在停止设备之后不该再调，这里核对防御）回 STATUS_NOT_IMPLEMENTED，一个寄存器都不写。
static VOID TestStopCleanup(VOID)
{
  KmdCaseBegin("disp-stop-cleanup");
  DISP_RIG R;
  DispRigUp(&R);
  NTSTATUS st = Flip(R.Dev, 0, BOARD_FLIP_AP_ADDR);
  (VOID)Vsync(R.Dev);
  ULONG mark = KmdLogMark();
  DispStop(&R);
  KCHECK(st == STATUS_SUCCESS && R.Dev->Disp == NULL && KmdLogFind(mark, "planes reset (stop)") != NULL,
    "StopDevice display part after a flip (status 0x%08lx): context released (Dev->Disp %p), 'planes reset (stop)' logged", st, R.Dev->Disp);
  ULONG t0 = kshim_mmio_trace_count();
  st = Flip(R.Dev, 0, BOARD_FLIP_AP_ADDR);
  KCHECK(st == STATUS_NOT_IMPLEMENTED && kshim_mmio_trace_count() == t0,
    "flip after stop: status 0x%08lx (want STATUS_NOT_IMPLEMENTED), %lu register access(es)", st, kshim_mmio_trace_count() - t0);
  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 2c. PD_ESMART 关着时停机路径不读写 ESMART1～3 的块 ---------------------------------------------------------------
// 停机的四个步骤（光标、叠加收尾、按快照写回、换回 ESMART2 后交还）都要经过 ESMART1～3 的窗口块。开域超时之后
// （PwrPdOff 为 1、SYS_STATUS0 的 bit15 仍为 1）这几个块不能读也不能写：读关着的块会使整机停止响应。以下五例按判定、
// 开着、没超时、停机与回归各核一次。开发板正常的 SYS_STATUS0 是 0x00001002（disp_board.h），加 bit15 是 0x00009002。
#define ESMART_WIN_FIRST VOP2_REG(0x1A00u)   // ESMART1 的块；ESMART1～3 共 0x600 字节，到 0x2000 之前
#define ESMART_WIN_END   VOP2_REG(0x2000u)
#define ESMART_PD_OFF    0x00009002u         // 开发板实测 0x00001002 加 SYS_STATUS0 的 bit15（PD_ESMART 关着）

// 从 From 起落在 [Lo, Hi) 的访问笔数。Write 为 TRUE 只数写；FALSE 只数读（kshim 对读也记轨迹）。
static ULONG AccessInRange(ULONG64 Lo, ULONG64 Hi, BOOLEAN Write, ULONG From)
{
  ULONG n = 0;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write == Write && e->Pa >= Lo && e->Pa < Hi) n++;
  }
  return n;
}

// 用例 A：PwrPdOff 为 1、PD_ESMART 关着。三个 Esmart 窗口回 TRUE；ESMART0（没有电源域）与 CLUSTER2（另一个域的窗口）回
// FALSE；跳过只计一次原因行。
static VOID TestEsmartDownDecide(VOID)
{
  KmdCaseBegin("disp-esmart-down-decide");
  DISP_RIG R;
  DispRigUp(&R);
  PRKG_DISP Disp = R.Disp;
  InterlockedExchange(&Disp->Pwr.PwrPdOff, 1);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), ESMART_PD_OFF);
  ULONG mark = KmdLogMark();
  BOOLEAN w1 = RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_ESMART1, "selftest");
  BOOLEAN w2 = RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_ESMART2, "selftest");
  BOOLEAN w3 = RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_ESMART3, "selftest");
  BOOLEAN e0 = RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_ESMART0, "selftest");
  BOOLEAN c2 = RkgDispPwrEsmartDown(Disp, RKG_DISP_WIN_CLUSTER2, "selftest");
  const char *why = KmdLogFind(mark, "is in PD_ESMART, which is off");
  KCHECK(w1 && w2 && w3 && !e0 && !c2 && Disp->Pwr.PwrWinSkips == 3 && why != NULL,
    "PwrPdOff 1, SYS_STATUS0 0x%08x: window 3 %u, 8 %u, 9 %u (want 1), esmart0 (2) %u and cluster2 (6) %u (want 0), %ld "
    "skip(s) (want 3), the reason is logged once%s%s", ESMART_PD_OFF, (UINT)w1, (UINT)w2, (UINT)w3, (UINT)e0, (UINT)c2,
    Disp->Pwr.PwrWinSkips, why ? ": " : " but no line found", why ? why : "");
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 B：PwrPdOff 为 1，但 PD_ESMART 开着（开发板实测的 0x00001002）：窗口 8 回 FALSE，块照常访问。
static VOID TestEsmartPowerOn(VOID)
{
  KmdCaseBegin("disp-esmart-down-but-on");
  DISP_RIG R;
  DispRigUp(&R);
  InterlockedExchange(&R.Disp->Pwr.PwrPdOff, 1);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  BOOLEAN w8 = RkgDispPwrEsmartDown(R.Disp, RKG_DISP_WIN_ESMART2, "selftest");
  KCHECK(!w8 && R.Disp->Pwr.PwrWinSkips == 0,
    "PwrPdOff 1, SYS_STATUS0 0x%08x (bit15 0): window 8 %u (want 0), %ld skip(s) (want 0)", BOARD_SYS_STATUS0, (UINT)w8,
    R.Disp->Pwr.PwrWinSkips);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 C：PwrPdOff 为 0（没有开域超时）：窗口 8 回 FALSE，且一个寄存器都不读。
static VOID TestEsmartNoTimeout(VOID)
{
  KmdCaseBegin("disp-esmart-down-no-timeout");
  DISP_RIG R;
  DispRigUp(&R);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), ESMART_PD_OFF);
  ULONG t0 = kshim_mmio_trace_count();
  BOOLEAN w8 = RkgDispPwrEsmartDown(R.Disp, RKG_DISP_WIN_ESMART2, "selftest");
  KCHECK(!w8 && kshim_mmio_trace_count() == t0,
    "PwrPdOff 0, SYS_STATUS0 0x%08x: window 8 %u (want 0), %lu register access(es) (want 0)", ESMART_PD_OFF, (UINT)w8,
    kshim_mmio_trace_count() - t0);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 D：停机的整条路径。PwrPdOff 为 1、PD_ESMART 关着，停设备再开一次域（RkgDispPwrPdOn）时 ESMART 的轮询超时
// （虚拟 MMIO 不会因为写 SYS_PD_CTRL 把 bit15 清掉），光标、叠加、写回与交还四步都跳过：0x1A00～0x2000 之间没有读也没有
// 写，写一行说明第一个口没有交回，上下文正常释放。
static VOID TestEsmartStop(VOID)
{
  KmdCaseBegin("disp-esmart-down-stop");
  DISP_RIG R;
  DispRigUp(&R);
  PRKG_DISP Disp = R.Disp;
  Disp->Pwr.PwrComp = 0;                                   // 报告了显示组件：停设备那一步才会再开一次域
  InterlockedExchange(&Disp->Pwr.PwrPdOff, 1);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), ESMART_PD_OFF);
  ULONG mark = KmdLogMark();
  ULONG t0 = kshim_mmio_trace_count();
  DispStop(&R);
  ULONG wr = AccessInRange(ESMART_WIN_FIRST, ESMART_WIN_END, TRUE, t0);
  ULONG rd = AccessInRange(ESMART_WIN_FIRST, ESMART_WIN_END, FALSE, t0);
  const char *timeout = KmdLogFind(mark, "1 poll timeout(s)");
  const char *skip = KmdLogFind(mark, "port 0 is not handed back");
  KCHECK(wr == 0 && rd == 0 && skip != NULL && timeout != NULL && R.Dev->Disp == NULL,
    "stop with PD_ESMART off (SYS_STATUS0 0x%08x, PwrPdOff 1): %lu write(s) and %lu read(s) in 0x%llx..0x%llx (want 0), "
    "esmart power-on timeout logged %u, 'port 0 is not handed back' logged %u, context released %u", ESMART_PD_OFF, wr, rd,
    ESMART_WIN_FIRST, ESMART_WIN_END, (UINT)(timeout != NULL), (UINT)(skip != NULL), (UINT)(R.Dev->Disp == NULL));
  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 2b. 目标 2 的 VP0 中断使能按镜像收敛 -------------------------------------------------------------------------------
// 目标 2（DP）的 VP0 的帧开始（场）使能只有一处判据：镜像的 RkgDispCalcIrqRearmPorts 含目标 2 的那一位。以下六例
// 按写入方与交错点各核对一次：ControlInterrupt、翻页/DPC 的 RkgDispIrqVp0OnDemand，以及"硬件停在屏蔽"、"保持位与
// 行标志 1 单独打开 VP0"、"目标 2 停了"、"系统关掉 CRTC_VSYNC"几种镜像。写入都应在 KSHIM_DIRQL（中断同步）里。
#define VP0_EN_OPEN 0x00200020u   // FS_FIELD 的使能写值（写使能在高 16 位）
#define VP0_EN_MASK 0x00200000u   // FS_FIELD 的屏蔽写值

static VOID Vp0OnDemandAtDispatch(PVOID P) { RkgDispIrqVp0OnDemand((PRKG_DISP)P); }

// 目标 2 的公共准备：装置默认不置 IrqConnected（RkgDispMpoRecSync 直接调例程），这里置上以便经装置的
// FakeSynchronizeExecution 进 KSHIM_DIRQL；再置 PortMask 与 DpAppliedValid（目标 2 在出帧）。
static VOID Vp0RigUp(DISP_RIG *R)
{
  DispRigUp(R);
  R->Dev->IrqConnected = TRUE;
  R->Disp->PortMask |= RKG_DISP_TGT_BIT_DP;
  R->Disp->DpTgt.DpAppliedValid = 1;
  g_Vp0IntEnIrql = 0;
}

// 用例 A：镜像里有目标 2、硬件停在屏蔽。系统再开一次 CRTC_VSYNC 时同步例程必须把 VP0 打开：
// 先清 pending（0x00200020），再写使能（0x00200020），这一笔在中断同步里。
static VOID TestVp0StopMasked(VOID)
{
  KmdCaseBegin("disp-vp0-stop-masked");
  DISP_RIG R;
  Vp0RigUp(&R);
  (VOID)InterlockedOr((volatile LONG *)&R.Disp->Irq.IrqEnable, (LONG)RKG_DISP_TGT_BIT_DP);
  kshim_mmio_poke32(VP0_INT_EN_PA, VP0_EN_MASK);
  ULONG t0 = kshim_mmio_trace_count();
  NTSTATUS st = RkgDispControlInterrupt(R.Dev, DXGK_INTERRUPT_CRTC_VSYNC, TRUE);
  const KSHIM_MMIO_EVENT *clr = LastEventOf(VP0_INT_CLR_PA, t0);
  const KSHIM_MMIO_EVENT *en = LastEventOf(VP0_INT_EN_PA, t0);
  ULONG irql = g_Vp0IntEnIrql;
  KCHECK(NT_SUCCESS(st) && clr && clr->Value == VP0_EN_OPEN && en && en->Value == VP0_EN_OPEN && irql == KSHIM_DIRQL,
    "vp0 masked while the mirror wants it: ControlInterrupt(on) status 0x%08lx, INT_CLR %s 0x%08llx (want 0x%08x), "
    "last INT_EN 0x%08llx (want 0x%08x), write IRQL %lu (want %lu)", st, clr ? "written" : "not written",
    clr ? clr->Value : 0ull, VP0_EN_OPEN, en ? en->Value : 0ull, VP0_EN_OPEN, irql, (ULONG)KSHIM_DIRQL);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 B：同样的屏蔽状态，由 DISPATCH 的 RkgDispIrqVp0OnDemand（翻页与 DPC 的写入方）收敛：最后一笔为使能值。
static VOID TestVp0FlipConverges(VOID)
{
  KmdCaseBegin("disp-vp0-flip-converges");
  DISP_RIG R;
  Vp0RigUp(&R);
  (VOID)InterlockedOr((volatile LONG *)&R.Disp->Irq.IrqEnable, (LONG)RKG_DISP_TGT_BIT_DP);
  kshim_mmio_poke32(VP0_INT_EN_PA, VP0_EN_MASK);
  ULONG t0 = kshim_mmio_trace_count();
  kshim_run_at_irql(DISPATCH_LEVEL, Vp0OnDemandAtDispatch, R.Disp);
  const KSHIM_MMIO_EVENT *en = LastEventOf(VP0_INT_EN_PA, t0);
  ULONG irql = g_Vp0IntEnIrql;
  KCHECK(en && en->Value == VP0_EN_OPEN && irql == KSHIM_DIRQL,
    "vp0 masked, RkgDispIrqVp0OnDemand at DISPATCH: last INT_EN 0x%08llx (want 0x%08x), write IRQL %lu (want %lu)",
    en ? en->Value : 0ull, VP0_EN_OPEN, irql, (ULONG)KSHIM_DIRQL);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 C：镜像 = 硬件翻转队列保持位 + 目标 2（0x84，FS_FIELD 关）。RkgDispCalcIrqRearmPorts(0x84) = 0x5 含目标 2，
// VP0 应保持打开：一笔屏蔽都不写（旧判据按 FS_FIELD 关着会写屏蔽）。
static VOID TestVp0HoldBit(VOID)
{
  KmdCaseBegin("disp-vp0-hold-bit");
  DISP_RIG R;
  Vp0RigUp(&R);
  (VOID)InterlockedExchange((volatile LONG *)&R.Disp->Irq.IrqEnable,
                            (LONG)(RKG_DISP_IRQ_HWFQ_HOLD | RKG_DISP_TGT_BIT_DP));
  kshim_mmio_poke32(VP0_INT_EN_PA, VP0_EN_OPEN);
  ULONG t0 = kshim_mmio_trace_count();
  kshim_run_at_irql(DISPATCH_LEVEL, Vp0OnDemandAtDispatch, R.Disp);
  ULONG n = WritesOf(VP0_INT_EN_PA, t0);
  KCHECK(n == 0, "mirror 0x%02lx (hold bit and target 2, FS_FIELD off): %lu VP0 INT_EN write(s) (want 0, "
    "RkgDispCalcIrqRearmPorts(0x84) = 0x5 contains target 2)", (ULONG)R.Disp->Irq.IrqEnable, n);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 D：镜像 = 目标 2 的行标志 1 + 目标 2（0x404）。RkgDispCalcIrqRearmPorts(0x404) = 0x4 含目标 2，同样不屏蔽。
static VOID TestVp0LineFlag(VOID)
{
  KmdCaseBegin("disp-vp0-line-flag");
  DISP_RIG R;
  Vp0RigUp(&R);
  (VOID)InterlockedExchange((volatile LONG *)&R.Disp->Irq.IrqEnable,
                            (LONG)(RKG_DISP_IRQ_LINE1(RKG_DISP_TGT_DP) | RKG_DISP_TGT_BIT_DP));
  kshim_mmio_poke32(VP0_INT_EN_PA, VP0_EN_OPEN);
  ULONG t0 = kshim_mmio_trace_count();
  kshim_run_at_irql(DISPATCH_LEVEL, Vp0OnDemandAtDispatch, R.Disp);
  ULONG n = WritesOf(VP0_INT_EN_PA, t0);
  KCHECK(n == 0, "mirror 0x%02lx (line flag 1 of target 2 and target 2, FS_FIELD off): %lu VP0 INT_EN write(s) "
    "(want 0, RkgDispCalcIrqRearmPorts(0x404) = 0x4 contains target 2)", (ULONG)R.Disp->Irq.IrqEnable, n);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 E：目标 2 停了（DpAppliedValid = 0）：镜像的目标 2 位清掉，VP0 屏蔽，目标 2 的待报位一并丢弃。
static VOID TestVp0TargetStopped(VOID)
{
  KmdCaseBegin("disp-vp0-target-stopped");
  DISP_RIG R;
  Vp0RigUp(&R);
  (VOID)InterlockedOr((volatile LONG *)&R.Disp->Irq.IrqEnable, (LONG)RKG_DISP_TGT_BIT_DP);
  R.Disp->DpTgt.DpAppliedValid = 0;
  (VOID)InterlockedOr((volatile LONG *)&R.Disp->Irq.IsrPending, (LONG)RKG_DISP_PEND_TARGET2);
  kshim_mmio_poke32(VP0_INT_EN_PA, VP0_EN_OPEN);
  ULONG t0 = kshim_mmio_trace_count();
  kshim_run_at_irql(DISPATCH_LEVEL, Vp0OnDemandAtDispatch, R.Disp);
  const KSHIM_MMIO_EVENT *en = LastEventOf(VP0_INT_EN_PA, t0);
  ULONG pending = (ULONG)InterlockedCompareExchange((volatile LONG *)&R.Disp->Irq.IsrPending, 0, 0);
  ULONG mirror = (ULONG)InterlockedCompareExchange((volatile LONG *)&R.Disp->Irq.IrqEnable, 0, 0);
  KCHECK((mirror & RKG_DISP_TGT_BIT_DP) == 0u && en && en->Value == VP0_EN_MASK &&
    (pending & RKG_DISP_PEND_TARGET2) == 0u,
    "target 2 stopped: mirror 0x%02lx (want target 2 bit clear), last INT_EN 0x%08llx (want 0x%08x), IsrPending 0x%lx "
    "(want no bit 0x%x)", mirror, en ? en->Value : 0ull, VP0_EN_MASK, pending, RKG_DISP_PEND_TARGET2);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 用例 F：系统关掉 CRTC_VSYNC（镜像只剩目标 2）。RkgDispCalcIrqRearmPorts(0x04) = 0，VP0 屏蔽，写入在中断同步里。
static VOID TestVp0ControlOff(VOID)
{
  KmdCaseBegin("disp-vp0-control-off");
  DISP_RIG R;
  Vp0RigUp(&R);
  (VOID)InterlockedOr((volatile LONG *)&R.Disp->Irq.IrqEnable, (LONG)RKG_DISP_TGT_BIT_DP);
  ULONG t0 = kshim_mmio_trace_count();
  NTSTATUS st = RkgDispControlInterrupt(R.Dev, DXGK_INTERRUPT_CRTC_VSYNC, FALSE);
  const KSHIM_MMIO_EVENT *en = LastEventOf(VP0_INT_EN_PA, t0);
  ULONG irql = g_Vp0IntEnIrql;
  KCHECK(NT_SUCCESS(st) && en && en->Value == VP0_EN_MASK && irql == KSHIM_DIRQL,
    "ControlInterrupt(off) with target 2 in the mirror: status 0x%08lx, last INT_EN 0x%08llx (want 0x%08x), write IRQL %lu "
    "(want %lu)", st, en ? en->Value : 0ull, VP0_EN_MASK, irql, (ULONG)KSHIM_DIRQL);
  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 3. 叠加层的开与关 -------------------------------------------------------------------------------------------------
// 叠加层的表面：960×540、格式 21 的一块。这里经标准分配（影子表面）建，分配记录里有翻页核对要的宽、高、行距与格式。
static HANDLE OverlayAllocCreate(PGPU_DEVICE Dev)
{
  D3DKMDT_SHADOWSURFACEDATA sd;
  RtlZeroMemory(&sd, sizeof sd);
  sd.Width = BOARD_OVL_SRC_W;
  sd.Height = BOARD_OVL_SRC_H;
  sd.Format = (D3DDDIFORMAT)BOARD_FLIP_FORMAT;
  DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA g;
  RtlZeroMemory(&g, sizeof g);
  g.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
  g.pCreateShadowSurfaceData = &sd;
  UCHAR priv[256];
  NTSTATUS st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);   // 第一趟只回大小
  if (NT_SUCCESS(st) && g.AllocationPrivateDriverDataSize <= sizeof priv) {
    g.pAllocationPrivateDriverData = priv;
    st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  }
  DXGK_ALLOCATIONINFO ai;
  RtlZeroMemory(&ai, sizeof ai);
  if (NT_SUCCESS(st)) {
    ai.pPrivateDriverData = priv;
    ai.PrivateDriverDataSize = g.AllocationPrivateDriverDataSize;
    DXGKARG_CREATEALLOCATION ca;
    RtlZeroMemory(&ca, sizeof ca);
    ca.NumAllocations = 1;
    ca.pAllocationInfo = &ai;
    st = RkgDxgkCreateAllocation(Dev, &ca);
  }
  RKG_DISP_FLIP_ALLOC fa;
  NTSTATUS qs = RkgAllocQueryFlip(ai.hAllocation, Dev, &fa);
  KCHECK(NT_SUCCESS(st) && NT_SUCCESS(qs) && fa.Width == BOARD_OVL_SRC_W && fa.Height == BOARD_OVL_SRC_H && fa.Pitch == BOARD_OVL_PITCH &&
    fa.Format == BOARD_FLIP_FORMAT,
    "overlay surface (shadow surface %ux%u format %u): create status 0x%08lx, record status 0x%08lx, %lux%lu pitch %lu (want %u) format %lu",
    BOARD_OVL_SRC_W, BOARD_OVL_SRC_H, BOARD_FLIP_FORMAT, st, qs, (ULONG)fa.Width, (ULONG)fa.Height, (ULONG)fa.Pitch, BOARD_OVL_PITCH,
    (ULONG)fa.Format);
  return ai.hAllocation;
}

static VOID OverlayAllocDestroy(PGPU_DEVICE Dev, HANDLE h)
{
  DXGKARG_DESTROYALLOCATION d;
  RtlZeroMemory(&d, sizeof d);
  d.NumAllocations = 1;
  d.pAllocationList = &h;
  NTSTATUS st = RkgDxgkDestroyAllocation(Dev, &d);
  KCHECK(st == STATUS_SUCCESS, "DestroyAllocation(overlay surface %p): status 0x%08lx", h, st);
}

// 第 3 版设扫描地址的一次调用：两个平面，层 0 是桌面，层 1 是叠加层（几何与混合取 disp_board.h 里系统交来的那两个平面）
typedef struct {
  PGPU_DEVICE Dev;
  DXGK_MULTIPLANE_OVERLAY_PLANE3 Pl[2];
  DXGK_MULTIPLANE_OVERLAY_PLANE3 *Pp[2];
  DXGK_PRIMARYCONTEXTDATA Ctx[2];
  DXGK_PRIMARYCONTEXTDATA *Pc[2];
  DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 A;
  NTSTATUS St;
} MPO3_CALL;

static VOID SetRect4(RECT *r, LONG L, LONG T, LONG Rt, LONG B)
{
  r->left = L;
  r->top = T;
  r->right = Rt;
  r->bottom = B;
}

// 平面 i：层号、开关与编号。开着的平面带一份上下文（光圈段与段内地址），关着的平面不带。
static VOID Mpo3Plane(MPO3_CALL *c, ULONG i, UINT Layer, BOOLEAN On, ULONG64 PresentId, HANDLE hAlloc, ULONG64 Addr)
{
  DXGK_MULTIPLANE_OVERLAY_PLANE3 *p = &c->Pl[i];
  RtlZeroMemory(p, sizeof *p);
  p->LayerIndex = Layer;
  p->PresentId = PresentId;
  p->InputFlags.Enabled = On ? 1u : 0u;
  if (On) {
    RtlZeroMemory(&c->Ctx[i], sizeof c->Ctx[i]);
    c->Ctx[i].hAllocation = hAlloc;
    c->Ctx[i].SegmentId = (WORD)RKG_VOPMMU_SEG_APERTURE;
    c->Ctx[i].SegmentAddress.QuadPart = (LONGLONG)Addr;
    c->Pc[i] = &c->Ctx[i];
    p->ContextCount = 1;
    p->ppContextData = &c->Pc[i];
  }
  DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3 *a = &p->PlaneAttributes;
  a->Rotation = D3DDDI_ROTATION_IDENTITY;
  a->ColorSpaceType = D3DDDI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
  if (Layer == 0) {
    SetRect4(&a->SrcRect, 0, 0, (LONG)BOARD_FLIP_WIDTH, (LONG)BOARD_FLIP_HEIGHT);
    a->DstRect = a->SrcRect;
    a->ClipRect = a->SrcRect;
    a->Blend.Value = BOARD_DESK_BLEND;
  } else {
    SetRect4(&a->SrcRect, 0, 0, (LONG)BOARD_OVL_SRC_W, (LONG)BOARD_OVL_SRC_H);
    SetRect4(&a->DstRect, BOARD_OVL_DST_LEFT, BOARD_OVL_DST_TOP, BOARD_OVL_DST_RIGHT, BOARD_OVL_DST_BOTTOM);
    a->ClipRect = a->DstRect;
    a->Blend.Value = BOARD_OVL_BLEND;
  }
  c->Pp[i] = p;
}

static VOID Mpo3AtDirql(PVOID P)
{
  MPO3_CALL *c = (MPO3_CALL *)P;
  c->St = RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3(c->Dev, &c->A);
}

// 系统在中断同步里（DIRQL）交这一笔
static NTSTATUS Mpo3(MPO3_CALL *c, PGPU_DEVICE Dev)
{
  c->Dev = Dev;
  RtlZeroMemory(&c->A, sizeof c->A);
  c->A.VidPnSourceId = 0;
  c->A.PlaneCount = 2;
  c->A.ppPlanes = c->Pp;
  kshim_run_at_irql(KSHIM_DIRQL, Mpo3AtDirql, c);
  return c->St;
}

// 窗口寄存器的物理地址：Mst 为 TRUE 取扫描地址寄存器，否则取使能位所在的寄存器
static ULONG64 WinReg(uint32_t Win, BOOLEAN Mst)
{
  RKG_DISP_LAYER_WIN w;
  uint32_t mst = 0, ctrl = 0;
  if (RkgDispCalcLayerWindow(Win, &w) == 0u || RkgDispCalcMpoWinRegs(Win, &mst, &ctrl) == 0u) return 0;
  return VOP2_REG(w.Offset + (Mst ? mst : ctrl));
}

// 从 From 起最后一次写 Pa 的值；没写过回 FALSE
static BOOLEAN LastWrite(ULONG64 Pa, ULONG From, ULONG64 *Value)
{
  BOOLEAN found = FALSE;
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && e->Write && e->Pa == Pa) {
      *Value = e->Value;
      found = TRUE;
    }
  }
  return found;
}

// 从 From 起第一次写 (Pa, Val) 的轨迹序号；没有回 -1（定义在后面，调用点在前面，这里先声明）
static LONG WriteAt(ULONG64 Pa, ULONG64 Val, ULONG From);

// 板上 d3d11probe -dflip 的次序：一笔层 0 关、层 1 开（叠加窗口 CLUSTER3 打开），之后一笔层 0 开、层 1 关（CLUSTER3
// 关上）。每一笔的各层编号在下一次帧开始一起报出：关掉的层也要报它这一笔的编号，否则系统给这次翻页建的翻页项等不到
// 完成（板上表现为约 2 秒后按翻页队列超时进入超时恢复）。最后叠加层再开一次，停止设备时要把它关掉。
static VOID TestOverlayOnOff(VOID)
{
  KmdCaseBegin("disp-overlay-on-off");
  DISP_RIG R;
  DispRigUp(&R);
  PRKG_DISP Disp = R.Disp;
  HANDLE ov = OverlayAllocCreate(R.Dev);
  const ULONG64 ovMst = WinReg(RKG_DISP_WIN_CLUSTER3, TRUE);
  const ULONG64 ovCtrl = WinReg(RKG_DISP_WIN_CLUSTER3, FALSE);
  (VOID)Flip(R.Dev, 0, BOARD_FLIP_AP_ADDR);   // 桌面先上屏（第 1 版翻页）
  (VOID)Vsync(R.Dev);

  // 叠加层开：层 0 列着而关着，层 1 在光圈里的第二块上
  MPO3_CALL c;
  RtlZeroMemory(&c, sizeof c);
  Mpo3Plane(&c, 0, 0, FALSE, BOARD_MPO_DESK_OFF_ID, NULL, 0);
  Mpo3Plane(&c, 1, 1, TRUE, BOARD_MPO_OVL_ON_ID, ov, BOARD_FLIP_AP_ADDR_PREV);
  ULONG t0 = kshim_mmio_trace_count();
  ULONG mark = KmdLogMark();
  NTSTATUS st = Mpo3(&c, R.Dev);
  ULONG64 mst = 0, ctrl = 0;
  BOOLEAN wm = LastWrite(ovMst, t0, &mst);
  BOOLEAN wc = LastWrite(ovCtrl, t0, &ctrl);
  LONG cfg = WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, t0);
  ULONG open = RkgDispMpoOpenBits(Disp, 0);
  LONG win = Disp->Plane.MpoFlipWin[0][1];
  const char *why = KmdLogFind(mark, "refus");   // 走了拒绝路径时把原因行带进失败信息
  KCHECK(st == STATUS_SUCCESS && wm && mst == BOARD_FLIP_AP_ADDR_PREV && wc && (ctrl & RKG_DISP_LAYER_WIN_EN) != 0 && cfg >= 0 &&
    open == 1u && win == (LONG)RKG_DISP_WIN_CLUSTER3,
    "overlay on (layer 0 off id %llu, layer 1 on id %llu at 0x%llx): status 0x%08lx, CLUSTER3 MST write 0x%llx (written %u), "
    "ctrl write 0x%llx (written %u, want WIN_EN), CFG_DONE written %u, open layers 0x%lx (want 0x1), layer 1 window %ld (want %u)%s%s",
    BOARD_MPO_DESK_OFF_ID, BOARD_MPO_OVL_ON_ID, BOARD_FLIP_AP_ADDR_PREV, st, mst, (UINT)wm, ctrl, (UINT)wc, (UINT)(cfg >= 0), open, win,
    RKG_DISP_WIN_CLUSTER3, why ? "; log: " : "", why ? why : "");
  VSYNC_SEEN v = Vsync(R.Dev);
  KCHECK(v.Claimed && v.Mpo2 == 1 && v.Id[0] == BOARD_MPO_DESK_OFF_ID && v.Id[1] == BOARD_MPO_OVL_ON_ID,
    "frame start after overlay on: ISR claimed %u, %lu CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 for target 0 (want 1), layer 0 id %llu "
    "(want %llu), layer 1 id %llu (want %llu)", (UINT)v.Claimed, v.Mpo2, v.Id[0], BOARD_MPO_DESK_OFF_ID, v.Id[1], BOARD_MPO_OVL_ON_ID);

  // 叠加层关：层 0 回到桌面，层 1 列着而关着
  Mpo3Plane(&c, 0, 0, TRUE, BOARD_MPO_DESK_OFF_ID + 1, NULL, BOARD_FLIP_AP_ADDR);
  Mpo3Plane(&c, 1, 1, FALSE, BOARD_MPO_OVL_OFF_ID, NULL, 0);
  t0 = kshim_mmio_trace_count();
  st = Mpo3(&c, R.Dev);
  wc = LastWrite(ovCtrl, t0, &ctrl);
  ULONG64 desk = 0;
  BOOLEAN wd = LastWrite(VOP2_REG(RKG_DISP_MST_OFF_PORT0), t0, &desk);
  open = RkgDispMpoOpenBits(Disp, 0);
  KCHECK(st == STATUS_SUCCESS && wc && (ctrl & RKG_DISP_LAYER_WIN_EN) == 0 && open == 0u && (!wd || desk == BOARD_FLIP_AP_ADDR),
    "overlay off (layer 0 on id %llu, layer 1 off id %llu): status 0x%08lx, CLUSTER3 ctrl write 0x%llx (written %u, want WIN_EN clear), "
    "open layers 0x%lx (want 0), desktop MST 0x%llx (written %u)", BOARD_MPO_DESK_OFF_ID + 1, BOARD_MPO_OVL_OFF_ID, st, ctrl, (UINT)wc,
    open, desk, (UINT)wd);
  v = Vsync(R.Dev);
  KCHECK(v.Claimed && v.Mpo2 == 1 && v.Id[0] == BOARD_MPO_DESK_OFF_ID + 1 && v.Id[1] == BOARD_MPO_OVL_OFF_ID,
    "frame start after overlay off: %lu CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 for target 0 (want 1), layer 0 id %llu (want %llu), "
    "closed layer 1 id %llu (want %llu: the closed layer's present id must be reported with the same frame)", v.Mpo2, v.Id[0],
    BOARD_MPO_DESK_OFF_ID + 1, v.Id[1], BOARD_MPO_OVL_OFF_ID);

  // 叠加层再开一次，之后停止设备：显示一段关掉 CLUSTER3
  Mpo3Plane(&c, 0, 0, FALSE, BOARD_MPO_DESK_OFF_ID + 2, NULL, 0);
  Mpo3Plane(&c, 1, 1, TRUE, BOARD_MPO_OVL_OFF_ID + 1, ov, BOARD_FLIP_AP_ADDR_PREV);
  st = Mpo3(&c, R.Dev);
  (VOID)Vsync(R.Dev);
  open = RkgDispMpoOpenBits(Disp, 0);
  t0 = kshim_mmio_trace_count();
  mark = KmdLogMark();
  DispStop(&R);
  wc = LastWrite(ovCtrl, t0, &ctrl);
  KCHECK(st == STATUS_SUCCESS && open == 1u && wc && (ctrl & RKG_DISP_LAYER_WIN_EN) == 0 && KmdLogFind(mark, "planes reset (stop)") != NULL,
    "StopDevice with the overlay open (reopen status 0x%08lx, open layers 0x%lx): CLUSTER3 ctrl write 0x%llx (written %u, want WIN_EN "
    "clear), 'planes reset (stop)' logged", st, open, ctrl, (UINT)wc);
  OverlayAllocDestroy(R.Dev, ov);
  DispRigDown(&R);
  KmdCaseEnd();
}

// 0xE0E DISP_PORTS 的两个口结论与翻转队列合计：在一份真建起来的显示上下文上写下结论、再按出参拷回来。
// 两个口的原值都取自开发板实测：目标 0 = 接收端 PX27U Wave（EDID 0xFC 描述符）、首选 3840x2160 clk 594000
// （4400x2250）；目标 1 = Linkr 1080P60、1920x1080 clk 148500（2200x1125）。翻转队列的合计用设想值（每层计数在
// DPC 里由真实翻页累计），只为核对七项相加与层数。
static VOID TestPortStates (VOID)
{
  DISP_RIG            R;
  rkgpu_disp_ports_out Out;
  RKG_DISP_EDID_MODE   Mode;

  KmdCaseBegin("disp-port-states");
  DispRigUp(&R);

  // 两口都接着显示器；目标 0 的 EDID 报 PX27U Wave，首选 3840x2160@60（开发板实测 594000 khz / 4400x2250）。
  InterlockedExchange((volatile LONG *)&R.Disp->Tgt[RKG_DISP_PORT0].Connected, 1);
  InterlockedExchange((volatile LONG *)&R.Disp->Tgt[RKG_DISP_PORT1].Connected, 1);
  R.Disp->Tgt[RKG_DISP_PORT0].EdidInfoValid = 1;
  memcpy(R.Disp->Tgt[RKG_DISP_PORT0].EdidInfo.MonitorName, "PX27U Wave", sizeof("PX27U Wave"));
  RtlZeroMemory(&Mode, sizeof(Mode));
  Mode.ClockKhz = 594000u;
  Mode.HDisplay = 3840u;
  Mode.VDisplay = 2160u;
  Mode.HTotal = 4400u;
  Mode.VTotal = 2250u;
  Mode.Preferred = 1u;
  R.Disp->Tgt[RKG_DISP_PORT0].EdidModes[0] = Mode;
  R.Disp->Tgt[RKG_DISP_PORT0].EdidModeCount = 1;
  // 第一个口沿用固件时序（开发板实测 3840x2160 clk 594000，4400x2250）。
  R.Disp->Port0.Port0Applied.ClockKhz = 594000u;
  R.Disp->Port0.Port0Applied.HDisplay = 3840u;
  R.Disp->Port0.Port0Applied.VDisplay = 2160u;
  R.Disp->Port0.Port0Applied.HTotal = 4400u;
  R.Disp->Port0.Port0Applied.VTotal = 2250u;
  R.Disp->Port0.Port0AppliedValid = 1;

  // 第二个口接上按 1080p60 点亮（开发板实测）：EDID 报 Linkr 1080P60，首选 1920x1080@60（148500 khz / 2200x1125），
  // 生效模式同一条，VP1 在出时序（RkgDispVpLit 看 VpEntry 的 ST_VP，结论里的"扫描正常"取它）。
  R.Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid = 1;
  memcpy(R.Disp->Tgt[RKG_DISP_PORT1].EdidInfo.MonitorName, "Linkr 1080P60", sizeof("Linkr 1080P60"));
  RtlZeroMemory(&Mode, sizeof(Mode));
  Mode.ClockKhz = 148500u;
  Mode.HDisplay = 1920u;
  Mode.VDisplay = 1080u;
  Mode.HTotal = 2200u;
  Mode.VTotal = 1125u;
  Mode.Preferred = 1u;
  R.Disp->Tgt[RKG_DISP_PORT1].EdidModes[0] = Mode;
  R.Disp->Tgt[RKG_DISP_PORT1].EdidModeCount = 1;
  R.Disp->Port1.Port1Applied.ClockKhz = 148500u;
  R.Disp->Port1.Port1Applied.HDisplay = 1920u;
  R.Disp->Port1.Port1Applied.VDisplay = 1080u;
  R.Disp->Port1.Port1Applied.HTotal = 2200u;
  R.Disp->Port1.Port1Applied.VTotal = 1125u;
  R.Disp->Port1.Port1AppliedValid = 1;
  R.Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;

  // 两行就绪结论：目标 0 用时 16 ms、目标 1 用时 24 ms（一帧左右）。声明队列并写入一份合计。
  RkgDispPortReadyNote(R.Disp, RKG_DISP_PORT0, TRUE, GpuNow100ns() - 160000ull, RKGPU_DISP_READY_STEP_APPLY, NULL);
  RkgDispPortReadyNote(R.Disp, RKG_DISP_PORT1, TRUE, GpuNow100ns() - 240000ull, RKGPU_DISP_READY_STEP_APPLY, NULL);
  R.Dev->Hwfq.Declared = 1;
  R.Disp->Hwfq.Src[0].Queued[0] = 3;
  R.Disp->Hwfq.Layer[0][0].Shown = 5;
  R.Disp->Hwfq.Src[0].Late[0] = 1;
  R.Disp->Hwfq.Src[0].OsLate[0] = 2;
  R.Disp->Hwfq.Cancelled[0][0] = 1;
  R.Disp->Hwfq.Flushed[0][0] = 4;
  RkgDispPortsStateFill(R.Disp, &Out);

  KCHECK(Out.size == sizeof(Out) && Out.version == 1u && Out.port_count == 2u,
         "0xE0E out: size %lu (want %lu), version %lu, ports %lu", (ULONG)Out.size, (ULONG)sizeof(Out),
         (ULONG)Out.version, (ULONG)Out.port_count);
  KCHECK((Out.Port[0].Flags & (RKGPU_DISP_PORTS_FLAG_VALID | RKGPU_DISP_PORTS_FLAG_READY |
                               RKGPU_DISP_PORTS_FLAG_SCAN_OK | RKGPU_DISP_PORTS_FLAG_CONNECTED |
                               RKGPU_DISP_PORTS_FLAG_EDID)) ==
           (RKGPU_DISP_PORTS_FLAG_VALID | RKGPU_DISP_PORTS_FLAG_READY | RKGPU_DISP_PORTS_FLAG_SCAN_OK |
            RKGPU_DISP_PORTS_FLAG_CONNECTED | RKGPU_DISP_PORTS_FLAG_EDID) &&
         (Out.Port[0].Flags & RKGPU_DISP_PORTS_FLAG_CONNECTED) != 0,
         "port 0 flags 0x%lx (want valid/ready/scan/connected/edid)", (ULONG)Out.Port[0].Flags);
  KCHECK(Out.Port[0].ElapsedMs == 16u && Out.Port[0].AgeMs != RKGPU_DISP_PORTS_AGE_NONE &&
           strcmp(Out.Port[0].Receiver, "PX27U Wave") == 0 && Out.Port[0].PreferredW == 3840u &&
           Out.Port[0].PreferredH == 2160u && Out.Port[0].PreferredHz == 60u && Out.Port[0].CommittedW == 3840u &&
           Out.Port[0].CommittedH == 2160u && Out.Port[0].CommittedHz == 60u,
         "port 0: %lu ms, age %lu, receiver %s, preferred %lux%lu@%lu, committed %lux%lu@%lu",
         (ULONG)Out.Port[0].ElapsedMs, (ULONG)Out.Port[0].AgeMs, Out.Port[0].Receiver,
         (ULONG)Out.Port[0].PreferredW, (ULONG)Out.Port[0].PreferredH, (ULONG)Out.Port[0].PreferredHz,
         (ULONG)Out.Port[0].CommittedW, (ULONG)Out.Port[0].CommittedH, (ULONG)Out.Port[0].CommittedHz);
  KCHECK((Out.Port[1].Flags & (RKGPU_DISP_PORTS_FLAG_VALID | RKGPU_DISP_PORTS_FLAG_READY |
                               RKGPU_DISP_PORTS_FLAG_SCAN_OK | RKGPU_DISP_PORTS_FLAG_CONNECTED |
                               RKGPU_DISP_PORTS_FLAG_EDID)) ==
           (RKGPU_DISP_PORTS_FLAG_VALID | RKGPU_DISP_PORTS_FLAG_READY | RKGPU_DISP_PORTS_FLAG_SCAN_OK |
            RKGPU_DISP_PORTS_FLAG_CONNECTED | RKGPU_DISP_PORTS_FLAG_EDID),
         "port 1 flags 0x%lx (want valid/ready/scan/connected/edid)", (ULONG)Out.Port[1].Flags);
  KCHECK(Out.Port[1].ElapsedMs == 24u && Out.Port[1].AgeMs != RKGPU_DISP_PORTS_AGE_NONE &&
           strcmp(Out.Port[1].Receiver, "Linkr 1080P60") == 0 && Out.Port[1].PreferredW == 1920u &&
           Out.Port[1].PreferredH == 1080u && Out.Port[1].PreferredHz == 60u && Out.Port[1].CommittedW == 1920u &&
           Out.Port[1].CommittedH == 1080u && Out.Port[1].CommittedHz == 60u,
         "port 1: %lu ms, age %lu, receiver %s, preferred %lux%lu@%lu, committed %lux%lu@%lu",
         (ULONG)Out.Port[1].ElapsedMs, (ULONG)Out.Port[1].AgeMs, Out.Port[1].Receiver,
         (ULONG)Out.Port[1].PreferredW, (ULONG)Out.Port[1].PreferredH, (ULONG)Out.Port[1].PreferredHz,
         (ULONG)Out.Port[1].CommittedW, (ULONG)Out.Port[1].CommittedH, (ULONG)Out.Port[1].CommittedHz);
  KCHECK(Out.hwfq_queued == 3u && Out.hwfq_shown == 5u && Out.hwfq_late == 1u && Out.hwfq_cancelled == 1u &&
           Out.hwfq_flushed == 4u && Out.hwfq_os_late == 2u && Out.hwfq_layers == 1u,
         "hwfq totals: queued %lu, shown %lu, late %lu, cancelled %lu, flushed %lu, os late %lu, layers %lu",
         (ULONG)Out.hwfq_queued, (ULONG)Out.hwfq_shown, (ULONG)Out.hwfq_late, (ULONG)Out.hwfq_cancelled,
         (ULONG)Out.hwfq_flushed, (ULONG)Out.hwfq_os_late, (ULONG)Out.hwfq_layers);

  // 未就绪的一行覆盖上一行：停在 apply，原因原样读出，READY 位清掉。
  RkgDispPortReadyNote(R.Disp, RKG_DISP_PORT0, FALSE, GpuNow100ns() - 410000ull, RKGPU_DISP_READY_STEP_APPLY,
                       "the requested mode was not applied (back to the old mode)");
  RkgDispPortsStateFill(R.Disp, &Out);
  KCHECK((Out.Port[0].Flags & RKGPU_DISP_PORTS_FLAG_VALID) != 0 &&
           (Out.Port[0].Flags & RKGPU_DISP_PORTS_FLAG_READY) == 0 && Out.Port[0].Step == RKGPU_DISP_READY_STEP_APPLY &&
           Out.Port[0].ElapsedMs == 41u &&
           strcmp(Out.Port[0].Reason, "the requested mode was not applied (back to the old mode)") == 0,
         "port 0 not ready: flags 0x%lx, step %lu, %lu ms, reason \"%s\"", (ULONG)Out.Port[0].Flags,
         (ULONG)Out.Port[0].Step, (ULONG)Out.Port[0].ElapsedMs, Out.Port[0].Reason);

  // 没有显示上下文：只回块头，口记录与合计为 0。
  RkgDispPortsStateFill(NULL, &Out);
  KCHECK(Out.size == sizeof(Out) && Out.port_count == 2u && Out.hwfq_layers == 0u &&
           Out.Port[0].AgeMs == RKGPU_DISP_PORTS_AGE_NONE && Out.Port[1].AgeMs == RKGPU_DISP_PORTS_AGE_NONE,
         "no display context: header only, both ports age 0x%lx", (ULONG)Out.Port[0].AgeMs);

  DispRigDown(&R);
  KmdCaseEnd();
}

// 停止路径两段等待的两侧：第二个口点亮后的关输出与停止设备。用生产入口跑：
//   * RkgDispPort1Off（旧路径，一段）与 RkgDispPort1Mute + RkgDispStop + 190 ms 虚拟时间 + RkgDispPort1OffFinish
//     （停止设备的三次调用）各跑一次，按 MMIO 轨迹逐笔比较完整的写入序列（PA 与值）与终态。RkgDispStop 也在两段
//     之间跑：第一个口预置成已在固件地址，它的写回/交还只读，轨迹里的写入因此都是第二个口的；第二段若把 link off
//     之前的写入（光标解绑、叠加窗口、Gamma 事件）提前做，序列就与旧路径对不上。190 ms 是开发板实测的第一个口写回
//     窗口（48486.553013 到 48486.743140，含 100 ms 扰码稳定）；第二段的 Settle 因此不再等。
//   * RkgDispHdmiQpAvmuteSetBegin / Settle 只过 10 ms，核对 Settle 补足到 50 ms，不是 10 + 50。
//   * RkgDispDestroy 跑一次完整停止，核对 avmute 已写入、从写入到上下文释放不短于 50 ms。
// 终态（Port1AppliedValid、Tgt[1].Connected、GammaPortPending）在旧路径与两段的比较里核对。
// 全程用 kshim 的虚拟时钟与 MMIO 轨迹，与真实时间无关，同一用例每次相同。

#define PORT1_HDMI_PKT_CONTROL0 (RkgDispPortHw[RKG_DISP_PORT1].HdmiPa + RKG_DISP_HDMIQP_PKT_CONTROL0)

typedef struct {
  ULONG64 Pa;
  ULONG64 Value;
} STOP_WRITE;

static ULONG CollectStopWrites(ULONG From, STOP_WRITE *Out, ULONG Max)
{
  ULONG N = 0;
  ULONG I;

  for (I = From; I < kshim_mmio_trace_count() && N < Max; I++) {
    const KSHIM_MMIO_EVENT *E = kshim_mmio_trace_at(I);
    if (E != NULL && E->Write) {
      Out[N].Pa = E->Pa;
      Out[N].Value = E->Value;
      N++;
    }
  }
  return N;
}

static BOOLEAN SameStopWrites(const STOP_WRITE *A, ULONG NA, const STOP_WRITE *B, ULONG NB)
{
  ULONG I;

  if (NA != NB) {
    return FALSE;
  }
  for (I = 0; I < NA; I++) {
    if (A[I].Pa != B[I].Pa || A[I].Value != B[I].Value) {
      return FALSE;
    }
  }
  return TRUE;
}

// 点亮过的第二个口：VP 时序已写、DSP_CTRL 已带待机位（停止时 StandbyBefore 为真，不再等回执），HDMI1 窗口登记为
// 全 0（CMU_STATUS 的三路时钟都开着，avmute 写入不被跳过）。第一个口沿用 DispRigUp 的 1080p 提交。
// 另把第一个口的扫描地址预置成 FwScanPa：RkgDispStop 的写回与交还因此只读不写，两条路径的轨迹里只剩第二个口的
// 写入，"两段之间也跑 RkgDispStop"时仍逐笔可比。第二个口的光标图层按真实场景记成已绑（窗口 ESMART1；混合器偏移取
// RKG_DISP_CURSOR_ALPHA_OFF，只求撤回有一张确定的写表），撤回时写窗口与混合器 Alpha——旧路径里它排在 link off
// 之后，提前做就会被轨迹比出来。
static VOID Port1RigUp(DISP_RIG *R)
{
  PRKG_DISP Disp;
  RKG_DISP_CURSOR_LAYER *L;

  DispRigUp(R);
  Disp = R->Disp;
  Disp->Port1.Port1AppliedValid = 1;
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;
  // VSI 在发：停止时先写一笔记 "关厂商信息帧"，它必须排在 avmute 写入之前（旧路径的次序）。
  Disp->InfoFrame.VsiState[RKG_DISP_PORT1] = RKG_DISP_VSI_STATE_3D;
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP1)), RKG_DISP_VOP2_VP_STANDBY);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_MST_OFF_PORT0), (ULONG)BOARD_FW_SCAN_PA);
  L = &Disp->Pointer.CursorLayer[RKG_DISP_PORT1];
  L->Bound = 1;
  L->Ctrl1Saved = 1;
  L->Ctrl1Old = 0;
  L->AlphaOff = RKG_DISP_CURSOR_ALPHA_OFF;
  (VOID)kshim_mmio_add("hdmi1", RkgDispPortHw[RKG_DISP_PORT1].HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN, NULL, NULL, NULL);
}

// 从 From 起最后一次写 Pa 的轨迹项
static const KSHIM_MMIO_EVENT *LastWriteOf(ULONG64 Pa, ULONG From)
{
  const KSHIM_MMIO_EVENT *Last = NULL;
  ULONG I;

  for (I = From; I < kshim_mmio_trace_count(); I++) {
    const KSHIM_MMIO_EVENT *E = kshim_mmio_trace_at(I);
    if (E != NULL && E->Write && E->Pa == Pa) {
      Last = E;
    }
  }
  return Last;
}

static VOID TestStopWaitOverlap(VOID)
{
  STOP_WRITE Old[256];
  STOP_WRITE New[256];
  ULONG      OldN;
  ULONG      NewN;
  ULONG      OldApplied;
  ULONG      OldConnected;
  ULONG      OldGamma;
  LARGE_INTEGER Interval;

  KmdCaseBegin("stop waits: the two phases write in the old order and only the wait overlaps the port 0 write back");

  // 旧路径：RkgDispPort1Off 一次做完（avmute 写入 + 50 ms + 其余步骤）。
  {
    DISP_RIG R;
    Port1RigUp(&R);
    ULONG From = kshim_mmio_trace_count();
    RkgDispPort1Off(R.Disp, TRUE);
    OldN = CollectStopWrites(From, Old, 256);
    OldApplied = R.Disp->Port1.Port1AppliedValid;
    OldConnected = R.Disp->Tgt[RKG_DISP_PORT1].Connected;
    OldGamma = R.Disp->Color.GammaPortPending[RKG_DISP_PORT1];
    DispRigDown(&R);
  }

  kshim_mmio_reset();

  // 停止设备的三次调用：第一段（Mute）按原次序写入 avmute 为止；RkgDispStop 做第一个口的写回（这里只读，见
  // Port1RigUp）与交还；190 ms 的写回窗口由虚拟时钟推进代表；第二段（Finish）结算余下的时间，再从 link off 起做完
  // 其余步骤（叠加窗口与 Gamma 表也在它末尾，与旧路径同一相对时刻）。
  {
    DISP_RIG R;
    Port1RigUp(&R);
    PRKG_DISP Disp = R.Disp;
    ULONG From = kshim_mmio_trace_count();
    ULONG Mark = KmdLogMark();
    ULONG64 TA;
    ULONG64 BeforeFinish;
    ULONG64 AfterFinish;
    const KSHIM_MMIO_EVENT *Write;
    BOOLEAN Wrote = RkgDispPort1Mute(Disp);

    Write = LastWriteOf(PORT1_HDMI_PKT_CONTROL0, From);
    TA = (Write != NULL) ? Write->Time : 0;
    RkgDispStop(R.Dev);
    Interval.QuadPart = -1900000ll;                 // 开发板实测 48486.553013 -> 48486.743140
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
    BeforeFinish = KeQueryInterruptTime();
    RkgDispPort1OffFinish(Disp, TRUE);
    AfterFinish = KeQueryInterruptTime();
    NewN = CollectStopWrites(From, New, 256);

    KCHECK(Wrote && Write != NULL && AfterFinish - TA >= 1900000ull && AfterFinish == BeforeFinish,
           "two-phase stop: avmute written (pending %u), 190 ms of virtual time between the write and the settle, "
           "then Finish waited %llu us (want 0)", (UINT)Disp->InfoFrame.HdmiAvmutePending[RKG_DISP_PORT1],
           (unsigned long long)(AfterFinish - BeforeFinish) / 10ull);
    KCHECK(KmdLogFind(Mark, "avmute set (pktsched_pkt_control0 = 1 + gcp_tx_en), waited 0 of 50 ms") != NULL,
           "the port 1 avmute settle logged 0 of 50 ms after the 190 ms overlap");
    KCHECK(SameStopWrites(Old, OldN, New, NewN),
           "the Mute+RkgDispStop+Finish writes are the same %lu write(s) in the same order as RkgDispPort1Off", OldN);
    KCHECK(Disp->Port1.Port1AppliedValid == OldApplied && Disp->Tgt[RKG_DISP_PORT1].Connected == OldConnected &&
           Disp->Color.GammaPortPending[RKG_DISP_PORT1] == OldGamma,
           "terminal state as the old path: Port1AppliedValid %lu, Tgt[1].Connected %lu, GammaPortPending %lu",
           (ULONG)Disp->Port1.Port1AppliedValid, (ULONG)Disp->Tgt[RKG_DISP_PORT1].Connected,
           (ULONG)Disp->Color.GammaPortPending[RKG_DISP_PORT1]);
    DispRigDown(&R);
  }

  kshim_mmio_reset();

  // 只过 10 ms：Settle 补足到 50 ms（不是 10 + 50），之后再调一次是空操作。
  {
    DISP_RIG R;
    Port1RigUp(&R);
    PRKG_DISP Disp = R.Disp;
    ULONG Mark = KmdLogMark();
    ULONG64 T0 = KeQueryInterruptTime();
    ULONG64 T1;
    ULONG64 T2;
    BOOLEAN Wrote = RkgDispHdmiQpAvmuteSetBegin(Disp, RKG_DISP_PORT1);

    Interval.QuadPart = -100000ll;
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
    RkgDispHdmiQpAvmuteSetSettle(Disp, RKG_DISP_PORT1);
    T1 = KeQueryInterruptTime();
    RkgDispHdmiQpAvmuteSetSettle(Disp, RKG_DISP_PORT1);
    T2 = KeQueryInterruptTime();
    KCHECK(Wrote && T1 - T0 == 500000ull && T2 == T1,
           "10 ms after the avmute write: Settle waits the remaining 40 ms (total %llu us), a second Settle is a no-op",
           (unsigned long long)(T1 - T0) / 10ull);
    KCHECK(KmdLogFind(Mark, "waited 40 of 50 ms") != NULL, "the settle logged 40 of 50 ms after 10 ms elapsed");
    DispRigDown(&R);
  }

  kshim_mmio_reset();

  // RkgDispDestroy：avmute 在第一个口的停设备动作之前写入，Settle 在第一个口做完之后结算，总时长不短于 50 ms。
  {
    DISP_RIG R;
    Port1RigUp(&R);
    ULONG From = kshim_mmio_trace_count();
    ULONG Mark = KmdLogMark();
    ULONG64 C0 = KeQueryInterruptTime();
    ULONG64 C1;
    const KSHIM_MMIO_EVENT *Write;

    RkgVopMmuSetReady(0);
    RkgDispDestroy(R.Dev);
    C1 = KeQueryInterruptTime();
    Write = LastWriteOf(PORT1_HDMI_PKT_CONTROL0, From);
    KCHECK(R.Dev->Disp == NULL && Write != NULL && C1 - Write->Time >= 500000ull && C1 - C0 >= 500000ull,
           "RkgDispDestroy with port 1 lit: context released, avmute written, total from the write %llu us (want at "
           "least 50 ms)", (unsigned long long)(C1 - ((Write != NULL) ? Write->Time : C1)) / 10ull);
    KCHECK(KmdLogFind(Mark, "port 1 off: link off, layer closed, vp restored") != NULL &&
           KmdLogFind(Mark, "avmute set (pktsched_pkt_control0 = 1 + gcp_tx_en), waited") != NULL,
           "RkgDispDestroy logged the port 1 off line and the avmute settle line");
    DispRigDown(&R);
  }

  KmdCaseEnd();
}

// ---- 硬件翻转队列的清空（dispout_hwfq.c 的 RkgDispHwfqFlush）与整卡复位显示一段的次序（dispout_core.c 的 RkgDispTdrReset） ----
// 开发板上复位那一刻队列按规范为空（系统先释放翻页日志缓冲），有条目的清空造不出来，清空语义与先后在这里证。
// 计数的起点取开发板实测的两行统计行（整卡复位前 1.7 s，源 0）：
//   layer 0: immediate 397, queued 3, replayed 3, … cancelled 0, shown 400, logged cancelled 0, late 1, os late 154, dropped 0, flushed 0
//   layer 1: immediate 601, queued 239, replayed 239, … cancelled 0, shown 840, logged cancelled 0, late 0, os late 399, dropped 0, flushed 0
// 队列里的项是设想值：层 1 两笔、层 0 一笔（开发板上两层都在用），再一笔同时翻两层的复杂项。
static VOID HwfqBoardCounters(PRKG_DISP Disp)
{
  RKG_DISP_HWFQ_SOURCE *Q = &Disp->Hwfq.Src[0];
  Q->Immediate[0] = 397; Q->Queued[0] = 3; Q->Replayed[0] = 3; Q->Late[0] = 1; Q->OsLate[0] = 154;
  Q->Immediate[1] = 601; Q->Queued[1] = 239; Q->Replayed[1] = 239; Q->Late[1] = 0; Q->OsLate[1] = 399;
  Disp->Hwfq.Layer[0][0].Shown = 400;
  Disp->Hwfq.Layer[0][1].Shown = 840;
  Disp->Hwfq.Flushed[0][0] = 0;
  Disp->Hwfq.Flushed[0][1] = 0;
}

// 往源 0 的队列尾加一项：Mask 是参与的层，各层编号从 Id 起依次加 1。
static VOID HwfqPush(PRKG_DISP Disp, uint32_t Mask, ULONG64 Id)
{
  RKG_DISP_HWFQ_SOURCE *Q = &Disp->Hwfq.Src[0];
  RKG_HWFQ_ITEM        *It = &Q->Item[Q->Count];

  RtlZeroMemory(It, sizeof *It);
  It->LayerMask = Mask;
  It->Complex = (Mask & (Mask - 1u)) != 0u;
  It->TargetFlipTime = 1000000ull + Id;
  for (ULONG L = 0; L < RKG_HWFQ_LAYERS; L++) {
    if ((Mask & (1u << L)) != 0u) It->PresentId[L] = Id++;
  }
  Q->Count++;
}

// 有条目时清空：Count 归 0，flushed 按层逐项累加（gpudiag ports 的合计 0xE0E 读的就是它），这一处第一次写一行；
// 同一处再清掉项只计数、不再写行；空队列什么也不写；另一处（tdr restart）第一次清掉项写它自己的一行。
static VOID TestHwfqFlushOnce(VOID)
{
  DISP_RIG             R;
  rkgpu_disp_ports_out Out;
  ULONG                Mark;

  KmdCaseBegin("hwfq-flush-once");
  DispRigUp(&R);
  R.Dev->Hwfq.Declared = 1;
  HwfqBoardCounters(R.Disp);
  HwfqPush(R.Disp, 1u << 1, 240);
  HwfqPush(R.Disp, 1u << 0, 4);
  HwfqPush(R.Disp, 1u << 1, 241);

  Mark = KmdLogMark();
  RkgDispHwfqFlush(R.Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESET);
  KCHECK(R.Disp->Hwfq.Src[0].Count == 0 && R.Disp->Hwfq.Flushed[0][0] == 1 && R.Disp->Hwfq.Flushed[0][1] == 2,
         "tdr reset flush of 3 entries (layer 1 two, layer 0 one): Count %ld (want 0), flushed layer 0 %ld (want 1), layer 1 %ld (want 2)",
         R.Disp->Hwfq.Src[0].Count, R.Disp->Hwfq.Flushed[0][0], R.Disp->Hwfq.Flushed[0][1]);
  KCHECK(KmdLogCount(Mark, "disp.hwfq: source all queue flushed (tdr reset): 3 entries dropped, 0 logged cancelled") == 1 &&
           KmdLogCount(Mark, "queue flushed") == 1,
         "one flush line with 3 entries dropped, 0 logged cancelled (tdr reset drops without a log entry): %lu line(s) in all",
         KmdLogCount(Mark, "queue flushed"));
  RkgDispPortsStateFill(R.Disp, &Out);
  KCHECK(Out.hwfq_flushed == 3u && Out.hwfq_queued == 242u,
         "0xE0E totals after the flush: flushed %lu (want 3, the entries of the flush line), queued %lu (want 3 + 239)",
         (ULONG)Out.hwfq_flushed, (ULONG)Out.hwfq_queued);

  // 第二次复位又清掉两项（一项同时翻层 0 与层 1）：不写行，只计数。flushed 按层计，这一次多 3，而项数是 2。
  HwfqPush(R.Disp, 1u << 1, 242);
  HwfqPush(R.Disp, (1u << 0) | (1u << 1), 5);
  Mark = KmdLogMark();
  RkgDispHwfqFlush(R.Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESET);
  KCHECK(R.Disp->Hwfq.Src[0].Count == 0 && R.Disp->Hwfq.Flushed[0][0] == 2 && R.Disp->Hwfq.Flushed[0][1] == 4 &&
           KmdLogCount(Mark, "queue flushed") == 0,
         "second tdr reset flush of 2 entries (one of them on layers 0 and 1): Count %ld, flushed layer 0 %ld (want 2), "
         "layer 1 %ld (want 4), %lu flush line(s) (want 0: counted only)",
         R.Disp->Hwfq.Src[0].Count, R.Disp->Hwfq.Flushed[0][0], R.Disp->Hwfq.Flushed[0][1], KmdLogCount(Mark, "queue flushed"));

  // 空队列：两处都什么也不写，计数不变。
  Mark = KmdLogMark();
  RkgDispHwfqFlush(R.Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESET);
  RkgDispHwfqFlush(R.Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESTART);
  KCHECK(KmdLogCount(Mark, "queue flushed") == 0 && R.Disp->Hwfq.Flushed[0][0] == 2 && R.Disp->Hwfq.Flushed[0][1] == 4,
         "empty queue: %lu flush line(s) (want 0), flushed %ld / %ld unchanged", KmdLogCount(Mark, "queue flushed"),
         R.Disp->Hwfq.Flushed[0][0], R.Disp->Hwfq.Flushed[0][1]);

  // 另一处第一次清掉项：写它自己的一行（每处一位）。
  HwfqPush(R.Disp, 1u << 1, 243);
  Mark = KmdLogMark();
  RkgDispHwfqFlush(R.Disp, RKG_HWFQ_FLUSH_ALL, FALSE, RKG_DISP_HWFQ_FLUSH_TDR_RESTART);
  KCHECK(KmdLogCount(Mark, "disp.hwfq: source all queue flushed (tdr restart): 1 entries dropped, 0 logged cancelled") == 1 &&
           R.Disp->Hwfq.Flushed[0][1] == 5,
         "first tdr restart flush writes its own line: %lu line(s), flushed layer 1 %ld (want 5)",
         KmdLogCount(Mark, "queue flushed (tdr restart)"), R.Disp->Hwfq.Flushed[0][1]);

  DispRigDown(&R);
  KmdCaseEnd();
}

// 整卡复位显示一段的次序：ResetFromTimeout 经 dispout_core.c 的门面 RkgDispTdrReset 先在中断同步里清空队列，再关叠加
// 窗口与扫描光圈的窗口（门面的注释写了原因：清空之后帧开始中断没有可回放的项，不会重开已关的窗口）。按日志行号比先后，同时核对清空之后队列为空；
// RestartFromTimeout 面对空队列不写清空行。主机上引擎 READY 而硬件不在，复位核心只做簿记（同 test_kmd_sched.c）。
static VOID TestTdrResetDisplayOrder(VOID)
{
  DISP_RIG R;
  ULONG    Mark, Flush, Planes, Stop;
  NTSTATUS St;

  KmdCaseBegin("tdr-reset-display-order");
  DispRigUp(&R);
  InterlockedExchange(&RkgEng(R.Dev)->State, RKGPU_ENGINE_READY);
  R.Dev->Hwfq.Declared = 1;
  HwfqBoardCounters(R.Disp);
  HwfqPush(R.Disp, 1u << 1, 240);
  HwfqPush(R.Disp, 1u << 1, 241);

  Mark = KmdLogMark();
  St = RkgDxgkResetFromTimeout(R.Dev);
  Flush = KmdLogLine(Mark, "disp.hwfq: source all queue flushed (tdr reset): 2 entries dropped");
  Planes = KmdLogLine(Mark, "disp.mpo: planes reset (tdr reset)");
  Stop = KmdLogLine(Mark, "disp.tdr: scanout stop (tdr reset)");
  KCHECK(St == STATUS_SUCCESS && R.Disp->Hwfq.Src[0].Count == 0 && R.Disp->Hwfq.Flushed[0][1] == 2,
         "ResetFromTimeout: status 0x%08lx, queue Count %ld (want 0), flushed layer 1 %ld (want 2)", St,
         R.Disp->Hwfq.Src[0].Count, R.Disp->Hwfq.Flushed[0][1]);
  KCHECK(Flush != KMD_LOG_NOT_FOUND && Planes != KMD_LOG_NOT_FOUND && Stop != KMD_LOG_NOT_FOUND && Flush < Planes &&
           Planes < Stop,
         "reset display step order: flush line %lu, overlay planes reset line %lu, scanout stop line %lu "
         "(want flush < planes < scanout stop; 0x%lx = not found)", Flush, Planes, Stop, KMD_LOG_NOT_FOUND);
  if (Flush == KMD_LOG_NOT_FOUND || Planes == KMD_LOG_NOT_FOUND || Stop == KMD_LOG_NOT_FOUND) KmdLogDump(Mark, 40);

  Mark = KmdLogMark();
  St = RkgDxgkRestartFromTimeout(R.Dev);
  KCHECK(St == STATUS_SUCCESS && KmdLogCount(Mark, "queue flushed") == 0 && RkgEng(R.Dev)->Tdr.Active == 0,
         "RestartFromTimeout after the reset: status 0x%08lx, %lu flush line(s) (want 0: the queue is already empty), "
         "Tdr.Active %ld", St, KmdLogCount(Mark, "queue flushed"), RkgEng(R.Dev)->Tdr.Active);

  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 可变刷新率链路能力查询（RkgDispUpdateMonitorLinkInfo）：缺省（未设/1）与写 0 时的能力位与日志原因 ----
// 输入取开发板实测的两份 EDID 基本块（128 字节，与 test/hosttest_vrr.c 逐字节相同）：
//   * Linkr 1080P60（丝印 HDMI 1，1.3、特征字节 0x0A、范围 30-75 Hz、标志 0x00）；
//   * Pixio PX27U Wave（DP/HDMI 均报 1.3、特征字节 0x2A、范围 48-160 Hz、标志 0x00）；
//   * 以及把 Pixio 基本块改为 EDID 1.4 + 连续频率位 1 + 范围标志 0x01（只给范围）的变体，用于核对 DP 链路
//     在满足全部前提时由缺省开关报告 VariableRefresh（0x800）、写 0 时清除。
static const UCHAR g_VrrEdidPixioBlock0[128] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x43, 0x0F, 0x00, 0x27, 0x00, 0x00, 0x00, 0x00,
    0x16, 0x22, 0x01, 0x03, 0x80, 0x3C, 0x21, 0x78, 0x2A, 0x64, 0xC8, 0xAC, 0x50, 0x45, 0xA4, 0x25,
    0x09, 0x4F, 0x4F, 0xAD, 0xCF, 0x00, 0x81, 0x80, 0x95, 0x00, 0xB3, 0x00, 0xD1, 0xC0, 0x71, 0x4F,
    0xA9, 0xC0, 0xB3, 0x3C, 0xD1, 0xFC, 0x08, 0xE8, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58,
    0x8A, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40,
    0x58, 0x2C, 0x45, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x00, 0x00, 0x00, 0xFD, 0x00, 0x30,
    0xA0, 0x6C, 0xFF, 0x95, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xFC,
    0x00, 0x50, 0x58, 0x32, 0x37, 0x55, 0x20, 0x57, 0x61, 0x76, 0x65, 0x0A, 0x20, 0x20, 0x02, 0x69,
};

static const UCHAR g_VrrEdidLinkrBlock0[128] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x48, 0x98, 0x04, 0x04, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x23, 0x01, 0x03, 0x80, 0x3C, 0x22, 0x78, 0x0A, 0x0D, 0xC9, 0xA0, 0x57, 0x47, 0x98, 0x27,
    0x12, 0x48, 0x4C, 0x21, 0x08, 0x00, 0x81, 0x00, 0x95, 0x00, 0xA9, 0xC0, 0xA9, 0x40, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C,
    0x45, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20,
    0x6E, 0x28, 0x55, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x4C,
    0x69, 0x6E, 0x6B, 0x72, 0x20, 0x31, 0x30, 0x38, 0x30, 0x50, 0x36, 0x30, 0x00, 0x00, 0x00, 0xFD,
    0x00, 0x1E, 0x4B, 0x16, 0x55, 0x11, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xC7,
};

static VOID TestVrrLinkInfoCaps(VOID)
{
  DISP_RIG                       R;
  DRIVER_OBJECT                  Driver;
  UNICODE_STRING                 SvcPath;
  DXGKARG_UPDATEMONITORLINKINFO  Arg;
  UCHAR                          DpVrrEdid[128];
  ULONG                          Sum = 0;
  ULONG                          Mark;
  NTSTATUS                       St;
  static const WCHAR             kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

  KmdCaseBegin("vrr: UpdateMonitorLinkInfo under default (absent/1) vs 0");
  memset(&Driver, 0, sizeof(Driver));
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&Driver, &SvcPath);

  DispRigUp(&R);
  R.Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) |
                     RKG_DISP_PORT_BIT(RKG_DISP_TGT_DP);
  R.Disp->FirstPortModeset = 1;
  R.Disp->DpTgt.Dp.CapsValid = TRUE;
  R.Disp->DpTgt.Dp.Caps.MsaTimingParIgnored = 1u;

  // 从 Pixio 基本块造一份 EDID 1.4 连续频率 + 只给范围（48-160 Hz），重算校验和
  RtlCopyMemory(DpVrrEdid, g_VrrEdidPixioBlock0, sizeof(DpVrrEdid));
  DpVrrEdid[19] = 4u;
  DpVrrEdid[24] |= 0x01u;
  DpVrrEdid[90 + 10] = 0x01u;   // 第 3 个描述符（偏移 54 + 36 = 90）是 0xFD 范围描述符
  DpVrrEdid[127] = 0u;
  for (ULONG i = 0; i < 127; i++) Sum += DpVrrEdid[i];
  DpVrrEdid[127] = (UCHAR)((256u - (Sum & 0xFFu)) & 0xFFu);

  // 1. 开关未设（缺省 1）：DP 目标满足全部前提时报告 VariableRefresh（0x800）
  KmdRegEnable(TRUE);
  RkgVrrReadSwitch(&SvcPath);
  RtlCopyMemory(R.Disp->Tgt[RKG_DISP_TGT_DP].Edid, DpVrrEdid, sizeof(DpVrrEdid));
  R.Disp->Tgt[RKG_DISP_TGT_DP].EdidLen = sizeof(DpVrrEdid);
  R.Disp->Tgt[RKG_DISP_TGT_DP].EdidValid = 1;
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_TGT_DP;
  Mark = KmdLogMark();
  St = RkgDispUpdateMonitorLinkInfo(R.Dev, &Arg);
  KCHECK(NT_SUCCESS(St) &&
         (Arg.MonitorLinkInfo.Capabilities.Value & RKG_DISP_MLINK_CAP_VARIABLE_REFRESH) != 0 &&
         R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Capable == 1u &&
         R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Reason == RKG_VRR_REASON_OK,
    "DP target with EDID 1.4 limits-only under absent Vrr (default 1): status 0x%08lx, caps 0x%lx (want bit 0x%x), "
    "capable %u reason %u", (ULONG)St, (ULONG)Arg.MonitorLinkInfo.Capabilities.Value, RKG_DISP_MLINK_CAP_VARIABLE_REFRESH,
    R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Capable, R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Reason);
  KCHECK(KmdLogFind(Mark, "disp.vrr: target 2 variable refresh capable: ok") != NULL,
    "DP capable decision line logged under default Vrr");

  // 2. 开关显式写 1：与缺省一致
  KmdRegSetDword(KMD_REG_PARAMETERS, L"Vrr", 1);
  RkgVrrReadSwitch(&SvcPath);
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_TGT_DP;
  St = RkgDispUpdateMonitorLinkInfo(R.Dev, &Arg);
  KCHECK(NT_SUCCESS(St) && (Arg.MonitorLinkInfo.Capabilities.Value & RKG_DISP_MLINK_CAP_VARIABLE_REFRESH) != 0,
    "DP target with Vrr=1: status 0x%08lx, caps 0x%lx (want bit 0x%x)", (ULONG)St,
    (ULONG)Arg.MonitorLinkInfo.Capabilities.Value, RKG_DISP_MLINK_CAP_VARIABLE_REFRESH);

  // 3. 缺省下真实 Pixio EDID（1.3、不声明 Adaptive-Sync）：不报 VariableRefresh，如实写出 edid below 1.4
  RtlCopyMemory(R.Disp->Tgt[RKG_DISP_TGT_DP].Edid, g_VrrEdidPixioBlock0, sizeof(g_VrrEdidPixioBlock0));
  R.Disp->Tgt[RKG_DISP_TGT_DP].EdidLen = sizeof(g_VrrEdidPixioBlock0);
  R.Disp->Tgt[RKG_DISP_TGT_DP].EdidValid = 1;
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_TGT_DP;
  Mark = KmdLogMark();
  St = RkgDispUpdateMonitorLinkInfo(R.Dev, &Arg);
  KCHECK(NT_SUCCESS(St) &&
         (Arg.MonitorLinkInfo.Capabilities.Value & RKG_DISP_MLINK_CAP_VARIABLE_REFRESH) == 0 &&
         R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Capable == 0u &&
         R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Reason == RKG_VRR_REASON_EDID_BELOW_1_4 &&
         KmdLogFind(Mark, "disp.vrr: target 2 variable refresh not capable: edid below 1.4") != NULL,
    "DP target with board Pixio EDID under Vrr=1: status 0x%08lx, caps 0x%lx, reason %u (want edid below 1.4)",
    (ULONG)St, (ULONG)Arg.MonitorLinkInfo.Capabilities.Value, R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Reason);

  // 4. 缺省下 HDMI 目标 0（真实 Linkr EDID）：不报 VariableRefresh，如实写出 hdmi vrr not implemented
  RtlCopyMemory(R.Disp->Tgt[RKG_DISP_PORT0].Edid, g_VrrEdidLinkrBlock0, sizeof(g_VrrEdidLinkrBlock0));
  R.Disp->Tgt[RKG_DISP_PORT0].EdidLen = sizeof(g_VrrEdidLinkrBlock0);
  R.Disp->Tgt[RKG_DISP_PORT0].EdidValid = 1;
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_PORT0;
  Mark = KmdLogMark();
  St = RkgDispUpdateMonitorLinkInfo(R.Dev, &Arg);
  KCHECK(NT_SUCCESS(St) &&
         (Arg.MonitorLinkInfo.Capabilities.Value & RKG_DISP_MLINK_CAP_VARIABLE_REFRESH) == 0 &&
         R.Disp->Tgt[RKG_DISP_PORT0].VrrCaps.Capable == 0u &&
         R.Disp->Tgt[RKG_DISP_PORT0].VrrCaps.Reason == RKG_VRR_REASON_HDMI &&
         KmdLogFind(Mark, "disp.vrr: target 0 variable refresh not capable: hdmi vrr not implemented") != NULL,
    "HDMI target 0 with board Linkr EDID under Vrr=1: status 0x%08lx, caps 0x%lx, reason %u (want hdmi)",
    (ULONG)St, (ULONG)Arg.MonitorLinkInfo.Capabilities.Value, R.Disp->Tgt[RKG_DISP_PORT0].VrrCaps.Reason);

  // 5. 开关写 0：即使 DP 目标有 EDID 1.4 limits-only + MSA ignore，也不报 VariableRefresh（switch off）
  KmdRegSetDword(KMD_REG_PARAMETERS, L"Vrr", 0);
  RkgVrrReadSwitch(&SvcPath);
  RtlCopyMemory(R.Disp->Tgt[RKG_DISP_TGT_DP].Edid, DpVrrEdid, sizeof(DpVrrEdid));
  R.Disp->Tgt[RKG_DISP_TGT_DP].EdidLen = sizeof(DpVrrEdid);
  R.Disp->Tgt[RKG_DISP_TGT_DP].EdidValid = 1;
  RtlZeroMemory(&Arg, sizeof(Arg));
  Arg.VideoPresentTargetId = RKG_DISP_TGT_DP;
  Mark = KmdLogMark();
  St = RkgDispUpdateMonitorLinkInfo(R.Dev, &Arg);
  KCHECK(NT_SUCCESS(St) &&
         (Arg.MonitorLinkInfo.Capabilities.Value & RKG_DISP_MLINK_CAP_VARIABLE_REFRESH) == 0 &&
         R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Capable == 0u &&
         R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Reason == RKG_VRR_REASON_SWITCH_OFF &&
         KmdLogCount(Mark, "disp.vrr: target 2") == 0,
    "DP target with Vrr=0: status 0x%08lx, caps 0x%lx, reason %u (want switch off and no target log)",
    (ULONG)St, (ULONG)Arg.MonitorLinkInfo.Capabilities.Value, R.Disp->Tgt[RKG_DISP_TGT_DP].VrrCaps.Reason);

  // 恢复默认开关态
  KmdRegEnable(FALSE);
  RkgVrrReadSwitch(&SvcPath);
  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 显示控制器电源组件状态机（dispout_pwr.c + qai.c + rtpm_hub.c）--------------------------------------------------
// 核对缺省配置与显式开启（DisplayRtpm = 1、VideoRtpm = 1）时的建表合表、F0 <-> F1 进出、
// 与超时恢复（ResetFromTimeout / ResetHold）、适配器 D0/D3 推迟路径及停止设备（StopDevice）的交错。
static DRIVER_OBJECT g_DispPwrDrv;
static volatile LONG g_DispActiveCalls;
static volatile LONG g_DispIdleCalls;
static volatile LONG g_DispCompleteCalls;
static UINT          g_DispLastCompleteComp;
static BOOLEAN       g_DispActiveTriggersF0;
static PGPU_DEVICE   g_DispActiveDev;
static BOOLEAN       g_DispActiveNest;   // 1 = 正在 FakeDispActive 里就地跑 F0 的工作项（外层的 Ensure 持着 PwrLock）

static VOID APIENTRY CALLBACK FakeDispActive(IN_CONST_HANDLE hAdapter, UINT ComponentIndex)
{
  UNREFERENCED_PARAMETER(hAdapter);
  InterlockedIncrement(&g_DispActiveCalls);
  if (g_DispActiveTriggersF0 && g_DispActiveDev != NULL) {
    // 模拟系统在 DxgkCbSetPowerComponentActive 里同步下发 F0 并跑完工作项：同时验证 PwrLock 与 Disp->Lock 无锁环。
    g_DispActiveNest = TRUE;
    (VOID)RkgDxgkSetPowerComponentFState(g_DispActiveDev, ComponentIndex, RKG_VID_RTPM_F0);
    (VOID)kshim_work_run_all();
    g_DispActiveNest = FALSE;
  }
}

static VOID APIENTRY CALLBACK FakeDispIdle(IN_CONST_HANDLE hAdapter, UINT ComponentIndex)
{
  UNREFERENCED_PARAMETER(hAdapter);
  UNREFERENCED_PARAMETER(ComponentIndex);
  InterlockedIncrement(&g_DispIdleCalls);
}

static PGPU_DEVICE   g_DispCbDev;        // 完成回调里核持锁的设备（NULL = 不核）

// "放锁之后才回调"：显示组件的完成回调运行时当前线程不得持有任何一把驱动锁（hub 的去重锁、CtlLock、视频与组件 0 的
//   运行时电源自旋锁，以及显示上下文的 Lock、PwrLock、PwrWorkLock）。持有时写出是哪一把。例外只有一处：FakeDispActive
//   就地跑工作项时，外层的 Ensure 按设计在 PwrLock 里调 Active（与 Idle 配对），kshim 把本应在系统工作线程上运行的工作项
//   放在同一个线程上跑，PwrLock 因此算在当前线程名下；这时只免 PwrLock，其余几把照查
static VOID DispCbNoLockHeld(UINT ComponentIndex)
{
  PGPU_DEVICE Dev = g_DispCbDev;
  PRKG_DISP   Disp;
  PCSTR       Held = NULL;

  if (Dev == NULL) {
    return;
  }
  Disp = Dev->Disp;
  if (kshim_lock_held_by_current(&Dev->RtpmHub.Lock)) {
    Held = "RtpmHub.Lock";
  } else if (kshim_lock_held_by_current(&Dev->CtlLock)) {
    Held = "CtlLock";
  } else if (kshim_lock_held_by_current(&Dev->Vid->RtpmLock)) {
    Held = "Vid.RtpmLock";
  } else if (kshim_lock_held_by_current(&Dev->GpuRtpmK.Lock)) {
    Held = "GpuRtpmK.Lock";
  } else if (Disp != NULL && kshim_lock_held_by_current(&Disp->Lock)) {
    Held = "Disp->Lock";
  } else if (Disp != NULL && !g_DispActiveNest && kshim_lock_held_by_current(&Disp->Pwr.PwrLock)) {
    Held = "Disp->PwrLock";
  } else if (Disp != NULL && kshim_lock_held_by_current(&Disp->Pwr.PwrWorkLock)) {
    Held = "Disp->PwrWorkLock";
  }
  KCHECK(Held == NULL, "display completion callback (component %u) runs with no driver lock held: %s held",
         ComponentIndex, (Held != NULL) ? Held : "none");
}

static VOID APIENTRY CALLBACK FakeDispCompleteFState(IN_CONST_HANDLE hAdapter, UINT ComponentIndex)
{
  UNREFERENCED_PARAMETER(hAdapter);
  DispCbNoLockHeld(ComponentIndex);
  g_DispLastCompleteComp = ComponentIndex;
  InterlockedIncrement(&g_DispCompleteCalls);
}

static VOID TestDispPwrStateMachine(VOID)
{
  DISP_RIG          R;
  UNICODE_STRING    SvcPath;
  PDRIVER_OBJECT    SavedDrv;
  ULONG             Comp;
  ULONG             Decide;
  ULONG             Mark;
  NTSTATUS          St;
  static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

  KmdCaseBegin("disp-pwr-state-machine");
  memset(&g_DispPwrDrv, 0, sizeof(g_DispPwrDrv));
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&g_DispPwrDrv, &SvcPath);

  g_DispActiveCalls = 0;
  g_DispIdleCalls = 0;
  g_DispCompleteCalls = 0;
  g_DispLastCompleteComp = 0xFFFFFFFFu;
  g_DispActiveTriggersF0 = FALSE;
  g_DispActiveDev = NULL;

  DispRigUp(&R);
  g_DispCbDev = R.Dev;
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_DispPwrDrv);
  R.Dev->Iface.DxgkCbSetPowerComponentActive = FakeDispActive;
  R.Dev->Iface.DxgkCbSetPowerComponentIdle = FakeDispIdle;
  R.Dev->Iface.DxgkCbCompleteFStateTransition = FakeDispCompleteFState;
  R.Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Enable = 1;

  // 1. 缺省状态（注册表无值：VideoRtpm 缺省 2，DisplayRtpm 缺省 0）及 DisplayRtpm = 1 配缺省 VideoRtpm = 2：
  //    驱动自管视频表不报给系统，显示组件不挂接；运行控制与引用入口不调出任何 PoFx 回调。
  KmdRegEnable(TRUE);
  R.Disp->Pwr.Rtpm = 0;
  RkgVidNodesSet(R.Dev);
  KCHECK(R.Dev->Vid->RtpmMode == RKG_VID_RTPM_MODE_DRIVER &&
           R.Dev->RtpmHub.DispComp == RKG_RTPM_INDEX_NONE &&
           R.Disp->Pwr.PwrComp == RKG_RTPM_INDEX_NONE && R.Dev->RtpmHub.Tab.Reported == 0u,
         "defaults (VideoRtpm absent->2, DisplayRtpm 0): mode %lu, dispComp 0x%lx, reported %lu",
         (ULONG)R.Dev->Vid->RtpmMode, (ULONG)R.Dev->RtpmHub.DispComp, (ULONG)R.Dev->RtpmHub.Tab.Reported);

  R.Disp->Pwr.Rtpm = 1;
  RkgVidNodesSet(R.Dev);
  KCHECK(R.Dev->Vid->RtpmMode == RKG_VID_RTPM_MODE_DRIVER &&
           R.Dev->RtpmHub.DispComp == RKG_RTPM_INDEX_NONE &&
           R.Disp->Pwr.PwrComp == RKG_RTPM_INDEX_NONE && R.Dev->RtpmHub.Tab.Reported == 0u,
         "DisplayRtpm 1 with default VideoRtpm 2 keeps video table internal: dispComp 0x%lx, reported %lu",
         (ULONG)R.Dev->RtpmHub.DispComp, (ULONG)R.Dev->RtpmHub.Tab.Reported);

  // 2. DisplayRtpm = 1 且 VideoRtpm = 1：显示组件接在视频组件表末尾；完整 F0 -> F1 -> F0 切换与域上电。
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRtpm", RKG_VID_RTPM_MODE_WDDM);
  R.Disp->Pwr.Rtpm = 1;
  RkgVidNodesSet(R.Dev);
  Comp = R.Disp->Pwr.PwrComp;
  KCHECK(Comp != RKG_RTPM_INDEX_NONE && Comp == R.Dev->RtpmHub.DispComp &&
           R.Dev->RtpmHub.Tab.Reported == R.Dev->RtpmHub.Tab.Count && R.Dev->RtpmHub.Tab.Reported >= 2u,
         "DisplayRtpm 1 + VideoRtpm 1 attaches display comp: comp %lu, reported %lu, count %lu",
         Comp, (ULONG)R.Dev->RtpmHub.Tab.Reported, (ULONG)R.Dev->RtpmHub.Tab.Count);

  // 第一个口在出帧：STARTED 先取一次活跃引用且不放掉
  R.Disp->FirstPortModeset = 0;
  R.Disp->Port0.Port0SnapClockKhz = 148500u;
  R.Disp->Tgt[RKG_DISP_PORT0].Connected = 1;
  R.Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  R.Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 1;
  R.Disp->DpTgt.DpAppliedValid = FALSE;
  RkgDispPwrControl(R.Dev, RKG_RTPM_CTL_STARTED);
  KCHECK(R.Disp->Pwr.PwrStarted == 1 && R.Disp->Pwr.PwrHeld == 1 && g_DispActiveCalls == 1 && g_DispIdleCalls == 0,
         "STARTED with port 0 lit: started %ld, held %ld, active %ld, idle %ld",
         R.Disp->Pwr.PwrStarted, R.Disp->Pwr.PwrHeld, g_DispActiveCalls, g_DispIdleCalls);

  // 全部输出关停：释放活跃引用
  R.Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 1;
  RkgDispPwrRelease(R.Dev, "port power off");
  KCHECK(R.Disp->Pwr.PwrHeld == 0 && g_DispIdleCalls == 1 && R.Disp->Pwr.PwrIdleCount == 1,
         "Release when all outputs off: held %ld, idle %ld, PwrIdleCount %ld",
         R.Disp->Pwr.PwrHeld, g_DispIdleCalls, R.Disp->Pwr.PwrIdleCount);

  // 系统下发 F1：工作项置 F1 并调完成回调
  St = RkgDxgkSetPowerComponentFState(R.Dev, Comp, RKG_VID_RTPM_F1);
  (VOID)kshim_work_run_all();
  KCHECK(NT_SUCCESS(St) && R.Disp->Pwr.PwrFApplied == (LONG)RKG_VID_RTPM_F1 && R.Disp->Pwr.PwrF1Count == 1 &&
           g_DispCompleteCalls == 1 && g_DispLastCompleteComp == Comp,
         "F0 -> F1 via DDI: status 0x%08lx, applied F%ld, f1 %ld, complete %ld (comp %u)",
         St, R.Disp->Pwr.PwrFApplied, R.Disp->Pwr.PwrF1Count, g_DispCompleteCalls, g_DispLastCompleteComp);

  // 模拟 Cluster 域已关，点亮前 Ensure 触发 Active -> F0 工作项开域并唤醒事件
  InterlockedExchange(&R.Disp->Pwr.PwrPdOff, 1);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_PD_CTRL), 0x0000007Cu);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  g_DispActiveTriggersF0 = TRUE;
  g_DispActiveDev = R.Dev;
  RkgDispPwrEnsure(R.Dev, "port power on");
  g_DispActiveTriggersF0 = FALSE;
  g_DispActiveDev = NULL;
  KCHECK(R.Disp->Pwr.PwrHeld == 1 && g_DispActiveCalls == 2 && R.Disp->Pwr.PwrFApplied == (LONG)RKG_VID_RTPM_F0 &&
           R.Disp->Pwr.PwrF0Count == 1 && g_DispCompleteCalls == 2 && R.Disp->Pwr.PwrWaitTimeouts == 0 &&
           R.Disp->Pwr.PwrPdOff == 0,
         "Ensure wakes F1 -> F0 and powers domains on: held %ld, active %ld, applied F%ld, f0 %ld, complete %ld, "
         "waitTimeouts %ld, PwrPdOff %ld",
         R.Disp->Pwr.PwrHeld, g_DispActiveCalls, R.Disp->Pwr.PwrFApplied, R.Disp->Pwr.PwrF0Count, g_DispCompleteCalls,
         R.Disp->Pwr.PwrWaitTimeouts, R.Disp->Pwr.PwrPdOff);

  // 3. 与超时恢复交错：ResetHold = 1 时不放引用；真正进入 ResetFromTimeout 且全部输出关着时释放引用，RestartFromTimeout 恢复状态
  InterlockedExchange(&R.Disp->Reset.ResetHold, 1);
  RkgDispPwrRelease(R.Dev, "tdr reset");
  KCHECK(R.Disp->Pwr.PwrHeld == 1 && g_DispIdleCalls == 1,
         "Release blocked while ResetHold=1: held %ld, idle %ld", R.Disp->Pwr.PwrHeld, g_DispIdleCalls);
  InterlockedExchange(&R.Disp->Reset.ResetHold, 0);
  InterlockedExchange(&RkgEng(R.Dev)->State, RKGPU_ENGINE_READY);
  St = RkgDxgkResetFromTimeout(R.Dev);
  KCHECK(NT_SUCCESS(St) && R.Disp->Pwr.PwrHeld == 0 && g_DispIdleCalls == 2,
         "ResetFromTimeout with all outputs off releases active ref: status 0x%08lx, held %ld, idle %ld",
         St, R.Disp->Pwr.PwrHeld, g_DispIdleCalls);
  St = RkgDxgkRestartFromTimeout(R.Dev);
  KCHECK(NT_SUCCESS(St) && RkgEng(R.Dev)->Tdr.Active == 0,
         "RestartFromTimeout clears Tdr.Active: status 0x%08lx, Tdr.Active %ld", St, RkgEng(R.Dev)->Tdr.Active);

  // 4. 适配器回 D0 电源 IRP 推迟与再进 D3 放弃：两条路径均不调 Active
  Decide = RkgDispPwrEnsureCtx(R.Dev, "power D0", RKG_DISP_PWR_CTX_POWER_IRP);
  KCHECK(Decide == RKG_DISP_PWR_ENSURE_DEFER && g_DispActiveCalls == 2 && R.Disp->Pwr.PwrHeld == 0,
         "power IRP with PwrHeld=0 defers light-up: decide %lu, active %ld, held %ld",
         Decide, g_DispActiveCalls, R.Disp->Pwr.PwrHeld);
  RkgDispPwrAdapterDown(R.Dev);
  Decide = RkgDispPwrEnsureCtx(R.Dev, "power D0", RKG_DISP_PWR_CTX_UP_WORK);
  KCHECK(Decide == RKG_DISP_PWR_ENSURE_DROP && g_DispActiveCalls == 2 && R.Disp->Pwr.PwrHeld == 0,
         "deferred light-up drops after adapter D3: decide %lu, active %ld, held %ld",
         Decide, g_DispActiveCalls, R.Disp->Pwr.PwrHeld);
  RkgDispPwrAdapterUp(R.Dev);

  // 5. 与停止设备交错：组件在 F1 且 PwrPdOff = 1 时停设备 -> 先开域再把记录复位回 F0，停止中到达的 F 状态请求同步完成不动硬件
  St = RkgDxgkSetPowerComponentFState(R.Dev, Comp, RKG_VID_RTPM_F1);
  (VOID)kshim_work_run_all();
  InterlockedExchange(&R.Disp->Pwr.PwrPdOff, 1);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_PD_CTRL), 0x0000007Cu);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  Mark = KmdLogMark();
  RkgDispPwrStopDevice(R.Dev);
  KCHECK(NT_SUCCESS(St) && R.Disp->Pwr.PwrStopping == 1 && R.Disp->Pwr.PwrPdOff == 0 &&
           R.Disp->Pwr.PwrFApplied == (LONG)RKG_VID_RTPM_F0 && R.Disp->Pwr.PwrWork == NULL &&
           KmdLogFind(Mark, "the F state record is set back to F0") != NULL &&
           KmdLogFind(Mark, "disp pwr counts:") != NULL,
         "StopDevice while in F1 + PwrPdOff=1: stopping %ld, PwrPdOff %ld, applied F%ld, work %p",
         R.Disp->Pwr.PwrStopping, R.Disp->Pwr.PwrPdOff, R.Disp->Pwr.PwrFApplied, (PVOID)R.Disp->Pwr.PwrWork);

  St = RkgDxgkSetPowerComponentFState(R.Dev, Comp, RKG_VID_RTPM_F1);
  KCHECK(NT_SUCCESS(St) && g_DispCompleteCalls == 4 && kshim_work_pending() == 0 &&
           R.Disp->Pwr.PwrFApplied == (LONG)RKG_VID_RTPM_F0,
         "F1 request during StopDevice completes synchronously without touching hardware: status 0x%08lx, complete %ld, "
         "work pending %lu, applied F%ld",
         St, g_DispCompleteCalls, kshim_work_pending(), R.Disp->Pwr.PwrFApplied);

  KmdRegEnable(FALSE);
  RkgSetDriverObject(SavedDrv);
  g_DispCbDev = NULL;
  DispRigDown(&R);

  kshim_mmio_reset();

  // 6. 未收到 STOPPED 而仍持有活跃引用时停设备：StopDevice 必须自动配对一次 Idle
  g_DispActiveCalls = 0;
  g_DispIdleCalls = 0;
  g_DispCompleteCalls = 0;
  DispRigUp(&R);
  g_DispCbDev = R.Dev;
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_DispPwrDrv);
  R.Dev->Iface.DxgkCbSetPowerComponentActive = FakeDispActive;
  R.Dev->Iface.DxgkCbSetPowerComponentIdle = FakeDispIdle;
  R.Dev->Iface.DxgkCbCompleteFStateTransition = FakeDispCompleteFState;
  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRtpm", RKG_VID_RTPM_MODE_WDDM);
  R.Disp->Pwr.Rtpm = 1;
  R.Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Enable = 1;
  RkgVidNodesSet(R.Dev);
  R.Disp->FirstPortModeset = 0;
  R.Disp->Port0.Port0SnapClockKhz = 148500u;
  R.Disp->Tgt[RKG_DISP_PORT0].Connected = 1;
  R.Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  R.Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 1;
  RkgDispPwrControl(R.Dev, RKG_RTPM_CTL_STARTED);
  RkgDispPwrStopDevice(R.Dev);
  KCHECK(R.Disp->Pwr.PwrHeld == 0 && g_DispActiveCalls == 1 && g_DispIdleCalls == 1 &&
           R.Disp->Pwr.PwrActiveCount == 1 && R.Disp->Pwr.PwrIdleCount == 1,
         "StopDevice without prior STOPPED pairs held active ref: held %ld, active %ld, idle %ld",
         R.Disp->Pwr.PwrHeld, g_DispActiveCalls, g_DispIdleCalls);
  KmdRegEnable(FALSE);
  RkgSetDriverObject(SavedDrv);
  g_DispCbDev = NULL;
  DispRigDown(&R);

  KmdCaseEnd();
}

// ---- 运行时电源 DDI 经登记表分派（rtpm_hub.c） -----------------------------------------------------------------------
// DisplayRtpm = 1、VideoRtpm = 1、GpuRtpm = 1：hub 的两个 DDI 只判定与计数，执行经 GPU_DEVICE 的 RtpmHub.Sinks 分到三个
//   域。登记表换成六个记数的假函数：每条请求只让对应的那一个加 1、参数对；入参越界时回 STATUS_INVALID_PARAMETER，任何
//   假函数都不加 1，hub 的两项拒绝计数各加 1（只在第一次写 W，断言按前后差 1 写）
static LONG  g_HubSinkCalls[6];     // 下标：0 GpuFState、1 GpuTdrWait、2 VidFState、3 VidTdrWait、4 DispFState、5 DispControl
static ULONG g_HubSinkArgK, g_HubSinkArgF;

static VOID HubSinkGpuF(struct _GPU_DEVICE *Dev, ULONG FState)
{
  UNREFERENCED_PARAMETER(Dev);
  InterlockedIncrement(&g_HubSinkCalls[0]);
  g_HubSinkArgK = 0u;
  g_HubSinkArgF = FState;
}
static VOID HubSinkGpuTdr(struct _GPU_DEVICE *Dev, ULONG64 DeadlineUs)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(DeadlineUs);
  InterlockedIncrement(&g_HubSinkCalls[1]);
}
static VOID HubSinkVidF(struct _GPU_DEVICE *Dev, ULONG K, ULONG FState)
{
  UNREFERENCED_PARAMETER(Dev);
  InterlockedIncrement(&g_HubSinkCalls[2]);
  g_HubSinkArgK = K;
  g_HubSinkArgF = FState;
}
static VOID HubSinkVidTdr(struct _GPU_DEVICE *Dev, ULONG64 DeadlineUs)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(DeadlineUs);
  InterlockedIncrement(&g_HubSinkCalls[3]);
}
static VOID HubSinkDispF(struct _GPU_DEVICE *Dev, ULONG FState)
{
  UNREFERENCED_PARAMETER(Dev);
  InterlockedIncrement(&g_HubSinkCalls[4]);
  g_HubSinkArgK = 0xFFFFFFFFu;
  g_HubSinkArgF = FState;
}
static VOID HubSinkDispCtl(struct _GPU_DEVICE *Dev, ULONG State)
{
  UNREFERENCED_PARAMETER(Dev);
  InterlockedIncrement(&g_HubSinkCalls[5]);
  g_HubSinkArgK = 0xFFFFFFFFu;
  g_HubSinkArgF = State;
}
static const RKG_RTPM_SINKS g_HubSinks = { HubSinkGpuF, HubSinkGpuTdr, HubSinkVidF, HubSinkVidTdr, HubSinkDispF,
                                           HubSinkDispCtl };

// 只有下标 Which 的假函数比 Before 多 1、其余不变（Which = 6 表示一个都不变）
static BOOLEAN HubSinkOnly(const LONG *Before, ULONG Which)
{
  ULONG I;

  for (I = 0u; I < 6u; I++) {
    if (g_HubSinkCalls[I] != Before[I] + ((I == Which) ? 1 : 0)) {
      return FALSE;
    }
  }
  return TRUE;
}

static VOID TestRtpmHubSinkDispatch(VOID)
{
  // 控制请求的两个 dxgkrnl GUID（wddmif.h 的 RkgRtpmCtlState 按内存布局比对，这里按 GUID 的三段小端写同一组字节）
  static const GUID     kStarted = { 0x6c929c1du, 0x7d76u, 0x4538u, { 0x93, 0xad, 0x44, 0x9d, 0xc9, 0xfd, 0xc2, 0x39 } };
  static const GUID     kStopped = { 0x0a9d9621u, 0xbc21u, 0x4dd4u, { 0xa0, 0xfc, 0xd9, 0x76, 0xe4, 0x28, 0xf7, 0x38 } };
  DISP_RIG              R;
  PDRIVER_OBJECT        SavedDrv;
  const RKG_RTPM_SINKS *Saved;
  uint32_t              SavedGpuMode;
  LONG                  SavedPm;
  LONG                  Before[6];
  ULONG                 Disp;
  ULONG                 Vk = 0xFFFFFFFFu;
  ULONG                 K;
  LONG                  Bad0;
  NTSTATUS              St;
  SIZE_T                Ret;

  KmdCaseBegin("rtpm hub: F state and control requests dispatch through the sink table");
  DispRigUp(&R);
  SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_DispPwrDrv);
  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRtpm", RKG_VID_RTPM_MODE_WDDM);
  R.Disp->Pwr.Rtpm = 1;
  R.Dev->Vid->Unit[RKG_VID_UNIT_VDEC0].Enable = 1;
  RkgVidUnitSetRunning(R.Dev, RKG_VID_UNIT_VDEC0, TRUE);
  RkgVidNodesSet(R.Dev);
  Disp = R.Dev->RtpmHub.DispComp;
  for (K = 1u; K < R.Dev->RtpmHub.Tab.Reported && K < RKG_RTPM_COMP_MAX; K++) {
    if (K != Disp && R.Dev->RtpmHub.Tab.Comp[K].Kind != RKG_RTPM_KIND_DISPLAY &&
        R.Dev->RtpmHub.Tab.Comp[K].StateCount == 2u) {
      Vk = K;
      break;
    }
  }
  KCHECK(Disp != RKG_RTPM_INDEX_NONE && Vk != 0xFFFFFFFFu && R.Dev->RtpmHub.Tab.Reported == R.Dev->RtpmHub.Tab.Count,
         "the table has a display component and a video component: display %lu, video %lu, reported %lu of %lu",
         Disp, Vk, (ULONG)R.Dev->RtpmHub.Tab.Reported, (ULONG)R.Dev->RtpmHub.Tab.Count);
  Saved = R.Dev->RtpmHub.Sinks;
  SavedGpuMode = R.Dev->GpuRtpm.Mode;
  SavedPm = R.Dev->RtpmHub.PmState;
  R.Dev->RtpmHub.Sinks = &g_HubSinks;
  R.Dev->GpuRtpm.Mode = RKG_GPU_RTPM_MODE_WDDM;
  RtlZeroMemory(g_HubSinkCalls, sizeof(g_HubSinkCalls));

  RtlCopyMemory(Before, g_HubSinkCalls, sizeof(Before));
  St = RkgDxgkSetPowerComponentFState(R.Dev, 0u, RKG_VID_RTPM_F1);
  KCHECK(St == STATUS_SUCCESS && HubSinkOnly(Before, 0u) && g_HubSinkArgF == RKG_VID_RTPM_F1,
         "component 0 F1 (GpuRtpm 1) -> GpuFState(1) only: status 0x%08lx, calls %ld/%ld/%ld/%ld/%ld/%ld, F %lu",
         (ULONG)St, g_HubSinkCalls[0], g_HubSinkCalls[1], g_HubSinkCalls[2], g_HubSinkCalls[3], g_HubSinkCalls[4],
         g_HubSinkCalls[5], g_HubSinkArgF);
  RtlCopyMemory(Before, g_HubSinkCalls, sizeof(Before));
  St = RkgDxgkSetPowerComponentFState(R.Dev, (UINT)Disp, RKG_VID_RTPM_F1);
  KCHECK(St == STATUS_SUCCESS && HubSinkOnly(Before, 4u) && g_HubSinkArgF == RKG_VID_RTPM_F1,
         "display component %lu F1 -> DispFState(1) only: status 0x%08lx, calls %ld/%ld/%ld/%ld/%ld/%ld, F %lu", Disp,
         (ULONG)St, g_HubSinkCalls[0], g_HubSinkCalls[1], g_HubSinkCalls[2], g_HubSinkCalls[3], g_HubSinkCalls[4],
         g_HubSinkCalls[5], g_HubSinkArgF);
  RtlCopyMemory(Before, g_HubSinkCalls, sizeof(Before));
  St = RkgDxgkSetPowerComponentFState(R.Dev, (UINT)Vk, RKG_VID_RTPM_F1);
  KCHECK(St == STATUS_SUCCESS && HubSinkOnly(Before, 2u) && g_HubSinkArgK == Vk && g_HubSinkArgF == RKG_VID_RTPM_F1,
         "video component %lu F1 -> VidFState(%lu, 1) only: status 0x%08lx, calls %ld/%ld/%ld/%ld/%ld/%ld, K %lu F %lu",
         Vk, Vk, (ULONG)St, g_HubSinkCalls[0], g_HubSinkCalls[1], g_HubSinkCalls[2], g_HubSinkCalls[3],
         g_HubSinkCalls[4], g_HubSinkCalls[5], g_HubSinkArgK, g_HubSinkArgF);
  RtlCopyMemory(Before, g_HubSinkCalls, sizeof(Before));
  Ret = 99u;
  St = RkgDxgkPowerRuntimeControlRequest(R.Dev, &kStarted, NULL, 0u, NULL, 0u, &Ret);
  KCHECK(St == STATUS_SUCCESS && HubSinkOnly(Before, 5u) && g_HubSinkArgF == RKG_RTPM_CTL_STARTED && Ret == 0u &&
           R.Dev->RtpmHub.PmState == (LONG)RKG_RTPM_CTL_STARTED,
         "control STARTED -> DispControl(%u) only: status 0x%08lx, calls %ld/%ld/%ld/%ld/%ld/%ld, state %lu, returned "
         "%llu, PmState %ld", RKG_RTPM_CTL_STARTED, (ULONG)St, g_HubSinkCalls[0], g_HubSinkCalls[1], g_HubSinkCalls[2],
         g_HubSinkCalls[3], g_HubSinkCalls[4], g_HubSinkCalls[5], g_HubSinkArgF, (unsigned long long)Ret,
         R.Dev->RtpmHub.PmState);
  RtlCopyMemory(Before, g_HubSinkCalls, sizeof(Before));
  St = RkgDxgkPowerRuntimeControlRequest(R.Dev, &kStopped, NULL, 0u, NULL, 0u, &Ret);
  KCHECK(St == STATUS_SUCCESS && HubSinkOnly(Before, 5u) && g_HubSinkArgF == RKG_RTPM_CTL_STOPPED &&
           R.Dev->RtpmHub.PmState == (LONG)RKG_RTPM_CTL_STOPPED,
         "control STOPPED -> DispControl(%u) only: status 0x%08lx, calls %ld/%ld/%ld/%ld/%ld/%ld, state %lu, PmState %ld",
         RKG_RTPM_CTL_STOPPED, (ULONG)St, g_HubSinkCalls[0], g_HubSinkCalls[1], g_HubSinkCalls[2], g_HubSinkCalls[3],
         g_HubSinkCalls[4], g_HubSinkCalls[5], g_HubSinkArgF, R.Dev->RtpmHub.PmState);

  // 入参越界：组件序 = 报告数、视频组件的 F 状态 2，都不分派，hub 的两项拒绝计数各加 1
  RtlCopyMemory(Before, g_HubSinkCalls, sizeof(Before));
  Bad0 = R.Dev->RtpmHub.DdiBadComp;
  St = RkgDxgkSetPowerComponentFState(R.Dev, (UINT)R.Dev->RtpmHub.Tab.Reported, RKG_VID_RTPM_F1);
  KCHECK(St == STATUS_INVALID_PARAMETER && HubSinkOnly(Before, 6u) && R.Dev->RtpmHub.DdiBadComp == Bad0 + 1,
         "component %lu (= reported) -> STATUS_INVALID_PARAMETER, no sink: status 0x%08lx, calls %ld/%ld/%ld/%ld/%ld/%ld, "
         "DdiBadComp %ld (want %ld)", (ULONG)R.Dev->RtpmHub.Tab.Reported, (ULONG)St, g_HubSinkCalls[0],
         g_HubSinkCalls[1], g_HubSinkCalls[2], g_HubSinkCalls[3], g_HubSinkCalls[4], g_HubSinkCalls[5],
         R.Dev->RtpmHub.DdiBadComp, Bad0 + 1);
  RtlCopyMemory(Before, g_HubSinkCalls, sizeof(Before));
  Bad0 = R.Dev->RtpmHub.DdiBadF;
  St = RkgDxgkSetPowerComponentFState(R.Dev, (UINT)Vk, 2u);
  KCHECK(St == STATUS_INVALID_PARAMETER && HubSinkOnly(Before, 6u) && R.Dev->RtpmHub.DdiBadF == Bad0 + 1,
         "video component %lu F2 -> STATUS_INVALID_PARAMETER, no sink: status 0x%08lx, calls %ld/%ld/%ld/%ld/%ld/%ld, "
         "DdiBadF %ld (want %ld)", Vk, (ULONG)St, g_HubSinkCalls[0], g_HubSinkCalls[1], g_HubSinkCalls[2],
         g_HubSinkCalls[3], g_HubSinkCalls[4], g_HubSinkCalls[5], R.Dev->RtpmHub.DdiBadF, Bad0 + 1);

  R.Dev->RtpmHub.Sinks = Saved;
  R.Dev->GpuRtpm.Mode = SavedGpuMode;
  R.Dev->RtpmHub.PmState = SavedPm;
  KmdRegEnable(FALSE);
  RkgSetDriverObject(SavedDrv);
  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 开机时第二个口的 EDID 在后台读：子设备状态先报已连接、描述符等这一次读完 -----------------------------------------
// StartDevice 不再锁相、读第二个口的 EDID（那一段 155 ms，普查 2.1 节的第二个口）：记连接态之后交给热插拔线程，系统的
// 子设备查询与描述符查询在启动返回之后到。这里按同一次开机的次序调组件级的入口（Begin/End/Wait 与两个 DDI），核对
// "先报已连接，描述符在读完之前不返回、读完拿到字节"；EDID 字节是构造值（本用例判的是次序与等待，不是这份 EDID）。
// 输入的时刻与步长取普查 2.1 节：第二个口那一段 155 ms（锁相 32 ms + 两块 DDC 111 ms），所以在读完之前系统已经来过。
typedef struct {
  PGPU_DEVICE Dev;
  PRKG_DISP   Disp;
} EDID_BOOT_RIG;

static BOOLEAN EdidRigUp(EDID_BOOT_RIG *R)
{
  RtlZeroMemory(R, sizeof *R);
  R->Dev = KmdDevAdd();
  KmdIfaceInstall(R->Dev);
  (VOID)kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, Vop2Write, NULL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  RkgDispSetParams(0, 1);
  NTSTATUS st = RkgDispCreate(R->Dev);
  R->Disp = R->Dev->Disp;
  KCHECK(NT_SUCCESS(st) && R->Disp != NULL && R->Disp->Vop2 != NULL,
         "RkgDispCreate (context only): status 0x%08lx, context %p", st, R->Disp);
  if (R->Disp == NULL) {
    KmdDevRemove(R->Dev);
    return FALSE;
  }
  // 端口表两个口都报（第二个口接上了显示器）：描述符查询按 PortMask 核 uid
  R->Disp->GpuDisplay = 1;
  R->Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  return TRUE;
}

static VOID EdidRigDown(EDID_BOOT_RIG *R)
{
  if (R->Dev != NULL) {
    if (R->Dev->Disp != NULL) RkgDispDestroy(R->Dev);
    KmdDevRemove(R->Dev);
  }
}

static NTSTATUS EdidChildStatus(EDID_BOOT_RIG *R, ULONG Uid, ULONG *Connected)
{
  DXGK_CHILD_STATUS Cs;

  RtlZeroMemory(&Cs, sizeof Cs);
  Cs.Type = StatusConnection;
  Cs.ChildUid = (UCHAR)Uid;
  NTSTATUS st = RkgDispQueryChildStatus(R->Dev, &Cs, TRUE);
  *Connected = (Cs.HotPlug.Connected != FALSE) ? 1u : 0u;
  return st;
}

static NTSTATUS EdidDescriptor(EDID_BOOT_RIG *R, ULONG Uid, ULONG Offset, PUCHAR Out, ULONG Len, PULONG Copied)
{
  UCHAR                 D[256];
  DXGK_DEVICE_DESCRIPTOR Dd;
  NTSTATUS              st;

  RtlZeroMemory(D, sizeof D);
  RtlZeroMemory(&Dd, sizeof Dd);
  Dd.DescriptorOffset = Offset;
  Dd.DescriptorLength = Len;
  Dd.DescriptorBuffer = D;
  st = RkgDispQueryDeviceDescriptor(R->Dev, Uid, &Dd);
  RtlCopyMemory(Out, D, min(Len, sizeof(D)));
  *Copied = Len;
  return st;
}

// 1. 后台读与子设备查询交错：begin 之后子设备状态先报已连接，描述符在读完之前不返回；读完拿到 EDID。
static VOID TestPort1EdidBackground(VOID)
{
  EDID_BOOT_RIG R;
  UCHAR     Got[128];

  KmdCaseBegin("disp-port1-edid-background");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  ULONG mark = KmdLogMark();
  // 开机：连接态先记上（HPD 已高），EDID 读还没结束（RkgDispHpdPort1BootConnect 之前）
  InterlockedExchange((volatile LONG *)&R.Disp->Tgt[RKG_DISP_PORT1].Connected, 1);
  RkgDispPort1EdidBegin(R.Disp);
  KCHECK(InterlockedCompareExchange(&R.Disp->Port1.Port1EdidPending, 0, 0) == 1,
         "start device: connected recorded, edid pending %ld (want 1)",
         InterlockedCompareExchange(&R.Disp->Port1.Port1EdidPending, 0, 0));
  // 系统先查子设备状态：EDID 还没读，仍报已连接
  ULONG Conn = 0;
  NTSTATUS st = EdidChildStatus(&R, RKG_DISP_PORT1, &Conn);
  KCHECK(NT_SUCCESS(st) && Conn == 1,
         "child 1 before the edid is read: status 0x%08lx, connected %lu (want 1), edid pending %ld",
         st, Conn, InterlockedCompareExchange(&R.Disp->Port1.Port1EdidPending, 0, 0));
  ULONG lineStatus = KmdLogLine(mark, "status: uid 1 connection = connected 1");
  // 后台读结束（热插拔线程读了 155 ms 左右之后），缓存里有 128 字节
  for (ULONG i = 0; i < 128; i++) R.Disp->Tgt[RKG_DISP_PORT1].Edid[i] = (UCHAR)i;
  R.Disp->Tgt[RKG_DISP_PORT1].EdidLen = 128;
  R.Disp->Tgt[RKG_DISP_PORT1].EdidValid = 1;
  R.Disp->Tgt[RKG_DISP_PORT1].EdidSeq = 1;
  RkgDispPort1EdidEnd(R.Disp, TRUE);
  KCHECK(InterlockedCompareExchange(&R.Disp->Port1.Port1EdidPending, 0, 0) == 0 &&
           InterlockedCompareExchange(&R.Disp->Port1.Port1EdidOk, 0, 0) == 1,
         "the boot read finished: pending %ld (want 0), ok %ld (want 1)",
         InterlockedCompareExchange(&R.Disp->Port1.Port1EdidPending, 0, 0),
         InterlockedCompareExchange(&R.Disp->Port1.Port1EdidOk, 0, 0));
  ULONG Waited = 0;
  BOOLEAN Done = RkgDispPort1EdidWait(R.Disp, &Waited);
  KCHECK(Done && Waited == 0, "descriptor wait after the read: done %u, waited %lu ms (want 1 and 0)", Done, Waited);
  // 系统取描述符：读完，拿到前 128 字节
  ULONG Copied = 0;
  st = EdidDescriptor(&R, RKG_DISP_PORT1, 0, Got, 128, &Copied);
  KCHECK(NT_SUCCESS(st) && Got[0] == 0x00 && Got[127] == 0x7F && Copied == 128,
         "descriptor after the read: status 0x%08lx, byte 0 0x%02x, byte 127 0x%02x (want 0x00 and 0x7f)",
         st, Got[0], Got[127]);
  ULONG lineDesc = KmdLogLine(mark, "descriptor: uid 1");
  KCHECK(lineStatus != KMD_LOG_NOT_FOUND && lineDesc != KMD_LOG_NOT_FOUND && lineStatus < lineDesc,
         "the order: child status line %lu before the descriptor line %lu (both wanted, status first)",
         lineStatus, lineDesc);
  EdidRigDown(&R);
  KmdCaseEnd();
}

// 2. 读失败：连接态照旧记着（描述符回"没有"），拔线：读完时 HPD 已低、连接态改回 0。
static VOID TestPort1EdidReadFailed(VOID)
{
  EDID_BOOT_RIG R;
  UCHAR     Got[128];

  KmdCaseBegin("disp-port1-edid-read-failed");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  // 读失败（DDC 上 NACK / 校验不过）：缓存空着，读完置结束
  InterlockedExchange((volatile LONG *)&R.Disp->Tgt[RKG_DISP_PORT1].Connected, 1);
  RkgDispPort1EdidBegin(R.Disp);
  RkgDispPort1EdidEnd(R.Disp, FALSE);
  ULONG Waited = 0;
  BOOLEAN Done = RkgDispPort1EdidWait(R.Disp, &Waited);
  KCHECK(Done && Waited == 0 &&
           InterlockedCompareExchange(&R.Disp->Port1.Port1EdidOk, 0, 0) == 0,
         "failed read: wait done %u, waited %lu ms, ok %ld (want 1, 0, 0)", Done, Waited,
         InterlockedCompareExchange(&R.Disp->Port1.Port1EdidOk, 0, 0));
  ULONG Once = 0;
  NTSTATUS st = EdidDescriptor(&R, RKG_DISP_PORT1, 0, Got, 128, &Once);
  KCHECK(st == STATUS_MONITOR_NO_DESCRIPTOR,
         "descriptor with an empty cache: 0x%08lx (want STATUS_MONITOR_NO_DESCRIPTOR 0x%08lx)", st,
         (ULONG)STATUS_MONITOR_NO_DESCRIPTOR);
  // 拔线：这一读期间 HPD 掉下，接上入口在读完时按 HPD 改回未接（BootConnect 的那一格），这里按同一次改写核
  InterlockedExchange((volatile LONG *)&R.Disp->Tgt[RKG_DISP_PORT1].Connected, 0);
  ULONG Conn = 1;
  st = EdidChildStatus(&R, RKG_DISP_PORT1, &Conn);
  KCHECK(NT_SUCCESS(st) && Conn == 0,
         "unplugged during the read: child 1 status 0x%08lx, connected %lu (want 0)", st, Conn);
  EdidRigDown(&R);
  KmdCaseEnd();
}

// 3. 开机时第二个口未接：不置"读还没完"、不等待，子设备报断开、描述符立刻回"没有"。
static VOID TestPort1NotConnectedAtBoot(VOID)
{
  EDID_BOOT_RIG R;
  UCHAR     Got[128];

  KmdCaseBegin("disp-port1-not-connected-at-boot");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  ULONG mark = KmdLogMark();
  InterlockedExchange((volatile LONG *)&R.Disp->Tgt[RKG_DISP_PORT1].Connected, 0);
  KCHECK(InterlockedCompareExchange(&R.Disp->Port1.Port1EdidPending, 0, 0) == 0,
         "hpd low at boot: no edid read is pending (pending %ld, want 0)",
         InterlockedCompareExchange(&R.Disp->Port1.Port1EdidPending, 0, 0));
  ULONG Waited = 0;
  BOOLEAN Done = RkgDispPort1EdidWait(R.Disp, &Waited);
  KCHECK(Done && Waited == 0,
         "descriptor wait with no read pending: done %u, waited %lu ms (want 1 and 0)", Done, Waited);
  ULONG Conn = 1;
  NTSTATUS st = EdidChildStatus(&R, RKG_DISP_PORT1, &Conn);
  ULONG Once = 0;
  NTSTATUS Dst = EdidDescriptor(&R, RKG_DISP_PORT1, 0, Got, 128, &Once);
  KCHECK(NT_SUCCESS(st) && Conn == 0 && Dst == STATUS_MONITOR_NO_DESCRIPTOR,
         "child 1 with no sink: status 0x%08lx connected %lu (want 0), descriptor 0x%08lx (want 0x%08lx)", st, Conn,
         Dst, (ULONG)STATUS_MONITOR_NO_DESCRIPTOR);
  KCHECK(KmdLogFind(mark, "waited") == NULL,
         "no sink at boot: the descriptor query did not wait (no 'waited' line)");
  EdidRigDown(&R);
  KmdCaseEnd();
}

// 4. GPU 就绪先于显示接管：建上下文不再做接管（第一个口的扫描地址 FwScanPa 保持 0、没有接管行）；接管只由
//    RkgDispStart 做，StartDevice 在 bringup 之后才调它（device.c 的次序与上板切片 KMD-LC-START:start-timing 核的是
//    这条次序的读数）。这里核"建上下文不接管"，上板核"引擎就绪早于接管"。
static VOID TestDisplayTakeoverAfterGpu(VOID)
{
  EDID_BOOT_RIG R;

  KmdCaseBegin("disp-takeover-after-gpu");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  KCHECK(R.Disp->Post.FwScanPa == 0 && KmdLogFind(0, "disp: port 0 taken over") == NULL,
         "RkgDispCreate did not take over port 0: FwScanPa 0x%016llx (want 0), no takeover line",
         (ULONGLONG)R.Disp->Post.FwScanPa);
  // GpuDisplay = 0：接管入口按"没有显示源"直接返回（本程序只建上下文），一笔寄存器都不碰
  R.Disp->GpuDisplay = 0;
  NTSTATUS st = RkgDispStart(R.Dev);
  KCHECK(NT_SUCCESS(st) && R.Disp->Post.FwScanPa == 0,
         "RkgDispStart with GpuDisplay 0: status 0x%08lx, no takeover", st);
  EdidRigDown(&R);
  KmdCaseEnd();
}

// ---- 系统内存一侧（dispout_blt.c 的 RkgDispBltReadVa 与 RkgDispBltMapSys） ------------------------------------------
// 呈现的源按物理地址读：逐页走表取物理地址、页内一次 MmCopyMemory(MM_COPY_MEMORY_PHYSICAL)，不建 MDL、不建系统映射
// （1、4）。目的分两条支路：
//   * 目的页归本驱动所有（paging.c 的自留区，RkgPgOwn*）时按块内那份映射写 —— 一个 MDL 都不建、不借
//     MDL_PAGES_LOCKED，主机上整条路都能跑（5）：一笔 ColorFill 走通、填充的像素落在块里的页上。
//   * 目的页归 VidMm 时退回自建 MDL 的那条路，那一条照旧借 MDL_PAGES_LOCKED，主机上只覆盖到它的拒绝路径（3）——
//     真的建出映射会被 kshim 按 Driver Verifier 0xC4/0x85 报违例退出（test_kshim_self 的 death-mdl-map-unlocked 就是
//     这条规则）。哪条支路、为什么退回，看日志里的两行（5、3 各核一次）。
// 逐页判据与复核判据是纯函数（2）。
// 反证记在这里、不编进用例：把手工填 PFN + 自置 MDL_PAGES_LOCKED 的老写法放回一条走到映射的路径，kshim 会在
// MmMapLockedPages 处报 0xC4/0x85 并退出 70（已各试过一次），所以用例只核"一行映射都没建"与"按物理地址读不建 MDL"。
#define BLT_SYS_VA        0x100000ull             // 目的表面的 GPU VA（4 级表都按 512 项重复，落在哪一项都一样）
#define BLT_SYS_FAR_PA    0x8000000000ull         // 不归 Windows 管的物理地址（512 GiB：40 位以内、不在物理内存表里）
#define BLT_SYS_WIDTH     64u
#define BLT_SYS_HEIGHT    32u
#define BLT_SYS_PITCH     (1920u * 4u)
#define BLT_SYS_LEAF_IDX  (((ULONG)BLT_SYS_VA >> 12) & 0x1FFu)   // 叶表里的项号（走表只看这一项）
#define BLT_SYS_ROW_BYTES (BLT_SYS_WIDTH * 4u)                    // 一行的字节数（中转缓冲按它分配）

// 一张 VidMm 风格的页表页：一页写合并内存，CPU 地址交给 UPDATE_PAGE_TABLE。
typedef struct {
  PMDL              Mdl;
  volatile ULONG64 *Va;
} BLT_PT;

static void BltPtAlloc(BLT_PT *T)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 40) - 1);
  skip.QuadPart = 0;
  T->Mdl = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  T->Va = T->Mdl ? (volatile ULONG64 *)MmMapLockedPagesSpecifyCache(T->Mdl, KernelMode, MmWriteCombined, NULL, FALSE,
                                                                  NormalPagePriority) : NULL;
  if (!T->Va) kshim_fail("STUB", "test: cannot allocate a page table page for the present blt");
}

static void BltPtFree(BLT_PT *T)
{
  MmUnmapLockedPages((PVOID)T->Va, T->Mdl);
  MmFreePagesFromMdl(T->Mdl);
  ExFreePool(T->Mdl);
  T->Mdl = NULL;
  T->Va = NULL;
}

// 一层页表：512 项都写成指向 NextPa 的描述符（第 0 级时 NextPa 就是那一页的物理地址）。走立即路径（pDmaBuffer 为 NULL），
// 与 VidMm 初始化页表用的是同一条代码；第 3 级那次同时登记根表（paging.c 记 RootPaSeen 与 Vm->RootPa）。
// PageAddress 按页号填：驱动自己的读法（RKG_DXGK_PTE_PA 左移 12 位，见 paging.c）。
static NTSTATUS BltPtFill(PGPU_DEVICE Dev, PRKG_PROCESS P, BLT_PT *T, UINT Level, ULONG64 NextPa)
{
  DXGKARG_BUILDPAGINGBUFFER a;
  DXGK_PTE                  pte;

  RtlZeroMemory(&a, sizeof a);
  RtlZeroMemory(&pte, sizeof pte);
  pte.Valid = 1;
  pte.PageAddress = NextPa >> PAGE_SHIFT;
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = Level;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)T->Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = &pte;
  a.UpdatePageTable.StartIndex = 0;
  a.UpdatePageTable.NumPageTableEntries = 512;
  a.UpdatePageTable.Flags.Repeat = 1;
  a.UpdatePageTable.FirstPteVirtualAddress = BLT_SYS_VA;
  return RkgDxgkBuildPagingBuffer(Dev, &a);
}

// 一层叶表逐项填：第 j 项指向 Pa + (j − FirstIdx) 页（j < FirstIdx 的项指第一页）。BltPtFill 用 Repeat 让 512 项指同一页，
// 目的要落在自留区里连续几页上时用这一个（RkgDispBltMapOwn 要求块内地址连续）。
static NTSTATUS BltPtFillSpread(PGPU_DEVICE Dev, PRKG_PROCESS P, BLT_PT *T, ULONG64 Pa, ULONG FirstIdx)
{
  DXGKARG_BUILDPAGINGBUFFER a;
  DXGK_PTE                  pte[512];

  RtlZeroMemory(&a, sizeof a);
  RtlZeroMemory(pte, sizeof pte);
  for (ULONG i = 0; i < 512; i++) {
    pte[i].Valid = 1;
    pte[i].PageAddress = (Pa >> PAGE_SHIFT) + (ULONG64)((i >= FirstIdx) ? (i - FirstIdx) : 0u);
  }
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = 0;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)T->Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = pte;
  a.UpdatePageTable.StartIndex = 0;
  a.UpdatePageTable.NumPageTableEntries = 512;
  a.UpdatePageTable.FirstPteVirtualAddress = BLT_SYS_VA;
  return RkgDxgkBuildPagingBuffer(Dev, &a);
}

// 一份 ColorFill 呈现记录：目的矩形 BLT_SYS_WIDTH × BLT_SYS_HEIGHT 落在 BLT_SYS_VA 起的 1920 宽表面上。
static void BltSysRecord(RKG_DISP_BLT_REC *Rec, PRKG_PROCESS P)
{
  RtlZeroMemory(Rec, sizeof(*Rec));
  Rec->Magic = RKG_DISP_BLT_MAGIC;
  Rec->Size = (ULONG)sizeof(*Rec);
  Rec->Kind = RKG_DISP_BLT_KIND_FILL;
  Rec->Bpp = RKG_DISP_BLT_BPP;
  Rec->Layout = RKG_DISP_BLT_LAYOUT_INFO;
  Rec->OpCount = 1;
  Rec->DstWidth = 1920;
  Rec->DstHeight = 1080;
  Rec->DstPitch = BLT_SYS_PITCH;
  Rec->DstVa = BLT_SYS_VA;
  Rec->hKmdProcess = (ULONG64)(ULONG_PTR)P;
  Rec->Ops[0].Dst.left = 0;
  Rec->Ops[0].Dst.top = 0;
  Rec->Ops[0].Dst.right = (int32_t)BLT_SYS_WIDTH;
  Rec->Ops[0].Dst.bottom = (int32_t)BLT_SYS_HEIGHT;
  Rec->Ops[0].Color = 0x00204060u;
}

// 1、2、3：这一支只有判据可查 —— 页锁不住，能定的只有"这一页能不能填"、"还是不是同一页"，以及拒绝时留下的原因行。
static void TestDispBltSysMap(VOID)
{
  KmdCaseBegin("disp-blt-sysmap-verdict");
  const uint64_t page = 0x1000ull;
  const uint64_t oa = 0x10000000000ull;            // MCUPT_OA_LIMIT：40 位
  KCHECK(RkgDispCalcBltSysMapPage(0x51e2cb000ull, page, oa, 1) == RKG_DISP_BLT_SYSMAP_OK,
         "1: a page-aligned address inside managed memory and below the GPU limit is accepted");
  KCHECK(RkgDispCalcBltSysMapPage(0x51e2cb800ull, page, oa, 1) == RKG_DISP_BLT_SYSMAP_UNALIGNED,
         "1: an address with a page offset is rejected as unaligned");
  KCHECK(RkgDispCalcBltSysMapPage(oa, page, oa, 1) == RKG_DISP_BLT_SYSMAP_ABOVE_OA &&
         RkgDispCalcBltSysMapPage(oa - page, page, oa, 1) == RKG_DISP_BLT_SYSMAP_OK,
         "1: the GPU address limit is exclusive (0x%llx rejected, one page below accepted)", (unsigned long long)oa);
  KCHECK(RkgDispCalcBltSysMapPage(0x51e2cb000ull, page, oa, 0) == RKG_DISP_BLT_SYSMAP_NOT_RAM,
         "1: a page outside the physical memory ranges is rejected (MMIO or a reserved range)");
  KCHECK(RkgDispCalcBltSysMapPage(0x51e2cb800ull, page, oa, 0) == RKG_DISP_BLT_SYSMAP_UNALIGNED,
         "1: the alignment check comes before the memory-map check");
  KCHECK(RkgDispCalcBltSysMapPage(0x51e2cb000ull, 0, oa, 1) == RKG_DISP_BLT_SYSMAP_UNALIGNED,
         "1: a zero page size reports unaligned instead of dividing by zero");
  KCHECK(RkgDispCalcBltSysMapPageMoved(0x51e2cb000ull, 0x51e2cb7ffull, page) == 1u &&
         RkgDispCalcBltSysMapPageMoved(0x51e2cb000ull, 0x51e2cc000ull, page) == 0u,
         "2: the re-walk verdict compares pages, not addresses (same page accepted, the next page counts as moved)");
  KCHECK(RkgDispCalcBltSysMapPageMoved(0x51e2cb000ull, 0x51e2cb000ull, 0) == 0u,
         "2: a zero page size counts as moved instead of comparing addresses");
  KmdCaseEnd();

  // 3：叶表项指向不归 Windows 管的物理地址时，逐页判据当场拒绝，呈现失败并留下原因，一行映射都没建（所以不撞 0xC4/0x85）。
  // 再把叶表项清成无效，走表读不出这一页，原因是另一条。
  KmdCaseBegin("disp-blt-exec-sysmap-refuse");
  PGPU_DEVICE         Dev = KmdDevAdd();
  DXGKARG_CREATEPROCESS ca;
  PRKG_PROCESS        P = NULL;
  BLT_PT              t[4];                        // t[0] 叶表，t[3] 根表
  RKG_DISP_BLT_REC    rec;
  ULONG               mark;
  ULONG               i;
  ULONG64             Pa;
  NTSTATUS            st;
  BOOLEAN             ok = TRUE;

  // 自留区建一小块：这一条要核的是"目的不在块里时退回自建 MDL"，块本身存在才有意义（32 MiB 在主机上不必真拿）。
  KCHECK(NT_SUCCESS(RkgPgOwnOpen(Dev, 1ull << 20)) && RkgPgOwnBytes(Dev) == (1ull << 20),
         "3: the driver-managed block is %llu bytes", (unsigned long long)RkgPgOwnBytes(Dev));
  RtlZeroMemory(&ca, sizeof ca);
  ca.hDxgkProcess = (HANDLE)(ULONG_PTR)0x6300;
  ca.Flags.SystemProcess = 1;                      // 系统进程：不向 VidMm 预留地址区间，主机上不必装那个回调
  st = RkgDxgkCreateProcess(Dev, &ca);
  KCHECK(NT_SUCCESS(st) && ca.hKmdProcess != NULL, "3: CreateProcess: status 0x%08lx, hKmdProcess %p", st, ca.hKmdProcess);
  if (!NT_SUCCESS(st) || ca.hKmdProcess == NULL) {
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  P = (PRKG_PROCESS)ca.hKmdProcess;

  for (i = 0; i < 4; i++) {
    BltPtAlloc(&t[i]);
  }
  // 逐级接上：根 → 第 2 级 → 第 1 级 → 叶表；叶表 512 项都指向 BLT_SYS_FAR_PA（不归 Windows 管）。
  st = BltPtFill(Dev, P, &t[3], 3, MmGetPhysicalAddress((PVOID)t[2].Va).QuadPart);
  ok = (BOOLEAN)(ok && NT_SUCCESS(st));
  st = BltPtFill(Dev, P, &t[2], 2, MmGetPhysicalAddress((PVOID)t[1].Va).QuadPart);
  ok = (BOOLEAN)(ok && NT_SUCCESS(st));
  st = BltPtFill(Dev, P, &t[1], 1, MmGetPhysicalAddress((PVOID)t[0].Va).QuadPart);
  ok = (BOOLEAN)(ok && NT_SUCCESS(st));
  st = BltPtFill(Dev, P, &t[0], 0, BLT_SYS_FAR_PA);
  ok = (BOOLEAN)(ok && NT_SUCCESS(st));
  KCHECK(ok && (t[3].Va[0] & MCUPT_DESC_TYPE_MASK) == MCUPT_DESC_TABLE &&
         (t[0].Va[BLT_SYS_LEAF_IDX] & MCUPT_PA_MASK) == BLT_SYS_FAR_PA,
         "3: the four page table levels are wired (root entry 0x%llx, leaf entry %u = 0x%llx -> pa 0x%llx)",
         (unsigned long long)t[3].Va[0], BLT_SYS_LEAF_IDX, (unsigned long long)t[0].Va[BLT_SYS_LEAF_IDX],
         (unsigned long long)BLT_SYS_FAR_PA);

  BltSysRecord(&rec, P);
  mark = KmdLogMark();
  st = RkgDispBltExecute(Dev, 1, &rec);
  KCHECK(st == STATUS_INVALID_PARAMETER, "3: ColorFill whose page is outside managed memory: status 0x%08lx", st);
  KCHECK(KmdLogFind(mark, "system memory page is not in the managed physical memory") != NULL,
         "3: the copy is refused with 'system memory page is not in the managed physical memory'");
  KCHECK(KmdLogFind(mark, "borrowed MDL_PAGES_LOCKED") != NULL,
         "3: the first mapping of this path writes the residual-risk line (borrowed MDL_PAGES_LOCKED, verifier 0xC4/0x85)");
  KCHECK(KmdLogFind(mark, "no system VA for the system memory side") == NULL,
         "3: no mapping was built (no 'no system VA for the system memory side' line)");
  KCHECK(KmdLogFind(mark, "the destination is not in the driver-managed block") != NULL,
         "3: the fallback says why it is not on the driver-managed lane (the page is not one of ours)");

  t[0].Va[BLT_SYS_LEAF_IDX] = 0;                   // 叶表项无效：走表读不出这一页，原因是另一条
  mark = KmdLogMark();
  st = RkgDispBltExecute(Dev, 2, &rec);
  KCHECK(st == STATUS_INVALID_PARAMETER && KmdLogFind(mark, "system memory page not mapped") != NULL,
         "3: an invalid leaf entry: status 0x%08lx and the reason 'system memory page not mapped'", st);

  // 5：目的页归本驱动所有（自留区）时不再自建 MDL —— 目的整段落在块里就按块内那份映射写：一笔 ColorFill 走通、
  //    目的侧一个 MDL 都没建、日志里没有借标志那条残余风险行，填充的颜色真的落在块里的页上。
  Pa = RkgPgOwnPagePa(Dev, 0);
  KCHECK(Pa != 0ull && (Pa & (PAGE_SIZE - 1)) == 0ull,
         "5: page 0 of the block is a page-aligned physical address (0x%llx)", (unsigned long long)Pa);
  KCHECK(RkgPgOwnPagePa(Dev, (ULONG)(RkgPgOwnBytes(Dev) >> PAGE_SHIFT)) == 0ull,
         "5: a page past the end of the block has no physical address");
  st = BltPtFillSpread(Dev, P, &t[0], Pa, BLT_SYS_LEAF_IDX);   // 叶表逐项填：目的每一页落到块里相邻的一页
  KCHECK(NT_SUCCESS(st), "5: the leaf table points the destination at consecutive pages of the block");
  mark = KmdLogMark();
  {
    ULONG Mdls0 = kshim_mem_mdls();

    st = RkgDispBltExecute(Dev, 3, &rec);
    KCHECK(st == STATUS_SUCCESS, "5: ColorFill into a driver-managed page: status 0x%08lx", st);
    KCHECK(kshim_mem_mdls() == Mdls0,
           "5: the destination side builds no MDL (%lu -> %lu): the write goes through the block mapping built once",
           (unsigned long)Mdls0, (unsigned long)kshim_mem_mdls());
  }
  KCHECK(KmdLogFind(mark, "written in the driver-managed block") != NULL,
         "5: the first owned-lane write says where it wrote");
  KCHECK(KmdLogFind(mark, "0xC4/0x85 on the write side only") == NULL,
         "5: the owned lane never reaches the borrowed-flag path (no residual-risk line)");
  KCHECK(KmdLogFind(mark, "dst 64/64") != NULL,
         "5: the fill landed on the block pages (destination sample 64/64)");
  {
    ULONG *Cell = (ULONG *)RkgPgOwnMap(Dev, Pa + 0x40ull, sizeof(ULONG));

    KCHECK(Cell != NULL && *Cell == 0x00204060u,
           "5: the colour is readable at block offset 0x40 (cell %p = 0x%08lx)", Cell, (Cell != NULL) ? *Cell : 0ul);
  }
  KCHECK(RkgPgOwnMap(Dev, Pa + PAGE_SIZE - 4u, 8u) == NULL, "5: a query that spans two pages is refused");
  RkgPgOwnClose(Dev);
  KCHECK(RkgPgOwnBytes(Dev) == 0ull && RkgPgOwnMap(Dev, Pa, 4u) == NULL,
         "5: after close the block is gone (no bytes, no lookup)");

  for (i = 0; i < 4; i++) {
    BltPtFree(&t[i]);
  }
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 4：源按物理地址读（RkgDispBltReadVa）—— 不建 MDL、不建系统映射。页表项指向一块固定的物理内存时读回这块的内容；
// 页表项指向 512 GiB（不在物理内存表里）、2^40（超出可寻址范围）、两块内存之间的空页、以及无效项时各回一条原因。
// 判据里"一个 MDL 都没建"用 kshim 的 MDL 计数核对：这条路径经 MmCopyMemory 读，MDL 计数必须一点不动。
static void TestDispBltReadVa(VOID)
{
  KmdCaseBegin("disp-blt-read-va");
  PGPU_DEVICE            Dev = KmdDevAdd();
  DXGKARG_CREATEPROCESS  ca;
  PRKG_PROCESS           P = NULL;
  BLT_PT                 t[4];                     // t[0] 叶表，t[3] 根表
  BLT_PT                 Src;                      // 源页（内容固定）
  BLT_PT                 Next;                     // 紧跟在 Src 后面的一块：Src 与它之间有一页空页
  RKG_DISP_BLT_WALK     *W;
  PHYSICAL_MEMORY_RANGE *Ram;
  PUCHAR                 Buf;
  ULONG64                SrcPa;
  ULONG64                GapPa;
  ULONG64                RootPa;
  ULONG                  Mdls0;
  ULONG                  i;
  PCSTR                  Why = "ok";
  BOOLEAN                ok;
  BOOLEAN                Match;
  NTSTATUS               st;

  RtlZeroMemory(&ca, sizeof ca);
  ca.hDxgkProcess = (HANDLE)(ULONG_PTR)0x6400;
  ca.Flags.SystemProcess = 1;
  st = RkgDxgkCreateProcess(Dev, &ca);
  KCHECK(NT_SUCCESS(st) && ca.hKmdProcess != NULL, "4: CreateProcess: status 0x%08lx", st);
  if (!NT_SUCCESS(st) || ca.hKmdProcess == NULL) {
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  P = (PRKG_PROCESS)ca.hKmdProcess;

  for (i = 0; i < 4; i++) {
    BltPtAlloc(&t[i]);
  }
  BltPtAlloc(&Src);
  BltPtAlloc(&Next);                               // 让 Src 之后留下可预测的一页空页（kshim 每块之间隔一页）
  for (i = 0; i < PAGE_SIZE; i++) {
    ((volatile UCHAR *)Src.Va)[i] = (UCHAR)(0xA0u + (i & 0x1Fu));   // 按字节填（Va 是 64 位字指针，按字填会跨出这一页）
  }
  SrcPa = (ULONG64)MmGetPhysicalAddress((PVOID)Src.Va).QuadPart;
  GapPa = SrcPa + PAGE_SIZE;

  st = BltPtFill(Dev, P, &t[3], 3, MmGetPhysicalAddress((PVOID)t[2].Va).QuadPart);
  ok = (BOOLEAN)NT_SUCCESS(st);
  st = BltPtFill(Dev, P, &t[2], 2, MmGetPhysicalAddress((PVOID)t[1].Va).QuadPart);
  ok = (BOOLEAN)(ok && NT_SUCCESS(st));
  st = BltPtFill(Dev, P, &t[1], 1, MmGetPhysicalAddress((PVOID)t[0].Va).QuadPart);
  ok = (BOOLEAN)(ok && NT_SUCCESS(st));
  st = BltPtFill(Dev, P, &t[0], 0, SrcPa);
  ok = (BOOLEAN)(ok && NT_SUCCESS(st));
  KCHECK(ok, "4: the four page table levels are wired");

  RootPa = (ULONG64)MmGetPhysicalAddress((PVOID)t[3].Va).QuadPart;
  Ram = MmGetPhysicalMemoryRanges();
  W = (RKG_DISP_BLT_WALK *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*W), 'WLBK');
  Buf = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 2u * PAGE_SIZE, 'ffuB');
  if (W == NULL || Buf == NULL || Ram == NULL) kshim_fail("STUB", "test: cannot allocate the walk, the bounce buffer or the memory map");
  RtlZeroMemory(W, sizeof(*W));
  W->Root = RootPa & MCUPT_PA_MASK;
  W->Ram = Ram;

  Mdls0 = kshim_mem_mdls();
  ok = RkgDispBltReadVa(W, BLT_SYS_VA + 0x100u, BLT_SYS_ROW_BYTES, Buf, &Why);
  Match = TRUE;
  for (i = 0; ok && i < BLT_SYS_ROW_BYTES; i++) {
    if (Buf[i] != (UCHAR)(0xA0u + ((i + 0x100u) & 0x1Fu))) {
      Match = FALSE;
    }
  }
  KCHECK(ok && Match, "4: a row is read by physical address (status says %s), bytes %02x..%02x", Why, Buf[0], Buf[BLT_SYS_ROW_BYTES - 1]);
  KCHECK(kshim_mem_mdls() == Mdls0, "4: the read builds no MDL (%lu -> %lu; the path is MmCopyMemory, not a mapping)",
         (unsigned long)Mdls0, (unsigned long)kshim_mem_mdls());

  // 跨页：一次读两页（页内的续块走同一条路，同一个物理页被读两遍——叶表 512 项都指向同一页）
  ok = RkgDispBltReadVa(W, BLT_SYS_VA, 2u * PAGE_SIZE, Buf, &Why);
  KCHECK(ok, "4: a read that spans two pages is chunked per page (status says %s)", Why);

  // 两块内存之间的空页：在物理内存表里，但没有块，MmCopyMemory 拷不全 → 判失败（同 bstor.c 的先例）
  t[0].Va[BLT_SYS_LEAF_IDX] = MCUPT_DESC_TABLE | GapPa;
  W->Leaf = 0;                                     // 改了叶表：清掉走表缓存的叶表页，否则读的是缓存里的旧项
  ok = RkgDispBltReadVa(W, BLT_SYS_VA, PAGE_SIZE, Buf, &Why);
  KCHECK(!ok && strcmp(Why, "the physical copy came back short") == 0,
         "4: a page between two allocations fails the read ('%s'): the caller writes nothing", Why);

  // 512 GiB：不在物理内存表里（先拒，不去读）
  t[0].Va[BLT_SYS_LEAF_IDX] = MCUPT_DESC_TABLE | BLT_SYS_FAR_PA;
  W->Leaf = 0;                                     // 改了叶表：清掉走表缓存的叶表页，否则读的是缓存里的旧项
  ok = RkgDispBltReadVa(W, BLT_SYS_VA, PAGE_SIZE, Buf, &Why);
  KCHECK(!ok && strcmp(Why, "system memory page is not in the managed physical memory") == 0,
         "4: a page outside the memory map ('%s')", Why);

  // 2^40：超出 GPU 可寻址范围
  t[0].Va[BLT_SYS_LEAF_IDX] = MCUPT_DESC_TABLE | MCUPT_OA_LIMIT;
  W->Leaf = 0;                                     // 改了叶表：清掉走表缓存的叶表页，否则读的是缓存里的旧项
  ok = RkgDispBltReadVa(W, BLT_SYS_VA, PAGE_SIZE, Buf, &Why);
  KCHECK(!ok && strcmp(Why, "system memory page is above the GPU address limit") == 0,
         "4: a page at the 40-bit limit ('%s')", Why);

  // 无效项：走表就读不出这一页
  t[0].Va[BLT_SYS_LEAF_IDX] = 0;
  W->Leaf = 0;                                     // 改了叶表：清掉走表缓存的叶表页，否则读的是缓存里的旧项
  ok = RkgDispBltReadVa(W, BLT_SYS_VA, PAGE_SIZE, Buf, &Why);
  KCHECK(!ok && strcmp(Why, "system memory page not mapped") == 0, "4: an invalid leaf entry ('%s')", Why);

  ExFreePool(Buf);
  ExFreePool(W);
  ExFreePool(Ram);
  for (i = 0; i < 4; i++) {
    BltPtFree(&t[i]);
  }
  BltPtFree(&Src);
  BltPtFree(&Next);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 第 3 版两平面翻页的提前返回分支：叠加层的完成记账与 500 ms 守护 -------------------------------------------
// 盘中现场（20261216-1521 的 VK-WSI-HWP:path/hw）：2-plane MPO（层 0 主面 + 层 1 叠加层）落在 RkgDispFlipApply
// 的提前返回分支（桌面描述配不上 → HOLD、分配与提交模式不兼容 → Downgrade、两个口都关着 → PortOff）。修前这些
// 分支只给层 0 记了完成：叠加层的编号既不进已生效的一笔、也不进待生效的一笔，RkgDispMpo3Run 仍按"收下"调
// RkgDispMpoCallRecord，把层 1 的编号记进 500 ms 守护的 MpoAccId；垂直同步没有可报的叠加层，约 2 s 后系统按
// 翻页队列超时进入 Flip TDR（CollectDbgInfo 0x117 → ResetFromTimeout）。
// 判据：HOLD 与 Downgrade 两支里叠加层进已扫的一笔（MpoScanId[0][1]），这一笔被拒（MpoAccId 保持 0、不写 flip3
// pass 行、写一条 "recorded as scanned" 的拒绝行、Mpo3Count 不加）；PortOff 一支按写点同一口径直接记已扫、不置
// 拒绝（Mpo3Count 加 1、MpoAccId 记下这一层，层 0 仍进待生效的一笔）。
// 说明：RkgDispFlipApply 里 Call == NULL 的兜底一支（RkgDispMpoRecordScanned）没有能从 DDI 入口构造的调用——两个
// 多平面入口都带调用记录，普通翻页没有叠加层；它走的就是 PortOff 那一支用的同一个函数，第三段因此也覆盖了它。
static NTSTATUS Mpo3TwoPlanes(PGPU_DEVICE Dev, HANDLE DeskAlloc, ULONG64 DeskAddr, ULONG64 DeskId, HANDLE OvAlloc,
                              ULONG64 OvAddr, ULONG64 OvId)
{
  MPO3_CALL c;

  RtlZeroMemory(&c, sizeof c);
  Mpo3Plane(&c, 0, 0, TRUE, DeskId, DeskAlloc, DeskAddr);
  Mpo3Plane(&c, 1, 1, TRUE, OvId, OvAlloc, OvAddr);
  return Mpo3(&c, Dev);
}

static ULONG64 ScanOfLayer1(PRKG_DISP Disp)
{
  return (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoScanId[0][1], 0, 0);
}

static ULONG64 AccOfLayer1(PRKG_DISP Disp)
{
  return (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoAccId[0][1], 0, 0);
}

static BOOLEAN Layer1Pended(PRKG_DISP Disp)
{
  return ((ULONG)InterlockedCompareExchange(&Disp->Plane.MpoPendLayers[0], 0, 0) & 2u) != 0u;
}

static VOID TestMpo3EarlyExitOverlays(VOID)
{
  KmdCaseBegin("disp-mpo3-early-exit-overlays");

  // 1. HOLD：本口桌面窗口的描述属于比本源当前提交更晚的一次提交（#2 > #1），RkgDispCalcDeskFlipPlan 判 HOLD，
  //    WriteMask 清零，这一笔一个口都不写，落到"有口配不上描述、其余的口也不写"那一支。
  {
    DISP_RIG R;
    LONG     Mpo3Before;
    ULONG    Mark;
    NTSTATUS St;
    ULONG64  Scan;
    ULONG64  Acc;
    BOOLEAN  Pended;
    LARGE_INTEGER Wait;
    const char *Pass;
    const char *Late;
    const char *Refused;
    HANDLE   Ov;

    DispRigUp(&R);
    PRKG_DISP Disp = R.Disp;
    Ov = OverlayAllocCreate(R.Dev);
    Mpo3Before = InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0);
    Mark = KmdLogMark();
    Disp->FirstPortModeset = 1;
    InterlockedExchange64(&Disp->Port0.Port0Win,
                          (LONG64)RkgDispCalcPort0WinPack(BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH));
    InterlockedExchange(&Disp->Port0.Port0WantSeq, 2);
    St = Mpo3TwoPlanes(R.Dev, NULL, BOARD_FLIP_AP_ADDR, BOARD_MPO_DESK_OFF_ID + 3, Ov, BOARD_FLIP_AP_ADDR_PREV,
                       BOARD_MPO_OVL_ON_ID);
    Scan = ScanOfLayer1(Disp);
    Acc = AccOfLayer1(Disp);
    Pended = Layer1Pended(Disp);
    // 500 ms 之后的一张垂直同步：修前守护会把叠加层的编号写成"handed over … not reported"一行。
    Wait.QuadPart = -6000000ll;
    KeDelayExecutionThread(KernelMode, FALSE, &Wait);
    (VOID)Vsync(R.Dev);
    Pass = KmdLogFind(Mark, "pass #");
    Late = KmdLogFind(Mark, "was handed over");
    Refused = KmdLogFind(Mark, "recorded as scanned");
    KCHECK(St == STATUS_SUCCESS && Scan == BOARD_MPO_OVL_ON_ID && Pended == FALSE && Acc == 0 &&
             InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0) == Mpo3Before && Pass == NULL && Late == NULL &&
             Refused != NULL,
           "hold (desk description commit #2, source commit #1, overlay id %llu): status 0x%08lx, layer 1 scanned %llu (want %llu), "
           "layer 1 pended %u (want 0), watchdog acc id %llu (want 0), Mpo3Count %ld (want %ld), flip3 pass line %u (want 0), "
           "handed-over line %u (want 0), refused line %u (want 1)%s%s",
           BOARD_MPO_OVL_ON_ID, St, Scan, BOARD_MPO_OVL_ON_ID, (UINT)Pended, Acc,
           InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0), Mpo3Before, (UINT)(Pass != NULL), (UINT)(Late != NULL),
           (UINT)(Refused != NULL), Pass ? "; pass: " : "", Pass ? Pass : "");
    OverlayAllocDestroy(R.Dev, Ov);
    DispRigDown(&R);
    kshim_mmio_reset();                 // 下一段的 DispRigUp 重新登记 VOP2 窗口（同名窗口不能重叠）
  }

  // 2. Downgrade：层 0 的分配记录是 960x540 的叠加分配，与提交模式 1920x1080 不兼容。桌面窗口按"只写地址"
  //    通过（没有描述、线性），随后落到"每帧翻页核对不兼容"那一支：不写任何口、不拒绝、照旧完成。
  {
    DISP_RIG R;
    LONG     Mpo3Before;
    ULONG    Mark;
    NTSTATUS St;
    ULONG64  Scan;
    ULONG64  Acc;
    BOOLEAN  Pended;
    LARGE_INTEGER Wait;
    const char *Pass;
    const char *Late;
    const char *Refused;
    HANDLE   Ov;

    DispRigUp(&R);
    PRKG_DISP Disp = R.Disp;
    Ov = OverlayAllocCreate(R.Dev);
    Mpo3Before = InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0);
    Mark = KmdLogMark();
    St = Mpo3TwoPlanes(R.Dev, Ov, BOARD_FLIP_AP_ADDR, BOARD_MPO_DESK_OFF_ID + 4, Ov, BOARD_FLIP_AP_ADDR_PREV,
                       BOARD_MPO_OVL_ON_ID + 1);
    Scan = ScanOfLayer1(Disp);
    Acc = AccOfLayer1(Disp);
    Pended = Layer1Pended(Disp);
    Wait.QuadPart = -6000000ll;
    KeDelayExecutionThread(KernelMode, FALSE, &Wait);
    (VOID)Vsync(R.Dev);
    Pass = KmdLogFind(Mark, "pass #");
    Late = KmdLogFind(Mark, "was handed over");
    Refused = KmdLogFind(Mark, "recorded as scanned");
    KCHECK(St == STATUS_SUCCESS && Scan == BOARD_MPO_OVL_ON_ID + 1 && Pended == FALSE && Acc == 0 &&
             InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0) == Mpo3Before && Pass == NULL && Late == NULL &&
             Refused != NULL,
           "downgrade (960x540 allocation against the 1920x1080 mode, overlay id %llu): status 0x%08lx, layer 1 scanned %llu "
           "(want %llu), layer 1 pended %u (want 0), watchdog acc id %llu (want 0), Mpo3Count %ld (want %ld), flip3 pass "
           "line %u (want 0), handed-over line %u (want 0), refused line %u (want 1)",
           BOARD_MPO_OVL_ON_ID + 1, St, Scan, BOARD_MPO_OVL_ON_ID + 1, (UINT)Pended, Acc,
           InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0), Mpo3Before, (UINT)(Pass != NULL), (UINT)(Late != NULL),
           (UINT)(Refused != NULL));
    OverlayAllocDestroy(R.Dev, Ov);
    DispRigDown(&R);
    kshim_mmio_reset();                 // 下一段的 DispRigUp 重新登记 VOP2 窗口（同名窗口不能重叠）
  }

  // 3. PortOff：本口在翻页事件表里按"关着"处置（只记地址、不写寄存器）。层 0 进待生效的一笔；叠加层照写点
  //    同一口径直接记成已扫，不置拒绝——入口照旧按"收下"记录，Mpo3Count 加 1。
  {
    DISP_RIG R;
    LONG     Mpo3Before;
    ULONG    Mark;
    NTSTATUS St;
    ULONG64  Scan;
    ULONG64  Acc;
    BOOLEAN  Pended;
    const char *Pass;
    const char *Late;
    HANDLE   Ov;

    DispRigUp(&R);
    PRKG_DISP Disp = R.Disp;
    Ov = OverlayAllocCreate(R.Dev);
    InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 1);
    Mpo3Before = InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0);
    Mark = KmdLogMark();
    St = Mpo3TwoPlanes(R.Dev, NULL, BOARD_FLIP_AP_ADDR, BOARD_MPO_DESK_OFF_ID + 5, Ov, BOARD_FLIP_AP_ADDR_PREV,
                       BOARD_MPO_OVL_ON_ID + 2);
    Scan = ScanOfLayer1(Disp);
    Acc = AccOfLayer1(Disp);
    Pended = Layer1Pended(Disp);
    (VOID)Vsync(R.Dev);                  // 通过行与拒绝行都在日志环里，由 DPC 写出
    Pass = KmdLogFind(Mark, "pass #");
    Late = KmdLogFind(Mark, "was handed over");
    KCHECK(St == STATUS_SUCCESS && Scan == BOARD_MPO_OVL_ON_ID + 2 && Pended == FALSE && Acc == BOARD_MPO_OVL_ON_ID + 2 &&
             InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0) == Mpo3Before + 1 && Pass != NULL && Late == NULL,
           "port off (overlay id %llu): status 0x%08lx, layer 1 scanned %llu (want %llu), layer 1 pended %u (want 0), watchdog "
           "acc id %llu (want %llu: the call is accepted, not refused), Mpo3Count %ld (want %ld), flip3 pass line %u (want 1), "
           "handed-over line %u (want 0)",
           BOARD_MPO_OVL_ON_ID + 2, St, Scan, BOARD_MPO_OVL_ON_ID + 2, (UINT)Pended, Acc, BOARD_MPO_OVL_ON_ID + 2,
           InterlockedCompareExchange(&Disp->PlaneDiag.Mpo3Count, 0, 0), Mpo3Before + 1, (UINT)(Pass != NULL), (UINT)(Late != NULL));
    OverlayAllocDestroy(R.Dev, Ov);
    DispRigDown(&R);
    kshim_mmio_reset();                 // 下一段的 DispRigUp 重新登记 VOP2 窗口（同名窗口不能重叠）
  }

  KmdCaseEnd();
}

// ---- 热装遗留的本口桌面窗口：preflight 关掉它之后，随后的一次绑定才能成功 -----------------------------------------
// 现场（20261216-1515 的 install klog）：热装卸载旧驱动时 port 1 交回固件帧缓冲（CLUSTER1 win_en = 1）而不清
// 使能位；新驱动启动的 RkgDispPort1Preflight 检出 hdmi1_free 缺失，收尾走 RkgDispLayerUnbind，而它按
// Disp->Desk.LayerEntry.On 判"本口没绑"直接返回，硬件窗口一直开着。随后的 SetVidPnSourceVisibility 调
// RkgDispPort1Bind 读到 win_en = 1，命中 "already enabled by someone else" 返回 FALSE，Disp->Port1.Port1LayerBound 永久 0。
// 判据：preflight 在这一步里关掉遗留窗口（CLUSTER1 的使能位读回 0），日志写出关窗那一行；随后按点亮之后的同一份
// 状态调 RkgDispPort1Bind 绑成（Port1LayerBound = 1，没有 "already enabled" 行）。修前绑定走到 already enabled 一支。
static VOID TestPort1PreflightLeftoverWindow(VOID)
{
  DISP_RIG            R;
  RKG_DISP_WIN_GEOM   Geom;
  RKG_DISP_EDID_MODE  Mode;
  RKG_DISP_PORT1_PREP Prep;
  CHAR                Verdict[160];
  ULONG64             Cl1Ctrl;
  BOOLEAN             Ready;
  ULONG               Mark;
  ULONG               CtrlAfter;
  ULONG               BoundLine;
  ULONG               Already;

  KmdCaseBegin("disp-port1-preflight-leftover-window");
  Port1RigUp(&R);
  PRKG_DISP Disp = R.Disp;
  // preflight 读的五段寄存器窗口（CRU、PMU1、PMU1CRU、SYS_GRF、VOP_GRF）：写成"时钟门全开、VO1 电源域就绪、
  // HPD 为高"的样子，唯一缺项是 hdmi1_en（热装留下的接口使能位）。
  (VOID)kshim_mmio_add("cru", RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("pmu1", RKG_DISP_PMU1_PHYS, RKG_DISP_PMU1_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("pmu1cru", RKG_DISP_PMU1CRU_PHYS, RKG_DISP_PMU1CRU_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("sysgrf", RKG_DISP_SYS_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("vopgrf", RKG_DISP_VOP_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + RKG_DISP_PMU1_PWR_OFF, 0);
  kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + RKG_DISP_PMU1_STATUS_OFF, (ULONG)(1u << RKG_DISP_PMU1_PD_VO1_ST_BIT));
  kshim_mmio_poke32(RKG_DISP_SYS_GRF_PHYS + RKG_DISP_SYS_GRF_SOC_STATUS1_OFF,
                    (ULONG)(1u << RKG_DISP_SYS_GRF_HDMI1_HPD_BIT));
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_DSP_IF_EN), RKG_DISP_VOP2_DSP_IF_HDMI1_EN);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  // 热装留下的本口桌面窗口：记录是 CLUSTER1，硬件 WIN_CTRL0 的使能位是 1（旧驱动卸载时没清）。
  InterlockedExchange((volatile LONG *)&Disp->Desk.DeskWin[RKG_DISP_PORT1], (LONG)RKG_DISP_WIN_CLUSTER1);
  Cl1Ctrl = WinReg(RKG_DISP_WIN_CLUSTER1, FALSE);
  kshim_mmio_poke32(Cl1Ctrl, RKG_DISP_LAYER_WIN_EN);
  Mark = KmdLogMark();
  Ready = RkgDispPort1Preflight(Disp, Verdict, sizeof(Verdict), &Prep);
  CtrlAfter = kshim_mmio_peek32(Cl1Ctrl);
  KCHECK(Ready && strcmp(Verdict, "ready") == 0 && Prep.CleanupRan && Prep.ClearRan && (CtrlAfter & RKG_DISP_LAYER_WIN_EN) == 0 &&
           KmdLogFind(Mark, "leftover desktop window") != NULL &&
           KmdLogFind(Mark, "closed before the device-stop cleanup") != NULL,
         "port 1 preflight with a leftover CLUSTER1 window (hdmi1_en set, everything else ready): ready %u, verdict \"%s\", "
         "cleanup %u, clear %u, CLUSTER1 win_ctrl 0x%08lx (want WIN_EN clear), closure logged %u",
         (UINT)Ready, Verdict, (UINT)Prep.CleanupRan, (UINT)Prep.ClearRan, (ULONG)CtrlAfter,
         (UINT)(KmdLogFind(Mark, "leftover desktop window") != NULL));
  // 点亮之后的同一份状态（SetMode 成功 + 提交记下窗口描述 + 同号提交的扫描地址），再由绑定入口按描述开窗。
  // VpEntry 的 Stage 被上面的收尾交回待机时清 0，这里按点亮之后的那一档写回（RkgDispVpLit 看它）。
  Disp->Port1.Port1AppliedValid = 1;
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;
  RtlZeroMemory(&Mode, sizeof Mode);
  Mode.ClockKhz = 148500u;
  Mode.HDisplay = (uint16_t)BOARD_FLIP_WIDTH;
  Mode.HSyncStart = (uint16_t)(BOARD_FLIP_WIDTH + 80u);
  Mode.HSyncEnd = (uint16_t)(BOARD_FLIP_WIDTH + 160u);
  Mode.HTotal = 2200u;
  Mode.VDisplay = (uint16_t)BOARD_FLIP_HEIGHT;
  Mode.VSyncStart = (uint16_t)(BOARD_FLIP_HEIGHT + 5u);
  Mode.VSyncEnd = (uint16_t)(BOARD_FLIP_HEIGHT + 8u);
  Mode.VTotal = 1125u;
  Disp->Port1.Port1Applied = Mode;
  RkgDispCalcGeomIdentity(BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH, &Geom);
  Disp->Port1.Port1Geom = Geom;
  Disp->Port1.Port1GeomValid = 1;
  InterlockedExchange(&Disp->Port1.Port1WantSeq, InterlockedCompareExchange(&Disp->Src[0].CommitSeq, 0, 0));
  InterlockedExchange(&Disp->Src[0].ScanSeq, 1);
  InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, (LONG64)BOARD_FLIP_AP_ADDR);
  InterlockedExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT1].Connected, 1);
  Mark = KmdLogMark();
  RkgDispPort1Bind(Disp, 0, "preflight test");
  BoundLine = (ULONG)(KmdLogFind(Mark, "desktop bound to vp1") != NULL);
  Already = (ULONG)(KmdLogFind(Mark, "already enabled") != NULL);
  KCHECK(Disp->Port1.Port1LayerBound == 1 && BoundLine != 0 && Already == 0,
         "port 1 bind after the preflight closed the leftover window: layer bound %lu (want 1), bound line %lu (want 1), "
         "already-enabled line %lu (want 0)", (ULONG)Disp->Port1.Port1LayerBound, BoundLine, Already);
  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 扫描地址三道防线与停机清黑拒绝（BUGCHECK 0x1A 0x1233/0x40001） ------------------------------------------------
// ESMART2 读回落在 Windows 管理的 RAM 内时不能接管；有易失记录时恢复记录里的原 FwScanPa 与几何，没有记录时拒绝接管
// （FwScanPa = 0、日志写清候选与命中的 RAM 段）；清黑出口遇到落在 RAM 内的地址时返回 FALSE 且不映射、不清零。
typedef struct {
  uint64_t Base;
  uint64_t Len;
} DISP_FAKE_RAM;

// 从 kshim 的假物理地址空间取一段确实在物理内存表里的范围（MmGetPhysicalMemoryRanges 返回的 [0x10000000, g_pa_next)）。
static BOOLEAN DispFakeRam(DISP_FAKE_RAM *R)
{
  PPHYSICAL_MEMORY_RANGE Ram;
  BOOLEAN                Ok = FALSE;

  R->Base = 0ull;
  R->Len = 0ull;
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram != NULL) {
    R->Base = (uint64_t)Ram[0].BaseAddress.QuadPart;
    R->Len = (uint64_t)Ram[0].NumberOfBytes.QuadPart;
    Ok = (R->Base != 0ull && R->Len >= PAGE_SIZE) ? TRUE : FALSE;
    ExFreePool(Ram);
  }
  return Ok;
}

// 1. ESMART2 读回在假 RAM 内：被拒绝，并从易失记录恢复原来的 FwScanPa 与那一组几何。
static VOID TestScanAddrRamRejectStored(VOID)
{
  EDID_BOOT_RIG      R;
  DISP_FAKE_RAM      Ram;
  RKG_DISP_SCAN_TAKE Take;
  ULONG64            Mst = 0;
  ULONG              DspCtrl = 0;
  ULONG              Mark;
  ULONG              Leak0;
  uint64_t           FakePa;
  uint64_t           HitBase = 0ull;
  uint64_t           HitLen = 0ull;
  NTSTATUS           St;
  BOOLEAN            Have;
  UCHAR              RegBuf[RKG_DISP_FWSCAN_BYTES];
  ULONG              RegBytes;
  static const UCHAR LastSentinel[4] = { 0x11u, 0x22u, 0x33u, 0x44u };
  UCHAR              LastRead[4];

  KmdCaseBegin("disp-scan-ram-reject-stored");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  Have = DispFakeRam(&Ram);
  FakePa = (Ram.Base + PAGE_SIZE - 1u) & ~(uint64_t)(PAGE_SIZE - 1u);
  KCHECK(Have && FakePa < Ram.Base + Ram.Len,
         "fake RAM range [0x%016llx, +0x%016llx) gives candidate 0x%016llx", (ULONGLONG)Ram.Base, (ULONGLONG)Ram.Len,
         (ULONGLONG)FakePa);
  if (!Have || FakePa >= Ram.Base + Ram.Len) {
    EdidRigDown(&R);
    KmdCaseEnd();
    return;
  }
  KCHECK(RkgDispPaRamCheck(FakePa, PAGE_SIZE, &HitBase, &HitLen) == RKG_DISP_RAM_OVERLAPS && HitBase <= FakePa &&
         HitLen != 0ull, "RkgDispPaRamCheck reports overlap at 0x%016llx with segment [0x%016llx, +0x%016llx)",
         (ULONGLONG)FakePa, (ULONGLONG)HitBase, (ULONGLONG)HitLen);
  HitBase = 0ull;
  HitLen = 0ull;
  KCHECK(RkgDispPaRamCheck(BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN, &HitBase, &HitLen) == RKG_DISP_RAM_NO_OVERLAP &&
         HitBase == 0ull && HitLen == 0ull,
         "RkgDispPaRamCheck accepts the real firmware window 0x%016llx + 0x%llx", (ULONGLONG)BOARD_FW_SCAN_PA,
         (ULONGLONG)BOARD_FW_SCAN_LEN);

  // 打开假设备硬件键的易失子键：Save/Load 走真正的 ZwCreateKey/ZwSetValueKey/ZwQueryValueKey 路径，不再只靠内存副本。
  KmdDevRegEnable(TRUE);
  KCHECK(KmdDevRegSetValue(L"Last", REG_BINARY, LastSentinel, sizeof LastSentinel) != FALSE,
         "sentinel Last handback value present before the scan record is saved");
  RkgDispScanRecordSave(R.Dev, BOARD_FW_SCAN_PA, BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH, BOARD_FLIP_FORMAT);
  RegBytes = KmdDevRegValue(L"FirmwareScan", RegBuf, sizeof RegBuf);
  KCHECK(RegBytes == RKG_DISP_FWSCAN_BYTES && RkgDispCalcFwScanWhy(RegBuf, RegBytes) == RKG_DISP_FWSCAN_WHY_OK,
         "FirmwareScan is written to the volatile device subkey as one %u-byte record (got %lu bytes, why %u)",
         (unsigned)RKG_DISP_FWSCAN_BYTES, (ULONG)RegBytes,
         RkgDispCalcFwScanWhy((RegBytes != 0u) ? RegBuf : NULL, RegBytes));
  KCHECK(KmdDevRegValue(L"Last", LastRead, sizeof LastRead) == sizeof LastSentinel &&
         memcmp(LastRead, LastSentinel, sizeof LastSentinel) == 0,
         "saving FirmwareScan leaves the existing Last handback value untouched");
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_MST_OFF_PORT0), (ULONG)FakePa);
  RkgDispVop2ReadPort0(R.Disp, &Mst, &DspCtrl);
  Mark = KmdLogMark();
  Leak0 = kshim_mem_outstanding();
  St = RkgDispScanAddrTake(R.Dev, Mst, 0, &Take);
  KCHECK(Mst == FakePa, "esmart2 mst readback 0x%016llx equals the fake RAM candidate (dsp_ctrl 0x%08lx)",
         (ULONGLONG)Mst, DspCtrl);
  KCHECK(St == STATUS_SUCCESS && Take.Pa == BOARD_FW_SCAN_PA && Take.Source == RKG_DISP_SCAN_SRC_STORED &&
         Take.Save == 0u && Take.Record.Pa == BOARD_FW_SCAN_PA && R.Disp->Post.FwScanPa == BOARD_FW_SCAN_PA &&
         InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].ScanPa, 0, 0) == (LONG64)BOARD_FW_SCAN_PA &&
         InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].PendingPa, 0, 0) == 0,
         "esmart2 readback in RAM rejected, restored from the volatile record: status 0x%08lx, taken 0x%016llx source %u "
         "save %u, FwScanPa 0x%016llx, Src[0] scan 0x%016llx pending %lld", (ULONG)St, (ULONGLONG)Take.Pa, Take.Source,
         Take.Save, (ULONGLONG)R.Disp->Post.FwScanPa,
         (ULONGLONG)InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].ScanPa, 0, 0),
         InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].PendingPa, 0, 0));
  KCHECK(R.Disp->Post.AcquireInfo.Width == BOARD_FLIP_WIDTH && R.Disp->Post.AcquireInfo.Height == BOARD_FLIP_HEIGHT &&
         R.Disp->Post.AcquireInfo.Pitch == BOARD_FLIP_PITCH && R.Disp->Post.AcquireInfo.ColorFormat == BOARD_FLIP_FORMAT &&
         (uint64_t)R.Disp->Post.AcquireInfo.PhysicAddress.QuadPart == BOARD_FW_SCAN_PA,
         "stored record geometry adopted: %lux%lu pitch %lu fmt %lu pa 0x%016llx",
         (ULONG)R.Disp->Post.AcquireInfo.Width, (ULONG)R.Disp->Post.AcquireInfo.Height, (ULONG)R.Disp->Post.AcquireInfo.Pitch,
         (ULONG)R.Disp->Post.AcquireInfo.ColorFormat, (ULONGLONG)R.Disp->Post.AcquireInfo.PhysicAddress.QuadPart);
  KCHECK(KmdLogFind(Mark, "scan address candidate esmart2 mst") != NULL &&
         KmdLogFind(Mark, "overlaps Windows physical memory segment") != NULL &&
         KmdLogFind(Mark, "port 0 taken over: the per-boot record") != NULL,
         "the esmart2 RAM rejection and the record recovery are logged");
  KCHECK(kshim_mem_outstanding() == Leak0,
         "RkgDispScanAddrTake freed every pool block it allocated: %lu -> %lu", Leak0, kshim_mem_outstanding());
  EdidRigDown(&R);
  KmdCaseEnd();
}

// 2. 没有易失备份且 ESMART2 读回落在假 RAM 内：拒绝接管，FwScanPa = 0，日志写明候选、RAM 段与原因。
static VOID TestScanAddrRamRejectNoBackup(VOID)
{
  EDID_BOOT_RIG      R;
  DISP_FAKE_RAM      Ram;
  RKG_DISP_SCAN_TAKE Take;
  ULONG64            Mst = 0;
  ULONG              DspCtrl = 0;
  ULONG              Mark;
  ULONG              Leak0;
  uint64_t           FakePa;
  NTSTATUS           St;
  BOOLEAN            Have;

  KmdCaseBegin("disp-scan-ram-reject-no-backup");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  Have = DispFakeRam(&Ram);
  FakePa = (Ram.Base + PAGE_SIZE - 1u) & ~(uint64_t)(PAGE_SIZE - 1u);
  KCHECK(Have && FakePa < Ram.Base + Ram.Len,
         "fake RAM range [0x%016llx, +0x%016llx) gives candidate 0x%016llx", (ULONGLONG)Ram.Base, (ULONGLONG)Ram.Len,
         (ULONGLONG)FakePa);
  if (!Have || FakePa >= Ram.Base + Ram.Len) {
    EdidRigDown(&R);
    KmdCaseEnd();
    return;
  }
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_MST_OFF_PORT0), (ULONG)FakePa);
  RkgDispVop2ReadPort0(R.Disp, &Mst, &DspCtrl);
  Mark = KmdLogMark();
  Leak0 = kshim_mem_outstanding();
  St = RkgDispScanAddrTake(R.Dev, Mst, 0, &Take);
  KCHECK(Mst == FakePa, "esmart2 mst readback 0x%016llx equals the fake RAM candidate (dsp_ctrl 0x%08lx)",
         (ULONGLONG)Mst, DspCtrl);
  KCHECK(St == STATUS_UNSUCCESSFUL && Take.Pa == 0ull && Take.Source == RKG_DISP_SCAN_SRC_NONE &&
         R.Disp->Post.FwScanPa == 0ull &&
         InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].ScanPa, 0, 0) == 0 &&
         InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].PendingPa, 0, 0) == 0,
         "no backup and a RAM candidate: status 0x%08lx (want 0x%08lx), taken 0x%016llx source %u, FwScanPa 0x%016llx, "
         "Src[0] scan 0x%016llx pending %lld", (ULONG)St, (ULONG)STATUS_UNSUCCESSFUL, (ULONGLONG)Take.Pa, Take.Source,
         (ULONGLONG)R.Disp->Post.FwScanPa,
         (ULONGLONG)InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].ScanPa, 0, 0),
         InterlockedCompareExchange64((volatile LONG64 *)&R.Disp->Src[0].PendingPa, 0, 0));
  KCHECK(KmdLogFind(Mark, "scan address candidate esmart2 mst") != NULL &&
         KmdLogFind(Mark, "overlaps Windows physical memory segment") != NULL &&
         KmdLogFind(Mark, "port 0 takeover skipped") != NULL &&
         KmdLogFind(Mark, "source 0 has no scan address") != NULL,
         "the rejection names the esmart2 candidate, the RAM segment and the skip reason");
  KCHECK(kshim_mem_outstanding() == Leak0,
         "RkgDispScanAddrTake leaked no pool block on the refusal: %lu -> %lu", Leak0, kshim_mem_outstanding());
  EdidRigDown(&R);
  KmdCaseEnd();
}

// 3. 清黑出口遇到落在假 RAM 内的 FwScanPa：返回 FALSE，不调 MmMapIoSpaceEx（窗口未被清零）、日志写 E。
static VOID TestPostClearFwRamRefused(VOID)
{
  EDID_BOOT_RIG        R;
  DISP_FAKE_RAM        Ram;
  RKG_DISP_POST_CLEAN  Clear;
  ULONG                Trace0;
  ULONG                Map0;
  ULONG                Leak0;
  ULONG                Mark;
  uint64_t             FakePa;
  BOOLEAN              Ok;
  BOOLEAN              Have;

  KmdCaseBegin("disp-post-clear-fw-ram-refused");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  Have = DispFakeRam(&Ram);
  FakePa = (Ram.Base + PAGE_SIZE - 1u) & ~(uint64_t)(PAGE_SIZE - 1u);
  KCHECK(Have && FakePa < Ram.Base + Ram.Len,
         "fake RAM range [0x%016llx, +0x%016llx) gives candidate 0x%016llx", (ULONGLONG)Ram.Base, (ULONGLONG)Ram.Len,
         (ULONGLONG)FakePa);
  if (!Have || FakePa >= Ram.Base + Ram.Len) {
    EdidRigDown(&R);
    KmdCaseEnd();
    return;
  }
  // 在这段 RAM 上登记一个 MMIO 窗口：若清黑出口不核物理内存就映射，MmMapIoSpaceEx 会成功并把标记清零。
  (VOID)kshim_mmio_add("fake_ram", FakePa, PAGE_SIZE, NULL, NULL, NULL);
  kshim_mmio_poke32(FakePa, 0xA5A5A5A5u);
  R.Disp->Post.FwScanPa = FakePa;
  RtlZeroMemory(&Clear, sizeof(Clear));
  Clear.RowBytes = 16u;
  Clear.Pitch = 16u;
  Clear.Rows = 1u;
  Clear.Bytes = 16ull;
  Trace0 = kshim_mmio_trace_count();
  Map0 = kshim_mmio_map_count();
  Leak0 = kshim_mem_outstanding();
  Mark = KmdLogMark();
  Ok = RkgDispPostClearFw(R.Disp, &Clear);
  KCHECK(Ok == FALSE && kshim_mmio_peek32(FakePa) == 0xA5A5A5A5u && kshim_mmio_trace_count() == Trace0 &&
         kshim_mmio_map_count() == Map0 && kshim_mem_outstanding() == Leak0,
         "clear of a RAM firmware framebuffer refused: returned %u (want 0), window marker 0x%08lx (want 0xA5A5A5A5), "
         "trace %lu -> %lu, maps %lu -> %lu, pool %lu -> %lu", (UINT)Ok, (ULONG)kshim_mmio_peek32(FakePa), Trace0,
         kshim_mmio_trace_count(), Map0, kshim_mmio_map_count(), Leak0, kshim_mem_outstanding());
  KCHECK(KmdLogFind(Mark, "refusing to map or clear firmware framebuffer") != NULL &&
         KmdLogFind(Mark, "overlaps Windows physical memory segment") != NULL &&
         KmdLogFind(Mark, "nothing written") != NULL,
         "the clear refusal logs the address, size, RAM segment and that nothing was written");
  EdidRigDown(&R);
  KmdCaseEnd();
}

// 4. 易失记录的纯函数（打包/解包/失败原因/兼容规则）与真设备子键路径：值先写进子键、Load 读子键；
// 子键里的值换了地址时 Load 用子键的（优先于内存副本）；子键清空后内存副本兜底；Destroy 后内存副本清掉。
static VOID TestFwScanRecordPureAndRegistry(VOID)
{
  EDID_BOOT_RIG        R;
  RKG_DISP_FWSCAN_REC  Rec;
  RKG_DISP_FWSCAN_REC  Alt;
  RKG_DISP_FWSCAN_REC  Got;
  UCHAR                Buf[RKG_DISP_FWSCAN_BYTES];
  UCHAR                Bad[RKG_DISP_FWSCAN_BYTES];
  UCHAR                AltBuf[RKG_DISP_FWSCAN_BYTES];
  UCHAR                RegBuf[RKG_DISP_FWSCAN_BYTES];
  ULONG                RegBytes;
  uint32_t             Bytes;
  uint32_t             AltBytes;
  int                  Same;

  KmdCaseBegin("disp-fwscan-record-pure-registry");
  if (!EdidRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  RtlZeroMemory(&Rec, sizeof Rec);
  Rec.Have = 1u;
  Rec.Width = BOARD_FLIP_WIDTH;
  Rec.Height = BOARD_FLIP_HEIGHT;
  Rec.Pitch = BOARD_FLIP_PITCH;
  Rec.ColorFormat = BOARD_FLIP_FORMAT;
  Rec.Pa = BOARD_FW_SCAN_PA;
  Bytes = RkgDispCalcFwScanPack(&Rec, Buf, sizeof Buf);
  RtlZeroMemory(&Got, sizeof Got);
  KCHECK(Bytes == RKG_DISP_FWSCAN_BYTES && RkgDispCalcFwScanWhy(Buf, Bytes) == RKG_DISP_FWSCAN_WHY_OK &&
         RkgDispCalcFwScanUnpack(Buf, Bytes, &Got) == 1u && Got.Have == 1u && Got.Width == Rec.Width &&
         Got.Height == Rec.Height && Got.Pitch == Rec.Pitch && Got.ColorFormat == Rec.ColorFormat &&
         Got.Pa == Rec.Pa,
         "FwScan record packs to %u bytes and unpacks to the same fields (packed %u, unpacked pa 0x%016llx)",
         (unsigned)RKG_DISP_FWSCAN_BYTES, (unsigned)Bytes, (ULONGLONG)Got.Pa);
  KCHECK(RkgDispCalcFwScanPack(&Rec, Buf, RKG_DISP_FWSCAN_BYTES - 1u) == 0u &&
         RkgDispCalcFwScanPack(NULL, Buf, sizeof Buf) == 0u &&
         RkgDispCalcFwScanPack(&Rec, NULL, sizeof Buf) == 0u,
         "pack rejects a short buffer and null arguments");
  RtlCopyMemory(Bad, Buf, sizeof Bad);
  Bad[0] ^= 0xFFu;
  KCHECK(RkgDispCalcFwScanWhy(Bad, RKG_DISP_FWSCAN_BYTES) == RKG_DISP_FWSCAN_WHY_MAGIC &&
         RkgDispCalcFwScanWhy(Buf, RKG_DISP_FWSCAN_BYTES - 1u) == RKG_DISP_FWSCAN_WHY_SHORT &&
         RkgDispCalcFwScanWhy(NULL, RKG_DISP_FWSCAN_BYTES) == RKG_DISP_FWSCAN_WHY_NULL,
         "Why names bad magic (%u), short value (%u) and null (%u)", RkgDispCalcFwScanWhy(Bad, sizeof Bad),
         RkgDispCalcFwScanWhy(Buf, sizeof Buf - 1u), RkgDispCalcFwScanWhy(NULL, sizeof Buf));
  RtlCopyMemory(Bad, Buf, sizeof Bad);
  Bad[4] ^= 0xFFu;
  KCHECK(RkgDispCalcFwScanWhy(Bad, sizeof Bad) == RKG_DISP_FWSCAN_WHY_VERSION, "Why names a bad version (%u)",
         RkgDispCalcFwScanWhy(Bad, sizeof Bad));
  RtlCopyMemory(Bad, Buf, sizeof Bad);
  Bad[8] ^= 0xFFu;
  KCHECK(RkgDispCalcFwScanWhy(Bad, sizeof Bad) == RKG_DISP_FWSCAN_WHY_LEN, "Why names a bad record length (%u)",
         RkgDispCalcFwScanWhy(Bad, sizeof Bad));
  RtlCopyMemory(Bad, Buf, sizeof Bad);
  Bad[12] = 0u;
  Bad[13] = 0u;
  Bad[14] = 0u;
  Bad[15] = 0u;
  RtlZeroMemory(&Got, sizeof Got);
  KCHECK(RkgDispCalcFwScanUnpack(Bad, sizeof Bad, &Got) == 0u && Got.Have == 0u && Got.Pa == 0ull,
         "Unpack rejects a record with Have = 0");
  KCHECK(RkgDispCalcFwScanCompatible(&Rec, BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH, BOARD_FLIP_FORMAT) == 1u &&
         RkgDispCalcFwScanCompatible(&Rec, 3840u, 2160u, 3840u * 4u, BOARD_FLIP_FORMAT) == 0u &&
         RkgDispCalcFwScanCompatible(&Rec, 3840u, 2160u, BOARD_FLIP_PITCH, BOARD_FLIP_FORMAT) == 0u &&
         RkgDispCalcFwScanCompatible(&Rec, 0u, 0u, 0u, 0u) == 1u,
         "Compatible accepts the same geometry and an empty current receipt, rejects a 4K active timing");
  RtlCopyMemory(&Alt, &Rec, sizeof Alt);
  Alt.Pitch = Alt.Width * 4u - 1u;
  KCHECK(RkgDispCalcFwScanCompatible(&Alt, BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH, BOARD_FLIP_FORMAT) == 0u &&
         Alt.Pitch != 0u,
         "Compatible rejects a record whose pitch is shorter than one row");

  // 真设备子键路径：Save 写到子键的 FirmwareScan（40 字节 REG_BINARY），Load 优先读它；子键换值即换地址。
  KmdDevRegEnable(TRUE);
  RkgDispScanRecordSave(R.Dev, BOARD_FW_SCAN_PA, BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH, BOARD_FLIP_FORMAT);
  RegBytes = KmdDevRegValue(L"FirmwareScan", RegBuf, sizeof RegBuf);
  RtlZeroMemory(&Got, sizeof Got);
  KCHECK(RegBytes == RKG_DISP_FWSCAN_BYTES && memcmp(RegBuf, Buf, RKG_DISP_FWSCAN_BYTES) == 0 &&
         RkgDispScanRecordLoad(R.Dev, &Got) == 1u && Got.Pa == BOARD_FW_SCAN_PA && Got.Width == BOARD_FLIP_WIDTH &&
         Got.Height == BOARD_FLIP_HEIGHT,
         "Save writes FirmwareScan to the volatile device subkey (%lu bytes) and Load reads it back (pa 0x%016llx)",
         (ULONG)RegBytes, (ULONGLONG)Got.Pa);
  RtlZeroMemory(&Alt, sizeof Alt);
  Alt.Have = 1u;
  Alt.Width = BOARD_FLIP_WIDTH;
  Alt.Height = BOARD_FLIP_HEIGHT;
  Alt.Pitch = BOARD_FLIP_PITCH;
  Alt.ColorFormat = BOARD_FLIP_FORMAT;
  Alt.Pa = 0xE0000000ull;
  AltBytes = RkgDispCalcFwScanPack(&Alt, AltBuf, sizeof AltBuf);
  Same = KmdDevRegSetValue(L"FirmwareScan", REG_BINARY, AltBuf, AltBytes) ? 1 : 0;
  RtlZeroMemory(&Got, sizeof Got);
  KCHECK(AltBytes == RKG_DISP_FWSCAN_BYTES && Same != 0 && RkgDispScanRecordLoad(R.Dev, &Got) == 1u &&
         Got.Pa == 0xE0000000ull,
         "Load prefers the volatile device subkey value over the in-memory copy (pa 0x%016llx)",
         (ULONGLONG)Got.Pa);
  KmdDevRegEnable(TRUE);   // 清空子键模拟下次开机，注册表读不到时内存副本兜底
  RtlZeroMemory(&Got, sizeof Got);
  KCHECK(RkgDispScanRecordLoad(R.Dev, &Got) == 1u && Got.Pa == BOARD_FW_SCAN_PA,
         "with an empty device subkey Load falls back to the in-memory copy (pa 0x%016llx)", (ULONGLONG)Got.Pa);
  KmdDevRegEnable(FALSE);
  RkgDispDestroy(R.Dev);
  RtlZeroMemory(&Got, sizeof Got);
  KCHECK(RkgDispScanRecordLoad(R.Dev, &Got) == 0u && Got.Pa == 0ull,
         "RkgDispDestroy forgets the in-memory copy (Load after destroy returns %u, pa 0x%016llx)",
         RkgDispScanRecordLoad(R.Dev, &Got), (ULONGLONG)Got.Pa);
  EdidRigDown(&R);
  KmdCaseEnd();
}

// ---- 显示外壳的判定双侧与寄存器副作用--------------------------------------------------------------------------
// 以下用例都直接核对 MMIO 写入值与结构体状态，不只依赖日志文本。

// 从 From 起第一次写 (Pa, Val) 的轨迹序号；没有回 -1。
static LONG WriteAt(ULONG64 Pa, ULONG64 Val, ULONG From)
{
  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e != NULL && e->Write && e->Pa == Pa && e->Value == Val) return (LONG)i;
  }
  return -1;
}

// VOP2 慢路径写组：先按顺序写 W 的各笔，再写本口 CFG_DONE；正常（CFG 位读回 0）一次轮询通过并返回 TRUE；
// 模拟 CFG_DONE 读回置位（不自清）时轮询 100 ms 超时返回 FALSE、Out 记下读回值与失败；MST 判据通过/超时，
// 以及只发不等（NOWAIT）、参数不合格、MST 校验成功与注入超时后的旧地址回滚。
static VOID TestVop2SettleBothSides(VOID)
{
  DISP_RIG              R;
  RKG_DISP_WIN_WRITE    W[3];
  RKG_DISP_VOP2_SETTLE  S;
  RKG_DISP_DESK_BUF     Buf;
  PRKG_DISP             Disp;
  BOOLEAN               Ok;
  BOOLEAN               Undone;
  NTSTATUS              St;
  ULONG                 Mark;
  ULONG64               T0;
  ULONG64               C0;
  ULONG64               C1;
  LONG                  I0;
  LONG                  I1;
  LONG                  I2;
  LONG                  IC;
  const ULONG64         Bg = VOP2_REG(RKG_DISP_VOP2_VP_DSP_BG(RKG_DISP_VP2));
  const ULONG64         Ovl = VOP2_REG(RKG_DISP_VOP2_OVL_CTRL);
  const ULONG64         Mst = VOP2_REG(RKG_DISP_MST_OFF_PORT0);
  const ULONG64         Cfg = VOP2_REG(RKG_DISP_VOP2_CFG_DONE);
  const ULONG           CfgVal = RKG_DISP_CFG_DONE_VP2;
  const ULONG           CfgBit = (ULONG)RKG_DISP_VOP2_CFG_DONE_BIT(RKG_DISP_PORT0);

  KmdCaseBegin("disp-vop2-settle-both-sides");
  DispRigUp(&R);
  Disp = R.Disp;
  KCHECK(Disp != NULL && Disp->Vop2 != NULL, "Vop2Settle rig: context %p, vop2 %p", Disp, Disp ? (PVOID)Disp->Vop2 : NULL);
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }

  // 1. 写组 3 笔（含同偏移的掩码合并）后提交，读回一致：按顺序写 BG(0x20010200) -> OVL_CTRL(3) -> BG(0x20000200) -> CFG_DONE。
  RtlZeroMemory(W, sizeof W);
  W[0].Off = RKG_DISP_VOP2_VP_DSP_BG(RKG_DISP_VP2);
  W[0].Mask = RKG_DISP_LAYER_ANY;
  W[0].Val = 0x20010200u;
  W[1].Off = RKG_DISP_VOP2_OVL_CTRL;
  W[1].Mask = RKG_DISP_LAYER_ANY;
  W[1].Val = 0x00000003u;
  W[2].Off = RKG_DISP_VOP2_VP_DSP_BG(RKG_DISP_VP2);
  W[2].Mask = 0x00FF00FFu;
  W[2].Val = 0u;
  T0 = kshim_mmio_trace_count();
  Ok = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, 3u, RKG_DISP_SETTLE_LOG | RKG_DISP_SETTLE_CHECK, 0u, "test",
                         NULL, &S);
  I0 = WriteAt(Bg, 0x20010200u, (ULONG)T0);
  I1 = WriteAt(Ovl, 0x00000003u, (ULONG)T0);
  I2 = WriteAt(Bg, 0x20000200u, (ULONG)T0);
  IC = WriteAt(Cfg, CfgVal, (ULONG)T0);
  KCHECK(Ok && S.Ok && S.Bad == 0u && S.Polls >= 1u && S.Last == 0u && S.CfgDone == 0u && I0 >= 0 && I1 > I0 &&
             I2 > I1 && IC > I2,
         "settle write group (3 writes + cfg_done): ret %u, Ok %u, Bad %lu, polls %lu, last 0x%08lx, cfg_done 0x%08lx, "
         "trace %ld < %ld < %ld < %ld (want >=0 and increasing)",
         (UINT)Ok, (UINT)S.Ok, S.Bad, S.Polls, S.Last, S.CfgDone, I0, I1, I2, IC);

  // 2. CFG_DONE 读回不清（预置端口 0 提交位 bit2）：轮询超时返回 FALSE，Out.Last/CfgDone 记读回位。
  kshim_mmio_poke32(Cfg, CfgBit);
  C0 = kshim_clock_now();
  Ok = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, NULL, 0u, 0u, 0u, NULL, NULL, &S);
  C1 = kshim_clock_now();
  KCHECK(!Ok && !S.Ok && S.Last == CfgBit && S.CfgDone == CfgBit && S.Polls > 1u && S.ElapsedMs >= 95u &&
             C1 - C0 >= 1000000ull,
         "settle CFG_DONE stuck (readback 0x%x): ret %u (want FALSE), Ok %u, last 0x%08lx (want 0x%lx), cfg_done "
         "0x%08lx, polls %lu, %lu ms, virtual %llu us (want 100 ms timeout)",
         CfgBit, (UINT)Ok, (UINT)S.Ok, S.Last, CfgBit, S.CfgDone, S.Polls, S.ElapsedMs, (unsigned long long)(C1 - C0) / 10ull);
  kshim_mmio_poke32(Cfg, 0u);

  // 3. MST 判据校验通过：写 MST = Pa 后读回等于 Pa，一次轮询返回 TRUE。
  kshim_mmio_poke32(Mst, (ULONG)BOARD_FLIP_AP_ADDR_PREV);
  RtlZeroMemory(W, sizeof W);
  W[0].Off = RKG_DISP_MST_OFF_PORT0;
  W[0].Mask = RKG_DISP_LAYER_ANY;
  W[0].Val = (uint32_t)BOARD_FLIP_AP_ADDR;
  T0 = kshim_mmio_trace_count();
  Ok = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, 1u, RKG_DISP_SETTLE_MST, BOARD_FLIP_AP_ADDR, NULL, NULL, &S);
  KCHECK(Ok && S.Ok && S.Bad == 0u && S.Last == (ULONG)BOARD_FLIP_AP_ADDR && S.CfgDone == 0u &&
             WriteAt(Mst, BOARD_FLIP_AP_ADDR, (ULONG)T0) >= 0,
         "settle MST match: ret %u, Ok %u, last 0x%08lx (want 0x%08lx), cfg_done 0x%08lx, MST write %ld",
         (UINT)Ok, (UINT)S.Ok, S.Last, (ULONG)BOARD_FLIP_AP_ADDR, S.CfgDone, WriteAt(Mst, BOARD_FLIP_AP_ADDR, (ULONG)T0));

  // 4. MST 判据超时：读回仍是旧地址，等满 100 ms 返回 FALSE。
  kshim_mmio_poke32(Mst, (ULONG)BOARD_FLIP_AP_ADDR_PREV);
  C0 = kshim_clock_now();
  Ok = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, NULL, 0u, RKG_DISP_SETTLE_MST, BOARD_FLIP_AP_ADDR, NULL, NULL, &S);
  C1 = kshim_clock_now();
  KCHECK(!Ok && !S.Ok && S.Last == (ULONG)BOARD_FLIP_AP_ADDR_PREV && S.CfgDone == 0u && S.Polls > 1u &&
             S.ElapsedMs >= 95u && C1 - C0 >= 1000000ull,
         "settle MST timeout (readback 0x%08lx): ret %u (want FALSE), Ok %u, last 0x%08lx, polls %lu, %lu ms, virtual "
         "%llu us",
         (ULONG)BOARD_FLIP_AP_ADDR_PREV, (UINT)Ok, (UINT)S.Ok, S.Last, S.Polls, S.ElapsedMs,
         (unsigned long long)(C1 - C0) / 10ull);

  // 5. NOWAIT：CFG 位置位也不等，写完立即返回 TRUE，Polls/ElapsedMs 为 0。
  kshim_mmio_poke32(Cfg, CfgBit);
  W[0].Off = RKG_DISP_VOP2_OVL_CTRL;
  W[0].Mask = RKG_DISP_LAYER_ANY;
  W[0].Val = 0x00000001u;
  T0 = kshim_mmio_trace_count();
  Ok = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, 1u, RKG_DISP_SETTLE_NOWAIT, 0u, NULL, NULL, &S);
  KCHECK(Ok && S.Ok && S.Bad == 0u && S.Polls == 0u && S.ElapsedMs == 0u && S.CfgDone == 0u &&
             WriteAt(Cfg, CfgVal, (ULONG)T0) >= 0,
         "settle NOWAIT with CFG_DONE stuck: ret %u, Ok %u, polls %lu, %lu ms, cfg_done write %ld", (UINT)Ok, (UINT)S.Ok,
         S.Polls, S.ElapsedMs, WriteAt(Cfg, CfgVal, (ULONG)T0));
  kshim_mmio_poke32(Cfg, 0u);

  // 6. 参数拒绝：W 为空而 N 非 0、以及 LOG/CHECK 写组超过上限，均失败并记 Out.Bad。
  Ok = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, NULL, 2u, 0u, 0u, NULL, NULL, &S);
  KCHECK(!Ok && S.Bad == 2u, "settle NULL W with N=2: ret %u, Bad %lu (want 2)", (UINT)Ok, S.Bad);
  T0 = kshim_mmio_trace_count();
  Ok = RkgDispVop2Settle(Disp, RKG_DISP_PORT0, W, RKG_DISP_VOP2_GROUP_MAX + 1u, RKG_DISP_SETTLE_LOG, 0u, NULL, NULL, &S);
  KCHECK(!Ok && S.Bad == RKG_DISP_VOP2_GROUP_MAX + 1u && kshim_mmio_trace_count() == T0,
         "settle oversized LOG group: ret %u, Bad %lu (want %u), %lu access(es) (want 0)", (UINT)Ok, S.Bad,
         RKG_DISP_VOP2_GROUP_MAX + 1u, kshim_mmio_trace_count() - (ULONG)T0);

  // 7. 只写地址的 MST 校验通过，以及注入超时后的回滚（旧地址写回并确认）。
  RtlZeroMemory(&Buf, sizeof Buf);
  Buf.Layout = RKG_DISP_LAYOUT_LINEAR;
  kshim_mmio_poke32(Mst, (ULONG)BOARD_FLIP_AP_ADDR_PREV);
  Undone = TRUE;
  Mark = KmdLogMark();
  St = RkgDispSwitchDesk(Disp, RKG_DISP_PORT0, BOARD_FLIP_AP_ADDR, &Buf, RKG_DISP_DESK_SW_ADDR, FALSE, &Undone);
  KCHECK(St == STATUS_SUCCESS && !Undone && kshim_mmio_peek32(Mst) == (ULONG)BOARD_FLIP_AP_ADDR &&
             KmdLogFind(Mark, "confirmed") != NULL,
         "switch desk MST success: status 0x%08lx (want 0x%08lx), undone %u, MST 0x%08lx (want 0x%08lx), confirmed line %u",
         St, STATUS_SUCCESS, (UINT)Undone, kshim_mmio_peek32(Mst), (ULONG)BOARD_FLIP_AP_ADDR,
         (UINT)(KmdLogFind(Mark, "confirmed") != NULL));

  kshim_mmio_poke32(Mst, (ULONG)BOARD_FLIP_AP_ADDR_PREV);
  Undone = FALSE;
  Mark = KmdLogMark();
  St = RkgDispSwitchDesk(Disp, RKG_DISP_PORT0, BOARD_FLIP_AP_ADDR, &Buf, RKG_DISP_DESK_SW_ADDR, TRUE, &Undone);
  KCHECK(St == STATUS_UNSUCCESSFUL && Undone && kshim_mmio_peek32(Mst) == (ULONG)BOARD_FLIP_AP_ADDR_PREV &&
             KmdLogFind(Mark, "injected by FlipRejectOnce 3") != NULL &&
             KmdLogFind(Mark, "rollback -> ") != NULL &&
             strstr(KmdLogFind(Mark, "rollback -> "), "confirmed") != NULL,
         "switch desk injected timeout rollback: status 0x%08lx (want 0x%08lx), undone %u (want 1), MST 0x%08lx (want "
         "0x%08lx), injected %u, confirmed %u",
         St, STATUS_UNSUCCESSFUL, (UINT)Undone, kshim_mmio_peek32(Mst), (ULONG)BOARD_FLIP_AP_ADDR_PREV,
         (UINT)(KmdLogFind(Mark, "injected by FlipRejectOnce 3") != NULL),
         (UINT)(KmdLogFind(Mark, "rollback -> ") != NULL &&
                strstr(KmdLogFind(Mark, "rollback -> "), "confirmed") != NULL));

  DispRigDown(&R);
  KmdCaseEnd();
}

// 电源窗口拦截：PwrPdOff=1 时 RkgDispPwrWindowBlocked 回 TRUE、计数并按路径只写一次原因；上层关窗/换窗被拦截、
// 被禁寄存器零访问。PwrPdOff=0 时回 FALSE，上层照常读改写并发出 CFG_DONE。
static VOID TestPwrWindowBlockedBothSides(VOID)
{
  DISP_RIG           R;
  PRKG_DISP          Disp;
  RKG_DISP_WIN_WRITE EnW[2];
  RKG_DISP_LAYER_WIN Lw;
  uint32_t           MstOff = 0u;
  uint32_t           CtrlOff = 0u;
  uint32_t           EnN;
  BOOLEAN            Ok;
  BOOLEAN            B;
  BOOLEAN            Moved;
  ULONG              Mark;
  ULONG64            T0;
  ULONG64            MstReg;
  LONG               Skips0;
  LONG               Cl0;

  KmdCaseBegin("disp-pwr-window-blocked");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }

  // 正常上电态：直接判 FALSE，不计数。
  InterlockedExchange(&Disp->Pwr.PwrPdOff, 0);
  B = RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO);
  Skips0 = InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0);
  KCHECK(!B && Skips0 == 0,
         "window blocked with PwrPdOff 0: ret %u (want 0), skips %ld (want 0)", (UINT)B, Skips0);

  // 关断态：TRUE、计数、原因只写一次；第二次调用只加计数。
  InterlockedExchange(&Disp->Pwr.PwrPdOff, 1);
  Mark = KmdLogMark();
  B = RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO);
  B = B && RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO);
  KCHECK(B && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == 2 &&
             InterlockedCompareExchange64(&Disp->Pwr.PwrWinSkipSeen, 0, 0) != 0 &&
             KmdLogCount(Mark, "window block access skipped (multi-plane)") == 1u,
         "window blocked with PwrPdOff 1: ret %u, skips %ld (want 2), seen 0x%llx (want nonzero), reason lines %lu (want 1)",
         (UINT)B, InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0),
         (unsigned long long)InterlockedCompareExchange64(&Disp->Pwr.PwrWinSkipSeen, 0, 0),
         KmdLogCount(Mark, "window block access skipped (multi-plane)"));

  // 上层拦截：目标 2 关窗（DP 桌面）在 PwrPdOff=1 时按已关净返回 TRUE 且一个寄存器都不访问。
  T0 = kshim_mmio_trace_count();
  Mark = KmdLogMark();
  Ok = RkgDispDpDeskClose(Disp, "pwr-blocked");
  KCHECK(Ok && kshim_mmio_trace_count() == (ULONG)T0 &&
             KmdLogFind(Mark, "power domains are off or switching") != NULL &&
             KmdLogFind(Mark, "treated as closed") != NULL,
         "DpDeskClose blocked: ret %u (want 1), %lu access(es) (want 0), reason %u, treated-as-closed %u", (UINT)Ok,
         kshim_mmio_trace_count() - (ULONG)T0,
         (UINT)(KmdLogFind(Mark, "power domains are off or switching") != NULL),
         (UINT)(KmdLogFind(Mark, "treated as closed") != NULL));

  // 上层拦截：CLUSTER0 换归属被拒，计拒绝次数，且不读不写任何寄存器。
  Cl0 = InterlockedCompareExchange(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_CLOSE], 0, 0);
  T0 = kshim_mmio_trace_count();
  Mark = KmdLogMark();
  Moved = RkgDispCluster0Move(Disp, TRUE, "pwr-blocked");
  KCHECK(!Moved && kshim_mmio_trace_count() == (ULONG)T0 &&
             InterlockedCompareExchange(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_CLOSE], 0, 0) == Cl0 + 1 &&
             KmdLogFind(Mark, "window block is not accessible") != NULL,
         "Cluster0Move blocked: ret %u (want 0), %lu access(es) (want 0), rejects %ld -> %ld, reason %u", (UINT)Moved,
         kshim_mmio_trace_count() - (ULONG)T0, Cl0,
         InterlockedCompareExchange(&Disp->Desk.Cl0MoveRejects[RKG_DISP_CL0_REJ_CLOSE], 0, 0),
         (UINT)(KmdLogFind(Mark, "window block is not accessible") != NULL));

  // 回到上电态：直接判 FALSE、不计数；把 CLUSTER0 摆成开启态后 DpDeskClose 放行并写 CLUSTER0 使能位 0、MST 0、CFG_DONE。
  InterlockedExchange(&Disp->Pwr.PwrPdOff, 0);
  Skips0 = InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0);
  B = RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO);
  KCHECK(!B && InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0) == Skips0,
         "window blocked back to PwrPdOff 0: ret %u (want 0), skips %ld (unchanged from %ld)", (UINT)B,
         InterlockedCompareExchange(&Disp->Pwr.PwrWinSkips, 0, 0), Skips0);

  (VOID)RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Lw);
  (VOID)RkgDispCalcMpoWinRegs(RKG_DISP_WIN_CLUSTER0, &MstOff, &CtrlOff);
  MstReg = VOP2_REG(Lw.Offset + MstOff);
  EnN = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, EnW, 2u);
  for (ULONG I = 0; I < EnN && I < 2u; I++) kshim_mmio_poke32(VOP2_REG(EnW[I].Off), EnW[I].Mask);
  kshim_mmio_poke32(MstReg, (ULONG)BOARD_FLIP_AP_ADDR);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0)), 0u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), 0u);
  T0 = kshim_mmio_trace_count();
  Mark = KmdLogMark();
  Ok = RkgDispDpDeskClose(Disp, "power-on");
  KCHECK(Ok && kshim_mmio_peek32(MstReg) == 0u && WriteAt(MstReg, 0u, (ULONG)T0) >= 0 &&
             WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, (ULONG)T0) >= 0 &&
             (kshim_mmio_peek32(VOP2_REG(EnW[0].Off)) & EnW[0].Mask) == 0u && KmdLogFind(Mark, "close written") != NULL,
         "DpDeskClose on power: ret %u (want 1), MST 0x%08lx (want 0), MST write %ld, CFG_DONE write %ld, ctrl 0x%08lx, "
         "close line %u",
         (UINT)Ok, kshim_mmio_peek32(MstReg), WriteAt(MstReg, 0u, (ULONG)T0),
         WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, (ULONG)T0),
         kshim_mmio_peek32(VOP2_REG(EnW[0].Off)) & EnW[0].Mask, (UINT)(KmdLogFind(Mark, "close written") != NULL));

  for (ULONG I = 0; I < EnN && I < 2u; I++) kshim_mmio_poke32(VOP2_REG(EnW[I].Off), 0u);
  kshim_mmio_poke32(MstReg, 0u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), 0u);
  DispRigDown(&R);
  KmdCaseEnd();
}

// Port 0 不出帧判定：NULL 为 TRUE；三项（电源关、关输出、VP2 待机）任一非 0 为 TRUE，全 0 为 FALSE。
// 上层光标图层绑定在 TRUE 时直接退出（不计拒绝、不访问寄存器）；FALSE 时继续读层序/port mux 寄存器。
static VOID TestPort0NotScanningBothSides(VOID)
{
  DISP_RIG  R;
  PRKG_DISP Disp;
  BOOLEAN   B;
  BOOLEAN   Body;
  ULONG     T0;
  ULONG     Rejects0;

  KmdCaseBegin("disp-port0-not-scanning");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Disp->Pointer.CursorPa = BOARD_FLIP_AP_ADDR;

  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 0);
  B = RkgDispPort0NotScanning(Disp);
  KCHECK(!B && RkgDispPort0NotScanning(NULL), "port 0 scanning (all 0): ret %u (want 0), NULL ret %u (want 1)",
         (UINT)B, (UINT)RkgDispPort0NotScanning(NULL));

  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 1);
  B = RkgDispPort0NotScanning(Disp);
  KCHECK(B, "port 0 not scanning by PortPowerOff[0]: ret %u (want 1)", (UINT)B);
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 0);

  InterlockedExchange(&Disp->Port0.Port0LeftOff, 1);
  B = RkgDispPort0NotScanning(Disp);
  KCHECK(B, "port 0 not scanning by Port0LeftOff: ret %u (want 1)", (UINT)B);
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);

  InterlockedExchange(&Disp->Port0.Port0VpStandby, 1);
  B = RkgDispPort0NotScanning(Disp);
  KCHECK(B, "port 0 not scanning by Port0VpStandby: ret %u (want 1)", (UINT)B);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);

  // 上层：TRUE 时绑定停在第一道守卫之前，计拒绝 0、零 MMIO 访问。
  Rejects0 = Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Rejects;
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 1);
  T0 = kshim_mmio_trace_count();
  Body = RkgDispCursorLayerBind(Disp, RKG_DISP_PORT0);
  KCHECK(!Body && kshim_mmio_trace_count() == T0 && Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Rejects == Rejects0 &&
             Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 0,
         "cursor bind with port 0 not scanning: ret %u (want 0), %lu access(es) (want 0), rejects %lu (want %lu), bound %lu",
         (UINT)Body, kshim_mmio_trace_count() - T0, Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Rejects, Rejects0,
         Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound);

  // FALSE 时越过该守卫并读 OVL_PORT_SEL / OVL_LAYER_SEL 等寄存器（产生 MMIO 访问），行为与 TRUE 不同。
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 0);
  T0 = kshim_mmio_trace_count();
  Body = RkgDispCursorLayerBind(Disp, RKG_DISP_PORT0);
  KCHECK(kshim_mmio_trace_count() > T0,
         "cursor bind with port 0 scanning: reached the layer-order reads (%lu register access(es), ret %u)",
         kshim_mmio_trace_count() - T0, (UINT)Body);

  DispRigDown(&R);
  KmdCaseEnd();
}

// 桌面使能守卫的取/还：Take 读 TdrDeskHold 并给出计划，Done 按计划推进或清标记；过期 TdrWas 的 CAS 冲突不改值。
static VOID TestDeskEnTakeDone(VOID)
{
  DISP_RIG             R;
  PRKG_DISP            Disp;
  RKG_DISP_DESKEN_PLAN Plan;
  RKG_DISP_DESKEN_PLAN Plan0;
  uint32_t             TdrWas;
  uint32_t             R0;
  LONG                 Hold;

  KmdCaseBegin("disp-desk-en-take-done");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
  InterlockedExchange(&Disp->SrcHidden[0], 0);

  // 1. NONE + FLIP_TABLE：计划置使能位 1 并清“多平面全关关窗”标记；TdrWas = NONE，Done 不改 TdrDeskHold。
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_NONE);
  memset(&Plan, 0xAB, sizeof Plan);
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_PORT0, RKG_DISP_DESKEN_FLIP_TABLE, &Plan);
  KCHECK(TdrWas == RKG_DISP_TDRDESK_NONE && Plan.En == RKG_DISP_DESKEN_ON && Plan.ClearPlaneOff == 1u &&
             Plan.TdrNext == RKG_DISP_TDRDESK_NONE && Plan.TdrUsed == 0u,
         "DeskEnTake NONE/FLIP_TABLE: TdrWas %u, En %u (want ON), ClearPlaneOff %u (want 1), TdrNext %u, TdrUsed %u",
         TdrWas, Plan.En, Plan.ClearPlaneOff, Plan.TdrNext, Plan.TdrUsed);
  RkgDispDeskEnDone(Disp, RKG_DISP_PORT0, &Plan, TdrWas);
  KCHECK(InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0) == (LONG)RKG_DISP_TDRDESK_NONE,
         "DeskEnDone NONE/FLIP_TABLE keeps TdrDeskHold %ld (want 0)",
         InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0));

  // 2. 可见性 0：FLIP_TABLE 计划写 OFF；SrcHidden 恢复后重新可见。
  InterlockedExchange(&Disp->SrcHidden[0], 1);
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_PORT0, RKG_DISP_DESKEN_FLIP_TABLE, &Plan);
  KCHECK(TdrWas == RKG_DISP_TDRDESK_NONE && Plan.En == RKG_DISP_DESKEN_OFF && Plan.ClearPlaneOff == 1u,
         "DeskEnTake hidden FLIP_TABLE: TdrWas %u, En %u (want OFF), ClearPlaneOff %u", TdrWas, Plan.En, Plan.ClearPlaneOff);
  InterlockedExchange(&Disp->SrcHidden[0], 0);

  // 3. Tdr = OLD、路径 FLIP_RECORD：计划把 TdrNext 置为 RECORDED，Done 后标志从 OLD 变为 RECORDED。
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_OLD);
  memset(&Plan, 0xAB, sizeof Plan);
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_PORT0, RKG_DISP_DESKEN_FLIP_RECORD, &Plan);
  KCHECK(TdrWas == RKG_DISP_TDRDESK_OLD && Plan.TdrNext == RKG_DISP_TDRDESK_RECORDED && Plan.En == RKG_DISP_DESKEN_NONE &&
             Plan.ClearPlaneOff == 0u,
         "DeskEnTake OLD/FLIP_RECORD: TdrWas %u (want 1), TdrNext %u (want 2), En %u, ClearPlaneOff %u", TdrWas,
         Plan.TdrNext, Plan.En, Plan.ClearPlaneOff);
  RkgDispDeskEnDone(Disp, RKG_DISP_PORT0, &Plan, TdrWas);
  Hold = InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0);
  KCHECK(Hold == (LONG)RKG_DISP_TDRDESK_RECORDED, "DeskEnDone OLD/FLIP_RECORD updates hold %ld (want 2 RECORDED)", Hold);

  // 4. 重入/冲突保护：以过期 TdrWas = RECORDED 调 Done，但当前标志已被改成 OLD；CAS 失败，标志保持 OLD。
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_OLD);
  RtlZeroMemory(&Plan, sizeof Plan);
  Plan.TdrNext = RKG_DISP_TDRDESK_NONE;
  RkgDispDeskEnDone(Disp, RKG_DISP_PORT0, &Plan, RKG_DISP_TDRDESK_RECORDED);
  Hold = InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0);
  KCHECK(Hold == (LONG)RKG_DISP_TDRDESK_OLD,
         "DeskEnDone stale TdrWas (RECORDED) against current OLD: hold %ld (want 1 OLD unchanged)", Hold);

  // 5. Tdr = RECORDED、路径 REPLAY：计划 ON/NONE/ClearPlaneOff/TdrUsed=1，Done 后标志清零。
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_RECORDED);
  memset(&Plan, 0xAB, sizeof Plan);
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_PORT0, RKG_DISP_DESKEN_REPLAY, &Plan);
  KCHECK(TdrWas == RKG_DISP_TDRDESK_RECORDED && Plan.En == RKG_DISP_DESKEN_ON && Plan.TdrNext == RKG_DISP_TDRDESK_NONE &&
             Plan.ClearPlaneOff == 1u && Plan.TdrUsed == 1u,
         "DeskEnTake RECORDED/REPLAY: TdrWas %u (want 2), En %u (want 1), TdrNext %u (want 0), Clear %u, Used %u", TdrWas,
         Plan.En, Plan.TdrNext, Plan.ClearPlaneOff, Plan.TdrUsed);
  RkgDispDeskEnDone(Disp, RKG_DISP_PORT0, &Plan, TdrWas);
  Hold = InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0);
  KCHECK(Hold == (LONG)RKG_DISP_TDRDESK_NONE, "DeskEnDone RECORDED/REPLAY clears hold %ld (want 0)", Hold);

  // 6. 目标 2（DP）：Visible 取 Feed 源的 SrcHidden；Tdr = OLD 的 VIS_OPEN 保持 HOLD 且不动标志。
  Disp->Tgt[RKG_DISP_TGT_DP].Feed = 0;
  InterlockedExchange(&Disp->SrcHidden[0], 0);
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_TGT_DP], (LONG)RKG_DISP_TDRDESK_OLD);
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_VIS_OPEN, &Plan);
  KCHECK(TdrWas == RKG_DISP_TDRDESK_OLD && Plan.En == RKG_DISP_DESKEN_HOLD && Plan.TdrNext == RKG_DISP_TDRDESK_OLD &&
             Plan.TdrUsed == 1u,
         "DeskEnTake DP OLD/VIS_OPEN: TdrWas %u (want 1), En %u (want HOLD), TdrNext %u, Used %u", TdrWas, Plan.En,
         Plan.TdrNext, Plan.TdrUsed);

  // DP 的 RECORDED/REPLAY：Done 推进 TdrDeskHold[DP] 到 NONE（该目标无 PlaneOff 标记）。
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_TGT_DP], (LONG)RKG_DISP_TDRDESK_RECORDED);
  TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_REPLAY, &Plan);
  RkgDispDeskEnDone(Disp, RKG_DISP_TGT_DP, &Plan, TdrWas);
  KCHECK(TdrWas == RKG_DISP_TDRDESK_RECORDED && Plan.En == RKG_DISP_DESKEN_ON &&
             InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_TGT_DP], 0, 0) == (LONG)RKG_DISP_TDRDESK_NONE,
         "DeskEnTake/Done DP RECORDED/REPLAY: TdrWas %u, En %u, hold %ld (want 0)", TdrWas, Plan.En,
         InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_TGT_DP], 0, 0));

  // 7. 非法参数：Take(NULL/越界端口) 回 NONE 并按 PATH_COUNT 给 HOLD；Done(NULL) 无副作用。
  memset(&Plan, 0xAB, sizeof Plan);
  TdrWas = RkgDispDeskEnTake(NULL, RKG_DISP_PORT0, RKG_DISP_DESKEN_FLIP_TABLE, &Plan);
  RtlZeroMemory(&Plan0, sizeof Plan0);
  R0 = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_COUNT, RKG_DISP_DESKEN_FLIP_TABLE, &Plan0);
  RkgDispDeskEnDone(NULL, RKG_DISP_PORT0, &Plan, 0u);
  RkgDispDeskEnDone(Disp, RKG_DISP_PORT0, NULL, 0u);
  KCHECK(TdrWas == RKG_DISP_TDRDESK_NONE && Plan.En == RKG_DISP_DESKEN_HOLD && Plan.TdrNext == RKG_DISP_TDRDESK_NONE &&
             R0 == RKG_DISP_TDRDESK_NONE && Plan0.En == RKG_DISP_DESKEN_HOLD,
         "DeskEnTake invalid args: NULL TdrWas %u En %u TdrNext %u, bad-port TdrWas %u En %u", TdrWas, Plan.En,
         Plan.TdrNext, R0, Plan0.En);

  DispRigDown(&R);
  KmdCaseEnd();
}

// VP 扫描判定与线路编码读取：VP0/VP1/VP2 各自的真实条件与返 TRUE/FALSE；Wire 记录有效/无效与不同编码输出。
static VOID TestVpScanningWireEncoding(VOID)
{
  DISP_RIG  R;
  PRKG_DISP Disp;
  ULONG64   Vp0Ctrl;
  ULONG64   Vp1Ctrl;
  ULONG64   Vp2Ctrl;
  uint32_t  S;
  uint32_t  E;

  KmdCaseBegin("disp-vp-scanning-wire-encoding");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Vp0Ctrl = VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0));
  Vp1Ctrl = VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP1));
  Vp2Ctrl = VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2));

  // VP0：DpAppliedValid 与 DSP_CTRL 待机位。
  Disp->DpTgt.DpAppliedValid = 0;
  kshim_mmio_poke32(Vp0Ctrl, 0u);
  S = RkgDispVpScanning(Disp, RKG_DISP_VP0);
  KCHECK(S == 0u, "VpScanning VP0 DpAppliedValid 0: %u (want 0)", S);
  Disp->DpTgt.DpAppliedValid = 1;
  S = RkgDispVpScanning(Disp, RKG_DISP_VP0);
  kshim_mmio_poke32(Vp0Ctrl, RKG_DISP_VOP2_VP_STANDBY);
  E = RkgDispVpScanning(Disp, RKG_DISP_VP0);
  KCHECK(S == 1u && E == 0u, "VpScanning VP0: applied+live %u (want 1), standby %u (want 0)", S, E);
  Disp->DpTgt.DpAppliedValid = 0;
  kshim_mmio_poke32(Vp0Ctrl, 0u);

  // VP1：VpEntry ST_VP、PortPowerOff[1]、VP1 DSP_CTRL 待机位。
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0;
  kshim_mmio_poke32(Vp1Ctrl, 0u);
  S = RkgDispVpScanning(Disp, RKG_DISP_VP1);
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 1;
  E = RkgDispVpScanning(Disp, RKG_DISP_VP1);
  KCHECK(S == 1u && E == 0u, "VpScanning VP1: lit %u (want 1), power off %u (want 0)", S, E);
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0;
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = 0;
  S = RkgDispVpScanning(Disp, RKG_DISP_VP1);
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = RKG_DISP_VP_ST_VP;
  kshim_mmio_poke32(Vp1Ctrl, RKG_DISP_VOP2_VP_STANDBY);
  E = RkgDispVpScanning(Disp, RKG_DISP_VP1);
  KCHECK(S == 0u && E == 0u, "VpScanning VP1: unlit %u (want 0), standby %u (want 0)", S, E);
  kshim_mmio_poke32(Vp1Ctrl, 0u);
  Disp->Desk.VpEntry[RKG_DISP_PORT1].Stage = 0;

  // VP2：FwScanPa 可用、PortPowerOff[0]=0、Port0LeftOff=0、Port0VpStandby=0、VP2 DSP_CTRL 无待机位，逐项打断。
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 0);
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  kshim_mmio_poke32(Vp2Ctrl, 0u);
  S = RkgDispVpScanning(Disp, RKG_DISP_VP2);
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 1);
  E = RkgDispVpScanning(Disp, RKG_DISP_VP2);
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 0);
  KCHECK(S == 1u && E == 0u, "VpScanning VP2: live %u (want 1), power off %u (want 0)", S, E);
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 1);
  S = RkgDispVpScanning(Disp, RKG_DISP_VP2);
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 1);
  E = RkgDispVpScanning(Disp, RKG_DISP_VP2);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  KCHECK(S == 0u && E == 0u, "VpScanning VP2: left off %u (want 0), vp standby %u (want 0)", S, E);
  kshim_mmio_poke32(Vp2Ctrl, RKG_DISP_VOP2_VP_STANDBY);
  S = RkgDispVpScanning(Disp, RKG_DISP_VP2);
  kshim_mmio_poke32(Vp2Ctrl, 0u);
  Disp->Post.FwScanPa = 0;
  E = RkgDispVpScanning(Disp, RKG_DISP_VP2);
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  KCHECK(S == 0u && E == 0u, "VpScanning VP2: dsp_ctrl standby %u (want 0), no fw scan %u (want 0)", S, E);
  KCHECK(RkgDispVpScanning(Disp, 3u) == 0u, "VpScanning unknown VP3: %u (want 0)", RkgDispVpScanning(Disp, 3u));

  // 线路编码：无上下文/越界/无效记录回 RGB；有效记录输出记下的编码。
  E = RkgDispWireEncodingNow(NULL, RKG_DISP_PORT0);
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Valid = 0;
  S = RkgDispWireEncodingNow(Disp, RKG_DISP_PORT0);
  KCHECK(E == RKG_DISP_WIRE_RGB && S == RKG_DISP_WIRE_RGB && RkgDispWireEncodingNow(Disp, RKG_DISP_PORT_COUNT) == RKG_DISP_WIRE_RGB,
         "WireEncodingNow no context/valid 0/bad port: %u/%u/%u (want %u)", E, S,
         RkgDispWireEncodingNow(Disp, RKG_DISP_PORT_COUNT), RKG_DISP_WIRE_RGB);
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Valid = 1;
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Bits = 8;
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Encoding = RKG_DISP_WIRE_RGB;
  E = RkgDispWireEncodingNow(Disp, RKG_DISP_PORT0);
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Encoding = RKG_DISP_WIRE_YUV444;
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Bits = 10;
  S = RkgDispWireEncodingNow(Disp, RKG_DISP_PORT0);
  KCHECK(E == RKG_DISP_WIRE_RGB && S == RKG_DISP_WIRE_YUV444,
         "WireEncodingNow port 0 RGB/8 -> %u, YUV444/10 -> %u", E, S);
  Disp->Output.Wire.Port[RKG_DISP_PORT1].Valid = 1;
  Disp->Output.Wire.Port[RKG_DISP_PORT1].Encoding = RKG_DISP_WIRE_YUV422;
  Disp->Output.Wire.Port[RKG_DISP_PORT1].Bits = 10;
  S = RkgDispWireEncodingNow(Disp, RKG_DISP_PORT1);
  Disp->Output.Wire.Port[RKG_DISP_PORT1].Encoding = RKG_DISP_WIRE_YUV420;
  Disp->Output.Wire.Port[RKG_DISP_PORT1].Bits = 8;
  E = RkgDispWireEncodingNow(Disp, RKG_DISP_PORT1);
  KCHECK(S == RKG_DISP_WIRE_YUV422 && E == RKG_DISP_WIRE_YUV420,
         "WireEncodingNow port 1 YUV422/10 -> %u, YUV420/8 -> %u", S, E);
  Disp->Output.Wire.Port[RKG_DISP_PORT1].Valid = 0;
  KCHECK(RkgDispWireEncodingNow(Disp, RKG_DISP_PORT1) == RKG_DISP_WIRE_RGB,
         "WireEncodingNow port 1 valid cleared: %u (want RGB)", RkgDispWireEncodingNow(Disp, RKG_DISP_PORT1));
  Disp->Output.Wire.Port[RKG_DISP_PORT0].Valid = 0;

  DispRigDown(&R);
  KmdCaseEnd();
}

// HDMI-QP 的 GPIO TX_ON 置位/恢复与控制器发射使能（HdmiMod 读改写 PKT_EN）的 MMIO 断言。
static VOID TestHdmiQpMmioWrites(VOID)
{
  DISP_RIG  R;
  PRKG_DISP Disp;
  const ULONG64 GpioBase = 0xFD8A0000ull;   // 端口 1 TX_ON = GPIO0_PB7（dispout_hdmiqp.h 的端口 1 行）
  const ULONG64 Dr = GpioBase + 0x00u;
  const ULONG64 Ddr = GpioBase + 0x08u;
  const ULONG   HiMask = 1u << 31;          // bit15 的 HIWORD 写使能
  const ULONG   SetVal = HiMask | (1u << 15);
  ULONG64       HdmiPa;
  ULONG64       PktEn;
  ULONG64       PktCtl;
  ULONG64       T0;
  BOOLEAN       Ok;
  ULONG         Mark;

  KmdCaseBegin("disp-hdmiqp-mmio-writes");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  HdmiPa = RkgDispPortHw[RKG_DISP_PORT1].HdmiPa;
  PktEn = HdmiPa + RKG_DISP_HDMIQP_PKT_EN;
  PktCtl = HdmiPa + RKG_DISP_HDMIQP_PKT_CONTROL0;
  (VOID)kshim_mmio_add("gpio0", GpioBase, 0x1000u, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("hdmi1", HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN, NULL, NULL, NULL);
  kshim_mmio_poke32(Dr, 0u);
  kshim_mmio_poke32(Ddr, 0u);

  // 1. TX_ON 置位：先写数据 DR_L，再写方向 DDR_L（同一 HiMask 单位写值）。
  T0 = kshim_mmio_trace_count();
  Ok = RkgDispHdmiQpTxOnSet(Disp, RKG_DISP_PORT1);
  KCHECK(Ok && kshim_mmio_peek32(Dr) == SetVal && kshim_mmio_peek32(Ddr) == SetVal &&
             WriteAt(Dr, SetVal, (ULONG)T0) >= 0 && WriteAt(Ddr, SetVal, (ULONG)T0) > WriteAt(Dr, SetVal, (ULONG)T0),
         "TxOnSet port 1: ret %u, dr 0x%08lx ddr 0x%08lx (want 0x%08lx), trace dr %ld -> ddr %ld", (UINT)Ok,
         kshim_mmio_peek32(Dr), kshim_mmio_peek32(Ddr), SetVal, WriteAt(Dr, SetVal, (ULONG)T0),
         WriteAt(Ddr, SetVal, (ULONG)T0));

  // 2. 恢复：按进入前记录写回数据与方向（各只保留 bit15 低字节位 + HiMask）；真的写 GPIO 同时证明 TxOnSet 置过改标志。
  //    恢复后标志已清，再次恢复不再访问 GPIO。
  T0 = kshim_mmio_trace_count();
  RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT1);
  KCHECK(kshim_mmio_peek32(Dr) == HiMask &&
             kshim_mmio_peek32(Ddr) == HiMask && WriteAt(Dr, HiMask, (ULONG)T0) >= 0 &&
             WriteAt(Ddr, HiMask, (ULONG)T0) > WriteAt(Dr, HiMask, (ULONG)T0),
         "TxOnRestore port 1: dr 0x%08lx ddr 0x%08lx (want 0x%08lx), trace dr %ld -> ddr %ld",
         kshim_mmio_peek32(Dr), kshim_mmio_peek32(Ddr), HiMask,
         WriteAt(Dr, HiMask, (ULONG)T0), WriteAt(Ddr, HiMask, (ULONG)T0));
  T0 = kshim_mmio_trace_count();
  RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT1);
  KCHECK(kshim_mmio_trace_count() == (ULONG)T0,
         "TxOnRestore repeated after changed cleared: %lu access(es) (want 0)", kshim_mmio_trace_count() - (ULONG)T0);

  // 3. 已为输出高（bit15 与方向位均为 1）时 TxOnSet 跳过两笔写入并返回 TRUE，且没有置改标志：再次恢复不访问 GPIO。
  kshim_mmio_poke32(Dr, HiMask | (1u << 15));
  kshim_mmio_poke32(Ddr, HiMask | (1u << 15));
  T0 = kshim_mmio_trace_count();
  Ok = RkgDispHdmiQpTxOnSet(Disp, RKG_DISP_PORT1);
  KCHECK(Ok && WritesSince((ULONG)T0) == 0u && kshim_mmio_peek32(Dr) == (HiMask | (1u << 15)) &&
             kshim_mmio_peek32(Ddr) == (HiMask | (1u << 15)),
         "TxOnSet already output high: ret %u, %lu write(s) (want 0), dr 0x%08lx ddr 0x%08lx", (UINT)Ok,
         WritesSince((ULONG)T0), kshim_mmio_peek32(Dr), kshim_mmio_peek32(Ddr));
  T0 = kshim_mmio_trace_count();
  RkgDispHdmiQpTxOnRestore(Disp, RKG_DISP_PORT1);
  KCHECK(kshim_mmio_trace_count() == (ULONG)T0,
         "TxOnRestore after TxOnSet skipped on already output high: %lu access(es) (want 0)",
         kshim_mmio_trace_count() - (ULONG)T0);

  // 4. HdmiMod（经 AvmuteClear）：清 avmute 写 PKT_CONTROL0=2，读改写 PKT_EN 置 GCP_TX_EN 位（bit3）。
  kshim_mmio_poke32(PktEn, 0x00000001u);
  kshim_mmio_poke32(PktCtl, 0u);
  kshim_mmio_poke32(HdmiPa + RKG_DISP_HDMIQP_CMU_STATUS, 0u);
  T0 = kshim_mmio_trace_count();
  Mark = KmdLogMark();
  Ok = RkgDispHdmiQpAvmuteClear(Disp, RKG_DISP_PORT1);
  KCHECK(Ok && kshim_mmio_peek32(PktCtl) == 2u && kshim_mmio_peek32(PktEn) == (0x1u | RKG_DISP_HDMIQP_GCP_TX_EN) &&
             WriteAt(PktCtl, 2u, (ULONG)T0) >= 0 && WriteAt(PktEn, 0x1u | RKG_DISP_HDMIQP_GCP_TX_EN, (ULONG)T0) > 0 &&
             KmdLogFind(Mark, "avmute cleared") != NULL,
         "AvmuteClear port 1: ret %u, PKT_CONTROL0 0x%lx (want 2), PKT_EN 0x%lx (want 0x%x), ctl write %ld, en write %ld",
         (UINT)Ok, kshim_mmio_peek32(PktCtl), kshim_mmio_peek32(PktEn), 0x1u | RKG_DISP_HDMIQP_GCP_TX_EN,
         WriteAt(PktCtl, 2u, (ULONG)T0), WriteAt(PktEn, 0x1u | RKG_DISP_HDMIQP_GCP_TX_EN, (ULONG)T0));

  // 5. HdmiMod（经 AvmuteSetBegin）：写 PKT_CONTROL0=1，读改写 PKT_EN 置 GCP_TX_EN；Settle 清 Pending 并记满 50 ms。
  kshim_mmio_poke32(PktEn, 0x00000001u);
  kshim_mmio_poke32(PktCtl, 0u);
  T0 = kshim_mmio_trace_count();
  Mark = KmdLogMark();
  Ok = RkgDispHdmiQpAvmuteSetBegin(Disp, RKG_DISP_PORT1);
  KCHECK(Ok && kshim_mmio_peek32(PktCtl) == 1u && kshim_mmio_peek32(PktEn) == (0x1u | RKG_DISP_HDMIQP_GCP_TX_EN) &&
             Disp->InfoFrame.HdmiAvmutePending[RKG_DISP_PORT1] == TRUE && Disp->InfoFrame.HdmiAvmuteSetAt[RKG_DISP_PORT1] != 0ull &&
             WriteAt(PktCtl, 1u, (ULONG)T0) >= 0 && WriteAt(PktEn, 0x1u | RKG_DISP_HDMIQP_GCP_TX_EN, (ULONG)T0) > 0,
         "AvmuteSetBegin port 1: ret %u, PKT_CONTROL0 0x%lx (want 1), PKT_EN 0x%lx (want 0x%x), pending %u, at %llu, "
         "ctl write %ld, en write %ld",
         (UINT)Ok, kshim_mmio_peek32(PktCtl), kshim_mmio_peek32(PktEn), 0x1u | RKG_DISP_HDMIQP_GCP_TX_EN,
         (UINT)Disp->InfoFrame.HdmiAvmutePending[RKG_DISP_PORT1], (unsigned long long)Disp->InfoFrame.HdmiAvmuteSetAt[RKG_DISP_PORT1],
         WriteAt(PktCtl, 1u, (ULONG)T0), WriteAt(PktEn, 0x1u | RKG_DISP_HDMIQP_GCP_TX_EN, (ULONG)T0));
  RkgDispHdmiQpAvmuteSetSettle(Disp, RKG_DISP_PORT1);
  KCHECK(Disp->InfoFrame.HdmiAvmutePending[RKG_DISP_PORT1] == FALSE &&
             KmdLogFind(Mark, "avmute set (pktsched_pkt_control0 = 1 + gcp_tx_en)") != NULL,
         "AvmuteSetSettle port 1: pending %u (want 0), set line %u", (UINT)Disp->InfoFrame.HdmiAvmutePending[RKG_DISP_PORT1],
         (UINT)(KmdLogFind(Mark, "avmute set (pktsched_pkt_control0 = 1 + gcp_tx_en)") != NULL));

  DispRigDown(&R);
  KmdCaseEnd();
}

// 0x0 上 Port 0 重写回重试：停线程信号与等待超时保护（保留线程指针、记 E、不清上下文）；Armed 标志在排失败/关输出时不置。
static VOID TestPort0RetryStopFlags(VOID)
{
  DISP_RIG     R;
  PRKG_DISP    Disp;
  KEVENT       FakeThread;
  BOOLEAN      Ok;
  ULONG        Mark;
  ULONG64      C0;
  ULONG64      C1;
  ULONG64      T0;

  KmdCaseBegin("disp-port0-retry-stop");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  KCHECK(RkgDispPort0RetryStop(NULL, "null") && RkgDispPort0RetryStop(Disp, "idle"),
         "Port0RetryStop without a thread: NULL %u, idle %u (want 1/1)", (UINT)RkgDispPort0RetryStop(NULL, "null"),
         (UINT)RkgDispPort0RetryStop(Disp, "idle"));

  // 1. 第一个口输出已关（Port0LeftOff=1）时不排；FirstPortModeset 非 0 才有资格。
  Disp->FirstPortModeset = 1;
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 1);
  InterlockedExchange(&Disp->Port0.Port0RetryArmed, 0);
  Disp->Port0.Port0RetryThread = NULL;
  Mark = KmdLogMark();
  RkgDispPort0RetryArm(Disp);
  KCHECK(InterlockedCompareExchange(&Disp->Port0.Port0RetryArmed, 0, 0) == 0 &&
             KmdLogFind(Mark, "not armed: port 0 output is off") != NULL,
         "Port0RetryArm with Port0LeftOff 1: armed %ld (want 0), reason %u",
         InterlockedCompareExchange(&Disp->Port0.Port0RetryArmed, 0, 0),
         (UINT)(KmdLogFind(Mark, "not armed: port 0 output is off") != NULL));
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);

  // 2. 已 Armed 时不再起第二个线程；标志保持 1。
  InterlockedExchange(&Disp->Port0.Port0RetryArmed, 1);
  Mark = KmdLogMark();
  RkgDispPort0RetryArm(Disp);
  KCHECK(InterlockedCompareExchange(&Disp->Port0.Port0RetryArmed, 0, 0) == 1 &&
             KmdLogFind(Mark, "already armed, no second thread") != NULL,
         "Port0RetryArm already armed: armed %ld (want 1), line %u",
         InterlockedCompareExchange(&Disp->Port0.Port0RetryArmed, 0, 0),
         (UINT)(KmdLogFind(Mark, "already armed, no second thread") != NULL));
  InterlockedExchange(&Disp->Port0.Port0RetryArmed, 0);

  // 3. 建线程桩失败（kmd_stub 的 PsCreateSystemThread 回 STATUS_INSUFFICIENT_RESOURCES）：Armed 清 0、线程空。
  Mark = KmdLogMark();
  RkgDispPort0RetryArm(Disp);
  KCHECK(InterlockedCompareExchange(&Disp->Port0.Port0RetryArmed, 0, 0) == 0 && Disp->Port0.Port0RetryThread == NULL &&
             KmdLogFind(Mark, "PsCreateSystemThread failed") != NULL,
         "Port0RetryArm create-thread failure: armed %ld (want 0), thread %p (want NULL), failure line %u",
         InterlockedCompareExchange(&Disp->Port0.Port0RetryArmed, 0, 0), (PVOID)Disp->Port0.Port0RetryThread,
         (UINT)(KmdLogFind(Mark, "PsCreateSystemThread failed") != NULL));

  // 4. 挂起线程不退出：Stop 置取消事件、等满 5000 ms 超时回 FALSE、保留线程指针并写 E 行。
  KeInitializeEvent(&FakeThread, NotificationEvent, FALSE);
  KeInitializeEvent(&Disp->Port0.Port0RetryCancel, NotificationEvent, FALSE);
  Disp->Port0.Port0RetryEventInit = 1;
  Disp->Port0.Port0RetryThread = (PKTHREAD)&FakeThread;
  Mark = KmdLogMark();
  C0 = kshim_clock_now();
  Ok = RkgDispPort0RetryStop(Disp, "stuck");
  C1 = kshim_clock_now();
  KCHECK(!Ok && Disp->Port0.Port0RetryThread == (PKTHREAD)&FakeThread &&
             Disp->Port0.Port0RetryCancel.Header.SignalState != 0 &&
             C1 - C0 >= 49000000ull && KmdLogFind(Mark, "did not exit within 5000 ms after cancel") != NULL,
         "Port0RetryStop with a stuck thread: ret %u (want 0), thread %p (want kept %p), cancel signal %ld (want 1), "
         "waited %llu us, E line %u",
         (UINT)Ok, (PVOID)Disp->Port0.Port0RetryThread, (PVOID)&FakeThread,
         (LONG)Disp->Port0.Port0RetryCancel.Header.SignalState, (unsigned long long)(C1 - C0) / 10ull,
         (UINT)(KmdLogFind(Mark, "did not exit within 5000 ms after cancel") != NULL));
  Disp->Port0.Port0RetryThread = NULL;

  // 释放态再调：无操作返回 TRUE，且不再访问任何寄存器。
  T0 = kshim_mmio_trace_count();
  Ok = RkgDispPort0RetryStop(Disp, "cleared");
  KCHECK(Ok && kshim_mmio_trace_count() == (ULONG)T0,
         "Port0RetryStop after clearing thread: ret %u (want 1), %lu access(es) (want 0)", (UINT)Ok,
         kshim_mmio_trace_count() - (ULONG)T0);

  DispRigDown(&R);
  KmdCaseEnd();
}

// 硬件翻转队列的生效记账（RkgDispHwfqRetire：日志环写入、Shown/Cancelled 计数、Target/FirstFs 清零、Late/OsLate）
// 与队列推进（取消取项、压缩队列、计数与取消日志）。基线没有“头尾指针/在途槽位回调”，槽位即数组前缀 [0,Count)。
static VOID TestHwfqRetireAndQueue(VOID)
{
  DISP_RIG            R;
  PRKG_DISP           Disp;
  RKG_DISP_HWFQ_SOURCE *Q;
  PRKG_DISP_HWFQ_LAYER Lay;
  DXGK_FLIPQUEUE_LOG_ENTRY Ring[3][4];
  ULONG64             Ids[3];
  ULONG64             Ids2[3];
  ULONG64             Ids3[3];
  ULONG64             Ids4[3];
  ULONG               L;
  ULONG               Mark;
  DXGKARG_CANCELQUEUEDFLIPS Args;
  NTSTATUS            St;
  LONG                Lat0;
  LONG                OsLat0;
  RKG_DISP_HWFQ_CANCEL_LOG Rec;

  KmdCaseBegin("disp-hwfq-retire-queue");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL)
  {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Q = &Disp->Hwfq.Src[0];
  R.Dev->Hwfq.Declared = 1;
  Disp->Src[0].TargetMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 0);
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;

  // 固定的 QPC 频率与 0.1 s 帧长（100 Hz 名义 = 周期 1,000,000 计数，容差内）。
  Disp->Hwfq.QpcFreq = 10000000ull;
  Disp->Hwfq.Clk[0].Fs = 10000000ull;
  Disp->Hwfq.Clk[0].Period = 1000000ull;
  Disp->Hwfq.IsrNow = 10000000ull;
  Disp->Vrr[0].Stale = 0;
  Disp->Vrr[0].Vnom = 100u;
  Disp->Vrr[0].Htotal = 1000u;
  Disp->Vrr[0].PclkKhz = 1000u;
  RtlZeroMemory(Ring, sizeof Ring);
  for (L = 0; L < 3u; L++)
  {
    Lay = &Disp->Hwfq.Layer[0][L];
    Lay->Ring.Buffer = (uint64_t)(ULONG_PTR)&Ring[L][0];
    Lay->Ring.Entries = 4u;
    Lay->Ring.Index = 0u;
    Lay->Ring.Given = 1u;
  }
  KCHECK(RkgDispHwfqLogBuf(Disp, 0, 0) && RkgDispHwfqLogBufAny(Disp, 0) && !RkgDispHwfqLogBuf(Disp, RKG_DISP_SRC_COUNT, 0),
         "HwfqLogBuf with ring set: layer0 %u, any %u, bad source %u", (UINT)RkgDispHwfqLogBuf(Disp, 0, 0),
         (UINT)RkgDispHwfqLogBufAny(Disp, 0), (UINT)RkgDispHwfqLogBuf(Disp, RKG_DISP_SRC_COUNT, 0));

  // 1. 参数守卫不改变状态。
  Ids[0] = 111ull;
  Ids[1] = 0ull;
  Ids[2] = 0ull;
  KCHECK(Disp->Hwfq.Layer[0][0].Ring.Index == 0u, "Hwfq ring index before retire: %u", Disp->Hwfq.Layer[0][0].Ring.Index);
  RkgDispHwfqRetire(NULL, 0, 1u, Ids, FALSE);
  RkgDispHwfqRetire(Disp, 0, 1u, NULL, FALSE);
  RkgDispHwfqRetire(Disp, RKG_DISP_SRC_COUNT, 1u, Ids, FALSE);
  KCHECK(Disp->Hwfq.Layer[0][0].Ring.Index == 0u && Disp->Hwfq.Layer[0][0].Shown == 0 &&
             Disp->Hwfq.Layer[0][0].Cancelled == 0 && Q->Late[0] == 0,
         "HwfqRetire bad args left state unchanged: index %u, shown %ld, cancelled %ld, late %ld",
         Disp->Hwfq.Layer[0][0].Ring.Index, Disp->Hwfq.Layer[0][0].Shown, Disp->Hwfq.Layer[0][0].Cancelled, Q->Late[0]);

  // 2. Shown=TRUE、驱动侧晚（Target=FirstFs=9M, Shown=10M, 帧长 1M）：层 0 与层 2 写日志并各计 late 1；
  //    层 1 的编号为 0 被跳过（它的 Target/FirstFs 保留），共享输出时刻。
  Q->Target[0] = 9000000ull;
  Q->FirstFs[0] = 9000000ull;
  Q->Target[1] = 777ull;
  Q->FirstFs[1] = 888ull;
  Q->Target[2] = 9000000ull;
  Q->FirstFs[2] = 9000000ull;
  Ids[0] = 111ull;
  Ids[1] = 0ull;
  Ids[2] = 333ull;
  RkgDispHwfqRetire(Disp, 0, 0x7u, Ids, TRUE);
  KCHECK(Disp->Hwfq.Layer[0][0].Ring.Index == 1u && Disp->Hwfq.Layer[0][2].Ring.Index == 1u &&
             Disp->Hwfq.Layer[0][1].Ring.Index == 0u && Ring[0][0].PresentId == 111ull &&
             Ring[0][0].PresentTimestamp == 10000000ull && Ring[2][0].PresentId == 333ull &&
             Ring[2][0].PresentTimestamp == 10000000ull && Disp->Hwfq.Layer[0][0].Shown == 1 &&
             Disp->Hwfq.Layer[0][2].Shown == 1 && Disp->Hwfq.Layer[0][1].Shown == 0 &&
             Q->Target[0] == 0ull && Q->FirstFs[0] == 0ull && Q->Target[2] == 0ull && Q->FirstFs[2] == 0ull &&
             Q->Target[1] == 777ull && Q->FirstFs[1] == 888ull && Q->Late[0] == 1 && Q->OsLate[0] == 0 &&
             Q->Late[2] == 1 && Q->OsLate[2] == 0,
         "HwfqRetire Shown late: ring idx %u/%u/%u, entry0 %llu@%llu, entry2 %llu@%llu, shown %ld/%ld, target/fs 0 0 "
         "(t%llu f%llu), layer1 kept %llu/%llu, late %ld/%ld, oslate %ld/%ld",
         Disp->Hwfq.Layer[0][0].Ring.Index, Disp->Hwfq.Layer[0][1].Ring.Index, Disp->Hwfq.Layer[0][2].Ring.Index,
         (unsigned long long)Ring[0][0].PresentId, (unsigned long long)Ring[0][0].PresentTimestamp,
         (unsigned long long)Ring[2][0].PresentId, (unsigned long long)Ring[2][0].PresentTimestamp,
         Disp->Hwfq.Layer[0][0].Shown, Disp->Hwfq.Layer[0][2].Shown, (unsigned long long)Q->Target[0],
         (unsigned long long)Q->FirstFs[0], (unsigned long long)Q->Target[1], (unsigned long long)Q->FirstFs[1],
         Q->Late[0], Q->Late[2], Q->OsLate[0], Q->OsLate[2]);

  // 3. Shown=TRUE、系统交来晚而驱动侧不晚（Target=9M, FirstFs=10M, Shown=10M）：OsLate +1，Late 不变。
  Q->Target[0] = 9000000ull;
  Q->FirstFs[0] = 10000000ull;
  Lat0 = Q->Late[0];
  OsLat0 = Q->OsLate[0];
  Ids2[0] = 222ull;
  Ids2[1] = 0ull;
  Ids2[2] = 0ull;
  RkgDispHwfqRetire(Disp, 0, 0x1u, Ids2, TRUE);
  KCHECK(Disp->Hwfq.Layer[0][0].Ring.Index == 2u && Ring[0][1].PresentId == 222ull &&
             Ring[0][1].PresentTimestamp == 10000000ull && Disp->Hwfq.Layer[0][0].Shown == 2 &&
             Q->OsLate[0] == OsLat0 + 1 && Q->Late[0] == Lat0 && Q->Target[0] == 0ull && Q->FirstFs[0] == 0ull,
         "HwfqRetire Shown OS-late only: index %u, entry1 %llu@%llu, shown %ld, late %ld (want %ld), oslate %ld (want %ld), "
         "target/fs %llu/%llu",
         Disp->Hwfq.Layer[0][0].Ring.Index, (unsigned long long)Ring[0][1].PresentId,
         (unsigned long long)Ring[0][1].PresentTimestamp, Disp->Hwfq.Layer[0][0].Shown, Q->Late[0], Lat0,
         Q->OsLate[0], OsLat0 + 1, (unsigned long long)Q->Target[0], (unsigned long long)Q->FirstFs[0]);

  // 4. Shown=FALSE：记已取消日志（时间戳 0）并清该层时刻，不增 Shown/Late。
  Q->Target[1] = 777ull;
  Q->FirstFs[1] = 888ull;
  Ids3[0] = 0ull;
  Ids3[1] = 222ull;
  Ids3[2] = 0ull;
  RkgDispHwfqRetire(Disp, 0, 0x2u, Ids3, FALSE);
  KCHECK(Disp->Hwfq.Layer[0][1].Ring.Index == 1u && Ring[1][0].PresentId == 222ull &&
             Ring[1][0].PresentTimestamp == 0ull && Disp->Hwfq.Layer[0][1].Cancelled == 1 &&
             Disp->Hwfq.Layer[0][1].Shown == 0 && Q->Target[1] == 0ull && Q->FirstFs[1] == 0ull &&
             Q->Late[1] == 0 && Q->OsLate[1] == 0,
         "HwfqRetire Shown FALSE: index %u, entry %llu@%llu (want ts 0), cancelled %ld, shown %ld, target/fs %llu/%llu, "
         "late %ld/%ld",
         Disp->Hwfq.Layer[0][1].Ring.Index, (unsigned long long)Ring[1][0].PresentId,
         (unsigned long long)Ring[1][0].PresentTimestamp, Disp->Hwfq.Layer[0][1].Cancelled,
         Disp->Hwfq.Layer[0][1].Shown, (unsigned long long)Q->Target[1], (unsigned long long)Q->FirstFs[1], Q->Late[1],
         Q->OsLate[1]);

  // 5. 没有日志缓冲：丢弃计数并置待写位；given 过的（释放后）另计 Released、记住最后编号。
  Lay = &Disp->Hwfq.Layer[0][2];
  Lay->Ring.Buffer = 0ull;
  Lay->Ring.Entries = 0u;
  Lay->Ring.Given = 0u;
  Q->Target[2] = 9500000ull;
  Q->FirstFs[2] = 10000000ull;
  Ids3[0] = 0ull;
  Ids3[1] = 0ull;
  Ids3[2] = 444ull;
  RkgDispHwfqRetire(Disp, 0, 0x4u, Ids3, TRUE);
  KCHECK(Lay->Ring.Index == 1u && Lay->Dropped == 1 && Lay->DroppedPending == 1 && Lay->Shown == 1 &&
             Q->Target[2] == 0ull && Q->FirstFs[2] == 0ull,
         "HwfqRetire without buffer: index %u (unchanged), dropped %ld (want 1), pending %ld (want 1), shown %ld (want 1), "
         "target/fs %llu/%llu",
         Lay->Ring.Index, Lay->Dropped, Lay->DroppedPending, Lay->Shown, (unsigned long long)Q->Target[2],
         (unsigned long long)Q->FirstFs[2]);
  Lay->Ring.Given = 1u;
  Q->Target[2] = 9500000ull;
  Q->FirstFs[2] = 10000000ull;
  Ids4[0] = 0ull;
  Ids4[1] = 0ull;
  Ids4[2] = 555ull;
  RkgDispHwfqRetire(Disp, 0, 0x4u, Ids4, TRUE);
  KCHECK(Lay->Dropped == 2 && Lay->Released == 1 && Lay->ReleasedPending == 1 && Lay->ReleasedLastId == 555ll &&
             Lay->Ring.Index == 1u && Q->Target[2] == 0ull,
         "HwfqRetire after release: dropped %ld (want 2), released %ld (want 1), pending %ld (want 1), last id %lld (want "
         "555), index %u (unchanged), target %llu",
         Lay->Dropped, Lay->Released, Lay->ReleasedPending, (long long)Lay->ReleasedLastId, Lay->Ring.Index,
         (unsigned long long)Q->Target[2]);

  // 6. 队列推进：3 项入队（层 0 id20；层 1 id5；复杂项层 0/1 id30/40）。CancelQueuedFlips 取消层 0 编号>=15：
  //    取走 2 项、剩 1 项并压紧到下标 0；计数按层累加；取消日志环记下结果并由 LogDrain 写出。
  RtlZeroMemory(Q->Item, sizeof Q->Item);
  Q->Count = 3;
  Q->Item[0].LayerMask = 1u << 0;
  Q->Item[0].PresentId[0] = 20ull;
  Q->Item[1].LayerMask = 1u << 1;
  Q->Item[1].PresentId[1] = 5ull;
  Q->Item[2].LayerMask = (1u << 0) | (1u << 1);
  Q->Item[2].PresentId[0] = 30ull;
  Q->Item[2].PresentId[1] = 40ull;
  KCHECK(RkgDispHwfqQueueNonEmpty(Disp) && Q->Count == 3,
         "Hwfq queue before cancel: non-empty %u, count %ld (want 3)", (UINT)RkgDispHwfqQueueNonEmpty(Disp), Q->Count);
  RtlZeroMemory(&Args, sizeof Args);
  Args.VidPnSourceId = 0;
  Args.LayerIndex = 0;
  Args.PresentIdCancelRequested = 15ull;
  Args.PresentIdCancelled = 0xDEADull;
  St = RkgDispHwfqCancelQueuedFlips(R.Dev, &Args);
  KCHECK(St == STATUS_SUCCESS && Args.PresentIdCancelled == 20ull && Q->Count == 1 &&
             Q->Item[0].LayerMask == (1u << 1) && Q->Item[0].PresentId[1] == 5ull &&
             Q->Item[0].PresentId[0] == 0ull && Disp->Hwfq.Cancelled[0][0] == 2 &&
             Disp->Hwfq.Cancelled[0][1] == 1 && Disp->Hwfq.CancelLogSeq == 1,
         "CancelQueuedFlips layer 0 id>=15: status 0x%08lx, cancelled id %llu (want 20), count %ld (want 1), head mask "
         "0x%x (want 2), head id1 %llu (want 5), head id0 %llu (want 0), cancelled per layer %ld/%ld (want 2/1), log seq %ld",
         St, (unsigned long long)Args.PresentIdCancelled, Q->Count, Q->Item[0].LayerMask,
         (unsigned long long)Q->Item[0].PresentId[1], (unsigned long long)Q->Item[0].PresentId[0],
         Disp->Hwfq.Cancelled[0][0], Disp->Hwfq.Cancelled[0][1], Disp->Hwfq.CancelLogSeq);
  RtlZeroMemory(&Rec, sizeof Rec);
  RtlCopyMemory(&Rec, (const void *)&Disp->Hwfq.CancelLog[0], sizeof Rec);
  KCHECK(Rec.Removed == 2u && Rec.Left == 1u && Rec.Source == 0u && Rec.Mask == 1ull && Rec.Req[0] == 15ull &&
             Rec.Res[0] == 20ull,
         "cancel log record: removed %lu (want 2), left %lu (want 1), source %lu, mask 0x%llx, req %llu, res %llu",
         Rec.Removed, Rec.Left, Rec.Source, (unsigned long long)Rec.Mask, (unsigned long long)Rec.Req[0],
         (unsigned long long)Rec.Res[0]);
  Mark = KmdLogMark();
  RkgDispHwfqLogDrain(Disp);
  KCHECK(KmdLogFind(Mark, "CancelQueuedFlips source 0 cancel #1") != NULL &&
             KmdLogFind(Mark, "2 item(s) removed, 1 left") != NULL,
         "LogDrain after cancel: result line %u, counts line %u",
         (UINT)(KmdLogFind(Mark, "CancelQueuedFlips source 0 cancel #1") != NULL),
         (UINT)(KmdLogFind(Mark, "2 item(s) removed, 1 left") != NULL));

  // 第二次请求层 0 编号>=100：没有取走项，队列不变、计数不变，但仍记一条取消结果（0 removed, 1 left）。
  Args.PresentIdCancelRequested = 100ull;
  Args.PresentIdCancelled = 0xDEADull;
  St = RkgDispHwfqCancelQueuedFlips(R.Dev, &Args);
  KCHECK(St == STATUS_SUCCESS && Args.PresentIdCancelled == 0ull && Q->Count == 1 &&
             Disp->Hwfq.Cancelled[0][0] == 2 && Disp->Hwfq.Cancelled[0][1] == 1 && Disp->Hwfq.CancelLogSeq == 2,
         "CancelQueuedFlips no-match: status 0x%08lx, cancelled id %llu (want 0), count %ld (want 1), cancelled %ld/%ld "
         "(want 2/1), log seq %ld (want 2)",
         St, (unsigned long long)Args.PresentIdCancelled, Q->Count, Disp->Hwfq.Cancelled[0][0],
         Disp->Hwfq.Cancelled[0][1], Disp->Hwfq.CancelLogSeq);
  Mark = KmdLogMark();
  RkgDispHwfqLogDrain(Disp);
  KCHECK(KmdLogFind(Mark, "0 item(s) removed, 1 left") != NULL, "LogDrain after no-match cancel: line %u",
         (UINT)(KmdLogFind(Mark, "0 item(s) removed, 1 left") != NULL));

  // 第三次请求层 1 编号>=1：取走最后一项，队列空。
  RtlZeroMemory(&Args, sizeof Args);
  Args.VidPnSourceId = 0;
  Args.LayerIndex = 1;
  Args.PresentIdCancelRequested = 1ull;
  Args.PresentIdCancelled = 0xDEADull;
  St = RkgDispHwfqCancelQueuedFlips(R.Dev, &Args);
  KCHECK(St == STATUS_SUCCESS && Args.PresentIdCancelled == 5ull && Q->Count == 0 && !RkgDispHwfqQueueNonEmpty(Disp) &&
             Disp->Hwfq.Cancelled[0][1] == 2,
         "CancelQueuedFlips last item: status 0x%08lx, cancelled id %llu (want 5), count %ld (want 0), non-empty %u "
         "(want 0), cancelled layer1 %ld (want 2)",
         St, (unsigned long long)Args.PresentIdCancelled, Q->Count, (UINT)RkgDispHwfqQueueNonEmpty(Disp),
         Disp->Hwfq.Cancelled[0][1]);

  // 队里仍有项时 QueueCompact 直接按位图压紧（公开接口再核对一次头项与计数）。
  RtlZeroMemory(Q->Item, sizeof Q->Item);
  Q->Count = 3;
  Q->Item[0].PresentId[0] = 1ull;
  Q->Item[1].PresentId[0] = 2ull;
  Q->Item[2].PresentId[0] = 3ull;
  {
    uint32_t Remove[3];
    Remove[0] = 0u;
    Remove[1] = 1u;
    Remove[2] = 0u;
    RkgDispHwfqQueueCompact(Q, Remove, 3u);
  }
  KCHECK(Q->Count == 2 && Q->Item[0].PresentId[0] == 1ull && Q->Item[1].PresentId[0] == 3ull,
         "QueueCompact remove middle of 3: count %ld (want 2), item0 %llu (want 1), item1 %llu (want 3)", Q->Count,
         (unsigned long long)Q->Item[0].PresentId[0], (unsigned long long)Q->Item[1].PresentId[0]);
  Q->Count = 0;

  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- vop_mmu 的假寄存器状态机（真实接管与交回要按命令推进 STATUS） -----------------------------------------
// 主机上没有 vop_mmu：这段窗口按真实硬件的语义记账。写 COMMAND 时按命令改本组 STATUS（打开/关闭分页、进入/退出停顿、
// 应答页错误），读 STATUS 回当前值；其余寄存器（DTE_ADDR、INT_MASK、AUTO_GATING）按存取值照存。STATUS 的初值取开发板
// 实测的 0x18（IDLE bit3 + 重放缓冲空 bit4）。
static volatile ULONG g_MmuStat[2];
static volatile LONG  g_MmuCmdOn;
static volatile LONG  g_MmuCmdOff;
static volatile LONG  g_MmuCmdStall;
static volatile LONG  g_MmuCmdUnstall;
static volatile LONG  g_MmuCmdFltDone;

#define RKG_TEST_MMU_IDLE_REPLAY 0x00000018u

static ULONG64 VopMmuRd(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored)
{
  ULONG Off = (ULONG)(Pa - RKG_VOPMMU_WIN_PHYS);
  ULONG Grp = Off / RKG_VOPMMU_GROUP_STRIDE;
  ULONG Inner = Off % RKG_VOPMMU_GROUP_STRIDE;

  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  if (Grp < 2u && Inner == RKG_VID_MMU_STATUS) {
    return (ULONG64)(g_MmuStat[Grp] | RKG_TEST_MMU_IDLE_REPLAY);
  }
  return Stored;
}

static BOOLEAN VopMmuWr(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - RKG_VOPMMU_WIN_PHYS);
  ULONG Grp = Off / RKG_VOPMMU_GROUP_STRIDE;
  ULONG Inner = Off % RKG_VOPMMU_GROUP_STRIDE;

  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  if (Grp < 2u && Inner == RKG_VID_MMU_COMMAND) {
    switch ((ULONG)Value) {
      case RKG_VID_MMU_CMD_ON:
        g_MmuStat[Grp] |= RKG_VID_MMU_ST_PAGING;
        InterlockedIncrement(&g_MmuCmdOn);
        break;
      case RKG_VID_MMU_CMD_OFF:
        g_MmuStat[Grp] &= ~(ULONG)RKG_VID_MMU_ST_PAGING;
        InterlockedIncrement(&g_MmuCmdOff);
        break;
      case RKG_VID_MMU_CMD_STALL:
        g_MmuStat[Grp] |= RKG_VID_MMU_ST_STALL;
        InterlockedIncrement(&g_MmuCmdStall);
        break;
      case RKG_VID_MMU_CMD_UNSTALL:
        g_MmuStat[Grp] &= ~(ULONG)RKG_VID_MMU_ST_STALL;
        InterlockedIncrement(&g_MmuCmdUnstall);
        break;
      case RKG_VID_MMU_CMD_FLT_DONE:
        g_MmuStat[Grp] &= ~(ULONG)RKG_VID_MMU_ST_FAULT;
        InterlockedIncrement(&g_MmuCmdFltDone);
        break;
      default:
        break;
    }
  }
  return TRUE;
}

typedef struct {
  PGPU_DEVICE Dev;
  PRKG_DISP   Disp;
} CORE_RIG;

// 建显示上下文：VOP2 与 vop_mmu 两段窗口都登记（vop_mmu 的窗口在 Create 里映射，接管与交回因此走真正的分页序列）。
static BOOLEAN CoreRigUp(CORE_RIG *R)
{
  RtlZeroMemory(R, sizeof *R);
  R->Dev = KmdDevAdd();
  KmdIfaceInstall(R->Dev);
  (VOID)kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, Vop2Write, NULL);
  g_MmuStat[0] = 0u;
  g_MmuStat[1] = 0u;
  (VOID)kshim_mmio_add("vopmmu", RKG_VOPMMU_WIN_PHYS, RKG_VOPMMU_WIN_LEN, VopMmuRd, VopMmuWr, NULL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  RkgDispSetParams(0, 1);
  NTSTATUS st = RkgDispCreate(R->Dev);
  R->Disp = R->Dev->Disp;
  KCHECK(NT_SUCCESS(st) && R->Disp != NULL && R->Disp->Vop2 != NULL,
         "RkgDispCreate with the vop_mmu window registered: status 0x%08lx, context %p, vop2 %p", st, R->Disp,
         R->Disp ? (PVOID)R->Disp->Vop2 : NULL);
  if (R->Disp == NULL) {
    KmdDevRemove(R->Dev);
    return FALSE;
  }
  return TRUE;
}

static VOID CoreRigDown(CORE_RIG *R)
{
  if (R->Dev != NULL) {
    if (R->Dev->Disp != NULL) RkgDispDestroy(R->Dev);
    RkgVopMmuTableTearDown(RkgEng(R->Dev));
    KmdDevRemove(R->Dev);
  }
}

// 固件留下的第一个口：ESMART2 开着、扫固件帧缓冲，ACT_INFO/VIR 给出 1280×720 pitch 5120（快照据此得到恒等窗口几何）。
#define RKG_TEST_ESMART2_BASE (RKG_DISP_MST_OFF_PORT0 - RKG_DISP_WIN_YRGB_MST_OFF)

// 固件 VP2 上的一组非 CEA 时序：有效区 1280×720，行距 1280×4 = 5120，但总尺寸不是 CEA-861 720p 的 1650×750
// （1640×752），有效边界也不是标准的那几个数。两个尺寸与行距都只能由寄存器原文算出来（宽 = HACT end−start、
// 高 = VACT end−start、行距 = 宽×4），接管里的模式断言因此钉的是解码结果，不是 CEA 兜底的值。
#define RKG_TEST_VP2_HTOTAL_HS_END 0x06680028u   // 总列 1640、hs end 40
#define RKG_TEST_VP2_HACT_ST_END   0x00E805E8u   // 有效 232..1512 → 宽 1280
#define RKG_TEST_VP2_VTOTAL_VS_END 0x02F00004u   // 总行 752、vs end 4
#define RKG_TEST_VP2_VACT_ST_END   0x001C02ECu   // 有效 28..748 → 高 720
#define RKG_TEST_FW_WIDTH          1280u
#define RKG_TEST_FW_HEIGHT         720u
#define RKG_TEST_FW_PITCH          (RKG_TEST_FW_WIDTH * 4u)   // 5120

static VOID CorePokeFirmwarePort0(VOID)
{
  // 两个层序寄存器先摆成与"目标 2 不在拓扑"的划分不同的值：接管末尾的 RkgDispMpoStartup 必须重写它们。
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL ^ 0x00000011u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL ^ 0x00000021u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_MST_OFF_PORT0), (ULONG)BOARD_FW_SCAN_PA);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2)), 0x00000007u);
  // VP2 的时序寄存器按上面的非 CEA 几何编码（H total 1640、hs end 40；HACT 232..1512；V total 752、vs end 4；
  // VACT 28..748）。初始模式的尺寸与行距就从这一组读回算出来（RkgDispCalcSignalFromTiming）：1280×720、行距 5120。
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_HTOTAL_HS_END(RKG_DISP_VP2)), RKG_TEST_VP2_HTOTAL_HS_END);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_HACT_ST_END(RKG_DISP_VP2)), RKG_TEST_VP2_HACT_ST_END);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VP2)), RKG_TEST_VP2_VTOTAL_VS_END);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_VACT_ST_END(RKG_DISP_VP2)), RKG_TEST_VP2_VACT_ST_END);
  kshim_mmio_poke32(VOP2_REG(RKG_TEST_ESMART2_BASE + RKG_DISP_WIN_REGION0_CTRL_OFF),
                    RKG_DISP_LAYER_WIN_EN | (0x04u << 1u));
  kshim_mmio_poke32(VOP2_REG(RKG_TEST_ESMART2_BASE + RKG_DISP_WIN_ACT_INFO_OFF),
                    (RKG_TEST_FW_WIDTH - 1u) | ((RKG_TEST_FW_HEIGHT - 1u) << 16));
  kshim_mmio_poke32(VOP2_REG(RKG_TEST_ESMART2_BASE + RKG_DISP_WIN_VIR_OFF), RKG_TEST_FW_PITCH / 4u);
  kshim_mmio_poke32(VOP2_REG(RKG_TEST_ESMART2_BASE + RKG_DISP_WIN_MST_CBCR_OFF), 0x5A5A0000u);
}

// 1. RkgDispStart 在 GpuDisplay = 1 下真的接管第一个口（读回 ESMART2 MST、VP2 时序，建表并打开分页、换桌面记录、定
//    源 0 初始模式、起第二个口的前提与热插拔线程），之后 RkgDispDestroy 走完交回（写回固件地址、关分页、放页表）。
//    断言绑定返回码、FwScanPa/Src 记录、时序读回、vop_mmu 的 DTE/INT_MASK 与命令序列、OVL 槽划分写入与交回后的读回。
static VOID TestDispStartTakeoverAndHandback(VOID)
{
  CORE_RIG R;
  PRKG_DISP Disp;
  NTSTATUS St;
  ULONG64 OldMst;
  LONG On0;
  LONG Off0;

  KmdCaseBegin("disp-start-takeover-handback");
  if (!CoreRigUp(&R)) {
    KmdCaseEnd();
    return;
  }
  Disp = R.Disp;
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  Disp->HwCursor = 0;

  CorePokeFirmwarePort0();
  ULONG T0 = kshim_mmio_trace_count();
  St = RkgDispStart(R.Dev);
  KCHECK(St == STATUS_SUCCESS && Disp->Post.FwScanPa == BOARD_FW_SCAN_PA &&
             InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0, 0) == (LONG64)BOARD_FW_SCAN_PA &&
             InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0, 0) == 0 &&
             RkgDispReadBase(Disp, RKG_DISP_PORT0) == BOARD_FW_SCAN_PA,
         "RkgDispStart with GpuDisplay 1: status 0x%08lx, FwScanPa 0x%016llx (want 0x%016llx), src0 scan 0x%016llx, "
         "pending %lld, esmart2 mst 0x%016llx", St, (ULONGLONG)Disp->Post.FwScanPa, (ULONGLONG)BOARD_FW_SCAN_PA,
         (ULONGLONG)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0, 0),
         InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0, 0),
         (ULONGLONG)RkgDispReadBase(Disp, RKG_DISP_PORT0));
  KCHECK(Disp->Post.Timing.Valid == 1 && Disp->Post.Timing.HTotalHsEnd == RKG_TEST_VP2_HTOTAL_HS_END &&
             Disp->Post.Timing.HactStEnd == RKG_TEST_VP2_HACT_ST_END && Disp->Post.Timing.VTotalVsEnd == RKG_TEST_VP2_VTOTAL_VS_END &&
             Disp->Post.Timing.VactStEnd == RKG_TEST_VP2_VACT_ST_END && Disp->Post.Timing.DspCtrl == 0x00000007u,
         "VP2 timing read back: valid %lu, htotal_hs 0x%08lx (want 0x%08lx), hact_st 0x%08lx (want 0x%08lx), "
         "vtotal_vs 0x%08lx (want 0x%08lx), vact_st 0x%08lx (want 0x%08lx), dsp_ctrl 0x%08lx (want 0x00000007)",
         (ULONG)Disp->Post.Timing.Valid, Disp->Post.Timing.HTotalHsEnd, (ULONG)RKG_TEST_VP2_HTOTAL_HS_END, Disp->Post.Timing.HactStEnd,
         (ULONG)RKG_TEST_VP2_HACT_ST_END, Disp->Post.Timing.VTotalVsEnd, (ULONG)RKG_TEST_VP2_VTOTAL_VS_END,
         Disp->Post.Timing.VactStEnd, (ULONG)RKG_TEST_VP2_VACT_ST_END, Disp->Post.Timing.DspCtrl);
  KCHECK(Disp->Post.Port0Snap.Valid == 1 && Disp->Post.Port0Snap.WinCount > 0u &&
             InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0) == 0 &&
             InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) == 0,
         "port 0 takeover scan state: snapshot valid %lu (window items %lu), vp standby %ld (want 0), left off %ld (want 0)",
         (ULONG)Disp->Post.Port0Snap.Valid, (ULONG)Disp->Post.Port0Snap.WinCount, InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0),
         InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0));
  // 初始模式必须是"从 VP2 时序解码出来的"那一组：宽 = HACT end−start = 1280、高 = VACT end−start = 720、
  // 行距 = 宽 × 4 = 5120、格式 A8R8G8B8。这组几何不是 CEA-861 1080p60 的兜底值（1920×1080 / 7680），
  // 解码失效退回兜底时三处都对不上；行距也不是固定的 7680。
  KCHECK(Disp->Src[0].Mode.Width == RKG_TEST_FW_WIDTH && Disp->Src[0].Mode.Height == RKG_TEST_FW_HEIGHT &&
             Disp->Src[0].Mode.Pitch == RKG_TEST_FW_PITCH && Disp->Src[0].Mode.Format == RKG_DISP_FMT_A8R8G8B8,
         "takeover mode for source 0 from the VP2 timing readback: %lux%lu pitch %lu (want %ux%u pitch %u) fmt %lu (want %u)",
         (ULONG)Disp->Src[0].Mode.Width, (ULONG)Disp->Src[0].Mode.Height, (ULONG)Disp->Src[0].Mode.Pitch, RKG_TEST_FW_WIDTH,
         RKG_TEST_FW_HEIGHT, RKG_TEST_FW_PITCH, (ULONG)Disp->Src[0].Mode.Format, RKG_DISP_FMT_A8R8G8B8);
  // 同一份解码结果也填进了回执缓冲（RkgDispPostTakeoverMode 的回退分支）：宽、高、行距、格式与扫描地址都对着接管
  // 读回的那一份，系统拿到的开机画面信息因此也不是 CEA 兜底值。
  KCHECK(Disp->Post.AcquireInfo.Width == RKG_TEST_FW_WIDTH && Disp->Post.AcquireInfo.Height == RKG_TEST_FW_HEIGHT &&
             Disp->Post.AcquireInfo.Pitch == RKG_TEST_FW_PITCH && Disp->Post.AcquireInfo.ColorFormat == D3DDDIFMT_A8R8G8B8 &&
             Disp->Post.AcquireInfo.PhysicAddress.QuadPart == (LONGLONG)Disp->Post.FwScanPa,
         "acquire receipt filled from the VP2 timing: %lux%lu pitch %lu fmt %lu pa 0x%016llx (want %ux%u pitch %u fmt %u at "
         "0x%016llx)", (ULONG)Disp->Post.AcquireInfo.Width, (ULONG)Disp->Post.AcquireInfo.Height, (ULONG)Disp->Post.AcquireInfo.Pitch,
         (ULONG)Disp->Post.AcquireInfo.ColorFormat, (ULONGLONG)Disp->Post.AcquireInfo.PhysicAddress.QuadPart, RKG_TEST_FW_WIDTH,
         RKG_TEST_FW_HEIGHT, RKG_TEST_FW_PITCH, D3DDDIFMT_A8R8G8B8, (ULONGLONG)Disp->Post.FwScanPa);
  KCHECK(RkgVopMmuReady() == 1u &&
             kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK) == (ULONG)RKG_VOPMMU_IRQ_MASK &&
             kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK) ==
                 (ULONG)RKG_VOPMMU_IRQ_MASK &&
             kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_DTE_ADDR) != 0u &&
             g_MmuCmdOn >= 2,
         "paging opened on both groups: ready %u, int_mask grp0 0x%08lx grp1 0x%08lx (want 0x%08lx), grp0 dte 0x%08lx "
         "(want non 0), CMD_ON %ld (want >= 2)", RkgVopMmuReady(),
         (ULONG)kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK),
         (ULONG)kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK),
         (ULONG)RKG_VOPMMU_IRQ_MASK, (ULONG)kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_DTE_ADDR),
         (LONG)g_MmuCmdOn);
  // 接管末尾的 RkgDispMpoStartup → RkgDispVpSlotsSplitApply 必须把两个共享寄存器改写成"目标 2 不在拓扑"的划分，
  // 而且写值要逐位对得上：
  //   OVL_LAYER_SEL：接管前固件值 poke 成 BOARD_OVL_LAYER_SEL ^ 0x11 = 0x76543201（槽 0～3 = 1、0、2、3）。
  //     DeskCluster 缺省 3 → 第二个口的桌面记录是 CLUSTER1，划分把 CLUSTER0 归到 VP1，于是 VP1 四格的布局是
  //     "光标 ESMART1(3)、桌面 CLUSTER1(1)、层 1 CLUSTER0(0)、层 2 ESMART0(2)"，自上而下排到槽 3、2、1、0；
  //     底值槽 0～3 是 1、0、2、3，把 1 与 0 对调到槽 2/0 之后是 2、0、1、3，槽 4～7 保持 4、5、6、7 →
  //     0x76543102。只断言"写过"不够：启用、换窗任何一笔都会写这个寄存器。
  //   OVL_PORT_SEL：port mux 改成 VP0 无槽(8)、VP1 3、VP2 7、VP3 7，CLUSTER0 归属改成 VP1；其余位保留固件 poke 的
  //     BOARD_OVL_PORT_SEL ^ 0x21 = 0xA5A47719（高 16 位 0xA5A4）→ 0xA5A40000 | 0x7738 | (1 << 16) = 0xA5A57738。
  // 两个写值都必须不等于测试预置的固件值，否则"改写"可能只是读回了旧值。
  {
    const ULONG64 WantLayer = 0x76543102ull;
    const ULONG64 WantPort = 0xA5A57738ull;
    const ULONG64 PokedLayer = (ULONG64)(BOARD_OVL_LAYER_SEL ^ 0x00000011u);
    const ULONG64 PokedPort = (ULONG64)(BOARD_OVL_PORT_SEL ^ 0x00000021u);
    ULONG64 LayerVal = 0u;
    ULONG64 PortVal = 0u;
    BOOLEAN LayerWrote = LastWrite(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), T0, &LayerVal);
    BOOLEAN PortWrote = LastWrite(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), T0, &PortVal);

    KCHECK(LayerWrote && LayerVal == WantLayer && LayerVal != PokedLayer && PortWrote && PortVal == WantPort &&
               PortVal != PokedPort && InterlockedCompareExchange(&Disp->Port1.Port1BootReady, 0, 0) == 0 &&
               Disp->DpTgt.DpConnStarted == FALSE,
           "takeover writes the mpo slot split: ovl_layer_sel wrote 0x%08llx (want 0x%08llx, not the poked 0x%08llx), "
           "ovl_port_sel wrote 0x%08llx (want 0x%08llx, not the poked 0x%08llx); port 1 preflight not ready (%ld) and no "
           "target 2 binding (started %u)",
           (unsigned long long)LayerVal, (unsigned long long)WantLayer, (unsigned long long)PokedLayer,
           (unsigned long long)PortVal, (unsigned long long)WantPort, (unsigned long long)PokedPort,
           InterlockedCompareExchange(&Disp->Port1.Port1BootReady, 0, 0), (UINT)Disp->DpTgt.DpConnStarted);
  }

  // 音频状态通知排在队里：跑掉，用例结束时不得留下排队的工作项。
  (VOID)kshim_work_run_all();

  // 交回：先把第一个口换到一个不是固件值的地址，再让第二个口"本来就在待机"（DSP_CTRL bit31），停设备时走
  // 写回固件地址 + 第二个口已待机那一档（不重关、不算泄漏），最后关分页并放页表与蓝屏缓冲。
  // 桌面记录此刻可能是 CLUSTER2（分页没有恒等窗口时接管会先关窗再改记录）：按记录写它的 MST，读回才换得掉。
  kshim_mmio_poke32(WinReg(Disp->Desk.DeskWin[RKG_DISP_PORT0], TRUE), (ULONG)BOARD_FLIP_AP_ADDR);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP1)), RKG_DISP_VOP2_VP_STANDBY);
  Disp->Port1.Port1LayerBound = 1;
  OldMst = RkgDispReadBase(Disp, RKG_DISP_PORT0);
  KCHECK(OldMst == BOARD_FLIP_AP_ADDR, "before the stop port 0 scans 0x%016llx (want 0x%016llx)", (ULONGLONG)OldMst,
         (ULONGLONG)BOARD_FLIP_AP_ADDR);
  T0 = kshim_mmio_trace_count();
  On0 = (LONG)g_MmuCmdOn;
  Off0 = (LONG)g_MmuCmdOff;
  RkgDispDestroy(R.Dev);
  KCHECK(kshim_mmio_peek32(VOP2_REG(RKG_DISP_MST_OFF_PORT0)) == (ULONG)BOARD_FW_SCAN_PA &&
             kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK) == 0u &&
             kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK) == 0u &&
             kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_DTE_ADDR) == 0u &&
             kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_DTE_ADDR) == 0u,
         "handback writes the firmware address 0x%016llx to esmart2 (read 0x%08lx), both int_mask 0 (0x%08lx 0x%08lx), "
         "both dte 0 (0x%08lx 0x%08lx)", (ULONGLONG)BOARD_FW_SCAN_PA,
         (ULONG)kshim_mmio_peek32(VOP2_REG(RKG_DISP_MST_OFF_PORT0)),
         (ULONG)kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK),
         (ULONG)kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK),
         (ULONG)kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_DTE_ADDR),
         (ULONG)kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_DTE_ADDR));
  KCHECK(RkgVopMmuReady() == 0u && RkgVopMmuLeakCount() == 0u && R.Dev->Leaked == FALSE && R.Dev->Disp == NULL &&
             g_MmuCmdOff == Off0 + 2 && g_MmuCmdOn == On0,
         "paging closed, page table released: ready %u (want 0), leak count %lu (want 0), leaked %u (want 0), context %p "
         "(want NULL), CMD_OFF %ld (want %ld), CMD_ON %ld (want %ld)", RkgVopMmuReady(), RkgVopMmuLeakCount(),
         (UINT)R.Dev->Leaked, (PVOID)R.Dev->Disp, (LONG)g_MmuCmdOff, Off0 + 2, (LONG)g_MmuCmdOn, On0);
  // 写回那一笔必须带本口 CFG_DONE（第二个口已待机一档不重关、不置 Leaked，由上面的状态断言覆盖）。
  KCHECK(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0,
         "the write back carried VP2 CFG_DONE (found %u)",
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0));

  CoreRigDown(&R);
  KmdCaseEnd();
}

// ---- 整卡复位之前关掉扫光圈的窗口（RkgDispTdrScanStop：TdrCfgWait、WinSemiPlanar、IommuWinOn、关窗写组） ---------
static volatile LONG g_DelayCalls;
static volatile LONG g_DelayClearAfter;

// KeDelayExecutionThread 的钩子：第 N 次等待时把 CFG_DONE 清零（模拟提交位自清）。测试按它核对等待真的发生、轮询有几次。
static VOID CfgDoneDelayHook(VOID)
{
  LONG N = InterlockedIncrement(&g_DelayCalls);

  if (N == InterlockedCompareExchange(&g_DelayClearAfter, 0, 0)) {
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), 0u);
  }
}

static ULONG ReadsOf(ULONG64 Pa, ULONG From)
{
  ULONG n = 0;

  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e && !e->Write && e->Pa == Pa) n++;
  }
  return n;
}

// 2. 复位返回之前：三个目标的桌面窗口置 OLD（之后第一笔翻页才开窗），开着的半平面 ESMART2 被关掉（读 CBCR、清 WIN_EN
//    并按本口 CFG_DONE 提交），层 0 的几何记录清掉；关之前先等没锁存的提交位自清（CFG_DONE 轮询与等待都发生）。
static VOID TestDispTdrScanStop(VOID)
{
  DISP_RIG R;
  PRKG_DISP Disp;
  ULONG64 CtrlPa;
  ULONG64 CbcrPa;
  ULONG64 CfgPa;
  ULONG T0;
  ULONG Polls;

  KmdCaseBegin("disp-tdr-scan-stop");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL) {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0;
  Disp->DpTgt.DpAppliedValid = 0;
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  Disp->Desk.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_ESMART0;
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2)), 0x00000007u);
  CtrlPa = WinReg(RKG_DISP_WIN_ESMART2, FALSE);
  CbcrPa = VOP2_REG(RKG_TEST_ESMART2_BASE + RKG_DISP_WIN_MST_CBCR_OFF);
  // 半平面 YUV（REGION0_CTRL 的格式码 0x04）开着的 ESMART2：复位要读它的 CBCR 再关掉。
  kshim_mmio_poke32(CtrlPa, RKG_DISP_LAYER_WIN_EN | (0x04u << 1u));
  kshim_mmio_poke32(WinReg(RKG_DISP_WIN_ESMART2, TRUE), (ULONG)BOARD_FLIP_AP_ADDR);
  kshim_mmio_poke32(CbcrPa, 0x5A5A0000u);
  // 层 0 的几何记录先显式置成有效（整幅 1:1、线性、A8R8G8B8，源与目标都是 1920×1080）：清零上下文里它本来就是 0，
  // 不先置 1 就断言 Valid == 0 什么也证明不了。复位关掉桌面窗口时按同一写法清它（RkgDispTdrScanStop）。
  Disp->Desk.DeskL0[RKG_DISP_PORT0].WantSeq = 0;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].Whole = 1u;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].Layout = RKG_DISP_LAYOUT_LINEAR;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].Format = D3DDDIFMT_A8R8G8B8;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].Pitch = BOARD_FLIP_PITCH;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].SrcLeft = 0;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].SrcTop = 0;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].SrcW = BOARD_FLIP_WIDTH;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].SrcH = BOARD_FLIP_HEIGHT;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].DstLeft = 0;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].DstTop = 0;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].DstW = BOARD_FLIP_WIDTH;
  Disp->Desk.DeskL0[RKG_DISP_PORT0].DstH = BOARD_FLIP_HEIGHT;
  InterlockedExchange(&Disp->Desk.DeskL0Seq[RKG_DISP_PORT0], 0);
  Disp->Desk.DeskL0[RKG_DISP_PORT0].Valid = 1u;
  // VP2 有一个还没锁存的提交（CFG_DONE 的本口位）：关窗之前要先等它自清。
  CfgPa = VOP2_REG(RKG_DISP_VOP2_CFG_DONE);
  kshim_mmio_poke32(CfgPa, RKG_DISP_CFG_DONE_VP2);
  g_DelayCalls = 0;
  g_DelayClearAfter = 2;
  kshim_delay_hook = CfgDoneDelayHook;
  T0 = kshim_mmio_trace_count();
  RkgDispTdrScanStop(R.Dev, "unit-tdr");
  kshim_delay_hook = NULL;
  Polls = (ULONG)InterlockedCompareExchange(&g_DelayCalls, 0, 0);

  KCHECK(Disp->Reset.TdrDeskHold[RKG_DISP_PORT0] == RKG_DISP_TDRDESK_OLD &&
             Disp->Reset.TdrDeskHold[RKG_DISP_PORT1] == RKG_DISP_TDRDESK_OLD &&
             Disp->Reset.TdrDeskHold[RKG_DISP_TGT_DP] == RKG_DISP_TDRDESK_OLD,
         "desktop windows held after the scanout stop: hold %ld/%ld/%ld (want OLD %u on all three targets)",
         Disp->Reset.TdrDeskHold[0], Disp->Reset.TdrDeskHold[1], Disp->Reset.TdrDeskHold[2], RKG_DISP_TDRDESK_OLD);
  KCHECK((kshim_mmio_peek32(CtrlPa) & RKG_DISP_LAYER_WIN_EN) == 0u &&
             kshim_mmio_find_write(CtrlPa, 0u, T0) >= 0,
         "ESMART2 closed before the reset returns: ctrl @0x%04lx now 0x%08lx (win_en want 0), an enable write was issued "
         "(found %u)", (ULONG)(CtrlPa - RKG_DISP_VOP2_PHYS), (ULONG)kshim_mmio_peek32(CtrlPa),
         (UINT)(kshim_mmio_find_write(CtrlPa, 0u, T0) >= 0));
  KCHECK(ReadsOf(CbcrPa, T0) >= 1u && WriteAt(CfgPa, RKG_DISP_CFG_DONE_VP2, T0) >= 0,
         "the half-planar window's chroma address was read (%lu read(s), want >= 1) and VP2 cfg_done was written for the "
         "close (found %u)", ReadsOf(CbcrPa, T0),
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0));
  KCHECK(Polls >= 2u && ReadsOf(CfgPa, T0) >= 4u,
         "the pending commit was waited for: %lu KeDelay call(s) (want >= 2), %lu cfg_done read(s) (want >= 4)", Polls,
         ReadsOf(CfgPa, T0));
  // 清零那一段的配对写法是 DeskL0Seq 加两次（RkgDispTdrScanStop）；计数也从 0 起，证明这一笔确实是它清的。
  KCHECK(Disp->Desk.DeskL0[RKG_DISP_PORT0].Valid == 0u &&
             InterlockedCompareExchange(&Disp->Desk.DeskL0Seq[RKG_DISP_PORT0], 0, 0) == 2,
         "the port 0 layer 0 geometry (set valid before the stop) is invalidated with the closed desktop window: valid %u "
         "(want 0), seq %ld (want 2)",
         (UINT)Disp->Desk.DeskL0[RKG_DISP_PORT0].Valid,
         InterlockedCompareExchange(&Disp->Desk.DeskL0Seq[RKG_DISP_PORT0], 0, 0));

  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 叠加池的启用、关窗与复位（槽位分配、关窗寄存器、平面记录清除） -----------------------------------------
// 3. RkgDispMpoPoolEnable 按"桌面 CLUSTER2"的布局把层 1 CLUSTER3、层 2 ESMART2 记成启用（Esmart 那一格写窗口延迟），
//    关窗（池撤回与复位两条路径）清窗口使能位与翻页记录，DisableAll 把两个口都收掉。
static VOID TestMpoPoolLifecycle(VOID)
{
  DISP_RIG R;
  PRKG_DISP Disp;
  ULONG64 DlyPa;
  ULONG64 DlyVal;
  ULONG64 Cl3Ctrl;
  ULONG64 Es2Ctrl;
  ULONG64 Cl1Ctrl;
  ULONG64 Cl0Ctrl;
  ULONG T0;

  KmdCaseBegin("disp-mpo-pool-lifecycle");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL) {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Disp->Plane.Mpo = BOARD_MPO;
  Disp->HwCursor = 0;
  Disp->Desk.DeskCluster = 0;
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_CLUSTER2;
  Disp->Desk.DeskWin[RKG_DISP_PORT1] = RKG_DISP_WIN_ESMART0;
  Disp->Tgt[RKG_DISP_PORT1].Feed = RKG_DISP_FEED_NONE;
  // 桌面换到 CLUSTER2 之后的槽划分（与 RkgDispPort0DeskSwitchTo 写下的那一组同形：CLUSTER2 在槽 6、CLUSTER3 槽 5、
  // ESMART2 槽 4，CLUSTER0 归第二个口）。池按这两个共享寄存器的现值算。
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), 0x74563210u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), 0xA5A57738u);
  KCHECK(RkgDispMpoPoolPlanes(Disp, 0) == 3u && RkgDispMpoPoolPlanes(Disp, 1) >= 2u,
         "the pool plans: port 0 %lu plane(s) (want 3), port 1 %lu plane(s) (want >= 2)", RkgDispMpoPoolPlanes(Disp, 0),
         RkgDispMpoPoolPlanes(Disp, 1));

  // 启用：两格都记成启用（CLUSTER3 没有启用期写；ESMART2 写窗口延迟并提交）。
  T0 = kshim_mmio_trace_count();
  RkgDispMpoPoolEnable(Disp, RKG_DISP_PORT0);
  DlyPa = VOP2_REG(RKG_DISP_MPO_SMART_DLY_OFF);
  DlyVal = 0u;
  (VOID)LastWrite(DlyPa, T0, &DlyVal);
  KCHECK(Disp->Plane.MpoOverlayOn[0][0] == 1 && Disp->Plane.MpoOverlayOn[0][1] == 1 &&
             (uint32_t)Disp->Plane.MpoOverlayWin[0][0] == RKG_DISP_WIN_CLUSTER3 &&
             (uint32_t)Disp->Plane.MpoOverlayWin[0][1] == RKG_DISP_WIN_ESMART2,
         "pool enabled on port 0: slot on %ld/%ld (want 1/1), slots use %lu/%lu (want %u/%u) cluster3/esmart2",
         Disp->Plane.MpoOverlayOn[0][0], Disp->Plane.MpoOverlayOn[0][1], (ULONG)Disp->Plane.MpoOverlayWin[0][0],
         (ULONG)Disp->Plane.MpoOverlayWin[0][1], RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIN_ESMART2);
  KCHECK(DlyVal != 0u && kshim_mmio_peek32(DlyPa) == (ULONG)DlyVal &&
             WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0,
         "the esmart slot wrote the window delay @0x%03lx 0x%08llx (read back 0x%08lx, want the same) and committed with "
         "VP2 cfg_done (found %u)", (ULONG)RKG_DISP_MPO_SMART_DLY_OFF, (unsigned long long)DlyVal,
         (ULONG)kshim_mmio_peek32(DlyPa),
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0));
  // 同一个 CFG_DONE 地址上只该出现本口的整字值：VP1/VP0 的值在这一次启用里一次都不能出现（三笔写值的全局提交位
  // 相同，只按位与判不出来，这里比对整个写值）。
  KCHECK(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP1, T0) < 0 &&
             WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, T0) < 0,
         "the port 0 pool enable committed with no other port's value: VP1 %u, VP0 %u (want 0/0)",
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP1, T0) >= 0),
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, T0) >= 0));

  // 模拟两格都被翻页打开：翻页记录也置上，撤回要按记录清。
  Cl3Ctrl = WinReg(RKG_DISP_WIN_CLUSTER3, FALSE);
  Es2Ctrl = WinReg(RKG_DISP_WIN_ESMART2, FALSE);
  kshim_mmio_poke32(Cl3Ctrl, RKG_DISP_LAYER_WIN_EN);
  kshim_mmio_poke32(Es2Ctrl, RKG_DISP_LAYER_WIN_EN);
  InterlockedExchange(&Disp->Plane.MpoFlipWinOn[0], (LONG)(1u << 1u));
  InterlockedExchange(&Disp->Plane.MpoFlipWin[0][1], (LONG)RKG_DISP_WIN_CLUSTER3);
  // 起点先换：启用那一笔自己就写了 CFG_DONE VP2，沿用启用前的 T0 会让撤回一笔不提交也被那一笔满足。
  T0 = kshim_mmio_trace_count();
  RkgDispMpoPoolDisable(Disp, RKG_DISP_PORT0);
  KCHECK(Disp->Plane.MpoOverlayOn[0][0] == 0 && Disp->Plane.MpoOverlayOn[0][1] == 0 &&
             Disp->Plane.MpoOverlayWin[0][0] == 0 && Disp->Plane.MpoOverlayWin[0][1] == 0 &&
             InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[0], 0, 0) == 0,
         "pool disabled: slots on %ld/%ld (want 0/0), win %ld/%ld (want 0/0), flip layer records 0x%lx (want 0)",
         Disp->Plane.MpoOverlayOn[0][0], Disp->Plane.MpoOverlayOn[0][1], Disp->Plane.MpoOverlayWin[0][0], Disp->Plane.MpoOverlayWin[0][1],
         InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[0], 0, 0));
  KCHECK((kshim_mmio_peek32(Cl3Ctrl) & RKG_DISP_LAYER_WIN_EN) == 0u &&
             (kshim_mmio_peek32(Es2Ctrl) & RKG_DISP_LAYER_WIN_EN) == 0u &&
             WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0,
         "window enables cleared: cluster3 ctrl 0x%08lx, esmart2 ctrl 0x%08lx (both win_en want 0), VP2 cfg_done write "
         "found %u", (ULONG)kshim_mmio_peek32(Cl3Ctrl), (ULONG)kshim_mmio_peek32(Es2Ctrl),
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0));

  // 复位关窗（RkgDispMpoPlanesResetPort）：池的两格与翻页记录都算候选，开着的窗口全关、记录清掉。
  kshim_mmio_poke32(Cl3Ctrl, RKG_DISP_LAYER_WIN_EN);
  kshim_mmio_poke32(Es2Ctrl, RKG_DISP_LAYER_WIN_EN);
  Disp->Plane.MpoOverlayOn[0][0] = 1;
  Disp->Plane.MpoOverlayWin[0][0] = RKG_DISP_WIN_CLUSTER3;
  Disp->Plane.MpoOverlayOn[0][1] = 1;
  Disp->Plane.MpoOverlayWin[0][1] = RKG_DISP_WIN_ESMART2;
  InterlockedExchange(&Disp->Plane.MpoFlipWinOn[0], (LONG)((1u << 1u) | (1u << 2u)));
  InterlockedExchange(&Disp->Plane.MpoFlipWin[0][1], (LONG)RKG_DISP_WIN_CLUSTER3);
  InterlockedExchange(&Disp->Plane.MpoFlipWin[0][2], (LONG)RKG_DISP_WIN_ESMART2);
  // 复位是另一条路径，它的 CFG_DONE 也必须只由它自己这一笔满足。
  T0 = kshim_mmio_trace_count();
  RkgDispMpoPlanesResetPort(Disp, RKG_DISP_PORT0, "unit-reset");
  KCHECK((kshim_mmio_peek32(Cl3Ctrl) & RKG_DISP_LAYER_WIN_EN) == 0u &&
             (kshim_mmio_peek32(Es2Ctrl) & RKG_DISP_LAYER_WIN_EN) == 0u &&
             InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[0], 0, 0) == 0 &&
             WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0,
         "planes reset on port 0: cluster3 0x%08lx, esmart2 0x%08lx (win_en want 0), flip records 0x%lx (want 0), VP2 "
         "cfg_done found %u", (ULONG)kshim_mmio_peek32(Cl3Ctrl), (ULONG)kshim_mmio_peek32(Es2Ctrl),
         InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[0], 0, 0),
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0));

  // DisableAll 收两个口：第二个口的两格（CLUSTER1 与 CLUSTER0）都要关。
  Cl1Ctrl = WinReg(RKG_DISP_WIN_CLUSTER1, FALSE);
  Cl0Ctrl = WinReg(RKG_DISP_WIN_CLUSTER0, FALSE);
  kshim_mmio_poke32(Cl1Ctrl, RKG_DISP_LAYER_WIN_EN);
  kshim_mmio_poke32(Cl0Ctrl, RKG_DISP_LAYER_WIN_EN);
  Disp->Plane.MpoOverlayOn[1][0] = 1;
  Disp->Plane.MpoOverlayWin[1][0] = RKG_DISP_WIN_CLUSTER1;
  Disp->Plane.MpoOverlayOn[1][1] = 1;
  Disp->Plane.MpoOverlayWin[1][1] = RKG_DISP_WIN_CLUSTER0;
  // 第三条路径（两个口一起收）也只从这一次调用起算：第二个口的 CFG_DONE 不能靠前面的调用满足。
  T0 = kshim_mmio_trace_count();
  RkgDispMpoPoolDisableAll(Disp);
  KCHECK(Disp->Plane.MpoOverlayOn[1][0] == 0 && Disp->Plane.MpoOverlayOn[1][1] == 0 &&
             (kshim_mmio_peek32(Cl1Ctrl) & RKG_DISP_LAYER_WIN_EN) == 0u &&
             (kshim_mmio_peek32(Cl0Ctrl) & RKG_DISP_LAYER_WIN_EN) == 0u,
         "DisableAll closed both port 1 slots: on %ld/%ld (want 0/0), cluster1 ctrl 0x%08lx, cluster0 ctrl 0x%08lx "
         "(win_en want 0)", Disp->Plane.MpoOverlayOn[1][0], Disp->Plane.MpoOverlayOn[1][1], (ULONG)kshim_mmio_peek32(Cl1Ctrl),
         (ULONG)kshim_mmio_peek32(Cl0Ctrl));
  KCHECK(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP1, T0) >= 0 &&
             WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, T0) < 0,
         "the port 1 close committed with VP1 cfg_done only (VP1 found %u, VP0 found %u)",
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP1, T0) >= 0),
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, T0) >= 0));

  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 中断掩码、确认位与无扫描 VSync（RkgDispConfirmTargets、RkgDispIrqSysOff/IsrSys、IsrVp0、QueueNoScanVsync） ---
// 4. 断言绑定寄存器写入（INT_EN/INT_CLR 的写值）、计数（BusErrCount/BusErrStatus/IsrCount/OffSynthReports）、待报位与
//    上报的目标号/地址。
static ULONG64 NotifyPaOf(UINT Index, ULONG *Target, UINT *Type)
{
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(Index);

  *Target = 0;
  *Type = 0;
  if (d == NULL) return 0;
  *Type = (UINT)d->InterruptType;
  if (d->InterruptType == DXGK_INTERRUPT_CRTC_VSYNC) {
    *Target = (ULONG)d->CrtcVsync.VidPnTargetId;
    return (ULONG64)d->CrtcVsync.PhysicalAddress.QuadPart;
  }
  return 0;
}

static VOID TestDispIrqMasksConfirm(VOID)
{
  DISP_RIG R;
  PRKG_DISP Disp;
  ULONG64 En0;
  ULONG64 Clr0;
  ULONG64 En1;
  ULONG64 Clr1;
  ULONG64 V;
  ULONG P0;
  ULONG Got;
  ULONG N0;
  ULONG T0;
  ULONG Tgt;
  UINT Type;
  ULONG64 Pa;
  ISR_CALL C;

  KmdCaseBegin("disp-irq-masks-confirm");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL) {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) | RKG_DISP_TGT_BIT_DP;
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0;
  Disp->Src[0].TargetMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  Disp->Src[1].TargetMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  Disp->Src[2].TargetMask = RKG_DISP_TGT_BIT_DP;

  // 1. 确认目标 = 要写的口（源的 TargetMask 与就绪位图）减掉关停的口。
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 1;
  Got = RkgDispConfirmTargets(Disp, 0);
  KCHECK(Got == RKG_DISP_PORT_BIT(RKG_DISP_PORT0),
         "RkgDispConfirmTargets with ports 0/1 targeted and port 1 powered off: 0x%lx (want 0x%lx, only the scanning "
         "port 0)", Got, RKG_DISP_PORT_BIT(RKG_DISP_PORT0));
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 1;
  Got = RkgDispConfirmTargets(Disp, 0);
  KCHECK(Got == 0u, "both ports powered off: confirm targets 0x%lx (want 0)", Got);
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0;

  // 2. 拆上下文之前屏蔽并清 SYS0/SYS1：INT_EN 写屏蔽值、INT_CLR 写清掉读到的状态。
  En0 = VOP2_REG(RKG_DISP_VOP2_SYS_INT_EN(0));
  Clr0 = VOP2_REG(RKG_DISP_VOP2_SYS_INT_CLR(0));
  En1 = VOP2_REG(RKG_DISP_VOP2_SYS_INT_EN(1));
  Clr1 = VOP2_REG(RKG_DISP_VOP2_SYS_INT_CLR(1));
  kshim_mmio_poke32(En0, 0x00001234u);
  kshim_mmio_poke32(Clr0, 0u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_INT_STATUS(0)), 0x00000006u);
  kshim_mmio_poke32(En1, 0x00000007u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_INT_STATUS(1)), 0x00000002u);
  T0 = kshim_mmio_trace_count();
  RkgDispIrqSysOff(Disp);
  V = 0u;
  (VOID)LastWrite(En0, T0, &V);
  KCHECK(V == RkgDispCalcIntMask(RKG_DISP_VOP2_SYS_INT_ALL) &&
             kshim_mmio_peek32(En0) == RkgDispCalcIntMask(RKG_DISP_VOP2_SYS_INT_ALL),
         "SYS0 INT_EN masked: wrote 0x%llx, read back 0x%08lx (want 0x%08lx)", (unsigned long long)V,
         (ULONG)kshim_mmio_peek32(En0), RkgDispCalcIntMask(RKG_DISP_VOP2_SYS_INT_ALL));
  V = 0u;
  (VOID)LastWrite(Clr0, T0, &V);
  KCHECK(V == RkgDispCalcIntClear(0x00000006u), "SYS0 INT_CLR wrote the latched status clear 0x%llx (want 0x%08llx)",
         (unsigned long long)V, (unsigned long long)RkgDispCalcIntClear(0x00000006u));
  V = 0u;
  (VOID)LastWrite(Clr1, T0, &V);
  KCHECK(V == RkgDispCalcIntClear(0x00000002u) && kshim_mmio_peek32(En1) == RkgDispCalcIntMask(RKG_DISP_VOP2_SYS_INT_ALL),
         "SYS1 masked and cleared: INT_EN 0x%08lx (want 0x%08lx), INT_CLR 0x%llx (want 0x%08llx)",
         (ULONG)kshim_mmio_peek32(En1), RkgDispCalcIntMask(RKG_DISP_VOP2_SYS_INT_ALL), (unsigned long long)V,
         (unsigned long long)RkgDispCalcIntClear(0x00000002u));

  // 3. 系统中断分支：总线错误置位时认领、按读到的值清源、计一组；DPC 写一次总线错误行（BusErrLogged 置 1）。
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_INT_STATUS(0)), RKG_DISP_VOP2_SYS_INT_BUS_ERR);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_INT_STATUS(1)), 0u);
  T0 = kshim_mmio_trace_count();
  C.Dev = R.Dev;
  C.Claimed = FALSE;
  kshim_run_at_irql(KSHIM_DIRQL, IsrAtDirql, &C);
  V = 0u;
  (VOID)LastWrite(Clr0, T0, &V);
  KCHECK(C.Claimed && InterlockedCompareExchange(&Disp->Irq.BusErrCount[0], 0, 0) == 1 &&
             InterlockedCompareExchange(&Disp->Irq.BusErrStatus[0], 0, 0) == (LONG)RKG_DISP_VOP2_SYS_INT_BUS_ERR &&
             V == RkgDispCalcIntClear(RKG_DISP_VOP2_SYS_INT_BUS_ERR),
         "ISR system branch: claimed %u, bus errors %ld (want 1), last status 0x%08x (want 0x%08x), clear write 0x%llx "
         "(want 0x%08llx)", (UINT)C.Claimed, InterlockedCompareExchange(&Disp->Irq.BusErrCount[0], 0, 0),
         (ULONG)InterlockedCompareExchange(&Disp->Irq.BusErrStatus[0], 0, 0), RKG_DISP_VOP2_SYS_INT_BUS_ERR,
         (unsigned long long)V, (unsigned long long)RkgDispCalcIntClear(RKG_DISP_VOP2_SYS_INT_BUS_ERR));
  kshim_run_at_irql(DISPATCH_LEVEL, DpcAtDispatch, R.Dev);
  KCHECK(Disp->Irq.BusErrLogged == 1 && (LONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrPending, 0, 0) == 0,
         "DPC saw the bus error once: BusErrLogged %ld (want 1), pending 0x%lx (want 0)", Disp->Irq.BusErrLogged,
         (LONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrPending, 0, 0));

  // 4. 目标 2（VP0）的帧开始：清源、计 ISR、记帧时刻与待报位，DPC 按目标 2 报出这个源的扫描地址。
  Disp->DpTgt.DpAppliedValid = 1;
  Disp->Tgt[RKG_DISP_TGT_DP].Feed = 0;
  Disp->Src[0].TargetMask |= RKG_DISP_TGT_BIT_DP;
  (VOID)InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, (LONG64)BOARD_FLIP_AP_ADDR);
  Disp->Src[0].ScanSeq = InterlockedCompareExchange(&Disp->Src[0].CommitSeq, 0, 0);
  Disp->Src[0].ScanRefused = 0;
  P0 = VOP2_REG(RKG_DISP_VOP2_VP_INT_STATUS(RKG_DISP_VP0));
  kshim_mmio_poke32(P0, RKG_DISP_VOP2_INT_FS_FIELD);
  T0 = kshim_mmio_trace_count();
  C.Claimed = FALSE;
  kshim_run_at_irql(KSHIM_DIRQL, IsrAtDirql, &C);
  KCHECK(C.Claimed && InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrCount, 0, 0) == 1 &&
             InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.PortVsync100ns[RKG_DISP_TGT_DP], 0, 0) != 0 &&
             ((LONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrPending, 0, 0) & RKG_DISP_PEND_TARGET2) != 0,
         "VP0 frame start: claimed %u, isr count %ld (want 1), target 2 vsync stamp %lld (want non 0), pending 0x%lx "
         "(want TARGET2 set)", (UINT)C.Claimed, InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrCount, 0, 0),
         InterlockedCompareExchange64((volatile LONG64 *)&Disp->Irq.PortVsync100ns[RKG_DISP_TGT_DP], 0, 0),
         (LONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrPending, 0, 0));
  V = 0u;
  (VOID)LastWrite(VOP2_REG(RKG_DISP_VOP2_VP_INT_CLR(RKG_DISP_VP0)), T0, &V);
  KCHECK(V == RkgDispCalcIntClear(RKG_DISP_VOP2_INT_FS_FIELD),
         "VP0 INT_CLR wrote the frame start clear 0x%llx (want 0x%08llx)", (unsigned long long)V,
         (unsigned long long)RkgDispCalcIntClear(RKG_DISP_VOP2_INT_FS_FIELD));
  N0 = KmdNotifyCount();
  kshim_run_at_irql(DISPATCH_LEVEL, DpcAtDispatch, R.Dev);
  Pa = NotifyPaOf(N0, &Tgt, &Type);
  KCHECK(KmdNotifyCount() == N0 + 1 && Pa == BOARD_FLIP_AP_ADDR &&
             Tgt == RKG_DISP_TGT_DP && Type == DXGK_INTERRUPT_CRTC_VSYNC,
         "DPC reports target 2: %lu new notification(s) (want 1), target %lu (want %u), type %u (want %u), pa 0x%016llx "
         "(want 0x%016llx)", KmdNotifyCount() - N0, Tgt, RKG_DISP_TGT_DP, Type, (UINT)DXGK_INTERRUPT_CRTC_VSYNC,
         (unsigned long long)Pa, (unsigned long long)BOARD_FLIP_AP_ADDR);

  // 5. 没有口在扫时打开 CRTC_VSYNC：源 0 的翻页立即排队一次合成 DPC 上报完成（OffSynthReports 计数 + 待报位）。
  Disp->Post.FwScanPa = 0;
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  Disp->DpTgt.DpAppliedValid = 0;
  Disp->Tgt[RKG_DISP_TGT_DP].Feed = RKG_DISP_FEED_NONE;
  Disp->Tgt[RKG_DISP_PORT1].Feed = RKG_DISP_FEED_NONE;
  Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
  Disp->Src[0].TargetMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  (VOID)InterlockedExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, (LONG64)BOARD_FLIP_AP_ADDR);
  Disp->Src[0].ScanSeq = 1;
  Disp->Src[0].CommitSeq = 1;
  Disp->Src[0].ScanRefused = 0;
  Disp->Src[1].TargetMask = 0;
  Disp->Src[2].TargetMask = 0;
  R.Dev->IrqConnected = TRUE;
  T0 = kshim_mmio_trace_count();
  NTSTATUS St = RkgDispControlInterrupt(R.Dev, DXGK_INTERRUPT_CRTC_VSYNC, TRUE);
  KCHECK(NT_SUCCESS(St) && ((LONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrPending, 0, 0) & RKG_DISP_PEND_OFF_SYNTH) != 0 &&
             KmdDpcQueued() >= 1u,
         "ControlInterrupt without any scanning port: status 0x%08lx, synthetic pending 0x%lx (want set), %lu queued DPC "
         "(want >= 1)", St, (LONG)InterlockedCompareExchange((volatile LONG *)&Disp->Irq.IsrPending, 0, 0), KmdDpcQueued());
  N0 = KmdNotifyCount();
  kshim_run_at_irql(DISPATCH_LEVEL, DpcAtDispatch, R.Dev);
  Pa = NotifyPaOf(N0, &Tgt, &Type);
  KCHECK(InterlockedCompareExchange(&Disp->Port0.OffSynthReports[RKG_DISP_PORT0], 0, 0) == 1 &&
             InterlockedCompareExchange(&Disp->Mon.OffReports[RKG_DISP_PORT0], 0, 0) == 1 &&
             KmdNotifyCount() == N0 + 1 && Pa == BOARD_FLIP_AP_ADDR &&
             Tgt == RKG_DISP_PORT0 && Type == DXGK_INTERRUPT_CRTC_VSYNC,
         "synthetic DPC reports the no-scan completion: synth %ld (want 1), off reports %ld (want 1), %lu notification(s) "
         "(want 1), target %lu, pa 0x%016llx (want target 0 at 0x%016llx)",
         InterlockedCompareExchange(&Disp->Port0.OffSynthReports[RKG_DISP_PORT0], 0, 0),
         InterlockedCompareExchange(&Disp->Mon.OffReports[RKG_DISP_PORT0], 0, 0), KmdNotifyCount() - N0, Tgt,
         (unsigned long long)Pa, (unsigned long long)BOARD_FLIP_AP_ADDR);

  DispRigDown(&R);
  KmdCaseEnd();
}

// ---- 已接受翻转的记录与桌面窗口写点（MarkAccepted/TdrRecord/DeskHold/DeskEnPen/FlipTraceRecord） ---------------
// 5. 模式切换（PASSIVE 慢路径）把地址记成已扫（PendingPa 清 0、ScanSeq 与提交同号）、按复位关窗处置补一笔窗口使能；
//    口关着的一笔只记主表面与待生效地址并把复位标记从 OLD 改成 RECORDED、计一次关停翻页；描述配不上的一笔一个寄存器
//    都不写、地址照记成已扫，原因写进 Port0WantWhy；翻页诊断环形按序号记下每一笔的源、分类与地址。
static VOID TestDispFlipAcceptedRecords(VOID)
{
  DISP_RIG R;
  PRKG_DISP Disp;
  DXGKARG_SETVIDPNSOURCEADDRESS A;
  ULONG T0;
  ULONG64 V;
  ULONG64 Es2Ctrl;
  ULONG64 MstPa;
  NTSTATUS St;
  LONG Flip0;
  LONG Down0;

  KmdCaseBegin("disp-flip-accepted-records");
  DispRigUp(&R);
  Disp = R.Disp;
  if (Disp == NULL) {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  Disp->Flip.FlipTrace = (PRKG_DISP_FLIP_TRACE_ENTRY)ExAllocatePool2(
      POOL_FLAG_NON_PAGED, sizeof(RKG_DISP_FLIP_TRACE_ENTRY) * RKG_DISP_FLIP_TRACE_N, RKG_DISP_POOL_TAG);
  Disp->Flip.FlipTrans = (PRKG_DISP_FLIP_TRANS)ExAllocatePool2(
      POOL_FLAG_NON_PAGED, sizeof(RKG_DISP_FLIP_TRANS) * RKG_DISP_FLIP_TRANS_N, RKG_DISP_POOL_TAG);
  KCHECK(Disp->Flip.FlipTrace != NULL && Disp->Flip.FlipTrans != NULL,
         "flip trace buffers allocated: ring %p, transitions %p", (PVOID)Disp->Flip.FlipTrace, (PVOID)Disp->Flip.FlipTrans);
  if (Disp->Flip.FlipTrace == NULL || Disp->Flip.FlipTrans == NULL) {
    DispRigDown(&R);
    KmdCaseEnd();
    return;
  }
  RtlZeroMemory(Disp->Flip.FlipTrace, sizeof(RKG_DISP_FLIP_TRACE_ENTRY) * RKG_DISP_FLIP_TRACE_N);
  RtlZeroMemory(Disp->Flip.FlipTrans, sizeof(RKG_DISP_FLIP_TRANS) * RKG_DISP_FLIP_TRANS_N);
  InterlockedExchange(&Disp->Flip.FlipTraceSeq, 0);
  InterlockedExchange(&Disp->Flip.FlipTransN, 0);
  InterlockedExchange(&Disp->Flip.FlipLastClass[0], (LONG)RKG_DISP_FLIP_CLASS_NONE);

  Es2Ctrl = WinReg(RKG_DISP_WIN_ESMART2, FALSE);
  MstPa = WinReg(RKG_DISP_WIN_ESMART2, TRUE);

  // 1. 复位关窗标记置着时的一笔模式切换（PASSIVE 慢路径）：地址写回并读回确认，记成已扫；处置是"按可见状态开窗"，
  //    使能笔与扫描地址同一笔提交，两个标记清掉。
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_OLD);
  Disp->Src[0].CommitSeq = 1;
  RtlZeroMemory(&A, sizeof A);
  A.VidPnSourceId = 0;
  A.PrimarySegment = RKG_VOPMMU_SEG_APERTURE;
  A.PrimaryAddress.QuadPart = (LONGLONG)BOARD_FLIP_AP_ADDR;
  T0 = kshim_mmio_trace_count();
  Flip0 = InterlockedCompareExchange(&Disp->Flip.FlipCount, 0, 0);
  St = RkgDispSetVidPnSourceAddress(R.Dev, &A);
  V = 0u;
  (VOID)LastWrite(Es2Ctrl, T0, &V);
  KCHECK(St == STATUS_SUCCESS && InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0, 0) ==
                                          (LONG64)BOARD_FLIP_AP_ADDR &&
             InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0, 0) == 0 &&
             InterlockedCompareExchange(&Disp->Src[0].ScanSeq, 0, 0) == 1 &&
             InterlockedCompareExchange(&Disp->Src[0].ScanRefused, 0, 0) == 0,
         "mode switch accepted: status 0x%08lx, src0 scan 0x%016llx (want 0x%016llx), pending %lld (want 0), scan seq %ld "
         "(want 1), refused %ld (want 0)", St,
         (ULONGLONG)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0, 0),
         (ULONGLONG)BOARD_FLIP_AP_ADDR,
         InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].PendingPa, 0, 0),
         InterlockedCompareExchange(&Disp->Src[0].ScanSeq, 0, 0), InterlockedCompareExchange(&Disp->Src[0].ScanRefused, 0, 0));
  KCHECK(InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0) == RKG_DISP_TDRDESK_NONE &&
             (V & RKG_DISP_LAYER_WIN_EN) != 0 &&
             kshim_mmio_find_write(MstPa, 0, T0) >= 0 &&
             WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0,
         "the tdr reset hold was cleared (%ld, want NONE), the desktop window enable was written (0x%08llx, want WIN_EN), "
         "mst and cfg_done written (%u/%u)", InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0),
         (unsigned long long)V, (UINT)(kshim_mmio_find_write(MstPa, 0, T0) >= 0),
         (UINT)(WriteAt(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP2, T0) >= 0));
  KCHECK(InterlockedCompareExchange(&Disp->Flip.FlipCount, 0, 0) == Flip0 + 1 &&
             InterlockedCompareExchange(&Disp->Flip.FlipTraceSeq, 0, 0) >= 1 &&
             Disp->Flip.FlipTrace[0].Pa == BOARD_FLIP_AP_ADDR && Disp->Flip.FlipTrace[0].Source == 0 &&
             InterlockedCompareExchange(&Disp->Flip.FlipLastClass[0], 0, 0) != (LONG)RKG_DISP_FLIP_CLASS_NONE,
         "flip counted and traced: count %ld (want %ld), trace seq %ld (want >= 1), entry0 pa 0x%016llx (want 0x%016llx), "
         "source %u, class change %ld (want != NONE)", InterlockedCompareExchange(&Disp->Flip.FlipCount, 0, 0), Flip0 + 1,
         InterlockedCompareExchange(&Disp->Flip.FlipTraceSeq, 0, 0), (unsigned long long)Disp->Flip.FlipTrace[0].Pa,
         (unsigned long long)BOARD_FLIP_AP_ADDR, (ULONG)Disp->Flip.FlipTrace[0].Source,
         InterlockedCompareExchange(&Disp->Flip.FlipLastClass[0], 0, 0));

  // 2. 两个口都关着的一笔：只记主表面与待生效的一笔，复位标记 OLD -> RECORDED，计一次关停翻页，一个窗口都不写。
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 1);
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT1], 1);
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_OLD);
  Disp->Src[0].CommitSeq = 2;
  T0 = kshim_mmio_trace_count();
  St = Flip(R.Dev, 0, BOARD_FLIP_AP_ADDR_PREV);
  KCHECK(St == STATUS_SUCCESS && Disp->Flip.MainBuf[0].Pa == BOARD_FLIP_AP_ADDR_PREV && Disp->Flip.MainBuf[0].Seq == 2 &&
             (LONG)InterlockedCompareExchange(&Disp->Src[0].PendingSeq, 0, 0) == 2 &&
             InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0) == RKG_DISP_TDRDESK_RECORDED &&
             InterlockedCompareExchange(&Disp->Mon.OffFlips[RKG_DISP_PORT0], 0, 0) == 1,
         "flip with both ports off: status 0x%08lx, main buffer 0x%016llx seq %ld (want 0x%016llx/2), pending seq %ld "
         "(want 2), tdr hold %ld (want RECORDED %u), off flips %ld (want 1)", St, (unsigned long long)Disp->Flip.MainBuf[0].Pa,
         Disp->Flip.MainBuf[0].Seq, (unsigned long long)BOARD_FLIP_AP_ADDR_PREV,
         (LONG)InterlockedCompareExchange(&Disp->Src[0].PendingSeq, 0, 0),
         InterlockedCompareExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], 0, 0), RKG_DISP_TDRDESK_RECORDED,
         InterlockedCompareExchange(&Disp->Mon.OffFlips[RKG_DISP_PORT0], 0, 0));
  KCHECK(kshim_mmio_find_write(MstPa, 0, T0) < 0 && kshim_mmio_find_write(Es2Ctrl, RKG_DISP_LAYER_WIN_EN, T0) < 0 &&
             InterlockedCompareExchange(&Disp->Flip.FlipTraceSeq, 0, 0) == 2 && Disp->Flip.FlipTrace[1].Pa == BOARD_FLIP_AP_ADDR_PREV,
         "no window register was written for the off-port flip (mst %u, enable %u), trace entry 1 pa 0x%016llx (want "
         "0x%016llx)",
         (UINT)(kshim_mmio_find_write(MstPa, 0, T0) >= 0), (UINT)(kshim_mmio_find_write(Es2Ctrl, RKG_DISP_LAYER_WIN_EN, T0) >= 0),
         (unsigned long long)Disp->Flip.FlipTrace[1].Pa, (unsigned long long)BOARD_FLIP_AP_ADDR_PREV);

  // 3. 窗口描述与提交配不上（WantSeq 3 > CommitSeq 2）：一笔都不写，地址照记成已扫，原因写进 Port0WantWhy。
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT0], 0);
  InterlockedExchange((volatile LONG *)&Disp->Mon.PortPowerOff[RKG_DISP_PORT1], 0);
  InterlockedExchange(&Disp->Reset.TdrDeskHold[RKG_DISP_PORT0], (LONG)RKG_DISP_TDRDESK_NONE);
  Disp->FirstPortModeset = 1;
  InterlockedExchange64(&Disp->Port0.Port0Win, (LONG64)RkgDispCalcPort0WinPack(BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH));
  InterlockedExchange(&Disp->Port0.Port0WantSeq, 3);
  Disp->Src[0].CommitSeq = 2;
  T0 = kshim_mmio_trace_count();
  Down0 = InterlockedCompareExchange(&Disp->Flip.FlipDowngrade, 0, 0);
  St = Flip(R.Dev, 0, BOARD_FLIP_AP_ADDR);
  KCHECK(St == STATUS_SUCCESS && kshim_mmio_find_write(MstPa, 0, T0) < 0 &&
             InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0, 0) == (LONG64)BOARD_FLIP_AP_ADDR &&
             InterlockedCompareExchange(&Disp->Port0.Port0WantWhy, 0, 0) == (LONG)RKG_DISP_DESKFLIP_R_SEQ &&
             InterlockedCompareExchange(&Disp->Flip.FlipDowngrade, 0, 0) == Down0 + 1,
         "held flip (window of commit 3, buffer of commit 2): status 0x%08lx, no mst write (%u), address recorded as scanned "
         "0x%016llx, want reason %ld (want %u), downgrades %ld (want %ld)", St,
         (UINT)(kshim_mmio_find_write(MstPa, 0, T0) >= 0),
         (unsigned long long)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[0].ScanPa, 0, 0),
         InterlockedCompareExchange(&Disp->Port0.Port0WantWhy, 0, 0), RKG_DISP_DESKFLIP_R_SEQ,
         InterlockedCompareExchange(&Disp->Flip.FlipDowngrade, 0, 0), Down0 + 1);

  DispRigDown(&R);
  KmdCaseEnd();
}

// =====================================================================================================================
// core_hooks.h：核心文件调显示、视频与 L4 的表 RKG_CORE_HOOKS（gpu_rtpm.c、fw.c、alloc.c 等只经 AddDevice 登记的表调上层）
// =====================================================================================================================
// 函数指针按整数转成 %p 的实参（函数指针与数据指针之间直接转换是编译器扩展，/W4 报 C4152）
#define CORE_FNP(f) ((VOID *)(ULONG_PTR)(f))

// core-hooks-table 核登记：经 KmdDevAdd 建的设备上表指针非空，每一项逐个就是原来点名调用的那个函数（按名字核，不按下标）。
static VOID TestCoreHooksTable(VOID)
{
  KmdCaseBegin("core-hooks-table");
  PGPU_DEVICE Dev = KmdDevAdd();
  const RKG_CORE_HOOKS *H = Dev->CoreHooks;
  KCHECK(H != NULL, "AddDevice registers the core hook table: Dev->CoreHooks = %p (want non-NULL)", (const VOID *)H);
  if (H != NULL) {
    KCHECK(H->GpuPowerOff == &GpuRtpmPowerOffLocked && H->GpuPowerOff != NULL,
      "CoreHooks->GpuPowerOff = %p (want device.c GpuRtpmPowerOffLocked %p)", CORE_FNP(H->GpuPowerOff),
      CORE_FNP(&GpuRtpmPowerOffLocked));
    KCHECK(H->GpuPowerOn == &GpuRtpmPowerOnLocked && H->GpuPowerOn != NULL,
      "CoreHooks->GpuPowerOn = %p (want device.c GpuRtpmPowerOnLocked %p)", CORE_FNP(H->GpuPowerOn),
      CORE_FNP(&GpuRtpmPowerOnLocked));
    KCHECK(H->VopHandbackGet == &RkgVopMmuHandbackGet && H->VopHandbackGet != NULL,
      "CoreHooks->VopHandbackGet = %p (want vopmmu.c RkgVopMmuHandbackGet %p)", CORE_FNP(H->VopHandbackGet),
      CORE_FNP(&RkgVopMmuHandbackGet));
    KCHECK(H->VopHandbackLoad == &RkgVopMmuHandbackLoad && H->VopHandbackLoad != NULL,
      "CoreHooks->VopHandbackLoad = %p (want dispout_core.c RkgVopMmuHandbackLoad %p)", CORE_FNP(H->VopHandbackLoad),
      CORE_FNP(&RkgVopMmuHandbackLoad));
    KCHECK(H->VopStatusNow == &RkgVopMmuStatusNow && H->VopStatusNow != NULL,
      "CoreHooks->VopStatusNow = %p (want vopmmu.c RkgVopMmuStatusNow %p)", CORE_FNP(H->VopStatusNow),
      CORE_FNP(&RkgVopMmuStatusNow));
    KCHECK(H->VopLogPowerOrder == &RkgVopMmuLogPowerOrder && H->VopLogPowerOrder != NULL,
      "CoreHooks->VopLogPowerOrder = %p (want vopmmu.c RkgVopMmuLogPowerOrder %p)", CORE_FNP(H->VopLogPowerOrder),
      CORE_FNP(&RkgVopMmuLogPowerOrder));
    KCHECK(H->VopReady == &RkgVopMmuReady && H->VopReady != NULL,
      "CoreHooks->VopReady = %p (want vopmmu.c RkgVopMmuReady %p)", CORE_FNP(H->VopReady), CORE_FNP(&RkgVopMmuReady));
    KCHECK(H->VopTableDirPa == &RkgVopMmuTableDirPa && H->VopTableDirPa != NULL,
      "CoreHooks->VopTableDirPa = %p (want vopmmu.c RkgVopMmuTableDirPa %p)", CORE_FNP(H->VopTableDirPa),
      CORE_FNP(&RkgVopMmuTableDirPa));
    KCHECK(H->DispRefreshRate == &RkgDispCommitRefreshRate && H->DispRefreshRate != NULL,
      "CoreHooks->DispRefreshRate = %p (want dispout_vidpn.c RkgDispCommitRefreshRate %p)", CORE_FNP(H->DispRefreshRate),
      CORE_FNP(&RkgDispCommitRefreshRate));
    KCHECK(H->DispRotation == &RkgDispDescribeRotation && H->DispRotation != NULL,
      "CoreHooks->DispRotation = %p (want dispout_vidpn.c RkgDispDescribeRotation %p)", CORE_FNP(H->DispRotation),
      CORE_FNP(&RkgDispDescribeRotation));
    KCHECK(H->VidSlowReset == &RkgVidSlowReset && H->VidSlowReset != NULL,
      "CoreHooks->VidSlowReset = %p (want vid_reset.c RkgVidSlowReset %p)", CORE_FNP(H->VidSlowReset),
      CORE_FNP(&RkgVidSlowReset));
    KCHECK(H->DispBltExec == &RkgDispBltExecute && H->DispBltExec != NULL,
      "CoreHooks->DispBltExec = %p (want dispout_blt.c RkgDispBltExecute %p)", CORE_FNP(H->DispBltExec),
      CORE_FNP(&RkgDispBltExecute));
    KCHECK(H->VidNodeTable == &RkgVidNodeTableGet && H->VidNodeTable != NULL,
      "CoreHooks->VidNodeTable = %p (want video_hw.c RkgVidNodeTableGet %p)", CORE_FNP(H->VidNodeTable),
      CORE_FNP(&RkgVidNodeTableGet));
    KCHECK(H->VopFaultCount == &RkgVopMmuFaultCount && H->VopFaultCount != NULL,
      "CoreHooks->VopFaultCount = %p (want vopmmu.c RkgVopMmuFaultCount %p)", CORE_FNP(H->VopFaultCount),
      CORE_FNP(&RkgVopMmuFaultCount));
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// core-hooks-route 核分派：把 Dev->CoreHooks 临时换成记录表（记次数与实参，转调存下的原表），走真实入口——建标准分配
// （RkgDxgkCreateAllocation 每块分配读一次光圈段就绪位）、描述标准分配与 UMD 共享表面（RkgDxgkDescribeAllocation 的旋转与
// 刷新率）——逐项核到了表里。用例结束换回原表。
typedef struct {
  const RKG_CORE_HOOKS *Orig;
  ULONG           PowerOff;
  ULONG           PowerOn;
  ULONG           HbGet;
  ULONG           HbLoad;
  ULONG           StatusNow;
  ULONG           PowerOrder;
  ULONG           Ready;
  ULONG           TableDir;
  ULONG           Refresh;   struct _RKG_DISP *RefreshDisp; ULONG RefreshW; ULONG RefreshH; D3DDDI_RATIONAL RefreshRet;
  ULONG           Rotation;
  ULONG           SlowReset;
  ULONG           Blt;       PGPU_DEVICE BltDev; ULONG BltFence; RKG_DISP_BLT_REC BltRec;
  ULONG           NodeTable;
} CORE_HOOK_REC;
static CORE_HOOK_REC g_CoreRec;

static NTSTATUS RecGpuPowerOff(PGPU_DEVICE Dev, PCSTR Source)
{
  g_CoreRec.PowerOff++;
  return g_CoreRec.Orig->GpuPowerOff(Dev, Source);
}

static NTSTATUS RecGpuPowerOn(PGPU_DEVICE Dev, PCSTR Source)
{
  g_CoreRec.PowerOn++;
  return g_CoreRec.Orig->GpuPowerOn(Dev, Source);
}

static void RecVopHandbackGet(struct _RKG_VOPMMU_HANDBACK *Out)
{
  g_CoreRec.HbGet++;
  g_CoreRec.Orig->VopHandbackGet(Out);
}

static uint32_t RecVopHandbackLoad(void *Pdo, struct _RKG_VOPMMU_HANDBACK *Out)
{
  g_CoreRec.HbLoad++;
  return g_CoreRec.Orig->VopHandbackLoad(Pdo, Out);
}

static uint32_t RecVopStatusNow(uint32_t *Status0, uint32_t *Status1)
{
  g_CoreRec.StatusNow++;
  return g_CoreRec.Orig->VopStatusNow(Status0, Status1);
}

static void RecVopLogPowerOrder(const struct _RKG_VOPMMU_HANDBACK *Hb, const char *Src)
{
  g_CoreRec.PowerOrder++;
  g_CoreRec.Orig->VopLogPowerOrder(Hb, Src);
}

static uint32_t RecVopReady(void)
{
  g_CoreRec.Ready++;
  return g_CoreRec.Orig->VopReady();
}

static uint64_t RecVopTableDirPa(void)
{
  g_CoreRec.TableDir++;
  return g_CoreRec.Orig->VopTableDirPa();
}

static D3DDDI_RATIONAL RecDispRefreshRate(struct _RKG_DISP *Disp, ULONG Width, ULONG Height)
{
  g_CoreRec.Refresh++;
  g_CoreRec.RefreshDisp = Disp;
  g_CoreRec.RefreshW = Width;
  g_CoreRec.RefreshH = Height;
  g_CoreRec.RefreshRet = g_CoreRec.Orig->DispRefreshRate(Disp, Width, Height);
  return g_CoreRec.RefreshRet;
}

static D3DDDI_ROTATION RecDispRotation(VOID)
{
  g_CoreRec.Rotation++;
  return g_CoreRec.Orig->DispRotation();
}

static VOID RecVidSlowReset(PGPU_DEVICE Dev)
{
  g_CoreRec.SlowReset++;
  g_CoreRec.Orig->VidSlowReset(Dev);
}

// GDI 位块记录的执行端：只记不转调（不真去写显存），回 STATUS_SUCCESS
static NTSTATUS RecDispBltExec(PGPU_DEVICE Dev, ULONG Fence, const struct _RKG_DISP_BLT_REC *Rec)
{
  g_CoreRec.Blt++;
  g_CoreRec.BltDev = Dev;
  g_CoreRec.BltFence = Fence;
  RtlCopyMemory(&g_CoreRec.BltRec, Rec, sizeof(g_CoreRec.BltRec));
  return STATUS_SUCCESS;
}

static const struct _RKG_VID_NODE_TABLE *RecVidNodeTable(PGPU_DEVICE Dev)
{
  g_CoreRec.NodeTable++;
  return g_CoreRec.Orig->VidNodeTable(Dev);
}

static uint64_t RecVopFaultCount(void)
{
  return g_CoreRec.Orig->VopFaultCount();
}

static const RKG_CORE_HOOKS kCoreRecHooks = {
  RecGpuPowerOff, RecGpuPowerOn, RecVopHandbackGet, RecVopHandbackLoad, RecVopStatusNow, RecVopLogPowerOrder, RecVopReady,
  RecVopTableDirPa, RecDispRefreshRate, RecDispRotation, RecVidSlowReset, RecDispBltExec, RecVidNodeTable, RecVopFaultCount,
};

// UMD 建的共享表面：资源分配、一个分配，资源级私有数据是合格的 RKG_SURF_PRIV（线性 B8G8R8A8，宽高行距取开发板 1080p
// 主表面），每分配私有数据是 Version 2（请求尺寸 = 行距 × 高）。RkgAllocNoteSurf 把表面描述记进分配（Surf ≠ 0）。
static HANDLE SharedSurfCreate(PGPU_DEVICE Dev, NTSTATUS *St)
{
  RKG_SURF_PRIV sp;
  RtlZeroMemory(&sp, sizeof sp);
  sp.Magic = RKG_SURF_PRIV_MAGIC;
  sp.Version = RKG_SURF_PRIV_VERSION;
  sp.Width = BOARD_FLIP_WIDTH;
  sp.Height = BOARD_FLIP_HEIGHT;
  sp.Pitch = BOARD_FLIP_PITCH;
  sp.Format = RKG_DXGI_B8G8R8A8_UNORM;
  sp.MipLevels = 1;
  sp.ArraySize = 1;
  sp.SampleCount = 1;
  sp.Modifier = RKG_SURF_MOD_LINEAR;
  RKG_ALLOC_PRIV2 priv;
  RtlZeroMemory(&priv, sizeof priv);
  priv.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  priv.Base.Version = RKG_ALLOC_PRIV_VERSION_2;
  priv.Size = (uint64_t)BOARD_FLIP_PITCH * BOARD_FLIP_HEIGHT;
  DXGK_ALLOCATIONINFO ai;
  RtlZeroMemory(&ai, sizeof ai);
  ai.pPrivateDriverData = &priv;
  ai.PrivateDriverDataSize = sizeof priv;
  DXGKARG_CREATEALLOCATION ca;
  RtlZeroMemory(&ca, sizeof ca);
  ca.Flags.Resource = 1;
  ca.NumAllocations = 1;
  ca.pAllocationInfo = &ai;
  ca.pPrivateDriverData = &sp;
  ca.PrivateDriverDataSize = sizeof sp;
  *St = RkgDxgkCreateAllocation(Dev, &ca);
  return NT_SUCCESS(*St) ? ai.hAllocation : NULL;
}

// 显示侧登记 GDI 位块记录的入口：登记过的记录逐字节相同才认领得到，认领即作废；改过一个字节的拷贝认领不到。
// 末了用原记录认领一次，把这条登记收回，不给后面的用例留活登记。
static VOID TestHostGdiRecRegister(VOID)
{
  RKG_DISP_BLT_REC Rec;
  RKG_DISP_BLT_REC Copy;

  KmdCaseBegin("host-gdi-rec-register");
  PGPU_DEVICE Dev = KmdDevAdd();

  // 1. 登记一条，认领一次得到；同一条再认领一次得不到（认领即作废）
  BltSysRecord(&Rec, NULL);
  RkgGpuGdiRecRegister(Dev, NULL, &Rec);
  BOOLEAN First = RkgHwqGdiRecClaim(Dev, &Rec);
  BOOLEAN Again = RkgHwqGdiRecClaim(Dev, &Rec);
  KCHECK(First && !Again,
    "register a ColorFill record then claim it twice: first claim %u (want 1), second claim %u (want 0: a claim "
    "retires the registration)", (UINT)First, (UINT)Again);

  // 2. 再登记一条；拷一份改一个字节，拷贝认领不到；原记录认领得到（把这条登记收回）
  BltSysRecord(&Rec, NULL);
  Rec.Ops[0].Color = 0x00604020u;
  RkgGpuGdiRecRegister(Dev, NULL, &Rec);
  RtlCopyMemory(&Copy, &Rec, sizeof(Copy));
  Copy.Ops[0].Color ^= 0x1u;
  BOOLEAN Changed = RkgHwqGdiRecClaim(Dev, &Copy);
  BOOLEAN Orig = RkgHwqGdiRecClaim(Dev, &Rec);
  KCHECK(!Changed && Orig,
    "register another record, claim a copy with one byte changed then the original: copy %u (want 0), original %u "
    "(want 1)", (UINT)Changed, (UINT)Orig);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestCoreHooksRoute(VOID)
{
  DISP_RIG R;

  KmdCaseBegin("core-hooks-route");
  DispRigUp(&R);
  if (!R.Disp) {
    KmdDevRemove(R.Dev);
    KmdCaseEnd();
    return;
  }
  PGPU_DEVICE Dev = R.Dev;
  RtlZeroMemory(&g_CoreRec, sizeof g_CoreRec);
  g_CoreRec.Orig = Dev->CoreHooks;
  Dev->CoreHooks = &kCoreRecHooks;

  // 1. 建一块标准分配（影子表面）：RkgDxgkCreateAllocation 选段时经 VopReady 读一次光圈段就绪位
  ULONG Ready0 = g_CoreRec.Ready;
  HANDLE Ov = OverlayAllocCreate(Dev);
  KCHECK(Ov != NULL && g_CoreRec.Ready >= Ready0 + 1u,
    "standard allocation create: handle %p, CoreHooks->VopReady called %lu time(s) (want >= 1)", (VOID *)Ov,
    g_CoreRec.Ready - Ready0);

  // 2. 描述这块标准分配：旋转经 DispRotation 恰好一次、回 -1；刷新率回创建时记的值，不经 DispRefreshRate
  DXGKARG_DESCRIBEALLOCATION D;
  RtlZeroMemory(&D, sizeof D);
  D.hAllocation = Ov;
  ULONG Rot0 = g_CoreRec.Rotation;
  ULONG Ref0 = g_CoreRec.Refresh;
  NTSTATUS St = RkgDxgkDescribeAllocation(Dev, &D);
  KCHECK(St == STATUS_SUCCESS && g_CoreRec.Rotation == Rot0 + 1u && D.Rotation == (D3DDDI_ROTATION)-1 &&
         g_CoreRec.Refresh == Ref0,
    "describe the standard allocation: status 0x%08lx, CoreHooks->DispRotation +%lu (want 1), rotation %ld (want -1), "
    "CoreHooks->DispRefreshRate +%lu (want 0: standard allocations report the value recorded at create)", St,
    g_CoreRec.Rotation - Rot0, (LONG)D.Rotation, g_CoreRec.Refresh - Ref0);

  // 3. UMD 共享表面：描述时刷新率经 DispRefreshRate 恰好一次，实参是 (Dev->Disp, 宽, 高)，回的就是它的返回值
  NTSTATUS Sc;
  HANDLE Sh = SharedSurfCreate(Dev, &Sc);
  KCHECK(Sh != NULL, "shared surface (RKG_SURF_PRIV %ux%u pitch %u B8G8R8A8) create: status 0x%08lx, handle %p",
    BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, BOARD_FLIP_PITCH, Sc, (VOID *)Sh);
  if (Sh != NULL) {
    RtlZeroMemory(&D, sizeof D);
    D.hAllocation = Sh;
    Rot0 = g_CoreRec.Rotation;
    Ref0 = g_CoreRec.Refresh;
    St = RkgDxgkDescribeAllocation(Dev, &D);
    KCHECK(St == STATUS_SUCCESS && g_CoreRec.Refresh == Ref0 + 1u && g_CoreRec.RefreshDisp == Dev->Disp &&
           g_CoreRec.RefreshW == BOARD_FLIP_WIDTH && g_CoreRec.RefreshH == BOARD_FLIP_HEIGHT &&
           D.RefreshRate.Numerator == g_CoreRec.RefreshRet.Numerator &&
           D.RefreshRate.Denominator == g_CoreRec.RefreshRet.Denominator && g_CoreRec.Rotation == Rot0 + 1u &&
           D.Rotation == (D3DDDI_ROTATION)-1 && D.Width == BOARD_FLIP_WIDTH && D.Height == BOARD_FLIP_HEIGHT,
      "describe the shared surface: status 0x%08lx, CoreHooks->DispRefreshRate +%lu (want 1) with disp %p (want %p) %lux%lu "
      "(want %ux%u), refresh %u/%u (want the hook's %u/%u), DispRotation +%lu (want 1), rotation %ld (want -1), %ux%u", St,
      g_CoreRec.Refresh - Ref0, (VOID *)g_CoreRec.RefreshDisp, (VOID *)Dev->Disp, g_CoreRec.RefreshW, g_CoreRec.RefreshH,
      BOARD_FLIP_WIDTH, BOARD_FLIP_HEIGHT, D.RefreshRate.Numerator, D.RefreshRate.Denominator,
      g_CoreRec.RefreshRet.Numerator, g_CoreRec.RefreshRet.Denominator, g_CoreRec.Rotation - Rot0, (LONG)D.Rotation,
      D.Width, D.Height);
  }

  // 4. GDI 位块记录：登记一条 'DBLT' 记录，持 PagingLock 经执行端执行 → DispBltExec 恰好一次，栅栏号与交来的记录都对
  //    （执行端事后把私有数据的 Magic 清 0，所以与调用之前存下的副本比）；同一条记录再来一次（Magic 已清）→ 不再执行
  RKG_DISP_BLT_REC Rec;
  RKG_DISP_BLT_REC Before;
  uint32_t         Plan = 0xFFFFFFFFu;
  BltSysRecord(&Rec, NULL);
  RtlCopyMemory(&Before, &Rec, sizeof(Before));
  RkgHwqGdiRecRegister(Dev, NULL, &Rec);
  ULONG Blt0 = g_CoreRec.Blt;
  RkgLockAcquire(&Dev->PagingLock);
  ULONG Ex = RkgHwqExecGdiRecord(Dev, NULL, "test", &Rec, (ULONG)sizeof(Rec), 7, &Plan);
  RkgLockRelease(&Dev->PagingLock);
  KCHECK(Ex == 1u && Plan == RKG_HWQ_GDI_EXEC && g_CoreRec.Blt == Blt0 + 1u && g_CoreRec.BltDev == Dev &&
         g_CoreRec.BltFence == 7u && RtlCompareMemory(&g_CoreRec.BltRec, &Before, sizeof(Before)) == sizeof(Before) &&
         Rec.Magic == 0u,
    "GDI record through RkgHwqExecGdiRecord: returned %lu (want 1), plan %u (want EXEC %u), CoreHooks->DispBltExec +%lu "
    "(want 1) with dev %p (want %p) fence %lu (want 7), record handed over equals the registered copy %u, private data magic "
    "0x%08lx afterwards (want 0)", Ex, Plan, RKG_HWQ_GDI_EXEC, g_CoreRec.Blt - Blt0, (VOID *)g_CoreRec.BltDev, (VOID *)Dev,
    g_CoreRec.BltFence, (UINT)(RtlCompareMemory(&g_CoreRec.BltRec, &Before, sizeof(Before)) == sizeof(Before)),
    (ULONG)Rec.Magic);
  RkgLockAcquire(&Dev->PagingLock);
  Ex = RkgHwqExecGdiRecord(Dev, NULL, "test", &Rec, (ULONG)sizeof(Rec), 8, &Plan);
  RkgLockRelease(&Dev->PagingLock);
  KCHECK(Ex == 0u && g_CoreRec.Blt == Blt0 + 1u,
    "the same record again (magic cleared): returned %lu (want 0), CoreHooks->DispBltExec +%lu in total (want still 1)", Ex,
    g_CoreRec.Blt - Blt0);

  // 5. 完成上报：节点 0 不查节点表；节点 1 经 VidNodeTable 查一次（转调原表）。摆一张只有节点 1（引擎 0 = vdec0）的
  //    节点表，节点 1 的完成值落在 Eng[0].VidLastFence；用完清回"没有定下"
  struct _GPU_VIDEO *V = Dev->Vid;
  ULONG Nt0 = g_CoreRec.NodeTable;
  BOOLEAN Sent0 = RkgReportCompleted(Dev, 0, 3);
  ULONG NtAfter0 = g_CoreRec.NodeTable - Nt0;
  RtlZeroMemory(&V->NodeTable, sizeof(V->NodeTable));
  V->NodeTable.Count = 2;
  V->NodeTable.Node[1].EngIx = 0;
  InterlockedExchange(&V->NodeCount, 2);
  LONG Last1 = V->Eng[0].VidLastFence;
  BOOLEAN Sent1 = RkgReportCompleted(Dev, 1, (UINT)(Last1 + 5));
  KCHECK(Sent0 && NtAfter0 == 0u && Sent1 && g_CoreRec.NodeTable == Nt0 + 1u && V->Eng[0].VidLastFence == Last1 + 5,
    "completion reports: node 0 sent %u with CoreHooks->VidNodeTable +%lu (want 1, 0); node 1 sent %u with VidNodeTable +%lu "
    "in total (want 1, 1), vdec0 VidLastFence %ld -> %ld (want +5)", (UINT)Sent0, NtAfter0, (UINT)Sent1,
    g_CoreRec.NodeTable - Nt0, Last1, V->Eng[0].VidLastFence);
  InterlockedExchange(&V->NodeCount, 0);
  RtlZeroMemory(&V->NodeTable, sizeof(V->NodeTable));

  Dev->CoreHooks = g_CoreRec.Orig;
  if (Sh != NULL) OverlayAllocDestroy(Dev, Sh);
  if (Ov != NULL) OverlayAllocDestroy(Dev, Ov);
  DispRigDown(&R);
  KmdCaseEnd();
}

// post-handback-shell 核停机交回的 L4 外壳（device.c 的 RkgDispStopDeviceAndReleasePostDisplayOwnership）：计 DDI 次数、
// 调显示域的本体；本体成功（交回已就绪）才由外壳停设备，本体自己不停。
//   ① 本体的拒绝出口（DisplayInfo 为 NULL）：外壳原样回本体的拒绝码，DDI 计数加 1，StopDevice 计数不变。
//   ② 成功支路：状态照 test_kmd_dispext.c 的 dispext-post-stop-clear 摆（固件帧缓冲、FwScanPa、AcquireInfo、ESMART2 的
//      MST），但可见性那一笔照常生效。先直接调本体：成功、DisplayInfo 是固件地址、StopDevice 计数不变；再经外壳：成功、
//      StopDevice 计数加 1（RkgDxgkStopDevice 走完拆除，显示上下文随之释放）。成功支路在开发板上要等下一次换包才跑到，
//      这里是换包之前唯一的证据。
static VOID TestPostHandbackShell(VOID)
{
  KmdCaseBegin("post-handback-shell");
  // ① 拒绝出口
  {
    PGPU_DEVICE Dev = KmdDevAdd();
    LONG Ddi0 = Dev->Diag.Ddi[RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP];
    LONG Stop0 = Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE];
    NTSTATUS St = RkgDispStopDeviceAndReleasePostDisplayOwnership(Dev, 0, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dev->Diag.Ddi[RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP] == Ddi0 + 1 &&
           Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE] == Stop0,
      "shell with NULL DisplayInfo: status 0x%08lx (want STATUS_INVALID_PARAMETER), stop+release DDI count %ld -> %ld (want "
      "+1), StopDevice count %ld -> %ld (want unchanged)", St, Ddi0,
      Dev->Diag.Ddi[RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP], Stop0, Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE]);
    KmdDevRemove(Dev);
  }
  // ② 成功支路：显示上下文与交回前的状态
  PGPU_DEVICE Dev = KmdDevAdd();
  KmdIfaceInstall(Dev);
  RkgCpuevStartDev(Dev);   // StartDevice 建的 CPU 事件链与工作项：外壳成功之后的 StopDevice 要数它、停它（同 tdr-then-remove）
  (VOID)kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, Vop2Write, NULL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  RkgDispSetParams(0, 1);
  NTSTATUS St = RkgDispCreate(Dev);
  PRKG_DISP Disp = Dev->Disp;
  KCHECK(NT_SUCCESS(St) && Disp != NULL && Disp->Vop2 != NULL, "RkgDispCreate: status 0x%08lx, context %p", St, (VOID *)Disp);
  if (Disp != NULL) {
    RKG_DISP_LAYER_WIN Win;
    DXGK_DISPLAY_INFORMATION Info;
    volatile UCHAR *Fw = kshim_mmio_add("fwfb", BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN, NULL, NULL, NULL);

    memset((void *)Fw, 0xA5, (size_t)BOARD_FW_SCAN_LEN);
    Disp->GpuDisplay = 1;
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
    Disp->Tgt[RKG_DISP_PORT0].Connected = 1;
    Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
    Disp->Tgt[RKG_DISP_PORT1].Feed = RKG_DISP_FEED_NONE;
    Disp->Tgt[RKG_DISP_TGT_DP].Feed = RKG_DISP_FEED_NONE;
    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
    Disp->FirstPortModeset = 0;
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    Disp->HwCursor = 1;
    Disp->Pointer.CursorPa = 0;
    Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
    Disp->Post.AcquireStatus = STATUS_SUCCESS;
    RtlZeroMemory(&Disp->Post.AcquireInfo, sizeof(Disp->Post.AcquireInfo));
    Disp->Post.AcquireInfo.Width = 1920;
    Disp->Post.AcquireInfo.Height = 1080;
    Disp->Post.AcquireInfo.Pitch = 7680;
    Disp->Post.AcquireInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
    Disp->Post.AcquireInfo.AcpiId = 7;
    Disp->Post.AcquireInfo.PhysicAddress.QuadPart = (LONGLONG)BOARD_FW_SCAN_PA;
    if (RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Win) != 0u) {
      kshim_mmio_poke32(VOP2_REG(Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF), (ULONG)BOARD_FW_SCAN_PA);
      kshim_mmio_poke32(VOP2_REG(Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF), 0u);
    }
    const ULONG64 FwPa = Disp->Post.FwScanPa;   // 外壳成功之后显示上下文已释放：要核的值先存进局部

    // 直接调本体：成功、回固件地址，本体不停设备
    LONG Stop0 = Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE];
    LONG Ddi0 = Dev->Diag.Ddi[RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP];
    RtlZeroMemory(&Info, sizeof(Info));
    St = RkgDispPostStopAndRelease(Dev, 0, &Info);
    KCHECK(St == STATUS_SUCCESS && (ULONG64)Info.PhysicAddress.QuadPart == FwPa && Info.Width == 1920 &&
           Info.Height == 1080 && Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE] == Stop0 && Dev->Disp != NULL,
      "body RkgDispPostStopAndRelease called directly: status 0x%08lx (want SUCCESS), DisplayInfo pa 0x%016llx (want "
      "0x%016llx) %lux%lu, StopDevice count %ld -> %ld (want unchanged: the body no longer stops the device), display context "
      "%p (want kept)", St, (ULONGLONG)Info.PhysicAddress.QuadPart, (ULONGLONG)FwPa, (ULONG)Info.Width, (ULONG)Info.Height,
      Stop0, Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE], (VOID *)Dev->Disp);

    // 经外壳：本体同样成功，外壳随后停设备
    ULONG Mark = KmdLogMark();
    RtlZeroMemory(&Info, sizeof(Info));
    St = RkgDispStopDeviceAndReleasePostDisplayOwnership(Dev, 0, &Info);
    Disp = NULL;
    KCHECK(St == STATUS_SUCCESS && (ULONG64)Info.PhysicAddress.QuadPart == FwPa &&
           Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE] == Stop0 + 1 &&
           Dev->Diag.Ddi[RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP] == Ddi0 + 1 && Dev->Disp == NULL &&
           KmdLogFind(Mark, "stop+release: target 0 -> keep port 0") != NULL &&
           KmdLogFind(Mark, "the device stop failed") == NULL,
      "shell success: status 0x%08lx (want SUCCESS), DisplayInfo pa 0x%016llx (want 0x%016llx), StopDevice count %ld -> %ld "
      "(want +1), stop+release DDI count %ld -> %ld (want +1), display context %p (want released by the stop), hand-back line "
      "logged %u, 'device stop failed' logged %u", St, (ULONGLONG)Info.PhysicAddress.QuadPart, (ULONGLONG)FwPa, Stop0,
      Dev->Diag.Ddi[RKG_DDI_STOP_DEVICE], Ddi0, Dev->Diag.Ddi[RKG_DDI_STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP],
      (VOID *)Dev->Disp, KmdLogFind(Mark, "stop+release: target 0 -> keep port 0") != NULL,
      KmdLogFind(Mark, "the device stop failed") != NULL);
  }
  if (Dev->Disp != NULL) {
    RkgVopMmuSetReady(0);
    RkgDispDestroy(Dev);
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) return 2;
  TestHwfqFlushOnce();
  TestTdrResetDisplayOrder();
  TestStopWaitOverlap();
  TestFlipRefuseRecover();
  TestStopCleanup();
  TestEsmartDownDecide();
  TestEsmartPowerOn();
  TestEsmartNoTimeout();
  TestEsmartStop();
  TestVp0StopMasked();
  TestVp0FlipConverges();
  TestVp0HoldBit();
  TestVp0LineFlag();
  TestVp0TargetStopped();
  TestVp0ControlOff();
  TestOverlayOnOff();
  TestMpo3EarlyExitOverlays();
  TestPort1PreflightLeftoverWindow();
  TestPortStates();
  TestVrrLinkInfoCaps();
  TestDispPwrStateMachine();
  TestRtpmHubSinkDispatch();
  TestPort1EdidBackground();
  TestPort1EdidReadFailed();
  TestPort1NotConnectedAtBoot();
  TestDisplayTakeoverAfterGpu();
  TestDispBltSysMap();
  TestDispBltReadVa();
  TestScanAddrRamRejectStored();
  TestScanAddrRamRejectNoBackup();
  TestPostClearFwRamRefused();
  TestFwScanRecordPureAndRegistry();
  TestVop2SettleBothSides();
  TestPwrWindowBlockedBothSides();
  TestPort0NotScanningBothSides();
  TestDeskEnTakeDone();
  TestVpScanningWireEncoding();
  TestHdmiQpMmioWrites();
  TestPort0RetryStopFlags();
  TestHwfqRetireAndQueue();
  TestDispStartTakeoverAndHandback();
  TestDispTdrScanStop();
  TestMpoPoolLifecycle();
  TestDispIrqMasksConfirm();
  TestDispFlipAcceptedRecords();
  TestCoreHooksTable();
  TestCoreHooksRoute();
  TestHostGdiRecRegister();
  TestPostHandbackShell();
  return KmdFinish("test_kmd_disp");
}
