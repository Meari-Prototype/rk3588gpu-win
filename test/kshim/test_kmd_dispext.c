// test_kmd_dispext.c：显示模块的扩展用例——开机接管与交回清黑（dispout_post.c）、硬件光标（dispout_cursor.c、
//   dispout_vop2.c 的光标绑定/解绑）、色彩与 3D 查找表（dispout_color.c、dispout_ctm.c）、可变刷新率（dispout_vrr.c）、
//   DP 输出/AUX 与 HPD（dispout_dp.c、dispout_hpd.c）、休眠恢复（dispout_resume.c）。
//   每组都断言真实寄存器的写入/读回与 RKG_DISP 的状态字段，不以日志作为主判据。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 设备上下文沿用 test_kmd_disp.c 的建法：kshim_mmio_add 登记 VOP2 窗口（0xFDD90000 + 0x4200），CFG_DONE 写入当场锁存
// （读出恒为 0，表示已自清）；另登记 Gamma 查找表、DP0 控制器、CRU、PMU1 窗口，并在 RkgDispCreate 之前把 DP0 窗口交给
// RkgDispSetDpWindow、把 PMU1 映射地址交给 Dev->Pmu，于是 RkgDispCreate 按生产路径映射 VOP2/Gamma/DP/CRU。
// DP 的 AUX 模型把 GENERAL_INTERRUPT 的 AUX_REPLY 位作为写一清零位，并在 AUX_CMD 写入时按 g_DpAuxMode 应答
// （正常读回 / NACK / 状态超时 / 完全不应答）。
#include "kmd_test.h"
#include "../../driver/video.h"  // 驱动的 GPU_VIDEO：包含次序里 WDK 的 km\video.h 排在 driver\ 之前（run-kshim.ps1 的 $kshimInc），写 "video.h" 取到 WDK 的头
#include "dispout.h"
#include "dispout_regs.h"
#include "dispout_ctm.h"
#include "dispout_vrr.h"
#include "dispout_dp.h"
#include "dispout_ddcci.h"
#include "dispout_hdmiqp.h"
#include "dispout_hpd.h"
#include "dispout_hdptx.h"
#include "dispout_wb.h"
#include "jobseq.h"
#include "rk3588gpu.h"
#include "vopmmu.h"
#include "../fixtures/ddi/disp_board.h"
#include <io.h>      // _findfirst / _findnext：dispext-port0-single-writer 列 driver\ 的源文件
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VOP2_REG(off)   (RKG_DISP_VOP2_PHYS + (off))
#define CFG_DONE_PA     VOP2_REG(RKG_DISP_VOP2_CFG_DONE)

// ---- 虚拟 MMIO：VOP2、DP 与通用窗口 ------------------------------------------------------------------------------------
static BOOLEAN g_DropWinRegion0;     // 1 = 丢掉 ESMART2 REGION0_CTRL 的写（测交回时保留口可见性写未确认的失败出口）

static BOOLEAN ExtVop2Write(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa == CFG_DONE_PA) {
    return FALSE;                     // CFG_DONE 当场锁存：读回各口提交位都是 0
  }
  if (g_DropWinRegion0 && Pa == VOP2_REG(0x1C00u + RKG_DISP_WIN_REGION0_CTRL_OFF)) {
    return FALSE;                     // 写不存：读回仍是旧值 0，可见性提交判失败
  }
  return TRUE;
}

// DP AUX 模型。模式：0 = 完全不应答（轮询超时），1 = 正常应答（读回 g_AuxMem），2 = NACK，3 = AUX_STATUS 写超时位。
#define DP_AUX_MODE_NONE     0u
#define DP_AUX_MODE_OK       1u
#define DP_AUX_MODE_NACK     2u
#define DP_AUX_MODE_TIMEOUT  3u

static ULONG g_DpAuxMode;
static ULONG g_DpAuxBase;
static UCHAR g_DpAuxMem[0x400];
static ULONG g_DpAuxAddr;
static ULONG g_DpAuxReq;
static ULONG g_DpAuxLen;
static ULONG g_DpAuxCmdCount;
static UCHAR g_DpAuxWrite[16];
static ULONG g_DpAuxWriteLen;

static VOID DpAuxReset(VOID)
{
  RtlZeroMemory(g_DpAuxMem, sizeof(g_DpAuxMem));
  g_DpAuxMode = DP_AUX_MODE_NONE;
  g_DpAuxBase = 0x100u;
  g_DpAuxAddr = 0xFFFFFFFFu;
  g_DpAuxReq = 0xFFFFFFFFu;
  g_DpAuxLen = 0u;
  g_DpAuxCmdCount = 0u;
  RtlZeroMemory(g_DpAuxWrite, sizeof(g_DpAuxWrite));
  g_DpAuxWriteLen = 0u;
}

static VOID DpAuxPoke(ULONG Off, ULONG Value)
{
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + Off, Value);
}

static ULONG DpAuxPeek(ULONG Off)
{
  return kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + Off);
}

// 把一次请求的应答写进模型寄存器：回复位（GENERAL_INTERRUPT bit1）或 AUX_STATUS。
static VOID DpAuxReply(ULONG Req, ULONG Addr, ULONG Size)
{
  if (g_DpAuxMode == DP_AUX_MODE_NONE) {
    return;                                        // 不应答：GENERAL_INTERRUPT 的回复位保持清 0，驱动轮询到超时
  }
  if (g_DpAuxMode == DP_AUX_MODE_NACK) {
    DpAuxPoke(RKG_DP_REG_AUX_STATUS, 1u << 4);     // native reply = 1：NACK
  } else if (g_DpAuxMode == DP_AUX_MODE_TIMEOUT) {
    DpAuxPoke(RKG_DP_REG_AUX_STATUS, RKG_DP_AUX_STATUS_TIMEOUT);
  } else {
    ULONG Status = 0u;

    if (RkgDpCalcAuxIsRead(Req) != 0 && Size > 0u) {
      uint32_t Words[4] = { 0, 0, 0, 0 };
      UCHAR Buf[RKG_DP_AUX_MAX_BYTES] = { 0 };

      for (ULONG i = 0; i < Size && i < RKG_DP_AUX_MAX_BYTES; i++) {
        if (Addr >= g_DpAuxBase && Addr - g_DpAuxBase + i < sizeof(g_DpAuxMem)) {
          Buf[i] = g_DpAuxMem[Addr - g_DpAuxBase + i];
        }
      }
      RkgDpCalcAuxPack(Buf, Size, Words);
      for (ULONG i = 0; i < 4u; i++) {
        DpAuxPoke(RKG_DP_REG_AUX_DATA0 + 4u * i, Words[i]);
      }
      Status = (Size + 1u) << 19;                  // 应答字节数 = Size + 1
    }
    DpAuxPoke(RKG_DP_REG_AUX_STATUS, Status);
  }
  DpAuxPoke(RKG_DP_REG_GENERAL_INTERRUPT, RKG_DP_GENERAL_AUX_REPLY);
}

static BOOLEAN ExtDpWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  if (Width != 4u) {
    kshim_fail("MMIO", "dp model: a %lu-byte write at 0x%llx", (ULONG)Width, Pa);
  }
  ULONG Off = (ULONG)(Pa - RKG_DISP_DP_WIN_PHYS);
  ULONG Val = (ULONG)Value;

  if (Off == RKG_DP_REG_GENERAL_INTERRUPT) {
    // 写一清零：清掉 Value 里的位，不存原值
    DpAuxPoke(Off, DpAuxPeek(Off) & ~Val);
    return FALSE;                                  // 已自行写入，不让 kshim 再存原值
  }
  if (Off == RKG_DP_REG_AUX_CMD) {
    DpAuxPoke(Off, Val);
    g_DpAuxReq = (Val >> 28) & 0xFu;
    g_DpAuxAddr = (Val >> 8) & 0xFFFFFu;
    g_DpAuxLen = ((Val & 0x10u) != 0u) ? 0u : ((Val & 0xFu) + 1u);
    g_DpAuxCmdCount++;
    if (RkgDpCalcAuxIsRead(g_DpAuxReq) == 0 && g_DpAuxLen > 0u) {
      UCHAR Temp[RKG_DP_AUX_MAX_BYTES];
      uint32_t Words[4];

      for (ULONG i = 0; i < 4u; i++) {
        Words[i] = DpAuxPeek(RKG_DP_REG_AUX_DATA0 + 4u * i);
      }
      RkgDpCalcAuxUnpack(Words, Temp, (g_DpAuxLen > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : g_DpAuxLen);
      g_DpAuxWriteLen = (g_DpAuxLen > sizeof(g_DpAuxWrite)) ? (ULONG)sizeof(g_DpAuxWrite) : g_DpAuxLen;
      RtlCopyMemory(g_DpAuxWrite, Temp, g_DpAuxWriteLen);
    }
    DpAuxReply(g_DpAuxReq, g_DpAuxAddr, g_DpAuxLen);
    return FALSE;
  }
  DpAuxPoke(Off, Val);
  return FALSE;
}

// ---- 显示上下文装置 -----------------------------------------------------------------------------------------------------
typedef struct {
  PGPU_DEVICE      Dev;
  PRKG_DISP        Disp;
  volatile UCHAR  *Vop2;
  volatile UCHAR  *Gamma;
  volatile UCHAR  *Dp;
  volatile UCHAR  *Cru;
  volatile UCHAR  *Pmu;
} EXT_RIG;

static BOOLEAN ExtRigUp(EXT_RIG *R)
{
  RKG_DISP_DP_WIN Dw;
  NTSTATUS St;

  RtlZeroMemory(R, sizeof(*R));
  PGPU_DEVICE Dev = KmdDevAdd();
  R->Dev = Dev;
  KmdIfaceInstall(Dev);
  R->Vop2 = kshim_mmio_add("vop2", RKG_DISP_VOP2_PHYS, RKG_DISP_VOP2_LEN, NULL, ExtVop2Write, NULL);
  R->Gamma = kshim_mmio_add("gamma", RKG_DISP_GAMMA_LUT_PHYS, RKG_DISP_GAMMA_LUT_LEN, NULL, NULL, NULL);
  R->Dp = kshim_mmio_add("dp0", RKG_DISP_DP_WIN_PHYS, RKG_DISP_DP_WIN_LEN, NULL, ExtDpWrite, NULL);
  R->Cru = kshim_mmio_add("cru", RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  R->Pmu = kshim_mmio_add("pmu1", RKG_DISP_PMU1_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  {
    PHYSICAL_ADDRESS PmuPa;

    PmuPa.QuadPart = (LONGLONG)RKG_DISP_PMU1_PHYS;
    Dev->Pmu = (volatile ULONG *)MmMapIoSpaceEx(PmuPa, RKG_DISP_GRF_WIN_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  }
  RtlZeroMemory(&Dw, sizeof(Dw));
  Dw.Have = 1u;
  Dw.Index = 0u;
  Dw.Pa = RKG_DISP_DP_WIN_PHYS;
  Dw.Len = RKG_DISP_DP_WIN_LEN;
  Dw.ShortIndex = RKG_DISP_DP_WIN_NONE;
  RkgDispSetDpWindow(&Dw);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_LAYER_SEL), BOARD_OVL_LAYER_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_OVL_PORT_SEL), BOARD_OVL_PORT_SEL);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_STATUS0), BOARD_SYS_STATUS0);
  RkgDispSetParams(0, 1);
  St = RkgDispCreate(Dev);
  PRKG_DISP Disp = Dev->Disp;
  KCHECK(NT_SUCCESS(St) && Disp != NULL && Disp->Vop2 != NULL && Disp->Gamma != NULL && Disp->DpTgt.Dp.Regs != NULL,
         "RkgDispCreate: status 0x%08lx, context %p, vop2 %p gamma %p dp %p", (ULONG)St, Disp,
         Disp ? (PVOID)Disp->Vop2 : NULL, Disp ? (PVOID)Disp->Gamma : NULL, Disp ? (PVOID)Disp->DpTgt.Dp.Regs : NULL);
  R->Disp = Disp;
  if (!NT_SUCCESS(St) || Disp == NULL) {
    return FALSE;
  }
  Disp->GpuDisplay = 1;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  Disp->HwCursor = RKG_DISP_DEF_HW_CURSOR;
  Disp->GammaLut = 1;
  Disp->Tgt[RKG_DISP_PORT0].Feed = 0u;
  Disp->Tgt[RKG_DISP_PORT1].Feed = RKG_DISP_FEED_NONE;
  Disp->Tgt[RKG_DISP_TGT_DP].Feed = RKG_DISP_FEED_NONE;
  return TRUE;
}

static VOID ExtRigDown(EXT_RIG *R)
{
  if (R->Dev != NULL) {
    if (R->Dev->Disp != NULL) {
      RkgVopMmuSetReady(0);
      RkgDispDestroy(R->Dev);
    }
    KmdDevRemove(R->Dev);
    R->Dev = NULL;
    R->Disp = NULL;
  }
}

// 轨迹里从 From 起最后一次写 Pa 的值；没有时返回 FALSE。
static BOOLEAN ExtLastWrite(ULONG64 Pa, ULONG From, ULONG *Value)
{
  BOOLEAN Found = FALSE;

  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);

    if (e != NULL && e->Write && e->Pa == Pa) {
      *Value = (ULONG)e->Value;
      Found = TRUE;
    }
  }
  return Found;
}

static ULONG ExtWritesSince(ULONG From)
{
  ULONG n = 0;

  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);

    if (e != NULL && e->Write) {
      n++;
    }
  }
  return n;
}

// 定义在 HDPTX 段（按页地址计数），这里先声明：周期帧通知的创建用例要用（它在前）。
static ULONG ExtWritesAt(ULONG64 Pa, ULONG From);

// ---- 1. 开机接管与交回清黑（dispout_post.c） ---------------------------------------------------------------------------
static NTSTATUS g_AcqStatus;
static DXGK_DISPLAY_INFORMATION g_AcqInfo;
static ULONG g_AcqCalls;

static NTSTATUS APIENTRY ExtAcquireCb(HANDLE DeviceHandle, PDXGK_DISPLAY_INFORMATION Info)
{
  UNREFERENCED_PARAMETER(DeviceHandle);
  g_AcqCalls++;
  *Info = g_AcqInfo;
  return g_AcqStatus;
}

static VOID TestPostAcquireTakeover(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-post-acquire-takeover");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;

    RtlZeroMemory(&g_AcqInfo, sizeof(g_AcqInfo));
    g_AcqInfo.Width = 1280;
    g_AcqInfo.Height = 720;
    g_AcqInfo.Pitch = 5120;
    g_AcqInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
    g_AcqInfo.PhysicAddress.QuadPart = 0x12345000;
    g_AcqInfo.TargetId = 1;
    g_AcqInfo.AcpiId = 7;
    g_AcqStatus = STATUS_SUCCESS;
    g_AcqCalls = 0;
    R.Dev->Iface.DxgkCbAcquirePostDisplayOwnership = ExtAcquireCb;
    RkgDispPostAcquire(R.Dev);
    KCHECK(Disp->Post.AcquireStatus == STATUS_SUCCESS && g_AcqCalls == 1 && Disp->Post.AcquireInfo.Width == 1280 &&
           Disp->Post.AcquireInfo.Height == 720 && Disp->Post.AcquireInfo.Pitch == 5120 &&
           Disp->Post.AcquireInfo.PhysicAddress.QuadPart == 0x12345000 && Disp->Post.AcquireInfo.AcpiId == 7,
           "acquire callback copied: status 0x%08lx calls %lu width %lu height %lu pitch %lu pa 0x%llx acpi %lu",
           (ULONG)Disp->Post.AcquireStatus, g_AcqCalls, (ULONG)Disp->Post.AcquireInfo.Width, (ULONG)Disp->Post.AcquireInfo.Height,
           (ULONG)Disp->Post.AcquireInfo.Pitch, (ULONGLONG)Disp->Post.AcquireInfo.PhysicAddress.QuadPart,
           (ULONG)Disp->Post.AcquireInfo.AcpiId);
    RkgDispPostTakeoverMode(R.Dev);
    KCHECK(Disp->Src[0].Mode.Width == 1280 && Disp->Src[0].Mode.Height == 720 && Disp->Src[0].Mode.Pitch == 5120 &&
           Disp->Src[0].Mode.Format == D3DDDIFMT_A8R8G8B8 && Disp->Src[0].Mode.Rotation == D3DDDI_ROTATION_IDENTITY,
           "takeover mode from receipt: %lux%lu pitch %lu fmt %lu rot %lu", Disp->Src[0].Mode.Width,
           Disp->Src[0].Mode.Height, Disp->Src[0].Mode.Pitch, Disp->Src[0].Mode.Format, Disp->Src[0].Mode.Rotation);

    // 没有回执回调：按 STATUS_NOT_SUPPORTED 处理，回执清零
    R.Dev->Iface.DxgkCbAcquirePostDisplayOwnership = NULL;
    Disp->Post.AcquireInfo.Width = 99;
    RkgDispPostAcquire(R.Dev);
    KCHECK(Disp->Post.AcquireStatus == STATUS_NOT_SUPPORTED && Disp->Post.AcquireInfo.Width == 0,
           "without acquire callback: status 0x%08lx width %lu", (ULONG)Disp->Post.AcquireStatus,
           (ULONG)Disp->Post.AcquireInfo.Width);

    // 回退路径：定时读回不可用 → CEA-861 1920x1080，行距 = 宽 × 4，扫描地址取 FwScanPa
    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
    Disp->Post.Timing.Valid = 0;
    RkgDispPostTakeoverMode(R.Dev);
    KCHECK(Disp->Src[0].Mode.Width == 1920 && Disp->Src[0].Mode.Height == 1080 &&
           Disp->Src[0].Mode.Pitch == 7680 && Disp->Src[0].Mode.Format == RKG_DISP_FMT_A8R8G8B8 &&
           Disp->Post.AcquireInfo.Width == 1920 && Disp->Post.AcquireInfo.Height == 1080 && Disp->Post.AcquireInfo.Pitch == 7680 &&
           Disp->Post.AcquireInfo.PhysicAddress.QuadPart == (LONGLONG)BOARD_FW_SCAN_PA &&
           Disp->Post.AcquireStatus == STATUS_NOT_SUPPORTED,
           "takeover fallback: %lux%lu pitch %lu fmt %lu acquire pa 0x%llx status 0x%08lx", Disp->Src[0].Mode.Width,
           Disp->Src[0].Mode.Height, Disp->Src[0].Mode.Pitch, Disp->Src[0].Mode.Format,
           (ULONGLONG)Disp->Post.AcquireInfo.PhysicAddress.QuadPart, (ULONG)Disp->Post.AcquireStatus);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// 交回：无效固件地址、缺失参数与不可用几何必须安全返回失败且不动固件帧缓冲。
static VOID TestPostStopInvalid(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-post-stop-invalid");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    DXGK_DISPLAY_INFORMATION Info;
    volatile UCHAR *Fw;
    NTSTATUS St;
    ULONG Mark;
    ULONG Wr;
    ULONG WinOff = RKG_DISP_WIN_ESMART2;
    RKG_DISP_LAYER_WIN Win;

    Disp->Post.FwScanPa = 0;                            // 没接管：没有可用固件地址
    Disp->FirstPortModeset = 0;
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    Disp->Tgt[RKG_DISP_PORT0].Connected = 0;
    Disp->Post.AcquireStatus = STATUS_SUCCESS;
    RtlZeroMemory(&Disp->Post.AcquireInfo, sizeof(Disp->Post.AcquireInfo));
    Disp->Post.AcquireInfo.Width = 1920;
    Disp->Post.AcquireInfo.Height = 1080;
    Disp->Post.AcquireInfo.Pitch = 7680;
    Disp->Post.AcquireInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
    Disp->Post.AcquireInfo.AcpiId = 7;
    if (RkgDispCalcLayerWindow(WinOff, &Win) != 0u) {
      kshim_mmio_poke32(VOP2_REG(Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF), 0u);
    }
    // 清黑用的固件帧缓冲窗口：整块先填 0x5A，检查失败路径一字不动
    Fw = kshim_mmio_add("fwfb", BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN, NULL, NULL, NULL);
    memset((void *)Fw, 0x5A, (size_t)BOARD_FW_SCAN_LEN);

    St = RkgDispPostStopAndRelease(R.Dev, 0, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER, "stop+release with NULL DisplayInfo: status 0x%08lx", (ULONG)St);
    RtlZeroMemory(&Info, sizeof(Info));
    Mark = kshim_mmio_trace_count();
    St = RkgDispPostStopAndRelease(R.Dev, 0, &Info);
    KCHECK((St == STATUS_UNSUCCESSFUL || St == STATUS_NOT_SUPPORTED) && Info.Width == 0 &&
           Info.PhysicAddress.QuadPart == 0 && ExtWritesSince(Mark) == 0,
           "FwScanPa 0: status 0x%08lx width %lu writes %lu", (ULONG)St, (ULONG)Info.Width, ExtWritesSince(Mark));

    // 非页对齐与 >= 4 GiB 的固件地址都按不可用处理
    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA + 1u;
    Mark = kshim_mmio_trace_count();
    St = RkgDispPostStopAndRelease(R.Dev, 0, &Info);
    KCHECK((St == STATUS_UNSUCCESSFUL || St == STATUS_NOT_SUPPORTED) && ExtWritesSince(Mark) == 0,
           "unaligned FwScanPa: status 0x%08lx writes %lu", (ULONG)St, ExtWritesSince(Mark));
    Disp->Post.FwScanPa = 0x100000000ull;
    Mark = kshim_mmio_trace_count();
    St = RkgDispPostStopAndRelease(R.Dev, 0, &Info);
    KCHECK((St == STATUS_UNSUCCESSFUL || St == STATUS_NOT_SUPPORTED) && ExtWritesSince(Mark) == 0,
           "FwScanPa >= 4 GiB: status 0x%08lx writes %lu", (ULONG)St, ExtWritesSince(Mark));

    // 有效 FwScanPa，但几何不可用：行距短于一行 / 块超过 256 MiB，CalcPostClean 拒绝，固件缓冲一字不动
    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
    if (RkgDispCalcLayerWindow(WinOff, &Win) != 0u) {
      // ESMART2 MST 预置为 FwScanPa，交回时 RkgDispStop 读回已一致，不再写
      kshim_mmio_poke32(VOP2_REG(Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF), (ULONG)BOARD_FW_SCAN_PA);
    }
    Disp->Post.AcquireInfo.Width = 1920;
    Disp->Post.AcquireInfo.Height = 1080;
    Disp->Post.AcquireInfo.Pitch = 100;                 // < 宽 × 4
    St = RkgDispPostStopAndRelease(R.Dev, 0, &Info);
    KCHECK(St == STATUS_UNSUCCESSFUL && (ULONG)Fw[0] == 0x5A && (ULONG)Fw[BOARD_FW_SCAN_LEN - 1u] == 0x5A,
           "pitch too short: status 0x%08lx fw[0] 0x%02x fw[end] 0x%02x", (ULONG)St, (ULONG)Fw[0],
           (ULONG)Fw[BOARD_FW_SCAN_LEN - 1u]);

    Disp->Post.AcquireInfo.Width = 8192;
    Disp->Post.AcquireInfo.Height = 8193;
    Disp->Post.AcquireInfo.Pitch = 32768;               // 32768 * 8193 > 256 MiB
    St = RkgDispPostStopAndRelease(R.Dev, 0, &Info);
    KCHECK(St == STATUS_UNSUCCESSFUL && (ULONG)Fw[0] == 0x5A && ExtWritesSince(Mark) >= 0,
           "oversize framebuffer: status 0x%08lx fw[0] 0x%02x", (ULONG)St, (ULONG)Fw[0]);
    // 确认扫描地址仍未被动过（失败路径不清固件帧缓冲）
    Wr = 0;
    KCHECK(kshim_mmio_peek32(VOP2_REG(Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF)) == (ULONG)BOARD_FW_SCAN_PA &&
           RkgDispReadBase(Disp, RKG_DISP_PORT0) == BOARD_FW_SCAN_PA, "firmware scan address preserved: hw 0x%08lx",
           kshim_mmio_peek32(VOP2_REG(Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF)));
    UNREFERENCED_PARAMETER(Wr);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// 有效交回：固件帧缓冲整块清成黑、保留口可见性置开、返回的 DisplayInfo 是固件地址。
static VOID TestPostStopClear(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-post-stop-clear");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    DXGK_DISPLAY_INFORMATION Info;
    volatile UCHAR *Fw;
    RKG_DISP_LAYER_WIN Win;
    NTSTATUS St;
    BOOLEAN AllZero = TRUE;
    ULONG Ctrl = 0;
    ULONG Mark;

    Fw = kshim_mmio_add("fwfb", BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN, NULL, NULL, NULL);
    memset((void *)Fw, 0xA5, (size_t)BOARD_FW_SCAN_LEN);
    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
    Disp->FirstPortModeset = 0;
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    Disp->Tgt[RKG_DISP_PORT0].Connected = 1;
    Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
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
    RtlZeroMemory(&Info, sizeof(Info));
    g_DropWinRegion0 = TRUE;                       // 可见性那一笔提交不生效：走失败出口，不进入设备停止的总拆除
    Mark = kshim_mmio_trace_count();
    St = RkgDispPostStopAndRelease(R.Dev, 0, &Info);
    g_DropWinRegion0 = FALSE;
    for (ULONG i = 0; i < BOARD_FW_SCAN_LEN; i++) {
      if (Fw[i] != 0u) {
        AllZero = FALSE;
        break;
      }
    }
    KCHECK(St == STATUS_UNSUCCESSFUL, "stop+release visible unconfirmed: status 0x%08lx", (ULONG)St);
    KCHECK(AllZero, "firmware framebuffer cleared to black over the full pitch x height block (%llu bytes)",
           (ULONGLONG)BOARD_FW_SCAN_LEN);
    {
      ULONG Wrote = 0;

      if (RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Win) != 0u) {
        Ctrl = kshim_mmio_peek32(VOP2_REG(Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF));
        KCHECK(ExtLastWrite(VOP2_REG(Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF), Mark, &Wrote) &&
               (Wrote & RKG_DISP_LAYER_WIN_EN) != 0u && (Ctrl & RKG_DISP_LAYER_WIN_EN) == 0u,
               "kept port visibility was written on and read back unconfirmed: wrote 0x%08lx read 0x%08lx", Wrote, Ctrl);
      }
    }
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// A15.1：首口（HDMI0）空着、端口 1 点亮且模式不同于固件缓冲时，交回不得误把待机的端口 0 当保留口；
// 端口 0 的连接态必须与 RkgDispPort0Connected 同口径（HpdPorts bit0 置位取去抖 Connected，否则缺省常连）。
static VOID TestPostStopFirstPortDisconnected(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-post-stop-first-port-disconnected");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    DXGK_DISPLAY_INFORMATION Info;
    RKG_DISP_LAYER_WIN Win;
    NTSTATUS St;
    ULONG Mark;
    ULONG LogMark;
    ULONG64 Region0Pa = 0;

    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
    Disp->Port0Disc.Port0PwrDisc = 0;
    RtlZeroMemory(&Disp->Post.AcquireInfo, sizeof(Disp->Post.AcquireInfo));
    Disp->Post.AcquireInfo.Width = 1920;
    Disp->Post.AcquireInfo.Height = 1080;
    Disp->Post.AcquireInfo.Pitch = 7680;
    Disp->Post.AcquireInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
    Disp->Post.AcquireStatus = STATUS_SUCCESS;
    Disp->Hpd.HpdPorts = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);        // 采端口 0 的 HPD
    Disp->Tgt[RKG_DISP_PORT0].Connected = 0;                   // 端口 0 没接显示器
    Disp->Tgt[RKG_DISP_PORT0].Feed = RKG_DISP_FEED_NONE;       // 不在活动拓扑里
    Disp->Tgt[RKG_DISP_PORT1].Connected = 1;                   // 端口 1 接着
    Disp->Tgt[RKG_DISP_PORT1].Feed = 0;                        // 端口 1 点亮
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
    Disp->Port1.Port1AppliedValid = 1;
    Disp->Port1.Port1Applied.HDisplay = 1280;                        // 模式不同于固件缓冲 1920x1080
    Disp->Port1.Port1Applied.VDisplay = 720;
    if (RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Win) != 0u) {
      Region0Pa = VOP2_REG(Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF);
    }

    RtlZeroMemory(&Info, sizeof(Info));
    LogMark = KmdLogMark();
    Mark = kshim_mmio_trace_count();
    St = RkgDispPostStopAndRelease(R.Dev, 1, &Info);
    KCHECK((St == STATUS_UNSUCCESSFUL || St == STATUS_NOT_SUPPORTED) && ExtWritesSince(Mark) == 0 &&
           (Region0Pa == 0 || kshim_mmio_find_write(Region0Pa, 0, Mark) < 0) &&
           Info.Width == 0 && Info.PhysicAddress.QuadPart == 0,
           "first port unplugged: status 0x%08lx writes %lu port0-window-write %ld width %lu",
           (ULONG)St, ExtWritesSince(Mark), (Region0Pa != 0) ? kshim_mmio_find_write(Region0Pa, 0, Mark) : -1,
           (ULONG)Info.Width);
    KCHECK(KmdLogFind(LogMark, "] E ") == NULL,
           "first port unplugged: no E-level log from the hand back: %s",
           KmdLogFind(LogMark, "disp.post") != NULL ? KmdLogFind(LogMark, "disp.post") : "(none)");
    KCHECK(KmdLogFind(LogMark, "] W disp.post: stop+release: target 1 -> keep port none (neither port can be kept: "
                                    "target 1 cannot stay and port 0 has no monitor)") != NULL,
           "first port unplugged: the keep-port-none rejection is logged at W level");

    // 零回归：HpdPorts = 0（不采端口 0）时端口 0 仍按常连缺省，Tgt[0].Connected = 0 不使它落到"无显示器"拒绝。
    Disp->Hpd.HpdPorts = 0;
    Disp->Tgt[RKG_DISP_PORT0].Connected = 0;
    KCHECK(RkgDispPort0Connected(Disp) == TRUE, "HpdPorts 0: port 0 still reported connected");
    RtlZeroMemory(&Info, sizeof(Info));
    LogMark = KmdLogMark();
    Mark = kshim_mmio_trace_count();
    St = RkgDispPostStopAndRelease(R.Dev, 1, &Info);
    KCHECK(ExtWritesSince(Mark) > 0 && KmdLogFind(LogMark, "port 0 has no monitor") == NULL &&
           KmdLogFind(LogMark, "keep port none") == NULL,
           "HpdPorts 0: port 0 kept despite Tgt[0].Connected 0 (status 0x%08lx, writes %lu)",
           (ULONG)St, ExtWritesSince(Mark));
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 2. 硬件光标（dispout_cursor.c + dispout_vop2.c 光标绑/解） ---------------------------------------------------------
static VOID TestCursor(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-cursor-bind-refresh-off-unbind");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DISP_LAYER_WIN Win;
    ULONG CursorWin = RKG_DISP_CURSOR_WINDOW;
    ULONG CtrlOff = 0;
    BOOLEAN Bound;
    BOOLEAN Ok;

    Disp->HwCursor = 1;
    Disp->Pointer.CursorPa = RKG_VOPMMU_CURSOR_BASE;
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 1);     // 第一个口暂时不出帧：延后绑定
    RtlZeroMemory(&Disp->Pointer.CursorLayer[0], sizeof(Disp->Pointer.CursorLayer[0]));
    Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
    Disp->Tgt[RKG_DISP_PORT1].Feed = RKG_DISP_FEED_NONE;
    Disp->Tgt[RKG_DISP_TGT_DP].Feed = RKG_DISP_FEED_NONE;
    Disp->Src[0].Mode.Width = 1920;
    Disp->Src[0].Mode.Height = 1080;
    Disp->Src[0].Mode.Pitch = 7680;
    Disp->Src[0].Mode.Format = D3DDDIFMT_A8R8G8B8;
    Disp->Src[0].Mode.Rotation = D3DDDI_ROTATION_IDENTITY;
    Disp->Port0.Port0Win = 0;
    Disp->Desk.DeskGeomValid[RKG_DISP_PORT0] = 0;
    if (RkgDispCalcLayerWindow(CursorWin, &Win) != 0u) {
      CtrlOff = Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
      kshim_mmio_poke32(VOP2_REG(CtrlOff), 0u);
    }

    // 1. 口不在出帧：延后绑定，不写硬件
    {
      ULONG Mark = kshim_mmio_trace_count();
      RkgDispCursorPort0BindIfNeeded(Disp);
      KCHECK(Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 0u && ExtWritesSince(Mark) == 0u,
             "late bind deferred while port 0 not scanning: bound %lu writes %lu",
             Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound, ExtWritesSince(Mark));
    }
    // 2. 口恢复出帧：补绑（经 RkgDispCursorLayerBind）
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
    RkgDispCursorPort0BindIfNeeded(Disp);
    KCHECK(Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 1u && Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Failed == 0u &&
           Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Ctrl1Saved == 1u,
           "cursor layer bound on port 0: bound %lu failed %lu ctrl1saved %lu",
           Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound, Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Failed,
           Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Ctrl1Saved);

    // 3. 装形状与位置后刷新窗口：WIN_EN 打开、坐标/尺寸写入、Cursor 状态更新
    Disp->Pointer.CursorSrc[0].ShapeOk = 1u;
    Disp->Pointer.CursorSrc[0].Slot = 1u;
    Disp->Pointer.CursorSrc[0].Width = 32u;
    Disp->Pointer.CursorSrc[0].Height = 32u;
    Disp->Pointer.CursorSrc[0].Format = 2u;
    Disp->Pointer.CursorSrc[0].ReqVisible = 1u;
    Disp->Pointer.CursorSrc[0].ReqX = 100;
    Disp->Pointer.CursorSrc[0].ReqY = 120;
    Disp->Tgt[RKG_DISP_PORT0].Feed = 0;
    RkgDispCursorPortRefresh(Disp, RKG_DISP_PORT0);
    Ok = (Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn == 1u) && (Disp->Pointer.Cursor.Visible == 1u) &&
         (Disp->Pointer.CursorPort[RKG_DISP_PORT0].Slot == 1u);
    KCHECK(Ok && kshim_mmio_peek32(VOP2_REG(CtrlOff)) == 1u,
           "cursor window on: winon %lu slot %lu visible %lu ctrl 0x%08lx", Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn,
           Disp->Pointer.CursorPort[RKG_DISP_PORT0].Slot, Disp->Pointer.Cursor.Visible, kshim_mmio_peek32(VOP2_REG(CtrlOff)));

    // 4. 关窗口（RkgDispCursorPortOff）：WIN_EN 清 0，图层绑定状态不变
    RkgDispCursorPortOff(Disp, RKG_DISP_PORT0, "case");
    KCHECK(Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn == 0u && Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 1u &&
           (kshim_mmio_peek32(VOP2_REG(CtrlOff)) & RKG_DISP_LAYER_WIN_EN) == 0u,
           "port off closes window: winon %lu bound %lu hw ctrl 0x%08lx", Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn,
           Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound, kshim_mmio_peek32(VOP2_REG(CtrlOff)));

    // 5. 解绑（RkgDispCursorLayerUnbind）：Bound/Ctrl1Saved 清 0，窗口记录清空
    RkgDispCursorLayerUnbind(Disp, RKG_DISP_PORT0);
    KCHECK(Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 0u && Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Ctrl1Saved == 0u &&
           Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn == 0u && (kshim_mmio_peek32(VOP2_REG(CtrlOff)) & 1u) == 0u,
           "cursor unbind: bound %lu ctrl1saved %lu winon %lu ctrl 0x%08lx",
           Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound, Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Ctrl1Saved,
           Disp->Pointer.CursorPort[RKG_DISP_PORT0].WinOn, kshim_mmio_peek32(VOP2_REG(CtrlOff)));

    // 6. 直接调用 RkgDispCursorLayerBind 再绑一次并解绑（清零后绑定必成）
    Bound = RkgDispCursorLayerBind(Disp, RKG_DISP_PORT0);
    KCHECK(Bound && Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 1u,
           "explicit node bind: ret %u bound %lu", Bound, Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound);
    RkgDispCursorLayerUnbind(Disp, RKG_DISP_PORT0);
    KCHECK(Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound == 0u, "second unbind: bound %lu",
           Disp->Pointer.CursorLayer[RKG_DISP_PORT0].Bound);
    Disp->Pointer.CursorPa = 0;
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 3. 色彩管理与 CTM（dispout_color.c、dispout_ctm.c） ----------------------------------------------------------------
static VOID TestColor(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-color-portstate-event");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    ULONG Vp0 = RkgDispPortHw[RKG_DISP_PORT0].Vp;
    ULONG Vp1 = RkgDispPortHw[RKG_DISP_PORT1].Vp;
    ULONG DspCtrl0 = VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp0));
    ULONG DspCtrl1 = VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp1));
    ULONG Rc;
    ULONG EvCount0 = Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_STANDBY];
    ULONG Mark;

    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
    Disp->GammaLut = 1;
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0;
    InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
    kshim_mmio_poke32(DspCtrl0, 0u);
    kshim_mmio_poke32(DspCtrl1, 0u);

    // 端口状态迁移：LIVE → STANDBY（DSP_CTRL bit31）→ NO_CLOCK（显示器电源关 / 端口 0 不在出帧）
    KCHECK(RkgDispColorPortState(Disp, RKG_DISP_PORT0) == RKG_DISP_COLOR_PORT_LIVE,
           "port 0 live: state %u", RkgDispColorPortState(Disp, RKG_DISP_PORT0));
    kshim_mmio_poke32(DspCtrl0, RKG_DISP_VOP2_VP_STANDBY);
    KCHECK(RkgDispColorPortState(Disp, RKG_DISP_PORT0) == RKG_DISP_COLOR_PORT_STANDBY,
           "port 0 standby: state %u", RkgDispColorPortState(Disp, RKG_DISP_PORT0));
    kshim_mmio_poke32(DspCtrl0, 0u);
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 1;
    KCHECK(RkgDispColorPortState(Disp, RKG_DISP_PORT0) == RKG_DISP_COLOR_PORT_NO_CLOCK,
           "port 0 power off: state %u", RkgDispColorPortState(Disp, RKG_DISP_PORT0));
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 1);
    KCHECK(RkgDispColorPortState(Disp, RKG_DISP_PORT0) == RKG_DISP_COLOR_PORT_NO_CLOCK,
           "port 0 vp standby state: state %u", RkgDispColorPortState(Disp, RKG_DISP_PORT0));
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
    kshim_mmio_poke32(DspCtrl1, RKG_DISP_VOP2_VP_STANDBY);
    KCHECK(RkgDispColorPortState(Disp, RKG_DISP_PORT1) == RKG_DISP_COLOR_PORT_STANDBY,
           "port 1 standby: state %u", RkgDispColorPortState(Disp, RKG_DISP_PORT1));
    kshim_mmio_poke32(DspCtrl1, 0u);

    // 装表：有限范围（Q = 1、VIC 16）触发恒等表压缩与 RkgDispColorInstall
    Disp->Color.GammaPortOn[RKG_DISP_PORT0] = 0;
    Disp->Color.GammaPortLast[RKG_DISP_PORT0] = RKG_DISP_GAMMA_OFF_OK;
    Disp->Color.GammaPortCount[RKG_DISP_PORT0] = 0;
    Disp->Color.GammaCurValid[RKG_DISP_PORT0] = 0;
    Disp->InfoFrame.QuantCompress[RKG_DISP_PORT0] = 0;
    Disp->Color.GammaUser[RKG_DISP_PORT0] = 0;
    Rc = RkgDispColorRange(Disp, RKG_DISP_PORT0, RKG_DISP_AVI_RANGE_LIMITED, 16u);
    KCHECK(Rc == RKG_DISP_GAMMA_OK && Disp->Color.GammaPortOn[RKG_DISP_PORT0] == 1u &&
           Disp->Color.GammaPortCount[RKG_DISP_PORT0] == 1u && Disp->Color.GammaPortLast[RKG_DISP_PORT0] == RKG_DISP_GAMMA_OK &&
           Disp->Color.GammaCurValid[RKG_DISP_PORT0] == 1u && Disp->InfoFrame.QuantCompress[RKG_DISP_PORT0] == 1u &&
           Disp->InfoFrame.QuantRangeCount[RKG_DISP_PORT0] == 1u &&
           (kshim_mmio_peek32(DspCtrl0) & RKG_DISP_VOP2_VP_DSP_LUT_EN) != 0u,
           "range install: rc %lu on %lu count %lu last %lu curvalid %lu compress %lu dsp_ctrl 0x%08lx", Rc,
           Disp->Color.GammaPortOn[RKG_DISP_PORT0], Disp->Color.GammaPortCount[RKG_DISP_PORT0],
           Disp->Color.GammaPortLast[RKG_DISP_PORT0], Disp->Color.GammaCurValid[RKG_DISP_PORT0],
           Disp->InfoFrame.QuantCompress[RKG_DISP_PORT0], kshim_mmio_peek32(DspCtrl0));
    KCHECK(Disp->Color.GammaPortFirstRead[RKG_DISP_PORT0] == 1u,
           "gamma LUT first read sampled: %lu", Disp->Color.GammaPortFirstRead[RKG_DISP_PORT0]);

    // 小事件：STOP 关表（On = 1 → ACT_OFF），bit28 清 0，结果码 OFF_OK
    Rc = RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_STOP, RKG_DISP_PORT0);
    KCHECK(Rc == RKG_DISP_GAMMA_OFF_OK && Disp->Color.GammaPortOn[RKG_DISP_PORT0] == 0u &&
           Disp->Color.GammaPortLast[RKG_DISP_PORT0] == RKG_DISP_GAMMA_OFF_OK &&
           Disp->Color.GammaPortPending[RKG_DISP_PORT0] == 0u &&
           (kshim_mmio_peek32(DspCtrl0) & RKG_DISP_VOP2_VP_DSP_LUT_EN) == 0u &&
           Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_STOP] == 1u,
           "stop event turns table off: rc %lu on %lu last %lu pending %lu dsp_ctrl 0x%08lx count %lu", Rc,
           Disp->Color.GammaPortOn[RKG_DISP_PORT0], Disp->Color.GammaPortLast[RKG_DISP_PORT0],
           Disp->Color.GammaPortPending[RKG_DISP_PORT0], kshim_mmio_peek32(DspCtrl0),
           Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_STOP]);

    // 同一事件再来一次：ALREADY_OFF 原因计数递增，寄存器不动
    {
      ULONG Mark2 = kshim_mmio_trace_count();
      ULONG Before = Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_ALREADY_OFF];

      Rc = RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_STOP, RKG_DISP_PORT0);
      KCHECK(Rc == RKG_DISP_GAMMA_OK &&
             Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_ALREADY_OFF] == Before + 1u &&
             ExtWritesSince(Mark2) == 0u,
             "second stop event: rc %lu already_off %lu -> %lu writes %lu", Rc, Before,
             Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_ALREADY_OFF], ExtWritesSince(Mark2));
    }

    // 延后：口不在出帧（NO_CLOCK）且要装表 → 只记请求不写寄存器
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 1;
    Disp->Color.GammaPortOn[RKG_DISP_PORT0] = 1;
    Disp->Color.GammaCurValid[RKG_DISP_PORT0] = 1;
    Disp->Color.GammaPortPending[RKG_DISP_PORT0] = 0;
    Mark = kshim_mmio_trace_count();
    Rc = RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT0);
    KCHECK(Rc == RKG_DISP_GAMMA_OK && Disp->Color.GammaPortPending[RKG_DISP_PORT0] == 1u &&
           Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_STANDBY] == EvCount0 + 1u &&
           ExtWritesSince(Mark) == 0u,
           "deferred event: rc %lu pending %lu standby count %lu -> %lu writes %lu", Rc,
           Disp->Color.GammaPortPending[RKG_DISP_PORT0], EvCount0,
           Disp->Color.GammaEventCount[RKG_DISP_PORT0][RKG_DISP_GAMMA_WHY_STANDBY], ExtWritesSince(Mark));
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;

    // 换模式成功事件 POST：再次按下发点走（这里有缓存表，会装表/关表）
    Rc = RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_MODESET_OK, RKG_DISP_PORT0);
    KCHECK(Rc == RKG_DISP_GAMMA_OK || Rc == RKG_DISP_GAMMA_OFF_OK,
           "modeset ok event with port live: rc %lu last %lu", Rc, Disp->Color.GammaPortLast[RKG_DISP_PORT0]);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

static ULONG g_CtmBuf[32768];

static VOID TestCtm(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-ctm-available-install-disable");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    PRKG_DISP_CTM_PORT P0 = &Disp->Color.Ctm.Port[RKG_DISP_PORT0];
    RKG_DISP_CTM_Q16 M;
    ULONG Vp0 = RkgDispPortHw[RKG_DISP_PORT0].Vp;
    ULONG CtrlOff = RKG_DISP_VOP2_VP_BASE(Vp0) + RKG_DISP_CTM_3D_LUT_CTRL_OFF;
    ULONG MstOff = RKG_DISP_VOP2_VP_BASE(Vp0) + RKG_DISP_CTM_3D_LUT_MST_OFF;
    ULONG Rc;
    BOOLEAN CtmWritten = FALSE;

    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp0)), 0u);
    RtlZeroMemory(g_CtmBuf, sizeof(g_CtmBuf));
    Disp->Color.Ctm.Enable = 1u;
    RtlZeroMemory(P0, sizeof(*P0));
    P0->Va = g_CtmBuf;
    P0->Pa = 0x12340000ull;
    P0->Iova = 0;
    P0->Grid = RkgDispCtmGrid(RKG_DISP_PORT0);
    P0->Words = RkgDispCtmWords(P0->Grid);
    P0->Size = P0->Words * sizeof(ULONG);
    P0->Allocated = 1u;
    P0->Available = 1u;
    P0->LastResult = RKG_DISP_CTM_OFF_OK;
    kshim_mmio_poke32(VOP2_REG(CtrlOff), 0u);
    kshim_mmio_poke32(VOP2_REG(MstOff), 0u);

    // 可用状态：开关 + 该口 Available
    KCHECK(RkgDispCtmAvailable(Disp, RKG_DISP_PORT0) == 1u && RkgDispCtmAvailable(Disp, RKG_DISP_PORT1) == 0u &&
           RkgDispCtmAvailable(NULL, RKG_DISP_PORT0) == 0u && RkgDispCtmAvailable(Disp, 2u) == 0u,
           "available: p0 %u p1 %u null %u out-of-range %u", RkgDispCtmAvailable(Disp, RKG_DISP_PORT0),
           RkgDispCtmAvailable(Disp, RKG_DISP_PORT1), RkgDispCtmAvailable(NULL, RKG_DISP_PORT0),
           RkgDispCtmAvailable(Disp, 2u));
    Disp->Color.Ctm.Enable = 0u;
    KCHECK(RkgDispCtmAvailable(Disp, RKG_DISP_PORT0) == 0u, "available off when ColorTransform 0: %u",
           RkgDispCtmAvailable(Disp, RKG_DISP_PORT0));
    Disp->Color.Ctm.Enable = 1u;

    // 装矩阵：写缓冲、MST、DSP_CTRL（bit0 开、bit2 清）、LUT DMA 控制
    RtlZeroMemory(&M, sizeof(M));
    M.Matrix[0][0] = 32768;
    M.Matrix[1][1] = 49152;
    M.Matrix[2][2] = 65536;
    M.Matrix[0][3] = 1000;
    M.Matrix[1][3] = -1000;
    M.Matrix[2][3] = 500;
    M.Scalar = 65536;
    Rc = RkgDispCtmInstall(Disp, RKG_DISP_PORT0, &M, 0u);
    for (ULONG i = 0; i < P0->Words; i++) {
      if (g_CtmBuf[i] != 0u) {
        CtmWritten = TRUE;
        break;
      }
    }
    KCHECK(Rc == RKG_DISP_CTM_OK && P0->On == 1u && P0->Valid == 1u && P0->Pending == 0u &&
           P0->LastResult == RKG_DISP_CTM_OK && P0->InstallCount == 1u &&
           (kshim_mmio_peek32(VOP2_REG(CtrlOff)) & (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) ==
               RKG_DISP_CTM_3D_LUT_EN &&
           kshim_mmio_peek32(VOP2_REG(MstOff)) == 0x12340000u &&
           (kshim_mmio_peek32(VOP2_REG(0x024u)) & 0xF1u) == 0xC1u && CtmWritten,
           "ctm install: rc %lu on %lu valid %lu last %lu count %lu ctrl 0x%08lx mst 0x%08lx axi 0x%08lx",
           Rc, P0->On, P0->Valid, P0->LastResult, P0->InstallCount, kshim_mmio_peek32(VOP2_REG(CtrlOff)),
           kshim_mmio_peek32(VOP2_REG(MstOff)), kshim_mmio_peek32(VOP2_REG(0x024u)));

    // 同一内容再装：只计数，不写寄存器
    {
      ULONG Mark = kshim_mmio_trace_count();

      Rc = RkgDispCtmInstall(Disp, RKG_DISP_PORT0, &M, 0u);
      KCHECK(Rc == RKG_DISP_CTM_SAME && P0->SameCount == 1u && P0->LastResult == RKG_DISP_CTM_SAME &&
             P0->InstallCount == 1u && ExtWritesSince(Mark) == 0u,
             "same matrix: rc %lu same %lu last %lu installs %lu writes %lu", Rc, P0->SameCount, P0->LastResult,
             P0->InstallCount, ExtWritesSince(Mark));
    }

    // 事件重装（Force = 1）：内容相同也再写一遍，ReinstallCount 增 1，记录码回到 OK
    Rc = RkgDispCtmReinstall(Disp, RKG_DISP_PORT0);
    KCHECK(Rc == RKG_DISP_CTM_OK && P0->ReinstallCount == 1u && P0->LastResult == RKG_DISP_CTM_OK,
           "reinstall: rc %lu reinstall %lu last %lu", Rc, P0->ReinstallCount, P0->LastResult);

    // 关表：清两位使能并读回，结果码 OFF_OK
    Rc = RkgDispCtmDisable(Disp, RKG_DISP_PORT0);
    KCHECK(Rc == RKG_DISP_CTM_OFF_OK && P0->On == 0u && P0->LastResult == RKG_DISP_CTM_OFF_OK &&
           (kshim_mmio_peek32(VOP2_REG(CtrlOff)) & (RKG_DISP_CTM_3D_LUT_EN | RKG_DISP_CTM_3D_LUT_UPDATE_EN)) == 0u,
           "ctm disable: rc %lu on %lu last %lu ctrl 0x%08lx", Rc, P0->On, P0->LastResult,
           kshim_mmio_peek32(VOP2_REG(CtrlOff)));

    // 待机口的装表请求只缓存：返回 STANDBY，Pending 置 1，不写寄存器
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp0)), RKG_DISP_VOP2_VP_STANDBY);
    P0->Pending = 0u;
    {
      ULONG Mark = kshim_mmio_trace_count();
      Rc = RkgDispCtmInstall(Disp, RKG_DISP_PORT0, &M, 0u);
      KCHECK(Rc == RKG_DISP_CTM_STANDBY && P0->Pending == 1u && P0->StoreCount == 1u &&
             P0->LastResult == RKG_DISP_CTM_STANDBY && ExtWritesSince(Mark) == 0u,
             "ctm standby store: rc %lu pending %lu stores %lu last %lu writes %lu", Rc, P0->Pending,
             P0->StoreCount, P0->LastResult, ExtWritesSince(Mark));
    }
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp0)), 0u);

    // 清理：测试自备的静态缓冲不交给 CtmDestroy 释放
    P0->Va = NULL;
    P0->Allocated = 0u;
    P0->Available = 0u;
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 4. 可变刷新率（dispout_vrr.c） -------------------------------------------------------------------------------------
static VOID TestVrr(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-vrr-note-stale-exit");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DISP_EDID_MODE Mode;

    // 过期位：置 1 并清掉"帧开始待写值"
    Disp->Vrr[0].Mode = RKG_VRR_MODE_VARIABLE;
    Disp->Vrr[0].Stale = 0u;
    Disp->Vrr[0].FsWrite = 1234u;
    Disp->Vrr[0].FsWriteValid = 1u;
    RkgDispVrrStale(Disp, 0u);
    KCHECK(Disp->Vrr[0].Stale == 1u && Disp->Vrr[0].FsWriteValid == 0u && Disp->Vrr[0].FsWrite == 0u,
           "vrr stale: stale %lu fswrite %lu valid %lu", Disp->Vrr[0].Stale, Disp->Vrr[0].FsWrite,
           Disp->Vrr[0].FsWriteValid);
    RkgDispVrrStale(Disp, 9u);                     // 越界目标：安全空操作

    // NoteAppliedTarget：第一个口固件时序（PhyTouched 0、Timing.Valid 1）→ 记名义时序并清过期位
    Disp->Port0.Port0PhyTouched = 0u;
    Disp->Port0.Port0AppliedValid = 0u;
    Disp->Post.Timing.Valid = 1u;
    Disp->Post.Timing.HTotalHsEnd = (2200u << 16) | 32u;
    Disp->Post.Timing.VTotalVsEnd = (1125u << 16) | 5u;
    Disp->Post.Timing.VactStEnd = (41u << 16) | 1080u;
    Disp->Port0.Port0SnapClockKhz = 148500u;
    Disp->Tgt[0].VrrCapsValid = 1u;
    Disp->Tgt[0].VrrCaps.Capable = 1u;
    Disp->Tgt[0].VrrCaps.MinMilliHz = 48000u;
    Disp->Tgt[0].VrrCaps.MaxMilliHz = 144000u;
    Disp->Vrr[0].Stale = 1u;
    RkgDispVrrNoteAppliedTarget(Disp, 0u);
    KCHECK(Disp->Vrr[0].Stale == 0u && Disp->Vrr[0].Mode == RKG_VRR_MODE_NOMINAL && Disp->Vrr[0].Vnom == 1125u &&
           Disp->Vrr[0].PclkKhz == 148500u && Disp->Vrr[0].Htotal == 2200u && Disp->Vrr[0].VtotalMax > 1125u &&
           Disp->Vrr[0].VsEnd == 5u && Disp->Vrr[0].VactSt == 41u && Disp->Vrr[0].VactEnd == 1080u &&
           Disp->Vrr[0].CurVtotal == 1125u && Disp->Vrr[0].TimingSeen == 1u,
           "vrr note applied firmware timing: stale %lu mode %lu vnom %lu max %lu pclk %lu htotal %lu vsend %lu "
           "vact %lu-%lu", Disp->Vrr[0].Stale, Disp->Vrr[0].Mode, Disp->Vrr[0].Vnom, Disp->Vrr[0].VtotalMax,
           Disp->Vrr[0].PclkKhz, Disp->Vrr[0].Htotal, Disp->Vrr[0].VsEnd, Disp->Vrr[0].VactSt, Disp->Vrr[0].VactEnd);

    // 未点亮的第二口：没有生效模式 → 保持/置过期位，并记录 WarnSeen bit1
    Disp->Port1.Port1AppliedValid = 0u;
    Disp->Vrr[1].Stale = 0u;
    RkgDispVrrNoteAppliedTarget(Disp, 1u);
    KCHECK(Disp->Vrr[1].Stale == 1u && (Disp->Vrr[1].WarnSeen & 2u) != 0u,
           "vrr note port1 no applied mode: stale %lu warnseen 0x%lx", Disp->Vrr[1].Stale, Disp->Vrr[1].WarnSeen);

    // 目标 1 按生效模式记名义时序
    RtlZeroMemory(&Mode, sizeof(Mode));
    Mode.ClockKhz = 148500u;
    Mode.HDisplay = 1920u;
    Mode.HSyncStart = 2008u;
    Mode.HSyncEnd = 2052u;
    Mode.HTotal = 2200u;
    Mode.VDisplay = 1080u;
    Mode.VSyncStart = 1084u;
    Mode.VSyncEnd = 1089u;
    Mode.VTotal = 1125u;
    Mode.HSyncPositive = 1u;
    Mode.VSyncPositive = 1u;
    Disp->Port1.Port1Applied = Mode;
    Disp->Port1.Port1AppliedValid = 1u;
    Disp->Tgt[1].VrrCapsValid = 1u;
    Disp->Tgt[1].VrrCaps.Capable = 1u;
    Disp->Tgt[1].VrrCaps.MinMilliHz = 48000u;
    Disp->Tgt[1].VrrCaps.MaxMilliHz = 144000u;
    Disp->Vrr[1].Stale = 1u;
    RkgDispVrrNoteAppliedTarget(Disp, 1u);
    KCHECK(Disp->Vrr[1].Stale == 0u && Disp->Vrr[1].Vnom == 1125u && Disp->Vrr[1].PclkKhz == 148500u &&
           Disp->Vrr[1].Htotal == 2200u && Disp->Vrr[1].VtotalMax >= 1125u,
           "vrr note port1 applied mode: stale %lu vnom %lu max %lu pclk %lu htotal %lu", Disp->Vrr[1].Stale,
           Disp->Vrr[1].Vnom, Disp->Vrr[1].VtotalMax, Disp->Vrr[1].PclkKhz, Disp->Vrr[1].Htotal);

    // 目标 2（DP）按 DpApplied 记名义时序
    Disp->DpTgt.DpApplied = Mode;
    Disp->DpTgt.DpAppliedValid = TRUE;
    Disp->Tgt[2].VrrCapsValid = 1u;
    Disp->Tgt[2].VrrCaps.Capable = 1u;
    Disp->Tgt[2].VrrCaps.MinMilliHz = 48000u;
    Disp->Tgt[2].VrrCaps.MaxMilliHz = 144000u;
    Disp->Vrr[2].Stale = 1u;
    RkgDispVrrNoteAppliedTarget(Disp, 2u);
    KCHECK(Disp->Vrr[2].Stale == 0u && Disp->Vrr[2].Vnom == 1125u && Disp->Vrr[2].PclkKhz == 148500u &&
           Disp->Vrr[2].Htotal == 2200u,
           "vrr note dp target: stale %lu vnom %lu pclk %lu htotal %lu", Disp->Vrr[2].Stale, Disp->Vrr[2].Vnom,
           Disp->Vrr[2].PclkKhz, Disp->Vrr[2].Htotal);

    // 退出路径：可变 → 名义，置过期位，记下帧开始写回名义总行数，CurVtotal 未知
    Disp->Vrr[0].Mode = RKG_VRR_MODE_VARIABLE;
    Disp->Vrr[0].Stale = 0u;
    Disp->Vrr[0].FsWrite = 0u;
    Disp->Vrr[0].FsWriteValid = 0u;
    Disp->Vrr[0].CurVtotal = 1406u;
    RkgDispVrrExit(Disp, 0u);
    KCHECK(Disp->Vrr[0].Mode == RKG_VRR_MODE_NOMINAL && Disp->Vrr[0].Stale == 1u &&
           Disp->Vrr[0].FsWrite == 1125u && Disp->Vrr[0].FsWriteValid == 1u && Disp->Vrr[0].CurVtotal == 0u,
           "vrr exit: mode %lu stale %lu fswrite %lu valid %lu curvtotal %lu", Disp->Vrr[0].Mode,
           Disp->Vrr[0].Stale, Disp->Vrr[0].FsWrite, Disp->Vrr[0].FsWriteValid, Disp->Vrr[0].CurVtotal);

    // 坏时序（Pclk = 0）：保持/置过期位并写下一次原因位
    Disp->Vrr[1].Stale = 0u;
    Disp->Vrr[1].WarnSeen = 0u;
    RkgDispVrrNoteTiming(Disp, 1u, 0u, 2200u, 1125u, 5u, 41u, 1080u);
    KCHECK(Disp->Vrr[1].Stale == 1u && (Disp->Vrr[1].WarnSeen & 1u) != 0u,
           "vrr bad timing stays stale: stale %lu warnseen 0x%lx", Disp->Vrr[1].Stale, Disp->Vrr[1].WarnSeen);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 5. DP 输出、AUX 与 HPD（dispout_dp.c、dispout_hpd.c） ---------------------------------------------------------------
static VOID TestDp(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-dp-power-output-dpcd");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DP *Dp = &Disp->DpTgt.Dp;
    NTSTATUS St;
    UCHAR Buf[24];
    ULONG Wr;

    DpAuxReset();
    kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + 0x0290u, 0x00020000u);    // PD_VO0 on
    kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + 0x0150u, 0x00000004u);
    St = RkgDpPowerOn(Dp);
    KCHECK(NT_SUCCESS(St) && Dp->Powered == TRUE && Dp->StreamOn == FALSE && Dp->Trained == FALSE &&
           (kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_CCTL) & RKG_DP_CCTL_FORCE_HPD) != 0u &&
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_GENERAL_INTERRUPT_EN) == 0u &&
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_HPD_INTERRUPT_EN) == 0u &&
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_GENERAL_INTERRUPT) == 0u,
           "dp power on: status 0x%08lx powered %u cctl 0x%08lx inten 0x%08lx",
           (ULONG)St, Dp->Powered, kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_CCTL),
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_GENERAL_INTERRUPT_EN));
    Wr = 0;
    KCHECK(ExtLastWrite(RKG_DISP_CRU_PHYS + 0x08DCu, 0u, &Wr) && Wr == 0x040B0000u &&
           ExtLastWrite(RKG_DISP_CRU_PHYS + 0x08E0u, 0u, &Wr) && Wr == 0x00140000u &&
           ExtLastWrite(RKG_DISP_CRU_PHYS + 0x04D4u, 0u, &Wr) && Wr == 0x00FF004Au &&
           ExtLastWrite(RKG_DISP_CRU_PHYS + 0x0AE0u, 0u, &Wr) && Wr == 0x01000000u,
           "dp power on cru writes: gate55 0x%08lx gate56 0x%08lx clksel 0x%08lx softrst 0x%08lx", Wr,
           kshim_mmio_peek32(RKG_DISP_CRU_PHYS + 0x08E0u), kshim_mmio_peek32(RKG_DISP_CRU_PHYS + 0x04D4u),
           kshim_mmio_peek32(RKG_DISP_CRU_PHYS + 0x0AE0u));

    // RkgDpPowerOff：控制器复位、DP0 时钟门控、状态字段清回初值
    Dp->CapsValid = TRUE;
    Dp->StreamOn = TRUE;
    Dp->AudioOn = TRUE;
    Dp->HdrSdpOn = TRUE;
    RkgDpPowerOff(Dp);
    KCHECK(Dp->Powered == FALSE && Dp->Trained == FALSE && Dp->StreamOn == FALSE && Dp->AudioOn == FALSE &&
           Dp->HdrSdpOn == FALSE && Dp->CapsValid == FALSE &&
           ExtLastWrite(RKG_DISP_CRU_PHYS + 0x08E0u, 0u, &Wr) && Wr == 0x00140014u &&
           ExtLastWrite(RKG_DISP_CRU_PHYS + 0x0AE0u, 0u, &Wr) && Wr == 0x01000100u,
           "dp power off: powered %u stream %u audio %u hdr %u caps %u gate56 0x%08lx softrst 0x%08lx",
           Dp->Powered, Dp->StreamOn, Dp->AudioOn, Dp->HdrSdpOn, Dp->CapsValid,
           kshim_mmio_peek32(RKG_DISP_CRU_PHYS + 0x08E0u), kshim_mmio_peek32(RKG_DISP_CRU_PHYS + 0x0AE0u));

    // 重新上电后测 RkgDpOutputOff：先走不提示显示器在（SinkPresent = FALSE）的路径
    kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + 0x0290u, 0x00020000u);
    St = RkgDpPowerOn(Dp);
    KCHECK(NT_SUCCESS(St) && Dp->Powered, "dp repower: status 0x%08lx powered %u", (ULONG)St, Dp->Powered);
    kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_VSAMPLE_CTRL, RKG_DP_VSAMPLE_STREAM_ENABLE | 1u);
    kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_XMIT_MASK | 1u);
    kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_SOFT_RESET_CTRL, RKG_DP_SOFT_RESET_CONTROLLER);
    Dp->StreamOn = TRUE;
    Dp->AudioOn = TRUE;
    Dp->HdrSdpOn = TRUE;
    Dp->PhyOn = TRUE;
    g_DpAuxCmdCount = 0u;
    RkgDpOutputOff(Dp, FALSE);
    KCHECK((kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_VSAMPLE_CTRL) & RKG_DP_VSAMPLE_STREAM_ENABLE) == 0u &&
           (kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_PHYIF_CTRL) & RKG_DP_PHYIF_XMIT_MASK) == 0u &&
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_SOFT_RESET_CTRL) == 0u &&
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_GENERAL_INTERRUPT_EN) == 0u &&
           (kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_CCTL) & RKG_DP_CCTL_FORCE_HPD) != 0u &&
           Dp->StreamOn == FALSE && Dp->AudioOn == FALSE && Dp->HdrSdpOn == FALSE && Dp->PhyOn == FALSE &&
           g_DpAuxCmdCount == 0u,
           "dp output off without sink: vsample 0x%08lx phyif 0x%08lx softreset 0x%08lx cctl 0x%08lx stream %u "
           "phy %u auxcmds %lu",
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_VSAMPLE_CTRL),
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_PHYIF_CTRL),
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_SOFT_RESET_CTRL),
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_CCTL), Dp->StreamOn, Dp->PhyOn, g_DpAuxCmdCount);

    // 显示器在时：写 DPCD SET_POWER = D3；AUX 模型记下请求类型、地址与数据
    kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + 0x0290u, 0x00020000u);
    St = RkgDpPowerOn(Dp);
    Dp->PhyOn = TRUE;
    DpAuxReset();
    g_DpAuxMode = DP_AUX_MODE_OK;
    RkgDpOutputOff(Dp, TRUE);
    KCHECK(NT_SUCCESS(St) && g_DpAuxCmdCount == 1u && g_DpAuxReq == RKG_DP_AUX_NATIVE_WRITE &&
           g_DpAuxAddr == RKG_DP_DPCD_SET_POWER && g_DpAuxWriteLen == 1u && g_DpAuxWrite[0] == RKG_DP_DPCD_POWER_D3 &&
           Dp->StreamOn == FALSE && Dp->PhyOn == FALSE,
           "dp output off with sink: status 0x%08lx cmds %lu req 0x%lx addr 0x%lx len %lu data 0x%02x stream %u phy %u",
           (ULONG)St, g_DpAuxCmdCount, g_DpAuxReq, g_DpAuxAddr, g_DpAuxWriteLen, (ULONG)g_DpAuxWrite[0],
           Dp->StreamOn, Dp->PhyOn);

    // DPCD 读：正常（含跨 16 字节拆分）
    kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + 0x0290u, 0x00020000u);
    St = RkgDpPowerOn(Dp);
    Dp->PhyOn = TRUE;
    DpAuxReset();
    g_DpAuxMode = DP_AUX_MODE_OK;
    g_DpAuxBase = 0x100u;
    for (ULONG i = 0; i < 24u; i++) {
      g_DpAuxMem[i] = (UCHAR)(0x30u + i);
    }
    {
      ULONG TransfersBefore = Dp->AuxTransfers;
      ULONG FailuresBefore = Dp->AuxFailures;

      memset(Buf, 0xEE, sizeof(Buf));
      St = RkgDpDpcdRead(Dp, 0x100u, Buf, 16u);
      KCHECK(NT_SUCCESS(St) && Buf[0] == 0x30u && Buf[15] == 0x3Fu && g_DpAuxCmdCount == 1u &&
             Dp->AuxTransfers == TransfersBefore + 1u && Dp->AuxFailures == FailuresBefore,
             "dpcd read 16: status 0x%08lx buf[0] 0x%02x buf[15] 0x%02x cmds %lu transfers %lu -> %lu failures %lu",
             (ULONG)St, Buf[0], Buf[15], g_DpAuxCmdCount, TransfersBefore, Dp->AuxTransfers, Dp->AuxFailures);
      memset(Buf, 0xEE, sizeof(Buf));
      St = RkgDpDpcdRead(Dp, 0x100u, Buf, 20u);
      KCHECK(NT_SUCCESS(St) && Buf[0] == 0x30u && Buf[15] == 0x3Fu && Buf[16] == 0x40u && Buf[19] == 0x43u &&
             g_DpAuxCmdCount == 3u && Dp->AuxTransfers == TransfersBefore + 3u,
             "dpcd read 20 split 16+4: status 0x%08lx buf[16] 0x%02x buf[19] 0x%02x cmds %lu transfers %lu -> %lu",
             (ULONG)St, Buf[16], Buf[19], g_DpAuxCmdCount, TransfersBefore, Dp->AuxTransfers);
    }

    // NACK：失败并记一次失败计数与结果码
    {
      ULONG FailBefore = Dp->AuxFailures;

      memset(Buf, 0xEE, sizeof(Buf));
      g_DpAuxMode = DP_AUX_MODE_NACK;
      St = RkgDpDpcdRead(Dp, 0x100u, Buf, 4u);
      KCHECK(St == STATUS_IO_DEVICE_ERROR && Buf[0] == 0xEE && Dp->AuxFailures == FailBefore + 1u &&
             Dp->AuxLastResult == RKG_DP_AUX_NACK && Dp->AuxLastAddress == 0x100u,
             "dpcd read nack: status 0x%08lx buf[0] 0x%02x failures %lu lastresult %lu lastaddr 0x%lx", (ULONG)St,
             Buf[0], Dp->AuxFailures, Dp->AuxLastResult, Dp->AuxLastAddress);
    }

    // 超时：AUX_STATUS 写超时位，返 STATUS_IO_TIMEOUT
    {
      ULONG FailBefore = Dp->AuxFailures;

      memset(Buf, 0xEE, sizeof(Buf));
      g_DpAuxMode = DP_AUX_MODE_TIMEOUT;
      St = RkgDpDpcdRead(Dp, 0x110u, Buf, 4u);
      KCHECK(St == STATUS_IO_TIMEOUT && Buf[0] == 0xEE && Dp->AuxFailures == FailBefore + 1u &&
             Dp->AuxLastResult == RKG_DP_AUX_TIMEOUT && Dp->AuxLastAddress == 0x110u,
             "dpcd read timeout status bit: status 0x%08lx failures %lu lastresult %lu", (ULONG)St,
             Dp->AuxFailures, Dp->AuxLastResult);
    }

    // 完全不应答：轮询到超时
    {
      ULONG FailBefore = Dp->AuxFailures;

      g_DpAuxMode = DP_AUX_MODE_NONE;
      St = RkgDpDpcdRead(Dp, 0x120u, Buf, 4u);
      KCHECK(St == STATUS_IO_TIMEOUT && Dp->AuxFailures == FailBefore + 1u &&
             Dp->AuxLastResult == RKG_DP_AUX_TIMEOUT,
             "dpcd read no reply: status 0x%08lx failures %lu lastresult %lu", (ULONG)St, Dp->AuxFailures,
             Dp->AuxLastResult);
    }

    // 未上电：直接拒绝
    Dp->Powered = FALSE;
    {
      ULONG TransfersBefore = Dp->AuxTransfers;

      St = RkgDpDpcdRead(Dp, 0x100u, Buf, 4u);
      KCHECK(St == STATUS_DEVICE_NOT_READY && Dp->AuxTransfers == TransfersBefore,
             "dpcd read not powered: status 0x%08lx transfers %lu", (ULONG)St, Dp->AuxTransfers);
    }
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// A15.2：DP 音频开 SPDIF 输入时的 CRU 音频接口切换门控与采样器复位。写 AUD_CONFIG1（Spdif=1，2ch/16bit）
// 之前先开 spdif_clk 与 i2s_clk 的门控（GATE_CON57 bit3..5、GATE_CON56 bit11..13），写完等切换落定后只重新关闭
// i2s_clk，spdif_clk 保持打开；随后脉冲一次 SOFT_RESET_CTRL bit3（AUDIO_SAMPLER_RESET）清空音频 FIFO。
static VOID TestDpAudioEnable(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-dp-audio-enable-cru-gates");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DP *Dp = &Disp->DpTgt.Dp;
    const ULONG64 DpAudPa = RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_AUD_CONFIG1;
    const ULONG64 DpRstPa = RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_SOFT_RESET_CTRL;
    const ULONG64 Cru56Pa = RKG_DISP_CRU_PHYS + 0x08E0u;
    const ULONG64 Cru57Pa = RKG_DISP_CRU_PHYS + 0x08E4u;
    const ULONG I2sMask = 0x00003800u;
    const ULONG SpdifMask = 0x00000038u;
    const ULONG AudPreset = 0x12001202u;            // AUD_CONFIG1 复位值
    uint32_t AudValue = 0;
    uint32_t AudMask = 0;
    ULONG AudCfg = 0;
    ULONG Mark;
    NTSTATUS St;
    ULONG N;
    LONG AudIdx = -1;
    LONG SpdifOpen = -1;
    LONG I2sOpen = -1;
    LONG I2sClose = -1;
    LONG SpdifRegate = -1;
    LONG RstSet = -1;
    LONG RstClr = -1;

    KCHECK(RkgDpCalcAudConfig1(2u, 16u, 1u, &AudValue, &AudMask) != 0, "fixed 2ch/16bit spdif aud_config1 is valid");
    Dp->Powered = TRUE;
    Dp->AudioOn = FALSE;
    kshim_mmio_poke32(DpAudPa, AudPreset);
    kshim_mmio_poke32(DpRstPa, 0u);
    kshim_mmio_poke32(Cru56Pa, I2sMask);            // 门关：bit11..13 = 1
    kshim_mmio_poke32(Cru57Pa, SpdifMask);          // 门关：bit3..5 = 1
    kshim_mmio_trace_clear();
    Mark = KmdLogMark();
    St = RkgDpAudioEnable(Dp, &AudCfg);
    N = kshim_mmio_trace_count();

    for (ULONG i = 0; i < N; i++) {
      const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);

      if (e != NULL && e->Write && e->Pa == DpAudPa && AudIdx < 0) {
        AudIdx = (LONG)i;
      }
    }
    for (ULONG i = 0; i < N; i++) {
      const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
      ULONG Val;

      if (e == NULL || !e->Write || AudIdx < 0) {
        continue;
      }
      Val = (ULONG)e->Value;
      if (e->Pa == Cru57Pa && (Val >> 16) == SpdifMask) {
        if ((LONG)i < AudIdx && (Val & SpdifMask) == 0u) {
          SpdifOpen = (LONG)i;
        } else if ((LONG)i > AudIdx && (Val & SpdifMask) != 0u) {
          SpdifRegate = (LONG)i;
        }
      }
      if (e->Pa == Cru56Pa && (Val >> 16) == I2sMask) {
        if ((LONG)i < AudIdx && (Val & I2sMask) == 0u) {
          I2sOpen = (LONG)i;
        } else if ((LONG)i > AudIdx && (Val & I2sMask) == I2sMask) {
          I2sClose = (LONG)i;
        }
      }
      if (e->Pa == DpRstPa && (LONG)i > AudIdx) {
        if ((Val & RKG_DP_SOFT_RESET_AUDIO_SAMPLER) != 0u && RstSet < 0) {
          RstSet = (LONG)i;
        } else if ((Val & RKG_DP_SOFT_RESET_AUDIO_SAMPLER) == 0u && RstSet >= 0 && RstClr < 0) {
          RstClr = (LONG)i;
        }
      }
    }
    KCHECK(NT_SUCCESS(St) && Dp->AudioOn == TRUE &&
           AudCfg == ((AudPreset & ~AudMask) | (AudValue & AudMask)) && (AudCfg & 1u) == 1u,
           "audio enable: status 0x%08lx AudioOn %u AudConfig1 0x%08lx want 0x%08lx log %s", (ULONG)St,
           Dp->AudioOn, AudCfg, (AudPreset & ~AudMask) | (AudValue & AudMask),
           (KmdLogFind(Mark, "] E ") != NULL) ? KmdLogFind(Mark, "] E ") : "(no E log)");
    KCHECK(AudIdx >= 0 && SpdifOpen >= 0 && I2sOpen >= 0 && SpdifOpen < AudIdx && I2sOpen < AudIdx,
           "both audio gates opened before AUD_CONFIG1 write: aud #%ld spdif #%ld i2s #%ld", AudIdx, SpdifOpen,
           I2sOpen);
    KCHECK(I2sClose > AudIdx && SpdifRegate < 0 &&
           (kshim_mmio_peek32(Cru56Pa) & I2sMask) == I2sMask &&
           (kshim_mmio_peek32(Cru57Pa) & SpdifMask) == 0u,
           "i2s re-gated after AUD_CONFIG1 and spdif kept open: aud #%ld i2s close #%ld spdif regate #%ld "
           "cru56 0x%08lx cru57 0x%08lx", AudIdx, I2sClose, SpdifRegate, kshim_mmio_peek32(Cru56Pa),
           kshim_mmio_peek32(Cru57Pa));
    KCHECK(RstSet > AudIdx && RstClr > RstSet &&
           (kshim_mmio_peek32(DpRstPa) & RKG_DP_SOFT_RESET_AUDIO_SAMPLER) == 0u,
           "audio sampler soft reset pulsed after AUD_CONFIG1: aud #%ld set #%ld clr #%ld rst 0x%08lx", AudIdx,
           RstSet, RstClr, kshim_mmio_peek32(DpRstPa));
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// A15.3：目标 2（DP）的色度覆盖（类型 19 走 DP 线路规则）与源模式枚举（CLUSTER0 报出 10 位 A2B10G10R10）。
typedef struct {
  D3DKMDT_VIDPN_PRESENT_PATH Path;
  D3DKMDT_VIDPN_SOURCE_MODE  SrcPool[32];
  ULONG                      SrcPoolUsed;
  ULONG                      SrcAdded;
  ULONG                      SrcFmt31;
  D3DKMDT_VIDPN_TARGET_MODE  TgtPool[32];
  ULONG                      TgtPoolUsed;
  ULONG                      TgtAdded;
  ULONG                      TgtRgbBits;
} DP_HDR_VIDPN_STUB;

static DP_HDR_VIDPN_STUB g_DpHdrVidpn;

static NTSTATUS APIENTRY DpHdrTopoFirstPath(D3DKMDT_HVIDPNTOPOLOGY hTopo,
                                            CONST D3DKMDT_VIDPN_PRESENT_PATH **ppPath)
{
  UNREFERENCED_PARAMETER(hTopo);
  *ppPath = &g_DpHdrVidpn.Path;
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrTopoNextPath(D3DKMDT_HVIDPNTOPOLOGY hTopo,
                                           CONST D3DKMDT_VIDPN_PRESENT_PATH *pCur,
                                           CONST D3DKMDT_VIDPN_PRESENT_PATH **ppNext)
{
  UNREFERENCED_PARAMETER(hTopo);
  UNREFERENCED_PARAMETER(pCur);
  *ppNext = NULL;
  return STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET;
}

static NTSTATUS APIENTRY DpHdrTopoReleasePath(D3DKMDT_HVIDPNTOPOLOGY hTopo,
                                              CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath)
{
  UNREFERENCED_PARAMETER(hTopo);
  UNREFERENCED_PARAMETER(pPath);
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrTopoNumPathsFromSrc(D3DKMDT_HVIDPNTOPOLOGY hTopo,
                                                  D3DDDI_VIDEO_PRESENT_SOURCE_ID SrcId, SIZE_T *pNum)
{
  UNREFERENCED_PARAMETER(hTopo);
  *pNum = (SrcId == g_DpHdrVidpn.Path.VidPnSourceId) ? 1u : 0u;
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrTopoUpdateSupport(D3DKMDT_HVIDPNTOPOLOGY hTopo,
                                                CONST D3DKMDT_VIDPN_PRESENT_PATH *pPath)
{
  UNREFERENCED_PARAMETER(hTopo);
  if (pPath != NULL) {
    g_DpHdrVidpn.Path = *pPath;
  }
  return STATUS_SUCCESS;
}

static const DXGK_VIDPNTOPOLOGY_INTERFACE g_DpHdrTopoIface = {
  .pfnAcquireFirstPathInfo = DpHdrTopoFirstPath,
  .pfnAcquireNextPathInfo = DpHdrTopoNextPath,
  .pfnGetNumPathsFromSource = DpHdrTopoNumPathsFromSrc,
  .pfnUpdatePathSupportInfo = DpHdrTopoUpdateSupport,
  .pfnReleasePathInfo = DpHdrTopoReleasePath,
};

static NTSTATUS APIENTRY DpHdrSrcCreateMode(D3DKMDT_HVIDPNSOURCEMODESET hSet,
                                            D3DKMDT_VIDPN_SOURCE_MODE **ppMode)
{
  UNREFERENCED_PARAMETER(hSet);
  if (g_DpHdrVidpn.SrcPoolUsed >= ARRAYSIZE(g_DpHdrVidpn.SrcPool)) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  *ppMode = &g_DpHdrVidpn.SrcPool[g_DpHdrVidpn.SrcPoolUsed++];
  RtlZeroMemory(*ppMode, sizeof(**ppMode));
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrSrcAddMode(D3DKMDT_HVIDPNSOURCEMODESET hSet,
                                         D3DKMDT_VIDPN_SOURCE_MODE *pMode)
{
  UNREFERENCED_PARAMETER(hSet);
  if (pMode != NULL) {
    g_DpHdrVidpn.SrcAdded++;
    if (pMode->Format.Graphics.PixelFormat == (D3DDDIFORMAT)RKG_DISP_FMT_A2B10G10R10) {
      g_DpHdrVidpn.SrcFmt31++;
    }
  }
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrSrcReleaseMode(D3DKMDT_HVIDPNSOURCEMODESET hSet,
                                             CONST D3DKMDT_VIDPN_SOURCE_MODE *pMode)
{
  UNREFERENCED_PARAMETER(hSet);
  UNREFERENCED_PARAMETER(pMode);
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrSrcAcquirePinned(D3DKMDT_HVIDPNSOURCEMODESET hSet,
                                               CONST D3DKMDT_VIDPN_SOURCE_MODE **ppMode)
{
  UNREFERENCED_PARAMETER(hSet);
  *ppMode = NULL;
  return STATUS_GRAPHICS_MODE_NOT_PINNED;
}

static const DXGK_VIDPNSOURCEMODESET_INTERFACE g_DpHdrSrcIface = {
  .pfnAcquirePinnedModeInfo = DpHdrSrcAcquirePinned,
  .pfnReleaseModeInfo = DpHdrSrcReleaseMode,
  .pfnCreateNewModeInfo = DpHdrSrcCreateMode,
  .pfnAddMode = DpHdrSrcAddMode,
};

static NTSTATUS APIENTRY DpHdrTgtCreateMode(D3DKMDT_HVIDPNTARGETMODESET hSet,
                                            D3DKMDT_VIDPN_TARGET_MODE **ppMode)
{
  UNREFERENCED_PARAMETER(hSet);
  if (g_DpHdrVidpn.TgtPoolUsed >= ARRAYSIZE(g_DpHdrVidpn.TgtPool)) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  *ppMode = &g_DpHdrVidpn.TgtPool[g_DpHdrVidpn.TgtPoolUsed++];
  RtlZeroMemory(*ppMode, sizeof(**ppMode));
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrTgtAddMode(D3DKMDT_HVIDPNTARGETMODESET hSet,
                                         D3DKMDT_VIDPN_TARGET_MODE *pMode)
{
  UNREFERENCED_PARAMETER(hSet);
  if (pMode != NULL) {
    g_DpHdrVidpn.TgtAdded++;
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_2)
    g_DpHdrVidpn.TgtRgbBits |=
        (ULONG)((pMode->WireFormatAndPreference.Value >> RKG_DISP_WIRE_SHIFT_RGB) & RKG_DISP_WIRE_GROUP_MASK);
#endif
  }
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrTgtReleaseMode(D3DKMDT_HVIDPNTARGETMODESET hSet,
                                             CONST D3DKMDT_VIDPN_TARGET_MODE *pMode)
{
  UNREFERENCED_PARAMETER(hSet);
  UNREFERENCED_PARAMETER(pMode);
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrTgtAcquirePinned(D3DKMDT_HVIDPNTARGETMODESET hSet,
                                               CONST D3DKMDT_VIDPN_TARGET_MODE **ppMode)
{
  UNREFERENCED_PARAMETER(hSet);
  *ppMode = NULL;
  return STATUS_GRAPHICS_MODE_NOT_PINNED;
}

static const DXGK_VIDPNTARGETMODESET_INTERFACE g_DpHdrTgtIface = {
  .pfnAcquirePinnedModeInfo = DpHdrTgtAcquirePinned,
  .pfnReleaseModeInfo = DpHdrTgtReleaseMode,
  .pfnCreateNewModeInfo = DpHdrTgtCreateMode,
  .pfnAddMode = DpHdrTgtAddMode,
};

static NTSTATUS APIENTRY DpHdrGetTopology(D3DKMDT_HVIDPN hVidPn, D3DKMDT_HVIDPNTOPOLOGY *phTopo,
                                          CONST DXGK_VIDPNTOPOLOGY_INTERFACE **ppIface)
{
  UNREFERENCED_PARAMETER(hVidPn);
  *phTopo = (D3DKMDT_HVIDPNTOPOLOGY)(ULONG_PTR)1;
  *ppIface = &g_DpHdrTopoIface;
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrAcquireSrcSet(D3DKMDT_HVIDPN hVidPn, D3DDDI_VIDEO_PRESENT_SOURCE_ID SrcId,
                                            D3DKMDT_HVIDPNSOURCEMODESET *phSet,
                                            CONST DXGK_VIDPNSOURCEMODESET_INTERFACE **ppIface)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(SrcId);
  *phSet = (D3DKMDT_HVIDPNSOURCEMODESET)(ULONG_PTR)1;
  *ppIface = &g_DpHdrSrcIface;
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrReleaseSrcSet(D3DKMDT_HVIDPN hVidPn, D3DKMDT_HVIDPNSOURCEMODESET hSet)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(hSet);
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrCreateSrcSet(D3DKMDT_HVIDPN hVidPn, D3DDDI_VIDEO_PRESENT_SOURCE_ID SrcId,
                                           D3DKMDT_HVIDPNSOURCEMODESET *phSet,
                                           CONST DXGK_VIDPNSOURCEMODESET_INTERFACE **ppIface)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(SrcId);
  *phSet = (D3DKMDT_HVIDPNSOURCEMODESET)(ULONG_PTR)2;
  *ppIface = &g_DpHdrSrcIface;
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrAssignSrcSet(D3DKMDT_HVIDPN hVidPn, D3DDDI_VIDEO_PRESENT_SOURCE_ID SrcId,
                                           D3DKMDT_HVIDPNSOURCEMODESET hSet)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(SrcId);
  UNREFERENCED_PARAMETER(hSet);
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrAcquireTgtSet(D3DKMDT_HVIDPN hVidPn, D3DDDI_VIDEO_PRESENT_TARGET_ID TgtId,
                                            D3DKMDT_HVIDPNTARGETMODESET *phSet,
                                            CONST DXGK_VIDPNTARGETMODESET_INTERFACE **ppIface)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(TgtId);
  *phSet = (D3DKMDT_HVIDPNTARGETMODESET)(ULONG_PTR)1;
  *ppIface = &g_DpHdrTgtIface;
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrReleaseTgtSet(D3DKMDT_HVIDPN hVidPn, D3DKMDT_HVIDPNTARGETMODESET hSet)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(hSet);
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrCreateTgtSet(D3DKMDT_HVIDPN hVidPn, D3DDDI_VIDEO_PRESENT_TARGET_ID TgtId,
                                           D3DKMDT_HVIDPNTARGETMODESET *phSet,
                                           CONST DXGK_VIDPNTARGETMODESET_INTERFACE **ppIface)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(TgtId);
  *phSet = (D3DKMDT_HVIDPNTARGETMODESET)(ULONG_PTR)2;
  *ppIface = &g_DpHdrTgtIface;
  return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DpHdrAssignTgtSet(D3DKMDT_HVIDPN hVidPn, D3DDDI_VIDEO_PRESENT_TARGET_ID TgtId,
                                           D3DKMDT_HVIDPNTARGETMODESET hSet)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(TgtId);
  UNREFERENCED_PARAMETER(hSet);
  return STATUS_SUCCESS;
}

static const DXGK_VIDPN_INTERFACE g_DpHdrVidpnIface = {
  .pfnGetTopology = DpHdrGetTopology,
  .pfnAcquireSourceModeSet = DpHdrAcquireSrcSet,
  .pfnReleaseSourceModeSet = DpHdrReleaseSrcSet,
  .pfnCreateNewSourceModeSet = DpHdrCreateSrcSet,
  .pfnAssignSourceModeSet = DpHdrAssignSrcSet,
  .pfnAcquireTargetModeSet = DpHdrAcquireTgtSet,
  .pfnReleaseTargetModeSet = DpHdrReleaseTgtSet,
  .pfnCreateNewTargetModeSet = DpHdrCreateTgtSet,
  .pfnAssignTargetModeSet = DpHdrAssignTgtSet,
};

static NTSTATUS APIENTRY DpHdrQueryVidpnIface(D3DKMDT_HVIDPN hVidPn, DXGK_VIDPN_INTERFACE_VERSION Ver,
                                              CONST DXGK_VIDPN_INTERFACE **ppIface)
{
  UNREFERENCED_PARAMETER(hVidPn);
  UNREFERENCED_PARAMETER(Ver);
  *ppIface = &g_DpHdrVidpnIface;
  return STATUS_SUCCESS;
}

static VOID TestDpHdrColorimetryAndEnum(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-dp-hdr-colorimetry-and-source-enum");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DISP_EDID_INFO *Info = &Disp->Tgt[RKG_DISP_TGT_DP].EdidInfo;
    RKG_DISP_EDID_MODE *M0 = &Disp->Tgt[RKG_DISP_TGT_DP].EdidModes[0];
    DXGK_QAITARGETIN QIn;
    DXGK_COLORIMETRY QOut;
    DXGKARG_QUERYADAPTERINFO Qai;
    DXGKARG_ENUMVIDPNCOFUNCMODALITY EnumArg;
    NTSTATUS St;
    ULONG RgbBits;
    ULONG FromReg = 0;

    // 模拟 DriverEntry：初始化 RkgDispLoadSetTimings 为缺省值 1（未调过时静态初值为 0）。
    (VOID)RkgDispSetTimingsWantedAtLoad(NULL, &FromReg);

    // 构造经 DP->HDMI 转接桥透传的 EDID 1.3 + CTA HDR ST2084 显示器：DigitalBpc=0、VsdbDc30Bit=0
    // （错走 HDMI 规则必无 RGB 10-bit），仅靠 HasCtaHdrStatic/CtaHdrSt2084 在 DP 规则下报出 10-bit。
    Disp->GpuDisplay = 1;
    Disp->PortMask = RKG_DISP_PORT_BIT(0) | RKG_DISP_PORT_BIT(1) | RKG_DISP_PORT_BIT(RKG_DISP_TGT_DP);
    Disp->Output.HdrCaps = 1;
    Disp->DeepColor = 1;
    Disp->Output.WireFormat = 0;
    Disp->Tgt[RKG_DISP_TGT_DP].Connected = 1;
    Disp->Tgt[RKG_DISP_TGT_DP].EdidValid = 1;
    Disp->Tgt[RKG_DISP_TGT_DP].EdidLen = 256;
    Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid = 1;
    RtlZeroMemory(Info, sizeof(*Info));
    Info->Version = 1;
    Info->Revision = 3;                             // EDID 1.3：DigitalBpc = 0
    Info->HasCta = 1;
    Info->HasCtaColorimetry = 1;
    Info->CtaBt2020 = 1;
    Info->CtaColorimetryBits = 0xE0u;               // BT2020 cYCC/YCC/RGB
    Info->HasCtaHdrStatic = 1;
    Info->CtaHdrSt2084 = 1;
    Info->CtaHdrEotf = 0x05u;                       // SDR + ST2084
    Info->CtaHdrMetaType1 = 1;
    Info->CtaHdrLumCodes = 3;
    Info->CtaHdrMaxCll = 100;
    Info->CtaHdrMaxFall = 90;
    Info->CtaHdrMinCll = 20;
    Info->Chroma[0] = 0xEE;
    Info->Chroma[1] = 0x91;
    Info->Chroma[2] = 0xA3;
    Info->Chroma[3] = 0x54;
    Info->Chroma[4] = 0x4C;
    Info->Chroma[5] = 0x99;
    Info->Chroma[6] = 0x26;
    Info->Chroma[7] = 0x0F;
    Info->Chroma[8] = 0x50;
    Info->Chroma[9] = 0x54;
    Info->LinkMaxKhz = 600000u;

    RtlZeroMemory(Disp->Tgt[RKG_DISP_TGT_DP].EdidModes, sizeof(Disp->Tgt[RKG_DISP_TGT_DP].EdidModes));
    M0->ClockKhz = 148500u;
    M0->HDisplay = 1920u;
    M0->HSyncStart = 2008u;
    M0->HSyncEnd = 2052u;
    M0->HTotal = 2200u;
    M0->VDisplay = 1080u;
    M0->VSyncStart = 1084u;
    M0->VSyncEnd = 1089u;
    M0->VTotal = 1125u;
    M0->HSyncPositive = 1;
    M0->VSyncPositive = 1;
    M0->Preferred = 1;
    M0->Vic = 16;
    Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount = 1;

    Disp->DpTgt.Dp.MaxLanes = 4u;
    Disp->DpTgt.Dp.MaxRate = 540000u;
    Disp->DpTgt.Dp.VscOk = TRUE;

    // 1. 类型 19 QUERYCOLORIMETRYOVERRIDES：目标 2 走 DP 线路规则，RGB 应报 0x06（8-bit | 10-bit）。
    RtlZeroMemory(&QIn, sizeof(QIn));
    RtlZeroMemory(&QOut, sizeof(QOut));
    RtlZeroMemory(&Qai, sizeof(Qai));
    QIn.TargetId = RKG_DISP_TGT_DP;
    Qai.Type = DXGKQAITYPE_QUERYCOLORIMETRYOVERRIDES;
    Qai.pInputData = &QIn;
    Qai.InputDataSize = sizeof(QIn);
    Qai.pOutputData = &QOut;
    Qai.OutputDataSize = sizeof(QOut);
    St = RkgDxgkQueryAdapterInfo(R.Dev, &Qai);
    RgbBits = (QOut.FormatBitDepths.Value >> RKG_DISP_WIRE_SHIFT_RGB) & RKG_DISP_WIRE_GROUP_MASK;
    KCHECK(St == STATUS_SUCCESS && RgbBits == (RKG_DISP_WIRE_BITS_08 | RKG_DISP_WIRE_BITS_10) &&
           QOut.StandardColorimetryFlags.ST2084 == 1,
           "target 2 type 19 uses dp wire format: status 0x%08lx rgb 0x%02lx (want 0x06) fmt 0x%08lx st2084 %u",
           (ULONG)St, RgbBits, (ULONG)QOut.FormatBitDepths.Value, QOut.StandardColorimetryFlags.ST2084);

    // 链路通道数为 0 时 DP 规则全部拒掉，退回 8-bit RGB 兜底（0x00000008），证明确实走了 DP 规则。
    Disp->DpTgt.Dp.MaxLanes = 0u;
    RtlZeroMemory(&QOut, sizeof(QOut));
    St = RkgDxgkQueryAdapterInfo(R.Dev, &Qai);
    KCHECK(St == STATUS_SUCCESS && QOut.FormatBitDepths.Value == 0x00000008u,
           "target 2 type 19 with 0 dp lanes falls back to rgb 8-bit: status 0x%08lx fmt 0x%08lx",
           (ULONG)St, (ULONG)QOut.FormatBitDepths.Value);
    Disp->DpTgt.Dp.MaxLanes = 4u;

    // 2. EnumVidPnCofuncModality：源 2 -> 目标 2 路径应为 CLUSTER0 报出 10 位源模式 A2B10G10R10 (31)。
    R.Dev->Iface.DxgkCbQueryVidPnInterface = DpHdrQueryVidpnIface;
    RtlZeroMemory(&g_DpHdrVidpn, sizeof(g_DpHdrVidpn));
    g_DpHdrVidpn.Path.VidPnSourceId = RKG_DISP_TGT_DP;
    g_DpHdrVidpn.Path.VidPnTargetId = RKG_DISP_TGT_DP;
    g_DpHdrVidpn.Path.ContentTransformation.Scaling = D3DKMDT_VPPS_UNPINNED;
    g_DpHdrVidpn.Path.ContentTransformation.Rotation = D3DKMDT_VPPR_UNPINNED;
    RtlZeroMemory(&EnumArg, sizeof(EnumArg));
    EnumArg.hConstrainingVidPn = (D3DKMDT_HVIDPN)(ULONG_PTR)1;
    EnumArg.EnumPivotType = D3DKMDT_EPT_NOPIVOT;
    St = RkgDispEnumVidPnCofuncModality(R.Dev, &EnumArg);
    KCHECK(St == STATUS_SUCCESS && g_DpHdrVidpn.SrcFmt31 == 1u &&
           g_DpHdrVidpn.TgtRgbBits == (RKG_DISP_WIRE_BITS_08 | RKG_DISP_WIRE_BITS_10),
           "target 2 cofunc enum reports 10-bit hdr source mode (fmt 31): status 0x%08lx src %lu fmt31 %lu "
           "tgt_rgb 0x%02lx", (ULONG)St, g_DpHdrVidpn.SrcAdded, g_DpHdrVidpn.SrcFmt31, g_DpHdrVidpn.TgtRgbBits);

    // 关闭 HdrCaps 后目标 2 不再报出 10 位源模式。
    Disp->Output.HdrCaps = 0;
    g_DpHdrVidpn.SrcPoolUsed = 0;
    g_DpHdrVidpn.SrcAdded = 0;
    g_DpHdrVidpn.SrcFmt31 = 0;
    g_DpHdrVidpn.TgtPoolUsed = 0;
    g_DpHdrVidpn.TgtAdded = 0;
    St = RkgDispEnumVidPnCofuncModality(R.Dev, &EnumArg);
    KCHECK(St == STATUS_SUCCESS && g_DpHdrVidpn.SrcAdded >= 1u && g_DpHdrVidpn.SrcFmt31 == 0u,
           "target 2 cofunc enum with HdrCaps=0 omits fmt 31: status 0x%08lx src %lu fmt31 %lu",
           (ULONG)St, g_DpHdrVidpn.SrcAdded, g_DpHdrVidpn.SrcFmt31);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// HPD 回调模型：旧式 DxgkCbIndicateChildStatus 与连接变化通知 DxgkCbIndicateConnectorChange
static ULONG g_ChildCalls;
static ULONG g_ChildUid;
static BOOLEAN g_ChildConnected;
static NTSTATUS g_ChildStatusRet;
static ULONG g_CchgNotifyCalls;
static NTSTATUS g_CchgNotifyRet;

static NTSTATUS APIENTRY ExtChildStatusCb(HANDLE DeviceHandle, PDXGK_CHILD_STATUS Status)
{
  UNREFERENCED_PARAMETER(DeviceHandle);
  g_ChildCalls++;
  if (Status != NULL) {
    g_ChildUid = (ULONG)Status->ChildUid;
    g_ChildConnected = Status->HotPlug.Connected;
  }
  return g_ChildStatusRet;
}

static NTSTATUS APIENTRY ExtCchgNotifyCb(IN_CONST_HANDLE DeviceHandle)
{
  UNREFERENCED_PARAMETER(DeviceHandle);
  g_CchgNotifyCalls++;
  return g_CchgNotifyRet;
}

static VOID TestHpd(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-hpd-indicate-testmask");
  if (ExtRigUp(&R)) {
    PGPU_DEVICE Dev = R.Dev;
    PRKG_DISP Disp = R.Disp;
    DRIVER_OBJECT Driver;
    UNICODE_STRING SvcPath;
    static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";
    LONG Notifies;

    RtlZeroMemory(&Driver, sizeof(Driver));
    RtlInitUnicodeString(&SvcPath, kSvcPath);
    GpuLogInit(&Driver, &SvcPath);

    // RkgDispHpdTestMask：NULL 回缺省；首次读注册表后缓存；清除缓存再读得到新值；键不可读回缺省
    KCHECK(RkgDispHpdTestMask(NULL) == RKG_DISP_DEF_HDMI_TEST_MASK, "testmask NULL: %lu",
           RkgDispHpdTestMask(NULL));
    Disp->Test.HdmiTestMask = 0;
    Disp->Test.HdmiTestMaskRead = 0;
    KmdRegEnable(TRUE);
    KmdRegSetDword(KMD_REG_PARAMETERS, L"HdmiTestMask", 0x22u);
    KCHECK(RkgDispHpdTestMask(Disp) == 0x22u && Disp->Test.HdmiTestMaskRead == 1 && Disp->Test.HdmiTestMask == 0x22 &&
           Disp->Test.HdmiTestBadSt == 0,
           "testmask from registry: %lu read %lu val %ld badst %ld", RkgDispHpdTestMask(Disp), Disp->Test.HdmiTestMaskRead,
           Disp->Test.HdmiTestMask, Disp->Test.HdmiTestBadSt);
    KmdRegSetDword(KMD_REG_PARAMETERS, L"HdmiTestMask", 0x44u);
    KCHECK(RkgDispHpdTestMask(Disp) == 0x22u, "testmask cached: %lu", RkgDispHpdTestMask(Disp));
    Disp->Test.HdmiTestMaskRead = 0;
    KCHECK(RkgDispHpdTestMask(Disp) == 0x44u, "testmask re-read: %lu", RkgDispHpdTestMask(Disp));
    KmdRegClear();
    Disp->Test.HdmiTestMaskRead = 0;
    KCHECK(RkgDispHpdTestMask(Disp) == RKG_DISP_DEF_HDMI_TEST_MASK, "testmask unreadable -> default: %lu",
           RkgDispHpdTestMask(Disp));

    // 旧式子设备状态回调路径（CchgHooked = 0）
    Disp->ConnChg.CchgHooked = 0u;
    g_ChildCalls = 0;
    g_ChildUid = 0xFFu;
    g_ChildConnected = FALSE;
    g_ChildStatusRet = STATUS_SUCCESS;
    Dev->Iface.DxgkCbIndicateChildStatus = ExtChildStatusCb;
    Notifies = InterlockedCompareExchange(&Disp->Hpd.HpdNotifies, 0, 0);
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, 1u) == TRUE && g_ChildCalls == 1u &&
           g_ChildUid == RKG_DISP_PORT0 && g_ChildConnected == TRUE &&
           InterlockedCompareExchange(&Disp->Hpd.HpdNotifies, 0, 0) == Notifies + 1,
           "child status report(0,1): calls %lu uid %lu connected %u notifies %ld -> %ld", g_ChildCalls, g_ChildUid,
           g_ChildConnected, Notifies, InterlockedCompareExchange(&Disp->Hpd.HpdNotifies, 0, 0));
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, 0u) == TRUE && g_ChildCalls == 2u &&
           g_ChildUid == RKG_DISP_PORT1 && g_ChildConnected == FALSE,
           "child status report(1,0): calls %lu uid %lu connected %u", g_ChildCalls, g_ChildUid, g_ChildConnected);
    g_ChildStatusRet = STATUS_UNSUCCESSFUL;
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, 1u) == FALSE && g_ChildCalls == 3u,
           "child status failure propagated: calls %lu", g_ChildCalls);
    g_ChildStatusRet = STATUS_SUCCESS;
    Dev->Iface.DxgkCbIndicateChildStatus = NULL;
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, 1u) == FALSE && g_ChildCalls == 3u,
           "no child status callback: calls %lu", g_ChildCalls);
    KCHECK(RkgDispHpdIndicate(NULL, Disp, 0u, 1u) == FALSE && RkgDispHpdIndicate(Dev, NULL, 0u, 1u) == FALSE,
           "null arguments rejected");

    // 连接变化队列路径（CchgHooked = 1）：入队 + 通知回调；同状态去重；通知关着记待报位
    Disp->ConnChg.CchgHooked = 1u;
    Disp->ConnChg.CchgHpdOn = 1;
    Dev->Iface.DxgkCbIndicateConnectorChange = ExtCchgNotifyCb;
    g_CchgNotifyCalls = 0;
    g_CchgNotifyRet = STATUS_SUCCESS;
    Notifies = InterlockedCompareExchange(&Disp->Hpd.HpdNotifies, 0, 0);
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, 1u) == TRUE && Disp->ConnChg.Cchg.Count == 1u &&
           g_CchgNotifyCalls == 1u &&
           InterlockedCompareExchange(&Disp->Hpd.HpdNotifies, 0, 0) == Notifies + 1,
           "cchg queued: count %lu notify %lu notifies %ld -> %ld", Disp->ConnChg.Cchg.Count, g_CchgNotifyCalls, Notifies,
           InterlockedCompareExchange(&Disp->Hpd.HpdNotifies, 0, 0));
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, 1u) == TRUE && Disp->ConnChg.Cchg.Count == 1u &&
           g_CchgNotifyCalls == 1u,
           "cchg same state deduplicated: count %lu notify %lu", Disp->ConnChg.Cchg.Count, g_CchgNotifyCalls);
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, 1u) == TRUE && Disp->ConnChg.Cchg.Count == 2u &&
           g_CchgNotifyCalls == 2u,
           "cchg second target queued: count %lu notify %lu", Disp->ConnChg.Cchg.Count, g_CchgNotifyCalls);
    Disp->ConnChg.CchgHpdOn = 0;
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT1, 0u) == TRUE && Disp->ConnChg.Cchg.Count == 2u &&
           (Disp->ConnChg.CchgPendingMask & (1L << RKG_DISP_PORT1)) != 0,
           "cchg pending while notifications off: count %lu pending 0x%lx", Disp->ConnChg.Cchg.Count, Disp->ConnChg.CchgPendingMask);
    g_CchgNotifyRet = STATUS_UNSUCCESSFUL;
    Disp->ConnChg.CchgHpdOn = 1;
    Disp->ConnChg.CchgHpdOn = 0;                           // 通知关着时不再调回调
    KCHECK(RkgDispHpdIndicate(Dev, Disp, RKG_DISP_PORT0, 0u) == TRUE,
           "cchg pending again returns TRUE");
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 6. 休眠与唤醒恢复（dispout_resume.c） ------------------------------------------------------------------------------
static VOID TestResume(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-resume-d3-d0");
  if (ExtRigUp(&R)) {
    PGPU_DEVICE Dev = R.Dev;
    PRKG_DISP Disp = R.Disp;
    ULONG Mark;
    ULONG Wr;

    // 恢复前状态：第一个口接管过、扫描地址是固件地址、固件时序有效、目标 0 的链路能力已记
    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
    Disp->FirstPortModeset = 1;
    Disp->PortMask = 0;                            // 不报告口：热插拔线程不启动，只管恢复本身
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0;
    InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
    Disp->Post.Timing.Valid = 1u;
    Disp->Post.Timing.HTotalHsEnd = (2200u << 16) | 32u;
    Disp->Post.Timing.VTotalVsEnd = (1125u << 16) | 5u;
    Disp->Post.Timing.VactStEnd = (41u << 16) | 1080u;
    Disp->Port0.Port0SnapClockKhz = 148500u;
    Disp->Tgt[0].VrrCapsValid = 1u;
    Disp->Tgt[0].VrrCaps.Capable = 1u;
    Disp->Tgt[0].VrrCaps.MinMilliHz = 48000u;
    Disp->Tgt[0].VrrCaps.MaxMilliHz = 144000u;
    Disp->Vrr[0].Stale = 1u;
    Disp->Vrr[1].Stale = 0u;
    Disp->Vrr[0].Vnom = 0u;
    Disp->Pwr.PwrComp = (ULONG)RKG_RTPM_INDEX_NONE;    // 没有报告显示组件：电源回调与域切换不参与
    Disp->Pwr.PwrAdapterDown = 0;
    Disp->SrcHidden[0] = 0;
    RkgVopMmuSetReady(0);

    // 进入低功耗（D3）：释放画面回读缓冲，未报告组件时不写硬件
    Mark = kshim_mmio_trace_count();
    RkgDispPwrAdapterDown(Dev);
    RkgDispPwrFState(Dev, RKG_VID_RTPM_F1);
    KCHECK(ExtWritesSince(Mark) == 0u, "D3 low-power entry without reported component writes %lu",
           ExtWritesSince(Mark));

    // 唤醒恢复主入口：RkgDispAdapterPowerUp 清 PwrAdapterDown，跑 ResumeRun 判定并按固件时序发布 VRR 名义时序
    InterlockedExchange(&Disp->Pwr.PwrAdapterDown, 1);
    RkgDispAdapterPowerUp(Dev, "dispext-resume");
    KCHECK(InterlockedCompareExchange(&Disp->Pwr.PwrAdapterDown, 0, 0) == 0 &&
           InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0) == 0,
           "resume done: PwrAdapterDown %ld PowerDdiInFlight %ld",
           InterlockedCompareExchange(&Disp->Pwr.PwrAdapterDown, 0, 0),
           InterlockedCompareExchange(&Disp->Port0Disc.PowerDdiInFlight, 0, 0));
    KCHECK(InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0) == 1 &&
           Disp->Mon.PortPowerOff[RKG_DISP_PORT0] == 0 && Disp->SrcHidden[0] == 1,
           "resume state: Port0VpStandby %ld port0 poweroff %lu hidden %lu",
           InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0), Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
           Disp->SrcHidden[0]);
    KCHECK(Disp->Vrr[0].Stale == 0u && Disp->Vrr[0].Mode == RKG_VRR_MODE_NOMINAL && Disp->Vrr[0].Vnom == 1125u &&
           Disp->Vrr[0].PclkKhz == 148500u && Disp->Vrr[0].Htotal == 2200u && Disp->Vrr[0].VtotalMax > 1125u,
           "resume vrr port0: stale %lu mode %lu vnom %lu pclk %lu htotal %lu max %lu", Disp->Vrr[0].Stale,
           Disp->Vrr[0].Mode, Disp->Vrr[0].Vnom, Disp->Vrr[0].PclkKhz, Disp->Vrr[0].Htotal, Disp->Vrr[0].VtotalMax);
    KCHECK(Disp->Vrr[1].Stale == 1u, "resume vrr port1 no applied mode stays stale: %lu", Disp->Vrr[1].Stale);
    // 垂直同步中断重设：IrqEnable 为 0 时各口 INT_EN 写已知位掩码（0x7D，见 dispout_irq.c），不含 FS_FIELD 使能位
    Wr = kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RkgDispPortHw[RKG_DISP_PORT0].Vp)));
    KCHECK(Wr == RkgDispCalcIntMask(RKG_DISP_VOP2_INT_FS_FIELD) && (Wr & RKG_DISP_VOP2_INT_FS_FIELD) == 0u,
           "resume re-arms irq masked: VP%lu INT_EN 0x%08lx want 0x%08lx",
           RkgDispPortHw[RKG_DISP_PORT0].Vp, Wr, RkgDispCalcIntMask(RKG_DISP_VOP2_INT_FS_FIELD));
    Disp->Pointer.CursorPa = 0;
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 7. DDC (dispout_ddc.c): EDID / SCDC / HDCP in the host HDMI I2CM model -------------------------------
#define DDC_SIM_HDMI0_PA 0xFDE80000ull
#define DDC_SIM_HDMI1_PA 0xFDEA0000ull
#define DDC_SIM_SYSGRF_PA 0xFD58C000ull
#define DDC_SIM_IOC_PA   0xFD5F0000ull
#define DDC_SIM_GPIO3_PA 0xFEC40000ull
#define DDC_SIM_GPIO4_PA 0xFEC50000ull

typedef struct {
  ULONG Port;
  ULONG64 HdmiPa;
  UCHAR Edid[512];
  ULONG EdidLen;
  UCHAR Scdc[256];
  UCHAR Hdcp[256];
  ULONG Ictrl1;
  ULONG LastWr;
  ULONG Ops;
  ULONG Resets;
  ULONG FailMode;     // 0 = ok, 1 = NACK (status 4), 2 = timeout (status 0)
  ULONG FailFrom;     // first op number to fail (1-based, 0 = from the beginning)
  ULONG FailNum;      // how many ops to fail (0 = forever)
  ULONG HpdDropFrom;  // drop HPD when this op number runs (0 = never)
  ULONG WrCount;
  UCHAR WrSlave[32];
  UCHAR WrReg[32];
  UCHAR WrVal[32];
} DDC_SIM;

static const UCHAR g_ExtEdidLinkr[128] = {
  0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x48, 0x98, 0x04, 0x04, 0x01, 0x00, 0x00, 0x00,
  0x20, 0x23, 0x01, 0x03, 0x80, 0x3C, 0x22, 0x78, 0x0A, 0x0D, 0xC9, 0xA0, 0x57, 0x47, 0x98, 0x27,
  0x12, 0x48, 0x4C, 0x21, 0x08, 0x00, 0x81, 0x00, 0x95, 0x00, 0xA9, 0xC0, 0xA9, 0x40, 0x01, 0x01,
  0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C,
  0x45, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20,
  0x6E, 0x28, 0x55, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x4C,
  0x69, 0x6E, 0x6B, 0x72, 0x20, 0x31, 0x30, 0x38, 0x30, 0x50, 0x36, 0x30, 0x00, 0x00, 0x00, 0xFD,
  0x00, 0x1E, 0x4B, 0x16, 0x55, 0x11, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xC7,
};

static BOOLEAN DdcHdmiWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  DDC_SIM *S = (DDC_SIM *)Ctx;
  ULONG Off = (ULONG)(Pa - S->HdmiPa);
  ULONG Val = (ULONG)Value;

  if (Width != 4u) {
    kshim_fail("MMIO", "ddc model: %lu-byte hdmi write", (ULONG)Width);
  }
  if (Off == 0x0F8u) {
    S->Ictrl1 = Val;
  } else if (Off == 0x0ECu) {
    S->Resets++;
  } else if (Off == 0x0FCu) {
    S->LastWr = Val;
  } else if (Off == 0x3028u) {
    kshim_mmio_poke32(S->HdmiPa + 0x3020u, 0u);
  } else if (Off == 0x0F4u) {
    ULONG Op = Val & 0x1Eu;
    if (Op != 0u) {
      ULONG Slave = (Val >> 5) & 0x7Fu;
      ULONG Reg = (Val >> 12) & 0xFFu;
      ULONG Fail = 0u;

      S->Ops++;
      if (S->HpdDropFrom != 0u && S->Ops >= S->HpdDropFrom) {
        ULONG Soc = kshim_mmio_peek32(DDC_SIM_SYSGRF_PA + 0x384u);
        Soc &= ~(1u << RkgDispPortHpdLevelBit[S->Port]);
        kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u, Soc);
      }
      if (S->FailMode != 0u && (S->FailFrom == 0u || S->Ops >= S->FailFrom) &&
          (S->FailNum == 0u || S->Ops < S->FailFrom + S->FailNum)) {
        Fail = S->FailMode;
      }
      if (Fail != 0u) {
        kshim_mmio_poke32(S->HdmiPa + 0x3020u, (Fail == 1u) ? 4u : 0u);
      } else if (Op == 0x4u || Op == 0x10u) {
        UCHAR B = 0xFFu;
        ULONG Seg = (Op == 0x10u) ? ((S->Ictrl1 >> 7) & 0x7Fu) : 0u;

        if (Slave == 0x50u) {
          ULONG Idx = Seg * 256u + Reg;
          if (Idx < S->EdidLen) {
            B = S->Edid[Idx];
          }
        } else if (Slave == 0x54u) {
          B = S->Scdc[Reg];
        } else if (Slave == 0x3Au) {
          B = S->Hdcp[Reg];
        }
        kshim_mmio_poke32(S->HdmiPa + 0x10Cu, B);
        kshim_mmio_poke32(S->HdmiPa + 0x3020u, 1u);
      } else if (Op == 0x2u) {
        if (Slave == 0x54u) {
          S->Scdc[Reg] = (UCHAR)S->LastWr;
        } else if (Slave == 0x3Au) {
          S->Hdcp[Reg] = (UCHAR)S->LastWr;
        }
        if (S->WrCount < 32u) {
          S->WrSlave[S->WrCount] = (UCHAR)Slave;
          S->WrReg[S->WrCount] = (UCHAR)Reg;
          S->WrVal[S->WrCount] = (UCHAR)S->LastWr;
        }
        S->WrCount++;
        kshim_mmio_poke32(S->HdmiPa + 0x3020u, 1u);
      } else {
        kshim_mmio_poke32(S->HdmiPa + 0x3020u, 1u);
      }
    }
  }
  return TRUE;
}

static VOID DdcSimInit(DDC_SIM *S, ULONG Port, ULONG64 HdmiPa)
{
  RtlZeroMemory(S, sizeof(*S));
  S->Port = Port;
  S->HdmiPa = HdmiPa;
  S->FailMode = 0u;
  for (ULONG i = 0; i < 256u; i++) {
    S->Scdc[i] = (UCHAR)(i ^ 0x5Au);
    S->Hdcp[i] = 0u;
  }
}

static VOID TestDdc(VOID)
{
  EXT_RIG R;
  DDC_SIM S0;
  DDC_SIM S1;
  PRKG_DISP Disp;
  UCHAR Buf[16];
  UCHAR InfoBuf[16];
  ULONG Mark;
  NTSTATUS St;

  KmdCaseBegin("dispext-ddc-edid-scdc-hdcp");
  if (ExtRigUp(&R)) {
    Disp = R.Disp;
    DdcSimInit(&S0, RKG_DISP_PORT0, DDC_SIM_HDMI0_PA);
    DdcSimInit(&S1, RKG_DISP_PORT1, DDC_SIM_HDMI1_PA);
    RtlCopyMemory(S1.Edid, g_ExtEdidLinkr, sizeof(g_ExtEdidLinkr));
    S1.Edid[126] = 0u;
    S1.Edid[127] = 0u;
    {
      ULONG Sum = 0u;
      for (ULONG i = 0; i < 127u; i++) {
        Sum += S1.Edid[i];
      }
      S1.Edid[127] = (UCHAR)((256u - (Sum & 0xFFu)) & 0xFFu);
    }
    S1.EdidLen = sizeof(g_ExtEdidLinkr);
    S1.Ictrl1 = 0x0000ABCDu;
    (VOID)kshim_mmio_add("hdmi0", DDC_SIM_HDMI0_PA, 0x4000u, NULL, DdcHdmiWrite, &S0);
    (VOID)kshim_mmio_add("hdmi1", DDC_SIM_HDMI1_PA, 0x4000u, NULL, DdcHdmiWrite, &S1);
    (VOID)kshim_mmio_add("sys_grf", DDC_SIM_SYSGRF_PA, 0x1000u, NULL, NULL, NULL);
    (VOID)kshim_mmio_add("ioc", DDC_SIM_IOC_PA, 0x10000u, NULL, NULL, NULL);
    (VOID)kshim_mmio_add("gpio4", DDC_SIM_GPIO4_PA, 0x100u, NULL, NULL, NULL);
    (VOID)kshim_mmio_add("gpio3", DDC_SIM_GPIO3_PA, 0x100u, NULL, NULL, NULL);
    kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u,
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) |
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));
    kshim_mmio_poke32(DDC_SIM_HDMI0_PA + RKG_DISP_HDMIQP_CMU_STATUS, 0x200u);
    kshim_mmio_poke32(DDC_SIM_HDMI1_PA + RKG_DISP_HDMIQP_CMU_STATUS, 0x200u);
    kshim_mmio_poke32(DDC_SIM_HDMI0_PA + 0x0F8u, S0.Ictrl1);
    kshim_mmio_poke32(DDC_SIM_HDMI1_PA + 0x0F8u, S1.Ictrl1);

    Disp->GpuDisplay = 1u;
    Disp->FirstPortModeset = 1u;
    Disp->Port0ScdcWatch = 1u;
    Disp->Test.HdmiTestMaskRead = 1;
    Disp->Test.HdmiTestMask = RKG_DISP_DEF_HDMI_TEST_MASK;
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 0;

    // 1. EDID read success: cache fields, logs, I2CM init + flush
    Mark = KmdLogMark();
    St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
    KCHECK(St == STATUS_SUCCESS && Disp->Tgt[RKG_DISP_PORT1].EdidLen == 128u &&
           Disp->Tgt[RKG_DISP_PORT1].EdidValid == 1u && Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid == 1u &&
           Disp->Tgt[RKG_DISP_PORT1].EdidSeq == 1u && Disp->Tgt[RKG_DISP_PORT1].EdidModeCount > 0u &&
           Disp->Tgt[RKG_DISP_PORT1].Edid[0] == 0x00u && Disp->Tgt[RKG_DISP_PORT1].Edid[127] == S1.Edid[127] &&
           Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] == 1 &&
           memcmp(Disp->Tgt[RKG_DISP_PORT1].Edid, S1.Edid, 128u) == 0,
           "ddc read edid: status 0x%08lx len %lu valid %u info %u seq %lu modes %lu ready %ld",
           (ULONG)St, Disp->Tgt[RKG_DISP_PORT1].EdidLen, Disp->Tgt[RKG_DISP_PORT1].EdidValid,
           Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid, Disp->Tgt[RKG_DISP_PORT1].EdidSeq,
           Disp->Tgt[RKG_DISP_PORT1].EdidModeCount, Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1]);
    KCHECK(KmdLogFind(Mark, "disp.ddc: read: port 1 hdmi fdea0000") != NULL &&
           KmdLogFind(Mark, "edid checksum ok (128 bytes, 1 block(s)") != NULL &&
           KmdLogFind(Mark, "edid monitor \"Linkr 1080P60\"") != NULL &&
           KmdLogFind(Mark, "edid mode  0:") != NULL &&
           KmdLogFind(Mark, "edid 000:") != NULL &&
           KmdLogFind(Mark, "read: 128 byte(s) into target 1 cache, edid valid") != NULL &&
           KmdLogFind(Mark, "timeouts 0 nacks 0 byte retries 0 refused 0 flushes 1") != NULL,
           "ddc edid success logs: checksum %u monitor %u mode %u hex %u cache %u post %u",
           KmdLogFind(Mark, "edid checksum ok") != NULL, KmdLogFind(Mark, "edid monitor") != NULL,
           KmdLogFind(Mark, "edid mode") != NULL, KmdLogFind(Mark, "edid 000:") != NULL,
           KmdLogFind(Mark, "into target 1 cache") != NULL, KmdLogFind(Mark, "flushes 1") != NULL);
    KCHECK(S1.Resets >= 1u && S1.Ops >= 128u,
           "ddc edid I2CM side effects: resets %lu ops %lu", S1.Resets, S1.Ops);
    // second read with I2CM already ready: no init, no flush, seq increments
    S1.Resets = 0u;
    S1.Ops = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
    KCHECK(St == STATUS_SUCCESS && Disp->Tgt[RKG_DISP_PORT1].EdidSeq == 2u && S1.Resets == 0u &&
           KmdLogFind(Mark, "timeouts 0 nacks 0 byte retries 0 refused 0 flushes 0") != NULL,
           "ddc read edid second: status 0x%08lx seq %lu resets %lu ops %lu",
           (ULONG)St, Disp->Tgt[RKG_DISP_PORT1].EdidSeq, S1.Resets, S1.Ops);

    // 2. EDID bad checksum: four block tries, cache unchanged, failure log
    S1.Edid[10] ^= 0xFFu;
    Mark = KmdLogMark();
    St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
    KCHECK(St == STATUS_IO_DEVICE_ERROR && Disp->Tgt[RKG_DISP_PORT1].EdidSeq == 2u &&
           Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid == 1u && Disp->Tgt[RKG_DISP_PORT1].EdidLen == 128u &&
           KmdLogCount(Mark, "checksum or header bad, re-reading") == 4u &&
           KmdLogFind(Mark, "read failed at block 0 byte 128: block checksum bad after retries") != NULL,
           "ddc edid bad checksum: status 0x%08lx seq %lu retry logs %lu", (ULONG)St,
           Disp->Tgt[RKG_DISP_PORT1].EdidSeq, KmdLogCount(Mark, "checksum or header bad, re-reading"));
    S1.Edid[10] ^= 0xFFu;

    // 3. SCDC read success + diagnostic log when mask bit10 is on
    memset(Buf, 0, sizeof(Buf));
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 4u, Buf);
    KCHECK(St == STATUS_SUCCESS && Buf[0] == S1.Scdc[0x01] && Buf[1] == S1.Scdc[0x02] &&
           Buf[2] == S1.Scdc[0x03] && Buf[3] == S1.Scdc[0x04],
           "ddc scdc read 4: status 0x%08lx data %02x %02x %02x %02x", (ULONG)St, (ULONG)Buf[0],
           (ULONG)Buf[1], (ULONG)Buf[2], (ULONG)Buf[3]);
    Disp->Test.HdmiTestMask = RKG_DISP_HDMI_TEST_BIT_SCDC_DIAG;
    Mark = KmdLogMark();
    memset(Buf, 0, sizeof(Buf));
    St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0x02u, 2u, Buf, NULL);
    KCHECK(St == STATUS_SUCCESS && Buf[0] == S1.Scdc[0x02] && Buf[1] == S1.Scdc[0x03] &&
           KmdLogFind(Mark, "scdc diag: port 1 read offset 0x02 count 0x2:") != NULL &&
           KmdLogFind(Mark, "-> 0x") != NULL,
           "ddc scdc diag read: status 0x%08lx diag %u", (ULONG)St,
           KmdLogFind(Mark, "scdc diag: port 1 read offset 0x02 count 0x2:") != NULL);
    // diag with the flush read at the start of the transfer
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 0;
    S1.Resets = 0u;
    Mark = KmdLogMark();
    memset(Buf, 0, sizeof(Buf));
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
    KCHECK(St == STATUS_SUCCESS && Buf[0] == S1.Scdc[0x01] && S1.Resets == 1u &&
           KmdLogFind(Mark, "scdc diag: port 1 read offset 0x01 count 0x1: flush x1") != NULL &&
           KmdLogFind(Mark, "after 1000 us") != NULL,
           "ddc scdc diag flush: status 0x%08lx resets %lu log %u", (ULONG)St, S1.Resets,
           KmdLogFind(Mark, "flush x1") != NULL);
    Disp->Test.HdmiTestMask = RKG_DISP_DEF_HDMI_TEST_MASK;

    // 4. SCDC write success: register write is captured, SCDC memory updated, diag "write"
    S1.WrCount = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcScdcWrite(Disp, RKG_DISP_PORT1, 0x20u, 0x03u);
    KCHECK(St == STATUS_SUCCESS && S1.Scdc[0x20] == 0x03u && S1.WrCount == 1u &&
           S1.WrSlave[0] == 0x54u && S1.WrReg[0] == 0x20u && S1.WrVal[0] == 0x03u,
           "ddc scdc write: status 0x%08lx scdc[0x20] 0x%02x writes %lu slave 0x%02x reg 0x%02x val 0x%02x",
           (ULONG)St, (ULONG)S1.Scdc[0x20], S1.WrCount, (ULONG)S1.WrSlave[0], (ULONG)S1.WrReg[0],
           (ULONG)S1.WrVal[0]);
    Disp->Test.HdmiTestMask = RKG_DISP_HDMI_TEST_BIT_SCDC_DIAG;
    Mark = KmdLogMark();
    St = RkgDispDdcScdcWriteEx(Disp, RKG_DISP_PORT1, 0x20u, 0x01u, NULL);
    KCHECK(St == STATUS_SUCCESS && S1.Scdc[0x20] == 0x01u &&
           KmdLogFind(Mark, "scdc diag: port 1 write offset 0x20 value 0x1:") != NULL,
           "ddc scdc diag write: status 0x%08lx scdc 0x%02x diag %u", (ULONG)St, (ULONG)S1.Scdc[0x20],
           KmdLogFind(Mark, "scdc diag: port 1 write offset 0x20 value 0x1:") != NULL);
    Disp->Test.HdmiTestMask = RKG_DISP_DEF_HDMI_TEST_MASK;

    // 5. parameter rejections (Ex info fields, fail seen bitmap, fail count)
    {
      RKG_DISP_DDC_FAILINFO Info;
      ULONG C0;
      ULONG Seen0;

      C0 = Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_PARAM];
      Seen0 = Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1];
      Mark = KmdLogMark();
      St = RkgDispDdcScdcWriteEx(Disp, RKG_DISP_PORT1, 0x20u, 0x100u, &Info);
      KCHECK(St == STATUS_INVALID_PARAMETER && Info.Why == RKG_DISP_DDC_FAIL_PARAM &&
             Info.Reg == 0x20u && Info.Val == 0x100u &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_PARAM] == C0 + 1u &&
             Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1] == Seen0 &&
             KmdLogCount(Mark, "scdc write: port 1 offset 0x20") == 0u,
             "ddc scdc write bad value (info): status 0x%08lx why %u reg 0x%x val 0x%x count %lu seen 0x%lx logs %lu",
             (ULONG)St, Info.Why, Info.Reg, Info.Val,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_PARAM],
             Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1], KmdLogCount(Mark, "scdc write: port 1 offset 0x20"));
      Mark = KmdLogMark();
      St = RkgDispDdcScdcWrite(Disp, RKG_DISP_PORT1, 0x20u, 0x101u);
      KCHECK(St == STATUS_INVALID_PARAMETER &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_PARAM] == C0 + 2u &&
             (Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1] & (1u << RKG_DISP_DDC_FAIL_PARAM)) != 0u &&
             KmdLogCount(Mark, "scdc write: port 1 offset 0x20 value 0x1 failed") == 1u,
             "ddc scdc write bad value (no info): status 0x%08lx count %lu seen 0x%lx logs %lu", (ULONG)St,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_PARAM],
             Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1], KmdLogCount(Mark, "scdc write: port 1 offset 0x20"));
      Mark = KmdLogMark();
      St = RkgDispDdcScdcWriteEx(Disp, RKG_DISP_PORT1, 0x20u, 0x101u, &Info);
      KCHECK(St == STATUS_INVALID_PARAMETER &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_PARAM] == C0 + 3u &&
             KmdLogCount(Mark, "scdc write: port 1 offset 0x20") == 0u,
             "ddc scdc failure dedup: status 0x%08lx count %lu logs %lu", (ULONG)St,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_PARAM],
             KmdLogCount(Mark, "scdc write: port 1 offset 0x20"));
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0x01u, 0u, Buf, &Info);
      KCHECK(St == STATUS_INVALID_PARAMETER && Info.Why == RKG_DISP_DDC_FAIL_PARAM &&
             KmdLogFind(Mark, "count is not 1..8") == NULL && Info.Reason != NULL &&
             strstr(Info.Reason, "count is not 1..8") != NULL,
             "ddc scdc count 0: status 0x%08lx why %u reason %s", (ULONG)St, Info.Why,
             (Info.Reason != NULL) ? Info.Reason : "(null)");
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0xFFu, 2u, Buf, &Info);
      KCHECK(St == STATUS_INVALID_PARAMETER && Info.Why == RKG_DISP_DDC_FAIL_PARAM,
             "ddc scdc range crossing 0xff: status 0x%08lx why %u", (ULONG)St, Info.Why);
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0x01u, 1u, NULL, &Info);
      KCHECK(St == STATUS_INVALID_PARAMETER && Info.Why == RKG_DISP_DDC_FAIL_PARAM &&
             Info.Reason != NULL && strstr(Info.Reason, "null") != NULL,
             "ddc scdc null buf: status 0x%08lx why %u reason %s", (ULONG)St, Info.Why,
             (Info.Reason != NULL) ? Info.Reason : "(null)");
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1 + 2u, 0x01u, 1u, Buf, &Info);
      KCHECK(St == STATUS_INVALID_PARAMETER && Info.Why == RKG_DISP_DDC_FAIL_PARAM &&
             Info.Reg == 0x01u && Info.Val == 1u,
             "ddc scdc bad port: status 0x%08lx why %u reg 0x%x val %u", (ULONG)St, Info.Why, Info.Reg, Info.Val);
    }

    // 6. HPD low: pre-transfer failure and drop during a byte
    kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u, 1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]);
    {
      RKG_DISP_DDC_FAILINFO Info;
      ULONG C0 = Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_HPD];
      Mark = KmdLogMark();
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf, &Info);
      KCHECK(St == STATUS_DEVICE_NOT_CONNECTED && Info.Why == RKG_DISP_DDC_FAIL_HPD &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_HPD] == C0,
             "ddc scdc hpd low (info): status 0x%08lx why %u count %lu", (ULONG)St, Info.Why,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_HPD]);
      St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
      KCHECK(St == STATUS_DEVICE_NOT_CONNECTED && Info.Why == RKG_DISP_DDC_FAIL_HPD &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_HPD] == C0 + 1u &&
             KmdLogFind(Mark, "hpd is low, the sink is not connected") != NULL,
             "ddc scdc hpd low (no info): status 0x%08lx count %lu log %u", (ULONG)St,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_HPD],
             KmdLogFind(Mark, "hpd is low, the sink is not connected") != NULL);
    }
    kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u,
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) |
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));

    // 7. port 0 refusal, then port 0 success (access check refuses 0x0e0 write)
    Disp->FirstPortModeset = 0u;
    Disp->Port0ScdcWatch = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT0, 0x01u, 1u, Buf);
    KCHECK(St == STATUS_NOT_SUPPORTED && KmdLogFind(Mark, "port 0 refused (FirstPortModeset 0") != NULL &&
           S0.Ops == 0u && S0.Resets == 0u,
           "ddc port 0 refused: status 0x%08lx ops %lu resets %lu log %u", (ULONG)St, S0.Ops, S0.Resets,
           KmdLogFind(Mark, "port 0 refused") != NULL);
    Disp->FirstPortModeset = 1u;
    Disp->Port0ScdcWatch = 1u;
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT0] = 0;
    S0.Resets = 0u;
    S0.Ops = 0u;
    Mark = KmdLogMark();
    memset(Buf, 0, sizeof(Buf));
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT0, 0x03u, 2u, Buf);
    KCHECK(St == STATUS_SUCCESS && Buf[0] == S0.Scdc[0x03] && Buf[1] == S0.Scdc[0x04] &&
           Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT0] == 1 && S0.Resets >= 1u &&
           kshim_mmio_peek32(DDC_SIM_HDMI0_PA + 0x0E0u) == 0u &&
           KmdLogFind(Mark, "i2cm init: port 0 I2CM_SM_SCL_CONFIG0 (offset 0x0e0) not written") != NULL,
           "ddc port 0 scdc read: status 0x%08lx data %02x %02x ready %ld resets %lu scl 0x%08lx log %u",
           (ULONG)St, (ULONG)Buf[0], (ULONG)Buf[1], Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT0], S0.Resets,
           (unsigned long)kshim_mmio_peek32(DDC_SIM_HDMI0_PA + 0x0E0u),
           KmdLogFind(Mark, "I2CM_SM_SCL_CONFIG0") != NULL);

    // 8. GpuDisplay 0 and CMU clock off refusals
    Disp->GpuDisplay = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
    KCHECK(St == STATUS_NOT_SUPPORTED && KmdLogFind(Mark, "no display source reported, GpuDisplay 0") != NULL,
           "ddc GpuDisplay 0 refused: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "GpuDisplay 0") != NULL);
    Disp->GpuDisplay = 1u;
    kshim_mmio_poke32(DDC_SIM_HDMI1_PA + RKG_DISP_HDMIQP_CMU_STATUS, 0x2Au);
    Mark = KmdLogMark();
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
    KCHECK(St == STATUS_DEVICE_POWERED_OFF &&
           KmdLogFind(Mark, "cmu_status 0x0000002a has clock off bits 0x2a") != NULL &&
           KmdLogFind(Mark, "no hdmi offset above 0xb0 is touched") != NULL,
           "ddc clocks off refused: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "cmu_status 0x0000002a") != NULL);
    kshim_mmio_poke32(DDC_SIM_HDMI1_PA + RKG_DISP_HDMIQP_CMU_STATUS, 0x200u);

    // 9. NACK retry recovery (reset + flush + delay) in EDID read; stats in post log
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 1;
    S1.Resets = 0u;
    S1.Ops = 0u;
    S1.FailMode = 1u;
    S1.FailFrom = 1u;
    S1.FailNum = 1u;
    Mark = KmdLogMark();
    St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
    KCHECK(St == STATUS_SUCCESS && S1.Resets >= 1u &&
           KmdLogFind(Mark, "timeouts 0 nacks 1 byte retries 1 refused 0 flushes 1") != NULL,
           "ddc nack retry: status 0x%08lx resets %lu ops %lu log %u", (ULONG)St, S1.Resets, S1.Ops,
           KmdLogFind(Mark, "nacks 1 byte retries 1") != NULL);
    S1.FailMode = 0u;

    // timeout retry with HdmiTestMask bit11 (no flush) in EDID read
    S1.Resets = 0u;
    S1.Ops = 0u;
    S1.FailMode = 2u;
    S1.FailFrom = 1u;
    S1.FailNum = 1u;
    Disp->Test.HdmiTestMask = RKG_DISP_HDMI_TEST_BIT_SCDC_NO_FLUSH;
    Mark = KmdLogMark();
    St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
    KCHECK(St == STATUS_SUCCESS && S1.Resets >= 1u && S1.Ops >= 130u &&
           KmdLogFind(Mark, "timeouts 1 nacks 0 byte retries 1 refused 0 flushes 1") != NULL,
           "ddc timeout retry with flush: status 0x%08lx resets %lu ops %lu log %u", (ULONG)St, S1.Resets, S1.Ops,
           KmdLogFind(Mark, "timeouts 1 nacks 0 byte retries 1") != NULL);
    Disp->Test.HdmiTestMask = RKG_DISP_DEF_HDMI_TEST_MASK;
    S1.FailMode = 0u;

    // no-flush + diag path: XferStart init happens but flush is skipped
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 0;
    Disp->Test.HdmiTestMask = RKG_DISP_HDMI_TEST_BIT_SCDC_DIAG | RKG_DISP_HDMI_TEST_BIT_SCDC_NO_FLUSH;
    S1.Resets = 0u;
    S1.Ops = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
    KCHECK(St == STATUS_SUCCESS && S1.Resets == 1u && S1.Ops == 1u &&
           KmdLogFind(Mark, "no flush (HdmiTestMask bit11)") != NULL,
           "ddc no-flush diag: status 0x%08lx resets %lu ops %lu log %u", (ULONG)St, S1.Resets, S1.Ops,
           KmdLogFind(Mark, "no flush (HdmiTestMask bit11)") != NULL);
    Disp->Test.HdmiTestMask = RKG_DISP_DEF_HDMI_TEST_MASK;
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 1;

    // 10. permanent NACK and permanent timeout failures (Ex info, fail bitmap, counts)
    {
      RKG_DISP_DDC_FAILINFO Info;
      ULONG C0;

      S1.FailMode = 1u;
      S1.FailFrom = 0u;
      S1.FailNum = 0u;
      S1.Ops = 0u;
      C0 = Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_RETRY];
      Mark = KmdLogMark();
      memset(Buf, 0, sizeof(Buf));
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0x05u, 1u, Buf, &Info);
      KCHECK(St == STATUS_IO_DEVICE_ERROR && Info.Why == RKG_DISP_DDC_FAIL_RETRY &&
             Info.Nacks == 3u && Info.Timeouts == 0u && Info.Reg == 0x05u && Info.Val == 1u &&
             Info.Reason != NULL && strstr(Info.Reason, "byte failed after retries") != NULL &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_RETRY] == C0 + 1u &&
             S1.Ops > 3u && KmdLogCount(Mark, "scdc read: port 1 offset 0x05 count 0x1 failed") == 0u,
             "ddc permanent nack (info): status 0x%08lx why %u nacks %u timeouts %u ops %lu count %lu log %u",
             (ULONG)St, Info.Why, Info.Nacks, Info.Timeouts, S1.Ops,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_RETRY],
             KmdLogCount(Mark, "scdc read: port 1 offset 0x05 count 0x1 failed"));
      Mark = KmdLogMark();
      St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x05u, 1u, Buf);
      KCHECK(St == STATUS_IO_DEVICE_ERROR &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_RETRY] == C0 + 2u &&
             (Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1] & (1u << RKG_DISP_DDC_FAIL_RETRY)) != 0u &&
             KmdLogCount(Mark, "scdc read: port 1 offset 0x05 count 0x1 failed") == 1u,
             "ddc permanent nack (no info): status 0x%08lx count %lu seen 0x%lx log %lu", (ULONG)St,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_RETRY],
             Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1],
             KmdLogCount(Mark, "scdc read: port 1 offset 0x05 count 0x1 failed"));
      Mark = KmdLogMark();
      St = RkgDispDdcScdcWrite(Disp, RKG_DISP_PORT1, 0x20u, 0x77u);
      KCHECK(St == STATUS_IO_DEVICE_ERROR &&
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_RETRY] == C0 + 3u &&
             KmdLogCount(Mark, "scdc write: port 1 offset 0x20 value 0x77 failed") == 0u,
             "ddc permanent nack write dedup: status 0x%08lx count %lu logs %lu", (ULONG)St,
             Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_RETRY],
             KmdLogCount(Mark, "scdc write: port 1 offset 0x20 value 0x77 failed"));
      St = RkgDispDdcScdcWriteEx(Disp, RKG_DISP_PORT1, 0x20u, 0x77u, &Info);
      KCHECK(St == STATUS_IO_DEVICE_ERROR && Info.Why == RKG_DISP_DDC_FAIL_RETRY &&
             Info.Reg == 0x20u && Info.Val == 0x77u && Info.Nacks == 3u,
             "ddc permanent nack write (info): status 0x%08lx why %u reg 0x%x val 0x%x nacks %u", (ULONG)St,
             Info.Why, Info.Reg, Info.Val, Info.Nacks);
      // timeout failure without flush (bit11) so the 20 ms byte timeout is the only wait
      S1.FailMode = 2u;
      S1.FailFrom = 0u;
      S1.FailNum = 0u;
      S1.Ops = 0u;
      Disp->Test.HdmiTestMask = RKG_DISP_HDMI_TEST_BIT_SCDC_NO_FLUSH;
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0x06u, 1u, Buf, &Info);
      KCHECK(St == STATUS_IO_DEVICE_ERROR && Info.Why == RKG_DISP_DDC_FAIL_RETRY &&
             Info.Timeouts == 3u && Info.Nacks == 0u && S1.Ops == 3u,
             "ddc permanent timeout: status 0x%08lx why %u timeouts %u nacks %u ops %lu", (ULONG)St, Info.Why,
             Info.Timeouts, Info.Nacks, S1.Ops);
      Disp->Test.HdmiTestMask = RKG_DISP_DEF_HDMI_TEST_MASK;
      S1.FailMode = 0u;
    }

    // 11. HDCP probe: success fields, query translation, partial, no-port, HPD low, bad args
    S1.Hdcp[0x40] = 0x60u;
    for (ULONG i = 0; i < 5u; i++) {
      S1.Hdcp[i] = 0xF0u;
    }
    S1.Hdcp[0x50] = 0x04u;
    {
      RKG_DISP_HDCP_PROBE P;
      rkgpu_disp_hdcp Q;

      Mark = KmdLogMark();
      St = RkgDispDdcHdcpRead(Disp, RKG_DISP_PORT1, &P);
      KCHECK(St == STATUS_SUCCESS && P.Result == RKG_DISP_HDCP_OK && P.ReadMask == 0x7u &&
             P.KsvOnes == 20u && P.Bcaps == 0x60u && P.Hdcp2Version == 0x04u && P.Nacks == 0u &&
             P.Timeouts == 0u &&
             KmdLogFind(Mark, "port 1 hdcp probe: result ok ksv-ones 20 bcaps 0x60 hdcp2ver 0x04") != NULL,
             "hdcp probe ok: status 0x%08lx result %u mask 0x%lx ksv %lu bcaps 0x%lx ver 0x%lx log %u",
             (ULONG)St, P.Result, P.ReadMask, P.KsvOnes, P.Bcaps, P.Hdcp2Version,
             KmdLogFind(Mark, "hdcp probe: result ok") != NULL);
      RtlZeroMemory(&Q, sizeof(Q));
      St = RkgDispHdcpQuery(Disp, RKG_DISP_PORT1, &Q);
      KCHECK(St == STATUS_SUCCESS && Q.result == RKG_DISP_HDCP_OK && Q.read_mask == 0x7u &&
             Q.ksv_ones == 20u && Q.bcaps == 0x60u && Q.hdcp2_version == 0x04u &&
             Q.hdcp14 == 1u && Q.repeater == 1u && Q.hdcp22 == RKG_DISP_HDCP22_YES,
             "hdcp query ok: status 0x%08lx result %u mask 0x%lx ksv %lu hdcp14 %lu rep %lu hdcp22 %lu",
             (ULONG)St, Q.result, Q.read_mask, Q.ksv_ones, Q.hdcp14, Q.repeater, Q.hdcp22);
      St = RkgDispDdcHdcpRead(Disp, RKG_DISP_PORT1 + 2u, &P);
      KCHECK(St == STATUS_INVALID_PARAMETER && P.Result == RKG_DISP_HDCP_BAD_PORT,
             "hdcp bad port: status 0x%08lx result %u", (ULONG)St, P.Result);
      St = RkgDispDdcHdcpRead(NULL, RKG_DISP_PORT1, &P);
      KCHECK(St == STATUS_INVALID_PARAMETER, "hdcp null disp: status 0x%08lx", (ULONG)St);
      St = RkgDispDdcHdcpRead(Disp, RKG_DISP_PORT1, NULL);
      KCHECK(St == STATUS_INVALID_PARAMETER, "hdcp null out: status 0x%08lx", (ULONG)St);
      RtlZeroMemory(&Q, sizeof(Q));
      St = RkgDispHdcpQuery(Disp, RKG_DISP_PORT1 + 2u, &Q);
      KCHECK(St == STATUS_INVALID_PARAMETER && Q.result == RKG_DISP_HDCP_BAD_PORT,
             "hdcp start query bad port: status 0x%08lx result %u", (ULONG)St, Q.result);
      St = RkgDispHdcpQuery(NULL, RKG_DISP_PORT1, &Q);
      KCHECK(St == STATUS_INVALID_PARAMETER, "hdcp query null disp: status 0x%08lx", (ULONG)St);

      // partial: Bcaps succeeds, the KSV byte failures leave ReadMask with BCAPS only
      S1.FailMode = 1u;
      S1.Ops = 0u;
      S1.FailFrom = 3u;
      S1.FailNum = 0u;
      St = RkgDispDdcHdcpRead(Disp, RKG_DISP_PORT1, &P);
      KCHECK(St == STATUS_SUCCESS && P.Result == RKG_DISP_HDCP_PARTIAL && P.ReadMask == RKG_DISP_HDCP_READ_BCAPS &&
             P.Bcaps == 0x60u && P.KsvOnes == 0u && P.Nacks > 0u,
             "hdcp partial: status 0x%08lx result %u mask 0x%lx ksv %lu nacks %lu", (ULONG)St, P.Result,
             P.ReadMask, P.KsvOnes, P.Nacks);
      // no port: Bcaps itself NACKs forever with no timeout
      S1.FailMode = 1u;
      S1.FailFrom = 0u;
      S1.FailNum = 0u;
      Mark = KmdLogMark();
      St = RkgDispDdcHdcpRead(Disp, RKG_DISP_PORT1, &P);
      KCHECK(St == STATUS_SUCCESS && P.Result == RKG_DISP_HDCP_NO_PORT && P.ReadMask == 0u &&
             P.Timeouts == 0u && P.Nacks > 0u &&
             KmdLogFind(Mark, "result no-hdcp-port") != NULL,
             "hdcp no port: status 0x%08lx result %u mask 0x%lx nacks %lu timeouts %lu", (ULONG)St, P.Result,
             P.ReadMask, P.Nacks, P.Timeouts);
      S1.FailMode = 0u;
      // port 0 refused while FirstPortModeset is 0 -> port-refused result
      Disp->FirstPortModeset = 0u;
      St = RkgDispDdcHdcpRead(Disp, RKG_DISP_PORT0, &P);
      KCHECK(St == STATUS_SUCCESS && P.Result == RKG_DISP_HDCP_PORT_REFUSED && P.ReadMask == 0u &&
             P.KsvOnes == 0u && P.Nacks == 0u && P.Timeouts == 0u,
             "hdcp port 0 refused: status 0x%08lx result %u mask 0x%lx", (ULONG)St, P.Result, P.ReadMask);
      Disp->FirstPortModeset = 1u;
      // HPD low
      kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u, 1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]);
      St = RkgDispDdcHdcpRead(Disp, RKG_DISP_PORT1, &P);
      KCHECK(St == STATUS_SUCCESS && P.Result == RKG_DISP_HDCP_HPD_LOW && P.ReadMask == 0u &&
             P.Nacks == 0u && P.Timeouts == 0u,
             "hdcp hpd low: status 0x%08lx result %u mask 0x%lx", (ULONG)St, P.Result, P.ReadMask);
      kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u,
                        (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) |
                        (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));
    }

    // 12. HPD drop mid-transfer: the byte loop stops with the hpd reason
    S1.FailMode = 0u;
    S1.HpdDropFrom = 1u;
    {
      RKG_DISP_DDC_FAILINFO Info;
      memset(InfoBuf, 0, sizeof(InfoBuf));
      Mark = KmdLogMark();
      St = RkgDispDdcScdcReadEx(Disp, RKG_DISP_PORT1, 0x01u, 4u, InfoBuf, &Info);
      KCHECK(St == STATUS_IO_DEVICE_ERROR && Info.Why == RKG_DISP_DDC_FAIL_HPD &&
             Info.Reason != NULL && strstr(Info.Reason, "hpd dropped while reading") != NULL &&
             InfoBuf[0] == S1.Scdc[0x01] && InfoBuf[1] == 0u &&
             KmdLogFind(Mark, "hpd dropped while reading") == NULL,
             "ddc hpd drop mid read: status 0x%08lx why %u reason %s buf %02x %02x", (ULONG)St, Info.Why,
             (Info.Reason != NULL) ? Info.Reason : "(null)", (ULONG)InfoBuf[0], (ULONG)InfoBuf[1]);
    }
    S1.HpdDropFrom = 0u;
    kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u,
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) |
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));

    // 13. I2CM invalidate / link hold / release
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 1;
    RkgDispDdcI2cmInvalidate(Disp, RKG_DISP_PORT1);
    KCHECK(Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] == 0, "ddc invalidate: ready %ld",
           Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1]);
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 1;   // set again so the next check proves LinkHold itself clears it
    RkgDispDdcLinkHold(Disp, RKG_DISP_PORT1);
    KCHECK(Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] == 0, "ddc link hold invalidated: ready %ld",
           Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1]);
    RkgDispDdcLinkRelease(Disp, RKG_DISP_PORT1);
    RkgDispDdcI2cmInvalidate(NULL, 0u);
    RkgDispDdcI2cmInvalidate(Disp, RKG_DISP_PORT1 + 2u);
    RkgDispDdcLinkHold(NULL, 0u);
    RkgDispDdcLinkRelease(NULL, 0u);
    // behaviour after hold/release proves the lock was released
    S1.Resets = 0u;
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
    KCHECK(St == STATUS_SUCCESS && Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] == 1 && S1.Resets >= 1u,
           "ddc after link release: status 0x%08lx ready %ld resets %lu", (ULONG)St,
           Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1], S1.Resets);

    // 13b. port table missing the hdmi base -> refused with NOT_READY
    {
      ULONG64 SavePa = RkgDispPortHw[RKG_DISP_PORT1].HdmiPa;

      RkgDispPortHw[RKG_DISP_PORT1].HdmiPa = 0ull;
      Mark = KmdLogMark();
      St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
      RkgDispPortHw[RKG_DISP_PORT1].HdmiPa = SavePa;
      KCHECK(St == STATUS_DEVICE_NOT_READY &&
             KmdLogFind(Mark, "has no hdmi base in the port table") != NULL,
             "ddc no hdmi base: status 0x%08lx log %u", (ULONG)St,
             KmdLogFind(Mark, "has no hdmi base") != NULL);
    }

    // 14. two-block EDID with E-DDC segment pointer and restore of ICTRL1 at the end
    {
      UCHAR Two[256];

      RtlZeroMemory(Two, sizeof(Two));
      RtlCopyMemory(Two, g_ExtEdidLinkr, 128u);
      Two[126] = 1u;
      Two[127] = 0u;
      {
        ULONG Sum = 0u;
        for (ULONG i = 0; i < 127u; i++) {
          Sum += Two[i];
        }
        Two[127] = (UCHAR)((256u - (Sum & 0xFFu)) & 0xFFu);
      }
      RtlCopyMemory(Two + 128u, g_ExtEdidLinkr, 128u);
      Two[128u + 126u] = 0u;
      Two[128u + 127u] = 0u;
      {
        ULONG Sum = 0u;
        for (ULONG i = 0; i < 128u; i++) {
          Sum += Two[128u + i];
        }
        Two[128u + 127u] = (UCHAR)((256u - (Sum & 0xFFu)) & 0xFFu);
      }
      RtlCopyMemory(S1.Edid, Two, sizeof(Two));
      S1.EdidLen = sizeof(Two);
      S1.Ictrl1 = 0x0000ABCDu;
      kshim_mmio_poke32(DDC_SIM_HDMI1_PA + 0x0F8u, S1.Ictrl1);
      Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 1;
      Mark = KmdLogMark();
      St = RkgDispDdcReadEdid(Disp, RKG_DISP_PORT1);
      KCHECK(St == STATUS_SUCCESS && Disp->Tgt[RKG_DISP_PORT1].EdidLen == 256u &&
             Disp->Tgt[RKG_DISP_PORT1].Edid[128] == g_ExtEdidLinkr[0] &&
             (kshim_mmio_peek32(DDC_SIM_HDMI1_PA + 0x0F8u) & 0x7FFFu) == (S1.Ictrl1 & 0x7FFFu) &&
             KmdLogFind(Mark, "edid checksum ok (256 bytes, 2 block(s)") != NULL &&
             KmdLogFind(Mark, "block 1 ok") != NULL,
             "ddc 2-block edid: status 0x%08lx len %lu byte128 0x%02x ictrl1 0x%08lx want 0x%08lx log %u",
             (ULONG)St, Disp->Tgt[RKG_DISP_PORT1].EdidLen, (ULONG)Disp->Tgt[RKG_DISP_PORT1].Edid[128],
             (unsigned long)kshim_mmio_peek32(DDC_SIM_HDMI1_PA + 0x0F8u), (unsigned long)S1.Ictrl1,
             KmdLogFind(Mark, "2 block(s)") != NULL);
    }
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 7b. DDC mmap failure: the host rig has no HDMI / SYS_GRF window -------------------------------------
static VOID TestDdcMmapFail(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-ddc-mmap-fail");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    UCHAR Buf[2] = { 0u, 0u };
    ULONG Mark = KmdLogMark();
    NTSTATUS St;

    Disp->GpuDisplay = 1u;
    Disp->FirstPortModeset = 1u;
    Disp->Test.HdmiTestMaskRead = 1;
    Disp->Test.HdmiTestMask = RKG_DISP_DEF_HDMI_TEST_MASK;
    St = RkgDispDdcScdcRead(Disp, RKG_DISP_PORT1, 0x01u, 1u, Buf);
    KCHECK(St == STATUS_DEVICE_NOT_READY &&
           Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_MMAP] == 1u &&
           (Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1] & (1u << RKG_DISP_DDC_FAIL_MMAP)) != 0u &&
           KmdLogFind(Mark, "the hdmi or sys_grf window is not mapped") != NULL &&
           KmdLogFind(Mark, "failed: the hdmi or sys_grf window is not mapped") != NULL,
           "ddc mmap fail: status 0x%08lx mmap count %lu seen 0x%lx log %u", (ULONG)St,
           Disp->Ddc.DdcScdcFailCount[RKG_DISP_PORT1][RKG_DISP_DDC_FAIL_MMAP],
           Disp->Ddc.DdcScdcFailSeen[RKG_DISP_PORT1],
           KmdLogFind(Mark, "window is not mapped") != NULL);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 8. DDC/CI (dispout_ddcci.c): bit-banged GPIO I2C on IOC/GPIO4/GPIO3 -------------------------------
typedef struct {
  ULONG Port;
  ULONG64 GpioPa;
  ULONG SclBit;
  ULONG SdaBit;
  ULONG Dr[2];
  ULONG Ddr[2];
  ULONG PrevScl;
  ULONG PrevSda;
  ULONG State;      // 0 idle, 1 address, 2 write data, 3 read data
  ULONG Clocks;     // 0..8 data clocks, 9 ack clock
  UCHAR Shift;
  UCHAR Addr;
  BOOLEAN AddrRead;
  BOOLEAN SlavePull;
  BOOLEAN InFrame;
  UCHAR WriteBuf[80];
  ULONG WriteLen;
  UCHAR ReadBuf[80];
  ULONG ReadLen;
  ULONG ReadPos;
  ULONG Starts;
  ULONG Stops;
  ULONG ClearEdges;
  ULONG NackAddr;
  ULONG NackDataAt;
  BOOLEAN ForceSdaLow;
  BOOLEAN PullAtStop;
  ULONG ReleaseAfterEdges;
  ULONG LastAck;
} DDCCI_SIM;

static ULONG g_DdcciMuxCorrupt;

static ULONG64 DdcciGpioRead(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored);

static ULONG DdcciLine(DDCCI_SIM *S, ULONG Sda)
{
  ULONG Bit = (Sda != 0u) ? S->SdaBit : S->SclBit;
  ULONG Word = (Bit >= 16u) ? 1u : 0u;
  ULONG B = Bit % 16u;
  ULONG Out = (S->Ddr[Word] >> B) & 1u;

  if (!Sda) {
    return (Out == 0u) ? 1u : 0u;
  }
  if (Out != 0u) {
    return 0u;
  }
  if (S->ForceSdaLow || S->SlavePull) {
    return 0u;
  }
  return 1u;
}

static ULONG DdcciMasterSda(DDCCI_SIM *S)
{
  ULONG Word = (S->SdaBit >= 16u) ? 1u : 0u;
  ULONG B = S->SdaBit % 16u;
  ULONG Out = (S->Ddr[Word] >> B) & 1u;
  return (Out == 0u) ? 1u : 0u;
}

static VOID DdcciClockRise(DDCCI_SIM *S)
{
  if (S->State == 1u || S->State == 2u) {
    if (S->Clocks < 8u) {
      S->Shift = (UCHAR)((S->Shift << 1) | (DdcciLine(S, 1u) & 1u));
      S->Clocks++;
    } else if (S->Clocks == 8u) {
      if (S->State == 1u) {
        S->Addr = (UCHAR)(S->Shift >> 1);
        S->AddrRead = ((S->Shift & 1u) != 0u) ? TRUE : FALSE;
        S->SlavePull = ((S->Addr == 0x37u) && S->NackAddr == 0u) ? TRUE : FALSE;
        S->LastAck = (S->SlavePull != FALSE) ? 1u : 0u;
        if (S->AddrRead) {
          S->ReadPos = 0u;
        }
      } else {
        if (S->WriteLen < sizeof(S->WriteBuf)) {
          S->WriteBuf[S->WriteLen] = S->Shift;
        }
        S->WriteLen++;
        S->SlavePull = ((S->NackDataAt != 0u && S->WriteLen == S->NackDataAt) ? FALSE : TRUE);
        S->LastAck = (S->SlavePull != FALSE) ? 1u : 0u;
      }
      S->Clocks = 9u;
    }
  } else if (S->State == 3u) {
    if (S->Clocks < 8u) {
      UCHAR B = (S->ReadPos < S->ReadLen) ? S->ReadBuf[S->ReadPos] : 0xFFu;
      ULONG Bit = (B >> (7u - S->Clocks)) & 1u;
      S->SlavePull = (Bit == 0u) ? TRUE : FALSE;
      S->Clocks++;
    } else if (S->Clocks == 8u) {
      S->SlavePull = FALSE;
      S->Clocks = 9u;
    }
  }
}

static VOID DdcciClockFall(DDCCI_SIM *S)
{
  if (S->Clocks == 9u) {
    S->SlavePull = FALSE;
    S->Clocks = 0u;
    S->Shift = 0u;
    if (S->State == 1u) {
      S->State = (S->AddrRead != FALSE) ? 3u : 2u;
    } else if (S->State == 3u) {
      S->ReadPos++;
    }
  }
}

static VOID DdcciBusUpdate(DDCCI_SIM *S)
{
  ULONG Scl = DdcciLine(S, 0u);
  ULONG MSda = DdcciMasterSda(S);

  if (S->PrevScl == 1u && Scl == 1u && S->PrevSda == 1u && MSda == 0u) {
    S->Starts++;
    S->InFrame = TRUE;
    S->State = 1u;
    S->Clocks = 0u;
    S->Shift = 0u;
    S->SlavePull = FALSE;
    S->AddrRead = FALSE;
    S->WriteLen = 0u;
    S->ReadPos = 0u;
    S->ClearEdges = 0u;
  } else if (S->PrevScl == 1u && Scl == 1u && S->PrevSda == 0u && MSda == 1u) {
    S->Stops++;
    S->InFrame = FALSE;
    S->State = 0u;
    S->SlavePull = FALSE;
    if (S->PullAtStop != FALSE) {
      S->PullAtStop = FALSE;
      S->ForceSdaLow = TRUE;
      S->ClearEdges = 0u;
    }
  } else if (S->InFrame != FALSE) {
    if (S->PrevScl == 0u && Scl == 1u) {
      DdcciClockRise(S);
    } else if (S->PrevScl == 1u && Scl == 0u) {
      DdcciClockFall(S);
    }
  } else if (S->PrevScl == 0u && Scl == 1u) {
    S->ClearEdges++;
    if (S->ForceSdaLow != FALSE && S->ReleaseAfterEdges != 0u &&
        S->ClearEdges >= S->ReleaseAfterEdges) {
      S->ForceSdaLow = FALSE;
    }
  }
  S->PrevScl = Scl;
  S->PrevSda = MSda;
}

static BOOLEAN DdcciGpioWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  DDCCI_SIM *S = (DDCCI_SIM *)Ctx;
  ULONG Off = (ULONG)(Pa - S->GpioPa);
  ULONG Val = (ULONG)Value;

  if (Width != 4u) {
    kshim_fail("MMIO", "ddcci model: %lu-byte gpio write", (ULONG)Width);
  }
  if (Off == 0x00u || Off == 0x04u) {
    ULONG Wm = (Val >> 16) & 0xFFFFu;
    ULONG Data = Val & 0xFFFFu;
    S->Dr[Off / 4u] = (S->Dr[Off / 4u] & ~Wm) | (Data & Wm);
  } else if (Off == 0x08u || Off == 0x0Cu) {
    ULONG Wm = (Val >> 16) & 0xFFFFu;
    ULONG Data = Val & 0xFFFFu;
    ULONG W = (Off - 0x08u) / 4u;
    S->Ddr[W] = (S->Ddr[W] & ~Wm) | (Data & Wm);
  }
  DdcciBusUpdate(S);
  return TRUE;
}

static ULONG64 DdcciGpioRead(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored)
{
  DDCCI_SIM *S = (DDCCI_SIM *)Ctx;
  ULONG Off = (ULONG)(Pa - S->GpioPa);

  if (Width != 4u) {
    kshim_fail("MMIO", "ddcci model: %lu-byte gpio read", (ULONG)Width);
  }
  if (Off == 0x70u) {
    ULONG Scl = DdcciLine(S, 0u);
    ULONG Sda = DdcciLine(S, 1u);
    return (ULONG64)((Scl << S->SclBit) | (Sda << S->SdaBit));
  }
  return Stored;
}

static BOOLEAN DdcciIocWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Pa);
  if (Width != 4u) {
    kshim_fail("MMIO", "ddcci model: %lu-byte ioc write", (ULONG)Width);
  }
  if (g_DdcciMuxCorrupt == 1u) {
    ULONG Val = (ULONG)Value;
    if (Val == 0x0FF00550u || Val == 0xF0005000u || Val == 0x000F0005u) {
      return FALSE;  // drop the mux-to-hdmi write so the read back stays gpio
    }
  } else if (g_DdcciMuxCorrupt == 2u) {
    ULONG Val = (ULONG)Value;
    if (Val == 0x0FF00000u || Val == 0xF0000000u || Val == 0x000F0000u) {
      return FALSE;  // drop the mux-to-gpio write so the read back stays hdmi
    }
  }
  return TRUE;
}

static VOID DdcciSimInit(DDCCI_SIM *S, ULONG Port, ULONG64 GpioPa)
{
  RtlZeroMemory(S, sizeof(*S));
  S->Port = Port;
  S->GpioPa = GpioPa;
  if (Port == RKG_DISP_PORT0) {
    S->SclBit = 15u;
    S->SdaBit = 16u;
  } else {
    S->SclBit = 22u;
    S->SdaBit = 21u;
  }
  S->PrevScl = 1u;
  S->PrevSda = 1u;
}

static VOID TestDdcci(VOID)
{
  EXT_RIG R;
  DDCCI_SIM S0;
  DDCCI_SIM S1;
  PRKG_DISP Disp;
  UCHAR Data[8];
  ULONG Mark;
  NTSTATUS St;

  KmdCaseBegin("dispext-ddcci-gpio-transfer");
  if (ExtRigUp(&R)) {
    Disp = R.Disp;
    DdcciSimInit(&S0, RKG_DISP_PORT0, DDC_SIM_GPIO4_PA);
    DdcciSimInit(&S1, RKG_DISP_PORT1, DDC_SIM_GPIO3_PA);
    (VOID)kshim_mmio_add("ioc", DDC_SIM_IOC_PA, 0x10000u, NULL, DdcciIocWrite, NULL);
    (VOID)kshim_mmio_add("gpio4", DDC_SIM_GPIO4_PA, 0x100u, DdcciGpioRead, DdcciGpioWrite, &S0);
    (VOID)kshim_mmio_add("gpio3", DDC_SIM_GPIO3_PA, 0x100u, DdcciGpioRead, DdcciGpioWrite, &S1);
    (VOID)kshim_mmio_add("sys_grf", DDC_SIM_SYSGRF_PA, 0x1000u, NULL, NULL, NULL);
    kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u,
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) |
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));
    Disp->GpuDisplay = 1u;
    Disp->FirstPortModeset = 1u;
    g_DdcciMuxCorrupt = 0u;

    // 1. write success: bytes reach the sink, iomux ends at hdmi function 5, I2CM invalidated
    Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] = 1;
    Data[0] = 0x51u;
    Data[1] = 0x10u;
    Data[2] = 0x20u;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 3u, Data);
    KCHECK(St == STATUS_SUCCESS && S1.WriteLen == 3u && S1.WriteBuf[0] == 0x51u &&
           S1.WriteBuf[1] == 0x10u && S1.WriteBuf[2] == 0x20u && S1.Starts == 1u && S1.Stops == 1u &&
           Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1] == 0 &&
           kshim_mmio_peek32(DDC_SIM_IOC_PA + 0x8074u) == 0x0FF00550u &&
           KmdLogFind(Mark, "disp.ddcci: port 1 addr 0x6e (bus address 0x37) write len 3 ok") != NULL,
           "ddcci write: status 0x%08lx len %lu bytes %02x %02x %02x starts %lu stops %lu ready %ld ioc 0x%08lx log %u",
           (ULONG)St, S1.WriteLen, (ULONG)S1.WriteBuf[0], (ULONG)S1.WriteBuf[1], (ULONG)S1.WriteBuf[2],
           S1.Starts, S1.Stops, Disp->Ddc.DdcI2cmReady[RKG_DISP_PORT1],
           (unsigned long)kshim_mmio_peek32(DDC_SIM_IOC_PA + 0x8074u),
           KmdLogFind(Mark, "write len 3 ok") != NULL);

    // 2. read success (Flags 0), 4 bytes from the sink, 7-bit address form accepted too
    for (ULONG i = 0; i < 4u; i++) {
      S1.ReadBuf[i] = (UCHAR)(0xA0u + i);
    }
    S1.ReadLen = 4u;
    memset(Data, 0, sizeof(Data));
    Mark = KmdLogMark();
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR, 0u, 4u, Data);
    KCHECK(St == STATUS_SUCCESS && Data[0] == 0xA0u && Data[1] == 0xA1u &&
           Data[2] == 0xA2u && Data[3] == 0xA3u &&
           KmdLogFind(Mark, "addr 0x37 (bus address 0x37) read len 4 ok") != NULL,
           "ddcci read: status 0x%08lx data %02x %02x %02x %02x log %u", (ULONG)St, (ULONG)Data[0],
           (ULONG)Data[1], (ULONG)Data[2], (ULONG)Data[3], KmdLogFind(Mark, "read len 4 ok") != NULL);

    // 3. device declared length read (Flags != 0): 5 bytes, then buffer-too-small with discard loop
    S1.ReadBuf[0] = 0x00u;
    S1.ReadBuf[1] = 0x02u;  // 3 + 2 = 5 bytes
    S1.ReadBuf[2] = 0x11u;
    S1.ReadBuf[3] = 0x22u;
    S1.ReadBuf[4] = 0x33u;
    S1.ReadBuf[5] = 0x44u;
    S1.ReadLen = 6u;
    memset(Data, 0, sizeof(Data));
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_READ, 1u, 5u, Data);
    KCHECK(St == STATUS_SUCCESS && Data[0] == 0x00u && Data[1] == 0x02u &&
           Data[2] == 0x11u && Data[3] == 0x22u && Data[4] == 0x33u,
           "ddcci device length read: status 0x%08lx data %02x %02x %02x %02x %02x", (ULONG)St,
           (ULONG)Data[0], (ULONG)Data[1], (ULONG)Data[2], (ULONG)Data[3], (ULONG)Data[4]);
    S1.ReadBuf[1] = 0x05u;  // 3 + 5 = 8 bytes, buffer 4
    S1.ReadLen = 8u;
    Mark = KmdLogMark();
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_READ, 1u, 4u, Data);
    KCHECK(St == STATUS_BUFFER_TOO_SMALL &&
           KmdLogFind(Mark, "the device reports 8 bytes (second byte 0x05), the read buffer holds 4") != NULL &&
           KmdLogFind(Mark, "read len 4 failed at byte 1") != NULL,
           "ddcci length too small: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "the device reports 8 bytes") != NULL);

    // 4. argument rejections
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1 + 2u, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_GRAPHICS_MONITOR_NOT_CONNECTED &&
           KmdLogFind(Mark, "the target is not one of the two display ports") != NULL,
           "ddcci bad port: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "the target is not one of the two display ports") != NULL);
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, 0x50u, 1u, Data);
    KCHECK(St == STATUS_NOT_SUPPORTED, "ddcci bad address: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 0u, Data);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci write len 0: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 65u, Data);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci write len 65: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci write null data: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_READ, 0u, 0u, Data);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci read len 0: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_READ, 0u, 65u, Data);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci read len 65: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_READ, 1u, 1u, Data);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci device read len 1: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_READ, 0u, 2u, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci read null data: status 0x%08lx", (ULONG)St);
    St = RkgDispDdcciTransmit(NULL, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_INVALID_PARAMETER, "ddcci null disp: status 0x%08lx", (ULONG)St);

    // 5. port 0 FirstPortModeset 0, GpuDisplay 0, HPD low
    Disp->FirstPortModeset = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT0, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_GRAPHICS_I2C_NOT_SUPPORTED &&
           KmdLogFind(Mark, "port 0 is not switched while FirstPortModeset is 0") != NULL && S0.Starts == 0u,
           "ddcci port 0 modeset 0: status 0x%08lx starts %lu", (ULONG)St, S0.Starts);
    Disp->FirstPortModeset = 1u;
    Disp->GpuDisplay = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_GRAPHICS_I2C_NOT_SUPPORTED &&
           KmdLogFind(Mark, "no display source is reported (GpuDisplay 0)") != NULL,
           "ddcci GpuDisplay 0: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "GpuDisplay 0") != NULL);
    Disp->GpuDisplay = 1u;
    kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u, 1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]);
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_GRAPHICS_MONITOR_NOT_CONNECTED,
           "ddcci hpd low: status 0x%08lx", (ULONG)St);
    kshim_mmio_poke32(DDC_SIM_SYSGRF_PA + 0x384u,
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT0]) |
                      (1u << RkgDispPortHpdLevelBit[RKG_DISP_PORT1]));
    // port 0 success: IOC port 0 registers 0x808c/0x8090 restored to hdmi 5/5
    S0.ReadBuf[0] = 0x5Au;
    S0.ReadLen = 1u;
    memset(Data, 0, sizeof(Data));
    St = RkgDispDdcciReceive(Disp, RKG_DISP_PORT0, RKG_DISP_DDCCI_ADDR8_READ, 0u, 1u, Data);
    KCHECK(St == STATUS_SUCCESS && Data[0] == 0x5Au &&
           kshim_mmio_peek32(DDC_SIM_IOC_PA + 0x808Cu) == 0xF0005000u &&
           kshim_mmio_peek32(DDC_SIM_IOC_PA + 0x8090u) == 0x000F0005u,
           "ddcci port 0 read: status 0x%08lx data %02x ioc 0x%08lx/0x%08lx", (ULONG)St, (ULONG)Data[0],
           (unsigned long)kshim_mmio_peek32(DDC_SIM_IOC_PA + 0x808Cu),
           (unsigned long)kshim_mmio_peek32(DDC_SIM_IOC_PA + 0x8090u));

    // 6. address NACK (first time logged, second occurrence only counted), data NACK
    S1.NackAddr = 1u;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 2u, Data);
    KCHECK(St == STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST &&
           KmdLogCount(Mark, "was not acknowledged") == 1u &&
           KmdLogFind(Mark, "result address-nack, occurrence 1") != NULL &&
           kshim_mmio_peek32(DDC_SIM_IOC_PA + 0x8074u) == 0x0FF00550u,
           "ddcci address nack: status 0x%08lx logs %lu", (ULONG)St,
           KmdLogCount(Mark, "was not acknowledged"));
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 2u, Data);
    KCHECK(St == STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST &&
           KmdLogCount(Mark, "disp.ddcci: port 1 addr") == 0u,
           "ddcci address nack dedup: status 0x%08lx logs %lu", (ULONG)St,
           KmdLogCount(Mark, "disp.ddcci: port 1 addr"));
    S1.NackAddr = 0u;
    S1.NackDataAt = 2u;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 3u, Data);
    KCHECK(St == STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA &&
           KmdLogFind(Mark, "a data byte was not acknowledged") != NULL &&
           KmdLogFind(Mark, "failed at byte 2") != NULL,
           "ddcci data nack: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "a data byte was not acknowledged") != NULL);
    S1.NackDataAt = 0u;

    // 7. start timeout with SDA stuck low: bus clear pulses 9 times and reports stuck
    S1.ForceSdaLow = TRUE;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST &&
           KmdLogFind(Mark, "the bus did not go idle for a start condition") != NULL &&
           KmdLogFind(Mark, "bus clear failed, sda still low after 9 scl pulse(s)") != NULL,
           "ddcci start timeout: status 0x%08lx timeout %u busclear %u", (ULONG)St,
           KmdLogFind(Mark, "the bus did not go idle") != NULL,
           KmdLogFind(Mark, "bus clear failed") != NULL);
    S1.ForceSdaLow = FALSE;

    // 8. SDA held low at end released after 3 SCL pulses and a stop
    S1.PullAtStop = TRUE;
    S1.ReleaseAfterEdges = 3u;
    S1.ClearEdges = 0u;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_SUCCESS &&
           KmdLogFind(Mark, "sda was held low at the end of the transfer, released after 3 scl pulse(s)") != NULL,
           "ddcci bus clear release: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "released after 3 scl pulse(s)") != NULL);
    S1.ReleaseAfterEdges = 0u;

    // 9. iomux read back fails: two write attempts, error logged, transfer returns hardware error
    g_DdcciMuxCorrupt = 1u;
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_DEVICE_HARDWARE_ERROR &&
           KmdLogFind(Mark, "the iomux fields do not read back as hdmi function 5") != NULL,
           "ddcci mux corrupt hdmi: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "the iomux fields do not read back") != NULL);
    g_DdcciMuxCorrupt = 2u;
    kshim_mmio_poke32(DDC_SIM_IOC_PA + 0x8074u, 0x0FF00550u);
    Mark = KmdLogMark();
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_DEVICE_HARDWARE_ERROR &&
           KmdLogFind(Mark, "iomux read back scl") != NULL &&
           KmdLogFind(Mark, "not gpio function 0") != NULL,
           "ddcci mux corrupt gpio: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "not gpio function 0") != NULL);
    g_DdcciMuxCorrupt = 0u;

    // 10. port table missing hdmi base -> refused
    {
      ULONG64 SavePa = RkgDispPortHw[RKG_DISP_PORT1].HdmiPa;

      RkgDispPortHw[RKG_DISP_PORT1].HdmiPa = 0ull;
      St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
      RkgDispPortHw[RKG_DISP_PORT1].HdmiPa = SavePa;
      KCHECK(St == STATUS_GRAPHICS_I2C_NOT_SUPPORTED,
             "ddcci no hdmi base: status 0x%08lx", (ULONG)St);
    }
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 8b. DDCCI mmap failure: IOC/GPIO/SYS_GRF windows absent in the host rig -------------------------------
static VOID TestDdcciMmapFail(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-ddcci-mmap-fail");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    UCHAR Data[2] = { 0x51u, 0x10u };
    ULONG Mark = KmdLogMark();
    NTSTATUS St;

    Disp->GpuDisplay = 1u;
    Disp->FirstPortModeset = 1u;
    St = RkgDispDdcciTransmit(Disp, RKG_DISP_PORT1, RKG_DISP_DDCCI_ADDR8_WRITE, 1u, Data);
    KCHECK(St == STATUS_DEVICE_NOT_READY &&
           KmdLogFind(Mark, "the NULL one is not mapped") != NULL &&
           KmdLogFind(Mark, "result mmap") != NULL,
           "ddcci mmap fail: status 0x%08lx log %u", (ULONG)St,
           KmdLogFind(Mark, "result mmap") != NULL);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 9. DP AUX system interface (dispout_dpaux.c) ---------------------------------------------------------
static VOID TestDpAuxi(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-dpaux-interface");
  if (ExtRigUp(&R)) {
    PGPU_DEVICE Dev = R.Dev;
    PRKG_DISP Disp = R.Disp;
    RKG_DP *Dp = &Disp->DpTgt.Dp;
    HANDLE Ctx = (HANDLE)Dev;
    DXGKARG_QUERYDPCAPS Caps;
    DXGKARG_GETDPADDRESS Addr;
    DXGKARG_DPAUXIOTRANSMISSION Aux;
    union {
      DXGKARG_DPI2CIOTRANSMISSION A;
      UCHAR Raw[sizeof(DXGKARG_DPI2CIOTRANSMISSION) + 192u];
    } I2c;
    union {
      DXGKARG_DPSBMTRANSMISSION A;
      UCHAR Raw[sizeof(DXGKARG_DPSBMTRANSMISSION) + 64u];
    } Sbm;
    NTSTATUS St;
    ULONG Mark;
    LONG C0;

    DpAuxReset();
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
    Disp->Tgt[RKG_DISP_TGT_DP].Connected = 1;
    Dp->Powered = TRUE;
    Dp->PhyOn = TRUE;
    g_DpAuxMode = DP_AUX_MODE_OK;
    g_DpAuxBase = 0x100u;
    for (ULONG i = 0; i < 64u; i++) {
      g_DpAuxMem[i] = (UCHAR)(0x40u + i);
    }

    // port mask has no DP target: COUNT call, PORT_OFF reason, log only once
    RtlZeroMemory(&Caps, sizeof(Caps));
    Mark = KmdLogMark();
    St = RkgDpAuxiQueryDPCaps(Ctx, &Caps);
    KCHECK(St == STATUS_NOT_SUPPORTED && Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS] == 1 &&
           (Dp->AuxiReasonSeen & (1L << RKG_DP_AUXI_PORT_OFF)) != 0 &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_PORT_OFF] == 1 &&
           KmdLogCount(Mark, "the dp target is not reported") == 1,
           "dpaux caps port off: status 0x%08lx calls %ld seen 0x%lx count %ld logs %lu", (ULONG)St,
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS], Dp->AuxiReasonSeen,
           Dp->AuxiReasonCount[RKG_DP_AUXI_PORT_OFF], KmdLogCount(Mark, "the dp target is not reported"));
    St = RkgDpAuxiQueryDPCaps(Ctx, &Caps);
    KCHECK(St == STATUS_NOT_SUPPORTED && Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS] == 2 &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_PORT_OFF] == 2 &&
           KmdLogCount(Mark, "the dp target is not reported") == 1,
           "dpaux caps port off repeated: status 0x%08lx calls %ld count %ld logs %lu", (ULONG)St,
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS], Dp->AuxiReasonCount[RKG_DP_AUXI_PORT_OFF],
           KmdLogCount(Mark, "the dp target is not reported"));
    Disp->PortMask |= RKG_DISP_TGT_BIT_DP;

    // entering with a bad context never counts; null args are counted under ARGS
    St = RkgDpAuxiQueryDPCaps(NULL, &Caps);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS] == 2,
           "dpaux null context: status 0x%08lx calls %ld", (ULONG)St, Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS]);
    {
      PRKG_DISP Save = Dev->Disp;
      Dev->Disp = NULL;
      St = RkgDpAuxiQueryDPCaps(Ctx, &Caps);
      Dev->Disp = Save;
      KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS] == 2,
             "dpaux null disp context: status 0x%08lx calls %ld", (ULONG)St,
             Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS]);
    }
    Mark = KmdLogMark();
    St = RkgDpAuxiQueryDPCaps(Ctx, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS] == 3 &&
           (Dp->AuxiReasonSeen & (1L << RKG_DP_AUXI_ARGS)) != 0 &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS] == 1 &&
           KmdLogCount(Mark, "the argument structure is null") == 1,
           "dpaux caps null args: status 0x%08lx calls %ld args %ld log %lu", (ULONG)St,
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS], Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS],
           KmdLogCount(Mark, "the argument structure is null"));

    // QueryDPCaps success
    RtlZeroMemory(&Caps, sizeof(Caps));
    St = RkgDpAuxiQueryDPCaps(Ctx, &Caps);
    KCHECK(St == STATUS_SUCCESS && Caps.NumRootPorts == 1u && Caps.DPVersionMajor == 1u &&
           Caps.DPVersionMinor == 4u && Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS] == 4,
           "dpaux caps: status 0x%08lx ports %u ver %u.%u calls %ld", (ULONG)St, Caps.NumRootPorts,
           (ULONG)Caps.DPVersionMajor, (ULONG)Caps.DPVersionMinor, Dp->AuxiCalls[RKG_DP_AUXI_CALL_CAPS]);

    // GetDPAddress: success zeroes fields, wrong target is rejected, null args counted
    RtlZeroMemory(&Addr, sizeof(Addr));
    Addr.TargetId = RKG_DISP_TGT_DP;
    Addr.DPNativeError = 0xAAu;
    Addr.RootPortIndex = 0xBBu;
    Addr.NumLinks = 0xCCu;
    memset(Addr.RelAddress, 0xDD, sizeof(Addr.RelAddress));
    St = RkgDpAuxiGetDPAddress(Ctx, &Addr);
    KCHECK(St == STATUS_SUCCESS && Addr.DPNativeError == 0u && Addr.RootPortIndex == 0u &&
           Addr.NumLinks == 0u && Addr.RelAddress[0] == 0u && Addr.RelAddress[14] == 0u &&
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_ADDR] == 1,
           "dpaux address: status 0x%08lx err %u root %u links %u rel0 %u calls %ld", (ULONG)St,
           Addr.DPNativeError, Addr.RootPortIndex, (ULONG)Addr.NumLinks, (ULONG)Addr.RelAddress[0],
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_ADDR]);
    Addr.TargetId = 0u;
    Addr.DPNativeError = 0xAAu;
    Mark = KmdLogMark();
    St = RkgDpAuxiGetDPAddress(Ctx, &Addr);
    KCHECK(St == STATUS_INVALID_PARAMETER && Addr.DPNativeError == 0xAAu &&
           (Dp->AuxiReasonSeen & (1L << RKG_DP_AUXI_NO_TARGET)) != 0 &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_NO_TARGET] == 1 &&
           KmdLogCount(Mark, "is not the dp target") == 1,
           "dpaux address wrong target: status 0x%08lx err 0x%x no-target %ld log %lu", (ULONG)St,
           Addr.DPNativeError, Dp->AuxiReasonCount[RKG_DP_AUXI_NO_TARGET], KmdLogCount(Mark, "is not the dp target"));
    St = RkgDpAuxiGetDPAddress(Ctx, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS] == 2,
           "dpaux address null args: status 0x%08lx args %ld", (ULONG)St, Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS]);

    // AuxIoTransmission: native DPCD read, cached DPCD read, cached miss -> AUX
    RtlZeroMemory(&Aux, sizeof(Aux));
    Aux.Write = 0u;
    Aux.CanUseCachedData = 0u;
    Aux.RootPortIndex = 0u;
    Aux.DPCDAddress = 0x100u;
    Aux.NumBytesRequested = 4u;
    memset(Aux.Data, 0xEE, 4u);
    g_DpAuxCmdCount = 0u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_SUCCESS && Aux.Data[0] == 0x40u && Aux.Data[1] == 0x41u &&
           Aux.Data[2] == 0x42u && Aux.Data[3] == 0x43u && Aux.NumBytesDone == 4u &&
           Aux.DPNativeError == 0u && g_DpAuxCmdCount == 1u &&
           g_DpAuxReq == RKG_DP_AUX_NATIVE_READ && g_DpAuxAddr == 0x100u &&
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_AUX] == 1,
           "dpaux aux read: status 0x%08lx data %02x %02x %02x %02x done %u err %u cmds %lu req 0x%lx addr 0x%lx calls %ld",
           (ULONG)St, (ULONG)Aux.Data[0], (ULONG)Aux.Data[1], (ULONG)Aux.Data[2], (ULONG)Aux.Data[3],
           (ULONG)Aux.NumBytesDone, Aux.DPNativeError, g_DpAuxCmdCount, g_DpAuxReq, g_DpAuxAddr,
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_AUX]);

    Dp->CapsValid = TRUE;
    for (ULONG i = 0; i < 16u; i++) {
      Dp->Dpcd[i] = (UCHAR)(0x80u + i);
    }
    RtlZeroMemory(&Aux, sizeof(Aux));
    Aux.Write = 0u;
    Aux.CanUseCachedData = 1u;
    Aux.DPCDAddress = 0u;
    Aux.NumBytesRequested = 4u;
    g_DpAuxCmdCount = 0u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_SUCCESS && Aux.NumBytesDone == 4u && Aux.Data[0] == 0x80u &&
           Aux.Data[3] == 0x83u && g_DpAuxCmdCount == 0u,
           "dpaux aux cached: status 0x%08lx data %02x %02x %02x %02x cmds %lu", (ULONG)St,
           (ULONG)Aux.Data[0], (ULONG)Aux.Data[1], (ULONG)Aux.Data[2], (ULONG)Aux.Data[3], g_DpAuxCmdCount);
    RtlZeroMemory(&Aux, sizeof(Aux));
    Aux.Write = 0u;
    Aux.CanUseCachedData = 1u;
    Aux.DPCDAddress = 0x120u;
    Aux.NumBytesRequested = 2u;
    g_DpAuxCmdCount = 0u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_SUCCESS && Aux.Data[0] == 0x60u && Aux.Data[1] == 0x61u &&
           g_DpAuxCmdCount == 1u && g_DpAuxAddr == 0x120u,
           "dpaux aux cache miss: status 0x%08lx data %02x %02x cmds %lu", (ULONG)St,
           (ULONG)Aux.Data[0], (ULONG)Aux.Data[1], g_DpAuxCmdCount);

    // Aux rejections and counted reasons
    RtlZeroMemory(&Aux, sizeof(Aux));
    Aux.Write = 1u;
    Aux.DPCDAddress = 0u;
    Aux.NumBytesRequested = 1u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_ACCESS_DENIED && Aux.DPNativeError == 0u && Aux.NumBytesDone == 0u &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_WRITE] == 1,
           "dpaux aux write rejected: status 0x%08lx write reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_WRITE]);
    RtlZeroMemory(&Aux, sizeof(Aux));
    Aux.RootPortIndex = 1u;
    Aux.DPCDAddress = 0u;
    Aux.NumBytesRequested = 1u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_ROOTPORT] == 1,
           "dpaux aux rootport rejected: status 0x%08lx root reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_ROOTPORT]);
    RtlZeroMemory(&Aux, sizeof(Aux));
    Aux.DPCDAddress = 0x100u;
    Aux.NumBytesRequested = 0u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_LENGTH] == 1,
           "dpaux aux length 0: status 0x%08lx length reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_LENGTH]);
    Aux.NumBytesRequested = 17u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_LENGTH] == 2,
           "dpaux aux length 17: status 0x%08lx length reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_LENGTH]);
    Aux.DPCDAddress = 0xFFFFFu;
    Aux.NumBytesRequested = 2u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_ADDRESS] == 1,
           "dpaux aux address range: status 0x%08lx address reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_ADDRESS]);
    St = RkgDpAuxiAuxIoTransmission(Ctx, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS] == 3,
           "dpaux aux null args: status 0x%08lx args %ld", (ULONG)St, Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS]);

    // ready failures: not connected and powered/phy off
    RtlZeroMemory(&Aux, sizeof(Aux));
    Aux.DPCDAddress = 0x100u;
    Aux.NumBytesRequested = 4u;
    Disp->Tgt[RKG_DISP_TGT_DP].Connected = 0;
    g_DpAuxCmdCount = 0u;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_DEVICE_NOT_CONNECTED && Aux.NumBytesDone == 0u && g_DpAuxCmdCount == 0u &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_NOT_CONNECTED] == 1,
           "dpaux aux not connected: status 0x%08lx cmds %lu reason %ld", (ULONG)St, g_DpAuxCmdCount,
           Dp->AuxiReasonCount[RKG_DP_AUXI_NOT_CONNECTED]);
    Disp->Tgt[RKG_DISP_TGT_DP].Connected = 1;
    Dp->Powered = FALSE;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_DEVICE_POWERED_OFF && Dp->AuxiReasonCount[RKG_DP_AUXI_POWERED_OFF] == 1,
           "dpaux aux powered off: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_POWERED_OFF]);
    Dp->Powered = TRUE;
    Dp->PhyOn = FALSE;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_DEVICE_POWERED_OFF && Dp->AuxiReasonCount[RKG_DP_AUXI_POWERED_OFF] == 2,
           "dpaux aux phy off: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_POWERED_OFF]);
    Dp->PhyOn = TRUE;

    // transfer failures: NACK and timeout map to protocol error with native error and counted reason
    g_DpAuxMode = DP_AUX_MODE_NACK;
    Mark = KmdLogMark();
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_DEVICE_PROTOCOL_ERROR && Aux.DPNativeError != 0u && Aux.NumBytesDone == 0u &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_XFER] == 1 &&
           KmdLogCount(Mark, "aux io failed") == 1,
           "dpaux aux nack: status 0x%08lx native 0x%x reason %ld log %lu", (ULONG)St, Aux.DPNativeError,
           Dp->AuxiReasonCount[RKG_DP_AUXI_XFER], KmdLogCount(Mark, "aux io failed"));
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_DEVICE_PROTOCOL_ERROR && Dp->AuxiReasonCount[RKG_DP_AUXI_XFER] == 2 &&
           KmdLogCount(Mark, "aux io failed") == 1,
           "dpaux aux nack repeated: status 0x%08lx reason %ld log %lu", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_XFER], KmdLogCount(Mark, "aux io failed"));
    g_DpAuxMode = DP_AUX_MODE_TIMEOUT;
    St = RkgDpAuxiAuxIoTransmission(Ctx, &Aux);
    KCHECK(St == STATUS_DEVICE_PROTOCOL_ERROR && Aux.DPNativeError != 0u &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_XFER] == 3,
           "dpaux aux timeout: status 0x%08lx native 0x%x reason %ld", (ULONG)St, Aux.DPNativeError,
           Dp->AuxiReasonCount[RKG_DP_AUXI_XFER]);
    g_DpAuxMode = DP_AUX_MODE_OK;

    // I2cIoTransmission: cached E-DDC read, rejections, non-cached plan via AUX
    Dp->EdidLen = 128u;
    for (ULONG i = 0; i < 32u; i++) {
      Dp->Edid[i] = (UCHAR)(0x20u + i);
    }
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.EDDCMode = 1u;
    I2c.A.CanUseCachedData = 1u;
    I2c.A.I2CAddress = RKG_DP_I2C_EDDC_A0;
    I2c.A.BytesToRead = 8u;
    I2c.A.BufferSizeSupplied = 8u;
    g_DpAuxCmdCount = 0u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_SUCCESS && I2c.A.BytesRead == 8u && I2c.A.BytesWritten == 0u &&
           I2c.A.Data[0] == 0x20u && I2c.A.Data[7] == 0x27u && g_DpAuxCmdCount == 0u &&
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_I2C] == 1,
           "dpaux i2c cached edid: status 0x%08lx read %u written %u data %02x %02x cmds %lu calls %ld",
           (ULONG)St, I2c.A.BytesRead, I2c.A.BytesWritten, (ULONG)I2c.A.Data[0], (ULONG)I2c.A.Data[7],
           g_DpAuxCmdCount, Dp->AuxiCalls[RKG_DP_AUXI_CALL_I2C]);

    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.RootPortIndex = 1u;
    I2c.A.Read = 1u;
    I2c.A.BufferSizeSupplied = 1u;
    I2c.A.BytesToRead = 1u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_ROOTPORT] == 2,
           "dpaux i2c rootport: status 0x%08lx reason %ld", (ULONG)St, Dp->AuxiReasonCount[RKG_DP_AUXI_ROOTPORT]);
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.I2CAddress = 0x6Fu;
    I2c.A.BufferSizeSupplied = 1u;
    I2c.A.BytesToRead = 1u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_I2C_ADDRESS] == 1,
           "dpaux i2c odd address: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_I2C_ADDRESS]);
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.EDDCMode = 1u;
    I2c.A.I2CAddress = 0x50u;
    I2c.A.BufferSizeSupplied = 1u;
    I2c.A.BytesToRead = 1u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_EDDC_ADDRESS] == 1,
           "dpaux i2c eddc address: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_EDDC_ADDRESS]);
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Write = 1u;
    I2c.A.I2CAddress = 0x50u;
    I2c.A.BufferSizeSupplied = 1u;
    I2c.A.BytesToWrite = 1u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_ACCESS_DENIED && Dp->AuxiReasonCount[RKG_DP_AUXI_MCCS] == 1,
           "dpaux i2c write non-mccs: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_MCCS]);
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.I2CAddress = 0x6Eu;
    I2c.A.BufferSizeSupplied = 0u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_NOOP] == 1,
           "dpaux i2c noop: status 0x%08lx reason %ld", (ULONG)St, Dp->AuxiReasonCount[RKG_DP_AUXI_NOOP]);
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.I2CAddress = 0x6Eu;
    I2c.A.BufferSizeSupplied = 2u;
    I2c.A.BytesToRead = 4u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_BUFFER] == 1,
           "dpaux i2c small buffer: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_BUFFER]);
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.I2CAddress = 0x6Eu;
    I2c.A.BufferSizeSupplied = 129u;
    I2c.A.BytesToRead = 1u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_BUFFER] == 2,
           "dpaux i2c big buffer: status 0x%08lx reason %ld", (ULONG)St, Dp->AuxiReasonCount[RKG_DP_AUXI_BUFFER]);
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.I2CAddress = 0x6Eu;
    I2c.A.OffsetSizeInBytes = 5u;
    I2c.A.BufferSizeSupplied = 1u;
    I2c.A.BytesToRead = 1u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_OFFSET] == 1,
           "dpaux i2c offset size: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_OFFSET]);
    St = RkgDpAuxiI2cIoTransmission(Ctx, NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER && Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS] == 4,
           "dpaux i2c null args: status 0x%08lx args %ld", (ULONG)St, Dp->AuxiReasonCount[RKG_DP_AUXI_ARGS]);

    // non-cached E-DDC read through AUX: segment/word offset writes then 8 byte read
    DpAuxReset();
    g_DpAuxMode = DP_AUX_MODE_OK;
    g_DpAuxBase = 0u;
    for (ULONG i = 0; i < 0x100u; i++) {
      g_DpAuxMem[i] = (UCHAR)(0x90u + (i & 0x3Fu));
    }
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.EDDCMode = 1u;
    I2c.A.CanUseCachedData = 0u;
    I2c.A.I2CAddress = RKG_DP_I2C_EDDC_A0;
    I2c.A.SegmentPointer = 0u;
    I2c.A.WordOffset = 0x10u;
    I2c.A.BufferSizeSupplied = 8u;
    I2c.A.BytesToRead = 8u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_SUCCESS && I2c.A.BytesRead == 8u && I2c.A.BytesWritten == 1u &&
           I2c.A.Data[0] == 0xA0u && I2c.A.Data[1] == 0xA1u && I2c.A.Data[7] == 0xA7u &&
           g_DpAuxCmdCount >= 3u,
           "dpaux i2c eddc read aux: status 0x%08lx read %u written %u data %02x %02x %02x cmds %lu",
           (ULONG)St, I2c.A.BytesRead, I2c.A.BytesWritten, (ULONG)I2c.A.Data[0], (ULONG)I2c.A.Data[1],
           (ULONG)I2c.A.Data[7], g_DpAuxCmdCount);

    // non-cached MCCS write: offset + payload go out as AUX I2C writes
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Write = 1u;
    I2c.A.I2CAddress = RKG_DP_I2C_MCCS;
    I2c.A.OffsetSizeInBytes = 1u;
    I2c.A.Offset = 0x51u;
    I2c.A.BytesToWrite = 2u;
    I2c.A.BufferSizeSupplied = 2u;
    I2c.A.Data[0] = 0x10u;
    I2c.A.Data[1] = 0x20u;
    g_DpAuxCmdCount = 0u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_SUCCESS && I2c.A.BytesWritten == 3u && I2c.A.BytesRead == 0u &&
           g_DpAuxCmdCount >= 2u && g_DpAuxWriteLen == 3u &&
           g_DpAuxWrite[0] == 0x51u && g_DpAuxWrite[1] == 0x10u && g_DpAuxWrite[2] == 0x20u,
           "dpaux i2c mccs write: status 0x%08lx written %u cmds %lu lastlen %lu data %02x %02x %02x",
           (ULONG)St, I2c.A.BytesWritten, g_DpAuxCmdCount, g_DpAuxWriteLen,
           (ULONG)g_DpAuxWrite[0], (ULONG)g_DpAuxWrite[1], (ULONG)g_DpAuxWrite[2]);

    // I2C transfer failure via NACK
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Write = 1u;
    I2c.A.I2CAddress = RKG_DP_I2C_MCCS;
    I2c.A.OffsetSizeInBytes = 1u;
    I2c.A.BytesToWrite = 1u;
    I2c.A.BufferSizeSupplied = 1u;
    I2c.A.Data[0] = 0x33u;
    g_DpAuxMode = DP_AUX_MODE_NACK;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_DEVICE_PROTOCOL_ERROR && I2c.A.DPNativeError != 0u &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_XFER] == 4,
           "dpaux i2c nack: status 0x%08lx native 0x%x reason %ld", (ULONG)St, I2c.A.DPNativeError,
           Dp->AuxiReasonCount[RKG_DP_AUXI_XFER]);
    g_DpAuxMode = DP_AUX_MODE_OK;

    // I2C ready failure: target not connected
    Disp->Tgt[RKG_DISP_TGT_DP].Connected = 0;
    RtlZeroMemory(&I2c, sizeof(I2c));
    I2c.A.Read = 1u;
    I2c.A.I2CAddress = 0x6Eu;
    I2c.A.BufferSizeSupplied = 1u;
    I2c.A.BytesToRead = 1u;
    St = RkgDpAuxiI2cIoTransmission(Ctx, &I2c.A);
    KCHECK(St == STATUS_DEVICE_NOT_CONNECTED && Dp->AuxiReasonCount[RKG_DP_AUXI_NOT_CONNECTED] == 2,
           "dpaux i2c not connected: status 0x%08lx reason %ld", (ULONG)St,
           Dp->AuxiReasonCount[RKG_DP_AUXI_NOT_CONNECTED]);
    Disp->Tgt[RKG_DISP_TGT_DP].Connected = 1;

    // SbmTransmission always NOT_SUPPORTED, clears outputs, counts SBM and SIDEBAND once
    RtlZeroMemory(&Sbm, sizeof(Sbm));
    Sbm.A.RootPortIndex = 0u;
    Sbm.A.RequestLength = 4u;
    Sbm.A.MaxReplyLength = 8u;
    Sbm.A.DPNativeError = 0xAAu;
    Sbm.A.ActualReplyLength = 0xBBu;
    C0 = Dp->AuxiCalls[RKG_DP_AUXI_CALL_SBM];
    Mark = KmdLogMark();
    St = RkgDpAuxiSbmTransmission(Ctx, &Sbm.A);
    KCHECK(St == STATUS_NOT_SUPPORTED && Sbm.A.DPNativeError == 0u && Sbm.A.ActualReplyLength == 0u &&
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_SBM] == C0 + 1 &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_SIDEBAND] == 1 &&
           KmdLogCount(Mark, "DP0 is single-stream only, sideband messages are not sent") == 1,
           "dpaux sbm: status 0x%08lx err 0x%x actual 0x%x calls %ld sideband %ld log %lu", (ULONG)St,
           Sbm.A.DPNativeError, Sbm.A.ActualReplyLength, Dp->AuxiCalls[RKG_DP_AUXI_CALL_SBM],
           Dp->AuxiReasonCount[RKG_DP_AUXI_SIDEBAND],
           KmdLogCount(Mark, "DP0 is single-stream only"));
    St = RkgDpAuxiSbmTransmission(Ctx, &Sbm.A);
    KCHECK(St == STATUS_NOT_SUPPORTED && Dp->AuxiCalls[RKG_DP_AUXI_CALL_SBM] == C0 + 2 &&
           Dp->AuxiReasonCount[RKG_DP_AUXI_SIDEBAND] == 2 &&
           KmdLogCount(Mark, "DP0 is single-stream only") == 1,
           "dpaux sbm repeated: status 0x%08lx calls %ld sideband %ld log %lu", (ULONG)St,
           Dp->AuxiCalls[RKG_DP_AUXI_CALL_SBM], Dp->AuxiReasonCount[RKG_DP_AUXI_SIDEBAND],
           KmdLogCount(Mark, "DP0 is single-stream only"));
    St = RkgDpAuxiSbmTransmission(Ctx, NULL);
    KCHECK(St == STATUS_NOT_SUPPORTED && Dp->AuxiCalls[RKG_DP_AUXI_CALL_SBM] == C0 + 3,
           "dpaux sbm null args: status 0x%08lx calls %ld", (ULONG)St, Dp->AuxiCalls[RKG_DP_AUXI_CALL_SBM]);

    // all five entry points reject a null adapter context
    St = RkgDpAuxiGetDPAddress(NULL, &Addr);
    KCHECK(St == STATUS_INVALID_PARAMETER, "dpaux address null context: status 0x%08lx", (ULONG)St);
    St = RkgDpAuxiAuxIoTransmission(NULL, &Aux);
    KCHECK(St == STATUS_INVALID_PARAMETER, "dpaux aux null context: status 0x%08lx", (ULONG)St);
    St = RkgDpAuxiI2cIoTransmission(NULL, &I2c.A);
    KCHECK(St == STATUS_INVALID_PARAMETER, "dpaux i2c null context: status 0x%08lx", (ULONG)St);
    St = RkgDpAuxiSbmTransmission(NULL, &Sbm.A);
    KCHECK(St == STATUS_INVALID_PARAMETER, "dpaux sbm null context: status 0x%08lx", (ULONG)St);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 10. DP connector binding (dispout_dpconn.c): start failure, manual bound interface, unbind -----------
static ULONG g_ExtDpConnQueryCalls;
static NTSTATUS g_ExtDpConnQueryRet;
static ULONG g_ExtDpConnPhyOnCalls;
static ULONG g_ExtDpConnPhyOffCalls;
static NTSTATUS g_ExtDpConnPhyRet;
static ULONG g_ExtDpConnRateCalls;
static ULONG g_ExtDpConnRateMbps;
static ULONG g_ExtDpConnRateLanes;
static ULONG g_ExtDpConnRateSsc;
static ULONG g_ExtDpConnVoltCalls;
static ULONG g_ExtDpConnVoltLanes;
static UCHAR g_ExtDpConnSwing[4];
static UCHAR g_ExtDpConnPreEmph[4];
static ULONG g_ExtDpConnUnregCalls;
static ULONG g_ExtDpConnDerefCalls;
static ULONG g_ExtDpConnUnregCbCtx;
static PVOID g_ExtDpConnLastContext;

static NTSTATUS ExtDpConnQueryState(PVOID Context, RK3588USBC_DP_STATE *State)
{
  g_ExtDpConnLastContext = Context;
  g_ExtDpConnQueryCalls++;
  if (NT_SUCCESS(g_ExtDpConnQueryRet)) {
    State->Available = 1u;
    State->Attached = 1u;
    State->Orientation = USBC_ORIENTATION_FLIP;
    State->HpdHigh = 1u;
    State->HpdSeq = 42u;
    State->IrqHpdSeq = 7u;
    State->DpLanes = 4u;
  }
  return g_ExtDpConnQueryRet;
}

static NTSTATUS ExtDpConnRegEvent(PVOID Context, RK3588USBC_DP_EVENT_CALLBACK *Callback, PVOID CallbackContext)
{
  UNREFERENCED_PARAMETER(Callback);
  UNREFERENCED_PARAMETER(CallbackContext);
  g_ExtDpConnLastContext = Context;
  return STATUS_SUCCESS;
}

static VOID ExtDpConnUnregEvent(PVOID Context, PVOID CallbackContext)
{
  g_ExtDpConnLastContext = Context;
  g_ExtDpConnUnregCalls++;
  g_ExtDpConnUnregCbCtx = (ULONG)(ULONG_PTR)CallbackContext;
}

static NTSTATUS ExtDpConnPhyPowerOn(PVOID Context)
{
  g_ExtDpConnLastContext = Context;
  g_ExtDpConnPhyOnCalls++;
  return g_ExtDpConnPhyRet;
}

static NTSTATUS ExtDpConnPhyPowerOff(PVOID Context)
{
  g_ExtDpConnLastContext = Context;
  g_ExtDpConnPhyOffCalls++;
  return g_ExtDpConnPhyRet;
}

static NTSTATUS ExtDpConnPhySetRate(PVOID Context, ULONG RateMbps, ULONG Lanes, ULONG Ssc)
{
  g_ExtDpConnLastContext = Context;
  g_ExtDpConnRateCalls++;
  g_ExtDpConnRateMbps = RateMbps;
  g_ExtDpConnRateLanes = Lanes;
  g_ExtDpConnRateSsc = Ssc;
  return g_ExtDpConnPhyRet;
}

static NTSTATUS ExtDpConnPhySetVoltages(PVOID Context, ULONG Lanes, const UCHAR *Swing, const UCHAR *PreEmphasis)
{
  g_ExtDpConnLastContext = Context;
  g_ExtDpConnVoltCalls++;
  g_ExtDpConnVoltLanes = Lanes;
  for (ULONG i = 0; i < 4u; i++) {
    g_ExtDpConnSwing[i] = Swing[i];
    g_ExtDpConnPreEmph[i] = PreEmphasis[i];
  }
  return g_ExtDpConnPhyRet;
}

static VOID ExtDpConnDeref(PVOID Context)
{
  g_ExtDpConnLastContext = Context;
  g_ExtDpConnDerefCalls++;
}

// 假的 PHY 接口表（RKG_DP_PHY_OPS）：TestDpConn 第 4 段手搭绑定状态与用例 dispext-dpconn-phy-ops 用。三个操作各自计数，
// Power 另记 On；都回成功，不碰 Conn。
static ULONG g_ExtFakePhyPowerCalls;
static BOOLEAN g_ExtFakePhyPowerOn;
static ULONG g_ExtFakePhyRateCalls;
static ULONG g_ExtFakePhyVoltCalls;

static NTSTATUS ExtFakePhyPower(RKG_DPCONN *Conn, BOOLEAN On)
{
  UNREFERENCED_PARAMETER(Conn);
  g_ExtFakePhyPowerCalls++;
  g_ExtFakePhyPowerOn = On;
  return STATUS_SUCCESS;
}

static NTSTATUS ExtFakePhySetRate(RKG_DPCONN *Conn, ULONG RateMbps, ULONG Lanes, ULONG Ssc)
{
  UNREFERENCED_PARAMETER(Conn);
  UNREFERENCED_PARAMETER(RateMbps);
  UNREFERENCED_PARAMETER(Lanes);
  UNREFERENCED_PARAMETER(Ssc);
  g_ExtFakePhyRateCalls++;
  return STATUS_SUCCESS;
}

static NTSTATUS ExtFakePhySetVoltages(RKG_DPCONN *Conn, ULONG Lanes, const UCHAR *Swing, const UCHAR *PreEmphasis)
{
  UNREFERENCED_PARAMETER(Conn);
  UNREFERENCED_PARAMETER(Lanes);
  UNREFERENCED_PARAMETER(Swing);
  UNREFERENCED_PARAMETER(PreEmphasis);
  g_ExtFakePhyVoltCalls++;
  return STATUS_SUCCESS;
}

static const RKG_DP_PHY_OPS ExtFakePhyOps = { ExtFakePhyPower, ExtFakePhySetRate, ExtFakePhySetVoltages };

static VOID TestDpConn(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-dpconn-query-phy-unbind");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DP *Dp = &Disp->DpTgt.Dp;
    RKG_DPCONN Conn;
    DRIVER_OBJECT Driver;
    KEVENT Wake;
    RK3588USBC_DP_STATE State;
    RK3588USBC_DP_INTERFACE Iface;
    LARGE_INTEGER ZeroTimeout;
    NTSTATUS St;
    ULONG Mark;

    // 1. Start fails when the host stub refuses PnP notification registration
    RtlZeroMemory(&Driver, sizeof(Driver));
    KeInitializeEvent(&Wake, NotificationEvent, TRUE);
    Mark = KmdLogMark();
    St = RkgDpConnStart(&Conn, &Driver, &Wake, Dp);
    KCHECK(St == STATUS_NOT_SUPPORTED && Conn.Started == FALSE && Conn.InterfaceNotify == NULL &&
           Conn.DriverObject == &Driver && Conn.WakeEvent == &Wake && Conn.Dp == Dp &&
           KmdLogFind(Mark, "disp.dpconn: start failed: register interface notification") != NULL,
           "dpconn start failure: status 0x%08lx started %u notify %p log %u", (ULONG)St, Conn.Started,
           Conn.InterfaceNotify, KmdLogFind(Mark, "start failed: register interface notification") != NULL);
    RkgDpConnStop(&Conn);
    KCHECK(Conn.Started == FALSE && Conn.Binds == 0u && Conn.Unbinds == 0u,
           "dpconn stop after failed start: started %u binds %lu unbinds %lu", Conn.Started, Conn.Binds,
           Conn.Unbinds);

    // 2. manually publish a usable interface and exercise QueryState / PhyPower / rate / voltages
    RtlZeroMemory(&Iface, sizeof(Iface));
    RtlZeroMemory(&Conn, sizeof(Conn));
    RtlZeroMemory(&State, sizeof(State));
    ExInitializeFastMutex(&Conn.Lock);
    ExInitializeRundownProtection(&Conn.Rundown);
    KeInitializeEvent(&Conn.UnbindDone, NotificationEvent, TRUE);
    Iface.Header.Size = (USHORT)sizeof(Iface);
    Iface.Header.Version = (USHORT)RK3588USBC_DP_INTERFACE_VERSION;
    Iface.Header.Context = (PVOID)(ULONG_PTR)0x1234u;
    Iface.Header.InterfaceDereference = ExtDpConnDeref;
    Iface.RegisterEvent = ExtDpConnRegEvent;
    Iface.UnregisterEvent = ExtDpConnUnregEvent;
    Iface.QueryState = ExtDpConnQueryState;
    Iface.DpPhyPowerOn = ExtDpConnPhyPowerOn;
    Iface.DpPhyPowerOff = ExtDpConnPhyPowerOff;
    Iface.DpPhySetRate = ExtDpConnPhySetRate;
    Iface.DpPhySetVoltages = ExtDpConnPhySetVoltages;
    Conn.Interface = Iface;
    Conn.DriverObject = &Driver;
    Conn.WakeEvent = &Wake;
    Conn.Dp = Dp;
    Conn.Started = TRUE;
    Conn.Bound = TRUE;
    Conn.Binding = TRUE;
    Conn.BindSeq = 7u;
    g_ExtDpConnQueryCalls = 0u;
    g_ExtDpConnQueryRet = STATUS_SUCCESS;
    g_ExtDpConnPhyOnCalls = 0u;
    g_ExtDpConnPhyOffCalls = 0u;
    g_ExtDpConnPhyRet = STATUS_SUCCESS;
    g_ExtDpConnRateCalls = 0u;
    g_ExtDpConnVoltCalls = 0u;
    g_ExtDpConnUnregCalls = 0u;
    g_ExtDpConnDerefCalls = 0u;
    g_ExtDpConnLastContext = NULL;

    RtlFillMemory(&State, sizeof(State), 0xEE);
    RkgDpConnQueryState(&Conn, &State);
    KCHECK(State.Size == (uint32_t)sizeof(State) && State.Version == RK3588USBC_DP_STATE_VERSION &&
           State.Available == 1u && State.Attached == 1u && State.Orientation == USBC_ORIENTATION_FLIP &&
           State.HpdHigh == 1u && State.HpdSeq == 42u && State.IrqHpdSeq == 7u && State.DpLanes == 4u &&
           g_ExtDpConnQueryCalls == 1u && g_ExtDpConnLastContext == (PVOID)(ULONG_PTR)0x1234u &&
           Conn.Rundown.Count == 0u,
           "dpconn query state: size %u ver %u avail %u att %u ori %u hpd %u seq %u irq %u lanes %u calls %lu ctx %p rundown 0x%llx",
           State.Size, State.Version, State.Available, State.Attached, State.Orientation, State.HpdHigh,
           State.HpdSeq, State.IrqHpdSeq, State.DpLanes, g_ExtDpConnQueryCalls, g_ExtDpConnLastContext,
           (ULONGLONG)Conn.Rundown.Count);

    g_ExtDpConnQueryRet = STATUS_UNSUCCESSFUL;
    RtlFillMemory(&State, sizeof(State), 0xEE);
    RkgDpConnQueryState(&Conn, &State);
    KCHECK(State.Size == (uint32_t)sizeof(State) && State.Version == RK3588USBC_DP_STATE_VERSION &&
           State.Available == 0u && State.Attached == 0u && State.HpdSeq == 0u &&
           g_ExtDpConnQueryCalls == 2u,
           "dpconn query state failure: size %u ver %u avail %u att %u seq %u calls %lu", State.Size,
           State.Version, State.Available, State.Attached, State.HpdSeq, g_ExtDpConnQueryCalls);
    g_ExtDpConnQueryRet = STATUS_SUCCESS;

    St = RkgDpConnPhyPower(&Conn, TRUE);
    KCHECK(St == STATUS_SUCCESS && g_ExtDpConnPhyOnCalls == 1u && g_ExtDpConnPhyOffCalls == 0u &&
           g_ExtDpConnLastContext == (PVOID)(ULONG_PTR)0x1234u && Conn.Rundown.Count == 0u,
           "dpconn phy power on: status 0x%08lx on %lu off %lu ctx %p", (ULONG)St, g_ExtDpConnPhyOnCalls,
           g_ExtDpConnPhyOffCalls, g_ExtDpConnLastContext);
    St = RkgDpConnPhyPower(&Conn, FALSE);
    KCHECK(St == STATUS_SUCCESS && g_ExtDpConnPhyOnCalls == 1u && g_ExtDpConnPhyOffCalls == 1u,
           "dpconn phy power off: status 0x%08lx on %lu off %lu", (ULONG)St, g_ExtDpConnPhyOnCalls,
           g_ExtDpConnPhyOffCalls);
    g_ExtDpConnPhyRet = STATUS_IO_TIMEOUT;
    St = RkgDpConnPhyPower(&Conn, TRUE);
    KCHECK(St == STATUS_IO_TIMEOUT && g_ExtDpConnPhyOnCalls == 2u,
           "dpconn phy power failure propagated: status 0x%08lx calls %lu", (ULONG)St, g_ExtDpConnPhyOnCalls);
    g_ExtDpConnPhyRet = STATUS_SUCCESS;

    St = RkgDpConnPhySetRate(&Conn, 5400u, 4u, 54u);
    KCHECK(St == STATUS_SUCCESS && g_ExtDpConnRateCalls == 1u && g_ExtDpConnRateMbps == 5400u &&
           g_ExtDpConnRateLanes == 4u && g_ExtDpConnRateSsc == 54u && Conn.Rundown.Count == 0u,
           "dpconn phy rate: status 0x%08lx calls %lu rate %lu lanes %lu ssc %lu", (ULONG)St,
           g_ExtDpConnRateCalls, g_ExtDpConnRateMbps, g_ExtDpConnRateLanes, g_ExtDpConnRateSsc);
    {
      const UCHAR Swing[4] = { 1u, 2u, 3u, 0u };
      const UCHAR Pre[4] = { 0u, 1u, 0u, 2u };

      St = RkgDpConnPhySetVoltages(&Conn, 4u, Swing, Pre);
      KCHECK(St == STATUS_SUCCESS && g_ExtDpConnVoltCalls == 1u && g_ExtDpConnVoltLanes == 4u &&
             memcmp(g_ExtDpConnSwing, Swing, 4u) == 0 && memcmp(g_ExtDpConnPreEmph, Pre, 4u) == 0 &&
             Conn.Rundown.Count == 0u,
             "dpconn phy voltages: status 0x%08lx calls %lu lanes %lu swing %u %u %u %u", (ULONG)St,
             g_ExtDpConnVoltCalls, g_ExtDpConnVoltLanes, (ULONG)g_ExtDpConnSwing[0],
             (ULONG)g_ExtDpConnSwing[1], (ULONG)g_ExtDpConnSwing[2], (ULONG)g_ExtDpConnSwing[3]);
    }

    // 3. unbound or null state: zeroed state packet, NOT_READY phy calls, no callbacks
    {
      ULONG Q0 = g_ExtDpConnQueryCalls;
      ULONG P0 = g_ExtDpConnPhyOnCalls + g_ExtDpConnPhyOffCalls;
      ULONG R0 = g_ExtDpConnRateCalls;
      ULONG V0 = g_ExtDpConnVoltCalls;
      const UCHAR One[4] = { 0u, 0u, 0u, 0u };

      Conn.Bound = FALSE;
      RtlFillMemory(&State, sizeof(State), 0xEE);
      RkgDpConnQueryState(&Conn, &State);
      KCHECK(State.Size == (uint32_t)sizeof(State) && State.Version == RK3588USBC_DP_STATE_VERSION &&
             State.Available == 0u && State.HpdSeq == 0u && g_ExtDpConnQueryCalls == Q0,
             "dpconn query unbound: size %u ver %u avail %u calls %lu", State.Size, State.Version,
             State.Available, g_ExtDpConnQueryCalls);
      St = RkgDpConnPhyPower(&Conn, TRUE);
      KCHECK(St == STATUS_DEVICE_NOT_READY && g_ExtDpConnPhyOnCalls + g_ExtDpConnPhyOffCalls == P0,
             "dpconn phy power unbound: status 0x%08lx", (ULONG)St);
      St = RkgDpConnPhySetRate(&Conn, 2700u, 2u, 0u);
      KCHECK(St == STATUS_DEVICE_NOT_READY && g_ExtDpConnRateCalls == R0,
             "dpconn phy rate unbound: status 0x%08lx", (ULONG)St);
      St = RkgDpConnPhySetVoltages(&Conn, 4u, One, One);
      KCHECK(St == STATUS_DEVICE_NOT_READY && g_ExtDpConnVoltCalls == V0,
             "dpconn phy voltages unbound: status 0x%08lx", (ULONG)St);
      RtlFillMemory(&State, sizeof(State), 0xEE);
      RkgDpConnQueryState(NULL, &State);
      KCHECK(State.Size == (uint32_t)sizeof(State) && State.Available == 0u,
             "dpconn query null conn: size %u avail %u", State.Size, State.Available);
      St = RkgDpConnPhyPower(NULL, TRUE);
      KCHECK(St == STATUS_DEVICE_NOT_READY, "dpconn phy power null conn: status 0x%08lx", (ULONG)St);
      St = RkgDpConnPhySetRate(NULL, 1620u, 1u, 0u);
      KCHECK(St == STATUS_DEVICE_NOT_READY, "dpconn phy rate null conn: status 0x%08lx", (ULONG)St);
      St = RkgDpConnPhySetVoltages(NULL, 4u, One, One);
      KCHECK(St == STATUS_DEVICE_NOT_READY, "dpconn phy voltages null conn: status 0x%08lx", (ULONG)St);
    }

    // 4. Stop unbinds a bound interface: callbacks, DP connector cleared, counters, events
    Conn.Bound = TRUE;
    Conn.Binding = TRUE;
    Conn.BindSeq = 7u;
    Dp->Conn = &Conn;
    Dp->PhyOps = &ExtFakePhyOps;           // 与真绑定一样成对登记（RkgDpSetConnector）
    Dp->PhyOn = TRUE;
    Dp->Trained = TRUE;
    Dp->StreamOn = TRUE;
    Dp->CapsValid = TRUE;
    Dp->EdidLen = 123u;
    Dp->MstKind = RKG_DP_MST_MST;
    Dp->MstCleared = TRUE;
    Dp->VscOk = TRUE;
    Conn.Events = 0u;
    ZeroTimeout.QuadPart = 0;
    Mark = KmdLogMark();
    RkgDpConnStop(&Conn);
    KCHECK(Conn.Started == FALSE && Conn.Bound == FALSE && Conn.Binding == TRUE &&
           Conn.Unbinding == FALSE && Conn.BindSeq == 9u && Conn.BindAbort == TRUE &&
           Conn.File == NULL && Conn.Device == NULL && Conn.Interface.Header.Context == NULL &&
           Conn.Interface.QueryState == NULL && Conn.Unbinds == 1u &&
           g_ExtDpConnUnregCalls == 1u && g_ExtDpConnDerefCalls == 1u &&
           g_ExtDpConnUnregCbCtx == (ULONG)(ULONG_PTR)&Conn &&
           g_ExtDpConnLastContext == (PVOID)(ULONG_PTR)0x1234u &&
           KmdLogFind(Mark, "disp.dpconn: unbound from the connector driver") != NULL,
           "dpconn stop bound: started %u bound %u unbinding %u seq %lu abort %u unreg %lu deref %lu unbinds %lu log %u",
           Conn.Started, Conn.Bound, Conn.Unbinding, Conn.BindSeq, Conn.BindAbort, g_ExtDpConnUnregCalls,
           g_ExtDpConnDerefCalls, Conn.Unbinds, KmdLogFind(Mark, "unbound from the connector driver") != NULL);
    KCHECK(Dp->Conn == NULL && Dp->PhyOps == NULL && Dp->PhyOn == FALSE && Dp->Trained == FALSE &&
           Dp->StreamOn == FALSE && Dp->CapsValid == FALSE && Dp->EdidLen == 0u && Dp->MstKind == RKG_DP_MST_SST &&
           Dp->MstCleared == FALSE && Dp->VscOk == FALSE,
           "dpconn stop clears dp connector: conn %p ops %p phy %u trained %u stream %u caps %u edid %lu mst %lu "
           "vsc %u", Dp->Conn, (const VOID *)Dp->PhyOps, Dp->PhyOn, Dp->Trained, Dp->StreamOn, Dp->CapsValid,
           Dp->EdidLen, Dp->MstKind, Dp->VscOk);
    KCHECK(KeWaitForSingleObject(&Conn.UnbindDone, Executive, KernelMode, FALSE, &ZeroTimeout) == STATUS_SUCCESS &&
           KeWaitForSingleObject(&Wake, Executive, KernelMode, FALSE, &ZeroTimeout) == STATUS_SUCCESS,
           "dpconn stop signals UnbindDone and WakeEvent");
    RkgDpConnStop(&Conn);
    KCHECK(Conn.Unbinds == 1u && g_ExtDpConnUnregCalls == 1u && g_ExtDpConnDerefCalls == 1u,
           "dpconn stop unbound again is a no-op: unbinds %lu unreg %lu deref %lu", Conn.Unbinds,
           g_ExtDpConnUnregCalls, g_ExtDpConnDerefCalls);
  }
  ExtRigDown(&R);
  KmdCaseEnd();

  // PHY 接口表与连接器对象成对登记（RkgDpSetConnector），控制器（dispout_dp.c）只经 Dp->PhyOps 调组合 PHY：
  // 登记之后关输出走假表的 Power；解绑之后两项都清，同一路走未绑定分支（只清 PhyOn，不调表）。入口取
  // RkgDpOutputOff 在控制器未上电、PhyOn 为 TRUE 时那一支：只调 RkgDpPhyPower(Dp, FALSE)，不写寄存器。
  KmdCaseBegin("dispext-dpconn-phy-ops");
  if (ExtRigUp(&R)) {
    RKG_DP *Dp = &R.Disp->DpTgt.Dp;
    RKG_DPCONN Conn;
    RKG_DPCONN *SavedConn = Dp->Conn;
    const RKG_DP_PHY_OPS *SavedOps = Dp->PhyOps;
    BOOLEAN SavedPowered = Dp->Powered;
    BOOLEAN SavedPhyOn = Dp->PhyOn;

    RtlZeroMemory(&Conn, sizeof(Conn));
    g_ExtFakePhyPowerCalls = 0u;
    g_ExtFakePhyPowerOn = TRUE;
    g_ExtFakePhyRateCalls = 0u;
    g_ExtFakePhyVoltCalls = 0u;
    RkgDpSetConnector(Dp, &Conn, &ExtFakePhyOps);
    KCHECK(Dp->Conn == &Conn && Dp->PhyOps == &ExtFakePhyOps,
           "dpconn phy ops bind registers the pair: conn %p (want %p) ops %p (want %p)", (VOID *)Dp->Conn,
           (VOID *)&Conn, (const VOID *)Dp->PhyOps, (const VOID *)&ExtFakePhyOps);
    Dp->Powered = FALSE;
    Dp->PhyOn = TRUE;
    RkgDpOutputOff(Dp, FALSE);
    KCHECK(g_ExtFakePhyPowerCalls == 1u && g_ExtFakePhyPowerOn == FALSE && Dp->PhyOn == FALSE &&
           g_ExtFakePhyRateCalls == 0u && g_ExtFakePhyVoltCalls == 0u,
           "dpconn phy ops output off goes through the table: power calls %lu on %u phy %u rate %lu volt %lu",
           g_ExtFakePhyPowerCalls, g_ExtFakePhyPowerOn, Dp->PhyOn, g_ExtFakePhyRateCalls, g_ExtFakePhyVoltCalls);

    RkgDpSetConnector(Dp, NULL, NULL);
    KCHECK(Dp->Conn == NULL && Dp->PhyOps == NULL, "dpconn phy ops unbind clears the pair: conn %p ops %p",
           (VOID *)Dp->Conn, (const VOID *)Dp->PhyOps);
    Dp->PhyOn = TRUE;
    RkgDpOutputOff(Dp, FALSE);
    KCHECK(g_ExtFakePhyPowerCalls == 1u && Dp->PhyOn == FALSE,
           "dpconn phy ops unbound output off does not call the table: power calls %lu (want 1) phy %u",
           g_ExtFakePhyPowerCalls, Dp->PhyOn);

    Dp->Conn = SavedConn;
    Dp->PhyOps = SavedOps;
    Dp->Powered = SavedPowered;
    Dp->PhyOn = SavedPhyOn;
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 11. resume helper paths through RkgDispResumeSim (dispout_resume.c) ----------------------------------
static VOID ExtResumeSimState(EXT_RIG *R)
{
  PRKG_DISP Disp = R->Disp;
  ULONG Vp0 = RkgDispPortHw[RKG_DISP_PORT0].Vp;
  ULONG Vp1 = RkgDispPortHw[RKG_DISP_PORT1].Vp;

  Disp->GpuDisplay = 1u;
  Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  Disp->FirstPortModeset = 1u;
  Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0u;
  Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0u;
  InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
  InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
  Disp->Port0.Port0AppliedValid = 0u;
  Disp->Post.Timing.Valid = 1u;
  Disp->Post.Timing.HTotalHsEnd = (2200u << 16) | 32u;
  Disp->Post.Timing.HactStEnd = (1920u << 16) | 8u;
  Disp->Post.Timing.VTotalVsEnd = (1125u << 16) | 5u;
  Disp->Post.Timing.VactStEnd = (1080u << 16) | 4u;
  Disp->Post.Timing.DspCtrl = 0u;
  Disp->Tgt[RKG_DISP_PORT0].Feed = 0u;
  Disp->Tgt[RKG_DISP_PORT0].Connected = 1u;
  Disp->Tgt[RKG_DISP_PORT1].Connected = 0u;
  Disp->Port1.Port1AppliedValid = 0u;
  RtlZeroMemory(&Disp->Flip.MainBuf[0], sizeof(Disp->Flip.MainBuf[0]));
  InterlockedExchange(&Disp->Flip.MainBufGen[0], 0);
  Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
  Disp->Plane.Mpo = 1u;
  Disp->Pwr.PwrComp = (ULONG)RKG_RTPM_INDEX_NONE;
  Disp->Pwr.PwrAdapterDown = 0u;
  Disp->Owner = NULL;
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_HTOTAL_HS_END(Vp0)), Disp->Post.Timing.HTotalHsEnd);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_HACT_ST_END(Vp0)), Disp->Post.Timing.HactStEnd);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp0)), Disp->Post.Timing.VTotalVsEnd);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_VACT_ST_END(Vp0)), Disp->Post.Timing.VactStEnd);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp0)), 0u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp1)), 0u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_MST_OFF_PORT0), 0u);
  kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), 0u);
}

static VOID TestResumeExt(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-resume-sim-helpers");
  if (ExtRigUp(&R)) {
    PGPU_DEVICE Dev = R.Dev;
    PRKG_DISP Disp = R.Disp;
    ULONG Vp1 = RkgDispPortHw[RKG_DISP_PORT1].Vp;
    RK3588GPU_DISP_RESUME_OUT Out;
    ULONG Mark;

    Dev->PowerCycleTest = 1u;
    RkgVopMmuSetReady(0u);
    // PHY0 and HDPTX0 GRF windows so RkgDispResumePort0Standby sees a live PHY (standby 0)
    (VOID)kshim_mmio_add("hdptx0_grf", RKG_DISP_PHY0_GRF_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
    (VOID)kshim_mmio_add("phy0", RKG_DISP_PHY0_PHYS, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
    kshim_mmio_poke32(RKG_DISP_PHY0_GRF_PHYS + RKG_DISP_PHY_GRF_CON0, RKG_DISP_PHY_GRF_I_PLL_EN);
    kshim_mmio_poke32(RKG_DISP_PHY0_PHYS + 0x20u, 0u);
    {
      RKG_DISP_SNAP_ITEM It;

      if (RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_PHY, RKG_DISP_PHY_RB_MDIV, &It)) {
        kshim_mmio_poke32(RKG_DISP_PHY0_PHYS + It.Off, 1u);
      }
      if (RkgDispCalcSnapFind(RKG_DISP_SNAP_BLK_PHY, RKG_DISP_PHY_RB_PCG, &It)) {
        kshim_mmio_poke32(RKG_DISP_PHY0_PHYS + It.Off, 1u);
      }
    }

    // A. timing matches the applied/firmware timing and main is 0 -> unchanged
    ExtResumeSimState(&R);
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK(Out.FwScanPa == BOARD_FW_SCAN_PA && Out.Port0Wanted == 1u && Out.Port1Wanted == 0u &&
           Out.ClassBefore == RKG_DISP_RESUME_NONE &&
           Out.TimingHTotalHsEnd == Disp->Post.Timing.HTotalHsEnd &&
           Out.TimingVactStEnd == Disp->Post.Timing.VactStEnd &&
           KmdLogFind(Mark, "timing matches the applied mode, port 0 wanted 1 standby 0, port 1 wanted 0 enabled 1") != NULL,
           "resume sim timing same: class 0x%lx want0 %u want1 %u fw 0x%016llx log %u", Out.ClassBefore,
           Out.Port0Wanted, Out.Port1Wanted, (ULONGLONG)Out.FwScanPa,
           KmdLogFind(Mark, "timing matches the applied mode") != NULL);

    // B. one VP timing register differs -> port 0 rewrite class
    ExtResumeSimState(&R);
    Disp->Post.Timing.HTotalHsEnd ^= 1u;
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK((Out.ClassBefore & RKG_DISP_RESUME_PORT0) != 0u &&
           KmdLogFind(Mark, "disp.resume: test: before: class 0x1 (port 0 rewritten by the firmware)") != NULL,
           "resume sim timing differs: class 0x%lx log %u", Out.ClassBefore,
           KmdLogFind(Mark, "port 0 rewritten by the firmware") != NULL);

    // C. MainPa comes from the main buffer record; scan is 0 so port 0 must be rewritten and the log names main
    ExtResumeSimState(&R);
    Disp->Flip.MainBuf[0].Pa = 0x12345000ull;
    InterlockedExchange(&Disp->Flip.MainBufGen[0], 0);
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_MST_OFF_PORT0), 0u);
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK((Out.ClassBefore & RKG_DISP_RESUME_PORT0) != 0u &&
           KmdLogFind(Mark, "main 0x0000000012345000 firmware 0x00000000e76e0000") != NULL,
           "resume sim main pa: class 0x%lx log %u", Out.ClassBefore,
           KmdLogFind(Mark, "main 0x0000000012345000") != NULL);

    // D. port 1 wanted and enabled/disabled from its VP DSP_CTRL standby bit
    ExtResumeSimState(&R);
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
    Disp->Tgt[RKG_DISP_PORT1].Connected = 1u;
    Disp->Port1.Port1AppliedValid = 1u;
    Disp->Port1.Port1Applied.HDisplay = 1920u;
    Disp->Port1.Port1Applied.VDisplay = 1080u;
    Disp->Port1.Port1Applied.ClockKhz = 148500u;
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp1)), 0u);
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK(Out.Port1Wanted == 1u && (Out.ClassBefore & RKG_DISP_RESUME_PORT1) == 0u &&
           KmdLogFind(Mark, "port 1 wanted 1 enabled 1") != NULL,
           "resume sim port1 enabled: class 0x%lx wanted %u log %u", Out.ClassBefore, Out.Port1Wanted,
           KmdLogFind(Mark, "port 1 wanted 1 enabled 1") != NULL);
    ExtResumeSimState(&R);
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
    Disp->Tgt[RKG_DISP_PORT1].Connected = 1u;
    Disp->Port1.Port1AppliedValid = 1u;
    Disp->Port1.Port1Applied.HDisplay = 1920u;
    Disp->Port1.Port1Applied.VDisplay = 1080u;
    Disp->Port1.Port1Applied.ClockKhz = 148500u;
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp1)), RKG_DISP_VOP2_VP_STANDBY);
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK(Out.Port1Wanted == 1u && (Out.ClassBefore & RKG_DISP_RESUME_PORT1) != 0u &&
           KmdLogFind(Mark, "port 1 wanted 1 enabled 0") != NULL,
           "resume sim port1 disabled: class 0x%lx wanted %u log %u", Out.ClassBefore, Out.Port1Wanted,
           KmdLogFind(Mark, "port 1 wanted 1 enabled 0") != NULL);
    ExtResumeSimState(&R);
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
    Disp->Tgt[RKG_DISP_PORT1].Connected = 1u;
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp1)), RKG_DISP_VOP2_VP_STANDBY);
    RtlZeroMemory(&Out, sizeof(Out));
    RkgDispResumeSim(Dev, &Out);
    KCHECK(Out.Port1Wanted == 0u && (Out.ClassBefore & RKG_DISP_RESUME_PORT1) == 0u,
           "resume sim port1 not wanted when no applied mode: class 0x%lx wanted %u", Out.ClassBefore,
           Out.Port1Wanted);

    // E. feed outside 0..2 -> port 0 not wanted
    ExtResumeSimState(&R);
    Disp->Tgt[RKG_DISP_PORT0].Feed = RKG_DISP_SRC_COUNT;
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK(Out.Port0Wanted == 0u && (Out.ClassBefore & RKG_DISP_RESUME_PORT0) == 0u &&
           KmdLogFind(Mark, "port 0 wanted 0, port 1 wanted 0") != NULL,
           "resume sim port0 feed out of range: class 0x%lx wanted %u log %u", Out.ClassBefore, Out.Port0Wanted,
           KmdLogFind(Mark, "port 0 wanted 0, port 1 wanted 0") != NULL);

    // F. Iommu helper: ready but no page table/window -> explicit skip log from RkgDispResumeIommu
    ExtResumeSimState(&R);
    Disp->Tgt[RKG_DISP_PORT0].Feed = 0u;
    RkgVopMmuSetReady(1u);
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK(KmdLogFind(Mark, "vop_mmu paging restore skipped: the page table is not built or the register window is not mapped") != NULL,
           "resume sim iommu skip log: %u", KmdLogFind(Mark, "vop_mmu paging restore skipped") != NULL);
    RkgVopMmuSetReady(0u);

    // G. Sim refusals do not overwrite the output with stale fields
    Dev->PowerCycleTest = 0u;
    RtlZeroMemory(&Out, sizeof(Out));
    Mark = KmdLogMark();
    RkgDispResumeSim(Dev, &Out);
    KCHECK(Out.Result.Step == RK3588GPU_DISP_RESUME_STEP_REFUSED &&
           Out.Result.Status == STATUS_INVALID_DEVICE_STATE &&
           KmdLogFind(Mark, "escape DISP_RESUME refused: PowerCycleTest") != NULL,
           "resume sim refused switch: step %u status 0x%08lx log %u", Out.Result.Step,
           (ULONG)Out.Result.Status, KmdLogFind(Mark, "PowerCycleTest") != NULL);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 12. visibility helpers (dispout_vidpn.c): SourcesHideApply -> VisibilityApply -> VisDpApply ----------
static VOID TestVisibility(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-visibility-hide-apply");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DISP_WIN_WRITE En[2];
    ULONG Vp0 = RkgDispPortHw[RKG_DISP_PORT0].Vp;
    ULONG Seq0;
    ULONG Mark;
    LONG Gate0;

    Disp->GpuDisplay = 1u;
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
    Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
    Disp->FirstPortModeset = 1u;
    Disp->Mon.PortPowerOff[RKG_DISP_PORT0] = 0u;
    Disp->Mon.PortPowerOff[RKG_DISP_PORT1] = 0u;
    InterlockedExchange(&Disp->Port0.Port0LeftOff, 0);
    InterlockedExchange(&Disp->Port0.Port0VpStandby, 0);
    Disp->Tgt[RKG_DISP_PORT0].Feed = 0u;
    Disp->Tgt[RKG_DISP_PORT1].Feed = RKG_DISP_FEED_NONE;
    Disp->Tgt[RKG_DISP_TGT_DP].Feed = RKG_DISP_FEED_NONE;
    Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
    Disp->DpTgt.DpAppliedValid = 0u;
    Disp->SrcHidden[0] = 0;
    Disp->SrcHidden[1] = 0;
    Disp->Desk.DeskL0[0].Valid = 1u;
    InterlockedExchange(&Disp->Desk.DeskL0Seq[0], 0);
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp0)), 0u);
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), 0u);
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_MST_OFF_PORT0), BOARD_FLIP_AP_ADDR);

    // ESMART2 desktop window enable bit set -> close path with WAIT
    (VOID)RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_ESMART2, 0u, En, 2u);
    {
      RKG_DISP_LAYER_WIN Lw;

      (VOID)RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Lw);
      kshim_mmio_poke32(VOP2_REG(Lw.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF), RKG_DISP_LAYER_WIN_EN);
      kshim_mmio_poke32(VOP2_REG(Lw.Offset + RKG_DISP_WIN_YRGB_MST_OFF), BOARD_FLIP_AP_ADDR);
    }
    Disp->SrcHidden[0] = 1u;
    Seq0 = (ULONG)InterlockedCompareExchange(&Disp->Desk.DeskL0Seq[0], 0, 0);
    Mark = KmdLogMark();
    RkgDispSourcesHideApply(Disp, "dispext-vis");
    KCHECK(KmdLogFind(Mark, "visibility (dispext-vis): every source set to not visible by the driver") != NULL &&
           KmdLogFind(Mark, "visibility: source 0 port 0 window 8: desktop window closed") != NULL &&
           InterlockedCompareExchange(&Disp->Desk.DeskL0Seq[0], 0, 0) == (LONG)(Seq0 + 2u) &&
           Disp->Desk.DeskL0[0].Valid == 0u,
           "visibility port0 close: seq %ld (want %lu) valid %u log %u", Disp->Desk.DeskL0Seq[0], Seq0 + 2u,
           Disp->Desk.DeskL0[0].Valid, KmdLogFind(Mark, "desktop window closed") != NULL);
    {
      RKG_DISP_LAYER_WIN Lw;

      (VOID)RkgDispCalcLayerWindow(RKG_DISP_WIN_ESMART2, &Lw);
      KCHECK((kshim_mmio_peek32(VOP2_REG(Lw.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF)) & RKG_DISP_LAYER_WIN_EN) == 0u,
             "visibility port0 enable bit cleared: reg 0x%08lx",
             (unsigned long)kshim_mmio_peek32(VOP2_REG(Lw.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF)));
    }

    // already closed: action ALREADY increments the sequence twice and clears Valid, no register write
    InterlockedExchange(&Disp->Desk.DeskL0Seq[0], 0);
    Disp->Desk.DeskL0[0].Valid = 1u;
    Disp->SrcHidden[0] = 1u;
    Mark = KmdLogMark();
    RkgDispSourcesHideApply(Disp, "dispext-vis2");
    KCHECK(InterlockedCompareExchange(&Disp->Desk.DeskL0Seq[0], 0, 0) == 2 &&
           Disp->Desk.DeskL0[0].Valid == 0u &&
           KmdLogFind(Mark, "desktop window already closed") != NULL,
           "visibility already closed: seq %ld valid %u log %u", Disp->Desk.DeskL0Seq[0],
           Disp->Desk.DeskL0[0].Valid, KmdLogFind(Mark, "desktop window already closed") != NULL);

    // source already visible: the loop skips VisibilityApply (sequence untouched) and logs skip
    InterlockedExchange(&Disp->Desk.DeskL0Seq[0], 0);
    Disp->SrcHidden[0] = 0u;
    Disp->SrcHidden[1] = 0u;
    Mark = KmdLogMark();
    RkgDispSourcesHideApply(Disp, "dispext-vis3");
    KCHECK(InterlockedCompareExchange(&Disp->Desk.DeskL0Seq[0], 0, 0) == 0 &&
           KmdLogFind(Mark, "source 0 was already set visible by the os") != NULL,
           "visibility skip when visible: seq %ld log %u", Disp->Desk.DeskL0Seq[0],
           KmdLogFind(Mark, "source 0 was already set visible") != NULL);

    // DP target cluster0 close path: VisDpApply clears both cluster enables and commits CFG_DONE VP0
    {
      RKG_DISP_LAYER_WIN Lw;
      RKG_DISP_WIN_WRITE Cw[2];
      ULONG Nc;
      ULONG Trace0;

      ExtResumeSimState(&R);
      (VOID)RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Lw);
      Nc = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 1u, Cw, 2u);
      KCHECK(Nc == 2u, "visibility cluster0 enable write count %lu", Nc);
      kshim_mmio_poke32(VOP2_REG(Cw[0].Off), Cw[0].Mask);
      kshim_mmio_poke32(VOP2_REG(Cw[1].Off), Cw[1].Mask);
      Disp->Tgt[RKG_DISP_TGT_DP].Feed = 0u;
      Disp->DpTgt.DpAppliedValid = 1u;
      Disp->Reset.ResetHold = 0;
      Disp->DpTgt.DpFlipGate = (LONG)RKG_DP_FLIPGATE_OPEN;
      Gate0 = InterlockedCompareExchange(&Disp->DpTgt.DpFlipGate, 0, 0);
      Disp->SrcHidden[0] = 1u;
      Disp->SrcHidden[1] = 0u;
      Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
      kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_DSP_CTRL(Vp0)), 0u);
      kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), 0u);
      Trace0 = kshim_mmio_trace_count();
      Mark = KmdLogMark();
      RkgDispSourcesHideApply(Disp, "dispext-visdp");
      KCHECK(InterlockedCompareExchange(&Disp->DpTgt.DpFlipGate, 0, 0) == Gate0 &&
             (kshim_mmio_peek32(VOP2_REG(Cw[0].Off)) & Cw[0].Mask) == 0u &&
             (kshim_mmio_peek32(VOP2_REG(Cw[1].Off)) & Cw[1].Mask) == 0u &&
             kshim_mmio_find_write(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, Trace0) >= 0,
             "visibility dp cluster close: gate 0x%lx (was 0x%lx) c0 0x%08lx c1 0x%08lx cfgwrite %ld log %u",
             Disp->DpTgt.DpFlipGate, Gate0, (unsigned long)kshim_mmio_peek32(VOP2_REG(Cw[0].Off)),
             (unsigned long)kshim_mmio_peek32(VOP2_REG(Cw[1].Off)),
             kshim_mmio_find_write(VOP2_REG(RKG_DISP_VOP2_CFG_DONE), RKG_DISP_CFG_DONE_VP0, Trace0),
             KmdLogFind(Mark, "dispext-visdp") != NULL);

      // VisDpApply early return when the DP target is not fed or not applied: nothing written
      kshim_mmio_poke32(VOP2_REG(Cw[0].Off), Cw[0].Mask);
      Disp->DpTgt.DpAppliedValid = 0u;
      Disp->SrcHidden[0] = 1u;
      kshim_mmio_trace_clear();
      Trace0 = kshim_mmio_trace_count();
      RkgDispSourcesHideApply(Disp, "dispext-visdp-off");
      KCHECK((kshim_mmio_peek32(VOP2_REG(Cw[0].Off)) & Cw[0].Mask) != 0u &&
             kshim_mmio_find_write(VOP2_REG(Cw[0].Off), Cw[0].Mask, Trace0) < 0,
             "visibility dp not applied leaves cluster0 alone: reg 0x%08lx writes %ld",
             (unsigned long)kshim_mmio_peek32(VOP2_REG(Cw[0].Off)),
             kshim_mmio_find_write(VOP2_REG(Cw[0].Off), Cw[0].Mask, Trace0));
    }
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 17. 周期帧通知（dispout_pfn.c）与可变刷新率状态（dispout_vrr.c） -----------------------------------------------
// 目标 0 出帧的四个前提：固件扫描地址可用、端口 0 没有被关过也没有进待机、本口记着名义时序。
static VOID ExtPfnReady(EXT_RIG *R)
{
  R->Disp->Post.FwScanPa = BOARD_FW_SCAN_PA;
  R->Disp->Port0.Port0LeftOff = 0;
  (VOID)InterlockedExchange(&R->Disp->Port0.Port0VpStandby, 0);
  R->Disp->Vrr[RKG_DISP_PORT0].PclkKhz = 148500u;
  R->Disp->Vrr[RKG_DISP_PORT0].Htotal = 2200u;
  R->Disp->Vrr[RKG_DISP_PORT0].Vnom = 1125u;
  R->Disp->Vrr[RKG_DISP_PORT0].VtotalMax = 2250u;
  R->Disp->Vrr[RKG_DISP_PORT0].VsEnd = 5u;
}

static ULONG ExtLineFlagVtotal(ULONG Vp)
{
  return (kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp))) >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT) & 0xFFFFu;
}

static ULONG ExtLineFlagNum1(ULONG Vp)
{
  return (kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_LINE_FLAG(Vp))) & RKG_PFN_LINE_FLAG_NUM1) >>
         RKG_PFN_LINE_FLAG_SHIFT;
}

static VOID TestPfn(VOID)
{
  EXT_RIG R;
  DXGKARG_CREATEPERIODICFRAMENOTIFICATION Ca;
  DXGKARG_DESTROYPERIODICFRAMENOTIFICATION Da;
  HANDLE Handles[5] = { 0 };
  ULONG Notify0;

  KmdCaseBegin("dispext-pfn-create-dpc-destroy");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    NTSTATUS St;
    ULONG Mark;
    uint32_t Line = 0u;
    ULONG Vp0 = RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0);
    ULONG Vp1 = RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT1);
    ULONG64 LinePa0 = VOP2_REG(RKG_DISP_VOP2_VP_LINE_FLAG(Vp0));
    ULONG64 IntEnPa0 = VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(Vp0));
    ULONG64 IntEnPa1 = VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(Vp1));
    LONG Num1Wr = -1;
    LONG IntEnWr = -1;

    ExtPfnReady(&R);
    KCHECK((RkgDispReadyMask(Disp) & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u,
           "pfn rig ready: ready mask 0x%lx (want port 0), fw scan pa 0x%llx leftoff %ld standby %ld",
           RkgDispReadyMask(Disp), (ULONGLONG)Disp->Post.FwScanPa, (LONG)Disp->Port0.Port0LeftOff,
           (LONG)InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0));
    {
      BOOLEAN Wl = RkgDispPfnWriteLine(Disp, RKG_DISP_PORT0, 450u);

      KCHECK(Wl != FALSE && ExtLineFlagNum1(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 450u,
             "pfn write line directly: %u line_flag(vp%lu) 0x%08lx",
             (ULONG)Wl, (ULONG)RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0),
             kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_LINE_FLAG(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))));
    }
    // 建上下文时清的表：12 项全空、帧开始行未读到、重算工作项在主机上没有驱动对象（空）
    KCHECK(Disp->Pfn.Entry[0].Target == RKG_DISP_PFN_FREE && Disp->Pfn.Entry[RKG_PFN_COUNT - 1u].Target == RKG_DISP_PFN_FREE &&
           Disp->Pfn.FsLogged[0] == RKG_DISP_PFN_FS_UNSET && Disp->Pfn.FsUsed[0] == RKG_DISP_PFN_FS_UNSET &&
           Disp->Pfn.Used[0] == 0u && Disp->Pfn.WorkItem == NULL && KeReadStateEvent(&Disp->Pfn.WorkIdle) != 0,
           "pfn init: entry0 %lu entry%lu %lu, fslogged 0x%lx fsused 0x%lx, used0 %lu, workitem %p, workidle %ld",
           Disp->Pfn.Entry[0].Target, (ULONG)(RKG_PFN_COUNT - 1u), Disp->Pfn.Entry[RKG_PFN_COUNT - 1u].Target,
           Disp->Pfn.FsLogged[0], Disp->Pfn.FsUsed[0], Disp->Pfn.Used[0], (PVOID)Disp->Pfn.WorkItem,
           KeReadStateEvent(&Disp->Pfn.WorkIdle));

    // 参数块为空：早退的拒绝计数（没有表可计数）
    St = RkgDispCreatePeriodicFrameNotification(NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER, "pfn create(NULL): status 0x%08lx (want INVALID_PARAMETER)", St);
    // 没有显示上下文
    RtlZeroMemory(&Ca, sizeof(Ca));
    Ca.hAdapter = (HANDLE)R.Dev;
    Ca.VidPnTargetId = 0;
    Ca.NotificationID = 7;
    Ca.Time = 100000ull;                              // 10 ms：行数 = ceil(10ms × 148.5 MHz / 2.2 µs) = 675，比较行 1125-675 = 450
    R.Dev->Disp = NULL;
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    R.Dev->Disp = Disp;
    KCHECK(St == STATUS_INVALID_PARAMETER, "pfn create without a display context: status 0x%08lx", St);
    // 目标号越界
    Ca.VidPnTargetId = RKG_DISP_TGT_COUNT;
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Pfn.Rejected[0] == 0,
           "pfn create target %lu out of range: status 0x%08lx, rejected[0] %ld", (ULONG)Ca.VidPnTargetId, St,
           Disp->Pfn.Rejected[0]);
    // Time 超过 32 位
    Ca.VidPnTargetId = RKG_DISP_PORT0;
    Ca.Time = 0x100000000ull;
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Pfn.Rejected[RKG_DISP_PORT0] == 1,
           "pfn create time above 32 bits: status 0x%08lx, rejected[0] %ld", St, Disp->Pfn.Rejected[RKG_DISP_PORT0]);

    // 清掉上一步"直接写行"留下的 NUM1，让下面创建路径的观测起点归零：否则寄存器里的 450 分不清是创建调用写的
    // 还是直接写行留下的。
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_VP_LINE_FLAG(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0))), 0u);
    KCHECK(ExtLineFlagNum1(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 0u,
           "pfn create observation start: line_flag num1 %lu (want 0)",
           ExtLineFlagNum1(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)));

    // 合法一帧：目标 0 已出帧、时序齐、未 Masked → 首次创建先写 LINE_FLAG 的 NUM1，再按镜像打开行标志 1 的使能
    // （置位 IrqEnable 行标志 1 位并写 INT_EN）；MMIO 轨迹里 INT_EN 写入必须晚于 NUM1 写入。
    Disp->Irq.IrqEnable = 0u;
    kshim_mmio_poke32(IntEnPa0, 0u);
    KCHECK((Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) == 0u &&
           (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) == 0u &&
           Disp->Pfn.Masked == 0 && Disp->Pfn.Used[RKG_DISP_PORT0] == 0u &&
           (RkgDispReadyMask(Disp) & RKG_DISP_PFN_BIT(RKG_DISP_PORT0)) != 0u,
           "pfn create first precondition: irqenable 0x%02lx int_en 0x%08lx masked %ld used %lu ready 0x%lx",
           Disp->Irq.IrqEnable, kshim_mmio_peek32(IntEnPa0), Disp->Pfn.Masked, Disp->Pfn.Used[RKG_DISP_PORT0],
           RkgDispReadyMask(Disp));
    Mark = kshim_mmio_trace_count();
    Ca.Time = 100000ull;
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    Handles[0] = Ca.hNotification;
    Num1Wr = kshim_mmio_find_write(LinePa0, RKG_PFN_LINE_FLAG_NUM1, Mark);
    IntEnWr = kshim_mmio_find_write(IntEnPa0, RKG_DISP_VOP2_INT_LINE_FLAG1, Mark);
    KCHECK(St == STATUS_SUCCESS && Ca.hNotification != NULL && Disp->Pfn.Used[0] == 1u && Disp->Pfn.Created[0] == 1 &&
           Disp->Pfn.Entry[0].Target == 0u && Disp->Pfn.Entry[0].NotificationID == 7u && Disp->Pfn.Entry[0].Line == 450u &&
           ExtLineFlagNum1(Vp0) == 450u &&
           (kshim_mmio_peek32(LinePa0) & RKG_PFN_LINE_FLAG_NUM1) != 0u &&
           (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) != 0u &&
           (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) != 0u &&
           ExtWritesAt(LinePa0, Mark) >= 1u && Num1Wr >= 0 && IntEnWr >= 0 && IntEnWr > Num1Wr,
           "pfn create target 0: status 0x%08lx, handle %p, used %lu created %ld, entry line %lu, line_flag 0x%08lx, "
           "line_flag writes %lu since create, num1 write %ld int_en write %ld, irqenable 0x%02lx, int_en 0x%08lx",
           St, Ca.hNotification, Disp->Pfn.Used[0], Disp->Pfn.Created[0], Disp->Pfn.Entry[0].Line,
           kshim_mmio_peek32(LinePa0), ExtWritesAt(LinePa0, Mark), Num1Wr, IntEnWr, Disp->Irq.IrqEnable,
           kshim_mmio_peek32(IntEnPa0));

    // 同目标同 Time：比较行相同，共用一个行标志，成功；已有通知不再重写 NUM1、不再改 INT_EN
    Mark = kshim_mmio_trace_count();
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    Handles[1] = Ca.hNotification;
    KCHECK(St == STATUS_SUCCESS && Disp->Pfn.Used[0] == 2u && Disp->Pfn.Created[0] == 2 &&
           Disp->Pfn.Entry[1].Target == 0u && Disp->Pfn.Entry[1].Line == 450u && Handles[1] != Handles[0] &&
           kshim_mmio_find_write(IntEnPa0, 0, Mark) < 0 && ExtWritesAt(LinePa0, Mark) == 0u &&
           (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) != 0u &&
           (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) != 0u,
           "pfn create same line: status 0x%08lx, handle %p (first %p), used %lu, entry1 line %lu, int_en writes %lu, "
           "line_flag writes %lu, irqenable 0x%02lx int_en 0x%08lx", St, Ca.hNotification, Handles[0], Disp->Pfn.Used[0],
           Disp->Pfn.Entry[1].Line, ExtWritesAt(IntEnPa0, Mark), ExtWritesAt(LinePa0, Mark), Disp->Irq.IrqEnable,
           kshim_mmio_peek32(IntEnPa0));
    // 同目标不同比较行：一行标志装不下第二种，拒绝
    Ca.NotificationID = 8;
    Ca.Time = 20000ull;                               // 135 行 → 比较行 990
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    KCHECK(St == STATUS_UNSUCCESSFUL && Disp->Pfn.Rejected[0] == 2 &&
           (Disp->Pfn.RejectSeen[0] & (1L << RKG_DISP_PFN_REJ_LINE)) != 0 && Disp->Pfn.Used[0] == 2u,
           "pfn create other line: status 0x%08lx, rejected[0] %ld, replay seen 0x%lx, used %lu", St,
           Disp->Pfn.Rejected[0], Disp->Pfn.RejectSeen[0], Disp->Pfn.Used[0]);
    Ca.Time = 100000ull;                              // 同一个 Time 才算出同一比较行（一行标志只装一种）
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    Handles[2] = (St == STATUS_SUCCESS) ? Ca.hNotification : NULL;
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    Handles[3] = (St == STATUS_SUCCESS) ? Ca.hNotification : NULL;
    KCHECK(Disp->Pfn.Used[0] == 4u && Handles[2] != NULL && Handles[3] != NULL, "pfn create up to four: used %lu %p %p",
           Disp->Pfn.Used[0], Handles[2], Handles[3]);
    // 第五项：每目标最多四项
    Ca.Time = 100000ull;
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    KCHECK(St == STATUS_UNSUCCESSFUL && Disp->Pfn.Used[0] == 4u &&
           (Disp->Pfn.RejectSeen[0] & (1L << RKG_DISP_PFN_REJ_FULL)) != 0,
           "pfn create fifth: status 0x%08lx, used %lu, full seen 0x%lx", St, Disp->Pfn.Used[0],
           Disp->Pfn.RejectSeen[0]);

    // 目标 1 没有名义时序：登记成功但没有比较行（NOTIMING），不写寄存器；首次创建返回成功但 INT_EN 行标志 1 仍关闭
    kshim_mmio_poke32(IntEnPa1, 0u);
    (VOID)InterlockedAnd((volatile LONG *)&Disp->Irq.IrqEnable, (LONG)~(LONG)RKG_DISP_IRQ_LINE1(RKG_DISP_PORT1));
    Mark = kshim_mmio_trace_count();
    RtlZeroMemory(&Ca, sizeof(Ca));
    Ca.hAdapter = (HANDLE)R.Dev;
    Ca.VidPnTargetId = RKG_DISP_PORT1;
    Ca.NotificationID = 21;
    Ca.Time = 100000ull;
    St = RkgDispCreatePeriodicFrameNotification(&Ca);
    KCHECK(St == STATUS_SUCCESS && Ca.hNotification != NULL && Disp->Pfn.Used[RKG_DISP_PORT1] == 1u &&
           Disp->Pfn.Entry[RKG_PFN_PER_TARGET].Line == 0u &&
           (Disp->Pfn.RejectSeen[RKG_DISP_PORT1] & (1L << RKG_DISP_PFN_REJ_NOTIMING)) != 0 &&
           RkgDispPfnLineForTarget(Disp, RKG_DISP_PORT1, 148500u, 2200u, 1125u, &Line) != FALSE && Line == 450u &&
           (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT1)) == 0u &&
           (kshim_mmio_peek32(IntEnPa1) & RKG_DISP_VOP2_INT_LINE_FLAG1) == 0u &&
           kshim_mmio_find_write(IntEnPa1, 0, Mark) < 0,
           "pfn create port1 without timing: status 0x%08lx, used %lu, entry line %lu, notiming seen 0x%lx, "
           "linefor false, line %lu, irqenable 0x%02lx int_en 0x%08lx int_en writes %lu", St,
           Disp->Pfn.Used[RKG_DISP_PORT1], Disp->Pfn.Entry[RKG_PFN_PER_TARGET].Line,
           Disp->Pfn.RejectSeen[RKG_DISP_PORT1], Line, Disp->Irq.IrqEnable, kshim_mmio_peek32(IntEnPa1),
           ExtWritesAt(IntEnPa1, Mark));
    KCHECK(RkgDispPfnLineForTarget(Disp, RKG_DISP_PORT0, 148500u, 2200u, 1125u, &Line) != FALSE && Line == 450u,
           "pfn line for target 0: %lu (want 450)", Line);
    Handles[4] = Ca.hNotification;

    // 行标志 1 中断与 DPC：状态位置起 → ISR 记一次并置待报 → DPC 按登记上报类型 14（四项各一次）
    Notify0 = KmdNotifyCount();
    RkgDispIsrPfnLine1(Disp, RKG_DISP_PORT0);
    KCHECK(Disp->Pfn.LineIrqs[0] == 1 && (Disp->Pfn.Pending & (LONG)RKG_DISP_PFN_BIT(0)) != 0,
           "pfn line1 isr: line irqs %ld pending 0x%lx", Disp->Pfn.LineIrqs[0], Disp->Pfn.Pending);
    RkgDispPfnDpc(R.Dev, Disp);
    {
      const DXGKARGCB_NOTIFY_INTERRUPT_DATA *N = KmdNotifyAt(Notify0);

      KCHECK(KmdNotifyCount() == Notify0 + 4u && Disp->Pfn.Pending == 0 && Disp->Pfn.Notified[0] == 4 &&
             Disp->Pfn.WorkMissingCalls == 0 &&
             N != NULL && N->InterruptType == DXGK_INTERRUPT_PERIODIC_MONITORED_FENCE_SIGNALED &&
             N->PeriodicMonitoredFenceSignaled.VidPnTargetId == 0u,
             "pfn dpc notify: count %lu -> %lu (want +4 one per notification), pending %ld, notified[0] %ld, "
             "workmissing %ld, type %d target %lu", Notify0, KmdNotifyCount(), Disp->Pfn.Pending, Disp->Pfn.Notified[0],
             Disp->Pfn.WorkMissingCalls, (N != NULL) ? (int)N->InterruptType : -1,
             (N != NULL) ? (ULONG)N->PeriodicMonitoredFenceSignaled.VidPnTargetId : 0ul);
    }
    // 再次打开使能幂等：建通知时已经置位，直接调不改镜像也不再写 INT_EN
    Mark = kshim_mmio_trace_count();
    RkgDispPfnArm(Disp, RKG_DISP_PORT0);
    KCHECK((Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) != 0u &&
           (kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))) &
            RKG_DISP_VOP2_INT_LINE_FLAG1) != 0u &&
           ExtWritesAt(VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0))), Mark) == 0u,
           "pfn arm: irqenable 0x%02lx, vp%lu int_en 0x%08lx writes %lu", Disp->Irq.IrqEnable,
           (ULONG)RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0),
           kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))),
           ExtWritesAt(VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0))), Mark));
    RkgDispIsrPfnLine1(Disp, RKG_DISP_PORT1);          // 目标 1 没有可报的行，Pending 里只有已清的目标 0
    KCHECK(Disp->Pfn.LineIrqs[RKG_DISP_PORT1] == 1 && (Disp->Pfn.Pending & (LONG)RKG_DISP_PFN_BIT(1)) != 0,
           "pfn line1 isr target 1 without a line: irqs %ld pending 0x%lx", Disp->Pfn.LineIrqs[RKG_DISP_PORT1],
           Disp->Pfn.Pending);
    (VOID)InterlockedExchange(&Disp->Pfn.Pending, 0);

    // 帧开始中断：读当前行记进目标 0 并置"要看行有没有动"的位
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_CTRL_STATUS(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0))), 700u << RKG_DISP_VOP2_VCNT_SHIFT);
    RkgDispIsrPfnFrameStart(Disp, RKG_DISP_PORT0);
    KCHECK(Disp->Pfn.FsLine[0] == 700u && (Disp->Pfn.FsKnown & (LONG)RKG_DISP_PFN_BIT(0)) != 0 &&
           (Disp->Pfn.FsDirty & (LONG)RKG_DISP_PFN_BIT(0)) != 0,
           "pfn frame start isr: fs line %lu fs known 0x%lx dirty 0x%lx", Disp->Pfn.FsLine[0], Disp->Pfn.FsKnown,
           Disp->Pfn.FsDirty);
    // DPC 取走"要重算"的位；没有工作项时只计数（比较行留给下一次换模式或恢复接管重写）
    Notify0 = KmdNotifyCount();
    RkgDispPfnDpc(R.Dev, Disp);
    KCHECK(Disp->Pfn.WorkPending == 0 && Disp->Pfn.WorkMissingCalls == 1 &&
           ExtLineFlagNum1(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 450u && Disp->Pfn.Entry[0].Line == 450u &&
           KmdNotifyCount() == Notify0,
           "pfn dpc without a work item: workpending %ld workmissing %ld line_flag %lu entry line %lu notified %lu",
           Disp->Pfn.WorkPending, Disp->Pfn.WorkMissingCalls, ExtLineFlagNum1(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)),
           Disp->Pfn.Entry[0].Line, KmdNotifyCount());

    // 停设备的撤使能：清镜像的三位、清 INT_EN 的行标志位、丢掉待报位；之后的建通知不再写比较行
    Disp->Irq.IrqEnable |= RKG_DISP_IRQ_LINE1_ALL;
    (VOID)InterlockedExchange(&Disp->Pfn.Pending, (LONG)RKG_DISP_PFN_BIT(0));
    RkgDispPfnMask(Disp);
    KCHECK((Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1_ALL) == 0u && Disp->Pfn.Masked != 0 && Disp->Pfn.Pending == 0 &&
           (kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))) & RKG_DISP_VOP2_INT_LINE_FLAG1) == 0u,
           "pfn mask: irqenable 0x%02lx masked %ld pending %ld vp0 int_en 0x%08lx", Disp->Irq.IrqEnable, Disp->Pfn.Masked,
           Disp->Pfn.Pending, kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_INT_EN(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))));

    // 毁通知：按句柄编码查表；坏句柄与已空槽都拒绝
    RtlZeroMemory(&Da, sizeof(Da));
    Da.hAdapter = (HANDLE)R.Dev;
    Da.hNotification = Handles[1];
    St = RkgDispDestroyPeriodicFrameNotification(&Da);
    KCHECK(St == STATUS_SUCCESS && Disp->Pfn.Used[0] == 3u && Disp->Pfn.Destroyed[0] == 1 &&
           Disp->Pfn.Entry[1].Target == RKG_DISP_PFN_FREE && Disp->Pfn.Entry[1].NotificationID == 0u,
           "pfn destroy: status 0x%08lx, used %lu destroyed %ld, entry1 target %lu id %lu", St, Disp->Pfn.Used[0],
           Disp->Pfn.Destroyed[0], Disp->Pfn.Entry[1].Target, Disp->Pfn.Entry[1].NotificationID);
    St = RkgDispDestroyPeriodicFrameNotification(&Da);
    KCHECK(St == STATUS_INVALID_PARAMETER && (Disp->Pfn.RejectSeen[RKG_DISP_TGT_COUNT] & (1L << RKG_DISP_PFN_REJ_HANDLE)) != 0,
           "pfn destroy the same handle twice: status 0x%08lx, handle seen 0x%lx", St,
           Disp->Pfn.RejectSeen[RKG_DISP_TGT_COUNT]);
    Da.hNotification = (HANDLE)(ULONG_PTR)0x1234;
    St = RkgDispDestroyPeriodicFrameNotification(&Da);
    KCHECK(St == STATUS_INVALID_PARAMETER, "pfn destroy a foreign handle: status 0x%08lx", St);
    St = RkgDispDestroyPeriodicFrameNotification(NULL);
    KCHECK(St == STATUS_INVALID_PARAMETER, "pfn destroy(NULL): status 0x%08lx", St);

    // 恢复接管后重写有通知目标的 NUM1：端口 0 仍就绪、时序齐，比较行按帧开始行重算
    Disp->Pfn.FsLine[0] = 300u;
    (VOID)InterlockedExchange(&Disp->Pfn.FsDirty, (LONG)RKG_DISP_PFN_BIT(0));
    (VOID)InterlockedExchange(&Disp->Pfn.Masked, 0);           // 重写入口假定停设备已经把镜像清干净过
    RkgDispPfnRearmLines(Disp);
    KCHECK(ExtLineFlagNum1(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 750u && Disp->Pfn.Entry[0].Line == 750u && Disp->Pfn.Entry[2].Line == 750u,
           "pfn rearm lines: line_flag %lu entry0 %lu entry2 %lu (want (300+1125-675)%%1125 = 750)",
           ExtLineFlagNum1(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)), Disp->Pfn.Entry[0].Line, Disp->Pfn.Entry[2].Line);

    // 停设备最后一步：清表、按句柄计数、等工作项（主机上没有工作项，直接返回）
    RkgDispPfnDestroy(Disp);
    KCHECK(Disp->Pfn.Entry[0].Target == RKG_DISP_PFN_FREE && Disp->Pfn.Entry[RKG_PFN_COUNT - 1u].Target == RKG_DISP_PFN_FREE &&
           Disp->Pfn.Used[0] == 0u && Disp->Pfn.Used[RKG_DISP_PORT1] == 0u && Disp->Pfn.WorkItem == NULL,
           "pfn destroy table: entry0 %lu entry%lu %lu used0 %lu used1 %lu workitem %p", Disp->Pfn.Entry[0].Target,
           (ULONG)(RKG_PFN_COUNT - 1u), Disp->Pfn.Entry[RKG_PFN_COUNT - 1u].Target, Disp->Pfn.Used[0],
           Disp->Pfn.Used[RKG_DISP_PORT1], (PVOID)Disp->Pfn.WorkItem);

    // 完整开关序列：口就绪首次创建当场先写 NUM1 再开 INT_EN；第二个同比较行通知不重复改 INT_EN；毁最后一个关断 INT_EN。
    {
      HANDLE H1 = NULL;
      HANDLE H2 = NULL;

      Disp->Irq.IrqEnable = 0u;
      Disp->Pfn.Masked = 0;
      Disp->Pfn.FsKnown = 0;
      Disp->Pfn.FsDirty = 0;
      Disp->Pfn.FsLine[0] = 0u;
      Disp->Pfn.FsUsed[0] = RKG_DISP_PFN_FS_UNSET;
      Disp->Pfn.FsLogged[0] = RKG_DISP_PFN_FS_UNSET;
      kshim_mmio_poke32(LinePa0, 0u);
      kshim_mmio_poke32(IntEnPa0, 0u);
      RtlZeroMemory(&Ca, sizeof(Ca));
      Ca.hAdapter = (HANDLE)R.Dev;
      Ca.VidPnTargetId = RKG_DISP_PORT0;
      Ca.NotificationID = 22;
      Ca.Time = 100000ull;
      Mark = kshim_mmio_trace_count();
      St = RkgDispCreatePeriodicFrameNotification(&Ca);
      H1 = Ca.hNotification;
      Num1Wr = kshim_mmio_find_write(LinePa0, RKG_PFN_LINE_FLAG_NUM1, Mark);
      IntEnWr = kshim_mmio_find_write(IntEnPa0, RKG_DISP_VOP2_INT_LINE_FLAG1, Mark);
      KCHECK(St == STATUS_SUCCESS && H1 != NULL && Disp->Pfn.Used[RKG_DISP_PORT0] == 1u &&
             Disp->Pfn.Entry[0].Line == 450u && ExtLineFlagNum1(Vp0) == 450u &&
             (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) != 0u &&
             (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) != 0u &&
             Num1Wr >= 0 && IntEnWr > Num1Wr,
             "pfn ready first create: status 0x%08lx handle %p used %lu line %lu line_flag %lu num1 write %ld int_en write %ld "
             "irqenable 0x%02lx int_en 0x%08lx", St, H1, Disp->Pfn.Used[RKG_DISP_PORT0], Disp->Pfn.Entry[0].Line,
             ExtLineFlagNum1(Vp0), Num1Wr, IntEnWr, Disp->Irq.IrqEnable, kshim_mmio_peek32(IntEnPa0));

      Mark = kshim_mmio_trace_count();
      St = RkgDispCreatePeriodicFrameNotification(&Ca);
      H2 = Ca.hNotification;
      KCHECK(St == STATUS_SUCCESS && H2 != NULL && H2 != H1 && Disp->Pfn.Used[RKG_DISP_PORT0] == 2u &&
             kshim_mmio_find_write(IntEnPa0, 0, Mark) < 0 &&
             (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) != 0u &&
             (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) != 0u,
             "pfn ready second same line: status 0x%08lx h1 %p h2 %p used %lu int_en writes %lu irqenable 0x%02lx int_en 0x%08lx",
             St, H1, H2, Disp->Pfn.Used[RKG_DISP_PORT0], ExtWritesAt(IntEnPa0, Mark), Disp->Irq.IrqEnable,
             kshim_mmio_peek32(IntEnPa0));

      RtlZeroMemory(&Da, sizeof(Da));
      Da.hAdapter = (HANDLE)R.Dev;
      Da.hNotification = H2;
      St = RkgDispDestroyPeriodicFrameNotification(&Da);
      KCHECK(St == STATUS_SUCCESS && Disp->Pfn.Used[RKG_DISP_PORT0] == 1u &&
             (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) != 0u &&
             (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) != 0u,
             "pfn destroy one of two: status 0x%08lx used %lu irqenable 0x%02lx int_en 0x%08lx", St,
             Disp->Pfn.Used[RKG_DISP_PORT0], Disp->Irq.IrqEnable, kshim_mmio_peek32(IntEnPa0));

      Mark = kshim_mmio_trace_count();
      Da.hNotification = H1;
      St = RkgDispDestroyPeriodicFrameNotification(&Da);
      KCHECK(St == STATUS_SUCCESS && Disp->Pfn.Used[RKG_DISP_PORT0] == 0u &&
             (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) == 0u &&
             (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) == 0u &&
             kshim_mmio_find_write(IntEnPa0, 0u, Mark) >= 0,
             "pfn destroy last: status 0x%08lx used %lu irqenable 0x%02lx int_en 0x%08lx int_en writes %lu", St,
             Disp->Pfn.Used[RKG_DISP_PORT0], Disp->Irq.IrqEnable, kshim_mmio_peek32(IntEnPa0), ExtWritesAt(IntEnPa0, Mark));

      // 口已就绪但没有有效时序（LineValid == 0）：首次创建登记成功，NUM1 与 INT_EN 行标志 1 都不写（INT_EN 仍关闭）。
      {
        uint32_t SavedPclk = Disp->Vrr[RKG_DISP_PORT0].PclkKhz;

        Disp->Vrr[RKG_DISP_PORT0].PclkKhz = 0u;
        Disp->Irq.IrqEnable = 0u;
        kshim_mmio_poke32(LinePa0, 0u);
        kshim_mmio_poke32(IntEnPa0, 0u);
        RtlZeroMemory(&Ca, sizeof(Ca));
        Ca.hAdapter = (HANDLE)R.Dev;
        Ca.VidPnTargetId = RKG_DISP_PORT0;
        Ca.NotificationID = 23;
        Ca.Time = 100000ull;
        Mark = kshim_mmio_trace_count();
        St = RkgDispCreatePeriodicFrameNotification(&Ca);
        KCHECK(St == STATUS_SUCCESS && Ca.hNotification != NULL && Disp->Pfn.Used[RKG_DISP_PORT0] == 1u &&
               Disp->Pfn.Entry[0].Line == 0u &&
               (RkgDispReadyMask(Disp) & RKG_DISP_PFN_BIT(RKG_DISP_PORT0)) != 0u &&
               (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) == 0u &&
               (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) == 0u &&
               kshim_mmio_find_write(IntEnPa0, 0u, Mark) < 0 &&
               kshim_mmio_find_write(LinePa0, RKG_PFN_LINE_FLAG_NUM1, Mark) < 0,
               "pfn no timing first create: status 0x%08lx used %lu entry line %lu ready 0x%lx irqenable 0x%02lx int_en 0x%08lx "
               "int_en writes %lu", St, Disp->Pfn.Used[RKG_DISP_PORT0], Disp->Pfn.Entry[0].Line, RkgDispReadyMask(Disp),
               Disp->Irq.IrqEnable, kshim_mmio_peek32(IntEnPa0), ExtWritesAt(IntEnPa0, Mark));
        Da.hNotification = Ca.hNotification;
        St = RkgDispDestroyPeriodicFrameNotification(&Da);
        KCHECK(St == STATUS_SUCCESS && Disp->Pfn.Used[RKG_DISP_PORT0] == 0u,
               "pfn no timing destroy: status 0x%08lx used %lu", St, Disp->Pfn.Used[RKG_DISP_PORT0]);
        Disp->Vrr[RKG_DISP_PORT0].PclkKhz = SavedPclk;
      }

      // 时序齐全但口未就绪（不在出帧）：首次创建登记成功，NUM1 与 INT_EN 行标志 1 都不写（INT_EN 仍关闭）。
      {
        ULONG64 SavedScan = Disp->Post.FwScanPa;

        Disp->Post.FwScanPa = 0u;
        Disp->Irq.IrqEnable = 0u;
        kshim_mmio_poke32(LinePa0, 0u);
        kshim_mmio_poke32(IntEnPa0, 0u);
        RtlZeroMemory(&Ca, sizeof(Ca));
        Ca.hAdapter = (HANDLE)R.Dev;
        Ca.VidPnTargetId = RKG_DISP_PORT0;
        Ca.NotificationID = 24;
        Ca.Time = 100000ull;
        Mark = kshim_mmio_trace_count();
        St = RkgDispCreatePeriodicFrameNotification(&Ca);
        KCHECK(St == STATUS_SUCCESS && Ca.hNotification != NULL && Disp->Pfn.Used[RKG_DISP_PORT0] == 1u &&
               Disp->Pfn.Entry[0].Line == 450u &&
               (RkgDispReadyMask(Disp) & RKG_DISP_PFN_BIT(RKG_DISP_PORT0)) == 0u &&
               (Disp->Irq.IrqEnable & RKG_DISP_IRQ_LINE1(RKG_DISP_PORT0)) == 0u &&
               (kshim_mmio_peek32(IntEnPa0) & RKG_DISP_VOP2_INT_LINE_FLAG1) == 0u &&
               kshim_mmio_find_write(IntEnPa0, 0u, Mark) < 0 &&
               kshim_mmio_find_write(LinePa0, RKG_PFN_LINE_FLAG_NUM1, Mark) < 0,
               "pfn not ready first create: status 0x%08lx used %lu entry line %lu ready 0x%lx irqenable 0x%02lx int_en 0x%08lx "
               "int_en writes %lu", St, Disp->Pfn.Used[RKG_DISP_PORT0], Disp->Pfn.Entry[0].Line, RkgDispReadyMask(Disp),
               Disp->Irq.IrqEnable, kshim_mmio_peek32(IntEnPa0), ExtWritesAt(IntEnPa0, Mark));
        Da.hNotification = Ca.hNotification;
        St = RkgDispDestroyPeriodicFrameNotification(&Da);
        KCHECK(St == STATUS_SUCCESS && Disp->Pfn.Used[RKG_DISP_PORT0] == 0u,
               "pfn not ready destroy: status 0x%08lx used %lu", St, Disp->Pfn.Used[RKG_DISP_PORT0]);
        Disp->Post.FwScanPa = SavedScan;
      }
    }
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 17a. 第一个口输出状态的唯一写者（dispout_port0.c） ------------------------------------------------------------
// RkgDispPort0OutSet 只写不是 RKG_DISP_PORT0_KEEP 的那一项，两项的读者（RkgDispPort0NotScanning 与就绪掩码
// RkgDispReadyMask 的 bit0）跟着变。搭法同 TestPfn：ExtRigUp 之后 ExtPfnReady（固件扫描地址可用、两项清 0），
// 这时就绪掩码的 bit0 为 1。
static VOID TestPort0OutSet(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-port0-out-set");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    uint32_t Bit0 = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
    LONG Off;
    LONG Stb;

    ExtPfnReady(&R);
    KCHECK((RkgDispReadyMask(Disp) & Bit0) != 0u,
           "port0 out set rig: ready mask 0x%lx has port 0 with both fields 0", RkgDispReadyMask(Disp));

    RkgDispPort0OutSet(Disp, 1, RKG_DISP_PORT0_KEEP);
    Off = InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0);
    Stb = InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0);
    KCHECK(Off == 1 && Stb == 0 && RkgDispPort0NotScanning(Disp) && (RkgDispReadyMask(Disp) & Bit0) == 0u,
           "port0 out set (1, keep): leftoff %ld (want 1) standby %ld (want 0) not scanning %u ready 0x%lx",
           Off, Stb, RkgDispPort0NotScanning(Disp), RkgDispReadyMask(Disp));

    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 1);
    Off = InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0);
    Stb = InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0);
    KCHECK(Off == 1 && Stb == 1, "port0 out set (keep, 1): leftoff %ld (want 1) standby %ld (want 1)", Off, Stb);

    RkgDispPort0OutSet(Disp, 0, RKG_DISP_PORT0_KEEP);
    Off = InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0);
    Stb = InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0);
    KCHECK(Off == 0 && Stb == 1 && (RkgDispReadyMask(Disp) & Bit0) == 0u,
           "port0 out set (0, keep): leftoff %ld (want 0) standby %ld (want 1) ready 0x%lx", Off, Stb,
           RkgDispReadyMask(Disp));

    RkgDispPort0OutSet(Disp, RKG_DISP_PORT0_KEEP, 0);
    Off = InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0);
    Stb = InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0);
    KCHECK(Off == 0 && Stb == 0 && (RkgDispReadyMask(Disp) & Bit0) != 0u,
           "port0 out set (keep, 0): leftoff %ld standby %ld (want 0, 0) ready 0x%lx (want port 0 back)", Off, Stb,
           RkgDispReadyMask(Disp));

    RkgDispPort0OutSet(NULL, 1, 1);
    KCHECK(InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) == 0 &&
           InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0) == 0,
           "port0 out set (NULL, 1, 1) does nothing: leftoff %ld standby %ld",
           InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
           InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0));
    RkgDispPort0OutSet(Disp, 0, 0);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// 源文扫描：两个字段（Port0LeftOff、Port0VpStandby）在 driver\ 的源文件里只有 dispout_port0.c 写。先把注释、字符串
// 与字符常量换成空格（换行留着，行号不变），再找整词（前后都不是标识符字符）。下面三种算"写"：
//   (a) 词在某个 Interlocked*( 调用的第一个实参里（数到括号深度 0 的第一个 , 或 )），函数名不是
//       InterlockedCompareExchange；
//   (b) 函数名是 InterlockedCompareExchange，但后两个实参不是 0, 0（忽略空白）；
//   (c) 不在 Interlocked* 的第一个实参里，词后面跳过空白是 =（后面不是 =）、++、-- 或复合赋值，或者它所在的
//       成员访问链（a->b.c）前面是 ++ / --。
static const char *const g_ExtP0Fields[2] = { "Port0LeftOff", "Port0VpStandby" };

static BOOLEAN ExtP0IsId(char C)
{
  return (BOOLEAN)((C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_');
}

// 就地把注释、字符串与字符常量换成空格；换行保留（块注释与续行里的也保留）。
static VOID ExtP0Strip(char *S, size_t N)
{
  size_t i = 0;

  while (i < N) {
    if (S[i] == '/' && i + 1 < N && S[i + 1] == '/') {
      while (i < N && S[i] != '\n') {
        S[i++] = ' ';
      }
    } else if (S[i] == '/' && i + 1 < N && S[i + 1] == '*') {
      S[i++] = ' ';
      S[i++] = ' ';
      while (i < N && !(S[i] == '*' && i + 1 < N && S[i + 1] == '/')) {
        if (S[i] != '\n') {
          S[i] = ' ';
        }
        i++;
      }
      if (i < N) {
        S[i++] = ' ';
        S[i++] = ' ';
      }
    } else if (S[i] == '"' || S[i] == '\'') {
      char Q = S[i];

      S[i++] = ' ';
      while (i < N && S[i] != Q && S[i] != '\n') {
        if (S[i] == '\\' && i + 1 < N) {
          S[i++] = ' ';
          if (S[i] == '\n') {
            i++;
            continue;
          }
        }
        S[i++] = ' ';
      }
      if (i < N && S[i] == Q) {
        S[i++] = ' ';
      }
    } else {
      i++;
    }
  }
}

static size_t ExtP0SkipWs(const char *S, size_t N, size_t i)
{
  while (i < N && (S[i] == ' ' || S[i] == '\t' || S[i] == '\r' || S[i] == '\n')) {
    i++;
  }
  return i;
}

// 从开括号的下一格起把实参切成至多 3 段（括号深度 0 的逗号），回实参个数；*End 是配对的右括号位置（找不到回 N）。
static ULONG ExtP0Args(const char *S, size_t N, size_t Open, size_t Beg[3], size_t Len[3], size_t *End)
{
  size_t i = Open + 1;
  size_t Start = i;
  ULONG Count = 0;
  LONG Depth = 0;

  while (i < N) {
    char C = S[i];

    if (C == '(' || C == '[' || C == '{') {
      Depth++;
    } else if ((C == ')' || C == ']' || C == '}') && Depth > 0) {
      Depth--;
    } else if ((C == ',' || C == ')') && Depth == 0) {
      if (Count < 3) {
        Beg[Count] = Start;
        Len[Count] = i - Start;
      }
      Count++;
      Start = i + 1;
      if (C == ')') {
        *End = i;
        return Count;
      }
    }
    i++;
  }
  *End = N;
  return Count;
}

// 一段文字去掉空白之后是否正好是 "0"。
static BOOLEAN ExtP0IsZero(const char *S, size_t Len)
{
  size_t i;
  ULONG Zeros = 0;

  for (i = 0; i < Len; i++) {
    if (S[i] == '0') {
      Zeros++;
    } else if (S[i] != ' ' && S[i] != '\t' && S[i] != '\r' && S[i] != '\n') {
      return FALSE;
    }
  }
  return (BOOLEAN)(Zeros == 1u);
}

static BOOLEAN ExtP0HasWord(const char *S, size_t Beg, size_t Len, const char *W)
{
  size_t Wl = strlen(W);
  size_t i;

  for (i = Beg; i + Wl <= Beg + Len; i++) {
    if (memcmp(S + i, W, Wl) == 0 && (i == 0 || !ExtP0IsId(S[i - 1])) && !ExtP0IsId(S[i + Wl])) {
      return TRUE;
    }
  }
  return FALSE;
}

// 词在 At 处：(c) 那几种写法。
static BOOLEAN ExtP0AssignAt(const char *S, size_t N, size_t At, size_t Wl)
{
  size_t j = ExtP0SkipWs(S, N, At + Wl);
  size_t k;

  if (j < N && S[j] == '=' && !(j + 1 < N && S[j + 1] == '=')) {
    return TRUE;
  }
  if (j + 1 < N && ((S[j] == '+' && S[j + 1] == '+') || (S[j] == '-' && S[j + 1] == '-'))) {
    return TRUE;
  }
  if (j + 1 < N && S[j + 1] == '=' && strchr("+-*/%&|^", S[j]) != NULL) {
    return TRUE;
  }
  if (j + 2 < N && S[j + 2] == '=' && ((S[j] == '<' && S[j + 1] == '<') || (S[j] == '>' && S[j + 1] == '>'))) {
    return TRUE;
  }
  // 往前跳过成员访问链（a->b.c 与下标、调用括号），再看前面是不是 ++ / --。
  k = At;
  for (;;) {
    while (k > 0 && (S[k - 1] == ' ' || S[k - 1] == '\t' || S[k - 1] == '\r' || S[k - 1] == '\n')) {
      k--;
    }
    if (k >= 2 && S[k - 1] == '>' && S[k - 2] == '-') {
      k -= 2;
    } else if (k >= 1 && S[k - 1] == '.') {
      k -= 1;
    } else {
      break;
    }
    while (k > 0 && (S[k - 1] == ' ' || S[k - 1] == '\t' || S[k - 1] == '\r' || S[k - 1] == '\n')) {
      k--;
    }
    while (k > 0 && (S[k - 1] == ']' || S[k - 1] == ')')) {
      LONG Depth = 0;

      do {
        if (S[k - 1] == ']' || S[k - 1] == ')') {
          Depth++;
        } else if (S[k - 1] == '[' || S[k - 1] == '(') {
          Depth--;
        }
        k--;
      } while (k > 0 && Depth > 0);
    }
    while (k > 0 && ExtP0IsId(S[k - 1])) {
      k--;
    }
  }
  return (BOOLEAN)(k >= 2 && ((S[k - 1] == '+' && S[k - 2] == '+') || (S[k - 1] == '-' && S[k - 2] == '-')));
}

// 扫一段已去掉注释与字符串的文字，回"写"的处数；Name 非空时每一处打一行 文件:行（Report 为 TRUE 时记 FAIL）。
static ULONG ExtP0ScanText(const char *S, size_t N, const char *Name, BOOLEAN Report)
{
  ULONG Writes = 0;
  ULONG f;

  for (f = 0; f < 2u; f++) {
    const char *W = g_ExtP0Fields[f];
    size_t Wl = strlen(W);
    size_t i;

    for (i = 0; i + Wl <= N; i++) {
      BOOLEAN InArg0 = FALSE;
      BOOLEAN IsWrite = FALSE;
      size_t p;

      if (memcmp(S + i, W, Wl) != 0 || (i > 0 && ExtP0IsId(S[i - 1])) || (i + Wl < N && ExtP0IsId(S[i + Wl]))) {
        continue;
      }
      // 找包住这个词的 Interlocked*( 调用：从词往前数，第一个没配对的开括号前面是不是 Interlocked 开头的名字。
      {
        LONG Depth = 0;

        for (p = i; p > 0; p--) {
          char C = S[p - 1];

          if (C == ')' || C == ']' || C == '}') {
            Depth++;
          } else if (C == '[' || C == '{') {
            if (Depth == 0) {
              break;
            }
            Depth--;
          } else if (C == '(') {
            if (Depth > 0) {
              Depth--;
            } else {
              size_t Open = p - 1;
              size_t e = Open;
              size_t b;

              while (e > 0 && (S[e - 1] == ' ' || S[e - 1] == '\t')) {
                e--;
              }
              b = e;
              while (b > 0 && ExtP0IsId(S[b - 1])) {
                b--;
              }
              if (e - b >= 11u && memcmp(S + b, "Interlocked", 11) == 0) {
                size_t Beg[3] = { 0 };
                size_t Len[3] = { 0 };
                size_t End = N;
                ULONG Argc = ExtP0Args(S, N, Open, Beg, Len, &End);

                if (Argc >= 1u && i >= Beg[0] && i < Beg[0] + Len[0]) {
                  BOOLEAN Cmp = (BOOLEAN)(e - b == 26u && memcmp(S + b, "InterlockedCompareExchange", 26) == 0);

                  InArg0 = TRUE;
                  IsWrite = Cmp ? (BOOLEAN)!(Argc == 3u && ExtP0IsZero(S + Beg[1], Len[1]) &&
                                             ExtP0IsZero(S + Beg[2], Len[2]))
                                : TRUE;
                }
              }
              break;
            }
          } else if (C == ';' && Depth == 0) {
            break;
          }
        }
      }
      if (!InArg0) {
        IsWrite = ExtP0AssignAt(S, N, i, Wl);
      }
      if (IsWrite) {
        Writes++;
        if (Name != NULL) {
          ULONG Line = 1;
          size_t q;

          for (q = 0; q < i; q++) {
            if (S[q] == '\n') {
              Line++;
            }
          }
          if (Report) {
            KCHECK(FALSE, "second writer of %s at driver\\%s:%lu (only dispout_port0.c may write it)", W, Name, Line);
          } else {
            printf("  note port0 writer driver\\%s:%lu %s\n", Name, Line, W);
          }
        }
      }
    }
  }
  return Writes;
}

static ULONG ExtP0ScanSample(const char *Text)
{
  size_t N = strlen(Text);
  char *S = (char *)malloc(N + 1u);
  ULONG Writes;

  if (S == NULL) {
    return 0xFFFFFFFFu;
  }
  memcpy(S, Text, N + 1u);
  ExtP0Strip(S, N);
  Writes = ExtP0ScanText(S, N, NULL, FALSE);
  free(S);
  return Writes;
}

// 读入整个文件、去掉注释与字符串后扫描；读不出回 0xFFFFFFFF。
static ULONG ExtP0ScanFile(const char *Path, const char *Name, BOOLEAN Report)
{
  FILE *F = fopen(Path, "rb");
  long Size;
  char *S;
  ULONG Writes;

  if (F == NULL) {
    return 0xFFFFFFFFu;
  }
  if (fseek(F, 0, SEEK_END) != 0 || (Size = ftell(F)) < 0 || fseek(F, 0, SEEK_SET) != 0) {
    fclose(F);
    return 0xFFFFFFFFu;
  }
  S = (char *)malloc((size_t)Size + 1u);
  if (S == NULL || fread(S, 1, (size_t)Size, F) != (size_t)Size) {
    free(S);
    fclose(F);
    return 0xFFFFFFFFu;
  }
  fclose(F);
  S[Size] = '\0';
  ExtP0Strip(S, (size_t)Size);
  Writes = ExtP0ScanText(S, (size_t)Size, Name, Report);
  free(S);
  return Writes;
}

// 仓库根从 __FILE__ 推（抄自 test_inf_hardwareinfo.c 的 RepoPath）：本文件在 <仓库根>\test\kshim\ 下，砍掉最后三段
// （test、kshim、本文件名）就是仓库根。cl 收到的源文件是绝对路径（run-kshim.ps1 用 Join-Path 拼），所以与运行目录无关；
// run-kshim.ps1 起子进程时不设工作目录，不能靠当前目录。
static int ExtRepoPath(char *Out, size_t OutLen, const char *Rel)
{
  const char *f = __FILE__;
  const char *Sep[64];
  int Count = 0;
  int i;
  size_t n;

  for (i = 0; f[i]; i++) {
    if ((f[i] == '\\' || f[i] == '/') && Count < (int)(sizeof Sep / sizeof Sep[0])) Sep[Count++] = f + i;
  }
  if (Count < 3) return 0;
  n = (size_t)(Sep[Count - 3] - f);
  if (n + strlen(Rel) + 2 > OutLen) return 0;
  memcpy(Out, f, n);
  Out[n] = '\\';
  memcpy(Out + n + 1, Rel, strlen(Rel) + 1);
  return 1;
}

static VOID TestPort0SingleWriter(VOID)
{
  static const char *const Zero[] = {
    "// Disp->Port0LeftOff = 1;\n",
    "/* Port0VpStandby = 1 */ x = 0;\n",
    "PCSTR s = \"Port0LeftOff = 1\";\n",
    "c = '='; v = InterlockedCompareExchange(&D->Port0LeftOff, 0, 0);\n",
    "v = (ULONG)InterlockedCompareExchange(&D->Port0VpStandby,\n   0 ,  0 );\n",
    "Disp->Port0LeftOffX = 1;\n",
    "if (Disp->Port0LeftOff == 0) { }\n",
    "volatile LONG Port0LeftOff;\n",
    "RkgDispCalcPort0NotScanning(a, Port0LeftOff, Port0VpStandby);\n",
  };
  static const char *const One[] = {
    "(VOID)InterlockedExchange(&Disp->Port0VpStandby, 1);\n",
    "Disp->Port0LeftOff = 0;\n",
    "v = InterlockedCompareExchange(&D->Port0LeftOff, 1, 0);\n",
    "(VOID)InterlockedExchange((volatile LONG *)&Disp->Port0LeftOff, Lit ? 0 : 1);\n",
    "Disp->Port0VpStandby |= 1;\n",
    "++Disp->Port0LeftOff;\n",
    "R->Disp->Port0VpStandby--;\n",
  };
  char Root[520];
  char Path[520];
  ULONG i;

  KmdCaseBegin("dispext-port0-single-writer");
  for (i = 0; i < RTL_NUMBER_OF(Zero); i++) {
    ULONG W = ExtP0ScanSample(Zero[i]);

    KCHECK(W == 0u, "port0 writer scanner: sample %lu of the no-write set counts 0 (found %lu)", i, W);
  }
  for (i = 0; i < RTL_NUMBER_OF(One); i++) {
    ULONG W = ExtP0ScanSample(One[i]);

    KCHECK(W == 1u, "port0 writer scanner: sample %lu of the one-write set counts 1 (found %lu)", i, W);
  }

  if (!ExtRepoPath(Root, sizeof(Root), "driver\\") || !ExtRepoPath(Path, sizeof(Path), "driver\\dispout.h") ||
      _access(Path, 0) != 0) {
    KCHECK(FALSE, "port0 writer scan: repo root from __FILE__ %s, driver\\dispout.h at %s cannot be opened", __FILE__,
           Path);
  } else {
    ULONG Files = 0;
    ULONG CFiles = 0;
    ULONG Others = 0;
    ULONG Own = 0xFFFFFFFFu;
    ULONG Unread = 0;
    ULONG Pass;

    for (Pass = 0; Pass < 2u; Pass++) {
      struct _finddata_t Fd;
      intptr_t H;

      _snprintf_s(Path, sizeof(Path), _TRUNCATE, "%s%s", Root, (Pass == 0u) ? "*.c" : "*.h");
      H = _findfirst(Path, &Fd);
      if (H == -1) {
        continue;
      }
      do {
        BOOLEAN IsOwn = (BOOLEAN)(_stricmp(Fd.name, "dispout_port0.c") == 0);
        ULONG W;

        _snprintf_s(Path, sizeof(Path), _TRUNCATE, "%s%s", Root, Fd.name);
        W = ExtP0ScanFile(Path, Fd.name, (BOOLEAN)!IsOwn);
        Files++;
        if (Pass == 0u) {
          CFiles++;
        }
        if (W == 0xFFFFFFFFu) {
          Unread++;
          KCHECK(FALSE, "port0 writer scan: cannot read %s", Path);
        } else if (IsOwn) {
          Own = W;
        } else {
          Others += W;
        }
      } while (_findnext(H, &Fd) == 0);
      _findclose(H);
    }
    KCHECK(CFiles >= 100u && Own != 0xFFFFFFFFu && Unread == 0u,
           "port0 writer scan saw the driver tree: %lu .c of %lu file(s) under %s (want >= 100 .c), dispout_port0.c %s, "
           "%lu unreadable", CFiles, Files, Root, (Own != 0xFFFFFFFFu) ? "found" : "MISSING", Unread);
    KCHECK(Own == 2u, "port0 writer scan: dispout_port0.c has exactly 2 writes (RkgDispPort0OutSet), found %lu", Own);
    KCHECK(Others == 0u, "port0 writer scan: %lu write(s) of Port0LeftOff/Port0VpStandby outside dispout_port0.c",
           Others);
  }
  KmdCaseEnd();
}

// 可变刷新率的状态切换与边界结果（dispout_vrr.c）：建上下文的初值、清空点的两种保留时序、
// 帧开始的两条写回路径、一笔不撕裂翻页。全部按 Vrr[] 字段与 DSP_VTOTAL_VS_END 的写回值判定。
static VOID TestVrrState(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-vrr-state-machine");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_DISP_VRR_PORT *P = &Disp->Vrr[RKG_DISP_PORT0];
    ULONG Target;

    // 建上下文时的初值：三个口都已记成"还没有名义时序"（Stale = 1）
    KCHECK(P->Stale == 1u && P->Mode == RKG_VRR_MODE_NOMINAL &&
           Disp->Vrr[1].Stale == 1u && Disp->Vrr[RKG_DISP_VRR_TARGETS - 1u].Stale == 1u,
           "vrr init: port0 stale %lu mode %lu, port1 stale %lu, last stale %lu", P->Stale, P->Mode, Disp->Vrr[1].Stale,
           Disp->Vrr[RKG_DISP_VRR_TARGETS - 1u].Stale);

    ExtPfnReady(&R);
    P->Stale = 0u;
    P->Mode = RKG_VRR_MODE_VARIABLE;
    P->CurVtotal = 1406u;
    P->FsWrite = 2250u;
    P->FsWriteValid = 1u;
    Disp->Vrr[1].Mode = RKG_VRR_MODE_VARIABLE;
    Disp->Vrr[1].Stale = 0u;
    Disp->Vrr[1].FsWrite = 990u;
    Disp->Vrr[1].FsWriteValid = 1u;
    Disp->Vrr[1].Vnom = 1125u;

    // 两个口一起清成名义模式（目标号越界 = 全部）：置过期位、清掉帧开始待写值
    RkgDispVrrReset(Disp, RKG_DISP_VRR_TARGETS, FALSE, RKG_DISP_VRR_RESET_TDR);
    KCHECK(P->Mode == RKG_VRR_MODE_NOMINAL && P->Stale == 1u && P->CurVtotal == 0u && P->FsWriteValid == 0u &&
           P->FsWrite == 0u && (P->ResetSeen & (1u << RKG_DISP_VRR_RESET_TDR)) != 0u &&
           Disp->Vrr[1].Mode == RKG_VRR_MODE_NOMINAL && Disp->Vrr[1].Stale == 1u &&
           (Disp->Vrr[1].ResetSeen & (1u << RKG_DISP_VRR_RESET_TDR)) != 0u,
           "vrr reset all: port0 mode %lu stale %lu curvtotal %lu fswrite %lu valid %lu seen 0x%lx, port1 stale %lu "
           "seen 0x%lx", P->Mode, P->Stale, P->CurVtotal, P->FsWrite, P->FsWriteValid, P->ResetSeen, Disp->Vrr[1].Stale,
           Disp->Vrr[1].ResetSeen);
    // 原因码越界：入口直接返回，模式、过期位与原因位都不动
    {
      ULONG Seen0 = P->ResetSeen;
      ULONG Stale0 = P->Stale;

      RkgDispVrrReset(Disp, RKG_DISP_PORT0, FALSE, RKG_DISP_VRR_RESET_COUNT);
      KCHECK(P->ResetSeen == Seen0 && P->Stale == Stale0 && P->Mode == RKG_VRR_MODE_NOMINAL,
             "vrr reset with an out-of-range reason is a no-op: seen 0x%lx -> 0x%lx stale %lu -> %lu mode %lu", Seen0,
             P->ResetSeen, Stale0, P->Stale, P->Mode);
    }

    // 保留时序的一次（超时恢复）：模式回名义、不改过期位与当前值，只记下"下一次帧开始写名义总行数"
    P->Stale = 0u;
    P->Mode = RKG_VRR_MODE_VARIABLE;
    P->CurVtotal = 1406u;
    P->FsWrite = 0u;
    P->FsWriteValid = 0u;
    RkgDispVrrReset(Disp, RKG_DISP_PORT0, TRUE, RKG_DISP_VRR_RESET_HANDBACK);
    KCHECK(P->Mode == RKG_VRR_MODE_NOMINAL && P->Stale == 0u && P->CurVtotal == 1406u && P->FsWrite == 1125u &&
           P->FsWriteValid == 1u && (P->ResetSeen & (1u << RKG_DISP_VRR_RESET_HANDBACK)) != 0u,
           "vrr reset keeping timing: mode %lu stale %lu curvtotal %lu fswrite %lu valid %lu seen 0x%lx", P->Mode,
           P->Stale, P->CurVtotal, P->FsWrite, P->FsWriteValid, P->ResetSeen);

    // 帧开始：待写值先取走（写成功后清掉待写位），写进去的是名义总行数
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_CTRL_STATUS(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0))), 0u);
    RkgDispVrrOnFrameStart(Disp, RKG_DISP_PORT0);
    KCHECK(P->FsWriteValid == 0u && P->FsWrite == 0u && P->Stale == 0u && ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 1125u &&
           (kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))) & RKG_DISP_VOP2_VP_VTOTAL_IMD) != 0u,
           "vrr frame start writes the nominal total: fswrite %lu valid %lu stale %lu vtotal %lu (word 0x%08lx)",
           P->FsWrite, P->FsWriteValid, P->Stale, ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)),
           kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))));

    // 固定模式：每帧帧开始都写同一条可达帧长，成功才计一次
    P->Mode = RKG_VRR_MODE_FIXED;
    P->Stale = 0u;
    P->FsWrite = 1406u;
    P->FsWriteValid = 1u;
    P->CntFixed = 0u;
    RkgDispVrrOnFrameStart(Disp, RKG_DISP_PORT0);
    KCHECK(P->CntFixed == 1u && ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 1406u && P->FsWriteValid == 1u && P->FsWrite == 1406u,
           "vrr fixed frame start: fixed count %lu vtotal %lu fswrite valid %lu value %lu", P->CntFixed,
           ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)), P->FsWriteValid, P->FsWrite);

    // 过期时一笔都不写：计数走 stale skips
    P->Stale = 1u;
    P->CntStaleSkips = 0u;
    P->CurVtotal = 0u;
    KCHECK(RkgDispVrrWriteVtotal(Disp, RKG_DISP_PORT0, 2250u) == FALSE && P->CntStaleSkips == 1u && P->CurVtotal == 0u &&
           ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 1406u,
           "vrr write while stale: refused, stale skips %lu curvtotal %lu vtotal still %lu", P->CntStaleSkips,
           P->CurVtotal, ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)));

    // 一笔不撕裂翻页：进入可变模式、按当前行写这一帧的总行数、下一帧从最长帧开始
    RkgDispVrrReset(Disp, RKG_DISP_PORT0, FALSE, RKG_DISP_VRR_RESET_DESTROY);
    P->Vnom = 1125u;
    P->VtotalMax = 2250u;
    P->PclkKhz = 148500u;
    P->Htotal = 2200u;
    P->VsEnd = 5u;
    P->Stale = 0u;
    P->Mode = RKG_VRR_MODE_NOMINAL;
    P->CntNoTear = 0u;
    P->CntWroteLineGuard = 0u;
    P->CntWroteNominal = 0u;
    P->CurVtotal = 0u;
    P->FsWrite = 0u;
    P->FsWriteValid = 0u;
    kshim_mmio_poke32(VOP2_REG(RKG_DISP_VOP2_SYS_CTRL_STATUS(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0))), 0u);
    RkgDispVrrOnFlip(Disp, RKG_DISP_PORT0, TRUE, 0u);
    KCHECK(P->Mode == RKG_VRR_MODE_VARIABLE && P->FsWriteValid == 1u && P->FsWrite == 2250u && P->CntNoTear == 1u &&
           P->CurVtotal == 1125u && P->CntWroteNominal == 1u && P->CntWroteLineGuard == 0u &&
           (kshim_mmio_peek32(VOP2_REG(RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)))) & RKG_DISP_VOP2_VP_VTOTAL_IMD) != 0u &&
           ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)) == 1125u,
           "vrr notear flip: mode %lu fswrite %lu valid %lu notear %lu curvtotal %lu wrote-nominal %lu wrote-line-guard "
           "%lu vtotal %lu", P->Mode, P->FsWrite, P->FsWriteValid, P->CntNoTear, P->CurVtotal, P->CntWroteNominal,
           P->CntWroteLineGuard, ExtLineFlagVtotal(RKG_DISP_VRR_TARGET_VP(RKG_DISP_PORT0)));

    // 不能拉长的口（最长帧 = 名义帧长）：翻页不动硬件，带时长时按"本口不支持"记一次原因
    Disp->Vrr[1].Stale = 0u;
    Disp->Vrr[1].Mode = RKG_VRR_MODE_NOMINAL;
    Disp->Vrr[1].Vnom = 1125u;
    Disp->Vrr[1].VtotalMax = 1125u;
    RkgDispVrrOnFlip(Disp, RKG_DISP_PORT1, TRUE, 16666u);
    KCHECK(Disp->Vrr[1].Mode == RKG_VRR_MODE_NOMINAL && Disp->Vrr[1].CurVtotal == 0u &&
           Disp->Vrr[1].FsWriteValid == 0u,
           "vrr flip on a non-extendable port: mode %lu curvtotal %lu fswrite valid %lu", Disp->Vrr[1].Mode,
           Disp->Vrr[1].CurVtotal, Disp->Vrr[1].FsWriteValid);

    // 复位进行中（ResetHold）：翻页整笔不动
    (VOID)InterlockedExchange(&Disp->Reset.ResetHold, 1);
    P->Mode = RKG_VRR_MODE_VARIABLE;
    P->FsWriteValid = 0u;
    RkgDispVrrOnFlip(Disp, RKG_DISP_PORT0, TRUE, 0u);
    KCHECK(P->Mode == RKG_VRR_MODE_VARIABLE && P->FsWriteValid == 0u,
           "vrr flip while resetting: mode %lu fswrite valid %lu", P->Mode, P->FsWriteValid);
    (VOID)InterlockedExchange(&Disp->Reset.ResetHold, 0);

    // 退出与提交同一时序的两条路径：有名义时序时退出、没有时按生效模式记一次
    Disp->Vrr[1].Vnom = 1125u;
    RkgDispVrrCommitSameTiming(Disp, RKG_DISP_PORT1);
    KCHECK(Disp->Vrr[1].Mode == RKG_VRR_MODE_NOMINAL && Disp->Vrr[1].Stale == 1u &&
           Disp->Vrr[1].FsWrite == 1125u && Disp->Vrr[1].FsWriteValid == 1u,
           "vrr commit same timing with a nominal timing exits: mode %lu stale %lu fswrite %lu valid %lu",
           Disp->Vrr[1].Mode, Disp->Vrr[1].Stale, Disp->Vrr[1].FsWrite, Disp->Vrr[1].FsWriteValid);
    Target = RKG_DISP_VRR_TARGETS - 1u;
    Disp->Vrr[Target].Vnom = 0u;
    Disp->Vrr[Target].Stale = 0u;
    Disp->Vrr[Target].FsWriteValid = 0u;
    Disp->Vrr[Target].WarnSeen = 0u;
    Disp->DpTgt.DpAppliedValid = 0u;
    Disp->Port1.Port1AppliedValid = 0u;
    Disp->Port0.Port0AppliedValid = 0u;
    RkgDispVrrCommitSameTiming(Disp, Target);
    KCHECK(Disp->Vrr[Target].Stale == 1u && Disp->Vrr[Target].FsWriteValid == 0u &&
           (Disp->Vrr[Target].WarnSeen & 2u) != 0,
           "vrr commit same timing without a nominal timing records the applied mode instead of exiting: stale %lu "
           "fsvalid %lu warnseen 0x%lx", Disp->Vrr[Target].Stale, Disp->Vrr[Target].FsWriteValid,
           Disp->Vrr[Target].WarnSeen);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 18. 呈现 GPU 拷贝（dispout_pblt.c）：合法帧与每一条拒绝分支 ------------------------------------------------
// 分配记录要经 RkgAllocQueryOpen 认得出，所以源与目的都按标准分配（影子表面）建一份、再走 RkgDxgkOpenAllocation
// 拿打开句柄——与系统在 Present 里交给驱动的两个 hDeviceSpecificAllocation 同一口径。
typedef struct {
  EXT_RIG        Rig;
  HANDLE         Device;             // RkgDxgkCreateDevice 回的设备句柄（Open/Close/Destroy 用）
  HANDLE         Alloc[4];           // 0 = 64x64 fmt 21、1 = 64x64 fmt 21、2 = 64x64 fmt 31、3 = 64x64 fmt 32
  HANDLE         Open[4];            // 打开句柄：0 = 源 21、1 = 目的 21、2 = 源 10 位、3 = 目的 RGBA
} PBLT_RIG;

static HANDLE g_PBltRigDevice;
static D3DKMT_HANDLE g_PBltDxg[4];
static HANDLE         g_PBltKmd[4];

static PVOID APIENTRY CALLBACK ExtPBltAcquire(IN_CONST_PDXGKARGCB_GETHANDLEDATA Q, PDXGKARG_RELEASE_HANDLE Rel)
{
  UNREFERENCED_PARAMETER(Rel);
  if (Q == NULL || Q->Type != DXGK_HANDLE_ALLOCATION) {
    return NULL;
  }
  for (ULONG i = 0u; i < 4u; i++) {
    if (Q->hObject == g_PBltDxg[i]) {
      return g_PBltKmd[i];
    }
  }
  return NULL;
}

static VOID APIENTRY CALLBACK ExtPBltRelease(IN_CONST_DXGKARGCB_RELEASEHANDLEDATA Rel)
{
  UNREFERENCED_PARAMETER(Rel);
}

static HANDLE ExtPBltAllocCreate(PGPU_DEVICE Dev, ULONG Index, ULONG W, ULONG H, ULONG Format)
{
  D3DKMDT_SHADOWSURFACEDATA sd;
  DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA g;
  UCHAR priv[256];
  DXGK_ALLOCATIONINFO ai;
  DXGKARG_CREATEALLOCATION ca;
  DXGK_OPENALLOCATIONINFO oi;
  DXGKARG_OPENALLOCATION oa;
  NTSTATUS st;

  RtlZeroMemory(&sd, sizeof(sd));
  sd.Width = W;
  sd.Height = H;
  sd.Format = (D3DDDIFORMAT)Format;
  RtlZeroMemory(&g, sizeof(g));
  g.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
  g.pCreateShadowSurfaceData = &sd;
  st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  if (NT_SUCCESS(st) && g.AllocationPrivateDriverDataSize <= sizeof(priv)) {
    g.pAllocationPrivateDriverData = priv;
    st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  }
  RtlZeroMemory(&ai, sizeof(ai));
  if (NT_SUCCESS(st)) {
    ai.pPrivateDriverData = priv;
    ai.PrivateDriverDataSize = g.AllocationPrivateDriverDataSize;
    RtlZeroMemory(&ca, sizeof(ca));
    ca.NumAllocations = 1;
    ca.pAllocationInfo = &ai;
    st = RkgDxgkCreateAllocation(Dev, &ca);
  }
  if (!NT_SUCCESS(st)) {
    return NULL;
  }
  g_PBltDxg[Index] = (D3DKMT_HANDLE)(0x100u + Index);
  g_PBltKmd[Index] = ai.hAllocation;
  RtlZeroMemory(&oi, sizeof(oi));
  oi.hAllocation = g_PBltDxg[Index];
  RtlZeroMemory(&oa, sizeof(oa));
  oa.NumAllocations = 1;
  oa.pOpenAllocation = &oi;
  st = RkgDxgkOpenAllocation(g_PBltRigDevice, &oa);
  if (!NT_SUCCESS(st)) {
    return NULL;
  }
  return oi.hDeviceSpecificAllocation;
}

static BOOLEAN ExtPBltRigUp(PBLT_RIG *B)
{
  DXGKARG_CREATEDEVICE cd;
  NTSTATUS st;
  static const ULONG kFmt[4] = { 21u, 21u, 31u, 32u };

  RtlZeroMemory(B, sizeof(*B));
  if (!ExtRigUp(&B->Rig)) {
    return FALSE;
  }
  B->Rig.Dev->Iface.DxgkCbAcquireHandleData = ExtPBltAcquire;
  B->Rig.Dev->Iface.DxgkCbReleaseHandleData = ExtPBltRelease;
  RtlZeroMemory(&cd, sizeof(cd));
  st = RkgDxgkCreateDevice(B->Rig.Dev, &cd);
  if (!NT_SUCCESS(st) || cd.hDevice == NULL) {
    return FALSE;
  }
  B->Device = cd.hDevice;
  g_PBltRigDevice = B->Device;
  for (ULONG i = 0u; i < 4u; i++) {
    B->Open[i] = ExtPBltAllocCreate(B->Rig.Dev, i, 64u, 64u, kFmt[i]);
    if (B->Open[i] == NULL) {
      return FALSE;
    }
    B->Alloc[i] = g_PBltKmd[i];
  }
  return TRUE;
}

static VOID ExtPBltRigDown(PBLT_RIG *B)
{
  if (B->Device != NULL) {
    HANDLE List[4] = { B->Open[0], B->Open[1], B->Open[2], B->Open[3] };
    DXGKARG_CLOSEALLOCATION cl;
    DXGKARG_DESTROYALLOCATION da;
    HANDLE AllocH[4] = { B->Alloc[0], B->Alloc[1], B->Alloc[2], B->Alloc[3] };

    RtlZeroMemory(&da, sizeof(da));
    da.NumAllocations = 1;
    for (ULONG k = 0u; k < 4u; k++) {
      HANDLE One = AllocH[k];

      da.pAllocationList = &One;
      NTSTATUS dst2 = RkgDxgkDestroyAllocation(B->Rig.Dev, &da);
      KCHECK(dst2 == STATUS_SUCCESS, "pblt destroy allocation %lu: status 0x%08lx handle %p", k, (ULONG)dst2, One);
    }
    RtlZeroMemory(&cl, sizeof(cl));
    cl.NumAllocations = 4;
    cl.pOpenHandleList = List;
    NTSTATUS cst = RkgDxgkCloseAllocation(B->Device, &cl);
    KCHECK(cst == STATUS_SUCCESS, "pblt close allocations: status 0x%08lx", (ULONG)cst);
    NTSTATUS dvd = RkgDxgkDestroyDevice(B->Device);
    KCHECK(dvd == STATUS_SUCCESS, "pblt destroy device: status 0x%08lx", (ULONG)dvd);
    B->Device = NULL;
  }
  ExtRigDown(&B->Rig);
}

#define PBLT_TEMPLATE_VA  0x0000000000100000ull
#define PBLT_SWAP_VA      0x0000000000200000ull
#define PBLT_SRC_VA       0x0000000001000000ull
#define PBLT_DST_VA       0x0000000002000000ull
#define PBLT_DMA_VA       0x0000800000010000ull

// 一帧合法的参数：两矩形同为 64x64、Blt、DMA 1 KiB、私有数据够 336 字节、登记第 1 版。
static VOID ExtPBltFill(PBLT_RIG *B, RKG_PRESENT_BLT_REG *Reg, RKG_DISP_BLT_PROBE *Probe, DXGKARG_PRESENT *P,
                        UCHAR *Dma, UCHAR *Priv, ULONG Index)
{
  RtlZeroMemory(Reg, sizeof(*Reg));
  Reg->Magic = RKG_PRESENT_BLT_REG_MAGIC;
  Reg->Version = RKG_PRESENT_BLT_REG_VERSION;
  Reg->SrcFormat = 21u;
  Reg->GroupSize = 4u;
  Reg->QueueIndex = 0u;
  Reg->TemplateSize = 64u;
  Reg->SwapSize = 64u;
  Reg->TemplateVa = PBLT_TEMPLATE_VA;
  Reg->SwapVa = PBLT_SWAP_VA;

  RtlZeroMemory(Probe, sizeof(*Probe));
  Probe->Layout = RKG_DISP_BLT_LAYOUT_INFO;
  Probe->SrcHandle = B->Open[(Index == 2u) ? 2u : 0u];
  Probe->DstHandle = B->Open[(Index == 3u) ? 3u : 1u];
  Probe->SrcVa = PBLT_SRC_VA;
  Probe->DstVa = PBLT_DST_VA;

  RtlZeroMemory(P, sizeof(*P));
  P->Flags.Value = 0x1u;                          // Blt
  P->pDmaBuffer = Dma;
  P->DmaBufferGpuVirtualAddress = PBLT_DMA_VA;
  P->DmaSize = 1024u;
  P->pDmaBufferPrivateData = Priv;
  P->DmaBufferPrivateDataSize = (UINT)sizeof(RKG_SUB_PRIV);
  P->SrcRect.left = 0;
  P->SrcRect.top = 0;
  P->SrcRect.right = 64;
  P->SrcRect.bottom = 64;
  P->DstRect.left = 0;
  P->DstRect.top = 0;
  P->DstRect.right = 64;
  P->DstRect.bottom = 64;
}

static VOID TestPBlt(VOID)
{
  PBLT_RIG B;
  RKG_PRESENT_BLT_REG Reg;
  RKG_DISP_BLT_PROBE Probe;
  RKG_DISP_PBLT_DONE Done;
  RKG_SUB_PRIV *Sp;
  DXGKARG_PRESENT P;
  PCSTR Why;
  UCHAR Dma[1024];
  UCHAR Priv[400];
  UCHAR Old[400];
  NTSTATUS St;

  KmdCaseBegin("dispext-pblt-present");
  if (ExtPBltRigUp(&B)) {
    PRKG_DISP Disp = B.Rig.Disp;
    PGPU_DEVICE Dev = B.Rig.Dev;
    PUCHAR DmaStart;

    // 本板队列的 CS 寄存器数：cs_reg_count 96、unpreserved 4、scoreboard 4 → AddrReg 92 / ValReg 94
    if (Dev->Eng == NULL) {
      RkgEng(Dev);
    }
    Dev->Eng->Csif.cs_reg_count = 96u;
    Dev->Eng->Csif.unpreserved_cs_reg_count = 4u;
    Dev->Eng->Csif.scoreboard_slot_count = 4u;

    // 1. 参数对象缺失：没有可写的对象，也不记计数
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, NULL, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltRejects == 0, "pblt null present: status 0x%08lx rejects %ld", St,
           Disp->Present.PBltRejects);

    // 2. 布局探测没认出（Known = FALSE）：LAYOUT 那一格加一、原因串是这一条的
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, FALSE, &P, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltRejects == 1 && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_LAYOUT] == 1 &&
           Why == RkgDispPBltWhyName(RKG_DISP_PBLT_I_LAYOUT) && strcmp(Why, "present allocation layout") == 0,
           "pblt unknown layout: status 0x%08lx rejects %ld layout %ld why %s", St, Disp->Present.PBltRejects,
           Disp->Present.PBltReasons[RKG_DISP_PBLT_I_LAYOUT], Why);

    // 3. ColorFill：这条路线只拷 Blt。第一次与第二次都计数，原因格只记第一行的次数
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.Flags.Value = 0x2u;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_NOT_SUPPORTED && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FILL] == 1 && Disp->Present.PBltRejects == 2 &&
           strcmp(Why, "color fill on the gpu copy route") == 0,
           "pblt color fill: status 0x%08lx fill %ld rejects %ld why %s", St, Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FILL],
           Disp->Present.PBltRejects, Why);
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_NOT_SUPPORTED && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FILL] == 2 && Disp->Present.PBltRejects == 3,
           "pblt color fill repeated: status 0x%08lx fill %ld rejects %ld", St, Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FILL],
           Disp->Present.PBltRejects);

    // 4. Blt 以外的标志位与多趟呈现：各自一格
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.Flags.Value = 0x5u;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_NOT_SUPPORTED && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FLAGS] == 1 &&
           strcmp(Why, "present flags other than blt") == 0,
           "pblt extra flags: status 0x%08lx flags %ld why %s", St, Disp->Present.PBltReasons[RKG_DISP_PBLT_I_FLAGS], Why);
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.MultipassOffset = 1u;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_NOT_SUPPORTED && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_MULTIPASS] == 1 &&
           strcmp(Why, "multipass present offset") == 0,
           "pblt multipass: status 0x%08lx multipass %ld why %s", St,
           Disp->Present.PBltReasons[RKG_DISP_PBLT_I_MULTIPASS], Why);

    // 5. DMA 缓冲与私有数据：空指针、未按 64 字节对齐、装不下 RKG_SUB_PRIV
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.pDmaBuffer = NULL;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_DMA] == 1 &&
           strcmp(Why, "dma buffer") == 0, "pblt null dma: status 0x%08lx dma %ld why %s", St,
           Disp->Present.PBltReasons[RKG_DISP_PBLT_I_DMA], Why);
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.DmaBufferGpuVirtualAddress = PBLT_DMA_VA + 1u;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_DMA] == 2,
           "pblt misaligned dma address: status 0x%08lx dma %ld", St, Disp->Present.PBltReasons[RKG_DISP_PBLT_I_DMA]);
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.DmaBufferPrivateDataSize = 16u;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_PRIV] == 1 &&
           strcmp(Why, "dma private data") == 0,
           "pblt short private data: status 0x%08lx priv %ld why %s", St, Disp->Present.PBltReasons[RKG_DISP_PBLT_I_PRIV], Why);

    // 6. 打开句柄认不出：RECORD
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    Probe.SrcHandle = (HANDLE)(ULONG_PTR)0x1234;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_RECORD] == 1 &&
           strcmp(Why, "allocation record") == 0,
           "pblt foreign source handle: status 0x%08lx record %ld why %s", St,
           Disp->Present.PBltReasons[RKG_DISP_PBLT_I_RECORD], Why);

    // 7. 工作组的调用数不合格（5 不是 4 的倍数）：参数不合格，shape 那格与原因码位图都记上
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    Reg.GroupSize = 5u;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_SHAPE] == 1 &&
           (Disp->Present.PBltShapeSeen & (1L << RKG_DISP_PBLT_E_GROUP)) != 0 &&
           strcmp(Why, "surface or rectangle check") == 0,
           "pblt bad group size: status 0x%08lx shape %ld seen 0x%lx why %s", St,
           Disp->Present.PBltReasons[RKG_DISP_PBLT_I_SHAPE], Disp->Present.PBltShapeSeen, Why);

    // 8. 矩形越界：E_RECT（参数不合格）
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.SrcRect.right = 96;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_INVALID_PARAMETER && (Disp->Present.PBltShapeSeen & (1L << RKG_DISP_PBLT_E_RECT)) != 0 &&
           Disp->Present.PBltShapeSeen != 0, "pblt rect outside the surface: status 0x%08lx shape seen 0x%lx", St,
           Disp->Present.PBltShapeSeen);

    // 9. 10 位源进了只有第 1 版的登记：E_CONV（能力不支持）
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 2u);
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_NOT_SUPPORTED && (Disp->Present.PBltShapeSeen & (1L << RKG_DISP_PBLT_E_CONV)) != 0,
           "pblt 10-bit source on a version 1 registration: status 0x%08lx shape seen 0x%lx", St, Disp->Present.PBltShapeSeen);

    // 10. DMA 装不下一次要写的字节：这是重试约定，不算拒绝（PBltRejects 不加），一个字节都不写
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    P.DmaSize = 64u;
    Disp->Present.PBltFrames = 0;
    RtlFillMemory(Priv, sizeof(Priv), 0xCC);
    RtlCopyMemory(Old, Priv, sizeof(Old));
    DmaStart = (PUCHAR)P.pDmaBuffer;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER && (PUCHAR)P.pDmaBuffer == DmaStart &&
           Disp->Present.PBltFrames == 0 && Disp->Present.PBltRejects == 12 && RtlCompareMemory(Priv, Old, sizeof(Old)) == sizeof(Old) &&
           strcmp(Why, "dma buffer") == 0,
           "pblt dma too small: status 0x%08lx advance kept %d frames %ld rejects %ld priv untouched %d why %s",
           St, ((PUCHAR)P.pDmaBuffer == DmaStart) ? 1 : 0, Disp->Present.PBltFrames, Disp->Present.PBltRejects,
           (RtlCompareMemory(Priv, Old, sizeof(Old)) == sizeof(Old)) ? 1 : 0, Why);

    // 11. 合法一帧（8 位两族同序）：参数块在 DMA 开头、指令区紧跟其后、私有数据写成呈现记录
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
    RtlZeroMemory(Dma, sizeof(Dma));
    RtlZeroMemory(Priv, sizeof(Priv));
    DmaStart = (PUCHAR)P.pDmaBuffer;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    Sp = (RKG_SUB_PRIV *)Priv;
    {
      const RKG_PRESENT_BLT_PARAMS *Pa = (const RKG_PRESENT_BLT_PARAMS *)Dma;

      KCHECK(St == STATUS_SUCCESS && Done.Ops == 1u && Done.Bytes == 40u && Done.StreamVa == PBLT_DMA_VA + 64u &&
             Done.TemplateSize == 64u && Done.Rb == 0u && Done.Conv == 0u && (PUCHAR)P.pDmaBuffer == DmaStart + 104 &&
             Pa->SrcVa == PBLT_SRC_VA && Pa->DstVa == PBLT_DST_VA && Pa->SrcPitch == 256u && Pa->DstPitch == 256u &&
             Pa->Width == 64u && Pa->Height == 64u && Pa->GroupCountX == 4u && Pa->GroupCountY == 64u &&
             Pa->GroupSize == 4u && Sp->Magic == RKG_SUB_PRIV_MAGIC && Sp->Version == RKG_SUB_PRIV_VERSION &&
             Sp->Flags == RKG_SUB_F_PRESENT_BLT && Sp->QueueCount == 1u && Sp->Queues[0].QueueIndex == 0u &&
             Sp->Queues[0].StreamAddr == PBLT_DMA_VA + 64u && Sp->Queues[0].StreamSize == 40u &&
             Disp->Present.PBltFrames == 1 && Disp->Present.PBltOps == 1 && Disp->Present.PBltBytes == 40 && strcmp(Why, "ok") == 0,
             "pblt copy: status 0x%08lx ops %lu bytes %lu streamva %llx template %lu rb %lu conv %lu advance %llu "
             "(want 104); params src %llx dst %llx pitch %lu/%lu %lux%lu groups %lu/%lu/%lu group %lu; priv magic 0x%lx "
             "ver %u flags 0x%x queues %lu q0 %u+%u; counters %ld/%ld/%ld why %s", St, Done.Ops, Done.Bytes,
             (ULONGLONG)Done.StreamVa, Done.TemplateSize, Done.Rb, Done.Conv,
             (ULONGLONG)((PUCHAR)P.pDmaBuffer - DmaStart), (ULONGLONG)Pa->SrcVa, (ULONGLONG)Pa->DstVa, Pa->SrcPitch,
             Pa->DstPitch, Pa->Width, Pa->Height, Pa->GroupCountX, Pa->GroupCountY, Pa->GroupCountZ, Pa->GroupSize,
             Sp->Magic, Sp->Version, Sp->Flags, Sp->QueueCount, Sp->Queues[0].QueueIndex, Sp->Queues[0].StreamSize,
             Disp->Present.PBltFrames, Disp->Present.PBltOps, Disp->Present.PBltBytes, Why);
    }
    // 第二帧：帧级计数按帧累加，ops 与字节按子矩形累加
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_SUCCESS && Disp->Present.PBltFrames == 2 && Disp->Present.PBltOps == 2 && Disp->Present.PBltBytes == 80,
           "pblt counters after two frames: status 0x%08lx %ld/%ld/%ld", St, Disp->Present.PBltFrames, Disp->Present.PBltOps,
           Disp->Present.PBltBytes);

    // 12. 红蓝交换：源 BGRA、目的 RGBA 两族 → 用交换模板（登记里的 SwapVa/SwapSize）
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 3u);
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_SUCCESS && Done.Rb == 1u && Done.Conv == 0u && Done.TemplateSize == 64u &&
           Disp->Present.PBltFrames == 3, "pblt red-blue swap: status 0x%08lx rb %lu conv %lu template %lu frames %ld", St,
           Done.Rb, Done.Conv, Done.TemplateSize, Disp->Present.PBltFrames);

    // 13. 10 位转换：第 2 版登记、10 位源配 8 位目的 → 转换模板的地址按交换流之后 64 字节对齐派生
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 2u);
    Reg.Version = RKG_PRESENT_BLT_REG_VERSION_2;
    Reg.Reserved = 128u;
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_SUCCESS && Done.Conv == 1u && Done.Rb == 0u && Done.TemplateSize == 128u &&
           Done.StreamVa == PBLT_DMA_VA + 64u && Disp->Present.PBltFrames == 4,
           "pblt 10-bit conversion: status 0x%08lx conv %lu rb %lu template %lu streamva %llx frames %ld", St, Done.Conv,
           Done.Rb, Done.TemplateSize, (ULONGLONG)Done.StreamVa, Disp->Present.PBltFrames);
    // 10 位源配 10 位目的：普通模板（10 位源本身就要求第 2 版登记）
    ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 2u);
    Reg.Version = RKG_PRESENT_BLT_REG_VERSION_2;
    Reg.Reserved = 128u;
    Probe.DstHandle = B.Open[2];
    St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
    KCHECK(St == STATUS_SUCCESS && Done.Conv == 0u && Done.Rb == 0u && Done.TemplateSize == 64u &&
           Disp->Present.PBltFrames == 5,
           "pblt 10-bit to 10-bit: status 0x%08lx conv %lu rb %lu template %lu frames %ld", St, Done.Conv, Done.Rb,
           Done.TemplateSize, Disp->Present.PBltFrames);
  }
  ExtPBltRigDown(&B);
  KmdCaseEnd();
}

// 队列的 CS 参数寄存器号：拒收的组合走 REGS 那一格（日志行带三个计数、DMA 一个字节不写）；合法的组合把 AddrReg、
// ValReg 编进指令字（一个子矩形时 DMA 偏移 72 是 MOV48 地址寄存器、88 是 MOV32 值寄存器，48～55 位是寄存器号）。
static VOID TestPBltCsRegs(VOID)
{
  PBLT_RIG B;
  RKG_PRESENT_BLT_REG Reg;
  RKG_DISP_BLT_PROBE Probe;
  RKG_DISP_PBLT_DONE Done;
  DXGKARG_PRESENT P;
  PCSTR Why;
  UCHAR Dma[1024];
  UCHAR OldDma[1024];
  UCHAR Priv[400];
  NTSTATUS St;

  KmdCaseBegin("dispext-pblt-cs-regs");
  if (ExtPBltRigUp(&B)) {
    PRKG_DISP Disp = B.Rig.Disp;
    PGPU_DEVICE Dev = B.Rig.Dev;
    PUCHAR DmaStart;
    ULONG Mark;

    KCHECK(Dev->Eng != NULL, "pblt cs regs: the engine context exists (Dev->Eng %p)", (PVOID)Dev->Eng);
    if (Dev->Eng != NULL) {
      // 1. 拒绝一支：unpreserved 3 < 4，JsParamsFromCsif 拒收 → REGS，返回 INVALID_PARAMETER，DMA 不写、不前移
      Dev->Eng->Csif.cs_reg_count = 96u;
      Dev->Eng->Csif.unpreserved_cs_reg_count = 3u;
      Dev->Eng->Csif.scoreboard_slot_count = 4u;
      ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
      RtlFillMemory(Dma, sizeof(Dma), 0xCC);
      RtlCopyMemory(OldDma, Dma, sizeof(OldDma));
      RtlZeroMemory(Priv, sizeof(Priv));
      DmaStart = (PUCHAR)P.pDmaBuffer;
      Mark = KmdLogMark();
      St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
      const char *Line = KmdLogFind(Mark, "disp.pblt: reject queue cs registers: cs regs 96, unpreserved 3, "
                                          "scoreboards 4 (queue 0)");
      BOOLEAN Kept = (RtlCompareMemory(Dma, OldDma, sizeof(Dma)) == sizeof(Dma)) ? TRUE : FALSE;
      KCHECK(St == STATUS_INVALID_PARAMETER && Disp->Present.PBltReasons[RKG_DISP_PBLT_I_REGS] == 1 &&
             (PUCHAR)P.pDmaBuffer == DmaStart && Kept && Line != NULL,
             "pblt cs regs 96/3/4: status 0x%08lx (want 0x%08lx), regs cell %ld (want 1), dma advance kept %d, dma "
             "untouched %u, reject line %s", St, (ULONG)STATUS_INVALID_PARAMETER,
             Disp->Present.PBltReasons[RKG_DISP_PBLT_I_REGS], ((PUCHAR)P.pDmaBuffer == DmaStart) ? 1 : 0, (UINT)Kept,
             (KmdLogFind(Mark, "disp.pblt: reject") != NULL) ? KmdLogFind(Mark, "disp.pblt: reject") : "(none)");

      // 2. 取数一支：96/4/4 → AddrReg 92、ValReg 94，按指令字核寄存器号
      Dev->Eng->Csif.unpreserved_cs_reg_count = 4u;
      ExtPBltFill(&B, &Reg, &Probe, &P, Dma, Priv, 0u);
      RtlZeroMemory(Dma, sizeof(Dma));
      RtlZeroMemory(Priv, sizeof(Priv));
      St = RkgDispPBltPresent(Dev, &Reg, &Probe, TRUE, &P, &Done, &Why);
      {
        UINT64 MovAddr;
        UINT64 MovVal;

        RtlCopyMemory(&MovAddr, Dma + 72, sizeof(MovAddr));
        RtlCopyMemory(&MovVal, Dma + 88, sizeof(MovVal));
        KCHECK(St == STATUS_SUCCESS && Done.Ops == 1u && ((MovAddr >> 48) & 0xFFu) == 92u &&
               ((MovVal >> 48) & 0xFFu) == 94u,
               "pblt cs regs 96/4/4: status 0x%08lx ops %lu, MOV48 at dma+72 register %llu (want 92), MOV32 at dma+88 "
               "register %llu (want 94)", St, Done.Ops, (ULONGLONG)((MovAddr >> 48) & 0xFFu),
               (ULONGLONG)((MovVal >> 48) & 0xFFu));
      }
    }
  }
  ExtPBltRigDown(&B);
  KmdCaseEnd();
}

// 显示引擎复位在整卡复位进行中时拒绝：判定输入与拒绝详情各读一次 Tdr.Active，拒绝行逐字核；不取电源引用、不拿锁，
// 互锁放回。
static VOID TestResetTdrActive(VOID)
{
  EXT_RIG R;
  RKG_DISP_RST_RESULT Res;

  KmdCaseBegin("dispext-reset-tdr-active");
  if (ExtRigUp(&R)) {
    PGPU_DEVICE Dev = R.Dev;
    PRKG_DISP Disp = R.Disp;

    KCHECK(Dev->Eng != NULL, "reset tdr active: the engine context exists (Dev->Eng %p)", (PVOID)Dev->Eng);
    if (Dev->Eng != NULL) {
      InterlockedExchange(&Dev->Eng->Tdr.Active, 1);
      ULONG Mark = KmdLogMark();
      BOOLEAN Ok = RkgDispEngineReset(Dev, RKG_DISP_RST_SRC_TEST, 0, &Res);
      const char *Line = KmdLogFind(Mark, "refused: a timeout recovery is in progress (Tdr.Active 1 (a timeout "
                                          "recovery rebuilds the display state); test, input flags 0x0)");
      KCHECK(!Ok && Res.Code == RKG_DISP_RST_TDR_ACTIVE && Res.StepsRun == 0u && Disp->Reset.ResetActive == 0 &&
             Line != NULL,
             "display reset during a timeout recovery: returned %u (want 0), code %lu (want TDR_ACTIVE %u), steps run "
             "%lu (want 0), ResetActive %ld (want 0), refusal line %s", (UINT)Ok, (ULONG)Res.Code,
             RKG_DISP_RST_TDR_ACTIVE, (ULONG)Res.StepsRun, Disp->Reset.ResetActive,
             (KmdLogFind(Mark, "disp.reset") != NULL) ? KmdLogFind(Mark, "disp.reset") : "(none)");
      InterlockedExchange(&Dev->Eng->Tdr.Active, 0);
    }
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 19. 目标 2（dispout_dptgt.c）、HDPTX PHY（dispout_hdptx.c）-------------------------------------------------
// 端口表的另外几页按需临时映射：PMU1CRU、HDMI1 控制器、HDPTX1 GRF、PHY1、VO GRF 与 SYS_GRF。HDPTX GRF 的
// STATUS 读回给"锁相环已锁、PHY 就绪"的位，PHY 初始化才走成功路径。只加窗口，不改 EXT_RIG 的既有映射。
#define EXT_PMU1CRU_PA   0xFD7F0000ull
#define EXT_HDMI1_PA     0xFDEA0000ull
#define EXT_HDPTXGRF1_PA 0xFD5E4000ull
#define EXT_PHY1_PA      0xFED70000ull
#define EXT_GRF1_PA      0xFD5A8000ull

static ULONG64 ExtPhyGrfRead(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored)
{
  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  if (Pa == EXT_HDPTXGRF1_PA + RKG_DISP_PHY_GRF_STATUS) {
    return RKG_DISP_PHY_GRF_O_PHY_CLK_RDY | RKG_DISP_PHY_GRF_O_PLL_LOCK_DONE | RKG_DISP_PHY_GRF_O_PHY_RDY;
  }
  return Stored;
}

static VOID ExtExtraWins(VOID)
{
  (VOID)kshim_mmio_add("pmu1cru", EXT_PMU1CRU_PA, RKG_DISP_PMU1CRU_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("hdmi1", EXT_HDMI1_PA, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("hdptxgrf1", EXT_HDPTXGRF1_PA, RKG_DISP_GRF_WIN_LEN, ExtPhyGrfRead, NULL, NULL);
  (VOID)kshim_mmio_add("phy1", EXT_PHY1_PA, RKG_DISP_PHY_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("grf1", EXT_GRF1_PA, RKG_DISP_GRF_WIN_LEN, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("sysgrf", RKG_DISP_SYS_GRF_PHYS, PAGE_SIZE, NULL, NULL, NULL);
}

// 从 From 起读过 Pa 的次数（轨迹里的读事件）。
static ULONG ExtReadsAt(ULONG64 Pa, ULONG From)
{
  ULONG n = 0u;

  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);

    if (e != NULL && e->Write == FALSE && e->Pa == Pa) {
      n++;
    }
  }
  return n;
}

static ULONG ExtWritesAt(ULONG64 Pa, ULONG From)
{
  ULONG n = 0u;

  for (ULONG i = From; i < kshim_mmio_trace_count(); i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);

    if (e != NULL && e->Write != FALSE && e->Pa == Pa) {
      n++;
    }
  }
  return n;
}

// 把 From 起落在 [Base, Base+Len) 里的写事件原值重放回假寄存器：用来构造"寄存器里已经是目标值"的状态，
// 不依赖硬件编码（读回必须真的来自寄存器，否则重放后的比较不会相等）。
// 往驱动 Parameters 键写一份二进制值（EdidTestPort1 这类只收 REG_BINARY 的开关）。
static BOOLEAN ExtRegBinary(PCWSTR Name, const VOID *Data, ULONG Bytes)
{
  HANDLE         Key = NULL;
  UNICODE_STRING N;
  NTSTATUS       St;

  St = IoOpenDriverRegistryKey(NULL, DriverRegKeyParameters, KEY_WRITE, 0, &Key);
  if (!NT_SUCCESS(St) || Key == NULL) {
    return FALSE;
  }
  RtlInitUnicodeString(&N, Name);
  St = ZwSetValueKey(Key, &N, 0, REG_BINARY, (PVOID)Data, Bytes);
  (VOID)ZwClose(Key);
  return NT_SUCCESS(St) ? TRUE : FALSE;
}

static VOID ExtDpArmed(EXT_RIG *R)
{
  kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + 0x0290u, 0x00020000u);      // PD_VO0 on
  kshim_mmio_poke32(RKG_DISP_PMU1_PHYS + 0x0150u, 0x00000004u);
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_VSAMPLE_CTRL, RKG_DP_VSAMPLE_STREAM_ENABLE | 1u);
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_PHYIF_CTRL, RKG_DP_PHYIF_XMIT_MASK | 1u);
  kshim_mmio_poke32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_SOFT_RESET_CTRL, RKG_DP_SOFT_RESET_CONTROLLER);
  R->Disp->DpTgt.Dp.StreamOn = TRUE;
  R->Disp->DpTgt.Dp.AudioOn = TRUE;
  R->Disp->DpTgt.Dp.HdrSdpOn = TRUE;
  R->Disp->DpTgt.Dp.PhyOn = TRUE;
}

// 关输出：四个状态都为 0；先停视频端口与控制器，DpAppliedValid 与线路记录、口 2 的音频状态一起作废
static VOID TestDpOutputStop(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-dptgt-output-stop");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    ULONG Mark;
    ULONG Rd03, RdCmu, RdGrf;
    ULONG Wr;

    ExtExtraWins();
    ExtDpArmed(&R);
    Disp->DpTgt.Dp.Powered = TRUE;
    Disp->DpTgt.DpAppliedValid = TRUE;
    Disp->Output.DpWire.Valid = 1u;
    Disp->Tgt[RKG_DISP_TGT_DP].AudioOn = 1u;
    Disp->Desk.DeskWin[RKG_DISP_PORT0] = RKG_DISP_WIN_ESMART2;
    Disp->Tgt[RKG_DISP_TGT_DP].Feed = RKG_DISP_FEED_NONE;
    Mark = kshim_mmio_trace_count();
    KCHECK(RkgDispDpOutputStop(Disp, "unit test") != FALSE, "dp output stop refused with a live stream");
    Wr = 0u;
    Rd03 = ExtReadsAt(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON03_OFF, Mark);
    RdCmu = ExtReadsAt(EXT_HDMI1_PA + RKG_DISP_HDMIQP_CMU_STATUS, Mark);
    RdGrf = ExtReadsAt(EXT_HDPTXGRF1_PA + RKG_DISP_PHY_GRF_STATUS, Mark);
    KCHECK(Disp->DpTgt.Dp.StreamOn == FALSE && Disp->DpTgt.Dp.AudioOn == FALSE && Disp->DpTgt.Dp.HdrSdpOn == FALSE &&
           Disp->DpTgt.Dp.PhyOn == FALSE && Disp->DpTgt.Dp.Powered == FALSE && Disp->DpTgt.DpAppliedValid == 0 &&
           Disp->Output.DpWire.Valid == 0u && Disp->Tgt[RKG_DISP_TGT_DP].AudioOn == 0u &&
           (kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_VSAMPLE_CTRL) & RKG_DP_VSAMPLE_STREAM_ENABLE) == 0u &&
           (kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_PHYIF_CTRL) & RKG_DP_PHYIF_XMIT_MASK) == 0u &&
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_SOFT_RESET_CTRL) == 0u &&
           (kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_CCTL) & RKG_DP_CCTL_FORCE_HPD) != 0u,
           "dp output stop: stream %u audio %u hdr %u phy %u powered %u applied %u wire %u tgt2audio %u; regs "
           "vsample 0x%08lx phyif 0x%08lx softrst 0x%08lx cctl 0x%08lx", Disp->DpTgt.Dp.StreamOn, Disp->DpTgt.Dp.AudioOn,
           Disp->DpTgt.Dp.HdrSdpOn, Disp->DpTgt.Dp.PhyOn, Disp->DpTgt.Dp.Powered, Disp->DpTgt.DpAppliedValid, Disp->Output.DpWire.Valid,
           Disp->Tgt[RKG_DISP_TGT_DP].AudioOn, kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_VSAMPLE_CTRL),
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_PHYIF_CTRL),
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_SOFT_RESET_CTRL),
           kshim_mmio_peek32(RKG_DISP_DP_WIN_PHYS + RKG_DP_REG_CCTL));
    // 第二个口的前后对照：端口表的三页与 VOP2 的 VP1 都读过（写了笔记也读回）。
    KCHECK(Rd03 >= 2u && RdCmu >= 1u && RdGrf >= 1u &&
           ExtReadsAt(EXT_HDPTXGRF1_PA + RKG_DISP_PHY_GRF_STATUS, Mark) >= 1u,
           "dp port1 snapshot reads: pmu1cru+0x%x %lu, hdmi1 cmu %lu, hdptx1 grf %lu", RKG_DISP_PMU1CRU_SRST_CON03_OFF,
           Rd03, RdCmu, RdGrf);
    KCHECK(ExtLastWrite(RKG_DISP_CRU_PHYS + 0x08E0u, Mark, &Wr) && Wr == 0x00140014u &&
           ExtLastWrite(RKG_DISP_CRU_PHYS + 0x0AE0u, Mark, &Wr) && Wr == 0x01000100u,
           "dp output stop cru writes: gate56 0x%08lx softrst 0x%08lx",
           kshim_mmio_peek32(RKG_DISP_CRU_PHYS + 0x08E0u), kshim_mmio_peek32(RKG_DISP_CRU_PHYS + 0x0AE0u));

    // 四个状态都为 0 时一笔不写、回 FALSE
    Mark = kshim_mmio_trace_count();
    KCHECK(RkgDispDpOutputStop(Disp, "unit test again") == FALSE, "dp output stop claimed work with no output");
    KCHECK(ExtWritesSince(Mark) == 0u, "dp output stop with no output wrote %lu register(s)", ExtWritesSince(Mark));

    // 子设备电源 D3（On = 0）：有输出时拆掉视频流，但不关控制器电源
    ExtDpArmed(&R);
    Disp->DpTgt.Dp.Powered = TRUE;
    Disp->DpTgt.DpAppliedValid = 1u;
    Disp->Output.DpWire.Valid = 1u;
    Disp->Tgt[RKG_DISP_TGT_DP].Connected = 1u;
    Disp->Tgt[RKG_DISP_TGT_DP].AudioOn = 1u;
    RkgDispDpPowerRequest(R.Dev, 0u, "unit test d3");
    KCHECK(Disp->DpTgt.Dp.StreamOn == FALSE && Disp->DpTgt.Dp.AudioOn == FALSE && Disp->DpTgt.Dp.HdrSdpOn == FALSE &&
           Disp->DpTgt.Dp.PhyOn == FALSE && Disp->DpTgt.Dp.Powered == TRUE && Disp->DpTgt.DpAppliedValid == 0 &&
           Disp->Output.DpWire.Valid == 0u && Disp->Tgt[RKG_DISP_TGT_DP].AudioOn == 0u &&
           Disp->Tgt[RKG_DISP_TGT_DP].Connected == 1u,
           "dp power d3: stream %u audio %u hdr %u phy %u powered %u applied %u wire %u tgt audio %u connected %lu",
           Disp->DpTgt.Dp.StreamOn, Disp->DpTgt.Dp.AudioOn, Disp->DpTgt.Dp.HdrSdpOn, Disp->DpTgt.Dp.PhyOn, Disp->DpTgt.Dp.Powered,
           Disp->DpTgt.DpAppliedValid, Disp->Output.DpWire.Valid, Disp->Tgt[RKG_DISP_TGT_DP].AudioOn,
           Disp->Tgt[RKG_DISP_TGT_DP].Connected);
    // 再要一次 D3：没有输出，一个寄存器都不写
    Mark = kshim_mmio_trace_count();
    RkgDispDpPowerRequest(R.Dev, 0u, "unit test d3 again");
    KCHECK(ExtWritesSince(Mark) == 0u, "dp power d3 without output wrote %lu register(s)", ExtWritesSince(Mark));
    // D0 恢复：目标 2 没有连接态与模式，只判前提，不动硬件
    Mark = kshim_mmio_trace_count();
    RkgDispDpPowerRequest(R.Dev, 1u, "unit test d0");
    KCHECK(ExtWritesSince(Mark) == 0u && Disp->DpTgt.Dp.StreamOn == FALSE,
           "dp power d0 without a recorded mode wrote %lu register(s), stream %u", ExtWritesSince(Mark),
           Disp->DpTgt.Dp.StreamOn);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// VP0 的像素时钟：十笔 CRU 写（高 16 位写使能）与"已设"的零写路径。同一个频点第二次调一笔都不写，
// 这要求读回值真的来自寄存器（RkgDispDpCruRead）。
static VOID TestDpClock(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-dptgt-v0pll-clock");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    NTSTATUS St;
    ULONG Mark;
    ULONG Wr;

    // 先让 CRU 是上电值：V0PLL 寄存器与锁定位都清 0，MODE_CON0 慢速
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_MODE_CON0_OFF, 0u);
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_M_OFF, 0u);
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_P_OFF, 0u);
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_K_OFF, 0u);
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_LOCK_OFF, RKG_DISP_CRU_V0PLL_LOCK);
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL111_OFF, 0u);
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL112_OFF, 0u);
    kshim_mmio_poke32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_GATE52_OFF, 0u);
    Mark = kshim_mmio_trace_count();
    St = RkgDispDpSetClock(Disp, 148500u);
    Wr = 0u;
    KCHECK(NT_SUCCESS(St) &&
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_M_OFF, Mark) >= 1u &&
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_P_OFF, Mark) >= 2u &&
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL111_OFF, Mark) >= 1u &&
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL112_OFF, Mark) >= 1u &&
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_GATE52_OFF, Mark) >= 1u &&
           ExtLastWrite(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL111_OFF, Mark, &Wr) &&
           (Wr & RKG_DISP_CRU_CLKSEL111_MUX_MASK) == RKG_DISP_CRU_CLKSEL111_MUX_V0PLL,
           "dp set clock 148500: status 0x%08lx, writes m %lu p %lu sel111 %lu sel112 %lu gate52 %lu, clksel111 0x%08lx",
           (ULONG)St, ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_M_OFF, Mark),
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_P_OFF, Mark),
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL111_OFF, Mark),
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL112_OFF, Mark),
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_GATE52_OFF, Mark),
           kshim_mmio_peek32(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL111_OFF));
    // 同一频点再调一次：读回必须来自寄存器。这里直接断言 CRU 页的读事件（MODE_CON0、PLL 的 m/p/k 与
    // 锁定位、两个 CLKSEL、GATE52 都被读过一次以上），删掉读函数就没有这些读。
    Mark = kshim_mmio_trace_count();
    St = RkgDispDpSetClock(Disp, 148500u);
    KCHECK(NT_SUCCESS(St) && ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_MODE_CON0_OFF, Mark) >= 1u &&
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_M_OFF, Mark) >= 1u &&
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_P_OFF, Mark) >= 1u &&
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_K_OFF, Mark) >= 1u &&
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_LOCK_OFF, Mark) >= 1u &&
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL111_OFF, Mark) >= 1u &&
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL112_OFF, Mark) >= 1u &&
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_GATE52_OFF, Mark) >= 1u,
           "dp set clock same frequency: status 0x%08lx, reads mode %lu m %lu p %lu k %lu lock %lu sel111 %lu sel112 "
           "%lu gate52 %lu", (ULONG)St, ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_MODE_CON0_OFF, Mark),
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_M_OFF, Mark),
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_P_OFF, Mark),
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_K_OFF, Mark),
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_V0PLL_LOCK_OFF, Mark),
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL111_OFF, Mark),
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_CLKSEL112_OFF, Mark),
           ExtReadsAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_GATE52_OFF, Mark));
    // 表外的频点：参数不合格，一笔不写
    Mark = kshim_mmio_trace_count();
    St = RkgDispDpSetClock(Disp, 1u);
    KCHECK(St == STATUS_INVALID_PARAMETER && ExtWritesSince(Mark) == 0u,
           "dp set clock unreachable: status 0x%08lx, writes %lu", (ULONG)St, ExtWritesSince(Mark));
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// HDPTX PHY：CMN 相 → lane 相 → 停止设备的清理。GRF 的 STATUS 由模型回"锁相环已锁、PHY 就绪"，
// 于是复位由驱动放开（mResetsReleased 置位），清理时再把三个复位置回并按关断计划关 GRF。
static VOID TestHdptxPhy(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-hdptx-phy-init-cleanup");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    BOOLEAN Ok;
    ULONG Mark;
    ULONG Wr;

    ExtExtraWins();
    // 端口 1（HDMI1）不要求"第一个口换过模式"：PHY1 的复位记录归驱动
    Mark = kshim_mmio_trace_count();
    Ok = RkgDispHdptxPhyCmnInit(Disp, RKG_DISP_PORT1, 1485000u, 8u);
    KCHECK(Ok != FALSE && RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT1) != FALSE,
           "hdptx cmn init port1: %u, resets released %u", (ULONG)Ok,
           (ULONG)RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT1));
    KCHECK(ExtWritesAt(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON03_OFF, Mark) >= 1u &&
           ExtWritesAt(EXT_HDPTXGRF1_PA, Mark) >= 1u,
           "hdptx cmn init writes: pmu1cru con03 %lu, hdptx grf %lu",
           ExtWritesAt(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON03_OFF, Mark), ExtWritesAt(EXT_HDPTXGRF1_PA, Mark));
    Ok = RkgDispHdptxPhyLaneInit(Disp, RKG_DISP_PORT1);
    KCHECK(Ok != FALSE, "hdptx lane init port1: %u", (ULONG)Ok);

    // 清理：三个复位重新置位、GRF 三使能关；幂等
    Mark = kshim_mmio_trace_count();
    RkgDispHdptxStopCleanup(Disp, RKG_DISP_PORT1);
    KCHECK(RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT1) == FALSE &&
           ExtWritesAt(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON04_OFF, Mark) >= 1u &&
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_SRST_CON72_OFF, Mark) >= 1u &&
           (kshim_mmio_peek32(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON04_OFF) &
            (RKG_DISP_PHY_RESET_CMN | RKG_DISP_PHY_RESET_LANE)) != 0u,
           "hdptx stop cleanup: resets released %u, con04 writes %lu (read 0x%08lx), cru con72 writes %lu",
           (ULONG)RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT1),
           ExtWritesAt(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON04_OFF, Mark),
           kshim_mmio_peek32(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON04_OFF),
           ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_SRST_CON72_OFF, Mark));
    Mark = kshim_mmio_trace_count();
    RkgDispHdptxStopCleanup(Disp, RKG_DISP_PORT1);
    KCHECK(ExtWritesSince(Mark) == 0u && ExtWritesAt(RKG_DISP_CRU_PHYS + RKG_DISP_CRU_SRST_CON72_OFF, Mark) == 0u,
           "hdptx stop cleanup is idempotent: %lu register write(s) on the second call", ExtWritesSince(Mark));

    // 第一个口在 FirstPortModeset = 0 时被拒（PHY0 留给固件），一个寄存器都不写
    Mark = kshim_mmio_trace_count();
    Disp->FirstPortModeset = 0u;
    Ok = RkgDispHdptxPhyCmnInit(Disp, RKG_DISP_PORT0, 1485000u, 8u);
    KCHECK(Ok == FALSE && RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT0) == FALSE && ExtWritesSince(Mark) == 0u,
           "hdptx port0 refused before the first modeset: %u, resets %u, writes %lu", (ULONG)Ok,
           (ULONG)RkgDispHdptxResetsReleased(Disp, RKG_DISP_PORT0), ExtWritesSince(Mark));

    // 关断：不要求复位已放开，按关断计划写；顺序关 lane 与 GRF。Mark 之前的同类写（StopCleanup 也写过同一组复位位）
    // 不算数：只认这次 PowerOff 里的 Disable。
    Disp->FirstPortModeset = 1u;
    Mark = kshim_mmio_trace_count();
    Ok = RkgDispHdptxPhyPowerOff(Disp, RKG_DISP_PORT1);
    Wr = 0u;
    KCHECK(Ok != FALSE && ExtLastWrite(EXT_PMU1CRU_PA + RKG_DISP_PMU1CRU_SRST_CON04_OFF, Mark, &Wr) &&
           (Wr & (RKG_DISP_PHY_RESET_CMN | RKG_DISP_PHY_RESET_LANE)) != 0u,
           "hdptx power off port1: %u, con04 0x%08lx", (ULONG)Ok, Wr);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 20. 写回通道（dispout_wb.c）：Escape 0xE10 的拒绝、释放与读 ---------------
static VOID TestWb(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-wb-escape-release");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    RKG_REQ Req;
    rkgpu_esc_disp_wb_in In;
    rkgpu_esc_disp_wb_out Out;
    UCHAR Rsp[512];
    ULONG OutBytes;
    NTSTATUS St;

    KmdRegEnable(TRUE);
    KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 1u);
    // 1. Op 不合法：参数拒绝，原因格与"同一原因只写第一次"的位图
    RtlZeroMemory(&Req, sizeof(Req));
    RtlZeroMemory(&In, sizeof(In));
    In.Op = 9u;
    In.Port = 0u;
    Req.Dev = R.Dev;
    Req.In = &In;
    Req.InSize = (ULONG)sizeof(In);
    Req.Buffer = Rsp;
    Req.Size = (ULONG)sizeof(Rsp);
    St = RkgEscDispWb(R.Dev, &Req, &OutBytes);
    Out = *(const rkgpu_esc_disp_wb_out *)(Rsp + RKGPU_ESC_ARGS_OFFSET);
    KCHECK(St == STATUS_SUCCESS && OutBytes == sizeof(Out) && Out.Reason == RKG_DISP_WB_BAD_OP &&
           Out.Status == STATUS_INVALID_PARAMETER && Out.Step == RKGPU_DISP_WB_STEP_GATE &&
           (Disp->Wb.WbWhySeen & (1L << RKG_DISP_WB_BAD_OP)) != 0,
           "wb bad op: status 0x%08lx out %lu, reason %lu status 0x%08lx step %lu whySeen 0x%lx", (ULONG)St, OutBytes,
           Out.Reason, (ULONG)Out.Status, Out.Step, Disp->Wb.WbWhySeen);
    // 2. DiagPhysAccess = 0：拒绝且不碰帧缓冲
    KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 0u);
    RtlZeroMemory(&In, sizeof(In));
    In.Op = RKGPU_DISP_WB_OP_RELEASE;
    In.Port = 0u;
    St = RkgEscDispWb(R.Dev, &Req, &OutBytes);
    Out = *(const rkgpu_esc_disp_wb_out *)(Rsp + RKGPU_ESC_ARGS_OFFSET);
    KCHECK(St == STATUS_SUCCESS && Out.Reason == RKG_DISP_WB_PHYS_ACCESS_OFF && Out.Status == STATUS_ACCESS_DENIED &&
           Out.Step == RKGPU_DISP_WB_STEP_GATE && (Disp->Wb.WbWhySeen & (1L << RKG_DISP_WB_PHYS_ACCESS_OFF)) != 0,
           "wb phys access off: status 0x%08lx reason %lu status 0x%08lx whySeen 0x%lx", (ULONG)St, Out.Reason,
           (ULONG)Out.Status, Disp->Wb.WbWhySeen);
    // 3. 释放：有帧缓冲时清 WbVa/WbTaken/WbHaveFrame
    KmdRegSetDword(KMD_REG_PARAMETERS, L"DiagPhysAccess", 1u);
    Disp->Wb.WbVa = (PVOID)(ULONG_PTR)0x0000000001234000ull;
    Disp->Wb.WbTaken = 1u;
    Disp->Wb.WbHaveFrame = 1u;
    St = RkgEscDispWb(R.Dev, &Req, &OutBytes);
    Out = *(const rkgpu_esc_disp_wb_out *)(Rsp + RKGPU_ESC_ARGS_OFFSET);
    KCHECK(St == STATUS_SUCCESS && Out.Reason == RKG_DISP_WB_OK && Out.Status == STATUS_SUCCESS &&
           Disp->Wb.WbVa == NULL && Disp->Wb.WbTaken == 0u && Disp->Wb.WbHaveFrame == 0u,
           "wb release: status 0x%08lx reason %lu va %p taken %lu have %lu", (ULONG)St, Out.Reason, Disp->Wb.WbVa,
           Disp->Wb.WbTaken, Disp->Wb.WbHaveFrame);
    // 4. 读：没有成功取帧 → READ_NONE；越界 → READ_RANGE
    RtlZeroMemory(&In, sizeof(In));
    In.Op = RKGPU_DISP_WB_OP_READ;
    In.Port = 0u;
    In.Offset = 0u;
    In.Bytes = 16u;
    St = RkgEscDispWb(R.Dev, &Req, &OutBytes);
    Out = *(const rkgpu_esc_disp_wb_out *)(Rsp + RKGPU_ESC_ARGS_OFFSET);
    KCHECK(St == STATUS_SUCCESS && Out.Reason == RKG_DISP_WB_READ_NONE && Out.Step == RKGPU_DISP_WB_STEP_READ &&
           (Disp->Wb.WbWhySeen & (1L << RKG_DISP_WB_READ_NONE)) != 0,
           "wb read without a frame: status 0x%08lx reason %lu step %lu whySeen 0x%lx", (ULONG)St, Out.Reason, Out.Step,
           Disp->Wb.WbWhySeen);
    In.Bytes = 0x7FFFFFF0u;
    St = RkgEscDispWb(R.Dev, &Req, &OutBytes);
    Out = *(const rkgpu_esc_disp_wb_out *)(Rsp + RKGPU_ESC_ARGS_OFFSET);
    KCHECK(St == STATUS_SUCCESS && Out.Reason == RKG_DISP_WB_READ_RANGE &&
           (Disp->Wb.WbWhySeen & (1L << RKG_DISP_WB_READ_RANGE)) != 0,
           "wb read out of range: status 0x%08lx reason %lu whySeen 0x%lx", (ULONG)St, Out.Reason, Disp->Wb.WbWhySeen);
    // 5. 取帧前提：端口没有在出帧 → PORT_OFF
    RtlZeroMemory(&In, sizeof(In));
    In.Op = RKGPU_DISP_WB_OP_CAPTURE;
    In.Port = RKG_DISP_PORT0;
    R.Dev->PowerState = PowerDeviceD0;
    St = RkgEscDispWb(R.Dev, &Req, &OutBytes);
    Out = *(const rkgpu_esc_disp_wb_out *)(Rsp + RKGPU_ESC_ARGS_OFFSET);
    KCHECK(St == STATUS_SUCCESS && Out.Reason == RKG_DISP_WB_PORT_OFF && Out.Step == RKGPU_DISP_WB_STEP_GATE &&
           (Disp->Wb.WbWhySeen & (1L << RKG_DISP_WB_PORT_OFF)) != 0,
           "wb capture with the port off: status 0x%08lx reason %lu step %lu whySeen 0x%lx", (ULONG)St, Out.Reason,
           Out.Step, Disp->Wb.WbWhySeen);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

// ---- 21. 热插拔线程的起停、测试 EDID 与第一个口的延迟断开请求（dispout_hpd.c）---------------------------------
static VOID TestHpdThread(VOID)
{
  EXT_RIG R;

  KmdCaseBegin("dispext-hpd-thread-start-stop");
  if (ExtRigUp(&R)) {
    PRKG_DISP Disp = R.Disp;
    ULONG Mark;
    ULONG Soc;

    ExtExtraWins();
    KmdRegEnable(TRUE);
    // 第一个口在开机电平为高（SYS_GRF bit16）：连接态先记上；线程建不出来（kmd_stub 恒失败），回退路径清 HpdPorts
    Soc = 1u << RKG_DISP_SYS_GRF_HDMI0_HPD_BIT;
    kshim_mmio_poke32(RKG_DISP_SYS_GRF_PHYS + RKG_DISP_SYS_GRF_SOC_STATUS1_OFF, Soc);
    KmdRegSetDword(KMD_REG_PARAMETERS, RKG_DISP_REG_PORT0_HOTPLUG, 1u);
    Disp->PortMask = RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
    Disp->Port0Disc.Port0DiscStarted = 0u;
    Disp->Hpd.HpdThread = NULL;
    Disp->Hpd.HpdVa = NULL;
    RkgDispHpdStart(R.Dev);
    KCHECK(Disp->Port0Disc.Port0DiscStarted == 1u && Disp->Hpd.Port0Hotplug == 1u && Disp->Hpd.HpdThread == NULL &&
           Disp->Hpd.HpdVa == NULL && (ULONG)Disp->Hpd.HpdPorts == 0u &&
           Disp->Hpd.HpdStop == 0 && Disp->Tgt[RKG_DISP_PORT0].Connected != 0u && Disp->Hpd.HpdInitSocStatus1 == Soc &&
           (Disp->ConnChg.CchgStopped == 0) && KeReadStateEvent(&Disp->Hpd.HpdStopEvent) == 0,
           "hpd start: started %lu port0hotplug %lu thread %p va %p ports %ld stop %ld connected %ld soc 0x%08lx "
           "cchgstopped %ld", Disp->Port0Disc.Port0DiscStarted, Disp->Hpd.Port0Hotplug, (PVOID)Disp->Hpd.HpdThread, (PVOID)Disp->Hpd.HpdVa,
           (LONG)Disp->Hpd.HpdPorts, Disp->Hpd.HpdStop,
           (LONG)InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0), Disp->Hpd.HpdInitSocStatus1,
           Disp->ConnChg.CchgStopped);
    // 停：没起线程也把"不再入队"与去抖状态落下
    RkgDispHpdStop(R.Dev);
    KCHECK(Disp->ConnChg.CchgStopped == 1 && Disp->Port0Disc.Port0DiscStarted == 0u && Disp->Hpd.HpdStop == 1 &&
           (ULONG)Disp->Hpd.HpdPorts == 0u && Disp->Hpd.HpdVa == NULL &&
           Disp->Hpd.HpdDeb.Stable == -1 && Disp->Hpd.HpdDeb0.Stable == -1 && Disp->Hpd.HpdInitSocStatus1 == 0u,
           "hpd stop: stopped %ld cchgstopped %ld hpdstop %ld ports %ld va %p stable %d/%d soc 0x%lx",
           Disp->Port0Disc.Port0DiscStarted, Disp->ConnChg.CchgStopped, Disp->Hpd.HpdStop,
           (LONG)Disp->Hpd.HpdPorts, (PVOID)Disp->Hpd.HpdVa, Disp->Hpd.HpdDeb.Stable,
           Disp->Hpd.HpdDeb0.Stable, Disp->Hpd.HpdInitSocStatus1);
    // Port0Hotplug = 0 且端口掩码只有第一个口：不起线程、不映射
    KmdRegSetDword(KMD_REG_PARAMETERS, RKG_DISP_REG_PORT0_HOTPLUG, 0u);
    Disp->Port0Disc.Port0DiscStarted = 0u;
    RkgDispHpdStart(R.Dev);
    KCHECK(Disp->Hpd.Port0Hotplug == 0u && Disp->Hpd.HpdVa == NULL && Disp->Hpd.HpdThread == NULL &&
           (ULONG)Disp->Hpd.HpdPorts == 0u,
           "hpd start with port0 polling off: port0hotplug %lu va %p thread %p ports %ld", Disp->Hpd.Port0Hotplug,
           (PVOID)Disp->Hpd.HpdVa, (PVOID)Disp->Hpd.HpdThread, (LONG)Disp->Hpd.HpdPorts);

    // Parameters\EdidTestPort1：一份合法 EDID 顶掉目标 1 的缓存；坏长度只计数、不动缓存
    {
      ULONG  Seq0 = Disp->Tgt[RKG_DISP_PORT1].EdidSeq;
      UCHAR  Edid[128];
      ULONG  Sum = 0u;

      // 基块声明 0 个扩展块、校验和重算：128 字节整块才过 RkgDispEdidValidate
      RtlCopyMemory(Edid, g_ExtEdidLinkr, sizeof(Edid));
      Edid[126] = 0u;
      for (ULONG i = 0u; i < 127u; i++) {
        Sum += Edid[i];
      }
      Edid[127] = (UCHAR)((256u - (Sum & 0xFFu)) & 0xFFu);

      KmdRegSetDword(KMD_REG_PARAMETERS, RKG_DISP_REG_PORT0_HOTPLUG, 1u);
      KCHECK(ExtRegBinary(RKG_DISP_REG_EDID_TEST_PORT1, Edid, 128) != FALSE,
             "edid test registry value not accepted");
      KCHECK(RkgDispHpdApplyEdidTest(Disp) != FALSE && Disp->Tgt[RKG_DISP_PORT1].EdidLen == 128u &&
             Disp->Tgt[RKG_DISP_PORT1].EdidValid == 1u && Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid == 1u &&
             Disp->Tgt[RKG_DISP_PORT1].EdidInfo.ManufacturerId == 0x4898u &&
             Disp->Tgt[RKG_DISP_PORT1].EdidInfo.ProductCode == 0x0404u &&
             Disp->Tgt[RKG_DISP_PORT1].EdidSeq != Seq0 && Disp->Tgt[RKG_DISP_PORT1].EdidModeCount != 0u,
             "edid test applied: len %lu valid %lu info %lu mfg 0x%04x product 0x%04x seq %lu modes %lu",
             Disp->Tgt[RKG_DISP_PORT1].EdidLen, Disp->Tgt[RKG_DISP_PORT1].EdidValid,
             Disp->Tgt[RKG_DISP_PORT1].EdidInfoValid, Disp->Tgt[RKG_DISP_PORT1].EdidInfo.ManufacturerId,
             Disp->Tgt[RKG_DISP_PORT1].EdidInfo.ProductCode, Disp->Tgt[RKG_DISP_PORT1].EdidSeq,
             Disp->Tgt[RKG_DISP_PORT1].EdidModeCount);
      KCHECK(ExtRegBinary(RKG_DISP_REG_EDID_TEST_PORT1, Edid, 100) != FALSE,
             "edid test short registry value not accepted");
      KCHECK(RkgDispHpdApplyEdidTest(Disp) == FALSE && Disp->Test.EdidTestRejects >= 1 &&
             Disp->Tgt[RKG_DISP_PORT1].EdidLen == 128u,
             "edid test bad length: applied %u rejects %ld len %lu", (ULONG)RkgDispHpdApplyEdidTest(Disp),
             Disp->Test.EdidTestRejects, Disp->Tgt[RKG_DISP_PORT1].EdidLen);
    }

    // 第一个口上电失败后的延迟断开：没有线程、没有驱动对象时只计数（不排工作项）；
    // 有驱动对象时按次分配并初始化工作项，跑完清掉待报位；有线程时只置事件唤醒它。
    Disp->Port0Disc.Port0PwrDiscPending = 1;
    Disp->Port0Disc.PowerDdiInFlight = 0;
    Disp->Hpd.HpdStop = 0;
    Disp->Hpd.HpdThread = NULL;
    Disp->Port0Disc.Port0DiscWorkActive = 0u;
    Disp->Port0Disc.Port0DiscNoWorkCount = 0u;
    Disp->Port0Disc.Port0DiscNoWorkSeen = 0u;
    RkgDispHpdKickPort0PowerDisc(R.Dev, Disp);
    KCHECK(Disp->Port0Disc.Port0DiscWorkActive == 0u && Disp->Port0Disc.Port0DiscNoWorkCount == 1u && Disp->Port0Disc.Port0DiscNoWorkSeen == 1u &&
           Disp->Port0Disc.Port0PwrDiscPending == 1,
           "ports kick without a driver object: active %lu nowork %lu seen %lu pending %ld",
           Disp->Port0Disc.Port0DiscWorkActive, Disp->Port0Disc.Port0DiscNoWorkCount, Disp->Port0Disc.Port0DiscNoWorkSeen, Disp->Port0Disc.Port0PwrDiscPending);
    {
      static DRIVER_OBJECT FakeDrv;
      PDRIVER_OBJECT Saved = RkgDriverObject();

      RkgSetDriverObject(&FakeDrv);
      Disp->Port0Disc.Port0DiscWorkActive = 0u;
      RkgDispHpdKickPort0PowerDisc(R.Dev, Disp);
      KCHECK(Disp->Port0Disc.Port0DiscWorkActive == 1u && kshim_work_pending() >= 1u &&
             KeReadStateEvent(&Disp->Port0Disc.Port0DiscIdleEvent) == 0,
             "ports kick work: active %lu pending %lu idle %ld", Disp->Port0Disc.Port0DiscWorkActive, kshim_work_pending(),
             KeReadStateEvent(&Disp->Port0Disc.Port0DiscIdleEvent));
      Mark = kshim_mmio_trace_count();
      (VOID)kshim_work_run_all();
      KCHECK(Disp->Port0Disc.Port0DiscWorkActive == 0u && Disp->Port0Disc.Port0PwrDiscPending == 0 &&
             KeReadStateEvent(&Disp->Port0Disc.Port0DiscIdleEvent) != 0,
             "ports kick work ran: active %lu pending %ld idle %ld", Disp->Port0Disc.Port0DiscWorkActive, Disp->Port0Disc.Port0PwrDiscPending,
             KeReadStateEvent(&Disp->Port0Disc.Port0DiscIdleEvent));
      // 有线程时只置事件：再置一次待报，Kick 走唤醒分支，不再排工作项
      KeClearEvent(&Disp->Port0Disc.Port0DiscEvent);
      Disp->Port0Disc.Port0PwrDiscPending = 1;
      Disp->Hpd.HpdThread = (PKTHREAD)&FakeDrv;
      Disp->Port0Disc.Port0DiscNoWorkCount = 0u;
      RkgDispHpdKickPort0PowerDisc(R.Dev, Disp);
      KCHECK(KeReadStateEvent(&Disp->Port0Disc.Port0DiscEvent) != 0 && kshim_work_pending() == 0u &&
             Disp->Port0Disc.Port0DiscNoWorkCount == 0u,
             "ports kick with a thread: event %ld work pending %lu nowork %lu",
             KeReadStateEvent(&Disp->Port0Disc.Port0DiscEvent), kshim_work_pending(), Disp->Port0Disc.Port0DiscNoWorkCount);
      Disp->Hpd.HpdThread = NULL;
      RkgSetDriverObject(Saved);
    }
    KCHECK(kshim_mmio_trace_count() == Mark, "ports kick work wrote %lu register(s) while reporting through callbacks",
           kshim_mmio_trace_count() - Mark);
  }
  ExtRigDown(&R);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) {
    return 2;
  }
  TestPostAcquireTakeover();
  TestPostStopInvalid();
  TestPostStopClear();
  TestPostStopFirstPortDisconnected();
  TestCursor();
  TestColor();
  TestCtm();
  TestVrr();
  TestDp();
  TestDpAudioEnable();
  TestDpHdrColorimetryAndEnum();
  TestHpd();
  TestDdc();
  TestDdcMmapFail();
  TestDdcci();
  TestDdcciMmapFail();
  TestDpAuxi();
  TestDpConn();
  TestResume();
  TestResumeExt();
  TestVisibility();
  TestPfn();
  TestPort0OutSet();
  TestPort0SingleWriter();
  TestVrrState();
  TestPBlt();
  TestPBltCsRegs();
  TestResetTdrActive();
  TestDpOutputStop();
  TestDpClock();
  TestHdptxPhy();
  TestWb();
  TestHpdThread();
  return KmdFinish("test_kmd_dispext");
}
