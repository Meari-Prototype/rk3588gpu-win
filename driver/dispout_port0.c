// dispout_port0.c：第一个口输出状态（Port0LeftOff、Port0VpStandby）的唯一写者与按它算的就绪掩码。
//   叶子文件：只调 dispout_calc.c 的纯函数与头文件内联函数，不调别的驱动源文件。本文件被调用大环里的文件调用
//   （接管、换模式与写回、恢复、视频端口层、PHY0 关断与全部翻页、中断路径），只要回调一个环内文件，本文件与
//   dispout_hdptx.c 就会被拉进大环（整改模拟：回调 dispout_vop2.c 时大环 62→64）。以后不要在这里调别的驱动 .c 的函数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：DSP-SCAN-PORT0、DSP-MON-MPWR、DSP-SCAN-VSYNC、DSP-MPO-VSYNC
//
// 声明都在 dispout.h。
#include "dispout.h"

// 两个字段的唯一写入点。调用方给什么就写什么（原来的各写点传 0、1 或接管算出的待机结论），KEEP 的那一项不动；
// 同时写两项时先 LeftOff、后 VpStandby。不取锁、不写日志，任意 IRQL：读者都按 InterlockedCompareExchange 原子读。
_Use_decl_annotations_
VOID
RkgDispPort0OutSet (PRKG_DISP Disp, LONG LeftOff, LONG VpStandby)
{
  if (Disp == NULL) {
    return;
  }
  if (LeftOff != RKG_DISP_PORT0_KEEP) {
    (VOID)InterlockedExchange(&Disp->Port0.Port0LeftOff, LeftOff);
  }
  if (VpStandby != RKG_DISP_PORT0_KEEP) {
    (VOID)InterlockedExchange(&Disp->Port0.Port0VpStandby, VpStandby);
  }
}

// 当前实际在扫描出帧（会产生垂直同步）的目标位图（bit0 端口 0、bit1 端口 1、bit2 目标 2）。
// 经纯函数 RkgDispCalcReadyMask 计算，中断确认、垂直同步代报与全部翻页路径共用本函数。任意 IRQL，只读状态与原子标志。
uint32_t
RkgDispReadyMask (_In_opt_ PRKG_DISP Disp)
{
  if (Disp == NULL) {
    return 0u;
  }
  return RkgDispCalcReadyMask(RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa),
                              (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
                              (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0),
                              RkgDispVpLit(Disp, RKG_DISP_PORT1) ? 1u : 0u,
                              (Disp->DpTgt.DpAppliedValid != 0) ? 1u : 0u);
}
