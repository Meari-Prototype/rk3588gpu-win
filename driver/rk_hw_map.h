// rk_hw_map.h：全板已知物理块登记表——驱动按基址认、而不按块序号认的寄存器窗口的物理基址与最小长度。
//   现有 DP0 控制器窗口与 VOP2 的 vop_mmu 窗口两组；视频单元的已知窗口表（video_calc.h 的 RKG_VID_WIN_*）以后也
//   登记到这里。只有宏、不包含任何头：dispout_regs.h、vopmmu.h 与 video_calc.h 包含它，视频窗口识别据此把这些块
//   视为已知块。怎样按基址与长度认一块、"没有这一块"的哨兵（*_NONE）与识别函数都留在各自的头里。
// 文档：INS-ACPI-MDISP、INS-ACPI-MVID
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

// DP0 控制器（DesignWare DP）的寄存器窗口：基址 0xFDE50000、长 0x4000（识别见 dispout_regs.h 的 RkgDispCalcDpWinFromRes）。
// 依据：docs/usbc-dp/output/controller/platform.md 的"资源"一节
// [参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:1840]
#define RKG_DISP_DP_WIN_PHYS   0xFDE50000ull
#define RKG_DISP_DP_WIN_LEN    0x00004000u

// vop_mmu 的寄存器窗口：组 0 基址 0xFDD97E00，两组各 0x100，一块 0x200 盖住两组（识别见 vopmmu.h 的
//   RkgVopMmuCalcWinFromRes）。依据：设备树 iommu@fdd97e00 的 reg 两段
//   [参考: ref/linux/dts/rk3588-base.dtsi:1690-1699]
#define RKG_VOPMMU_WIN_PHYS       0xFDD97E00ull
#define RKG_VOPMMU_WIN_LEN        0x00000200u
