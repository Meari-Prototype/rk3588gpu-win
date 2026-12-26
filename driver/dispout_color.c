// dispout_color.c：Gamma 查找表的执行层——按端口装表、关表、等提交与读回核对，以及装表与关表的时机。
// 文档：DSP-CLR-LUT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 分三层：执行层（RkgDispColorInstall/Disable）只写硬件；期望状态层每个口只有两项——系统最后一次给的斜坡是否
// 不是恒等表（GammaUser，表存在 TgtGamma）与是否按有限范围输出（QuantCompress）——由 RkgDispCalcGammaWant 定出
// "关表、装系统斜坡、装恒等表"之一，只在 RkgDispColorApply 一处下发；时机层按（事件，端口，端口状态）判定处置
// （RkgDispCalcGammaEvent），要装时同样经 RkgDispColorApply。做法同主线 vop2_crtc_atomic_try_set_gamma 以
// crtc_state->gamma_lut 为唯一期望状态、一处下发，与厂商在 active_changed 时按缓存重下发
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16606-16618]。
// 抖动位（DSP_CTRL [20:16]）不归本文件：按线路格式在设模式时写。注册表 GammaLut = 0 时不装表（开关在 dispout_core.c
// 读一次）。
//
// 写序照主线 Linux 的 RK3588 路径（vop2_crtc_atomic_try_set_gamma）：
//   选端口（LUT_PORT_SEL 只改 [13:12]）→ 写 1024 项 → DSP_CTRL 置 bit28 与 bit22 → 写本口 CFG_DONE。
//   主线从不单独清 bit22。关表：清 bit28 → 写本口 CFG_DONE。DSP_CTRL 是影子寄存器，两位随 CFG_DONE 一起生效，
//   所以与写表的先后不影响生效的内容（主线 RK356x 一支同样先写表、后开表）。
//   DSP_CTRL 与本口 CFG_DONE 经 RkgDispVop2CommitSync 在中断同步里一笔写：调用方有不在 WDK 第二级同步里的入口
//   （热插拔线程点亮第二个口、显示器上电、恢复、Escape），这时另一个处理器上的翻页可能正在写本口的整张窗口表，
//   两边的 CFG_DONE 不能互相提交对方写到一半的组。查找表本身在 LUT 窗口里，不是影子寄存器，留在同步之外写。
// DSP_CTRL 在 CFG_DONE 前仍读当前生效旧值。主线用 regmap 缓存让第二次读改写看到第一笔
// [网页: 主线 rockchip_drm_vop2.c:2755-2779]；本文件同样经 dispout_vop2.c 的访问层：写用 RkgDispVop2WriteReg（同时
// 记进软件缓存），读改写的底值用 RkgDispVop2ReadCached，提交之后的读回核对与待机判定用 RkgDispVop2ReadReg。
// 视频端口一层写的 DSP_CTRL 位（编码、位深、抖动、待机）与这里写的两位都在缓存里，互相不会盖掉对方还没生效的笔。
// 每次写 DSP_CTRL 都读改写，只动 bit28 与 bit22。提交之后先看 CFG_DONE 是否自清，再核对 bit28 与其它位
// （RkgDispCalcGammaCommit）；超时按写前值清 bit22、保留写前的 bit28（旧表继续生效），读返回失败才清两位，
// 都不用提交前的读数整字写回。
//
// 并发与 IRQL：两个入口都是 PASSIVE，调用方持 Disp->Lock。等待提交位用 RkgDispVpPollCfgDone
// （100 ms 预算、5 ms 一步，会睡）。目标口不在出帧（RkgDispColorPortState 不回 LIVE：待机，或显示器电源关着
// 而没有像素时钟）时只记日志、不写寄存器。3D 表（dispout_ctm.c）用同一个访问层与同一个判定。
//
// 日志前缀 disp.color:；"表能不能读回"的结论每个口只记一次，之后不重复写。
#include "dispout.h"

// 本口 DSP_CTRL 的两个颜色位：读回核对时只允许这两位变化。
#define RKG_DISP_COLOR_DSP_MASK (RKG_DISP_VOP2_VP_DSP_LUT_EN | RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE)

// 这个口现在能不能写颜色寄存器（RKG_DISP_COLOR_PORT_*）：读本口 DSP_CTRL 的待机位，与 PortPowerOff 一起交给纯函数。
// Gamma 表与 3D 表的每个写入口都只按这一个判定：只有 LIVE 才写寄存器。
// - STANDBY：VP 在待机，不取影子寄存器，写进去也读不回（docs/external/vop2-hdmi/README.md）。
// - NO_CLOCK：显示器电源关着而 VP 不在待机（第一个口随显示器关停）时没有像素时钟，CFG_DONE 不会自清。
// 两种都只记待装，等口恢复出帧之后的颜色事件按缓存装。调用方持 Disp->Lock，端口号已核对。
uint32_t
RkgDispColorPortState (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  ULONG    Ctrl = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[Port].Vp));
  uint32_t Standby = ((Ctrl & RKG_DISP_VOP2_VP_STANDBY) != 0) ? 1u : 0u;
  uint32_t NoClock = Disp->Mon.PortPowerOff[Port];

  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_COLOR)) {
    NoClock = 1u;                             // Cluster 域关着（PwrPdOff）：颜色寄存器与查找表都不写
  }
  if (Port == RKG_DISP_PORT0 && NoClock == 0u && RkgDispPort0NotScanning(Disp)) {
    NoClock = 1u;
  }
  return RkgDispCalcColorPortState(Standby, NoClock);
}

// 端口状态的英文说明（日志用）。
PCSTR
RkgDispColorPortStateName (_In_ uint32_t PortState)
{
  switch (PortState) {
    case RKG_DISP_COLOR_PORT_LIVE:
      return "the port is scanning out";
    case RKG_DISP_COLOR_PORT_STANDBY:
      return "the port is in standby (shadow registers are not taken)";
    case RKG_DISP_COLOR_PORT_NO_CLOCK:
      return "the display is powered off and the port has no pixel clock (cfg_done would not self clear)";
    default:
      return "unknown port state";
  }
}

// "只存不装"那一行的原因。计划把没有像素时钟的口与待机的口归在同一格（都要等口恢复出帧），日志按实际状态写。
static PCSTR
RkgDispColorStoreWhy (_In_ uint32_t PortState, _In_ uint32_t Why)
{
  if (Why == RKG_DISP_TGT_GAMMA_WHY_STANDBY && PortState == RKG_DISP_COLOR_PORT_NO_CLOCK) {
    return "the display is powered off and the port has no pixel clock, the ramp is stored until the port wakes";
  }
  return RkgDispCalcTgtGammaWhyName(Why);
}

// 记一次结果。端口号先由调用方核对过，这里只收 0/1。
static VOID
RkgDispColorRecord (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Result)
{
  if (Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Disp->Color.GammaPortLast[Port] = Result;
  if (Result == RKG_DISP_GAMMA_OK) {
    Disp->Color.GammaPortOn[Port] = 1;
    Disp->Color.GammaPortCount[Port]++;
  } else {
    Disp->Color.GammaPortOn[Port] = 0;
  }
}

// 同一个口的同一个原因只写第一次，之后只加计数。
// 用原因位图而不是"上一次结果码"判断：两个原因交替出现时各自只写一次，不会重复刷。
// 计数是总次数，写日志的那次也计，停止设备的颜色计数行不用再加一。
// 端口号越界没有口可归，用上下文里的 GammaBadPortSeen/Count 两格。
// 返回 TRUE = 这一次要写完整日志。
static BOOLEAN
RkgDispColorFirstFail (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Reason)
{
  ULONG Bit;

  if (Reason >= RKG_DISP_GAMMA_REASONS) {
    return TRUE;                                   // 未定义的原因码：宁可每次写，也不吞掉
  }
  Bit = 1u << Reason;
  if (Port >= RKG_DISP_PORT_COUNT) {
    Disp->Color.GammaBadPortCount++;
    if ((Disp->Color.GammaBadPortSeen & Bit) != 0) {
      return FALSE;
    }
    Disp->Color.GammaBadPortSeen |= Bit;
    return TRUE;
  }
  Disp->Color.GammaFailCount[Port][Reason]++;
  if ((Disp->Color.GammaFailSeen[Port] & Bit) != 0) {
    return FALSE;
  }
  Disp->Color.GammaFailSeen[Port] |= Bit;
  return TRUE;
}

// 装表时的一项。Compress = 1 时三个通道各压到 10 位的 64～940（RkgDispCalcGammaRampCompress10），
// 位布局不变。GammaCur 里存未压缩的表，压缩只发生在写寄存器这一层。
static uint32_t
RkgDispColorTableEntry (_In_ ULONG Compress, _In_ uint32_t Entry)
{
  if (Compress == 0) {
    return Entry;
  }
  return RkgDispCalcGammaPack(RkgDispCalcGammaRampCompress10((Entry & RKG_DISP_GAMMA_LUT_R_MASK) >>
                                                             RKG_DISP_GAMMA_LUT_R_SHIFT),
                              RkgDispCalcGammaRampCompress10((Entry & RKG_DISP_GAMMA_LUT_G_MASK) >>
                                                             RKG_DISP_GAMMA_LUT_G_SHIFT),
                              RkgDispCalcGammaRampCompress10((Entry & RKG_DISP_GAMMA_LUT_B_MASK) >>
                                                             RKG_DISP_GAMMA_LUT_B_SHIFT));
}

// 第一次装表时采样第 0、511、1023 项，每个口只记一次（不论是否相同）。
// 本地没有主线 AHB 读序列，开发板读数也不能证明实际生效表的内容；这里只留诊断值，不用它判装表成败。
// Compress = 1 时写进表里的是压缩后的值，日志里的期望值同样先压一次。
static VOID
RkgDispColorFirstRead (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Vp,
                       _In_reads_(RKG_DISP_GAMMA_LUT_ENTRIES) const uint32_t *Entries, _In_ ULONG Compress)
{
  ULONG E0;
  ULONG E511;
  ULONG E1023;
  ULONG W0;
  ULONG W511;
  ULONG W1023;
  BOOLEAN Match;

  if (Disp->Color.GammaPortFirstRead[Port] != 0) {
    return;
  }
  Disp->Color.GammaPortFirstRead[Port] = 1;
  W0 = RkgDispColorTableEntry(Compress, Entries[0]);
  W511 = RkgDispColorTableEntry(Compress, Entries[511]);
  W1023 = RkgDispColorTableEntry(Compress, Entries[1023]);
  E0 = READ_REGISTER_ULONG(&Disp->Gamma[0]);
  E511 = READ_REGISTER_ULONG(&Disp->Gamma[511]);
  E1023 = READ_REGISTER_ULONG(&Disp->Gamma[1023]);
  Match = (E0 == W0 && E511 == W511 && E1023 == W1023) ? TRUE : FALSE;
  GpuLog('I', RKG_DISP_LOG_COLOR " gamma LUT readback on port %lu (vp%lu): entry 0 0x%08x/0x%08x, "
         "511 0x%08x/0x%08x, 1023 0x%08x/0x%08x: %s",
         Port, Vp, E0, W0, E511, W511, E1023, W1023,
         Match ? "three sampled entries match (not an install verdict)" :
                 "readback differs (AHB read semantics are not verified; not an install verdict)");
}

// 装表。返回 RKG_DISP_GAMMA_*；拒绝与失败都在 Disp->Color.GammaPortLast[Port] 留下最后一次结果。
uint32_t
RkgDispColorInstall (_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                     _In_reads_(Count) const uint32_t *Entries, _In_ ULONG Count)
{
  RKG_DISP_GAMMA_PLAN Plan;
  uint32_t            Result;
  ULONG               OldSel;
  ULONG               NewSel;
  ULONG               CtrlBefore;
  ULONG               CtrlWritten;
  ULONG               Rb;
  uint32_t            DspCheck;
  uint32_t            Outcome;
  uint32_t            Restore = 0u;
  ULONG               Polls = 0;
  ULONG               Elapsed = 0;
  ULONG               i;
  ULONG               Compress;
  uint32_t            PortState;
  RKG_DISP_WIN_WRITE  Gw;
  BOOLEAN             Committed;

  if (Disp == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_BAD_PORT)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " install rejected: port %lu is out of range (0..%u); nothing written",
             Port, RKG_DISP_PORT_COUNT - 1u);
    }
    return RKG_DISP_GAMMA_BAD_PORT;
  }
  // GammaLut = 0：不装表。每个口只在第一次走到这里时记一行，之后只计数。
  if (Disp->GammaLut == 0) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_SWITCH_OFF)) {
      GpuLog('I', RKG_DISP_LOG_COLOR " install on port %lu: GammaLut is 0, no table written", Port);
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_SWITCH_OFF);
    return RKG_DISP_GAMMA_SWITCH_OFF;
  }
  // 窗口没映射（映射失败）：颜色功能关闭，显示其余部分不受影响。
  if (Disp->Gamma == NULL || Disp->GammaLen < RKG_DISP_GAMMA_LUT_ENTRIES * sizeof(ULONG)) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_NO_WINDOW)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " install rejected on port %lu: gamma LUT window is not mapped; nothing written",
             Port);
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_NO_WINDOW);
    return RKG_DISP_GAMMA_NO_WINDOW;
  }
  if (Entries == NULL || Count != RKG_DISP_GAMMA_LUT_ENTRIES) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_BAD_ENTRIES)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " install rejected on port %lu: %lu entries at %p, the table needs %u; "
             "nothing written",
             Port, Count, Entries, RKG_DISP_GAMMA_LUT_ENTRIES);
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_BAD_ENTRIES);
    return RKG_DISP_GAMMA_BAD_ENTRIES;
  }
  // 端口是否可用看 PortMask。
  Result = RkgDispCalcGammaPlan(Port, (Disp->PortMask & RKG_DISP_PORT_BIT(Port)) ? 1u : 0u, &Plan);
  if (Result != RKG_DISP_GAMMA_OK) {
    if (RkgDispColorFirstFail(Disp, Port, Result)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " install rejected on port %lu: %s (port mask 0x%lx); nothing written",
             Port, RkgDispCalcGammaResultName(Result), Disp->PortMask);
    }
    RkgDispColorRecord(Disp, Port, Result);
    return Result;
  }
  // 口不在出帧（待机或没有像素时钟）时只记日志、不写，判定见 RkgDispColorPortState。
  PortState = RkgDispColorPortState(Disp, Port);
  CtrlBefore = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Plan.Vp));
  if (PortState != RKG_DISP_COLOR_PORT_LIVE) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_STANDBY)) {
      GpuLog('I', RKG_DISP_LOG_COLOR " install skipped on port %lu (vp%lu): dsp_ctrl 0x%08x, %s; nothing written",
             Port, Plan.Vp, CtrlBefore, RkgDispColorPortStateName(PortState));
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_STANDBY);
    return RKG_DISP_GAMMA_STANDBY;
  }

  // 1. 选端口：只改 LUT_PORT_SEL 的 [13:12]，其它位读改写保留。它决定下面的 1024 项写进哪个口的表，要先于写表生效。
  OldSel = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_LUT_PORT_SEL);
  NewSel = RkgDispCalcGammaSel(OldSel, &Plan);
  RkgDispVop2WriteReg(Disp, RKG_DISP_VOP2_LUT_PORT_SEL, NewSel);
  // 2. 写 1024 项。AHB 读数只作诊断，不能据此判实际生效表的内容。这个口按有限范围输出时，
  //    每项先压到 64～940 再写；GammaCur 里仍存未压缩的表，重装时照同一标志再压一次。
  Compress = Disp->InfoFrame.QuantCompress[Port];
  for (i = 0; i < RKG_DISP_GAMMA_LUT_ENTRIES; i++) {
    WRITE_REGISTER_ULONG(&Disp->Gamma[i], RkgDispColorTableEntry(Compress, Entries[i]));
  }
  RkgDispColorFirstRead(Disp, Port, Plan.Vp, Entries, Compress);
  // 3. DSP_CTRL 置 bit28（开表）与 bit22（不关表换表），底值取软件缓存（CFG_DONE 前的 MMIO 读回可能仍是旧值）；
  //    这一笔与本口 CFG_DONE 经中断同步写，再等提交位自清（超时写日志，不阻塞显示）。
  CtrlWritten = CtrlBefore | Plan.DspCtrlEn | Plan.DspCtrlUpdate;
  Gw.Off = RKG_DISP_VOP2_VP_DSP_CTRL(Plan.Vp);
  Gw.Mask = RKG_DISP_LAYER_ANY;
  Gw.Val = CtrlWritten;
  Committed = (RkgDispVop2CommitSync(Disp, Port, &Gw, 1u) && RkgDispVpPollCfgDone(Disp, Port, &Polls, &Elapsed))
              ? TRUE : FALSE;
  // 4. 先看提交，再核对读回（RkgDispCalcGammaCommit）。没自清时读回是旧生效值：不拿它核对，也不整字写回。
  //    超时按写前值清 bit22、bit28 按写前值回滚（旧表继续生效）；读返回失败按写前值清两位。两者都经中断同步
  //    连同本口 CFG_DONE 写出。
  Rb = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Plan.Vp));
  Outcome = RkgDispCalcGammaCommit(Committed ? 1u : 0u, CtrlBefore, Rb, &Restore);
  if (Outcome != RKG_DISP_GAMMA_COMMIT_OK) {
    Gw.Val = Restore;
    (VOID)RkgDispVop2CommitSync(Disp, Port, &Gw, 1u);
  }
  if (Outcome == RKG_DISP_GAMMA_COMMIT_TIMEOUT) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_CFG_TIMEOUT)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " gamma table on port %lu (vp%lu): CFG_DONE 0x%08x did not self clear "
             "(polls %lu, %lu ms); dsp_ctrl before 0x%08x, written 0x%08x, read 0x%08x (old value, not checked); "
             "wrote back 0x%08x (bit22 cleared, bit28 as before: the previous table stays %s) and CFG_DONE",
             Port, Plan.Vp, RkgDispPortHw[Port].CfgDone, Polls, Elapsed, CtrlBefore, CtrlWritten, Rb, Restore,
             ((Restore & RKG_DISP_VOP2_VP_DSP_LUT_EN) != 0u) ? "on" : "off");
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_CFG_TIMEOUT);
    // 回滚保留了写前的 bit28：表本来开着就仍记开着，停机时 RkgDispColorStop 才会把它关掉。
    Disp->Color.GammaPortOn[Port] = ((Restore & RKG_DISP_VOP2_VP_DSP_LUT_EN) != 0u) ? 1u : 0u;
    return RKG_DISP_GAMMA_CFG_TIMEOUT;
  }
  if (Outcome == RKG_DISP_GAMMA_COMMIT_READBACK) {
    DspCheck = RkgDispCalcGammaDspCheck(CtrlBefore, Rb);
    if ((DspCheck & RKG_DISP_GAMMA_DSP_CHECK_ENABLE_MISSING) != 0u) {
      if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_ENABLE_FAIL)) {
        GpuLog('W', RKG_DISP_LOG_COLOR " " RKG_DISP_GAMMA_ENABLE_FAIL_LOG,
               Port, Plan.Vp, CtrlBefore, CtrlWritten, Rb);
      }
    } else if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_DSP_READBACK)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " DSP_CTRL readback mismatch on port %lu (vp%lu): wrote 0x%08x, read 0x%08x, "
             "bits other than 28/22 changed 0x%08x; wrote back 0x%08x and turned the table off",
             Port, Plan.Vp, CtrlWritten, Rb, (Rb ^ CtrlBefore) & ~RKG_DISP_COLOR_DSP_MASK, Restore);
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_DSP_READBACK);
    return RKG_DISP_GAMMA_DSP_READBACK;
  }
  RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_OK);
  GpuLog('I', RKG_DISP_LOG_COLOR " gamma table installed on port %lu (vp%lu): 1024 entries, "
         "lut_port_sel [13:12] %lu (0x%08x -> 0x%08x), dsp_ctrl 0x%08x -> 0x%08x, cfg_done self cleared "
         "(polls %lu, %lu ms), range compression %s",
         Port, Plan.Vp, Plan.LutPortSel, OldSel, NewSel, CtrlBefore, Rb, Polls, Elapsed,
         (Compress != 0) ? "on (10-bit 64..940 written)" : "off (table values written as-is)");
  return RKG_DISP_GAMMA_OK;
}

// 关表：清 bit28，与本口 CFG_DONE 经中断同步一笔写。表本来就没开时一笔不写。待机的口同样只记日志。
uint32_t
RkgDispColorDisable (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_WIN_WRITE W;
  ULONG              Vp;
  ULONG              Ctrl;
  ULONG              Off;
  uint32_t           PortState;

  if (Disp == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_BAD_PORT)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " disable rejected: port %lu is out of range (0..%u); nothing written",
             Port, RKG_DISP_PORT_COUNT - 1u);
    }
    return RKG_DISP_GAMMA_BAD_PORT;
  }
  if (Disp->Gamma == NULL) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_NO_WINDOW)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " disable on port %lu: gamma LUT window is not mapped; nothing written", Port);
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_NO_WINDOW);
    return RKG_DISP_GAMMA_NO_WINDOW;
  }
  Vp = RkgDispPortHw[Port].Vp;
  PortState = RkgDispColorPortState(Disp, Port);
  Ctrl = RkgDispVop2ReadCached(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
  if (PortState != RKG_DISP_COLOR_PORT_LIVE) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_STANDBY)) {
      GpuLog('I', RKG_DISP_LOG_COLOR " disable skipped on port %lu (vp%lu): dsp_ctrl 0x%08x, %s; nothing written",
             Port, Vp, Ctrl, RkgDispColorPortStateName(PortState));
    }
    RkgDispColorRecord(Disp, Port, RKG_DISP_GAMMA_STANDBY);
    return RKG_DISP_GAMMA_STANDBY;
  }
  if ((Ctrl & RKG_DISP_VOP2_VP_DSP_LUT_EN) == 0) {
    Disp->Color.GammaPortOn[Port] = 0;
    Disp->Color.GammaPortLast[Port] = RKG_DISP_GAMMA_OFF_OK;
    return RKG_DISP_GAMMA_OFF_OK;                            // 已经关着：不写
  }
  // 只清 bit28，其它位保留（主线关表同样只清这一位）。
  Off = Ctrl & ~RKG_DISP_VOP2_VP_DSP_LUT_EN;
  W.Off = RKG_DISP_VOP2_VP_DSP_CTRL(Vp);
  W.Mask = RKG_DISP_LAYER_ANY;
  W.Val = Off;
  (VOID)RkgDispVop2CommitSync(Disp, Port, &W, 1u);
  Disp->Color.GammaPortOn[Port] = 0;
  Disp->Color.GammaPortLast[Port] = RKG_DISP_GAMMA_OFF_OK;
  GpuLog('I', RKG_DISP_LOG_COLOR " gamma table off on port %lu (vp%lu): dsp_ctrl 0x%08x -> 0x%08x, cfg_done 0x%08x",
         Port, Vp, Ctrl, Off, RkgDispPortHw[Port].CfgDone);
  return RKG_DISP_GAMMA_OFF_OK;
}

// ---- 期望状态与唯一的下发点 ------------------------------------------------------------------------------------------
// 按期望状态刷新这个口的 GammaCur/GammaCurValid：装系统斜坡时取 TgtGamma[口]，装恒等表时生成恒等斜坡，关表时
// GammaCurValid = 0。GammaCur 存未压缩的表，压缩只发生在写寄存器那一层（RkgDispColorTableEntry）。返回 RKG_DISP_GAMMA_WANT_*。
// 目标号与端口号在本驱动里一一对应，TgtGamma[口] 就是这个口的目标收到的斜坡。
static uint32_t
RkgDispColorWantSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  uint32_t Want = RkgDispCalcGammaWant(Disp->Color.GammaUser[Port], Disp->InfoFrame.QuantCompress[Port]);
  ULONG    I;

  switch (Want) {
    case RKG_DISP_GAMMA_WANT_USER:
      RtlCopyMemory(Disp->Color.GammaCur[Port], Disp->Color.TgtGamma[Port], RKG_DISP_GAMMA_LUT_ENTRIES * sizeof(ULONG));
      Disp->Color.GammaCurValid[Port] = 1;
      break;
    case RKG_DISP_GAMMA_WANT_IDENTITY:
      for (I = 0; I < RKG_DISP_GAMMA_LUT_ENTRIES; I++) {
        Disp->Color.GammaCur[Port][I] = RkgDispCalcGammaRampIdentity((uint32_t)I);
      }
      Disp->Color.GammaCurValid[Port] = 1;
      break;
    default:
      Disp->Color.GammaCurValid[Port] = 0;
      break;
  }
  return Want;
}

// 这个结果之后要不要留下重装请求：口不在出帧、提交超时、读回不一致时留着，下一次点亮、换模式或电源恢复再下发；
// 装上、关掉，以及开关为 0、窗口没映射、端口不可用、参数错（重试也没用）时不留。
static ULONG
RkgDispColorRetry (_In_ uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_GAMMA_STANDBY:
    case RKG_DISP_GAMMA_CFG_TIMEOUT:
    case RKG_DISP_GAMMA_DSP_READBACK:
      return 1u;
    default:
      return 0u;
  }
}

// Gamma 表唯一的下发点：按期望状态（RkgDispColorWantSet）装表或关表，再按结果置或清 GammaPortPending。
// 斜坡接口、量化范围与时机层要写硬件时都调这里，不各自拼装表与关表的序列。回执行层的结果码。
// PASSIVE，调用方持 Disp->Lock，端口号已核对。
static uint32_t
RkgDispColorApply (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  uint32_t Rc;

  if (RkgDispColorWantSet(Disp, Port) == RKG_DISP_GAMMA_WANT_OFF) {
    Rc = RkgDispColorDisable(Disp, Port);
  } else {
    Rc = RkgDispColorInstall(Disp, Port, (const uint32_t *)Disp->Color.GammaCur[Port], RKG_DISP_GAMMA_LUT_ENTRIES);
  }
  Disp->Color.GammaPortPending[Port] = RkgDispColorRetry(Rc);
  return Rc;
}

// 量化范围与查找表的配合。AVI 写 Q = 1（有限范围）且是 CE 格式（VIC ≥ 2）时，装表时把每项压到 10 位的
// 64～940；没有用户斜坡时期望状态是恒等表（RkgDispCalcGammaWant）。其它 Q 关掉压缩。压缩状态变了才下发一次，
// 同一状态只计数（重复的换模式不改表）。PASSIVE，调用方持 Disp->Lock。
uint32_t
RkgDispColorRange (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Q, _In_ uint32_t Vic)
{
  uint32_t Compress;
  uint32_t Rc;

  if (Disp == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_BAD_PORT)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " range: port %lu is out of range (0..%u); nothing written", Port,
             RKG_DISP_PORT_COUNT - 1u);
    }
    return RKG_DISP_GAMMA_BAD_PORT;
  }
  Compress = ((Q == RKG_DISP_AVI_RANGE_LIMITED) && (Vic >= 2u)) ? 1u : 0u;
  Disp->InfoFrame.QuantRangeCount[Port]++;
  if (Disp->InfoFrame.QuantCompress[Port] == Compress) {
    return RKG_DISP_GAMMA_OK;                     // 状态没变：不下发，只记次数
  }
  Disp->InfoFrame.QuantCompress[Port] = Compress;
  Rc = RkgDispColorApply(Disp, Port);
  GpuLog('I', RKG_DISP_LOG_COLOR " range compression %s on port %lu (vp%lu, q %u, vic %u): the table is now %s, %s "
         "(range changes %lu)", (Compress != 0u) ? "on" : "off", Port, RkgDispPortHw[Port].Vp, Q, Vic,
         RkgDispCalcGammaWantName(RkgDispCalcGammaWant(Disp->Color.GammaUser[Port], Compress)),
         RkgDispCalcGammaResultName(Rc), Disp->InfoFrame.QuantRangeCount[Port]);
  return Rc;
}

// ---- 装表与关表的时机 ---------------------------------------------------------------------------------------
// 同一个口的同一个原因只写第一次，之后只加计数（写法同装表层的失败位图）。
// 位 = 1 << RKG_DISP_GAMMA_WHY_*。返回 TRUE = 这一次要写日志。
static BOOLEAN
RkgDispColorFirstEvent (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Why)
{
  ULONG Bit;

  if (Why >= RKG_DISP_GAMMA_WHY_COUNT) {
    return TRUE;                                   // 未定义的原因码：宁可每次写，也不吞掉
  }
  Bit = 1u << Why;
  Disp->Color.GammaEventCount[Port][Why]++;
  if ((Disp->Color.GammaEventSeen[Port] & Bit) != 0) {
    return FALSE;
  }
  Disp->Color.GammaEventSeen[Port] |= Bit;
  return TRUE;
}

// 一次时机处置。读现场的 DSP_CTRL bit31（待机）、端口是否报给系统、表开着没有、缓存里有没有表，交给纯函数判定，
// 再照做：
//   重装 = 按期望状态下发一次（RkgDispColorApply；装不上时留着请求，下一次点亮或换模式再试）；
//   关表 = 清 bit28、写本口 CFG_DONE；复制模式进入与第二个口关输出这两处关完还记着重装请求（口还会点亮）；
//   延后 = 不写寄存器，只记请求；
//   不动 = 一笔不写。
// 每个（事件，端口，原因）写一行日志，同一原因只写第一次，之后只计数。PASSIVE，调用方持 Disp->Lock。
uint32_t
RkgDispColorEventGamma (_Inout_ PRKG_DISP Disp, _In_ uint32_t Event, _In_ ULONG Port)
{
  RKG_DISP_GAMMA_STATE    State;
  RKG_DISP_GAMMA_DECISION Dec;
  uint32_t                Rc;
  uint32_t                Result = RKG_DISP_GAMMA_OK;
  ULONG                   Vp;

  if (Disp == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    if (RkgDispColorFirstFail(Disp, Port, RKG_DISP_GAMMA_BAD_PORT)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " event %u: port %lu is out of range (0..%u); nothing written", Event, Port,
             RKG_DISP_PORT_COUNT - 1u);
    }
    return RKG_DISP_GAMMA_BAD_PORT;
  }
  Vp = RkgDispPortHw[Port].Vp;
  State.On = (Disp->Color.GammaPortOn[Port] != 0) ? 1u : 0u;
  State.Installed = (Disp->Color.GammaCurValid[Port] != 0) ? 1u : 0u;
  State.Standby = (RkgDispColorPortState(Disp, Port) != RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u;
  State.Usable = (((Disp->PortMask & RKG_DISP_PORT_BIT(Port)) != 0) && Disp->Gamma != NULL) ? 1u : 0u;
  State.Pending = (Disp->Color.GammaPortPending[Port] != 0) ? 1u : 0u;

  Rc = RkgDispCalcGammaEvent(Event, Port, &State, &Dec);
  if (Rc != RKG_DISP_GAMMA_OK) {
    if (RkgDispColorFirstFail(Disp, Port, Rc)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " event %u on port %lu: %s; nothing written", Event, Port,
             RkgDispCalcGammaResultName(Rc));
    }
    return Rc;
  }
  if (RkgDispColorFirstEvent(Disp, Port, Dec.Why)) {
    GpuLog('I', RKG_DISP_LOG_COLOR " event %s on port %lu (vp%lu, table on %lu, standby %lu, installed %lu, usable %lu, "
           "pending %lu): %s, %s", RkgDispCalcGammaEventName(Event), Port, Vp, State.On, State.Standby, State.Installed,
           State.Usable, State.Pending, RkgDispCalcGammaActionName(Dec.Action), RkgDispCalcGammaWhyName(Dec.Why));
  }
  switch (Dec.Action) {
    case RKG_DISP_GAMMA_ACT_INSTALL:
      // 按期望状态下发（唯一的下发点）；装不上时 RkgDispColorApply 留着请求，下一次点亮或换模式再试。
      Result = RkgDispColorApply(Disp, Port);
      break;
    case RKG_DISP_GAMMA_ACT_OFF:
      Disp->Color.GammaPortPending[Port] = (Dec.KeepWant != 0u) ? 1u : 0u;
      Result = RkgDispColorDisable(Disp, Port);
      // 关表被待机挡下（没写成）：记着请求，下一次点亮装一遍，把留在表里的内容覆盖掉。
      if (Result != RKG_DISP_GAMMA_OFF_OK && Result != RKG_DISP_GAMMA_NO_WINDOW &&
          Result != RKG_DISP_GAMMA_PORT_OFF) {
        Disp->Color.GammaPortPending[Port] = 1;
      }
      break;
    case RKG_DISP_GAMMA_ACT_DEFER:
      Disp->Color.GammaPortPending[Port] = 1;
      break;
    default:
      break;
  }
  return Result;
}

// 一次时机处置：先做 Gamma 表（RkgDispColorEventGamma），再让 3D 表跟着同一批事件重装或关闭。端口点亮、换模式
// （含失败后的写回与 10 秒重写回）与显示器电源恢复之后硬件可能已经丢了表，按缓存的矩阵重写；停止设备时关表。
// 色彩变换矩阵的开关为 0 时 3D 表的入口直接返回。回 Gamma 部分的结果。PASSIVE，调用方持 Disp->Lock。
uint32_t
RkgDispColorEvent (_Inout_ PRKG_DISP Disp, _In_ uint32_t Event, _In_ ULONG Port)
{
  uint32_t Result = RkgDispColorEventGamma(Disp, Event, Port);

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return Result;                                 // Gamma 部分已写过原因
  }
  switch (Event) {
    case RKG_DISP_GAMMA_EV_PORT1_LIT:
    case RKG_DISP_GAMMA_EV_MODESET_OK:
    case RKG_DISP_GAMMA_EV_MODESET_FAIL:
    case RKG_DISP_GAMMA_EV_RESTORE_RETRY:
    case RKG_DISP_GAMMA_EV_POWER_ON:
      (VOID)RkgDispCtmReinstall(Disp, Port);
      break;
    case RKG_DISP_GAMMA_EV_STOP:
      (VOID)RkgDispCtmDisable(Disp, Port);
      break;
    default:
      break;
  }
  return Result;
}

// 停止设备：交回固件之前关两个口的表（与光标的重绑同一个位置，见 docs/display/scanout/cursor/README.md）。
// 两个口各判一次；末尾一行写出两个口的结果，开发板据此看"两个口都关表"。PASSIVE，调用方持 Disp->Lock。
uint32_t
RkgDispColorStop (_Inout_ PRKG_DISP Disp)
{
  PCSTR Text[RKG_DISP_PORT_COUNT];
  ULONG Port;

  if (Disp == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    (VOID)RkgDispColorEvent(Disp, RKG_DISP_GAMMA_EV_STOP, Port);
    if (Disp->Color.GammaPortOn[Port] != 0) {
      Text[Port] = "STILL ON";
    } else if (Disp->Color.GammaPortPending[Port] != 0) {
      Text[Port] = "table off, the write was dropped (port in standby), reinstalled when the port lights";
    } else {
      Text[Port] = "table off";
    }
  }
  GpuLog('I', RKG_DISP_LOG_COLOR " stop device: port 0 %s, port 1 %s (the tables are off before the firmware gets the "
         "ports back)", Text[RKG_DISP_PORT0], Text[RKG_DISP_PORT1]);
  // 颜色计数行，排在关表之后、整组写回与交回固件之前。次数取自装表层的成功/失败原因计数、时机层的事件计数，
  // 以及按目标收到的斜坡次数；开发板用它和 gammaprobe 的步骤对账。
  {
    ULONG Port2;
    ULONG Fails[RKG_DISP_PORT_COUNT] = { 0 };
    ULONG Events[RKG_DISP_PORT_COUNT] = { 0 };
    ULONG TgtFails = 0;
    ULONG Reason;

    for (Port2 = 0; Port2 < RKG_DISP_PORT_COUNT; Port2++) {
      for (Reason = 0; Reason < RKG_DISP_GAMMA_REASONS; Reason++) {
        Fails[Port2] += Disp->Color.GammaFailCount[Port2][Reason];
      }
      for (Reason = 0; Reason < RKG_DISP_GAMMA_WHY_COUNT; Reason++) {
        Events[Port2] += Disp->Color.GammaEventCount[Port2][Reason];
      }
    }
    for (Reason = 0; Reason < RKG_DISP_TGT_GAMMA_FAIL_COUNT; Reason++) {
      TgtFails += Disp->Color.TgtGammaFailCount[Reason];
    }
    GpuLog('I', RKG_DISP_LOG_COLOR " stop device color counts: port 0 installs %lu, fails %lu (reasons 0x%lx), "
           "events %lu (reasons 0x%lx); port 1 installs %lu, fails %lu (reasons 0x%lx), events %lu (reasons 0x%lx); "
           "target ramps %lu and %lu, stored %lu, rejected %lu (reasons 0x%lx)",
           Disp->Color.GammaPortCount[RKG_DISP_PORT0], Fails[RKG_DISP_PORT0], Disp->Color.GammaFailSeen[RKG_DISP_PORT0],
           Events[RKG_DISP_PORT0], Disp->Color.GammaEventSeen[RKG_DISP_PORT0], Disp->Color.GammaPortCount[RKG_DISP_PORT1],
           Fails[RKG_DISP_PORT1], Disp->Color.GammaFailSeen[RKG_DISP_PORT1], Events[RKG_DISP_PORT1],
           Disp->Color.GammaEventSeen[RKG_DISP_PORT1], Disp->Color.TgtGammaCount[0], Disp->Color.TgtGammaCount[1],
           Disp->Color.TgtGammaStoreCount, TgtFails, Disp->Color.TgtGammaFailSeen);
    // 两个口各写了多少次 AVI。同一个（口，来源）只有第一次写日志，其余都在这个计数里。
    {
      ULONG P;
      ULONG S;
      ULONG Writes[RKG_DISP_PORT_COUNT] = { 0 };

      for (P = 0; P < RKG_DISP_PORT_COUNT; P++) {
        for (S = 0; S < RKG_DISP_AVI_SRC_COUNT; S++) {
          Writes[P] += Disp->InfoFrame.AviQuantCount[P][S];
        }
      }
      GpuLog('I', RKG_DISP_LOG_COLOR " stop device avi quant: port 0 %lu write(s), port 1 %lu write(s) "
             "(the first write per source on a port is logged, later ones are counted here)",
             Writes[RKG_DISP_PORT0], Writes[RKG_DISP_PORT1]);
    }
  }
  return Disp->Color.GammaPortLast[RKG_DISP_PORT0];
}

// ---- SetTargetGamma 与 VidPn 路径共用的按目标装表入口 -------------------------------------------------------
// 同一（目标，拒因）只写第一次日志，之后只计数。拒因没有口可归，位图放在上下文里。
static BOOLEAN
RkgDispColorFirstTgtFail (_Inout_ PRKG_DISP Disp, _In_ uint32_t Reason)
{
  ULONG Bit;

  if (Reason >= RKG_DISP_TGT_GAMMA_FAIL_COUNT) {
    return TRUE;
  }
  Bit = 1u << Reason;
  Disp->Color.TgtGammaFailCount[Reason]++;
  if ((Disp->Color.TgtGammaFailSeen & Bit) != 0) {
    return FALSE;
  }
  Disp->Color.TgtGammaFailSeen |= Bit;
  return TRUE;
}

// "只存不装"的原因按（目标，原因）只写第一次。
static BOOLEAN
RkgDispColorFirstTgtNote (_Inout_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t Why)
{
  ULONG Bit;

  if (Target >= RKG_DISP_TGT_COUNT || Why >= RKG_DISP_TGT_GAMMA_WHY_COUNT) {
    return TRUE;
  }
  Bit = 1u << Why;
  if ((Disp->Color.TgtGammaNoteSeen[Target] & Bit) != 0) {
    return FALSE;
  }
  Disp->Color.TgtGammaNoteSeen[Target] |= Bit;
  return TRUE;
}

// 目标的连接态：目标 0 恒连接（与 QueryChildStatus、Commit 同口径），目标 1 取 HPD 去抖后的值。
static BOOLEAN
RkgDispColorTargetConnected (_In_ PRKG_DISP Disp, _In_ ULONG Target)
{
  if (Target == RKG_DISP_PORT0) {
    return TRUE;
  }
  if (Target >= RKG_DISP_TGT_COUNT) {
    return FALSE;
  }
  return (Disp->Tgt[Target].Connected != 0) ? TRUE : FALSE;
}

// 3D 表的执行层结果码转成按目标入口的返回：装表、同一内容、关表与待机都算成功；缓冲或窗口不可用
// 按不支持；其余（提交超时、读回不一致、值越界）按失败。
// 判据在纯函数 RkgDispCtmResultClass（dispout_ctm_calc.c，主机单测核对）。
static NTSTATUS
RkgDispColorCtmStatus (uint32_t Result)
{
  switch (RkgDispCtmResultClass(Result)) {
    case RKG_DISP_CTM_CLASS_OK:
      return STATUS_SUCCESS;
    case RKG_DISP_CTM_CLASS_UNSUPPORTED:
      return STATUS_NOT_SUPPORTED;
    default:
      return STATUS_UNSUCCESSFUL;
  }
}

// 类型 4 的值越界时写出第一个坏元素：下标取解码函数回出的 32 位字号（RkgDispCtmDecodeMatrix 与 RkgDispCtmBuild1D 的
// *BadWord），判据只在那两个函数里。内核不做浮点，取值按 IEEE 754 位型以十六进制写出；字段名与下标足以定位系统
// 送来的哪一项。
static void
RkgDispColorCtmLogBadValue (_In_ ULONG Target, _In_ const void *Data, _In_ uint32_t BadWord)
{
  const uint32_t *Word = (const uint32_t *)Data;

  if (BadWord < RKG_DISP_CTM_MATRIX_FLOATS) {
    GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type 4: %s at matrix[%lu][%lu] = 0x%08x; "
           "nothing written", Target, RkgDispCtmReason(RKG_DISP_CTM_BAD_VALUE), BadWord / 4u, BadWord % 4u,
           Word[BadWord]);
  } else if (BadWord == RKG_DISP_CTM_SCALAR_WORD) {
    GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type 4: %s at ScalarMultiplier = 0x%08x; "
           "nothing written", Target, RkgDispCtmReason(RKG_DISP_CTM_BAD_VALUE), Word[RKG_DISP_CTM_SCALAR_WORD]);
  } else if (BadWord >= RKG_DISP_CTM_LUT1D_WORD && BadWord < RKG_DISP_CTM_LUT1D_WORD + RKG_DISP_CTM_LUT1D_IN * 3u) {
    GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type 4: %s at LookupTable1D[%lu].%c = 0x%08x; "
           "nothing written", Target, RkgDispCtmReason(RKG_DISP_CTM_BAD_VALUE),
           (BadWord - RKG_DISP_CTM_LUT1D_WORD) / 3u, (char)('R' + (BadWord - RKG_DISP_CTM_LUT1D_WORD) % 3u),
           Word[BadWord]);
  } else {
    GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type 4: %s; nothing written", Target,
           RkgDispCtmReason(RKG_DISP_CTM_BAD_VALUE));
  }
}

// 斜坡接口的一次请求：把系统的斜坡解成 1024 项、记进期望状态，再按目标处置下发一次。类型 0～4 走同一条路：
//   1. 解斜坡：类型 0、1 是缺省斜坡；类型 2、3 换算成 1024 项；类型 4 解矩阵并把 1D 表降到 1024 项。
//      类型 4 的值越界时拒绝，TgtGamma、期望状态与寄存器都不写。
//   2. 判处置（RkgDispCalcTgtGammaPlan）：类型 4 送到 3D 表不可用的口回不支持，同样一样都不写。
//   3. 记期望状态：GammaUser = 斜坡不是恒等表，表存进 TgtGamma[目标]。
//   4. 下发：只存不装（目标没接、口不在出帧、端口不可用）时只置重装请求；其余经 RkgDispColorApply 装表或关表。
//   5. 3D 表：类型 4 装矩阵（恒等时关表），类型 0～3 关表；口不在出帧时 3D 表执行层只记待装。
// 返回 STATUS_*：1D 表提交超时或读回不一致时返回失败；3D 表按 RkgDispCtmResultClass 归类。调用方持 Disp->Lock。
static NTSTATUS
RkgDispColorTargetRamp (_Inout_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t Type, _In_ uint64_t DataSize,
                        _In_ const void *Data, _In_ uint32_t Ramp)
{
  RKG_DISP_CTM_Q16        Matrix;
  RKG_DISP_TGT_GAMMA_PLAN Plan;
  uint32_t                Lut[RKG_DISP_GAMMA_LUT_ENTRIES];
  uint32_t                BadWord = 0xFFFFFFFFu;
  uint32_t                PlanRc;
  uint32_t                PortState;
  uint32_t                Usable;
  uint32_t                User = 0u;
  uint32_t                IsCtm = (Type == RKG_DISP_RAMP_TYPE_MATRIX_3X4) ? 1u : 0u;
  uint32_t                GammaRc = RKG_DISP_GAMMA_OK;
  uint32_t                CtmRc;
  ULONG                   Port = Target;
  ULONG                   Vp = RkgDispPortHw[Port].Vp;

  // 1. 解斜坡。
  if (IsCtm != 0u) {
    if (RkgDispCtmDecodeMatrix(Data, &Matrix, &BadWord) == 0u || RkgDispCtmBuild1D(Data, Lut, &BadWord) == 0u) {
      if (RkgDispColorFirstTgtFail(Disp, RKG_DISP_TGT_GAMMA_FAIL_CTM_VALUE)) {
        RkgDispColorCtmLogBadValue(Target, Data, BadWord);
      }
      return STATUS_INVALID_PARAMETER;
    }
    User = (RkgDispCalcGammaRampIsIdentity(Lut, RKG_DISP_GAMMA_LUT_ENTRIES) == 0u) ? 1u : 0u;
  } else if (Ramp != RKG_DISP_RAMP_DEFAULT) {
    Ramp = RkgDispCalcGammaRampToLut(Type, DataSize, Data, Lut);
    if (Ramp != RKG_DISP_RAMP_OK) {
      // Check 已通过，正常走不到这里；留一条防御路径，不写硬件。
      GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu: conversion failed (%s); nothing written",
             Target, Type, RkgDispCalcGammaRampReason(Ramp));
      return STATUS_UNSUCCESSFUL;
    }
    User = (RkgDispCalcGammaRampIsIdentity(Lut, RKG_DISP_GAMMA_LUT_ENTRIES) == 0u) ? 1u : 0u;
  }

  // 2. 判处置。口不在出帧（待机或没有像素时钟）与目标没接、端口不可用一样按"只存不装"。
  PortState = RkgDispColorPortState(Disp, Port);
  Usable = (((Disp->PortMask & RKG_DISP_PORT_BIT(Port)) != 0) && Disp->Gamma != NULL) ? 1u : 0u;
  PlanRc = RkgDispCalcTgtGammaPlan(Target, RkgDispColorTargetConnected(Disp, Target),
                                   (PortState != RKG_DISP_COLOR_PORT_LIVE) ? 1u : 0u, Usable, (User == 0u) ? 1u : 0u,
                                   IsCtm, RkgDispCtmAvailable(Disp, Port), &Plan);
  if (PlanRc == RKG_DISP_TGT_GAMMA_NO_CTM) {
    if (RkgDispColorFirstTgtFail(Disp, RKG_DISP_TGT_GAMMA_FAIL_CTM_UNAVAILABLE)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type 4: the port %lu 3D LUT is not available "
             "(ColorTransform %lu, available %lu, allocated %lu); nothing written", Target, Port, Disp->Color.Ctm.Enable,
             Disp->Color.Ctm.Port[Port].Available, Disp->Color.Ctm.Port[Port].Allocated);
    }
    return STATUS_NOT_SUPPORTED;
  }
  if (PlanRc != RKG_DISP_TGT_GAMMA_OK) {
    GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu: no plan (0x%x); nothing written", Target,
           Type, PlanRc);
    return STATUS_INVALID_PARAMETER;
  }

  // 3. 记期望状态。缺省与恒等斜坡不改 TgtGamma 里留着的表，只把 GammaUser 清掉。
  Disp->Color.TgtGammaCount[Target]++;
  if (User != 0u) {
    RtlCopyMemory(Disp->Color.TgtGamma[Target], Lut, sizeof(Lut));
  }
  Disp->Color.GammaUser[Port] = User;

  // 4. 下发。
  if (Plan.Action == RKG_DISP_TGT_GAMMA_ACT_STORE) {
    (VOID)RkgDispColorWantSet(Disp, Port);
    Disp->Color.GammaPortPending[Port] = 1;
    Disp->Color.TgtGammaStoreCount++;
    if (RkgDispColorFirstTgtNote(Disp, Target, Plan.Why)) {
      GpuLog('I', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu DataSize %llu: %s; the ramp is stored and "
             "pending on port %lu (vp%lu)", Target, Type, (ULONGLONG)DataSize, RkgDispColorStoreWhy(PortState, Plan.Why),
             Port, Vp);
    }
  } else {
    GammaRc = RkgDispColorApply(Disp, Port);
  }

  // 5. 3D 表。开关为 0 时两个入口直接返回 SWITCH_OFF。
  CtmRc = (IsCtm != 0u) ? RkgDispCtmInstall(Disp, Port, &Matrix, RkgDispCtmIsIdentity(&Matrix, Lut))
                        : RkgDispCtmDisable(Disp, Port);
  GpuLog('I', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu DataSize %llu on port %lu (vp%lu): 1D table %s, "
         "%s (%s), 3D LUT %s", Target, Type, (ULONGLONG)DataSize, Port, Vp,
         RkgDispCalcGammaWantName(RkgDispCalcGammaWant(User, Disp->InfoFrame.QuantCompress[Port])),
         RkgDispCalcTgtGammaActionName(Plan.Action),
         (Plan.Action == RKG_DISP_TGT_GAMMA_ACT_STORE) ? "pending" : RkgDispCalcGammaResultName(GammaRc),
         RkgDispCtmReason(CtmRc));
  if (IsCtm != 0u && RkgDispCtmResultClass(CtmRc) != RKG_DISP_CTM_CLASS_OK) {
    if (RkgDispColorFirstTgtFail(Disp, RKG_DISP_TGT_GAMMA_FAIL_CTM_INSTALL)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type 4: 3D LUT install on port %lu failed (0x%x, %s); "
             "the matrix stays pending when the reason is retryable", Target, Port, CtmRc, RkgDispCtmReason(CtmRc));
    }
    return RkgDispColorCtmStatus(CtmRc);
  }
  if (GammaRc == RKG_DISP_GAMMA_CFG_TIMEOUT || GammaRc == RKG_DISP_GAMMA_DSP_READBACK) {
    GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu: 1D table on port %lu failed (%s); the ramp "
           "stays pending", Target, Type, Port, RkgDispCalcGammaResultName(GammaRc));
    return STATUS_UNSUCCESSFUL;
  }
  return STATUS_SUCCESS;
}

// 诊断 Escape 读回：本口 3D 表控制寄存器与执行层最后一次结果码。端口越界或窗口没映射时读回 0。
VOID
RkgDispColorCtmReadback (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ uint32_t *Result, _Out_ uint32_t *Ctrl,
                         _Out_ uint32_t *On)
{
  ULONG Off;
  ULONG Val = 0u;

  if (Result != NULL) {
    *Result = (Disp != NULL && Port < RKG_DISP_PORT_COUNT) ? Disp->Color.Ctm.Port[Port].LastResult
                                                          : RKG_DISP_CTM_BAD_PORT;
  }
  if (Disp != NULL && Port < RKG_DISP_PORT_COUNT && Disp->Vop2 != NULL) {
    Off = RKG_DISP_VOP2_VP_BASE(RkgDispPortHw[Port].Vp) + RKG_DISP_CTM_3D_LUT_CTRL_OFF;
    Val = RkgDispVop2ReadReg(Disp, Off);
  }
  if (Ctrl != NULL) {
    *Ctrl = Val;
  }
  if (On != NULL) {
    *On = ((Val & RKG_DISP_CTM_3D_LUT_EN) != 0u) ? 1u : 0u;
  }
}

NTSTATUS
RkgDispTargetGamma (_Inout_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t Type, _In_ uint64_t DataSize,
                    _In_ const void *Data)
{
  uint32_t Ramp;
  NTSTATUS St;

  if (Disp == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Target >= RKG_DISP_TGT_COUNT || !RkgDispTargetValid(Disp, Target)) {
    if (RkgDispColorFirstTgtFail(Disp, RKG_DISP_TGT_GAMMA_FAIL_BAD_TARGET)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu is out of range (PortMask 0x%lx); nothing written",
             Target, Disp->PortMask);
    }
    return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
  }
  // 目标 2 是 DP（VP0）：它是已报告的有效目标，但本驱动没有给 VP0 装斜坡（1D 表与 3D 表的缓冲、装表与读回都只有两个
  // HDMI 口的状态：RkgDispPortHw、Ctm.Port、Gamma*）。按"这一项能力不支持"返回 STATUS_NOT_SUPPORTED，不回"目标无效"：
  // 系统对没有挂这个 DDI 的驱动用的缺省桩回的也是 STATUS_NOT_SUPPORTED，显式请求把它原样交回调用方；目标本身有效，
  // 返回 STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET 会把一个在用的目标说成不存在。写出目标、类型与 DataSize。
  if (RkgDispCalcTgtIsHdmiPort(Target) == 0u) {
    if (RkgDispColorFirstTgtFail(Disp, RKG_DISP_TGT_GAMMA_FAIL_DP)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu DataSize %llu: the dp target (vp0) has no "
             "gamma or color transform table in this driver; STATUS_NOT_SUPPORTED, nothing written (reason logged "
             "once, later ones counted)", Target, Type, (ULONGLONG)DataSize);
    }
    return STATUS_NOT_SUPPORTED;
  }
  // 类型 4 在开关 ColorTransform 为 1 时接受；类型 5 与其它值、开关为 0 时的类型 4 回不支持并写目标号、类型值与 DataSize。
  Ramp = RkgDispCalcGammaRampCheck(Type, DataSize, Data, Disp->Color.Ctm.Enable);
  if (Ramp == RKG_DISP_RAMP_UNSUPPORTED || Ramp == RKG_DISP_RAMP_BAD_TYPE) {
    if (RkgDispColorFirstTgtFail(Disp, RKG_DISP_TGT_GAMMA_FAIL_NOT_SUPPORTED)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu DataSize %llu: %s; only RGB256x3x16 (2) "
             "and DXGI_1 (3) are supported in this batch, nothing written", Target, Type, (ULONGLONG)DataSize,
             RkgDispCalcGammaRampReason(Ramp));
    }
    return STATUS_NOT_SUPPORTED;
  }
  if (Ramp == RKG_DISP_RAMP_BAD_SIZE || Ramp == RKG_DISP_RAMP_BAD_DATA) {
    if (RkgDispColorFirstTgtFail(Disp, (Ramp == RKG_DISP_RAMP_BAD_SIZE) ? RKG_DISP_TGT_GAMMA_FAIL_BAD_SIZE
                                                                       : RKG_DISP_TGT_GAMMA_FAIL_BAD_DATA)) {
      GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu type %lu DataSize %llu: %s; nothing written", Target,
             Type, (ULONGLONG)DataSize, RkgDispCalcGammaRampReason(Ramp));
    }
    return STATUS_INVALID_PARAMETER;
  }

  RkgLockAcquire(&Disp->Lock);
  St = RkgDispColorTargetRamp(Disp, Target, Type, DataSize, Data, Ramp);
  RkgLockRelease(&Disp->Lock);
  return St;
}

// DDI 入口。显示关着（没有上下文或 GpuDisplay = 0）时只记日志、返回成功：能力没报出去，系统不会按它有动作。
NTSTATUS APIENTRY
RkgDispSetTargetGamma (IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETTARGETGAMMA pSetTargetGammaArg)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  if (Dev == NULL || pSetTargetGammaArg == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Disp == NULL || Dev->Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_COLOR " SetTargetGamma target %lu ignored: display is off",
           (ULONG)pSetTargetGammaArg->TargetId);
    return STATUS_SUCCESS;
  }
  return RkgDispTargetGamma(Dev->Disp, (ULONG)pSetTargetGammaArg->TargetId,
                            (uint32_t)pSetTargetGammaArg->GammaRamp.Type,
                            (uint64_t)pSetTargetGammaArg->GammaRamp.DataSize,
                            pSetTargetGammaArg->GammaRamp.Data.pRaw);
}
