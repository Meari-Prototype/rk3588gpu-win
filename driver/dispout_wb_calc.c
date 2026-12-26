// dispout_wb_calc.c：画面回读的纯函数——出图尺寸、缩放因子、写回寄存器写值、预装填/打开/关闭写表、
//   取帧序列、总预算、校准结论、尾段区间与 Escape 门禁。自 driver/dispout_calc.c 拆出；原型在
//   driver/dispout_wb.h，执行层在 driver/dispout_wb.c。
// 文档：DSP-SCAN-WB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 纯函数：不分配、不含内核头，驱动、主机单测 hosttest_disp 与 hosttest_wb 编同一份。
#include <string.h>         // memset, NULL
#include "dispout_regs.h"   // RKG_DISP_VOP2_*, RKG_DISP_LAYER_ANY, RKG_DISP_PORT_COUNT, RKG_DISP_VP3, RKG_DISP_WIN_WRITE, 经 rk3588gpu_wddm.h 带入 RKGPU_DISP_WB_STEP_*
#include "vopmmu.h"         // RKG_VOPMMU_WB_BASE
#include "dispout_wb.h"     // 常量、结构与 16 个非 static 函数原型（编译期自检）

// ---- 画面回读的几何与写值（DSP-SCAN-WB-PLAN） -----------------------------------------------------------------------
// 写回的输出宽度按厂商的规则取 min(源宽, 1920) 并向下取 16 的倍数；源高超过 1080 时隔行丢，输出高为源高的一半。
// 因子照厂商的 vop2_scale_factor（BILI_SCL_DN 的双线性缩小，再逐次减一修正），只缩小不放大；不缩放时 0。
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3447-3480（vop2_scale_factor）、:4560-4590（宽度对齐与
//  y 丢行）、:4459-4481（max_output 1920×1080）；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1158-1180
//  （写回位表与 fifo_depth = 1920*4/16）]

// 宽度向下取 16 的倍数。
static uint32_t
RkgDispWbAlign16 (uint32_t Width)
{
  return Width & ~15u;
}

// 双线性缩小的因子。Dst 不小于 Src 时不缩放，返回 0；Dst 小于 2 时按 2 算避免除零（同厂商的 workaround）。
static uint32_t
RkgDispWbScaleFactor (uint32_t Src, uint32_t Dst)
{
  uint32_t Fac;
  uint32_t Iter;

  if (Dst >= Src || Dst < 2u) {
    return 0u;
  }
  Fac = (uint32_t)(((uint64_t)(Src - 1u) << 12) / (uint64_t)(Dst - 1u));
  for (Iter = 0u; Iter < 100u; Iter++) {
    if (((uint64_t)Fac * (uint64_t)(Dst - 1u)) >> 12 < (uint64_t)(Src - 1u)) {
      break;
    }
    Fac--;
  }
  return Fac;
}

// 算出一次取帧的几何与写值。拒绝原因码与英文名见 dispout_wb.h。出参先清零，拒绝时调用方拿到的是一份空计划。
uint32_t
RkgDispCalcWbPlan (uint32_t VpId, uint32_t SrcW, uint32_t SrcH, uint32_t Polarity, uint32_t Calib,
                   RKG_DISP_WB_PLAN *Plan)
{
  uint32_t OutW;
  uint32_t OutH;
  uint32_t ScaleX;
  uint32_t ThrowY;
  uint32_t Factor;
  uint32_t FifoThold;
  uint32_t XscaleBit;

  if (Plan == NULL) {
    return RKG_DISP_WB_BAD_ARG;
  }
  Plan->Vp = 0u;
  Plan->OutW = 0u;
  Plan->OutH = 0u;
  Plan->Stride = 0u;
  Plan->Bytes = 0u;
  Plan->ScaleX = 0u;
  Plan->ThrowY = 0u;
  Plan->ThrowMode = 0u;
  Plan->Factor = 0u;
  Plan->FifoThold = 0u;
  Plan->WbCtrl0 = 0u;
  Plan->XspdFactor = 0u;
  Plan->LutPortSel = 0u;
  Plan->LutPortSelMask = RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK;

  if (VpId > RKG_DISP_VP3) {
    return RKG_DISP_WB_BAD_PORT;
  }
  // 极性未定时不取帧：1:1 时要写 bit7 = 1（TRM 读法）还是 0（厂商读法）也取决于结论。
  if (Polarity != RKG_DISP_WB_POL_VENDOR && Polarity != RKG_DISP_WB_POL_TRM) {
    return RKG_DISP_WB_POLARITY;
  }

  if (Calib != 0u) {
    // 校准只在宽度不超过 1920 的口上做：两种读法下写出的字节数都不超过 1920×1080×4，落在缓冲里。
    if (SrcW > RKG_DISP_WB_MAX_WIDTH) {
      return RKG_DISP_WB_CALIB_WIDE;
    }
    OutW = RkgDispWbAlign16(SrcW / 2u);
  } else {
    OutW = RkgDispWbAlign16((SrcW < RKG_DISP_WB_MAX_WIDTH) ? SrcW : RKG_DISP_WB_MAX_WIDTH);
  }
  if (OutW == 0u) {
    return RKG_DISP_WB_SIZE;
  }

  if (SrcH > RKG_DISP_WB_MAX_HEIGHT) {
    OutH = SrcH / 2u;
    ThrowY = 1u;
  } else {
    OutH = SrcH;
    ThrowY = 0u;
  }
  if (OutH == 0u || OutH > RKG_DISP_WB_MAX_HEIGHT) {
    return RKG_DISP_WB_SIZE;
  }

  // 宽度被对齐到 16 的倍数而变小，同样算缩放：硬件要按因子给出这一宽度。
  ScaleX = (OutW < SrcW) ? 1u : 0u;
  Factor = (ScaleX != 0u) ? RkgDispWbScaleFactor(SrcW, OutW) : 0u;
  if (Factor > (RKG_DISP_VOP2_WB_FACTOR_MASK >> RKG_DISP_VOP2_WB_FACTOR_SHIFT)) {
    return RKG_DISP_WB_SIZE;   // 因子字段只有 14 位，超出说明这条时序不是写回能写出的尺寸
  }

  FifoThold = OutW * RKG_DISP_WB_BYTES_PER_PIXEL / 16u;
  if (FifoThold > RKG_DISP_VOP2_WB_FIFO_MAX) {
    FifoThold = RKG_DISP_VOP2_WB_FIFO_MAX;
  }
  // bit7 的两种读法：厂商读法缩放时 1、不缩放时 0；TRM 读法缩放时 0、不缩放时 1。
  XscaleBit = (Polarity == RKG_DISP_WB_POL_VENDOR) ? ScaleX : (ScaleX ^ 1u);

  Plan->Vp = VpId;
  Plan->OutW = OutW;
  Plan->OutH = OutH;
  Plan->Stride = OutW * RKG_DISP_WB_BYTES_PER_PIXEL;
  Plan->Bytes = Plan->Stride * OutH;
  Plan->ScaleX = ScaleX;
  Plan->ThrowY = ThrowY;
  Plan->ThrowMode = 0u;      // 丢奇数行
  Plan->Factor = Factor;
  Plan->FifoThold = FifoThold;
  Plan->WbCtrl0 = RKG_DISP_VOP2_WB_CTRL0_AXI_IDS | RKG_DISP_VOP2_WB_CTRL0_EN |
                  RKG_DISP_VOP2_WB_CTRL0_FMT_ARGB888 |
                  ((ScaleX != 0u) ? RKG_DISP_VOP2_WB_CTRL0_XSCALE : 0u) |
                  ((ThrowY != 0u) ? RKG_DISP_VOP2_WB_CTRL0_YTHROW_EN : 0u) |
                  ((Plan->ThrowMode != 0u) ? RKG_DISP_VOP2_WB_CTRL0_YTHROW_MODE : 0u);
  // 校准请求的假设是厂商读法：缩放时 bit7 写 1。结论未定时调用方传 RKG_DISP_WB_POL_VENDOR 做这一次请求。
  if (XscaleBit == 0u) {
    Plan->WbCtrl0 &= ~RKG_DISP_VOP2_WB_CTRL0_XSCALE;
  } else {
    Plan->WbCtrl0 |= RKG_DISP_VOP2_WB_CTRL0_XSCALE;
  }
  Plan->XspdFactor = ((Factor << RKG_DISP_VOP2_WB_FACTOR_SHIFT) & RKG_DISP_VOP2_WB_FACTOR_MASK) |
                     (FifoThold & RKG_DISP_VOP2_WB_FIFO_MASK);
  Plan->LutPortSel = VpId;
  Plan->LutPortSelMask = RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK;
  return RKG_DISP_WB_OK;
}

// LUT_PORT_SEL 的 [9:8] 写为视频端口号，其余位原样。与 Gamma 的选口（[13:12]）同一种读改写，互不影响。
uint32_t
RkgDispCalcWbLutPortSel (uint32_t Old, uint32_t VpId)
{
  if (VpId > RKG_DISP_VP3) {
    return Old;
  }
  return (Old & ~RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK) |
         ((VpId << RKG_DISP_VOP2_LUT_PORT_SEL_WB_SHIFT) & RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK);
}

// 写回的提交值：bit14（带写掩码）与 bit15 之外加写回所选端口自己的提交位；PORT_SYS 再加该口的 sys 提交位。
//   厂商打开写回靠本口提交 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16629-16631、2241-2270]。
//   PORT_SYS 不是厂商写法（厂商的保留面分支先写 SYS_WIN_REG_CFG_DONE、不带端口位，:2250-2256），只供诊断开关打开时试。
uint32_t
RkgDispCalcWbCommit (uint32_t VpId, uint32_t Mode)
{
  uint32_t Val;

  if (VpId > RKG_DISP_VP3) {
    return 0u;
  }
  Val = RKG_DISP_VOP2_CFG_DONE_WB | RKG_DISP_VOP2_CFG_DONE_PORT(VpId);
  if (Mode == RKG_DISP_WB_COMMIT_PORT) {
    return Val;
  }
  if (Mode == RKG_DISP_WB_COMMIT_PORT_SYS) {
    return Val | RKG_DISP_VOP2_CFG_DONE_SYS(VpId);
  }
  return 0u;
}

// 装填写表：次序照厂商 vop2_wb_commit——选口最先（立即生效），两个地址、因子、WB_CTRL0（使能在这一笔里）、
//   wb_dma_finish_and_en，最后是本口的提交值。CbCr 地址停在取帧缓冲里最大一帧之后（RKG_DISP_WB_UV_GUARD_OFF），
//   不留复位值 0：0 在 vop_mmu 的保护区里，CbCr 通道一写就是页错误（开发板实测 iova 0 写缺页）。厂商每次提交都写
//   yrgb_mst 与 uv_mst [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4793-4851]。Enable = 0 的预装填
//   让地址先于使能进生效寄存器，执行层核对装上了才打开。
uint32_t
RkgDispCalcWbArmWrites (const RKG_DISP_WB_PLAN *Plan, uint32_t SelOld, uint32_t FreqOld, uint32_t Enable,
                        uint32_t Mode, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  uint32_t I;
  uint32_t Commit;

  if (Plan == NULL || Out == NULL || Max < RKG_DISP_WB_ARM_WRITES || Plan->WbCtrl0 == 0u) {
    return 0u;
  }
  Commit = RkgDispCalcWbCommit(Plan->Vp, Mode);
  if (Commit == 0u) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_VOP2_LUT_PORT_SEL;
  Out[0].Val = RkgDispCalcWbLutPortSel(SelOld, Plan->Vp);
  Out[1].Off = RKG_DISP_VOP2_WB_YRGB_MST;
  Out[1].Val = (uint32_t)RKG_VOPMMU_WB_BASE;
  Out[2].Off = RKG_DISP_VOP2_WB_CBR_MST;
  Out[2].Val = (uint32_t)RKG_VOPMMU_WB_BASE + RKG_DISP_WB_UV_GUARD_OFF;
  Out[3].Off = RKG_DISP_VOP2_WB_XSPD_FACTOR;
  Out[3].Val = Plan->XspdFactor;
  Out[4].Off = RKG_DISP_VOP2_WB_CTRL0;
  Out[4].Val = (Enable != 0u) ? Plan->WbCtrl0 : (Plan->WbCtrl0 & ~RKG_DISP_VOP2_WB_CTRL0_EN);
  Out[5].Off = RKG_DISP_VOP2_VAR_FREQ_CTRL;
  Out[5].Val = (Enable != 0u) ? (FreqOld | RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) : FreqOld;
  Out[6].Off = RKG_DISP_VOP2_CFG_DONE;
  Out[6].Val = Commit;
  for (I = 0u; I < RKG_DISP_WB_ARM_WRITES; I++) {
    Out[I].Mask = RKG_DISP_LAYER_ANY;
  }
  return RKG_DISP_WB_ARM_WRITES;
}

// 关闭写表：照厂商 vop2_wb_disable 的三笔——使能清 0、wb_dma_finish_and_en 换回原值、只写 bit14 的提交值
//   [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:17248-17256]。VAR_FREQ_CTRL 的其余位取当前值。
uint32_t
RkgDispCalcWbOffWrites (const RKG_DISP_WB_PLAN *Plan, uint32_t FreqNow, uint32_t FreqOld, RKG_DISP_WIN_WRITE *Out,
                        uint32_t Max)
{
  uint32_t I;

  if (Plan == NULL || Out == NULL || Max < RKG_DISP_WB_OFF_WRITES || Plan->WbCtrl0 == 0u) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_VOP2_WB_CTRL0;
  Out[0].Val = Plan->WbCtrl0 & ~RKG_DISP_VOP2_WB_CTRL0_EN;
  Out[1].Off = RKG_DISP_VOP2_VAR_FREQ_CTRL;
  Out[1].Val = (FreqNow & ~RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) | (FreqOld & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH);
  Out[2].Off = RKG_DISP_VOP2_CFG_DONE;
  Out[2].Val = RKG_DISP_VOP2_CFG_DONE_WB;
  for (I = 0u; I < RKG_DISP_WB_OFF_WRITES; I++) {
    Out[I].Mask = RKG_DISP_LAYER_ANY;
  }
  return RKG_DISP_WB_OFF_WRITES;
}

// 取帧期间关掉写回的自动门控（bit31 总开关与 bit11 写回 aclk），结束后只把这两位换回原值。其余位取当前值：0x008 同时
//   管各接口的像素时钟使能，取帧期间别处改过的位不被盖回旧值。
uint32_t
RkgDispCalcWbAutoGating (uint32_t Now, uint32_t Old, uint32_t Hold)
{
  if (Hold != 0u) {
    return Now & ~RKG_DISP_WB_GATING_MASK;
  }
  return (Now & ~RKG_DISP_WB_GATING_MASK) | (Old & RKG_DISP_WB_GATING_MASK);
}

// 打开写回之前核对地址、因子与 WB_CTRL0 的 [9:1] 已进生效寄存器。比较的期望值取预装填写表本身，与实际写下去的值只有
//   一份来源。四项各记一个状态：0 = 表里没有，1 = 相同，2 = 不同；四项都是 1 才算装上。
uint32_t
RkgDispCalcWbLatched (const RKG_DISP_WIN_WRITE *Prime, uint32_t N, uint32_t YrgbNow, uint32_t CbrNow,
                      uint32_t Ctrl0Now, uint32_t XspdNow)
{
  uint32_t I;
  uint32_t HaveY = 0u;
  uint32_t HaveC = 0u;
  uint32_t HaveX = 0u;
  uint32_t HaveW = 0u;

  if (Prime == NULL || N != RKG_DISP_WB_ARM_WRITES) {
    return RKG_DISP_WB_NOT_LATCHED;
  }
  for (I = 0u; I < N; I++) {
    if (Prime[I].Off == RKG_DISP_VOP2_WB_YRGB_MST) {
      HaveY = (Prime[I].Val == YrgbNow) ? 1u : 2u;
    } else if (Prime[I].Off == RKG_DISP_VOP2_WB_CBR_MST) {
      HaveC = (Prime[I].Val == CbrNow) ? 1u : 2u;
    } else if (Prime[I].Off == RKG_DISP_VOP2_WB_XSPD_FACTOR) {
      HaveX = (Prime[I].Val == XspdNow) ? 1u : 2u;
    } else if (Prime[I].Off == RKG_DISP_VOP2_WB_CTRL0) {
      HaveW = ((Prime[I].Val & RKG_DISP_WB_CTRL0_LATCH_MASK) == (Ctrl0Now & RKG_DISP_WB_CTRL0_LATCH_MASK)) ? 1u : 2u;
    }
  }
  return (HaveY == 1u && HaveC == 1u && HaveX == 1u && HaveW == 1u) ? RKG_DISP_WB_OK : RKG_DISP_WB_NOT_LATCHED;
}

// 校准结论：尾段全是哨兵（Written 为 0）是厂商读法（bit7 = 1 表示缩放，只写半宽帧）；尾段全被写（Written
//   等于 TailWords）是 TRM 读法（bit7 = 1 表示关闭缩放，按源宽写出整帧）；其余（含没有尾段字）两种都不是。
uint32_t
RkgDispCalcWbCalibVerdict (uint32_t TailWords, uint32_t TailWritten)
{
  if (TailWords == 0u || TailWritten > TailWords) {
    return RKG_DISP_WB_CALIB_NEITHER;
  }
  if (TailWritten == 0u) {
    return RKG_DISP_WB_CALIB_VENDOR;
  }
  if (TailWritten == TailWords) {
    return RKG_DISP_WB_CALIB_TRM;
  }
  return RKG_DISP_WB_CALIB_NEITHER;
}

// 尾段区间：期望字节数之后、核对终点之前，按 32 位字核。终点在校准请求时是整帧末尾（SrcW * OutH * 4），
//   在常规取帧时是 CbCr 停放处的起点（RKG_DISP_WB_UV_GUARD_OFF）。两个输入都要是 4 的倍数；期望大于终点时没有可核的区间。输入不合格或越界时清零并返回 0。
uint32_t
RkgDispCalcWbTailCheck (uint32_t ExpectedBytes, uint32_t EndBytes, RKG_DISP_WB_TAIL *Out)
{
  if (Out == NULL) {
    return 0u;
  }
  Out->Offset = 0u;
  Out->Bytes = 0u;
  if ((ExpectedBytes & 3u) != 0u || (EndBytes & 3u) != 0u || ExpectedBytes > EndBytes) {
    return 0u;
  }
  Out->Offset = ExpectedBytes;
  Out->Bytes = EndBytes - ExpectedBytes;
  return 1u;
}

// ---- 取帧序列（DSP-SCAN-WB-RUN） -----------------------------------------------------------------------------------
// 寄存器序列放在这里，驱动（dispout_wb.c）与主机单测各接一套钩子：单测用假寄存器钉住"没装上不打开""缺省不试备用写法"
//   "打开没生效就关闭""超时走关闭""写回关上之后才改回 vp_id"与三个读改写寄存器的复原。次序与理由见 dispout_wb.h。

// 帧开始之后读一份：dsp_vcnt、CFG_DONE 与四个写回寄存器（生效值）。
static void
RkgDispWbFsRead (const RKG_DISP_WB_HOOKS *H, void *Ctx, uint32_t Vp, RKG_DISP_WB_FS_READ *F)
{
  F->Vcnt = (H->Read(Ctx, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> RKG_DISP_VOP2_VCNT_SHIFT) & RKG_DISP_VOP2_VCNT_MASK;
  F->Done = H->Read(Ctx, RKG_DISP_VOP2_CFG_DONE);
  F->Ctrl0 = H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0);
  F->Xspd = H->Read(Ctx, RKG_DISP_VOP2_WB_XSPD_FACTOR);
  F->Yrgb = H->Read(Ctx, RKG_DISP_VOP2_WB_YRGB_MST);
  F->Cbr = H->Read(Ctx, RKG_DISP_VOP2_WB_CBR_MST);
}

// 写一张装填写表（最后一笔是提交值），记下写前与写完立刻的 CFG_DONE 与写前的 dsp_vcnt。
static void
RkgDispWbTryWrite (const RKG_DISP_WB_HOOKS *H, void *Ctx, uint32_t Vp, const RKG_DISP_WIN_WRITE *W, uint32_t N,
                   RKG_DISP_WB_TRY *Tr)
{
  Tr->Commit = W[N - 1u].Val;
  Tr->DoneBefore = H->Read(Ctx, RKG_DISP_VOP2_CFG_DONE);
  Tr->VcntWrite = (H->Read(Ctx, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> RKG_DISP_VOP2_VCNT_SHIFT) &
                  RKG_DISP_VOP2_VCNT_MASK;
  Tr->DoneAfter = H->WriteSync(Ctx, W, N);
}

static void
RkgDispWbTraceStep (const RKG_DISP_WB_HOOKS *H, void *Ctx, uint32_t Step)
{
  if (H->Trace != NULL) {
    H->Trace(Ctx, Step);
  }
}

// 写表里某个偏移的写值；没有这一笔返回 0。
static uint32_t
RkgDispWbWriteOf (const RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Off)
{
  uint32_t I;

  for (I = 0u; I < N; I++) {
    if (W[I].Off == Off) {
      return W[I].Val;
    }
  }
  return 0u;
}

// ---- 取帧序列的主函数：预装填写表、等帧开始核对、打开、取帧、关闭与复原 -------------------------------
// 调用条件：PASSIVE；钩子的 Read/Write/WriteSync/WaitFs 全部非空，Plan 的 WbCtrl0 非 0 且 Vp ≤ 3；不持 Disp->Lock。
// 返回 RKG_DISP_WB_*；过程与失败步骤写 R（Step、Why、Wrote、Try）。寄存器序列见本节开头的说明。
uint32_t
RkgDispCalcWbRun (const RKG_DISP_WB_HOOKS *H, void *Ctx, const RKG_DISP_WB_PLAN *Plan, uint32_t Flags,
                  RKG_DISP_WB_RUN *R)
{
  RKG_DISP_WIN_WRITE Prime[RKG_DISP_WB_ARM_WRITES];
  RKG_DISP_WIN_WRITE Arm[RKG_DISP_WB_ARM_WRITES];
  RKG_DISP_WIN_WRITE Off[RKG_DISP_WB_OFF_WRITES];
  RKG_DISP_WB_FS_READ *F;
  uint32_t           Vp;
  uint32_t           N;
  uint32_t           NArm;
  uint32_t           Mode;
  uint32_t           Modes;
  uint32_t           K;
  uint32_t           I;
  uint32_t           Why;
  uint32_t           FsMode;
  uint32_t           FreqNow;

  if (R == NULL) {
    return RKG_DISP_WB_BAD_ARG;
  }
  memset(R, 0, sizeof(*R));
  R->Why = RKG_DISP_WB_BAD_ARG;
  R->Step = RKGPU_DISP_WB_STEP_WRITE;
  if (H == NULL || H->Read == NULL || H->Write == NULL || H->WriteSync == NULL || H->WaitFs == NULL ||
      Plan == NULL || Plan->WbCtrl0 == 0u || Plan->Vp > RKG_DISP_VP3) {
    return RKG_DISP_WB_BAD_ARG;
  }
  Vp = Plan->Vp;

  // ---- 1. 原值与门控 ----------------------------------------------------------------------------------------------
  R->RawBefore = H->Read(Ctx, RKG_DISP_VOP2_INTR_RAW_STATUS0) & RKG_DISP_WB_INTR_BITS;
  R->VpRawBefore = H->Read(Ctx, RKG_DISP_VOP2_VP_INT_RAW(Vp)) & RKG_DISP_VOP2_INT_POST_BUF_EMPTY;
  R->SelOld = H->Read(Ctx, RKG_DISP_VOP2_LUT_PORT_SEL);
  R->FreqOld = H->Read(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL);
  R->GateOld = H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL);
  RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_START);
  N = RkgDispCalcWbArmWrites(Plan, R->SelOld, R->FreqOld, 0u, RKG_DISP_WB_COMMIT_PORT, Prime, RKG_DISP_WB_ARM_WRITES);
  if (N != RKG_DISP_WB_ARM_WRITES) {
    return RKG_DISP_WB_BAD_ARG;
  }
  R->Wrote[0] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_CTRL0);
  R->Wrote[1] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_XSPD_FACTOR);
  R->Wrote[2] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_YRGB_MST);
  R->Wrote[3] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_CBR_MST);
  H->Write(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL, RkgDispCalcWbAutoGating(R->GateOld, R->GateOld, 1u));
  R->GateHeld = H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL);

  // ---- 2. 预装填：缺省只试 PORT ------------------------------------------------------------------------------------
  Modes = ((Flags & RKG_DISP_WB_RUN_TRY_SYS) != 0u) ? RKG_DISP_WB_COMMIT_MODES : 1u;
  Why = RKG_DISP_WB_NOT_LATCHED;
  for (Mode = RKG_DISP_WB_COMMIT_PORT; Mode < Modes; Mode++) {
    RKG_DISP_WB_TRY *Tr = &R->Try[Mode];

    R->Step = RKGPU_DISP_WB_STEP_WRITE;
    N = RkgDispCalcWbArmWrites(Plan, R->SelOld, R->FreqOld, 0u, Mode, Prime, RKG_DISP_WB_ARM_WRITES);
    if (N != RKG_DISP_WB_ARM_WRITES) {
      Why = RKG_DISP_WB_BAD_ARG;
      break;
    }
    R->Tries = Mode + 1u;
    RkgDispWbTryWrite(H, Ctx, Vp, Prime, N, Tr);
    if (Mode == RKG_DISP_WB_COMMIT_PORT) {
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_PRIME);
    }
    R->Step = RKGPU_DISP_WB_STEP_WAIT_ON;
    for (K = 0u; K < RKG_DISP_WB_LATCH_FS; K++) {
      if (H->WaitFs(Ctx, 0u) == 0u) {
        Why = RKG_DISP_WB_FS_TIMEOUT;
        break;
      }
      R->Waited++;
      F = &Tr->Fs[K];
      RkgDispWbFsRead(H, Ctx, Vp, F);
      Tr->Seen = K + 1u;
      Why = RkgDispCalcWbLatched(Prime, N, F->Yrgb, F->Cbr, F->Ctrl0, F->Xspd);
      if (Why == RKG_DISP_WB_OK) {
        Tr->Latched = 1u;
        break;
      }
    }
    if (Tr->Seen != 0u) {
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_FS1);
    }
    if (Why != RKG_DISP_WB_NOT_LATCHED) {
      break;                                       // 装上了（OK），或等帧开始超时
    }
  }
  if (Why == RKG_DISP_WB_NOT_LATCHED) {
    R->Step = RKGPU_DISP_WB_STEP_WRITE;            // 地址没装上：写回始终没打开
  }

  // ---- 3. 打开：装上了才写，核对使能已生效 --------------------------------------------------------------------------
  if (Why == RKG_DISP_WB_OK) {
    R->Mode = Mode;
    H->Write(Ctx, RKG_DISP_VOP2_INTR_CLR0, RKG_DISP_VOP2_INT_CLEAR(RKG_DISP_WB_INTR_BITS));
    R->RawBase = H->Read(Ctx, RKG_DISP_VOP2_INTR_RAW_STATUS0) &
                 (RKG_DISP_VOP2_WB_INTR_YRGB_FIFO_FULL | RKG_DISP_VOP2_WB_INTR_UV_FIFO_FULL);
    R->VpRawBase = H->Read(Ctx, RKG_DISP_VOP2_VP_INT_RAW(Vp)) & RKG_DISP_VOP2_INT_POST_BUF_EMPTY;
    R->Step = RKGPU_DISP_WB_STEP_WRITE;
    NArm = RkgDispCalcWbArmWrites(Plan, R->SelOld, R->FreqOld, 1u, Mode, Arm, RKG_DISP_WB_ARM_WRITES);
    if (NArm != RKG_DISP_WB_ARM_WRITES) {
      Why = RKG_DISP_WB_BAD_ARG;
    } else {
      RkgDispWbTryWrite(H, Ctx, Vp, Arm, NArm, &R->On);
      R->ArmWritten = 1u;
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_ARM);
      R->Step = RKGPU_DISP_WB_STEP_WAIT_ON;
      Why = RKG_DISP_WB_NOT_LATCHED;
      for (K = 0u; K < RKG_DISP_WB_LATCH_FS; K++) {
        if (H->WaitFs(Ctx, 0u) == 0u) {
          Why = RKG_DISP_WB_FS_TIMEOUT;
          break;
        }
        R->Waited++;
        F = &R->On.Fs[K];
        RkgDispWbFsRead(H, Ctx, Vp, F);
        R->On.Seen = K + 1u;
        if ((F->Ctrl0 & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u &&
            RkgDispCalcWbLatched(Arm, NArm, F->Yrgb, F->Cbr, F->Ctrl0, F->Xspd) == RKG_DISP_WB_OK) {
          R->On.Latched = 1u;
          Why = RKG_DISP_WB_OK;
          break;
        }
      }
      if (R->On.Seen != 0u) {
        RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_FS2);
      }
    }
  }

  // ---- 4. 关闭：写过打开表、超时或使能读到 1 时写关闭表；使能仍是 1 就等到它变 0（这一帧随之写完） --------------
  if (R->ArmWritten != 0u || Why == RKG_DISP_WB_FS_TIMEOUT ||
      (H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0) & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u) {
    if (Why == RKG_DISP_WB_OK) {
      R->Step = RKGPU_DISP_WB_STEP_DISABLE;
    }
    N = RkgDispCalcWbOffWrites(Plan, H->Read(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL), R->FreqOld, Off,
                               RKG_DISP_WB_OFF_WRITES);
    for (I = 0u; I < N; I++) {
      H->Write(Ctx, Off[I].Off, Off[I].Val);
    }
    R->OffWritten = 1u;
    RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_OFF);
    if (Why == RKG_DISP_WB_OK) {
      R->Step = RKGPU_DISP_WB_STEP_WAIT_OFF;
    }
    // 成功路径用主预算；失败路径（以及主预算在这里用完之后）用失败收尾的预算。
    FsMode = (Why == RKG_DISP_WB_OK) ? 0u : 1u;
    K = 0u;
    while (K < RKG_DISP_WB_LATCH_FS &&
           (H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0) & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u) {
      if (H->WaitFs(Ctx, FsMode) == 0u) {
        if (FsMode == 0u) {
          Why = RKG_DISP_WB_FS_TIMEOUT;
          FsMode = 1u;
          continue;
        }
        break;
      }
      R->Waited++;
      K++;
      R->OffSeen = K;
    }
    if (R->OffSeen != 0u) {
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_FS3);
    }
  }
  R->Closed = ((H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0) & RKG_DISP_VOP2_WB_CTRL0_EN) == 0u) ? 1u : 0u;
  if (Why == RKG_DISP_WB_OK && R->Closed == 0u) {
    Why = RKG_DISP_WB_NOT_LATCHED;                 // 关闭两个帧开始都没生效：缓冲可能仍在被写
  }

  // ---- 5. 复原：写回关上之后才改回 vp_id ----------------------------------------------------------------------------
  if (Why == RKG_DISP_WB_OK) {
    R->Step = RKGPU_DISP_WB_STEP_RESTORE;
  }
  if (R->Closed != 0u) {
    H->Write(Ctx, RKG_DISP_VOP2_LUT_PORT_SEL, R->SelOld);
    R->SelRestored = 1u;
  }
  FreqNow = H->Read(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL);
  H->Write(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL,
           (FreqNow & ~RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) | (R->FreqOld & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH));
  H->Write(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL,
           RkgDispCalcWbAutoGating(H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL), R->GateOld, 0u));
  R->GateEnd = H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL);
  R->RawAfter = H->Read(Ctx, RKG_DISP_VOP2_INTR_RAW_STATUS0) & RKG_DISP_WB_INTR_BITS;
  R->VpRawAfter = H->Read(Ctx, RKG_DISP_VOP2_VP_INT_RAW(Vp)) & RKG_DISP_VOP2_INT_POST_BUF_EMPTY;
  R->NewBits = (R->RawAfter & (RKG_DISP_VOP2_WB_INTR_YRGB_FIFO_FULL | RKG_DISP_VOP2_WB_INTR_UV_FIFO_FULL) &
                ~R->RawBase) | (R->VpRawAfter & ~R->VpRawBase);
  R->Why = Why;
  return Why;
}

// 总预算：每次等待一帧之内看到回绕，再迟一个睡眠粒度才看到，2 倍余量。
uint64_t
RkgDispCalcWbBudget (uint32_t Period100ns, uint32_t Tick100ns, uint32_t Waits)
{
  uint64_t Period = (Period100ns != 0u) ? Period100ns : RKG_DISP_WB_PERIOD_100NS_DEFAULT;
  uint64_t Tick = (Tick100ns != 0u) ? Tick100ns : RKG_DISP_WB_TICK_100NS_DEFAULT;

  return 2ull * (uint64_t)Waits * (Period + Tick);
}

// 取帧之后的判定：帧区全是哨兵最先判（写回没写时尾段同样全是哨兵，按旧次序会被当成厂商读法记下）。
uint32_t
RkgDispCalcWbJudge (uint32_t Calib, uint32_t FrameWritten, uint32_t TailWords, uint32_t TailWritten,
                    uint32_t NewBits, uint32_t *Polarity)
{
  uint32_t Verdict;

  if (Polarity != NULL) {
    *Polarity = RKG_DISP_WB_POL_UNKNOWN;
  }
  if (FrameWritten == 0u) {
    return RKG_DISP_WB_NO_WRITE;
  }
  if (NewBits != 0u) {
    return RKG_DISP_WB_FIFO_FULL;
  }
  if (Calib != 0u) {
    Verdict = RkgDispCalcWbCalibVerdict(TailWords, TailWritten);
    if (Verdict == RKG_DISP_WB_CALIB_NEITHER) {
      return RKG_DISP_WB_CALIB_BAD;
    }
    if (Polarity != NULL) {
      *Polarity = (Verdict == RKG_DISP_WB_CALIB_VENDOR) ? RKG_DISP_WB_POL_VENDOR : RKG_DISP_WB_POL_TRM;
    }
    return RKG_DISP_WB_OK;
  }
  return (TailWritten != 0u) ? RKG_DISP_WB_TAIL_DIRTY : RKG_DISP_WB_OK;
}

// 原因码 → 固定英文名（日志用）。同一个原因在日志、Escape 的返回与 gpudiag 的判读表里只对一种写法。
const char *
RkgDispCalcWbWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_WB_OK:              return "ok";
    case RKG_DISP_WB_BAD_ARG:         return "the plan output is null";
    case RKG_DISP_WB_BAD_PORT:        return "the video port number is outside the port table";
    case RKG_DISP_WB_POLARITY:        return "x-scale polarity is not calibrated";
    case RKG_DISP_WB_CALIB_WIDE:      return "the calibration port is wider than 1920";
    case RKG_DISP_WB_SIZE:            return "the writeback output size is not usable";
    case RKG_DISP_WB_PORT_OFF:        return "the port is not lit";
    case RKG_DISP_WB_NO_LAYER:        return "the port has no open layer";
    case RKG_DISP_WB_NOT_D0:          return "the adapter is not in D0";
    case RKG_DISP_WB_MMU_NOT_READY:   return "vop_mmu paging is not ready";
    case RKG_DISP_WB_PHYS_ACCESS_OFF: return "DiagPhysAccess is not 1";
    case RKG_DISP_WB_FS_TIMEOUT:      return "waiting for the frame start timed out";
    case RKG_DISP_WB_FIFO_FULL:       return "the writeback FIFO was full";
    case RKG_DISP_WB_TAIL_DIRTY:      return "the buffer tail was written past the expected size";
    case RKG_DISP_WB_NO_CONTEXT:      return "the display context is absent";
    case RKG_DISP_WB_CALIB_BAD:       return "the calibration saw neither polarity reading";
    case RKG_DISP_WB_BAD_OP:          return "the operation is not one of calibrate, capture, read, release";
    case RKG_DISP_WB_READ_RANGE:      return "the read offset and byte count are outside the frame buffer";
    case RKG_DISP_WB_READ_NONE:       return "no capture has succeeded yet";
    case RKG_DISP_WB_READ_SIZE:       return "the read byte count does not fit the escape buffer";
    case RKG_DISP_WB_ALLOC:           return "the frame buffer pages or mapping are not available";
    case RKG_DISP_WB_NOT_LATCHED:     return "the writeback address registers did not take the written values";
    case RKG_DISP_WB_NO_WRITE:        return "the writeback wrote nothing into the frame";
    default:                          return "unknown";
  }
}

// 0xE10 的 Op 与端口号：Op 只能是 1（校准）、2（取帧）、3（读出）、4（释放），端口号（显示口/目标号）在端口表内。
uint32_t
RkgDispCalcWbArg (uint32_t Op, uint32_t Port)
{
  if (Op < 1u || Op > 4u) {
    return RKG_DISP_WB_BAD_OP;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_WB_BAD_PORT;
  }
  return RKG_DISP_WB_OK;
}

// 取帧与校准的前提，按文档的次序核对。入参由执行层在现场取（D0、显示上下文、RkgDispVpScanning、图层的使能位、
//   RkgVopMmuReady、极性结论），判定只在这里，Escape 与主机单测共用。
uint32_t
RkgDispCalcWbGate (uint32_t Port, uint32_t InD0, uint32_t HasDisp, uint32_t PortLit, uint32_t LayerOn,
                   uint32_t MmuReady, uint32_t Polarity)
{
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_WB_BAD_PORT;
  }
  if (InD0 == 0u) {
    return RKG_DISP_WB_NOT_D0;
  }
  if (HasDisp == 0u) {
    return RKG_DISP_WB_NO_CONTEXT;
  }
  if (PortLit == 0u) {
    return RKG_DISP_WB_PORT_OFF;
  }
  if (LayerOn == 0u) {
    return RKG_DISP_WB_NO_LAYER;
  }
  if (MmuReady == 0u) {
    return RKG_DISP_WB_MMU_NOT_READY;
  }
  if (Polarity != RKG_DISP_WB_POL_VENDOR && Polarity != RKG_DISP_WB_POL_TRM) {
    return RKG_DISP_WB_POLARITY;
  }
  return RKG_DISP_WB_OK;
}

// 读出（Op 3）的区间：按 32 位字取、不越出取帧缓冲、字节数不为 0；超过信封余量按"装不下"分开。调用方把缓冲长度
//   传成整段 8 MiB，MaxBytes 是信封减去信封头与出参固定部分。
uint32_t
RkgDispCalcWbReadRange (uint32_t Offset, uint32_t Bytes, uint32_t BufferBytes, uint32_t MaxBytes)
{
  if (Bytes == 0u || (Offset & 3u) != 0u || (Bytes & 3u) != 0u || Offset > BufferBytes ||
      Bytes > BufferBytes - Offset) {
    return RKG_DISP_WB_READ_RANGE;
  }
  if (Bytes > MaxBytes) {
    return RKG_DISP_WB_READ_SIZE;
  }
  return RKG_DISP_WB_OK;
}
