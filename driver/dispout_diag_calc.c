// dispout_diag_calc.c：显示诊断的纯映射——把快照算成两种读法要回的值。
// 文档：KMD-DIAG-DDIAG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的每个字段的含义见 WDK km/dispmprt.h 的 DXGK_DISPLAYSTATE_NONINTRUSIVE 与 DXGK_DISPLAYSTATE_INTRUSIVE，
// 说明页见 ext-src/windows-driver-docs-ddi-dispmprt 的同名文件；每个字段的取法与依据见
// docs/kmd/diagnostics/display-diag/design.md 的字段表。本文件逐行照那张表写，判定次序与表中行的次序相同。
//
// 本文件不包含 rk3588gpu.h/ntddk.h，也不包含 dispmprt.h：镜像结构在 dispdiag.h，字段次序与系统结构相同。内核不做
// 浮点运算，采样伽马与颜色矩阵按 IEEE 754 单精度位型写（写法同 dispout_mpo.h 的 RKG_DISP_MPO_STRETCH_8_BITS）。
//
// 本文件不发事务、不读寄存器、不加锁：只做整数与位运算，可被 DDI、Escape 与主机单测按同一份调用。
#include "dispdiag.h"
#include "dispout_edid.h"   // RKG_DISP_EDID_LINK_WHY_NO_CAP（链路上限的来源）

// =====================================================================================================================
// float 位型：有理数 Num / Den 换成 IEEE 754 单精度位型，就近舍入、偶数优先
//
// 只用 32 位与 64 位整数：Num < Den 时先把 Num 左移到位（每移一位指数减 1），Num 不小于两倍的 Den 时把 Den 左移
// （每移一位指数加 1），得到 Num / Den 落在 [1, 2) 的规约形式与指数。尾数取 24 位有效数，余数与半个单位的比较决定
// 进位，正好半个单位时留偶数（与 x86 的默认舍入方式相同）。Den 为 0 或 Num 为 0 时返回 0，调用方不必另判。
// =====================================================================================================================
static uint32_t
RkgDispDiagFloatBits (uint64_t Num, uint64_t Den, uint32_t Sign)
{
  uint64_t P;
  uint64_t Q;
  uint64_t R;
  int32_t  Exp = 0;

  if (Den == 0u || Num == 0u) {
    return 0u;
  }
  // 先把比值规约到 [1, 2)：Num 太小时左移它，Num 太大时左移 Den。两个循环最多各走 63 步，Num 与 Den 都在 64 位内。
  while (Num < Den) {
    Num <<= 1;
    Exp--;
  }
  while (Num >= (Den << 1)) {
    Den <<= 1;
    Exp++;
  }
  // 24 位有效数：Num / Den 属于 [2^23, 2^24)。Num 最大 2^33（UnitFloatBits 的左移）与 2^31（颜色矩阵），
  // 左移 23 位后不超过 2^56，64 位装得下。
  P = Num << 23;
  Q = P / Den;
  R = P % Den;
  if ((R << 1) > Den || ((R << 1) == Den && (Q & 1u) != 0u)) {
    Q++;
  }
  if (Q >= (1u << 24)) {
    Q >>= 1;                                   // 舍入之后进了 2.0：尾数右移一位、指数加一
    Exp++;
  }
  // Exp 只可能是 [-32, 31]（被调用的两个入口的取值范围），偏置后落在 1～158 之间，不会访问到 0 与 0xFF。
  return (Sign << 31) | ((uint32_t)(Exp + 127) << 23) | (uint32_t)(Q & 0x7FFFFFu);
}

uint32_t
RkgDispDiagUnitFloatBits (uint32_t Value, uint32_t Max)
{
  if (Max == 0u || Value == 0u) {
    return 0x00000000u;                        // 0 与"没有量程"都报 0.0
  }
  if (Value >= Max) {
    return 0x3F800000u;                        // 满量程报 1.0；超过量程的输入夹到 1.0
  }
  return RkgDispDiagFloatBits((uint64_t)Value, (uint64_t)Max, 0u);
}

// =====================================================================================================================
// 采样伽马与颜色矩阵（dxgi 与显示诊断共用 DXGK_DIAG_DISPLAY_SAMPLED_GAMMA 的布局）
//
// 下标：第 i 个采样取 LUT 的第 (i × (N − 1) + 7) / 15 项（整数除法），N = 1024。加 7 是半个取样间隔的就近取整：
// 15 个间隔覆盖 0～1023，每格宽 1023 / 15 = 68.2，加 7 后落到格心。三个通道用同一条下标，但各从这一项自己的
// 位段取值（R[9:0]、G[19:10]、B[29:20]，见 dispout_regs.h 的 RKG_DISP_GAMMA_LUT_* 掩码与移位），所以三个通道的
// 采样值可以不同，各自换算成 float 位型。期望值按上面的下标算式与各通道位段从 LUT 项推出，单测按它核对。
// =====================================================================================================================

void
RkgDispDiagSampleGamma (const uint32_t *Lut, uint32_t Entries, const int32_t *CtmQ16, RKG_DISP_DIAG_GAMMA *Out)
{
  uint32_t N;
  uint32_t i;

  if (Out == NULL) {
    return;
  }
  N = (Lut != NULL && Entries != 0u) ? Entries : RKG_DISP_GAMMA_LUT_ENTRIES;
  for (i = 0u; i < RKG_DISP_DIAG_GAMMA_SAMPLES; i++) {
    uint32_t Index = (i * (N - 1u) + 7u) / 15u;
    uint32_t Red;
    uint32_t Green;
    uint32_t Blue;

    if (Lut != NULL && Entries != 0u) {
      uint32_t Entry = Lut[Index];

      // 一项里三个通道各自打包在自己的 10 位：分别取位，分别换算。
      Red = (Entry & RKG_DISP_GAMMA_LUT_R_MASK) >> RKG_DISP_GAMMA_LUT_R_SHIFT;
      Green = (Entry & RKG_DISP_GAMMA_LUT_G_MASK) >> RKG_DISP_GAMMA_LUT_G_SHIFT;
      Blue = (Entry & RKG_DISP_GAMMA_LUT_B_MASK) >> RKG_DISP_GAMMA_LUT_B_SHIFT;
    } else {
      // 目标没设过伽马：三个通道都取恒等 LUT 的第 Index 项。
      Red = Index;
      Green = Index;
      Blue = Index;
    }
    Out->Red[i] = RkgDispDiagUnitFloatBits(Red, N - 1u);
    Out->Green[i] = RkgDispDiagUnitFloatBits(Green, N - 1u);
    Out->Blue[i] = RkgDispDiagUnitFloatBits(Blue, N - 1u);
  }

  // 颜色矩阵：没有生效的颜色变换时写单位矩阵（对角 1.0、其余 0）。3×4 的第四列是常量偏移，诊断只要 3×3。
  for (i = 0u; i < 3u; i++) {
    uint32_t c;

    for (c = 0u; c < 3u; c++) {
      // 单位矩阵就是 Q16 的对角 65536、其余 0：两种输入走同一条换算，少一份算例。
      int32_t  Cell = (CtmQ16 != NULL) ? CtmQ16[i * 4u + c] : ((i == c) ? 65536 : 0);
      uint32_t Sign = 0u;

      if (Cell < 0) {
        Sign = 1u;
        Cell = (int32_t)(0u - (uint32_t)Cell);   // 取绝对值：Q16 的负号单独进符号位
      }
      Out->ColorMatrix[i][c] = RkgDispDiagFloatBits((uint64_t)(uint32_t)Cell, 65536u, Sign);
    }
  }
}

// =====================================================================================================================
// 每个字段的取法（design.md 那张表逐行的实现）
//
// 判定次序就是表里行的次序：目标号越界 → 连接态 → 没接就停 → 其余各行。非侵入读法只做判定，不读任何东西；
// 侵入读法的现场读数（DPCD 与寄存器）由调用方放锁后取好放进快照，本文件不判断它们是怎么来的。
// =====================================================================================================================

// 拓扑：两个 HDMI 口点对点；DP 的口按 DPCD 0x005 的 DOWNSTREAMPORT_PRESENT 分"下游是转换器"与点对点，
// 能力没读到时报"不知道"。本驱动不支持 DP MST，从不报 HUB。
static uint32_t
RkgDispDiagTopology (const RKG_DISP_DIAG_SNAP *Snap)
{
  if (Snap->Target != RKG_DISP_TGT_DP) {
    return RKG_DISP_DIAG_TOPO_DIRECTLY;
  }
  if (Snap->DpCapsValid == 0u) {
    return RKG_DISP_DIAG_TOPO_UNKNOWN;
  }
  return (Snap->DpDownstreamPort != 0u) ? RKG_DISP_DIAG_TOPO_INDIRECT_CONV : RKG_DISP_DIAG_TOPO_DIRECTLY;
}

// DP 链路是否全部就绪：通道间对齐（DPCD 0x204 的 bit0）与每个通道的低三位（时钟恢复、均衡、符号锁定）。
// 每通道状态的高一位是保留位，不参与比较。位的位置与 driver/dispout_dp.h 的 RkgDpCalcLaneStatus、
// RkgDpCalcChannelEqOk 相同；本文件不能包含那个头（它末尾有 _NTDDK_ 段），按同一份布局写在这里。
static uint32_t
RkgDispDiagDpLinkOk (const RKG_DISP_DIAG_SNAP *Snap)
{
  uint32_t Lane;

  if ((Snap->DpLinkStatus[2] & 0x01u) == 0u) {
    return 0u;
  }
  for (Lane = 0u; Lane < Snap->DpLanes && Lane < 4u; Lane++) {
    uint32_t St = (uint32_t)((Snap->DpLinkStatus[Lane / 2u] >> (4u * (Lane % 2u))) & 0xFu);

    if ((St & 0x7u) != 0x7u) {
      return 0u;
    }
  }
  return 1u;
}

// 链路状态：TMDS 没有链路训练；FRL 与 DP 有，按训练结果与链路状态报。训练没做、状态不全一律 FAILED——
// 系统据此知道这条链路此刻没在正常出图。
static uint32_t
RkgDispDiagLinkState (const RKG_DISP_DIAG_SNAP *Snap)
{
  if (Snap->Target != RKG_DISP_TGT_DP) {
    if (Snap->LinkKind == RKG_DISP_DIAG_LINK_FRL) {
      return (Snap->FrlTrained != 0u && Snap->FrlOk != 0u) ? RKG_DISP_DIAG_LINKSTATE_STABLE
                                                          : RKG_DISP_DIAG_LINKSTATE_FAILED;
    }
    return RKG_DISP_DIAG_LINKSTATE_NOTAPPLICABLE;
  }
  if (Snap->DpTrained == 0u || Snap->DpLanes == 0u) {
    return RKG_DISP_DIAG_LINKSTATE_FAILED;
  }
  return (RkgDispDiagDpLinkOk(Snap) != 0u) ? RKG_DISP_DIAG_LINKSTATE_STABLE : RKG_DISP_DIAG_LINKSTATE_FAILED;
}

void
RkgDispDiagMapNonIntrusive (const RKG_DISP_DIAG_SNAP *Snap, RKG_DISP_DIAG_NONINTR *Out)
{
  if (Snap == NULL || Out == NULL) {
    return;
  }

  // 目标号越界：其余字段不写（系统给的 VidPnTargetId 与预置值原样留着），只报子状态。
  if (Snap->Target >= RKG_DISP_TGT_COUNT) {
    Out->ReturnSubStatus = RKG_DISP_DIAG_SUB_VIDPNTARGETID_NOT_FOUND;
    return;
  }

  // 没接显示器：只写连接态。说明页要求这时只填 DXGK_DIAG_DISPLAY_CONNECTIVITY，系统忽略其余字段。
  if (Snap->InPortMask == 0u || Snap->Connected == 0u) {
    Out->DisplayConnectivity = RKG_DISP_DIAG_CONN_NOT_CONNECTED;
    Out->ReturnSubStatus = RKG_DISP_DIAG_SUB_SUCCESS;
    return;
  }

  Out->DisplayConnectivity = RKG_DISP_DIAG_CONN_CONNECTED;
  Out->DisplayLidState = RKG_DISP_DIAG_LID_NOTAPPLICABLE;   // 开发板没有盖子与内置面板
  Out->DisplayTopology = RkgDispDiagTopology(Snap);
  Out->DisplayLinkState = RkgDispDiagLinkState(Snap);
  // 模式设置：两个字段记的是最近一次被收下并生效的 SetTimingsFromVidPn 路径。
  Out->DisplayModeSet = (Snap->SetTimingValid != 0u && Snap->SetTimingActive != 0u) ? RKG_DISP_DIAG_MODESET_YES
                                                                                   : RKG_DISP_DIAG_MODESET_NO;
  // 非侵入读法不发事务、不读寄存器，没有可以失败的一步，子状态恒为 SUCCESS。
  Out->ReturnSubStatus = RKG_DISP_DIAG_SUB_SUCCESS;
}

void
RkgDispDiagMapIntrusive (const RKG_DISP_DIAG_SNAP *Snap, RKG_DISP_DIAG_INTR *Out)
{
  uint32_t Sub = RKG_DISP_DIAG_SUB_SUCCESS;
  uint32_t Lit;

  if (Snap == NULL || Out == NULL) {
    return;
  }

  // 目标号越界：只写子状态，其余字段（含系统预置的 −1）原样留着。
  if (Snap->Target >= RKG_DISP_TGT_COUNT) {
    Out->ReturnSubStatus = RKG_DISP_DIAG_SUB_VIDPNTARGETID_NOT_FOUND;
    return;
  }

  // 没接显示器：写子状态 MONITOR_NOT_CONNECTED，其余字段不写。侵入读法没有连接态字段，这是告知系统没接的唯一途径。
  if (Snap->InPortMask == 0u || Snap->Connected == 0u) {
    Out->ReturnSubStatus = RKG_DISP_DIAG_SUB_MONITOR_NOT_CONNECTED;
    return;
  }

  // 显示器就绪：DP 现读的 DPCD 0x600 为 D0 时 READY，其它值 NOT_READY；读失败另加硬件错误位。
  // HDMI 接收端没有可读的电源状态，按 EDID 是否有效判。
  if (Snap->Target == RKG_DISP_TGT_DP) {
    if (Snap->DpcdSetPowerValid == 0u) {
      Out->MonitorState = RKG_DISP_DIAG_MONITOR_NOT_READY;
      Sub |= RKG_DISP_DIAG_SUB_ERROR_HARDWARE;
    } else {
      Out->MonitorState = (Snap->DpcdSetPower == 0x01u) ? RKG_DISP_DIAG_MONITOR_READY
                                                        : RKG_DISP_DIAG_MONITOR_NOT_READY;
    }
  } else {
    Out->MonitorState = (Snap->EdidValid != 0u) ? RKG_DISP_DIAG_MONITOR_READY : RKG_DISP_DIAG_MONITOR_NOT_READY;
  }

  // 扫描状态：口已按显示器电源关停，或没有出图 → DISABLED；出图但这个口上没有任何使能的图层（只有背景色）→
  // ACTIVE_BLACK；否则 ACTIVE。出图判据按目标分两路：目标 2 取 DP 的视频流已打开（RkgDispVpLit 只接受端口 0/1），
  // 目标 0、1 取视频口在出图（与 0xE04 的 Lit 同一判据）。
  Lit = (Snap->Target == RKG_DISP_TGT_DP) ? Snap->DpStreamOn : Snap->VpLit;
  if (Snap->PortPowerOff != 0u || Lit == 0u) {
    Out->DisplayScanoutState = RKG_DISP_DIAG_SCANOUT_DISABLED;
  } else if (Snap->EnabledLayers == 0u) {
    Out->DisplayScanoutState = RKG_DISP_DIAG_SCANOUT_ACTIVE_BLACK;
  } else {
    Out->DisplayScanoutState = RKG_DISP_DIAG_SCANOUT_ACTIVE;
  }

  // 采样伽马与颜色矩阵：没设过伽马时按恒等 LUT，没有生效的颜色变换时写单位矩阵。
  RkgDispDiagSampleGamma((Snap->GammaValid != 0u) ? Snap->Gamma : NULL,
                         (Snap->GammaValid != 0u) ? RKG_DISP_GAMMA_LUT_ENTRIES : 0u,
                         (Snap->CtmValid != 0u) ? &Snap->Ctm[0][0] : NULL, &Out->DisplaySampledGamma);

  // 扫描缓冲内容：本驱动不读 VOP2 的帧校验，读整帧算直方图要映射整帧、超出"不改变状态、5 秒内完成"的范围。
  // 校验值报 UNKNOWN，最小与最大像素值报 0。
  Out->DisplayBufferContent.ScanoutBufferCrc = RKG_DISP_DIAG_CRC_UNKNOWN;
  Out->DisplayBufferContent.MinPixelValue = 0;
  Out->DisplayBufferContent.MaxPixelValue = 0;

  // 硬件错误：本口 INT_RAW 的 POST_BUF_EMPTY（bit4）为 1 → 扫描欠载；否则 NONE。锁存位不清，理由见 0xE04 的
  // 查询体（清它属于中断服务例程，诊断抢着清可能抹掉还没处理的锁存事件）。
  Out->DisplayErrorState = ((Snap->IntRaw & 0x10u) != 0u) ? RKG_DISP_DIAG_ERR_SCANOUT_UNDERFLOW
                                                          : RKG_DISP_DIAG_ERR_NONE;

  // 带宽：HDMI 看当拍字符率与这台显示器的链路上限，上限来源是 NO_CAP（没有能力块）时不知道真实上限，报 UNKNOWN。
  // DP 看当前时序要的码率与"通道数 × 每通道速率"，未训练时不报结论。
  if (Snap->Target == RKG_DISP_TGT_DP) {
    uint64_t Need;

    if (Snap->DpTrained == 0u || Snap->DpLanes == 0u || Snap->DpRateKhz == 0u) {
      Out->DisplayBandwidth = RKG_DISP_DIAG_BW_UNKNOWN;
    } else {
      Need = (uint64_t)Snap->DpClockKhz * Snap->DpBitsPerPixel / 8u;
      Out->DisplayBandwidth = (Need <= (uint64_t)Snap->DpLanes * Snap->DpRateKhz) ? RKG_DISP_DIAG_BW_SUFFICIENT
                                                                                 : RKG_DISP_DIAG_BW_LINK_LIMITED;
    }
  } else if (Snap->LinkWhy == (uint32_t)RKG_DISP_EDID_LINK_WHY_NO_CAP) {
    Out->DisplayBandwidth = RKG_DISP_DIAG_BW_UNKNOWN;
  } else {
    Out->DisplayBandwidth = (Snap->CharRateKhz <= Snap->LinkMaxKhz) ? RKG_DISP_DIAG_BW_SUFFICIENT
                                                                    : RKG_DISP_DIAG_BW_LINK_LIMITED;
  }

  // 读法不发生可见副作用，从不置 CAUSED_GLITCH 与 CHANGED_DISPLAY_STATE。
  Out->ReturnSubStatus = Sub;
}
