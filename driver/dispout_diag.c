// dispout_diag.c：显示诊断的快照——把一个目标的原始量拷进 RKG_DISP_DIAG_SNAP。
// 文档：KMD-DIAG-DDIAG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 两层分工与每个字段的取法见 docs/kmd/diagnostics/display-diag/design.md，快照逐项的来源见同目录的 reference.md。
// 本文件只取数、不做判定：连接态、链路训练结果、开关与寄存器读数按原值填进快照，算成枚举值的工作全在
// dispout_diag_calc.c 的纯函数里。
// 另填 0xE03 的线路、Present、多平面翻页计数、Gamma 与 DP 五块（escape.c 的块表转调，本文件末节）：只搬 RKG_DISP 的
// 记录与计数，Gamma 块在调用方判定能读时另读 VOP2 的三个寄存器（只读）。
//
// 取数的次序：
//   1. Disp->Lock 里一次拷完软件状态，锁里只有内存拷贝与 RkgDispVpLit 的状态位读：不读寄存器、不发 DDC/AUX、
//      不调可能阻塞的函数。
//   2. 放锁后取 0xE04 已有的链路记录（RkgDispLinkQuery，Regs = FALSE：只算软件记录，不读寄存器、不发 SCDC 事务）。
//   3. 侵入读法的现场读数放在最后：本口 VP 的 INT_RAW、本口使能的图层数；目标 2 已接时现读 DPCD 0x600。
//      0xE04 的第 2 版块走"不发 AUX"的一路（NoAux = TRUE）：那一笔 DPCD 读换成按 DP 视频流是否打开推算电源态
//      （流已开 = D0、未开 = D3），因此 Escape 查询里一笔 AUX 事务都不发。
//
// 全程只读：不写任何寄存器，不清 INT_RAW 的锁存位（清它是中断服务例程的事），非侵入读法不发任何 DDC/AUX 事务。
// IRQL 与同步：PASSIVE、零级同步（系统的接口与两个读法都在这一级调用）。Disp->Lock 是 KMUTEX，侵入读法的 AUX 读用
// KeStallExecutionProcessor 轮询。
#include "dispout.h"
#include "dispdiag.h"
#include "dispout_mpo.h"   // 窗口类别与块内偏移（RkgDispCalcMpoWinRegs）、归属位（RkgDispCalcLayerOwner）

// DP 的每像素位数：本驱动只按 8 位 RGB 出图，每像素 24 位，与 RkgDpCalcBandwidthOk 在训练时的口径相同。映射函数按
// "像素时钟 × 每像素位数 ÷ 8" 算码率，填位深（8）会把要的码率少算三倍。
#define RKG_DIAG_DP_BITS_PER_PIXEL  24u

// 读法调用日志：最多列几个目标（系统的上限是非侵入 8 个、侵入 4 个），以及那一行留给逐项目标的字节数。
#define RKG_DISP_DIAG_LOG_TARGETS   8u
#define RKG_DISP_DIAG_LOG_CHARS     192u

// DPCD 能力区的第一个字节是 0x0000；下游端口存在位（0x005 的 bit0）由 DP 模块解析成 RKG_DP_CAPS.IsBranch。
C_ASSERT(RKG_DP_DPCD_CAPS == 0x0000u && RKG_DP_DPCD_SET_POWER == 0x0600u);
C_ASSERT(RKG_DISP_DIAG_GAMMA_SAMPLES == MAX_NUM_OF_GAMMA_SAMPLES_FOR_DIAGNOSTICS);

// ---- 镜像结构与系统结构逐字段对齐（km/dispmprt.h）---------------------------------------------------------------------
// 镜像在 dispdiag.h 按本驱动自己的写法定义，纯函数文件与主机单测都不包含系统头；对齐只能在这里做：大小、每个字段的
// 偏移与映射函数用到的枚举取值逐项钉在系统结构上，系统头改一句就编不过。
C_ASSERT(sizeof(RKG_DISP_DIAG_NONINTR) == sizeof(DXGK_DISPLAYSTATE_NONINTRUSIVE));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_NONINTR, VidPnTargetId) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_NONINTRUSIVE, VidPnTargetId));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_NONINTR, DisplayConnectivity) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_NONINTRUSIVE, DisplayConnectivity));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_NONINTR, DisplayLidState) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_NONINTRUSIVE, DisplayLidState));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_NONINTR, DisplayTopology) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_NONINTRUSIVE, DisplayTopology));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_NONINTR, DisplayLinkState) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_NONINTRUSIVE, DisplayLinkState));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_NONINTR, DisplayModeSet) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_NONINTRUSIVE, DisplayModeSet));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_NONINTR, ReturnSubStatus) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_NONINTRUSIVE, ReturnSubStatus));

C_ASSERT(sizeof(RKG_DISP_DIAG_GAMMA) == sizeof(DXGK_DIAG_DISPLAY_SAMPLED_GAMMA));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_GAMMA, Red) == FIELD_OFFSET(DXGK_DIAG_DISPLAY_SAMPLED_GAMMA, Red));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_GAMMA, Green) == FIELD_OFFSET(DXGK_DIAG_DISPLAY_SAMPLED_GAMMA, Green));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_GAMMA, Blue) == FIELD_OFFSET(DXGK_DIAG_DISPLAY_SAMPLED_GAMMA, Blue));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_GAMMA, ColorMatrix) ==
         FIELD_OFFSET(DXGK_DIAG_DISPLAY_SAMPLED_GAMMA, ColorMatrix));

C_ASSERT(sizeof(RKG_DISP_DIAG_BUFFER_CONTENT) == sizeof(DXGK_DIAG_SCANOUT_BUFFER_CONTENT));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_BUFFER_CONTENT, ScanoutBufferCrc) ==
         FIELD_OFFSET(DXGK_DIAG_SCANOUT_BUFFER_CONTENT, ScanoutBufferCrc));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_BUFFER_CONTENT, MinPixelValue) ==
         FIELD_OFFSET(DXGK_DIAG_SCANOUT_BUFFER_CONTENT, ScanoutBufferHistogram.MinPixelValue));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_BUFFER_CONTENT, MaxPixelValue) ==
         FIELD_OFFSET(DXGK_DIAG_SCANOUT_BUFFER_CONTENT, ScanoutBufferHistogram.MaxPixelValue));

C_ASSERT(sizeof(RKG_DISP_DIAG_INTR) == sizeof(DXGK_DISPLAYSTATE_INTRUSIVE));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, VidPnTargetId) == FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, VidPnTargetId));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, MonitorState) == FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, MonitorState));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, DisplayScanoutState) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, DisplayScanoutState));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, DisplaySampledGamma) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, DisplaySampledGamma));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, DisplayBufferContent) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, DisplayBufferContent));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, DisplayErrorState) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, DisplayErrorState));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, DisplayBandwidth) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, DisplayBandwidth));
C_ASSERT(FIELD_OFFSET(RKG_DISP_DIAG_INTR, ReturnSubStatus) ==
         FIELD_OFFSET(DXGK_DISPLAYSTATE_INTRUSIVE, ReturnSubStatus));

C_ASSERT(RKG_DISP_DIAG_CONN_UNINITIALIZED == DXGK_DIAG_DISPLAY_CONNECTIVITY_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_CONN_NOT_CONNECTED == DXGK_DIAG_DISPLAY_NOT_CONNECTED);
C_ASSERT(RKG_DISP_DIAG_CONN_CONNECTED == DXGK_DIAG_DISPLAY_CONNECTED);
C_ASSERT(RKG_DISP_DIAG_TOPO_UNINITIALIZED == DXGK_DIAG_BASIC_DISPLAY_TOPOLOGY_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_TOPO_DIRECTLY == DXGK_DIAG_DISPLAY_CONNECTED_DIRECTLY);
C_ASSERT(RKG_DISP_DIAG_TOPO_INDIRECT_CONV == DXGK_DIAG_DISPLAY_CONNECTED_INDIRECTLY_CONVERTOR);
C_ASSERT(RKG_DISP_DIAG_TOPO_UNKNOWN == DXGK_DIAG_DISPLAY_CONNECTED_UNKNOWN);
C_ASSERT(RKG_DISP_DIAG_LINKSTATE_UNINITIALIZED == DXGK_DIAG_DISPLAY_LINK_STATE_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_LINKSTATE_NOTAPPLICABLE == DXGK_DIAG_DISPLAY_LINK_STATE_NOTAPPLICABLE);
C_ASSERT(RKG_DISP_DIAG_LINKSTATE_STABLE == DXGK_DIAG_DISPLAY_LINK_STATE_STABLE);
C_ASSERT(RKG_DISP_DIAG_LINKSTATE_FAILED == DXGK_DIAG_DISPLAY_LINK_STATE_FAILED);
C_ASSERT(RKG_DISP_DIAG_MODESET_UNINITIALIZED == DXGK_DIAG_DISPLAY_MODE_SET_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_MODESET_NO == DXGK_DIAG_DISPLAY_MODE_SET_NO);
C_ASSERT(RKG_DISP_DIAG_MODESET_YES == DXGK_DIAG_DISPLAY_MODE_SET_YES);
C_ASSERT(RKG_DISP_DIAG_LID_NOTAPPLICABLE == DXGK_DIAG_DISPLAY_LID_STATE_NOTAPPLICABLE);
C_ASSERT(RKG_DISP_DIAG_MONITOR_UNINITIALIZED == DXGK_DIAG_MONITOR_STATE_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_MONITOR_READY == DXGK_DIAG_MONITOR_READY);
C_ASSERT(RKG_DISP_DIAG_MONITOR_NOT_READY == DXGK_DIAG_MONITOR_NOT_READY);
C_ASSERT(RKG_DISP_DIAG_SCANOUT_UNINITIALIZED == DXGK_DIAG_DISPLAY_SCANOUT_STATE_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_SCANOUT_DISABLED == DXGK_DIAG_DISPLAY_SCANOUT_DISABLED);
C_ASSERT(RKG_DISP_DIAG_SCANOUT_ACTIVE == DXGK_DIAG_DISPLAY_SCANOUT_ACTIVE);
C_ASSERT(RKG_DISP_DIAG_SCANOUT_ACTIVE_BLACK == DXGK_DIAG_DISPLAY_SCANOUT_ACTIVE_BLACK);
C_ASSERT(RKG_DISP_DIAG_CRC_UNINITIALIZED == DXGK_DIAG_DISPLAY_SCANOUT_BUFFER_CRC_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_CRC_UNKNOWN == DXGK_DIAG_DISPLAY_SCANOUT_BUFFER_CRC_UNKNOWN);
C_ASSERT(RKG_DISP_DIAG_ERR_UNINITIALIZED == DXGK_DIAG_DISPLAY_HARDWARE_ERROR_STATE_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_ERR_NONE == DXGK_DIAG_DISPLAY_HARDWARE_ERROR_NONE);
C_ASSERT(RKG_DISP_DIAG_ERR_SCANOUT_UNDERFLOW == DXGK_DIAG_DISPLAY_HARDWARE_ERROR_SCANOUT_UNDERFLOW);
C_ASSERT(RKG_DISP_DIAG_BW_UNINITIALIZED == DXGK_DIAG_DISPLAY_HARDWARE_BANDWIDTH_UNINITIALIZED);
C_ASSERT(RKG_DISP_DIAG_BW_SUFFICIENT == DXGK_DIAG_DISPLAY_HARDWARE_BANDWIDTH_SUFFICIENT);
C_ASSERT(RKG_DISP_DIAG_BW_LINK_LIMITED == DXGK_DIAG_DISPLAY_HARDWARE_LINK_BANDWIDTH_LIMITED);
C_ASSERT(RKG_DISP_DIAG_BW_UNKNOWN == DXGK_DIAG_DISPLAY_HARDWARE_BANDWIDTH_UNKNOWN);
C_ASSERT(RKG_DISP_DIAG_SUB_SUCCESS == DXGK_DIAG_GETDISPLAYSTATE_SUCCESS);
C_ASSERT(RKG_DISP_DIAG_SUB_MONITOR_NOT_CONNECTED == DXGK_DIAG_GETDISPLAYSTATE_MONITOR_NOT_CONNECTED);
C_ASSERT(RKG_DISP_DIAG_SUB_ERROR_HARDWARE == DXGK_DIAG_GETDISPLAYSTATE_ERROR_HARDWARE);
C_ASSERT(RKG_DISP_DIAG_SUB_VIDPNTARGETID_NOT_FOUND == DXGK_DIAG_GETDISPLAYSTATE_VIDPNTARGETID_NOT_FOUND);

// 快照结构由 dispdiag.h 定义、本文件只填不改：钉住大小与伽马表的数组项数，头文件改动时立刻在这里报错。
C_ASSERT(sizeof(RKG_DISP_DIAG_SNAP) == 4268);
C_ASSERT(sizeof(((PRKG_DISP_DIAG_SNAP)0)->Gamma) == RKG_DISP_GAMMA_LUT_ENTRIES * sizeof(uint32_t));

// =====================================================================================================================
// 本口使能的图层数
//
// 归属这个 VP 的窗口由 OVL_PORT_SEL 的 2 位归属字段给出（每个窗口一个字段，序号见 RkgDispLayerWin 的 PortOffset）；
// 使能位在窗口块里：Esmart 是 REGION0_CTRL（+0x10）的 bit0，Cluster 是 WIN_CTRL0（+0x00）的 bit0（RkgDispCalcMpoWinRegs
// 给出偏移）。只读，不写任何窗口寄存器。VOP2 窗口没映射时 RkgDispVop2ReadReg 返回 0，调用方此时也不置 RegsRead。
// =====================================================================================================================
static uint32_t
RkgDispDiagEnabledLayers (_In_ PRKG_DISP Disp, _In_ ULONG Vp)
{
  uint32_t PortSel;
  uint32_t Count = 0;
  ULONG    i;

  PortSel = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_DIAG)) {
    return 0;                                 // Cluster 域关着（PwrPdOff）：窗口块不读，报 0 个使能的图层（原因行写一次）
  }
  for (i = 0; i < RKG_DISP_LAYER_WIN_COUNT; i++) {
    const RKG_DISP_LAYER_WIN *Win = &RkgDispLayerWin[i];
    uint32_t MstOff;
    uint32_t CtrlOff;

    if (RkgDispCalcLayerOwner(PortSel, Win->PortOffset) != (uint32_t)Vp) {
      continue;
    }
    if (RkgDispCalcMpoWinRegs(Win->Id, &MstOff, &CtrlOff) == 0u) {
      continue;
    }
    if ((RkgDispVop2ReadReg(Disp, Win->Offset + CtrlOff) & RKG_DISP_LAYER_WIN_EN) != 0u) {
      Count++;
    }
  }
  return Count;
}

// =====================================================================================================================
// 取一个目标的快照
//
// NoAux：侵入读法里不发 AUX 事务（0xE04 第 2 版块用这一路）。目标 2 的 SET_POWER 改按 DP 视频流是否打开推算：流已开
// 记为 D0、未开记为 D3，并置有效位，映射函数照旧按 D0 判 READY。这一路不读 DPCD，因此不会出现"读失败"，
// 电源态的推算也不加 ERROR_HARDWARE。有显示上下文的 DDI 读法传 FALSE，现读 DPCD 0x600。
// =====================================================================================================================
NTSTATUS
RkgDispDiagCollect (_In_opt_ PRKG_DISP Disp, _In_ ULONG Target, _In_ BOOLEAN Intrusive, _In_ BOOLEAN NoAux,
                    _Out_ PRKG_DISP_DIAG_SNAP Snap)
{
  PRKG_DISP_TARGET Tgt;
  ULONG            Port;
  ULONG            Vp;

  if (Snap == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Snap, sizeof(*Snap));
  Snap->Target = Target;
  if (Disp == NULL) {
    return STATUS_DRIVER_INTERNAL_ERROR;         // 没有显示上下文：由调用者转成各自的回码
  }
  if (Target >= RKG_DISP_TGT_COUNT) {
    return STATUS_SUCCESS;                       // 越界的目标号只留 Target，映射函数按它报 VIDPNTARGETID_NOT_FOUND
  }

  // 目标号即端口号；目标 2 是 DP，没有 HDMI 口（RKG_DISP_PORT_COUNT 之外），它的视频端口固定是 VP0。
  Port = (Target < RKG_DISP_PORT_COUNT) ? Target : RKG_DISP_PORT_COUNT;
  Vp = (Target == RKG_DISP_TGT_DP) ? RKG_DISP_VP0 : RkgDispPortHw[Target].Vp;

  // ---- 1. 锁里的一次性拷贝：软件记录、伽马表与颜色矩阵。锁里不读寄存器，也不发任何事务。----
  RkgLockAcquire(&Disp->Lock);
  Tgt = &Disp->Tgt[Target];
  // 端口掩码里这个目标的那一位（目标 2 是 bit2）。快照存的是掩码值本身，不是 0/1。
  Snap->InPortMask = Disp->PortMask & RKG_DISP_PORT_BIT(Target);
  Snap->Connected = (Tgt->Connected != 0) ? 1u : 0u;
  Snap->EdidValid = (Tgt->EdidValid != 0) ? 1u : 0u;
  Snap->SetTimingValid = (Tgt->SetTimingValid != 0) ? 1u : 0u;
  Snap->SetTimingActive = (Tgt->SetTimingActive != 0) ? 1u : 0u;
  // 链路种类：本驱动只实施 HDMI 的 TMDS（FRL 未实施，两个训练结果字段恒 0），目标 2 是 DP。
  Snap->LinkKind = (Target == RKG_DISP_TGT_DP) ? RKG_DISP_DIAG_LINK_DP : RKG_DISP_DIAG_LINK_TMDS;

  if (Target == RKG_DISP_TGT_DP) {
    // DP 一侧的软件记录：接上、训练与关输出时由 DP 模块改，这里在 Disp->Lock 里逐字段取值，用于诊断。
    Snap->DpCapsValid = (Disp->DpTgt.Dp.CapsValid != FALSE) ? 1u : 0u;
    // 拓扑要用的是 DPCD 0x005 的 bit0（DOWNSTREAM_PORT_PRESENT），DP 模块把它解析在 Caps.IsBranch。
    Snap->DpDownstreamPort = (Disp->DpTgt.Dp.CapsValid != FALSE && Disp->DpTgt.Dp.Caps.IsBranch != 0) ? 1u : 0u;
    Snap->DpTrained = (Disp->DpTgt.Dp.Trained != FALSE) ? 1u : 0u;
    Snap->DpLanes = Disp->DpTgt.Dp.Lanes;
    Snap->DpRateKhz = Disp->DpTgt.Dp.Rate;
    Snap->DpClockKhz = Disp->DpTgt.Dp.Timing.ClockKhz;
    Snap->DpBitsPerPixel = RKG_DIAG_DP_BITS_PER_PIXEL;
    Snap->DpStreamOn = (Disp->DpTgt.Dp.StreamOn != FALSE) ? 1u : 0u;
    RtlCopyMemory(Snap->DpLinkStatus, Disp->DpTgt.Dp.LinkStatus, sizeof(Snap->DpLinkStatus));
  } else {
    // 出图判据与 0xE04 的 Lit 同源：在下一段由 RkgDispLinkQuery 算，见那里的赋值。
    Snap->PortPowerOff = (Disp->Mon.PortPowerOff[Target] != 0) ? 1u : 0u;
  }

  // 伽马 LUT 与颜色矩阵只有侵入读法要用；非侵入读法一份都不拷。
  if (Intrusive != FALSE) {
    if (Disp->Color.TgtGammaCount[Target] != 0) {
      Snap->GammaValid = 1u;
      RtlCopyMemory(Snap->Gamma, Disp->Color.TgtGamma[Target], sizeof(Snap->Gamma));
    }
    // 颜色变换按口存（RKG_DISP_CTM.Port）。目标 2 没有 3D 表路径，CtmValid 保持 0，映射函数写单位矩阵。
    if (Target < RKG_DISP_PORT_COUNT && Disp->Color.Ctm.Port[Target].On != 0 && Disp->Color.Ctm.Port[Target].Valid != 0) {
      Snap->CtmValid = 1u;
      RtlCopyMemory(Snap->Ctm, Disp->Color.Ctm.Port[Target].Matrix.Matrix, sizeof(Snap->Ctm));
    }
  }
  RkgLockRelease(&Disp->Lock);

  // ---- 2. 放锁后取 0xE04 已有的链路记录：同一个函数、同一套软件记录，不读寄存器、不发 SCDC 事务。----
  // 出图判据也取它的 Lit：端口掩码含这一位、这一口没有按显示器电源关停，端口 1 另要求 VP1 真的点着（RkgDispVpLit）；
  // 端口 0 由固件点亮时本层没有点亮记录，0xE04 同样不看它。目标 2 没有视频口，Lit 不适用，VpLit 保持 0。
  if (Port < RKG_DISP_PORT_COUNT) {
    rkgpu_disp_link Link;

    RkgDispLinkQuery(Disp, &Link, FALSE);
    Snap->VpLit = (Link.Lit[Port] != 0u) ? 1u : 0u;
    Snap->CharRateKhz = Link.CharRateKhz[Port];
    Snap->LinkMaxKhz = Link.LinkMaxKhz[Port];
    Snap->LinkWhy = Link.LinkWhy[Port];
  }

  // ---- 3. 侵入读法的现场读数：全部在放锁之后。----
  if (Intrusive != FALSE) {
    // 适配器不在 D0 时调用方不调本函数（两个读法整体返回 STATUS_DEVICE_POWERED_OFF）；这里只看 VOP2 窗口有没有映射，
    // 没有映射时一个寄存器都不读，RegsRead 保持 0（映射函数把寄存器项按 0 处理）。
    if (Disp->Vop2 != NULL) {
      Snap->EnabledLayers = RkgDispDiagEnabledLayers(Disp, Vp);
      Snap->IntRaw = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_INT_RAW(Vp));
      Snap->RegsRead = 1u;                     // INT_RAW 只读不清（见文件头）
    }

    // 目标 2 已接时取 SET_POWER（DPCD 0x600）：有显示上下文的读法现读，0xE04 第 2 版块按 DP 视频流推算。
    // 现读复用 DP 模块的读函数，它自己拿 Dp->AuxLock；失败不重试，原因由 DP 模块的 AUX 失败行按地址与结果码写一次。
    // 读不到时 DpcdSetPowerValid 保持 0，映射函数报 NOT_READY + 硬件错误。
    if (Target == RKG_DISP_TGT_DP && Snap->Connected != 0) {
      if (NoAux != FALSE) {
        // 不发 AUX 的一路：视频流已打开推算为 D0（READY），未打开推算为 D3（NOT_READY）。置有效位是因为这一路没有
        // "读失败"：映射函数见到有效位为 0 会加 ERROR_HARDWARE，而这里只是没去问显示器。
        Snap->DpcdSetPowerValid = 1u;
        Snap->DpcdSetPower = (Snap->DpStreamOn != 0u) ? 0x01u : 0x03u;
      } else if (Snap->RegsRead != 0) {
        UCHAR Power = 0;

        if (NT_SUCCESS(RkgDpDpcdRead(&Disp->DpTgt.Dp, RKG_DP_DPCD_SET_POWER, &Power, 1))) {
          Snap->DpcdSetPowerValid = 1u;
          Snap->DpcdSetPower = (uint32_t)Power;
        }
      }
    }
  }
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 显示诊断接口：QueryInterface 的交出、两个引用函数与两个读法
//
// 系统在每次启动适配器时以 Version = 1、Size = 48 查询一次 GUID_DXGK_DISPLAY_DIAGNOSTICS_INTERFACE。交出之后系统核
// 三项：驱动写回的 Interface->Size 必须正好是 48、两个读法的指针都非空、InterfaceDereference 非空；任一不满足就调
// InterfaceDereference 再丢弃接口。判定次序见 RkgDispDiagIfaceVerdict（dispdiag.h），回码与日志行见
// docs/kmd/diagnostics/display-diag/reference.md。
//
// 两个读法在 PASSIVE 调用，零级同步；系统调它们时持 VIDPN_MGR 的快速互斥锁，包装函数再取 DDI 同步。取数只走
// RkgDispDiagCollect 的锁与寄存器读，AUX 读由 DP 模块自己轮询，本文件不另行等待。全程只读，不写任何寄存器。
// =====================================================================================================================

// 接口结构与系统的头钉在一起（大小、字段偏移、版本常量）：系统头改一句就编不过。
C_ASSERT(sizeof(DXGK_DISPLAY_DIAGNOSTICS_INTERFACE) == RKG_DISP_DIAG_IFACE_SIZE_V1);
C_ASSERT(FIELD_OFFSET(DXGK_DISPLAY_DIAGNOSTICS_INTERFACE, Context) == 8);
C_ASSERT(FIELD_OFFSET(DXGK_DISPLAY_DIAGNOSTICS_INTERFACE, InterfaceReference) == 16);
C_ASSERT(FIELD_OFFSET(DXGK_DISPLAY_DIAGNOSTICS_INTERFACE, InterfaceDereference) == 24);
C_ASSERT(FIELD_OFFSET(DXGK_DISPLAY_DIAGNOSTICS_INTERFACE, DxgkDdiGetDisplayStateNonIntrusive) == 32);
C_ASSERT(FIELD_OFFSET(DXGK_DISPLAY_DIAGNOSTICS_INTERFACE, DxgkDdiGetDisplayStateIntrusive) == 40);
C_ASSERT(DXGK_DISPLAY_DIAGNOSTICS_INTERFACE_VERSION_1 == RKG_DISP_DIAG_IFACE_VERSION_1);

// 一次原因计数：返回 TRUE 表示这个原因还没写过详情行。同一原因只在第一次写详情，之后仅累计（拒绝要写原因，重复的只
// 计数）；两个读法可能在不同系统线程上并发，用原子比较交换让同一原因只有一个调用者拿到 TRUE。
static BOOLEAN
RkgDispDiagFirstCause (_Inout_ PGPU_DEVICE Dev, _In_ ULONG Cause)
{
  if (Cause >= (ULONG)RKG_DISP_DIAG_C_COUNT) {
    return FALSE;
  }
  InterlockedIncrement(&Dev->DispDiag.CauseCount[Cause]);
  return (InterlockedCompareExchange(&Dev->DispDiag.CauseSeen[Cause], 1, 0) == 0) ? TRUE : FALSE;
}

// 引用与解除引用只做原子加减，不写日志：接口本身是驱动里的静态函数表，没有要分配或释放的东西；计数只供停止设备
// 时的计数行。系统在丢弃接口（核不过三项时）调用解除引用，因此这两个指针都不能为空。
static VOID
RkgDispDiagInterfaceReference (PVOID Context)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  if (Dev != NULL) {
    InterlockedIncrement(&Dev->DispDiag.Refs);
  }
}

static VOID
RkgDispDiagInterfaceDereference (PVOID Context)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  if (Dev != NULL) {
    InterlockedDecrement(&Dev->DispDiag.Refs);
  }
}

// 两个读法的公共部分：版本与大小以外的入参判定、逐目标取快照与写回、调用日志与计数。
// Elements 是系统给的元素指针数组：非侵入的元素 28 字节，侵入的元素 264 字节。镜像结构与系统结构逐字段对齐
// （dispout_diag.c 的 C_ASSERT），因此映射函数直接写系统给的元素，不经过中间缓冲：没接显示器的目标只写连接态，
// 越界的目标号只写子状态，系统预填的字段原样留着。
static NTSTATUS
RkgDispDiagReadTargets (_Inout_ PGPU_DEVICE Dev, _In_ BOOLEAN Intrusive, _In_ ULONG NumOfTargets,
                        _In_ ULONG SizeOfElement, _In_ PVOID *Elements)
{
  const ULONG WantSize = Intrusive ? (ULONG)sizeof(DXGK_DISPLAYSTATE_INTRUSIVE)
                                   : (ULONG)sizeof(DXGK_DISPLAYSTATE_NONINTRUSIVE);
  const PCSTR  Op = Intrusive ? "intrusive" : "nonintrusive";
  RKG_DISP_DIAG_SNAP Snap;
  ULONG64             Start100ns;
  LONG                Call;
  ULONG               i;
  ULONG               Errors = 0;
  ULONG               Mapped = 0;
  CHAR                List[RKG_DISP_DIAG_LOG_CHARS];
  CHAR                Item[48];

  // 调用次数含被拒绝的调用：系统读出的次数要与它自己调用的次数对得上。
  Call = InterlockedIncrement(Intrusive ? &Dev->DispDiag.IntrCalls : &Dev->DispDiag.NonIntrCalls);
  Start100ns = KeQueryInterruptTime();

  if (SizeOfElement != WantSize) {
    if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_SIZE)) {
      GpuLog('W', "display diag: %s rejected: element size %u, this driver answers %u bytes per element -> 0x%08x; "
             "further rejections of this reason are counted only", Op, SizeOfElement, WantSize,
             STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 没有活动路径时系统可以给 0 个目标：什么都不做，返回成功（说明页允许 NumOfTargets 为 0）。
  if (NumOfTargets == 0) {
    return STATUS_SUCCESS;
  }
  // 元素指针数组本身为空：每个目标都做不出结果。按逐项失败计 NumOfTargets 次，第一次写一行 W，整体回硬件错误。
  // 这一条排在电源与显示上下文的判定之前：数组都不给，读不了任何东西，先按入参不成立回答。
  if (Elements == NULL) {
    if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_ITEM_NULL)) {
      GpuLog('W', "display diag: %s: the element array is null with %u target(s), every item is skipped; further item "
             "errors of this reason are counted only", Op, NumOfTargets);
    }
    for (i = 1; i < NumOfTargets; i++) {
      (VOID)RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_ITEM_NULL);
    }
    return STATUS_DEVICE_HARDWARE_ERROR;
  }
  // 适配器不在 D0 时不读寄存器、不发 AUX：两个读法整体回设备已断电（与 0xE03、0xE04 同一判据）。
  if (Dev->PowerState != PowerDeviceD0) {
    if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_POWER)) {
      GpuLog('W', "display diag: %s rejected: adapter %p power state D%lu, the display state is read only in D0 -> "
             "0x%08x; further rejections of this reason are counted only", Op, Dev,
             (ULONG)(Dev->PowerState - PowerDeviceD0), STATUS_DEVICE_POWERED_OFF);
    }
    return STATUS_DEVICE_POWERED_OFF;
  }
  // 接口只在有显示上下文时交出，因此这一格理论上到不了；到了说明句柄与适配器不一致。
  if (Dev->Disp == NULL) {
    if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_READ_NODISPLAY)) {
      GpuLog('W', "display diag: %s rejected: adapter %p has no display context -> 0x%08x; further rejections of this "
             "reason are counted only", Op, Dev, STATUS_DRIVER_INTERNAL_ERROR);
    }
    return STATUS_DRIVER_INTERNAL_ERROR;
  }

  List[0] = '\0';
  for (i = 0; i < NumOfTargets; i++) {
    PVOID    Elem = Elements[i];
    uint32_t Target;
    uint32_t Conn = 0;
    uint32_t Sub = 0;
    NTSTATUS St;

    if (Elem == NULL) {
      // 单个元素指针为空：跳过这一项（不访问），计一次逐项失败。
      Errors++;
      if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_ITEM_NULL)) {
        GpuLog('W', "display diag: %s target #%u: the element pointer is null, the item is skipped; further item "
               "errors of this reason are counted only", Op, i);
      }
      (VOID)RtlStringCbPrintfA(Item, sizeof(Item), " #%u null", i);
    } else {
      if (Intrusive) {
        Target = (uint32_t)((PRKG_DISP_DIAG_INTR)Elem)->VidPnTargetId;
      } else {
        Target = (uint32_t)((PRKG_DISP_DIAG_NONINTR)Elem)->VidPnTargetId;
      }
      St = RkgDispDiagCollect(Dev->Disp, Target, Intrusive, FALSE, &Snap);
      if (!NT_SUCCESS(St)) {
        // 取快照失败：这一项仍回一个子状态，让系统知道它没有结论；整体是否失败看是不是全部目标都失败。
        Errors++;
        if (Intrusive) {
          ((PRKG_DISP_DIAG_INTR)Elem)->ReturnSubStatus |= RKG_DISP_DIAG_SUB_ERROR_DRIVER;
        } else {
          ((PRKG_DISP_DIAG_NONINTR)Elem)->ReturnSubStatus |= RKG_DISP_DIAG_SUB_ERROR_DRIVER;
        }
        if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_ITEM_FAIL)) {
          GpuLog('W', "display diag: %s target %u: the snapshot failed 0x%08x, the item reports ERROR_DRIVER; further "
                 "item failures of this reason are counted only", Op, Target, St);
        }
        (VOID)RtlStringCbPrintfA(Item, sizeof(Item), " t%u fail", Target);
      } else if (Intrusive) {
        PRKG_DISP_DIAG_INTR M = (PRKG_DISP_DIAG_INTR)Elem;

        RkgDispDiagMapIntrusive(&Snap, M);
        Conn = M->MonitorState;
        Sub = M->ReturnSubStatus;
        Mapped++;
        (VOID)RtlStringCbPrintfA(Item, sizeof(Item), " t%u m%u s0x%x", Target, Conn, Sub);
      } else {
        PRKG_DISP_DIAG_NONINTR M = (PRKG_DISP_DIAG_NONINTR)Elem;

        RkgDispDiagMapNonIntrusive(&Snap, M);
        Conn = M->DisplayConnectivity;
        Sub = M->ReturnSubStatus;
        Mapped++;
        (VOID)RtlStringCbPrintfA(Item, sizeof(Item), " t%u c%u s0x%x", Target, Conn, Sub);
      }
    }
    // 每次调用最多列前 8 个目标（系统的上限是非侵入 8 个、侵入 4 个）：超出时不写进这一行，目标数另有字段。
    if (i < RKG_DISP_DIAG_LOG_TARGETS) {
      (VOID)RtlStringCbCatA(List, sizeof(List), Item);
    }
  }

  // 第 1 次调用与每第 256 次调用写一行：目标数、各目标的连接态（侵入读法是显示器就绪）与子状态、用时。
  if (Call == 1 || (Call % 256) == 0) {
    GpuLog('I', "display diag: %s call %ld, %u target(s), %u mapped, %u us:%s", Op, Call, NumOfTargets, Mapped,
           (ULONG)((KeQueryInterruptTime() - Start100ns) / 10ull), (List[0] != '\0') ? List : " none");
  }

  // 个别目标失败由该项的子状态报，整体不返回失败；全部目标都做不出结果时回硬件错误（说明页：不要因个别路径失败而
  // 让整个调用失败，全部路径都失败时可以返回 STATUS_DEVICE_HARDWARE_ERROR）。
  return (Errors == NumOfTargets) ? STATUS_DEVICE_HARDWARE_ERROR : STATUS_SUCCESS;
}

_Function_class_(DXGKDDI_GETDISPLAYSTATENONINTRUSIVE)
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS APIENTRY
RkgDispDiagGetNonIntrusive (HANDLE Context, PDXGKARG_GETDISPLAYSTATENONINTRUSIVE pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  if (Dev == NULL || pArgs == NULL) {
    if (Dev != NULL && RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_ARGS)) {
      GpuLog('W', "display diag: nonintrusive rejected: context %p args %p is null -> 0x%08x; further rejections of "
             "this reason are counted only", Context, pArgs, STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }
  return RkgDispDiagReadTargets(Dev, FALSE, pArgs->NumOfTargets,
                                pArgs->SizeOfDisplayStateNonIntrusiveElement,
                                (PVOID *)pArgs->ppDisplayStateNonIntrusive);
}

_Function_class_(DXGKDDI_GETDISPLAYSTATEINTRUSIVE)
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS APIENTRY
RkgDispDiagGetIntrusive (HANDLE Context, PDXGKARG_GETDISPLAYSTATEINTRUSIVE pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)Context;

  if (Dev == NULL || pArgs == NULL) {
    if (Dev != NULL && RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_ARGS)) {
      GpuLog('W', "display diag: intrusive rejected: context %p args %p is null -> 0x%08x; further rejections of this "
             "reason are counted only", Context, pArgs, STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }
  return RkgDispDiagReadTargets(Dev, TRUE, pArgs->NumOfTargets, pArgs->SizeOfDisplayStateIntrusiveElement,
                                (PVOID *)pArgs->ppDisplayStateIntrusive);
}

// ---- QueryInterface：交出版本 1 -------------------------------------------------------------------------------------
NTSTATUS
RkgDispDiagProvideInterface (_In_ PGPU_DEVICE Dev, _In_ PQUERY_INTERFACE QueryInterface)
{
  PDXGK_DISPLAY_DIAGNOSTICS_INTERFACE F;
  RKG_DISP_DIAG_IFACE_VERDICT       Verdict;

  if (QueryInterface == NULL) {
    return STATUS_INVALID_PARAMETER;               // 没有入参：没有对象可写日志
  }
  if (Dev == NULL) {
    return STATUS_NOT_SUPPORTED;                   // 没有适配器上下文：没有对象可写日志与计数
  }
  InterlockedIncrement(&Dev->DispDiag.QueryCalls);

  Verdict = RkgDispDiagIfaceVerdict((Dev->Disp != NULL) ? 1u : 0u, (uint32_t)QueryInterface->Version,
                                   (uint32_t)QueryInterface->Size, (QueryInterface->Interface == NULL) ? 1u : 0u);
  if (Verdict == RKG_DISP_DIAG_IFACE_NO_DISPLAY) {
    if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_QI_NODISPLAY)) {
      GpuLog('W', "ddi: QueryInterface display diagnostics version %u size %u: adapter %p has no display context "
             "(render-only or MCDM), the interface is not provided -> 0x%08x; further rejections of this reason are "
             "counted only", (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size, Dev, STATUS_NOT_SUPPORTED);
    }
    return STATUS_NOT_SUPPORTED;
  }
  if (Verdict == RKG_DISP_DIAG_IFACE_BAD_VERSION) {
    if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_QI_VERSION)) {
      GpuLog('W', "ddi: QueryInterface display diagnostics version %u size %u: this driver answers version %u "
             "(%u bytes) only -> 0x%08x; further rejections of this reason are counted only",
             (ULONG)QueryInterface->Version, (ULONG)QueryInterface->Size, RKG_DISP_DIAG_IFACE_VERSION_1,
             RKG_DISP_DIAG_IFACE_SIZE_V1, STATUS_NOT_SUPPORTED);
    }
    return STATUS_NOT_SUPPORTED;
  }
  if (Verdict == RKG_DISP_DIAG_IFACE_BAD_BUFFER) {
    if (RkgDispDiagFirstCause(Dev, RKG_DISP_DIAG_C_QI_BUFFER)) {
      GpuLog('W', "ddi: QueryInterface display diagnostics version %u size %u: buffer %p is null or smaller than %u -> "
             "0x%08x; further rejections of this reason are counted only", (ULONG)QueryInterface->Version,
             (ULONG)QueryInterface->Size, QueryInterface->Interface, RKG_DISP_DIAG_IFACE_SIZE_V1,
             STATUS_INVALID_PARAMETER);
    }
    return STATUS_INVALID_PARAMETER;
  }

  F = (PDXGK_DISPLAY_DIAGNOSTICS_INTERFACE)QueryInterface->Interface;
  RtlZeroMemory(F, sizeof(*F));
  F->Size = (USHORT)sizeof(*F);                    // 系统核这个值必须正好是 48
  F->Version = (USHORT)RKG_DISP_DIAG_IFACE_VERSION_1;
  F->Context = Dev;                                // 每个适配器一份；系统按适配器保存这个指针
  F->InterfaceReference = RkgDispDiagInterfaceReference;
  F->InterfaceDereference = RkgDispDiagInterfaceDereference;
  F->DxgkDdiGetDisplayStateNonIntrusive = RkgDispDiagGetNonIntrusive;
  F->DxgkDdiGetDisplayStateIntrusive = RkgDispDiagGetIntrusive;

  // 每次交出写一行（系统在每次启动适配器时查一次）：记下版本、大小、上下文与目标数，供上板核对接线。
  GpuLog('I', "ddi: QueryInterface display diagnostics version %u (%u bytes) handed out: context %p, targets %u",
         RKG_DISP_DIAG_IFACE_VERSION_1, (ULONG)sizeof(*F), Dev, RKG_DISP_TGT_COUNT);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 0xE03 追加块的五个填充（escape.c 的块表转调）
//
// 块表、偏移断言与"能不能读 VOP2"的判定（Regs，RkgEscDispRegsReadable）都在 escape.c；这里只按 Disp 与 Regs 填块。
// Disp 为空（两个显示开关都为 0）时整块清 0，只写 Size、Version（另有说明的除外）。PASSIVE。
// =====================================================================================================================

// 每口的线路编码、位深、色彩空间与内容类型。没有显示上下文时色彩空间写"未定"、内容类型写"没有请求"。
_Use_decl_annotations_
VOID
RkgDispWireStateFill (PRKG_DISP Disp, RKG_DISP_WIRE_STATE *Out)
{
  PRKG_DISP_WIRE_STATE W = Out;
  ULONG                i;

  RtlZeroMemory(W, sizeof(*W));
  W->Size = sizeof(*W);
  W->Version = RKG_DISP_WIRE_STATE_VERSION;
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    W->Port[i].ColorSpace = RKG_DISP_WIRE_CS_NOT_SET;
    W->Port[i].ContentType = RKG_DISP_CONTENT_NONE;
  }
  if (Disp == NULL) {
    return;
  }
  W->SetTimings = RkgDispVidpnSetTimings(Disp);
  W->FirstPortModeset = Disp->FirstPortModeset;
  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    W->Port[i].Valid = Disp->Output.Wire.Port[i].Valid;
    W->Port[i].Encoding = Disp->Output.Wire.Port[i].Encoding;
    W->Port[i].Bits = Disp->Output.Wire.Port[i].Bits;
    // SetTimings = 0 或这条路径没被收下时，目标记录里的 0 与 G22_P709 同值，所以写"未定"。
    if (W->SetTimings != 0u && Disp->Tgt[i].SetTimingValid != 0u) {
      W->Port[i].ColorSpace = Disp->Tgt[i].SetTimingColorSpace;
    }
    if (Disp->Tgt[i].ContentValid != 0u) {
      W->Port[i].ContentType = Disp->Tgt[i].ContentType;
    }
    W->Port[i].ContentItc = Disp->Output.Wire.Port[i].ContentItc;
    W->Port[i].ContentCn = Disp->Output.Wire.Port[i].ContentCn;
  }
}

// Present 计数：ddi.c 在 Disp 非空时累加，这里原子读
_Use_decl_annotations_
VOID
RkgDispPresentStateFill (PRKG_DISP Disp, RKG_DISP_PRESENT_STATE *Out)
{
  RKG_DISP_PRESENT_STATE *P = Out;
  ULONG                   i;

  RtlZeroMemory(P, sizeof(*P));
  P->Size = sizeof(*P);
  P->Version = RKG_DISP_PRESENT_STATE_VERSION;
  if (Disp == NULL) {
    return;
  }
  P->Calls = (ULONG64)(ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Present.PresentCalls, 0, 0);
  P->Reject = (ULONG64)(ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Present.PresentReject, 0, 0);
  for (i = 0; i < RKG_DISP_PRESENT_KINDS; i++) {
    P->Kinds[i] = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Present.PresentKinds[i], 0, 0);
  }
}

// 两版多平面翻页 DDI 的计数。第 3 版的 Reject 就是源 1 每帧翻页被拒的次数；gpudiag disp 打这一组。
_Use_decl_annotations_
VOID
RkgDispMpoCountStateFill (PRKG_DISP Disp, RKG_DISP_MPO_COUNT_STATE *Out)
{
  RKG_DISP_MPO_COUNT_STATE *M = Out;

  RtlZeroMemory(M, sizeof(*M));
  M->Size = sizeof(*M);
  M->Version = RKG_DISP_MPO_COUNT_STATE_VERSION;
  if (Disp == NULL) {
    return;
  }
  M->V1Count = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoCount, 0, 0);
  M->V1Off = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoOff, 0, 0);
  M->V1Reject = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoReject, 0, 0);
  M->V3Count = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.Mpo3Count, 0, 0);
  M->V3Off = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.Mpo3Off, 0, 0);
  M->V3Reject = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.Mpo3Reject, 0, 0);
}

// 驱动加载以来 Gamma 块因不能读 VOP2 而没读寄存器的次数（第一次写一行 W，之后只计数，计数报在块里）
static volatile LONG RkgEscGammaRegsSkipped;

// Gamma 查找表：每口的结果码、是否装表、装表次数取装表层的记录；LUT_PORT_SEL 与每口 DSP_CTRL 的两位现场读 VOP2。
// 只在 Regs 为 TRUE（RkgEscDispRegsReadable）时读，否则 RegsValid 为 0、寄存器字段留 0，并写原因；同一次查询的
// 多平面叠加块也按这个 Regs 决定读不读寄存器，RegsValid 因此同样说明那一块的寄存器字段读没读。装表状态不加锁：
// 写侧持 Disp->Lock，这里是一份非原子快照，两次装表之间可能读到混合值，只用于诊断。
_Use_decl_annotations_
VOID
RkgDispGammaStateFill (PGPU_DEVICE Dev, PRKG_DISP Disp, BOOLEAN Regs, RKG_DISP_GAMMA_DIAG *Out)
{
  RKG_DISP_GAMMA_DIAG *G = Out;
  ULONG                 Port;

  RtlZeroMemory(G, sizeof(*G));
  G->Size = sizeof(*G);
  G->Version = RKG_DISP_GAMMA_DIAG_VERSION;
  if (Disp == NULL) {
    return;
  }
  G->Valid = 1u;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    G->Port[Port].Last = Disp->Color.GammaPortLast[Port];
    G->Port[Port].On = Disp->Color.GammaPortOn[Port] ? 1u : 0u;
    G->Port[Port].Count = Disp->Color.GammaPortCount[Port];
  }
  if (!Regs) {
    LONG Nth = InterlockedIncrement(&RkgEscGammaRegsSkipped);

    if (Nth == 1) {
      GpuLog('W', "escape 0xE03: gamma block: VOP2 registers not read (adapter power D%d, VOP2 window %s); "
             "LUT_PORT_SEL and DSP_CTRL are reported as not read, later queries only count",
             (int)Dev->PowerState - 1, (Disp->Vop2 != NULL) ? "mapped" : "not mapped");
    }
  } else {
    G->RegsValid = 1u;
    if (RKG_DISP_VOP2_LUT_PORT_SEL + sizeof(ULONG) <= Disp->Vop2Len) {
      G->LutPortSel = (READ_REGISTER_ULONG(&Disp->Vop2[RKG_DISP_VOP2_LUT_PORT_SEL / sizeof(ULONG)]) >>
                       RKG_DISP_VOP2_LUT_PORT_SEL_SHIFT) & 3u;
    }
    for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
      ULONG Off = RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[Port].Vp);
      ULONG Ctrl;

      if (Off + sizeof(ULONG) > Disp->Vop2Len) {
        continue;
      }
      Ctrl = READ_REGISTER_ULONG(&Disp->Vop2[Off / sizeof(ULONG)]);
      G->Port[Port].LutEn = (Ctrl & RKG_DISP_VOP2_VP_DSP_LUT_EN) ? 1u : 0u;
      G->Port[Port].GammaUpdate = (Ctrl & RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE) ? 1u : 0u;
    }
  }
  G->RegsSkipped = (ULONG)InterlockedCompareExchange(&RkgEscGammaRegsSkipped, 0, 0);
}

// 目标 2（DP）的状态块：从 RKG_DP、RKG_DPCONN、Tgt[2] 与 DpStats 搬记录，不读寄存器、不发 AUX，因此不看 Regs。
// 连接器快照、接上与断开的次数、训练与 AUX 的计数、最近一次失败由热插拔处置记进 DpStats；没有显示上下文、或热插拔
// 线程还没有取过快照时，那几个快照字段写 RKG_DISP_DP_UNREAD：这是"读不到"，与读到的 0 分开。RKG_DP 与 DpStats 的
// 字段在别的线程改动，这里不持锁，只用于诊断，可能读到半更新的一份（与本文件其他块的口径相同）。
_Use_decl_annotations_
VOID
RkgDispDpStateFill (PRKG_DISP Disp, RKG_DISP_DP_STATE *Out)
{
  RKG_DISP_DP_STATE *S = Out;

  RtlZeroMemory(S, sizeof(*S));
  S->Size = sizeof(*S);
  S->Version = RKG_DISP_DP_STATE_VERSION;
  if (Disp == NULL) {
    // 没有显示上下文：快照与两个连接计数由热插拔线程记，一个都没有；其余字段是 0 或"没有记录失败"。
    S->Available = RKG_DISP_DP_UNREAD;
    S->DpConfigured = RKG_DISP_DP_UNREAD;
    S->PinAssignment = RKG_DISP_DP_UNREAD;
    S->DpLanes = RKG_DISP_DP_UNREAD;
    S->HpdHigh = RKG_DISP_DP_UNREAD;
    S->HpdSeq = RKG_DISP_DP_UNREAD;
    S->IrqHpdSeq = RKG_DISP_DP_UNREAD;
    S->PhyFailed = RKG_DISP_DP_UNREAD;
    S->Connects = RKG_DISP_DP_UNREAD;
    S->Disconnects = RKG_DISP_DP_UNREAD;
    return;
  }
  S->Valid = 1u;
  S->DpPort = Disp->DpPort;
  S->Mapped = (Disp->DpTgt.Dp.Regs != NULL) ? 1u : 0u;
  S->Bound = (Disp->DpTgt.DpConn.Bound != 0) ? 1u : 0u;
  S->Binds = Disp->DpTgt.DpConn.Binds;
  if (Disp->DpTgt.DpStats.SnapValid != 0u) {
    S->Available = Disp->DpTgt.DpStats.Available;
    S->DpConfigured = Disp->DpTgt.DpStats.DpConfigured;
    S->PinAssignment = Disp->DpTgt.DpStats.PinAssignment;
    S->DpLanes = Disp->DpTgt.DpStats.DpLanes;
    S->HpdHigh = Disp->DpTgt.DpStats.HpdHigh;
    S->HpdSeq = Disp->DpTgt.DpStats.HpdSeq;
    S->IrqHpdSeq = Disp->DpTgt.DpStats.IrqHpdSeq;
    S->PhyFailed = Disp->DpTgt.DpStats.PhyFailed;
  } else {
    // 热插拔线程没有起来（PortMask 不含 bit2、或者线程没建起来）：连接器快照一次都没查过。
    S->Available = RKG_DISP_DP_UNREAD;
    S->DpConfigured = RKG_DISP_DP_UNREAD;
    S->PinAssignment = RKG_DISP_DP_UNREAD;
    S->DpLanes = RKG_DISP_DP_UNREAD;
    S->HpdHigh = RKG_DISP_DP_UNREAD;
    S->HpdSeq = RKG_DISP_DP_UNREAD;
    S->IrqHpdSeq = RKG_DISP_DP_UNREAD;
    S->PhyFailed = RKG_DISP_DP_UNREAD;
  }
  S->Powered = Disp->DpTgt.Dp.Powered ? 1u : 0u;
  S->DpcdRevision = Disp->DpTgt.Dp.Dpcd[0];
  S->MaxRate = Disp->DpTgt.Dp.MaxRate;
  S->MaxLanes = Disp->DpTgt.Dp.MaxLanes;
  S->Rate = Disp->DpTgt.Dp.Rate;
  S->Lanes = Disp->DpTgt.Dp.Lanes;
  S->Trained = Disp->DpTgt.Dp.Trained ? 1u : 0u;
  S->StreamOn = Disp->DpTgt.Dp.StreamOn ? 1u : 0u;
  S->EdidLen = Disp->DpTgt.Dp.EdidLen;
  S->Connected = Disp->Tgt[RKG_DISP_TGT_DP].Connected;
  S->ModeW = Disp->DpTgt.Dp.Timing.HActive;
  S->ModeH = Disp->DpTgt.Dp.Timing.VActive;
  S->ModeKhz = Disp->DpTgt.Dp.Timing.ClockKhz;
  S->Connects = (ULONG)Disp->DpTgt.DpStats.Connects;
  S->Disconnects = (ULONG)Disp->DpTgt.DpStats.Disconnects;
  S->TrainOk = (ULONG)Disp->DpTgt.DpStats.TrainOk;
  S->TrainFail = (ULONG)Disp->DpTgt.DpStats.TrainFail;
  S->Retrain = (ULONG)Disp->DpTgt.DpStats.Retrains;
  S->AuxFail = (ULONG)Disp->DpTgt.DpStats.AuxFails;
  S->FailStage = Disp->DpTgt.DpStats.FailStage;
  S->FailRead = Disp->DpTgt.DpStats.FailRead;
  S->AuxLastAddress = Disp->DpTgt.Dp.AuxLastAddress;
  S->AuxLastStatus = Disp->DpTgt.Dp.AuxLastStatus;
  S->AuxLastResult = Disp->DpTgt.Dp.AuxLastResult;
}
